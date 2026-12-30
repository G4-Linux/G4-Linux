/* SPDX-License-Identifier: GPL-2.0-or-later */
/* run.c: making a backup, and checking one.
 *
 * rsync copies, into a new folder .try-N, linking what hasn't changed to the last backup (and to anything a
 * backup cut short left behind). Nothing is ever changed in place, so an older backup can't be. Then every
 * file that was copied is read back from the disk and compared with what rsync read from the Mac; only when all
 * of it matches is the folder synced and renamed to a finished backup's name. */
#include "engine.h"

#include <glob.h>
#include <mntent.h>
#include <poll.h>
#include <pwd.h>
#include <sched.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/statvfs.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <sys/wait.h>

#define PAUSE_MAX 600          /* seconds on battery before it leaves the rest for another time */
#define CLOCK_WRONG 1767225600LL    /* 2026: nothing here is older than that */
#define MAX_TRIES 4            /* backups cut short that are kept to go on from */

volatile sig_atomic_t stop_asked;
double job_fraction;
unsigned long long job_bytes, job_files;
int job_progress;               /* say how far rsync has got on stdout, too */
static const char *job_name = "";
static int job_auto, job_attached;
static pid_t job_child;
static int coarse_times;          /* the backup disk keeps whole seconds only (times_probe) */
static time_t job_started;

/* ---- the job: its state for whoever's watching, stopping, and pausing on battery ---- */

static void job_publish(const char *state)
{
	Keys k = {0};
	keys_set(&k, "state", "%s", state);
	keys_set(&k, "pid", "%d", (int)getpid());
	keys_set(&k, "started", "%lld", (long long)job_started);
	keys_set(&k, "automatic", "%d", job_auto);
	keys_set(&k, "fraction", "%.4f", job_fraction);
	keys_set(&k, "files", "%llu", job_files);
	keys_set(&k, "bytes", "%llu", job_bytes);
	keys_write_at(AT_FDCWD, RUN_DIR "/status", &k, 0644);
	keys_free(&k);
}

void job_state(const char *state)
{
	job_name = state;
	job_fraction = 0;
	job_publish(state);
}

static int on_battery(void)
{
	glob_t g;
	int r = 0, known = 0;
	if (!glob(P("/sys/class/power_supply/*/online"), 0, NULL, &g)) {
		for (size_t i = 0; i < g.gl_pathc; i++) {
			char type[300], b[16] = "";
			snprintf(type, sizeof type, "%.*stype", (int)(strlen(g.gl_pathv[i]) - 6), g.gl_pathv[i]);
			FILE *f = fopen(type, "re");
			int mains = f && fgets(b, sizeof b, f) && !strncmp(b, "Mains", 5);
			if (f)
				fclose(f);
			if (!mains || !(f = fopen(g.gl_pathv[i], "re")))
				continue;
			known = 1;
			if (fgets(b, sizeof b, f))
				r = b[0] == '0';
			fclose(f);
			if (!r)
				break;
		}
		globfree(&g);
	}
	FILE *f = known ? NULL : fopen(P("/proc/pmu/info"), "re");   /* (the older PowerBooks' own) */
	if (f) {
		char l[128], *c;
		while (fgets(l, sizeof l, f))
			if (!strncmp(l, "AC Power", 8) && (c = strchr(l, ':')))
				r = atoi(c + 1) == 0;
		fclose(f);
	}
	return r;
}

double now_s(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

int tick(void)
{
	static double said, looked;
	static int over;
	double t = now_s();
	if (stop_asked)
		return X_STOPPED;
	if (over)
		return over;
	if (job_name[0] && t - said >= 1) {
		said = t;
		job_publish(job_name);
	}
	if (t - looked < 3)
		return 0;
	looked = t;
	if ((job_attached || !job_name[0]) && disk_gone())
		return over = X_NODISK;
	if (job_auto && on_battery()) {
		if (job_child)
			kill(-job_child, SIGSTOP);
		say("on battery: waiting");
		job_publish("paused");
		double from = now_s();
		while (!stop_asked && on_battery() && now_s() - from < PAUSE_MAX && !disk_gone())
			sleep(2);
		if (job_child)
			kill(-job_child, SIGCONT);
		if (stop_asked)
			return X_STOPPED;
		if (disk_gone())
			return over = X_NODISK;
		if (on_battery())
			return over = X_POWER;
		job_publish(job_name);
	}
	return 0;
}

void gentle(int now)
{
	setpriority(PRIO_PROCESS, 0, now ? 10 : 19);
#ifdef SYS_ioprio_set
	/* (what's idle for the disk: class 3; for a backup someone's waiting for, the last in the queue: class 2, 7) */
	syscall(SYS_ioprio_set, 1, 0, now ? 2 << 13 | 7 : 3 << 13);
#endif
}

/* One g4-backup writes at a time. rsync is given the lock too: if g4-backup is killed, the next one waits
 * until its rsync has gone. */
static int lock_fd = -1;
int take_lock(int wait)
{
	mkdirs(RUN_DIR, 0755);
	lock_fd = open(RUN_DIR "/lock", O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
	if (lock_fd < 0)
		return -1;
	for (int i = 0; flock(lock_fd, LOCK_EX | LOCK_NB); i++) {
		if (i >= wait * 10) {
			close(lock_fd);
			lock_fd = -1;
			return -1;
		}
		usleep(100000);
	}
	char b[16];
	int n = snprintf(b, sizeof b, "%d\n", (int)getpid());
	if (ftruncate(lock_fd, 0) || pwrite(lock_fd, b, (size_t)n, 0) != n)
		return -1;
	return 0;
}

void state_save(Keys *k)
{
	mkdirs(STATE_DIR, 0755);
	if (keys_write_at(AT_FDCWD, STATE_DIR "/state", k, 0644))
		say("can't write " STATE_DIR "/state: %s", strerror(errno));
}

/* For the desktop (RUN_DIR/desktop, which the menu bar watches): "active" while there's work under way, and
 * "attention", with what to say, while something needs the person. */
#define DESKTOP RUN_DIR "/desktop"
static void desktop_active(int on)
{
	Keys k = {0};
	mkdirs(DESKTOP, 0755);
	if (on) {
		keys_set(&k, "pid", "%d", (int)getpid());
		keys_write_at(AT_FDCWD, DESKTOP "/active", &k, 0644);
		keys_free(&k);
	} else {
		unlink(DESKTOP "/active");
		unlink(RUN_DIR "/status");
	}
}

static void desktop_attention(const Keys *conf, const Keys *st)
{
	const char *res = keys_get(st, "result", ""), *disk = keys_get(st, "mac-disk", "");
	const char *every = keys_get(conf, "every", "daily"), *text = NULL;
	long long last = keys_num(st, "last", 0), now = wall();
	char b[200];
	if (!strcmp(disk, "failing"))
		text = "This Mac's own disk is failing. Back up now, and have it replaced.";
	else if (!strcmp(disk, "errors"))
		text = "This Mac's own disk has had errors. Keep your backups up to date.";
	else if (keys_num(st, "damaged", 0))
		text = "Part of a backup is damaged. The next backup copies it again.";
	else if (*keys_get(st, "homes-missing", "") && !strcmp(res, "ok")) {
		snprintf(b, sizeof b, "The home folder of %.60s couldn't be found, so it isn't in the last backup.", keys_get(st, "homes-missing", ""));
		text = b;
	} else if (!strcmp(res, "full") || !strcmp(res, "bad-disk") || !strcmp(res, "failed"))
		text = keys_get(st, "message", "");
	else if (last && now - last > 86400 * (!strcmp(every, "weekly") ? 21 : 10) && strcmp(every, "manual")) {
		/* (a flat clock battery: a Mac that starts in 1970 doesn't know when that was) */
		if (last < CLOCK_WRONG)
			snprintf(b, sizeof b, "This Mac's clock was wrong when it was last backed up. Connect the backup disk.");
		else
			snprintf(b, sizeof b, "This Mac hasn't been backed up for %lld days. Connect the backup disk.", (now - last) / 86400);
		text = b;
	}
	mkdirs(DESKTOP, 0755);
	Keys k = {0}, was;
	int have = !keys_read_at(AT_FDCWD, DESKTOP "/attention", &was);
	if (!text || !*text) {
		unlink(DESKTOP "/attention");
	} else if (!have || strcmp(keys_get(&was, "text", ""), text)) {
		keys_set(&k, "text", "%s", text);
		keys_write_at(AT_FDCWD, DESKTOP "/attention", &k, 0644);
	}
	keys_free(&k);
	keys_free(&was);
}

/* ---- people ---- */

int users_list(User **out)
{
	FILE *f = fopen(P("/etc/passwd"), "re");
	struct passwd *p;
	int n = 0;
	*out = NULL;
	while (f && (p = fgetpwent(f))) {
		struct stat st;
		if (p->pw_uid < FIRST_UID || p->pw_uid > LAST_UID || p->pw_dir[0] != '/' || !safe_rel(p->pw_dir + 1) ||
		    !safe_rel(p->pw_name) || strchr(p->pw_name, '/'))
			continue;
		/* No home folder: that's right for an account nobody logs in to, and for anyone else it's worth saying. */
		int gone = stat(p->pw_dir, &st) && (errno == ENOENT || errno == ENOTDIR);
		const char *sh = p->pw_shell ? strrchr(p->pw_shell, '/') : NULL;
		if (gone && sh && (!strcmp(sh, "/nologin") || !strcmp(sh, "/false")))
			continue;
		int dup = 0;
		for (int i = 0; i < n; i++)
			dup |= !strcmp((*out)[i].home, p->pw_dir) || !strcmp((*out)[i].login, p->pw_name);
		if (dup)
			continue;
		*out = xrealloc(*out, sizeof **out * (size_t)(n + 1));
		User *u = *out + n++;
		u->login = xstrdup(p->pw_name);
		u->home = xstrdup(p->pw_dir);
		u->name = xstrdup(p->pw_gecos ? p->pw_gecos : "");
		u->name[strcspn(u->name, ",")] = 0;
		u->uid = p->pw_uid;
		u->gid = p->pw_gid;
		u->gone = gone;
	}
	if (f)
		fclose(f);
	return n;
}

/* What's left out of a home folder: what programs can make again, the Trash, and the folders its owner chose
 * (~/.config/g4linux/backup-leave-out: a path in the home folder on each line, escaped as path_escape). */
static const char *const always_out[] = {".cache", ".thumbnails", ".local/share/Trash", ".g4-restore-"};

static void leave_out_list(const User *u, Strs *out)
{
	int home = open(u->home, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	int fd = home < 0 ? -1 : open_beneath(home, ".config/g4linux/backup-leave-out", O_RDONLY | O_NONBLOCK);
	if (home >= 0)
		close(home);
	struct stat st;
	FILE *f = fd >= 0 && !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_uid == u->uid && st.st_size < 65536 ? fdopen(fd, "r") : NULL;
	char *line = NULL;
	size_t cap = 0;
	ssize_t n;
	while (f && (n = getline(&line, &cap, f)) > 0) {
		if (line[n - 1] == '\n')
			line[n - 1] = 0;
		path_unescape(line);
		if (safe_rel(line))
			strs_push(out, xstrdup(line));
	}
	free(line);
	if (f)
		fclose(f);
	else if (fd >= 0)
		close(fd);
}

static int leave_out_file(const User *u)
{
	int out = memfd_create("leave-out", MFD_CLOEXEC);
	if (write_all(out, "/.cache/*\0/.thumbnails/*\0/.local/share/Trash/*\0/.g4-restore-*", 62))
		return -1;
	Strs l = {0};
	leave_out_list(u, &l);
	for (int i = 0; i < l.n; i++) {
		/* rsync reads \ as an escape only in a pattern that has a wildcard in it */
		int wild = !!strpbrk(l.v[i], "*?[");
		char *pat = xmalloc(strlen(l.v[i]) * 2 + 3), *o = pat;
		*o++ = '/';
		for (const char *s = l.v[i]; *s; s++) {
			if (wild && strchr("*?[\\", *s))
				*o++ = '\\';
			*o++ = *s;
		}
		int bad = write_all(out, pat, strlen(pat) + 1);
		free(pat);
		if (bad)
			break;
	}
	strs_free(&l);
	lseek(out, 0, SEEK_SET);
	return out;
}

int under(const char *path, const char *top)
{
	size_t n = strlen(top);
	return !strncmp(path, top, n) && (!path[n] || path[n] == '/');
}

static int left_out(const User *u, const char *rel)
{
	for (size_t i = 0; i < sizeof always_out / sizeof *always_out; i++)
		if (always_out[i][strlen(always_out[i]) - 1] == '-' ? !strncmp(rel, always_out[i], strlen(always_out[i])) : under(rel, always_out[i]))
			return 1;
	Strs l = {0};
	int out = 0;
	leave_out_list(u, &l);
	for (int i = 0; i < l.n; i++)
		out |= under(rel, l.v[i]);
	strs_free(&l);
	return out;
}

/* ---- rsync ---- */

static void problem(Strs *s, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
/* Too long to read (a name can have four thousand characters): what it's about is at the start and why is at the end, so
 * the middle's left out. */
static char *readable(char *l)
{
	size_t n = strlen(l);
	if (n > 900) {
		char *to = l + 500, *from = l + n - 300;
		while ((*to & 0xc0) == 0x80)      /* (whole letters) */
			to--;
		while ((*from & 0xc0) == 0x80)
			from++;
		memcpy(to, "…", 3);
		memmove(to + 3, from, strlen(from) + 1);
	}
	return l;
}

static void problem(Strs *s, const char *fmt, ...)
{
	char b[3 * PATH_MAX];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(b, sizeof b, fmt, ap);
	va_end(ap);
	readable(b);
	if (s->n < 2000)
		strs_push(s, path_escape(b));
}

/* ---- home folders that aren't all here ---- */

/* What's mounted on this Mac, and where (/proc/self/mountinfo) */
int mounts_list(Mounted **out)
{
	FILE *f = mounts_open();
	char *l = NULL;
	size_t cap = 0;
	int n = 0;
	*out = NULL;
	while (f && getline(&l, &cap, f) > 0) {
		unsigned ma, mi;
		int at = 0, to = 0;
		char *dash = strstr(l, " - ");
		if (!dash || sscanf(l, "%*d %*d %u:%u %*s %n%*s%n", &ma, &mi, &at, &to) != 2 || !to)
			continue;
		char type[64] = "", from[300] = "";
		sscanf(dash + 3, "%63s %299s", type, from);
		*out = xrealloc(*out, sizeof **out * (size_t)(n + 1));
		Mounted *m = *out + n++;
		m->dev = makedev(ma, mi);
		m->at = xasprintf("%.*s", to - at, l + at);
		path_unescape(m->at);
		m->type = xstrdup(type);
		m->from = xstrdup(from);
	}
	free(l);
	if (f)
		fclose(f);
	return n;
}

void mounts_free(Mounted *m, int n)
{
	for (int i = 0; i < n; i++) {
		free(m[i].at);
		free(m[i].type);
		free(m[i].from);
	}
	free(m);
}

/* Is there anything in a folder? (a disk's own lost+found is nothing) */
static int has_something(int fd)
{
	DIR *d = fd < 0 ? NULL : fdopendir(fd);
	struct dirent *e;
	int r = 0;
	while (d && !r && (e = readdir(d)))
		r = strcmp(e->d_name, ".") && strcmp(e->d_name, "..") && strcmp(e->d_name, "lost+found");
	if (d)
		closedir(d);
	return r;
}

/* /etc/fstab says something's mounted at a home folder, or above it, and it isn't */
static int should_be_mounted(const char *home, const Mounted *m, int nm)
{
	FILE *f = setmntent(P("/etc/fstab"), "re");
	struct mntent *e;
	int r = 0;
	while (f && !r && (e = getmntent(f))) {
		if (e->mnt_dir[0] != '/' || !e->mnt_dir[1] || !under(home, e->mnt_dir))
			continue;
		char *real = realpath(e->mnt_dir, NULL);
		r = 1;
		for (int i = 0; i < nm && r; i++)
			r = strcmp(m[i].at, e->mnt_dir) && (!real || strcmp(m[i].at, real));
		free(real);
	}
	if (f)
		endmntent(f);
	return r;
}

/* Say, for each person, what of their home folder isn't in this backup because it isn't there or is on another disk.
 * missing: the names of those whose home folder it is, for the desktop. */
/* Is HOME (or any folder) waiting for a disk of its own? Whatever's put there now would be on the wrong one, and out of
 * sight once that's mounted. */
int home_waits(const char *home)
{
	Mounted *m;
	int n = mounts_list(&m), r = should_be_mounted(home, m, n);
	mounts_free(m, n);
	return r;
}

/* Is another disk mounted at PATH or in it? */
int mounted_in(const char *path)
{
	Mounted *m;
	char *real = realpath(path, NULL);
	int n = mounts_list(&m), r = 0;
	for (int i = 0; i < n && real && !r; i++)
		r = under(m[i].at, real);
	mounts_free(m, n);
	free(real);
	return r;
}

static void homes_check(User *u, int n, int mac, Strs *problems, char *missing, size_t size)
{
	Mounted *m;
	Disk *disks = NULL;
	int nm = mounts_list(&m), nd = -1;
	missing[0] = 0;
	for (int i = 0; i < n; i++) {
		const char *who = u[i].name[0] ? u[i].name : u[i].login, *why = NULL;
		struct stat st;
		if (u[i].gone) {
			why = "isn't there, so it isn't in this backup. If it's on a disk of its own, that may not be connected.";
		} else if (should_be_mounted(u[i].home, m, nm)) {
			why = "is on a disk that isn't mounted. Only what's in its place now is in this backup.";
		} else if (!has_something(open(u[i].home, O_RDONLY | O_DIRECTORY | O_CLOEXEC))) {
			Snap *s;                /* (in any backup, not only the last: that one can be of the empty folder) */
			for (int k = snaps_list(mac, &s) - 1; k >= 0 && !why; k--) {
				char *p = xasprintf("%s/home/%s", s[k].name, u[i].login);
				if (has_something(openat(mac, p, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW)))
					why = "is empty now, and wasn't when it was backed up before. If it's on a disk of its own, that may not be connected.";
				free(p);
			}
			free(s);
		}
		if (why) {
			problem(problems, HOME_MISSING "%s (%s) %s", who, u[i].home, why);
			say("%s: home folder missing, not mounted or empty", u[i].home);
			snprintf(missing + strlen(missing), size - strlen(missing), "%s%s", *missing ? ", " : "", who);
		}
		char *real = u[i].gone ? NULL : realpath(u[i].home, NULL);
		size_t len = real ? strlen(real) : 0;
		for (int j = 0; real && !stat(real, &st) && j < nm; j++) {
			if (strncmp(m[j].at, real, len) || m[j].at[len] != '/' || !strcmp(m[j].type, "fuse.gvfsd-fuse") ||
			    !strcmp(m[j].type, "fuse.portal") || left_out(u + i, m[j].at + len + 1))
				continue;
			if (m[j].dev == st.st_dev) {        /* (rsync, in a root of its own, sees the folder below it) */
				problem(problems, "A folder that's kept somewhere else is mounted in %s's home folder, at %s%s. What's in it isn't in this backup.",
					who, u[i].home, m[j].at + len);
				continue;
			}
			const char *label = "";
			if (nd < 0)
				nd = disks_list(&disks);
			for (int k = 0; k < nd; k++)
				if (!strcmp(disks[k].dev, m[j].from))
					label = disks[k].label;
			problem(problems, "Another disk%s%s%s is mounted in %s's home folder, at %s%s. What's on it isn't in this backup.", *label ? " (" : "",
				label, *label ? ")" : "", who, u[i].home, m[j].at + len);
		}
		free(real);
	}
	free(disks);
	mounts_free(m, nm);
}

static int ends_with(const char *s, const char *end)
{
	size_t a = strlen(s), b = strlen(end);
	return a >= b && !strcmp(s + a - b, end);
}

/* A line rsync said. =MD5=NAME: a file it copied, and what it read. */
static void rsync_said(char *l, const char *prefix, FILE *sums, int *full)
{
	if (l[0] == '=' && strlen(l) > 34 && l[33] == '=') {
		unsigned char d[16];
		size_t n = strlen(l);
		if (md5_unhex(l + 1, d) || l[n - 1] == '/')
			return;
		job_files++;
		if (sums) {
			l[33] = 0;
			rsync_unescape(l + 34);
			char *raw = xasprintf("%s%s", prefix, l + 34), *p = path_escape(raw);
			if (fprintf(sums, "%s %s\n", l + 1, p) < 0 && errno == ENOSPC)
				*full = 1;
			free(p);
			free(raw);
		}
		return;
	}
	/* "  1,234,567  45%  12.3MB/s  0:00:12 (xfr#5, to-chk=10/200)" */
	char *pc = strchr(l, '%'), *chk = strstr(l, "to-chk=");
	if (l[0] == ' ' && pc) {
		unsigned long long b = 0, left, all;
		for (char *p = l; *p == ' ' || *p == ',' || (*p >= '0' && *p <= '9'); p++) {
			if (*p >= '0' && *p <= '9')
				b = b * 10 + (unsigned)(*p - '0');
			else if (*p == ' ' && b)
				break;
		}
		job_bytes = b;
		char *s = pc;
		while (s > l && s[-1] >= '0' && s[-1] <= '9')
			s--;
		double f = atoi(s) / 100.0;
		if (chk && sscanf(chk, "to-chk=%llu/%llu", &left, &all) == 2 && all && 1 - (double)left / (double)all > f)
			f = 1 - (double)left / (double)all;
		if (f > job_fraction && f <= 1) {
			job_fraction = f;
			if (job_progress) {
				printf("progress %.3f\n", f);
				fflush(stdout);
			}
		}
	}
}

static int once_more;            /* files are being copied again: one that's gone by now was copied well enough the first time */
static void rsync_complained(char *l, Strs *problems, int *full)
{
	int space = ends_with(l, "No space left on device (28)");
	if (once_more && ends_with(l, "failed: No such file or directory (2)"))
		return;
	/* ext4 also says "no space" of a tag (an extended attribute, or an access list) that's too big for its blocks. That's
	 * one tag lost, and not a full disk: if it is that as well, the next file will say so. */
	char *x = strstr(l, "setxattr("), *acl = strstr(l, "sys_acl_set_file");
	if (space && !x && !acl) {
		*full = 1;
		return;
	}
	if (strstr(l, "rsync error:") || strstr(l, "rsync warning:") || strstr(l, "file has vanished"))
		return;               /* (the summary of what's already been said, and what was only passing through) */
	/* Where there's a folder now, an earlier backup has a link. rsync doesn't go there, and copies what's in the folder. */
	if (!strncmp(l, "refusing to follow a symlink owned by an untrusted user", 55) ||
	    (ends_with(l, "Too many levels of symbolic links (40)") && strstr(l, "/.try-") && strstr(l, "/../")))
		return;
	rsync_unescape(l);
	char *said = readable(xstrdup(l));
	say("%s", said);
	free(said);
	if (!problems)
		return;
	const char *deep = !strncmp(l, "filename overflows max-path len by ", 35) ? strchr(l, ':') : NULL;
	if (deep) {
		problem(problems, "This is too many folders deep to be copied, so it isn't in the backup: %s", deep + 1 + (deep[1] == ' '));
	} else if (space) {
		/* fsetxattr("/run/.../.try-000001/home/ben/.NAME.a1B2c3","user.tag") failed: ... */
		char *path = strchr(x ? x : acl, '"'), *end = path ? strstr(path + 1, x ? "\",\"" : "\"") : NULL, *tag = x && end ? end + 3 : NULL;
		char *in = path ? strstr(path, "/.try-") : NULL;
		if (end)
			*end = 0;
		if (tag)
			tag[strcspn(tag, "\"")] = 0;
		path = in && strchr(in + 1, '/') ? strchr(in + 1, '/') + 1 : path ? path + 1 : l;
		char *base = strrchr(path, '/') ? strrchr(path, '/') + 1 : path, *dot = strrchr(base, '.');
		if (base[0] == '.' && dot && dot > base && strlen(dot) == 7) {     /* (the name it has while it's copied) */
			*dot = 0;
			memmove(base, base + 1, strlen(base));
		}
		problem(problems, "%s: the file was copied, but not its %s%s, which is too big for the backup disk's format.", path,
			tag ? "tag " : "list of who may use it", tag ? tag : "");
	} else
		problem(problems, "%s", strncmp(l, "rsync: ", 7) ? l : l + 7);
}

/* Runs rsync, IN its standard input (-1: nothing), its words read as they come. Its exit status; or, stopped by tick(), minus
 * the status to stop with. */
/* rsync follows links by itself, reading where they lead (3.5 does, whatever the disk's mount says), and a person can have
 * a folder now where an old backup of theirs has a link, or swap one for the other while it runs. So root's rsync, for
 * somebody's home folder, has a root of its own: the programs, that home folder, and of the backups' folder only what's
 * that person's in the backups it links to. All at their usual places, so nothing's named differently; and all but the
 * backup disk read-only. A link can lead to nothing but what's theirs. (One mount of the disk, with the rest of it covered:
 * between two there'd be no hard links.) */
static struct {
	int on, mac;
	const char *home, *to, *dir, *prev;
	const Strs *tries;
} alone;

static int bind_ro(const char *from, const char *to)
{
	return mount(from, to, NULL, MS_BIND, NULL) || mount(NULL, to, NULL, MS_BIND | MS_REMOUNT | MS_RDONLY | MS_NOSUID | MS_NODEV, NULL);
}

/* Cover all that's in the folder AT but KEEP's names */
static int cover(const char *at, const char *const *keep, int n)
{
	int fd = open(at, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW), r = 0;
	DIR *d = fd < 0 ? NULL : fdopendir(fd);
	struct dirent *e;
	if (!d) {
		if (fd >= 0)
			close(fd);
		return -1;
	}
	for (errno = 0; !r && (e = readdir(d)); errno = 0) {
		struct stat st;
		int kept = !strcmp(e->d_name, ".") || !strcmp(e->d_name, "..");
		for (int i = 0; i < n && !kept; i++)
			kept = keep[i] && !strcmp(keep[i], e->d_name);
		if (kept)
			continue;
		if (fstatat(fd, e->d_name, &st, AT_SYMLINK_NOFOLLOW)) {
			r = -1;
		} else if (!S_ISLNK(st.st_mode)) {      /* (a link leads somewhere in here, or nowhere) */
			char *p = xasprintf("%s/%s", at, e->d_name);
			r = mount(S_ISDIR(st.st_mode) ? "/.none/d" : "/.none/f", p, NULL, MS_BIND, NULL);
			free(p);
		}
	}
	if (errno)
		r = -1;
	closedir(d);
	return r;
}

/* In the child that becomes rsync */
static int alone_enter(void)
{
	static const char *const programs[] = {"/usr", "/bin", "/sbin", "/lib", "/lib32", "/lib64", "/etc/ld.so.cache", "/dev/null"};
	char mac[PATH_MAX], fd[40], link[PATH_MAX], *home = xstrdup(alone.home), *p;
	const char *new = RUN_DIR "/alone";
	snprintf(fd, sizeof fd, "/proc/self/fd/%d", alone.mac);
	ssize_t n = readlink(fd, mac, sizeof mac - 1);
	if (n <= 0 || mac[0] != '/')
		return -1;
	mac[n] = 0;
	while ((n = (ssize_t)strlen(home)) > 1 && home[n - 1] == '/')
		home[n - 1] = 0;
	mkdirs(new, 0700);
	if (unshare(CLONE_NEWNS) || mount(NULL, "/", NULL, MS_REC | MS_PRIVATE, NULL) || mount("none", new, "tmpfs", MS_NOSUID | MS_NODEV, "size=1m,mode=755"))
		return -1;
	for (size_t i = 0; i < sizeof programs / sizeof *programs; i++) {
		struct stat st;
		if (lstat(programs[i], &st))
			continue;
		p = xasprintf("%s%s", new, programs[i]);
		*strrchr(p, '/') = 0;
		mkdirs(p, 0755);
		p[strlen(p)] = '/';
		if (S_ISLNK(st.st_mode)) {
			if ((n = readlink(programs[i], link, sizeof link - 1)) <= 0)
				return -1;
			link[n] = 0;
			if (symlink(link, p))
				return -1;
		} else if (S_ISDIR(st.st_mode)) {
			if (mkdir(p, 0755) || bind_ro(programs[i], p))
				return -1;
		} else if (S_ISCHR(st.st_mode)) {       /* (it has to stay a device) */
			int f = open(p, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
			if (f < 0 || close(f) || mount(programs[i], p, NULL, MS_BIND, NULL))
				return -1;
		} else {
			int f = open(p, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
			if (f < 0 || close(f) || bind_ro(programs[i], p))
				return -1;
		}
		free(p);
	}
	char *to = xasprintf("%s%s", new, home), *at = xasprintf("%s%s", new, mac), *none = xasprintf("%s/.none", new), *empty = xasprintf("%s/.none/f", new);
	if (mkdirs(to, 0755) || bind_ro(home, to) || mkdirs(at, 0700) || mount(mac, at, NULL, MS_BIND, NULL) || mkdir(none, 0755))
		return -1;
	int f = open(empty, O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
	p = xasprintf("%s/.none/d", new);
	if (f < 0 || close(f) || mkdir(p, 0700))
		return -1;
	/* (the old root ends up on top of the new one, and is let go) */
	if (chdir(new) || syscall(SYS_pivot_root, ".", ".") || umount2(".", MNT_DETACH) || chdir("/"))
		return -1;

	/* The backups' folder: this backup and those it links to; in them, this person's home folder alone */
	int k = 0;
	const char **keep = xrealloc(NULL, (size_t)(alone.tries->n + 2) * sizeof *keep);
	keep[k++] = alone.dir;
	if (alone.prev)
		keep[k++] = alone.prev;
	for (int i = 0; i < alone.tries->n; i++)
		keep[k++] = alone.tries->v[i];
	char *who = xstrdup(alone.to + strlen("home/"));
	who[strcspn(who, "/")] = 0;
	const char *const homes[] = {"home"}, *const whose[] = {who};
	if (cover(mac, keep, k))
		return -1;
	for (int i = 0; i < k; i++) {
		struct stat st;
		char *s = xasprintf("%s/%s", mac, keep[i]), *h = xasprintf("%s/home", s);
		if (!lstat(s, &st) && S_ISDIR(st.st_mode) && (cover(s, homes, 1) || (!lstat(h, &st) && S_ISDIR(st.st_mode) && cover(h, whose, 1))))
			return -1;
		free(s);
		free(h);
	}
	return chdir(mac);
}

int rsync_run(char **argv, int in, const char *prefix, FILE *sums, Strs *problems, int *full)
{
	int o[2], e[2];
	if (pipe2(o, O_CLOEXEC) || pipe2(e, O_CLOEXEC))
		return 14;
	pid_t me = getpid(), pid = fork();
	if (pid < 0)
		return 14;
	if (!pid) {
		setpgid(0, 0);
		prctl(PR_SET_PDEATHSIG, SIGTERM);
		if (getppid() != me)
			_exit(20);
		signal(SIGTERM, SIG_DFL);
		signal(SIGINT, SIG_DFL);
		signal(SIGPIPE, SIG_DFL);
		dup2(in >= 0 ? in : open("/dev/null", O_RDONLY), 0);
		dup2(o[1], 1);
		dup2(e[1], 2);
		if (lock_fd >= 0)
			fcntl(lock_fd, F_SETFD, 0);
		if (alone.on && alone_enter()) {
			fprintf(stderr, "can't keep to one home folder: %s\n", strerror(errno));
			_exit(14);
		}
		execv("/usr/bin/rsync", argv);
		_exit(14);
	}
	setpgid(pid, pid);
	job_child = pid;
	close(o[1]);
	close(e[1]);
	struct pollfd p[2] = {{o[0], POLLIN, 0}, {e[0], POLLIN, 0}};
	char *line[2] = {NULL, NULL};
	size_t len[2] = {0, 0}, cap[2] = {0, 0};
	int open_ = 2, why = 0, st = 20 << 8;     /* (until it has said how it ended) */
	double asked = 0;
	while (open_) {
		int r = poll(p, 2, 1000);
		for (int i = 0; r > 0 && i < 2; i++) {
			char b[8192];
			if (p[i].fd < 0 || !p[i].revents)
				continue;
			ssize_t n = read(p[i].fd, b, sizeof b);
			if (n < 0 && errno == EINTR)
				continue;
			if (n <= 0) {
				p[i].fd = -1;
				open_--;
				continue;
			}
			for (ssize_t j = 0; j < n; j++) {
				if (len[i] + 2 > cap[i])
					line[i] = xrealloc(line[i], cap[i] = cap[i] ? cap[i] * 2 : 512);
				if (b[j] != '\n' && b[j] != '\r') {
					line[i][len[i]++] = b[j];
					continue;
				}
				line[i][len[i]] = 0;
				if (len[i] && !i)
					rsync_said(line[i], prefix, sums, full);
				else if (len[i])
					rsync_complained(line[i], problems, full);
				len[i] = 0;
			}
		}
		if (!why)
			why = tick();
		if ((why || *full) && !asked) {
			kill(-pid, SIGTERM);
			asked = now_s();
		} else if (asked && now_s() - asked > 10) {
			kill(-pid, SIGKILL);
			if (now_s() - asked > 20)
				break;         /* (stuck in the kernel on a disk that's gone) */
		}
	}
	close(o[0]);
	close(e[0]);
	free(line[0]);
	free(line[1]);
	for (int i = 0; waitpid(pid, &st, open_ ? WNOHANG : 0) < 0 && errno == EINTR && i < 100; i++)
		;
	job_child = 0;
	if (why)
		return -why;
	return WIFEXITED(st) ? WEXITSTATUS(st) : 20;
}

/* ---- reading files ---- */

/* A file's MD5. fresh: from the disk, not from memory. */
int hash_file(int dir, const char *path, unsigned char md5[16], long long *size, int fresh)
{
	static unsigned char *buf;
	enum { N = 256 * 1024 };
	int fd = open_beneath(dir, path, O_RDONLY | O_NONBLOCK | O_NOATIME);
	if (fd < 0 && errno == EPERM)
		fd = open_beneath(dir, path, O_RDONLY | O_NONBLOCK);
	struct stat st;
	if (fd < 0)
		return -1;
	if (fstat(fd, &st) || !S_ISREG(st.st_mode)) {
		close(fd);
		errno = EINVAL;
		return -1;
	}
	if (!buf)
		buf = xmalloc(N);
	if (fresh)
		posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
	posix_fadvise(fd, 0, 0, POSIX_FADV_SEQUENTIAL);
	MD5 m;
	md5_init(&m);
	ssize_t n;
	long long got = 0, dropped = 0;
	int r = 0;
	while ((n = read(fd, buf, N)) > 0 || (n < 0 && errno == EINTR)) {
		if (n < 0)
			continue;
		md5_add(&m, buf, (size_t)n);
		got += n;
		job_bytes += (unsigned long long)n;
		if (got - dropped > 8 << 20) {   /* (leave the memory to whatever's being used) */
			posix_fadvise(fd, dropped, got - dropped, POSIX_FADV_DONTNEED);
			dropped = got;
		}
		if (tick()) {
			errno = EINTR;
			r = -1;
			break;
		}
	}
	if (n < 0)
		r = -1;
	int e = errno;
	if (fresh)
		posix_fadvise(fd, dropped, 0, POSIX_FADV_DONTNEED);
	close(fd);
	errno = e;
	md5_end(&m, md5);
	if (size)
		*size = got;
	return r;
}

/* ---- settling: every file accounted for, every new one read back, and the manifest written ---- */

typedef struct { char *from, *to; User *user; int top; } Source;   /* "/home/aroha/", "home/aroha/", and the first one open */

typedef struct {
	int mac;                       /* the Mac's folder on the disk */
	const char *prev;              /* the last backup's name, or NULL */
	Strs tries;                    /* the ones cut short, newest first */
	Source *src;
	int nsrc;
	const Keys *conf;
	User *users;
	int nusers;
	char missing[300];             /* whose home folders weren't there */
	char done[32];                 /* the finished backup's name */
	unsigned long long files, bytes, new_bytes;
	int problems;
} Job;

typedef struct {
	int dir, prev;                 /* .try-N, and the last backup (or -1) */
	Manifest was;
	int was_state;
	FILE *out;
	MD5 sum;
	InoMap *known;
	Strs *problems, recopy, damaged;
	const Source *src;
	int nsrc;
	unsigned long long lines, files, bytes, new_bytes, todo;
	int stop, full, round;
} Settle;

static const Source *source_of(const Source *src, int n, const char *path)
{
	for (int i = 0; i < n; i++)
		if (!strncmp(path, src[i].to, strlen(src[i].to)))
			return src + i;
	return NULL;
}

static int is_other(const struct stat *now, const struct stat *copy)
{
	return now->st_size != copy->st_size || now->st_mtim.tv_sec != copy->st_mtim.tv_sec ||
	       (!coarse_times && now->st_mtim.tv_nsec != copy->st_mtim.tv_nsec);
}

/* Has the Mac's file another size or date now than its copy (ST) was given? Not if it's gone. */
static int written_since(const Source *src, const char *path, const struct stat *st)
{
	const char *in = src ? path + strlen(src->to) : "";
	int o = src && *in ? open_beneath(src->top, in, O_PATH) : -1;
	struct stat p;
	int r = o >= 0 && !fstat(o, &p) && S_ISREG(p.st_mode) && is_other(&p, st);
	if (o >= 0)
		close(o);
	return r;
}

static void manifest_line(Settle *s, char type, const unsigned char *md5, long long size, const char *path)
{
	char hex[33] = "-", *p = path_escape(path);
	if (md5)
		md5_hex(md5, hex);
	char *l = xasprintf("%c %s %lld %s\n", type, hex, size, p);
	md5_add(&s->sum, l, strlen(l));
	if (fputs(l, s->out) < 0 && errno == ENOSPC)
		s->full = 1;
	s->lines++;
	free(l);
	free(p);
}

/* What the last backup's manifest says about PATH: 1 and its MD5 */
static int was_md5(Settle *s, const char *path, unsigned char md5[16])
{
	int c = -1;
	while (s->was_state == 1 && (c = path_order(s->was.path, path)) < 0)
		s->was_state = manifest_next(&s->was);
	if (s->was_state != 1 || c || s->was.type != 'f')
		return 0;
	memcpy(md5, s->was.md5, 16);
	return 1;
}

static int listed(const Strs *l, const char *path)
{
	for (int i = 0; i < l->n; i++)
		if (!strcmp(l->v[i], path))
			return 1;
	return 0;
}

static void settle_file(Settle *s, const char *path, const struct stat *st)
{
	unsigned char md5[16], got[16];
	struct stat p;
	s->files++;
	s->bytes += (unsigned long long)st->st_size;
	int same = s->prev >= 0 && !fstatat(s->prev, path, &p, AT_SYMLINK_NOFOLLOW) && p.st_ino == st->st_ino;
	if (same && s->damaged.n && listed(&s->damaged, path)) {
		strs_push(&s->recopy, xstrdup(path));    /* (what it was linked to has gone bad since) */
		return;
	}
	if (same && was_md5(s, path, md5)) {
		manifest_line(s, 'f', md5, st->st_size, path);
		return;
	}
	InoSum *k = ino_get(s->known, st->st_ino);
	if (k && k->checked) {
		manifest_line(s, 'f', k->md5, st->st_size, path);
		return;
	}
	if (k && k->stale && !s->round) {        /* (it has other names: all of them together, or they'd not be one file any more) */
		strs_push(&s->recopy, xstrdup(path));
		return;
	}
	s->new_bytes += (unsigned long long)st->st_size;
	int bad = hash_file(s->dir, path, got, NULL, 1);
	if (bad && (s->stop = tick()))
		return;
	if (s->todo && (double)job_bytes / (double)s->todo <= 1)
		job_fraction = (double)job_bytes / (double)s->todo;
	if (!bad && !k) {
		/* Linked from a backup cut short, or copied here without rsync saying what it read: ask the Mac. */
		const Source *src = source_of(s->src, s->nsrc, path);
		const char *in = src ? path + strlen(src->to) : "";
		char *orig = src ? xasprintf("%s%s", src->from, in) : xstrdup("");
		int o = src && *in ? open_beneath(src->top, in, O_PATH) : -1;
		if (o >= 0 && !fstat(o, &p) && S_ISREG(p.st_mode)) {
			unsigned long long b = job_bytes;
			if (is_other(&p, st))            /* (written to since: there's nothing to check this one by) */
				bad = !s->round;
			else if (!hash_file(src->top, in, md5, NULL, 0))
				bad = !!memcmp(md5, got, 16);
			else if ((s->stop = tick()))
				bad = 0;
			else
				problem(s->problems, "%s couldn't be read again to check its copy: %s", orig, strerror(errno));
			job_bytes = b;
		}
		if (o >= 0)
			close(o);
		free(orig);
		if (s->stop)
			return;
	} else if (!bad) {
		bad = !!memcmp(k->md5, got, 16);
	}
	if (bad) {
		say("not the same on the backup disk: %s", path);
		strs_push(&s->recopy, xstrdup(path));
		return;
	}
	ino_put(s->known, st->st_ino, got)->checked = 1;
	manifest_line(s, 'f', got, st->st_size, path);
}

static int by_name(const void *a, const void *b)
{
	return strcmp(*(char *const *)a, *(char *const *)b);
}

static void settle_in(Settle *s, const char *path)
{
	int fd = openat(s->dir, path, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	DIR *d = fd < 0 ? NULL : fdopendir(fd);
	struct dirent *e;
	Strs names = {0};
	if (!d)
		problem(s->problems, "%s couldn't be read back: %s", path, strerror(errno));
	while (d && (errno = 0, e = readdir(d)))
		if (strcmp(e->d_name, ".") && strcmp(e->d_name, ".."))
			strs_push(&names, xstrdup(e->d_name));
	if (d && errno)
		problem(s->problems, "%s couldn't be read back: %s", path, strerror(errno));
	if (d)
		closedir(d);
	if (names.n)
		qsort(names.v, (size_t)names.n, sizeof *names.v, by_name);
	for (int i = 0; i < names.n && !s->stop && !s->full; i++) {
		char *p = xasprintf("%s/%s", path, names.v[i]);
		struct stat st;
		if (fstatat(s->dir, p, &st, AT_SYMLINK_NOFOLLOW)) {
			problem(s->problems, "%s couldn't be read back: %s", p, strerror(errno));
		} else if (S_ISDIR(st.st_mode)) {
			manifest_line(s, 'd', NULL, 0, p);
			settle_in(s, p);
		} else if (S_ISREG(st.st_mode)) {
			settle_file(s, p, &st);
		} else if (S_ISLNK(st.st_mode)) {
			static char t[PATH_MAX];       /* (not on the stack: folders can go two thousand deep) */
			unsigned char h[16];
			MD5 m;
			ssize_t n = readlinkat(s->dir, p, t, sizeof t);
			md5_init(&m);
			md5_add(&m, t, n > 0 ? (size_t)n : 0);
			md5_end(&m, h);
			manifest_line(s, 'l', h, n > 0 ? n : 0, p);
		} else {
			manifest_line(s, 'o', NULL, 0, p);
		}
		free(p);
		if (!(i & 63) && !s->stop)
			s->stop = tick();
	}
	strs_free(&names);
}

/* DIR/sums, from OFFSET on, a line for each file rsync copied: what it read, into KNOWN by inode. With CHANGED, the ones that have been
 * written to since it looked at them, whose copy can be part of one writing and part of the next, go there; or if they have other names
 * too, they're marked stale in KNOWN. Where the lines end. */
static long sums_load(int mac, const char *dir, long offset, InoMap *known, unsigned long long *bytes, const Job *j, Strs *changed)
{
	char *p = xasprintf("%s/sums", dir), *line = NULL;
	int fd = openat(mac, p, O_RDONLY | O_CLOEXEC | O_NOFOLLOW), d = openat(mac, dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
	FILE *f = fd < 0 ? NULL : fdopen(fd, "r");
	size_t cap = 0;
	ssize_t n;
	if (f)
		fseek(f, offset, SEEK_SET);
	while (f && d >= 0 && (n = getline(&line, &cap, f)) > 0 && line[n - 1] == '\n') {
		unsigned char md5[16];
		struct stat st;
		offset += n;
		line[n - 1] = 0;
		if (strlen(line) < 34 || md5_unhex(line, md5) || line[32] != ' ')
			continue;
		path_unescape(line + 33);
		if (!safe_rel(line + 33) || fstatat(d, line + 33, &st, AT_SYMLINK_NOFOLLOW) || !S_ISREG(st.st_mode))
			continue;
		InoSum *k = ino_put(known, st.st_ino, md5);
		if (bytes)
			*bytes += (unsigned long long)st.st_size;
		if (changed && written_since(source_of(j->src, j->nsrc, line + 33), line + 33, &st)) {
			if (st.st_nlink > 1)
				k->stale = 1;
			else
				strs_push(changed, xstrdup(line + 33));
		}
		if (changed && tick())
			break;
	}
	if (f)
		fclose(f);
	if (d >= 0)
		close(d);
	free(line);
	free(p);
	return offset;
}

static void lines_load(int dir, const char *path, Strs *out)
{
	int fd = openat(dir, path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
	FILE *f = fd < 0 ? NULL : fdopen(fd, "r");
	char *line = NULL;
	size_t cap = 0;
	ssize_t n;
	while (f && (n = getline(&line, &cap, f)) > 0) {
		if (line[n - 1] == '\n')
			line[n - 1] = 0;
		path_unescape(line);
		strs_push(out, xstrdup(line));
	}
	free(line);
	if (f)
		fclose(f);
}

/* The lines (raw), escaped, synced, in a file of their own */
static int lines_save(int dir, const char *path, const Strs *l, int raw)
{
	int fd = openat(dir, path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
	FILE *f = fd < 0 ? NULL : fdopen(fd, "w");
	for (int i = 0; f && i < l->n; i++) {
		char *p = raw ? path_escape(l->v[i]) : xstrdup(l->v[i]);
		fprintf(f, "%s\n", p);
		free(p);
	}
	int bad = !f || fflush(f) || ferror(f) || fsync(fd);
	int e = errno;
	if (f)
		fclose(f);
	errno = e;
	return bad ? -1 : 0;
}

/* ---- one try ---- */

static int same_file(const struct stat *a, const struct stat *b)
{
	return a->st_dev == b->st_dev && a->st_ino == b->st_ino;
}

const char *const system_paths[SYSTEM_PATHS] = {"/etc", "/usr/local", "/var/lib/portage", "/var/lib/iwd", "/var/lib/bluetooth",
					   "/var/spool/cron", "/var/lib/g4linux"};

/* Does the backup disk keep times finer than a second? (Some older ext3 and ext4 disks can't.) If it does, rsync
 * compares them so too: a file changed twice within a second is still a change. */
static void times_probe(int mac)
{
	struct timespec t[2] = {{1000000000, 123456789}, {1000000000, 123456789}};
	struct stat st;
	int fd = openat(mac, ".check", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
	coarse_times = fd >= 0 && !futimens(fd, t) && !fstat(fd, &st) && st.st_mtim.tv_nsec != t[1].tv_nsec;
	if (fd >= 0)
		close(fd);
	unlinkat(mac, ".check", 0);
}

/* rsync's arguments for one source. need: only say how much there is to copy. files: just these. */
static void rsync_args(Strs *a, const Job *j, const Source *s, const char *dir, int leave_out, int files, int need)
{
	static const char *const common[] = {"rsync", "-aHAXx", "--numeric-ids", "--sparse", "--open-noatime", "--checksum-choice=md5",
					     "--no-inc-recursive", "--outbuf=L", "--from0"};
	for (size_t i = 0; i < sizeof common / sizeof *common; i++)
		strs_add(a, "%s", common[i]);
	strs_add(a, "--modify-window=%d", coarse_times ? 0 : -1);
	char here[PATH_MAX] = "", fd[40];     /* (rsync can't name a place from a folder that isn't there yet) */
	snprintf(fd, sizeof fd, "/proc/self/fd/%d", j->mac);
	ssize_t len = need ? readlink(fd, here, sizeof here - 1) : 0;
	here[len > 0 ? len : 0] = 0;
	if (need) {
		strs_add(a, "-n");
		strs_add(a, "--stats");
		strs_add(a, "--out-format==%%i %%n");
	} else {
		strs_add(a, "--info=progress2");
		strs_add(a, "--out-format==%%C=%%n");
	}
	if (leave_out >= 0)
		strs_add(a, "--exclude-from=-");
	if (files >= 0) {
		strs_add(a, "--files-from=-");
	} else {
		/* (where a link is made from: named from the folder copied into) */
		const char *up = need ? here : s->user ? "../../.." : "../..";
		struct stat st;
		for (int i = -1; i < j->tries.n; i++) {
			const char *from = i < 0 ? j->prev : j->tries.v[i];
			char *p = from ? xasprintf("%s/%s", from, s->to) : NULL;
			if (p && strcmp(from, dir) && !fstatat(j->mac, p, &st, AT_SYMLINK_NOFOLLOW) && S_ISDIR(st.st_mode))
				strs_add(a, "--link-dest=%s/%s", up, p);
			free(p);
		}
	}
	if (s->user || files >= 0) {
		strs_add(a, "%s", s->from);
	} else {
		strs_add(a, "-R");
		/* (an update that was cut off as its files changed places is for this Mac as it is at this moment, not for the one it's brought back to) */
		strs_add(a, "--exclude=/var/lib/g4linux/image*");
		for (size_t i = 0; i < SYSTEM_PATHS; i++) {
			struct stat st;
			char *p = xasprintf("%s%s", P(""), system_paths[i]);
			if (!lstat(p, &st))
				strs_add(a, "%s/.%s", P(""), system_paths[i]);
			free(p);
		}
	}
	strs_add(a, "%s/%s", dir, s->to);
}

/* The next rsync is for this home folder, and gets to see nothing else (the system's settings aren't all root's: portage's home, polkit's rules. But rsync follows no link that's
 * neither root's nor its own, and nobody else can make one of root's there) */
static void alone_for(const Job *j, const Source *s, const char *dir)
{
	alone.on = s->user != NULL;
	alone.mac = j->mac;
	alone.home = s->from;
	alone.to = s->to;
	alone.dir = dir;
	alone.prev = j->prev;
	alone.tries = &j->tries;
}

/* What a file takes up: its blocks, so not the holes in it */
static unsigned long long held(const struct stat *st, unsigned long long block)
{
	unsigned long long size = ((unsigned long long)st->st_size + block - 1) / block * block, blocks = (unsigned long long)st->st_blocks * 512;
	return !st->st_size ? 0 : !blocks ? block : blocks < size ? (blocks + block - 1) / block * block : size;
}

/* "1,234" */
static unsigned long long commas(const char *c)
{
	unsigned long long n = 0;
	for (; *c == ' ' || *c == ',' || (*c >= '0' && *c <= '9'); c++)
		if (*c >= '0' && *c <= '9')
			n = n * 10 + (unsigned)(*c - '0');
	return n;
}

/* How much is still to copy, in bytes on the disk and in places for files: what rsync says it would do, and what
 * each of those files really takes up */
static unsigned long long still_to_copy(const Job *j, const char *dir, unsigned long long *files)
{
	struct statvfs v;
	unsigned long long sum = 0, block = !fstatvfs(j->mac, &v) && v.f_frsize ? v.f_frsize : 4096;
	*files = 0;
	for (int i = 0; i < j->nsrc; i++) {
		Strs a = {0};
		int out = j->src[i].user ? leave_out_file(j->src[i].user) : -1, p[2];
		rsync_args(&a, j, j->src + i, dir, out, -1, 1);
		alone_for(j, j->src + i, dir);
		if (pipe2(p, O_CLOEXEC))
			return 0;
		pid_t pid = fork();
		if (!pid) {
			dup2(p[1], 1);
			if (out >= 0)
				dup2(out, 0);
			int null = open("/dev/null", O_WRONLY);
			dup2(null, 2);
			if (!alone.on || !alone_enter())
				execv("/usr/bin/rsync", a.v);
			_exit(14);
		}
		close(p[1]);
		FILE *f = fdopen(p[0], "r");
		char *l = NULL, *c;
		size_t cap = 0;
		ssize_t n;
		while (f && (n = getline(&l, &cap, f)) > 0) {
			if (l[n - 1] == '\n')
				l[n - 1] = 0;
			if (l[0] == '=') {      /* =>f+++++++++ NAME */
				struct stat st;
				if (l[2] != 'f' || (l[1] != '>' && l[1] != '<') || !(c = strchr(l, ' ')))
					continue;
				rsync_unescape(++c);
				int o = open_beneath(j->src[i].top, c, O_PATH);
				if (o >= 0 && !fstat(o, &st))
					sum += held(&st, block);
				if (o >= 0)
					close(o);
				++*files;
			} else if (!strncmp(l, "Number of files:", 16)) {
				/* (every folder is a new one; everything has a name in one) */
				unsigned long long dirs = (c = strstr(l, "dir: ")) ? commas(c + 5) : 0;
				sum += dirs * block + commas(l + 16) * 64;
				*files += dirs;
			}
		}
		free(l);
		if (f)
			fclose(f);
		if (pid > 0)
			waitpid(pid, NULL, 0);
		if (out >= 0)
			close(out);
		strs_free(&a);
	}
	return sum;
}

/* rsync's exit status as one of ours. 23 and 24: some files couldn't be read, or went as it looked. Any other is kept in
 * odd_end: what the reason was, it doesn't always get to say. */
static int odd_end;

static int rsync_verdict(int r, int full, int mac)
{
	if (r < 0)
		return -r;
	if (full)
		return X_FULL;
	if (disk_gone() || !disk_alive(mac))
		return X_NODISK;
	if (r == 0 || r == 23 || r == 24)
		return 0;
	odd_end = r;
	return X_FAIL;
}

/* These files, once more. wrong: what's there isn't right, though its size and date are, so it goes first; else it's kept until the new
 * one is whole. */
static int copy_again(const Job *j, const char *dir, int fd, const Strs *which, int wrong, FILE *sums, Strs *problems, int *full)
{
	int r = 0;
	for (int i = 0; i < j->nsrc && !r; i++) {
		int list = memfd_create("again", MFD_CLOEXEC), n = 0;
		size_t pre = strlen(j->src[i].to);
		for (int k = 0; k < which->n; k++)
			if (!strncmp(which->v[k], j->src[i].to, pre)) {
				if (wrong)
					unlinkat(fd, which->v[k], 0);
				/* ("./": rsync takes a line that begins with # or ; for a remark, --from0 or not. And so the folder itself gets its
				 * time back, which taking things out of it has changed; "." alone would bring every file there is in it) */
				if (write_all(list, "./", 2) || write_all(list, which->v[k] + pre, strlen(which->v[k] + pre) + 1))
					r = X_FAIL;
				n++;
			}
		lseek(list, 0, SEEK_SET);
		if (n && !r) {
			Strs a = {0};
			rsync_args(&a, j, j->src + i, dir, -1, list, 0);
			alone_for(j, j->src + i, dir);
			once_more = !wrong;
			int x = rsync_run(a.v, list, j->src[i].to, sums, problems, full);
			once_more = 0;
			strs_free(&a);
			r = rsync_verdict(x, *full, j->mac);
		}
		close(list);
	}
	return r;
}

static int attempt(Job *j)
{
	char dir[32];
	unsigned long seq = next_seq(j->mac);
	snprintf(dir, sizeof dir, ".try-%06lu", seq);
	Strs problems = {0};
	InoMap known = {0};
	int r = X_FAIL, full = 0, fd = -1, sfd;
	FILE *sums = NULL;
	time_t began = wall();
	job_files = job_bytes = 0;
	job_state("copying");
	if (mkdirat(j->mac, dir, 0755) || (fd = open_ours(j->mac, dir)) < 0 ||
	    fchmod(fd, 0755) || mkdirat(fd, "home", 0755) || fchmodat(fd, "home", 0755, 0) ||
	    (sfd = openat(fd, "sums", O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600)) < 0 || !(sums = fdopen(sfd, "w"))) {
		r = errno == ENOSPC ? X_FULL : disk_alive(j->mac) ? X_FAIL : X_NODISK;
		if (r == X_FAIL)
			complain("Can't write to the backup disk: %s", strerror(errno));
		goto out;
	}
	setvbuf(sums, NULL, _IOLBF, 0);
	unsigned long long todo = 0;
	for (int i = 0; i < j->tries.n; i++)
		sums_load(j->mac, j->tries.v[i], 0, &known, &todo, NULL, NULL);

	if (fchdir(j->mac))
		goto out;
	homes_check(j->users, j->nusers, j->mac, &problems, j->missing, sizeof j->missing);
	for (int i = 0; i < j->nsrc; i++) {
		Strs a = {0};
		char *to = xasprintf("%s/%s", dir, j->src[i].to);
		int out = j->src[i].user ? leave_out_file(j->src[i].user) : -1;
		mkdirat(j->mac, to, 0755);
		rsync_args(&a, j, j->src + i, dir, out, -1, 0);
		alone_for(j, j->src + i, dir);
		job_fraction = 0;
		int e = rsync_run(a.v, out, j->src[i].to, sums, &problems, &full);
		strs_free(&a);
		free(to);
		if (out >= 0)
			close(out);
		if ((r = rsync_verdict(e, full, j->mac)))
			goto out;
	}

	/* A file that was written to as it was copied (a database, a letter that's just been saved) is copied again, in one
	 * piece. One that never stops changing, twice; then it's as good as it gets. */
	long at = 0;
	for (int round = 0; round < 2; round++) {
		Strs changed = {0};
		if (fflush(sums) || ferror(sums)) {
			r = errno == ENOSPC ? X_FULL : X_NODISK;
			goto out;
		}
		at = sums_load(j->mac, dir, at, &known, NULL, j, &changed);
		if (changed.n)
			say("%d file(s) changed while they were being copied: once more", changed.n);
		if (!(r = tick()) && changed.n)
			r = copy_again(j, dir, fd, &changed, 0, sums, &problems, &full);
		int none = !changed.n;
		strs_free(&changed);
		if (r)
			goto out;
		if (none)
			break;
	}

	/* Everything on the disk, then each new file read back from it. */
	job_state("checking");
	if (fflush(sums) || ferror(sums) || syncfs(j->mac)) {
		r = errno == ENOSPC ? X_FULL : X_NODISK;
		goto out;
	}
	at = sums_load(j->mac, dir, 0, &known, &todo, NULL, NULL);
	Settle s;
	for (int round = 0;; round++) {
		memset(&s, 0, sizeof s);
		s.dir = fd;
		s.prev = -1;
		s.known = &known;
		s.problems = &problems;
		s.src = j->src;
		s.nsrc = j->nsrc;
		s.todo = todo;
		s.round = round;
		job_bytes = 0;
		if (j->prev) {
			s.prev = open_ours(j->mac, j->prev);
			s.was_state = manifest_open(&s.was, s.prev, "manifest") ? -1 : manifest_next(&s.was);
			lines_load(s.prev, "damaged", &s.damaged);
		}
		int m = openat(fd, "manifest", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
		s.out = m < 0 ? NULL : fdopen(m, "w");
		md5_init(&s.sum);
		if (s.out) {
			settle_in(&s, "home");
			struct stat st;
			if (!s.stop && !fstatat(fd, "system", &st, AT_SYMLINK_NOFOLLOW))
				settle_in(&s, "system");
			unsigned char d[16];
			char hex[33];
			md5_end(&s.sum, d);
			md5_hex(d, hex);
			fprintf(s.out, "end %llu %s\n", s.lines, hex);
		}
		int bad = !s.out || fflush(s.out) || ferror(s.out) || fsync(fileno(s.out)), e = errno;
		if (s.out)
			fclose(s.out);
		manifest_close(&s.was);
		strs_free(&s.damaged);
		if (s.prev >= 0)
			close(s.prev);
		r = s.stop ? s.stop : bad || s.full ? (e == ENOSPC || s.full ? X_FULL : X_NODISK) : 0;
		if (r || !s.recopy.n) {
			strs_free(&s.recopy);
			if (r)
				goto out;
			break;
		}
		if (round == 2 || !disk_alive(j->mac)) {
			r = round == 2 ? X_DAMAGED : X_NODISK;
			strs_free(&s.recopy);
			goto out;
		}
		/* Copy those again, as new files: what they were linked to is left as it is. */
		say("copying %d file(s) again", s.recopy.n);
		r = copy_again(j, dir, fd, &s.recopy, 1, sums, &problems, &full);
		strs_free(&s.recopy);
		if (!r && (fflush(sums) || syncfs(j->mac)))
			r = errno == ENOSPC ? X_FULL : X_NODISK;
		if (r)
			goto out;
		at = sums_load(j->mac, dir, at, &known, NULL, NULL, NULL);
	}

	/* What else someone (or a new Mac) needs to know about it; then its real name, last of all. */
	job_state("finishing");
	if (j->prev) {
		char *p = xasprintf("%s/info", j->prev);
		Keys was;
		if (!keys_read_at(j->mac, p, &was) && keys_num(&was, "files", 0) > 100 && s.files * 2 < (unsigned long long)keys_num(&was, "files", 0))
			problem(&problems, "This backup has far fewer files than the one before it: %llu, and it had %lld.", s.files,
				keys_num(&was, "files", 0));
		keys_free(&was);
		free(p);
	}
	Strs acc = {0};
	int system = 0;
	for (int i = 0; i < j->nsrc; i++)
		if (j->src[i].user) {
			User *u = j->src[i].user;
			strs_add(&acc, "%s:%u:%u:%s", u->login, (unsigned)u->uid, (unsigned)u->gid, u->name);
		} else {
			system = 1;
		}
	struct tm tm;
	char when[32] = "1970-01-01_00-00-00", host[256] = "";
	if (localtime_r(&began, &tm) && tm.tm_year + 1900 >= 1000 && tm.tm_year + 1900 <= 9999)
		strftime(when, sizeof when, "%Y-%m-%d_%H-%M-%S", &tm);
	gethostname(host, sizeof host - 1);
	Keys k = {0};
	keys_set(&k, "format", "1");
	keys_set(&k, "time", "%lld", (long long)began);
	keys_set(&k, "host", "%s", host);
	keys_set(&k, "files", "%llu", s.files);
	keys_set(&k, "bytes", "%llu", s.bytes);
	keys_set(&k, "new-bytes", "%llu", s.new_bytes);
	keys_set(&k, "problems", "%d", problems.n);
	keys_set(&k, "system", "%d", system);
	snprintf(j->done, sizeof j->done, "%06lu_%.19s", seq, when);
	int bad = lines_save(fd, "accounts", &acc, 1) || (problems.n && lines_save(fd, "problems", &problems, 0)) ||
		  keys_write_at(fd, "info", &k, 0644) || unlinkat(fd, "sums", 0) || syncfs(j->mac);
	strs_free(&acc);
	keys_free(&k);
	if (!bad && (r = tick()))
		goto out;
	/* What gets a finished backup's name has to be the very folder that was filled and read back, not something put in its
	 * place since. */
	struct stat mine, named;
	int swapped = !bad && (fstat(fd, &mine) || fstatat(j->mac, dir, &named, AT_SYMLINK_NOFOLLOW) || !same_file(&mine, &named));
	if (!bad && !swapped && snap_seq(j->done, NULL) && !renameat(j->mac, dir, j->mac, j->done)) {
		swapped = fstatat(j->mac, j->done, &named, AT_SYMLINK_NOFOLLOW) || !same_file(&mine, &named);
		if (swapped && renameat(j->mac, j->done, j->mac, dir))
			unlinkat(j->mac, j->done, 0);
	} else {
		bad = 1;
	}
	if (swapped) {
		complain("The new backup's folder was replaced while it was being made, so it doesn't count.");
		r = X_FAIL;
		goto out;
	}
	if (bad || fsync(j->mac) || syncfs(j->mac)) {
		r = errno == ENOSPC ? X_FULL : disk_alive(j->mac) ? X_FAIL : X_NODISK;
		if (r == X_FAIL)
			complain("The backup couldn't be finished: %s", strerror(errno));
		goto out;
	}
	j->files = s.files;
	j->bytes = s.bytes;
	j->new_bytes = s.new_bytes;
	j->problems = problems.n;
	mkdirs(STATE_DIR, 0755);
	lines_save(AT_FDCWD, STATE_DIR "/problems", &problems, 0);
	r = 0;
out:
	if (sums)
		fclose(sums);
	if (fd >= 0)
		close(fd);
	strs_free(&problems);
	ino_free(&known);
	return r;
}

/* ---- the Mac's own disk ---- */

static void mac_disk_health(Keys *st)
{
	char *disk = system_disk(), what[200] = "", how[16] = "unknown";
	if (!disk)
		return;
	/* The kernel's own words since it started: reads and writes that failed. */
	int fd = open(P("/dev/kmsg"), O_RDONLY | O_NONBLOCK | O_CLOEXEC), n = 0;
	char b[8192], *io = xasprintf("I/O error, dev %s,", disk), *med = xasprintf("critical medium error, dev %s,", disk);
	ssize_t r;
	while (fd >= 0 && ((r = read(fd, b, sizeof b - 1)) > 0 || (r < 0 && errno == EPIPE))) {
		if (r < 0)
			continue;
		b[r] = 0;
		for (char *l = b; l && *l; l = (l = strchr(l, '\n')) ? l + 1 : NULL) {
			char *e = strchr(l, '\n'), *p = strstr(l, io), *q = strstr(l, med);
			n += (p && (!e || p < e)) || (q && (!e || q < e));
		}
	}
	if (fd >= 0)
		close(fd);
	free(io);
	free(med);
	if (n) {
		strcpy(how, "errors");
		snprintf(what, sizeof what, "%d read or write error%s since this Mac was started", n, n == 1 ? "" : "s");
	}
	/* The disk's own reckoning (SMART); -n standby: never wakes it for this. */
	int p[2];
	const char *smart = P("/usr/sbin/smartctl");
	if (!access(smart, X_OK) && !pipe2(p, O_CLOEXEC)) {
		char *dev = xasprintf("/dev/%s", disk);
		pid_t pid = fork();
		if (!pid) {
			dup2(p[1], 1);
			dup2(p[1], 2);
			execl(smart, "smartctl", "-n", "standby", "-H", "-A", dev, (char *)NULL);
			_exit(1);
		}
		close(p[1]);
		FILE *f = fdopen(p[0], "r");
		int st_ = 0, bad = 0;
		while (f && fgets(b, sizeof b, f)) {
			int id, off = 0;
			/* ID NAME FLAG VALUE WORST THRESH TYPE UPDATED WHEN_FAILED RAW */
			if (sscanf(b, "%d %*s %*s %*s %*s %*s %*s %*s %*s %n", &id, &off) >= 1 && off && (id == 197 || id == 198))
				bad = atoi(b + off) > bad ? atoi(b + off) : bad;
		}
		if (f)
			fclose(f);
		if (pid > 0 && waitpid(pid, &st_, 0) == pid && WIFEXITED(st_) && !(WEXITSTATUS(st_) & 7)) {
			if (WEXITSTATUS(st_) & 8) {
				strcpy(how, "failing");
				snprintf(what, sizeof what, "the disk itself says it's failing");
			} else if (bad && !n) {
				strcpy(how, "errors");
				snprintf(what, sizeof what, "%d part%s of it can't be read", bad, bad == 1 ? "" : "s");
			} else if (!n) {
				strcpy(how, "ok");
			}
		}
		free(dev);
	}
	keys_set(st, "mac-disk", "%s", how);
	keys_set(st, "mac-disk-why", "%s", what);
	free(disk);
}

/* ---- checking a backup ---- */

typedef struct { unsigned long long files, bytes; int damaged, others; } Checked;

/* Every file of one backup, read and compared. seen: inodes already read this time. who: who's told (0: an administrator). */
static int verify_one(int mac, const char *name, int readonly, InoMap *seen, Checked *c, uid_t who)
{
	int dir = open_ours(mac, name), r, x = 0;
	Strs bad = {0};
	Manifest m;
	Keys info;
	unsigned long long all = 0;
	if (!keys_read_at(dir, "info", &info))
		all = (unsigned long long)keys_num(&info, "bytes", 0);
	else
		strs_push(&bad, xstrdup("info"));
	keys_free(&info);
	if (manifest_open(&m, dir, "manifest"))
		strs_push(&bad, xstrdup("manifest"));
	unsigned long long done = 0;
	while (m.f && (r = manifest_next(&m)) != 0) {
		if (r < 0) {
			strs_push(&bad, xstrdup("manifest"));
			break;
		}
		struct stat st;
		int ok = !fstatat(dir, m.path, &st, AT_SYMLINK_NOFOLLOW);
		if (!ok)
			;
		else if (m.type == 'd')
			ok = S_ISDIR(st.st_mode);
		else if (m.type == 'l') {
			static char t[PATH_MAX];
			unsigned char h[16];
			MD5 s;
			ssize_t n = readlinkat(dir, m.path, t, sizeof t);
			md5_init(&s);
			md5_add(&s, t, n > 0 ? (size_t)n : 0);
			md5_end(&s, h);
			ok = n >= 0 && !memcmp(h, m.md5, 16);
		} else if (m.type == 'f') {
			ok = S_ISREG(st.st_mode) && st.st_size == m.size;
			InoSum *k = ok ? ino_get(seen, st.st_ino) : NULL;
			c->files++;
			if (ok && !k) {
				unsigned char h[16];
				if (hash_file(dir, m.path, h, NULL, 1)) {
					if ((x = tick()))
						break;
					memset(h, 0, 16);     /* (couldn't be read: as bad as wrong) */
				}
				c->bytes += (unsigned long long)st.st_size;
				k = ino_put(seen, st.st_ino, h);
			}
			ok = ok && !memcmp(k->md5, m.md5, 16);
			done += (unsigned long long)m.size;
			if (all && done <= all)
				job_fraction = (double)done / (double)all;
		}
		if (!ok) {
			strs_push(&bad, xstrdup(m.path));
			char *p = path_escape(m.path);
			say("damaged in %s: %s", name, p);
			free(p);
		}
		if ((x = tick()))
			break;
	}
	manifest_close(&m);
	if (!x && (disk_gone() || (!readonly && !disk_alive(mac))))
		x = X_NODISK;             /* (unplugged as it was read: that's not damage) */
	if (!x) {
		c->damaged += bad.n;
		if (!readonly && bad.n)
			lines_save(dir, "damaged", &bad, 1);
		else if (!readonly)
			unlinkat(dir, "damaged", 0);
	}
	/* (what somebody else's files are called is theirs to know) */
	struct passwd *me = who ? account(who, NULL) : NULL;
	Old mine;
	char *own = me && account_in(mac, name, me, &mine) ? xasprintf("home/%s", mine.login) : NULL;
	for (int i = 0; !x && i < bad.n; i++) {
		if (who && strchr(bad.v[i], '/') && !(own && under(bad.v[i], own))) {
			c->others++;
			continue;
		}
		char *p = path_escape(bad.v[i]);
		printf("damaged %s %s\n", name, p);
		free(p);
	}
	free(own);
	strs_free(&bad);
	if (dir >= 0)
		close(dir);
	return x;
}

/* ---- the commands ---- */

static void on_stop(int sig)
{
	(void)sig;
	stop_asked = 1;
}

static void job_begin(int automatic, int now)
{
	struct sigaction sa;
	memset(&sa, 0, sizeof sa);
	sa.sa_handler = on_stop;
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGHUP, &sa, NULL);
	signal(SIGPIPE, SIG_IGN);
	signal(SIGTSTP, SIG_IGN);      /* (Control-Z in somebody's terminal would hold up everybody's backups) */
	signal(SIGTTOU, SIG_IGN);
	job_auto = automatic;
	job_started = wall();
	gentle(now);
	desktop_active(1);
}

/* What's better finished than left half done: it goes on to its end if the window it was asked from has gone. Told to stop, it
 * stops in good order (tick), and can say how far it came. */
void job_alone(void)
{
	struct sigaction sa;
	memset(&sa, 0, sizeof sa);
	sa.sa_handler = on_stop;
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);
	signal(SIGPIPE, SIG_IGN);
	signal(SIGHUP, SIG_IGN);
}

char mac_name[256];

/* Is it the disk that was chosen, and not one made to look like it? Both have the same secret, which only root can read. */
static int same_key(int mac)
{
	char a[64] = "", b[64] = "";
	struct stat st;
	int x = open(KEY_FILE, O_RDONLY | O_CLOEXEC | O_NOFOLLOW), y = openat(mac, "key", O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
	int ok = x >= 0 && y >= 0 && !fstat(y, &st) && st.st_uid == 0 && !(st.st_mode & 077) && read(x, a, sizeof a - 1) >= 32 &&
		 read(y, b, sizeof b - 1) >= 32 && !strcmp(a, b);
	if (x >= 0)
		close(x);
	if (y >= 0)
		close(y);
	return ok;
}

int mac_open(int root, const Keys *conf)
{
	int folder = folder_open(root, 0);
	if (folder < 0)
		return -1;
	const char *name = keys_get(conf, "folder", "");
	int mac = safe_rel(name) && !strchr(name, '/') ? open_ours(folder, name) : -1;
	int e = errno, lost = mac < 0 && disk_lost();
	if (mac < 0 && !lost && e == EPERM)
		complain("This Mac's folder on the backup disk isn't as g4-backup made it, so it was left alone. Choose the disk again.");
	else if (mac < 0 && !lost)
		complain("This Mac's backups aren't on the backup disk any more. Choose the disk again to start new ones.");
	close(folder);
	if (mac >= 0 && !same_key(mac)) {
		if (!disk_lost())
			complain("This isn't the disk that was chosen for backups, though it says it is. If it's yours, choose it again in Backups.");
		close(mac);
		mac = -1;
	}
	snprintf(mac_name, sizeof mac_name, "%s", mac < 0 ? "" : name);
	return mac;
}

void state_disk(Keys *st, int mac)
{
	struct statvfs v;
	Snap *s;
	int n = snaps_list(mac, &s), damaged = 0;
	for (int i = 0; i < n; i++)
		damaged += s[i].damaged;
	keys_set(st, "backups", "%d", n);
	keys_set(st, "oldest", "%lld", n ? s[0].time : 0LL);
	keys_set(st, "newest", "%lld", n ? s[n - 1].time : 0LL);
	keys_set(st, "damaged-backups", "%d", damaged);
	keys_set(st, "disk-errors", "%d", fs_errors());
	if (!fstatvfs(mac, &v)) {
		keys_set(st, "size", "%llu", (unsigned long long)v.f_blocks * v.f_frsize);
		keys_set(st, "free", "%llu", (unsigned long long)v.f_bavail * v.f_frsize);
	}
	free(s);
}

static const char *result_word(int r)
{
	switch (r) {
	case 0: return "ok";
	case X_STOPPED: return "stopped";
	case X_NODISK: return "unplugged";
	case X_POWER: return "power";
	case X_FULL: return "full";
	case X_DAMAGED: return "bad-disk";
	default: return "failed";
	}
}

static void tries_find(int mac, Strs *tries)
{
	DIR *d = fdopendir(openat(mac, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC));
	struct dirent *e;
	Strs gone = {0};
	strs_free(tries);
	while (d && (e = readdir(d)))
		if (!strncmp(e->d_name, ".deleting-", 10))
			strs_push(&gone, xstrdup(e->d_name));
		else if (!strncmp(e->d_name, ".try-", 5) && strlen(e->d_name) == 11) {
			int own = open_ours(mac, e->d_name);
			if (own >= 0)
				close(own);
			strs_push(own >= 0 ? tries : &gone, xstrdup(e->d_name));
		}
	if (d)
		closedir(d);
	if (tries->n)
		qsort(tries->v, (size_t)tries->n, sizeof *tries->v, by_name);
	for (int a = 0, b = tries->n - 1; a < b; a++, b--) {     /* newest first */
		char *t = tries->v[a];
		tries->v[a] = tries->v[b];
		tries->v[b] = t;
	}
	while (tries->n > MAX_TRIES) {
		snap_delete(mac, tries->v[tries->n - 1]);
		free(tries->v[--tries->n]);
		tries->v[tries->n] = NULL;
	}
	for (int i = 0; i < gone.n; i++)
		snap_delete(mac, gone.v[i]);
	strs_free(&gone);
}

/* What rsync hadn't finished when a run was cut short has a name of its own (".NAME.a1B2c3") and isn't any use now. It can be
 * as big as the biggest file there is, so it goes before a backup does. */
int temp_name(const char *name)
{
	size_t n = strlen(name);
	return name[0] == '.' && n > 8 && name[n - 7] == '.' &&
	       strspn(name + n - 6, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") == 6;
}

static int temp_clear(int dir, const char *name, const char *rel, const struct stat *st, void *cleared)
{
	(void)rel;
	if (S_ISREG(st->st_mode) && st->st_nlink == 1 && temp_name(name) && !unlinkat(dir, name, 0))
		++*(int *)cleared;
	return 0;
}

static void temps_clear(int mac, const Strs *tries)
{
	int cleared = 0;
	struct stat st;
	for (int i = 0; i < tries->n; i++) {
		int fd = open_ours(mac, tries->v[i]);
		if (fd >= 0 && !fstat(fd, &st))
			walk(fd, "", st.st_dev, 300, temp_clear, &cleared);
		if (fd >= 0)
			close(fd);
	}
	if (cleared)
		syncfs(mac);           /* (ext4 gives the space back once it has written that down) */
}

static int due(const Keys *conf, const Keys *st)
{
	const char *every = keys_get(conf, "every", "daily");
	long long last = keys_num(st, "last", 0), tried = keys_num(st, "last-try", 0), now = wall();
	long long gap = !strcmp(every, "weekly") ? 6 * 86400 + 43200 : 20 * 3600;
	if (!strcmp(every, "manual"))
		return 0;
	/* (a full disk doesn't empty itself in an hour) */
	const char *res = keys_get(st, "result", "");
	if ((!strcmp(res, "full") || !strcmp(res, "bad-disk")) && now >= tried && now - tried < 20 * 3600)
		return 0;
	/* A clock that has gone backwards says nothing about how long it's been: back up. */
	return !last || now < last || now - last >= gap;
}

int cmd_run(int automatic, int now)
{
	Keys conf, st, was;
	(void)now;
	if (keys_read_at(AT_FDCWD, CONF, &conf)) {
		if (automatic)
			return 0;
		complain("No backup disk has been chosen yet.");
		return X_NODISK;
	}
	if (keys_read_at(AT_FDCWD, STATE_DIR "/state", &st))
		memset(&st, 0, sizeof st);
	const char *uuid = keys_get(&conf, "uuid", "");
	Disk k;
	if (automatic && (disk_find(uuid, &k) || !due(&conf, &st) || on_battery() || still_starting())) {
		desktop_attention(&conf, &st);
		return 0;
	}
	if (take_lock(0)) {
		if (automatic)
			return 0;
		complain("A backup is already under way.");
		return X_BUSY;
	}
	job_begin(automatic, !automatic);
	User *all;
	for (int i = users_list(&all) - 1; i >= 0; i--)
		if (!all[i].gone)
			mounts_keep(all[i].home);
	int readonly = 0, r = X_NODISK, mac = -1, root = disk_attach(uuid, &readonly);
	if (root >= 0) {
		job_attached = 1;
		if (readonly && disk_lost()) {
			r = X_NODISK;          /* (pulled out just then: what's in memory can still be mounted, but only to read) */
		} else if (readonly) {
			complain("The backup disk is locked: it can be read but not written to.");
			r = X_FAIL;
		} else if ((mac = mac_open(root, &conf)) < 0) {
			r = disk_reads_still() ? X_FAIL : X_NODISK;
		}
	}
	Job j;
	memset(&j, 0, sizeof j);
	Snap *snaps = NULL;
	int emptied = 0;
	if (mac >= 0) {
		User *u;
		int nu = users_list(&u), here = 0;
		j.users = u;
		j.nusers = nu;
		j.mac = mac;
		j.conf = &conf;
		j.src = xmalloc(sizeof *j.src * (size_t)(nu + 1));
		for (int i = 0; i < nu; i++) {
			if (u[i].gone)
				continue;
			here++;
			j.src[j.nsrc].from = xasprintf("%s/", u[i].home);
			j.src[j.nsrc].top = open(u[i].home, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
			j.src[j.nsrc].to = xasprintf("home/%s/", u[i].login);
			j.src[j.nsrc++].user = u + i;
		}
		if (!strcmp(keys_get(&conf, "system", "no"), "yes")) {
			j.src[j.nsrc].from = xstrdup(P("") "/");
			j.src[j.nsrc].to = xstrdup("system/");
			j.src[j.nsrc].top = open(P("") "/", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
			j.src[j.nsrc++].user = NULL;
		}
		if (!here)
			complain("There are no home folders to back up.");
		times_probe(mac);
		say("backup started%s", automatic ? " by itself" : "");
		r = here ? X_FULL : X_FAIL;
		for (int round = 0; r == X_FULL && round < 8; round++) {
			if (round) {
				/* Full. Is there a way to make enough room? Only then is anything deleted. */
				job_state("making-room");
				if (fchdir(mac))
					break;
				tries_find(mac, &j.tries);
				temps_clear(mac, &j.tries);
				unsigned long long files, lack[2] = {0, 0}, need = still_to_copy(&j, ".try-999999", &files);
				int went = 0;
				/* (what ext4 needs for itself; and if that has turned out to be too little, more) */
				need += need / 64 + (4ull << 20) + (round > 1 ? 16ull << (18 + round) : 0);
				files += files / 64 + 8;
				int none = make_room(mac, need, files, &went, lack);
				emptied += went;
				if ((r = tick()))
					break;
				r = X_FULL;
				if (none == -2) {
					complain("The backup disk is full, and files are being restored from the oldest backup, so it can't be deleted yet.");
					break;
				}
				if (none && !went) {
					for (int i = 0; i < j.tries.n; i++)
						snap_delete(mac, j.tries.v[i]);
					if (lack[0])
						complain("The backup disk is too small: it needs %llu MB more than it can make room for.", (lack[0] >> 20) + 1);
					else
						complain("The backup disk can't hold so many files: it needs places for %llu more than it can make room for.", lack[1]);
					break;
				}
			}
			free(snaps);
			int n = snaps_list(mac, &snaps);
			j.prev = n ? snaps[n - 1].name : NULL;
			tries_find(mac, &j.tries);
			if ((r = tick()))
				break;
			odd_end = 0;
			r = attempt(&j);
			if (r == X_FAIL && odd_end) {
				/* One of rsync's halves can be gone before what it said has come through. Is it the room? */
				unsigned long long files = 0, need;
				tries_find(mac, &j.tries);
				temps_clear(mac, &j.tries);
				need = fchdir(mac) ? 0 : still_to_copy(&j, ".try-999999", &files);
				if (!need || has_room(mac, need + need / 64 + (4ull << 20), files + files / 64 + 8)) {
					complain("rsync stopped with status %d.", odd_end);
				} else {
					say("rsync stopped with status %d, and there isn't room for the rest", odd_end);
					r = X_FULL;
				}
			}
		}
		if (!r) {
			job_state("tidying");
			tries_find(mac, &j.tries);
			for (int i = 0; i < j.tries.n; i++)
				snap_delete(mac, j.tries.v[i]);
		}
	}
	if (r == X_FULL && !last_error[0])
		complain("There isn't enough room on the backup disk.");
	else if (r == X_NODISK && root >= 0)
		complain("The backup disk was unplugged, or stopped working, before the backup finished. The next one goes on from there.");
	else if (r == X_DAMAGED)
		complain("The backup disk isn't keeping what's written to it correctly. Use another disk.");
	else if (r == X_POWER)
		complain("The backup is waiting for the power adapter.");
	else if (r == X_STOPPED)
		complain("The backup was stopped. The next one goes on from there.");

	/* (read again: it may have been a long time) */
	if (keys_read_at(AT_FDCWD, STATE_DIR "/state", &was))
		memset(&was, 0, sizeof was);
	keys_set(&was, "last-try", "%lld", (long long)job_started);
	keys_set(&was, "result", "%s", result_word(r));
	keys_set(&was, "message", "%s", r ? last_error : "");
	if (!r) {
		keys_set(&was, "last", "%lld", (long long)job_started);
		keys_set(&was, "took", "%lld", (long long)(wall() - job_started));
		keys_set(&was, "files", "%llu", j.files);
		keys_set(&was, "bytes", "%llu", j.bytes);
		keys_set(&was, "new-bytes", "%llu", j.new_bytes);
		keys_set(&was, "problems", "%d", j.problems);
		keys_set(&was, "homes-missing", "%s", j.missing);
		keys_set(&was, "damaged", "0");       /* (what was damaged has just been copied again) */
		keys_set(&was, "deleted-for-room", "%d", emptied);
		say("backup finished: %s, %llu files, %llu new bytes, %d problems", j.done, j.files, j.new_bytes, j.problems);
		printf("done %s\n", j.done);
	}
	if (mac >= 0 && r != X_NODISK)
		state_disk(&was, mac);
	mac_disk_health(&was);
	/* Once a month, all of the newest backup is read, not just what's new. */
	long long lv = keys_num(&was, "last-verify", 0), t = wall();
	if (!r && !lv)
		keys_set(&was, "last-verify", "%lld", t);
	else if (!r && automatic && (t < lv || t - lv > 30 * 86400)) {
		InoMap seen = {0};
		Checked c = {0, 0, 0, 0};
		job_state("verifying");
		if (!verify_one(mac, j.done, 0, &seen, &c, 0)) {
			keys_set(&was, "last-verify", "%lld", t);
			keys_set(&was, "damaged", "%d", c.damaged);
			state_disk(&was, mac);
		}
		ino_free(&seen);
	}
	state_save(&was);
	desktop_attention(&conf, &was);
	desktop_active(0);
	return r;
}

int cmd_verify(const char *snap, int all, uid_t who)
{
	Keys conf, st;
	if (keys_read_at(AT_FDCWD, CONF, &conf)) {
		complain("No backup disk has been chosen yet.");
		return X_NODISK;
	}
	if (take_lock(0)) {
		complain("A backup is already under way.");
		return X_BUSY;
	}
	job_begin(0, 1);
	int readonly, root = disk_attach(keys_get(&conf, "uuid", ""), &readonly), mac = root < 0 ? -1 : mac_open(root, &conf), x = 0;
	if (mac < 0) {
		desktop_active(0);
		return X_NODISK;
	}
	job_attached = 1;
	Snap *s;
	int n = snaps_list(mac, &s), did = 0;
	InoMap seen = {0};
	Checked c = {0, 0, 0, 0};
	job_state("verifying");
	for (int i = n - 1; i >= 0 && !x; i--) {
		if (snap ? strcmp(snap, s[i].name) : !all && i != n - 1)
			continue;
		x = verify_one(mac, s[i].name, readonly, &seen, &c, who);
		did++;
	}
	if (!x && !did) {
		complain("%s", snap ? "There's no backup with that name." : "There are no backups yet.");
		x = X_FAIL;
	} else if (!x) {
		if (c.others)
			printf("others %d\n", c.others);
		printf("checked %d backup(s), %llu files, %llu bytes read, %d damaged\n", did, c.files, c.bytes, c.damaged);
		say("verified %d backup(s): %d damaged", did, c.damaged);
		if (keys_read_at(AT_FDCWD, STATE_DIR "/state", &st))
			memset(&st, 0, sizeof st);
		keys_set(&st, "last-verify", "%lld", (long long)wall());
		keys_set(&st, "damaged", "%d", c.damaged);
		state_disk(&st, mac);
		state_save(&st);
		desktop_attention(&conf, &st);
	} else {
		complain("Checking the backups %s.", x == X_NODISK ? "stopped: the disk was unplugged" : "was stopped");
	}
	desktop_active(0);
	return x ? x : c.damaged ? X_DAMAGED : 0;
}
