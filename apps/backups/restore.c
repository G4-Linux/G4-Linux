/* SPDX-License-Identifier: GPL-2.0-or-later */
/* restore.c: looking in the backups, and getting things back out of them.
 *
 * Files are always got out as the person whose they are, also when an administrator asks. g4-backup shows them, in a
 * mount namespace of its own and read-only, that person's home folder in each backup and nothing else (accounts.c says
 * which it is), then gives up being root for good, before anything is read for them or written. So the kernel's own
 * permissions decide what they can see and make: no device files, nothing of root's, no powers on programs. */
#include "engine.h"

#include <grp.h>
#include <poll.h>
#include <pwd.h>
#include <sched.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/mount.h>
#include <sys/prctl.h>
#include <sys/statvfs.h>
#include <sys/syscall.h>
#include <sys/wait.h>

#ifndef RENAME_NOREPLACE
#define RENAME_NOREPLACE 1
#endif
#ifndef MS_NOSYMFOLLOW
#define MS_NOSYMFOLLOW 256
#endif

struct passwd *account(uid_t uid, const char *login)
{
	FILE *f = fopen(P("/etc/passwd"), "re");
	struct passwd *p;
	while (f && (p = fgetpwent(f)))
		if (login ? !strcmp(p->pw_name, login) : p->pw_uid == uid)
			break;
	p = f ? p : NULL;
	/* (a copy, never freed: a handful in a run) */
	struct passwd *keep = p ? xmalloc(sizeof *keep) : NULL;
	if (p) {
		keep->pw_name = xstrdup(p->pw_name);
		keep->pw_dir = xstrdup(p->pw_dir);
		keep->pw_uid = p->pw_uid;
		keep->pw_gid = p->pw_gid;
	}
	if (f)
		fclose(f);
	return keep;
}

/* A user namespace in which number OLD is NEW: what an ID-mapped mount takes its numbers from. Its fd. */
static int numbers_map(const Old *old, const struct passwd *p)
{
	int hold[2], fd = -1, ready[2];
	char b[64], *path;
	if (pipe2(hold, O_CLOEXEC) || pipe2(ready, O_CLOEXEC))
		return -1;
	pid_t pid = fork();
	if (!pid) {
		close(hold[1]);
		if (unshare(CLONE_NEWUSER) || write(ready[1], "x", 1) != 1 || read(hold[0], b, 1) < 0)
			_exit(1);
		_exit(0);
	}
	close(ready[1]);
	close(hold[0]);
	int ok = pid > 0 && read(ready[0], b, 1) == 1;
	for (int g = 0; ok && g < 2; g++) {
		path = xasprintf("/proc/%d/%s", (int)pid, g ? "gid_map" : "uid_map");
		int f = open(path, O_WRONLY | O_CLOEXEC);
		int n = snprintf(b, sizeof b, "%u %u 1\n", (unsigned)(g ? old->gid : old->uid), (unsigned)(g ? p->pw_gid : p->pw_uid));
		ok = f >= 0 && write(f, b, (size_t)n) == n;
		if (f >= 0)
			close(f);
		free(path);
	}
	if (ok) {
		path = xasprintf("/proc/%d/ns/user", (int)pid);
		fd = open(path, O_RDONLY | O_CLOEXEC);
		free(path);
	}
	close(ready[0]);
	close(hold[1]);
	if (pid > 0)
		waitpid(pid, NULL, 0);
	return fd;
}

/* One home folder of one backup, read-only, at AT, as P's */
static int show(int home, const Old *old, const struct passwd *p, const char *at)
{
	const unsigned long fl = MS_RDONLY | MS_NOSUID | MS_NODEV | MS_NOEXEC | MS_NOSYMFOLLOW;
	if (old->uid == p->pw_uid && old->gid == p->pw_gid) {
		char from[64];
		snprintf(from, sizeof from, "/proc/self/fd/%d", home);
		return mount(from, at, NULL, MS_BIND, NULL) || mount(NULL, at, NULL, MS_BIND | MS_REMOUNT | fl, NULL) ? -1 : 0;
	}
	/* mount_setattr's struct mount_attr, MOUNT_ATTR_*: Linux 5.12 */
	struct { uint64_t set, clear, propagation, userns; } a = {0x1 | 0x2 | 0x4 | 0x8 | 0x00100000 | 0x00200000, 0, 0, 0};
	int ns = numbers_map(old, p);
	int t = ns < 0 ? -1 : (int)syscall(SYS_open_tree, home, "", 1 /* CLONE */ | O_CLOEXEC | 0x1000 /* AT_EMPTY_PATH */);
	a.userns = (uint64_t)ns;
	int bad = t < 0 || syscall(SYS_mount_setattr, t, "", 0x1000, &a, sizeof a) || syscall(SYS_move_mount, t, "", AT_FDCWD, at, 0x4 /* F_EMPTY_PATH */);
	int e = errno;
	if (t >= 0)
		close(t);
	if (ns >= 0)
		close(ns);
	errno = e;
	return bad ? -1 : 0;
}

/* P's own home folder in each backup (or in the one called ONLY), at VIEW/BACKUP/home/LOGIN, and nothing else of the
 * disk. In a small filesystem of its own, so there isn't even a name of anybody else's to see. How many, or -1. */
static int view_make(int mac, const struct passwd *p, const char *only)
{
	Snap *s;
	int n = snaps_list(mac, &s), shown = 0;
	mkdirs(VIEW, 0755);
	if (mount("g4-backup", VIEW, "tmpfs", MS_NOSUID | MS_NODEV | MS_NOEXEC, "mode=0755,size=4m"))
		goto bad;
	for (int i = 0; i < n; i++) {
		Old old;
		if ((only && strcmp(only, s[i].name)) || !account_in(mac, s[i].name, p, &old))
			continue;
		char *in = xasprintf("%s/home", s[i].name), *at = xasprintf("%s/%s/home/%s", VIEW, s[i].name, p->pw_name);
		int dir = open_ours(mac, in), home = dir < 0 ? -1 : openat(dir, old.login, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
		errno = 0;
		int r = home < 0 || mkdirs(at, 0755) || show(home, &old, p, at), mapped = old.uid != p->pw_uid || old.gid != p->pw_gid;
		if (dir >= 0)
			close(dir);
		if (home >= 0)
			close(home);
		free(in);
		free(at);
		if (r && !mapped)
			goto bad;
		if (r)                  /* (a kernel that can't: the backups with today's numbers are still theirs to see) */
			complain("The backup %s, made by an account with another number, can't be opened on this Mac.", s[i].name);
		shown += !r;
	}
	free(s);
	if (mount(NULL, VIEW, NULL, MS_BIND | MS_REMOUNT | MS_RDONLY | MS_NOSUID | MS_NODEV | MS_NOEXEC, NULL) || chdir("/") ||
	    umount2(RUN_DIR "/disk", MNT_DETACH))
		goto bad;
	return shown;
bad:
	complain("The backups can't be shown: %s", strerror(errno));
	return -1;
}

static int become(const struct passwd *p)
{
	if (p->pw_uid == 0 || initgroups(p->pw_name, p->pw_gid) || setresgid(p->pw_gid, p->pw_gid, p->pw_gid) ||
	    setresuid(p->pw_uid, p->pw_uid, p->pw_uid) || !setuid(0) || getuid() != p->pw_uid || geteuid() != p->pw_uid) {
		fputs("g4-backup: can't become the person asking\n", stderr);
		_exit(X_FAIL);
	}
	umask(077);
	/* (HOME stays unset: rsync takes more options from ~/.popt, a program to start among them, and it can have more rights
	 * than the person) */
	return 0;
}

static int open_mac(int *readonly)
{
	Keys conf;
	if (keys_read_at(AT_FDCWD, CONF, &conf)) {
		complain("No backup disk has been chosen yet.");
		return -1;
	}
	int root = disk_attach(keys_get(&conf, "uuid", ""), readonly);
	int mac = root < 0 ? -1 : mac_open(root, &conf);
	if (root >= 0)
		close(root);
	keys_free(&conf);
	return mac;
}

/* "ready PATH", "home FOLDER", a "snap NAME TIME PROBLEMS DAMAGED" for each that has a home folder of theirs, "unlinked
 * LOGIN NUMBER" for each old account of the same name that an administrator hasn't said is theirs, "end"; then it waits,
 * keeping the backups readable at PATH, until its standard input closes. */
int cmd_browse(uid_t who)
{
	int readonly, mac = open_mac(&readonly);
	struct passwd *p = who ? account(who, NULL) : NULL;
	if (mac < 0)
		return X_NODISK;
	if (!p) {
		complain("Only somebody with an account can look in the backups.");
		return X_FAIL;
	}
	Snap *s;
	Old *old, mine;
	int n = snaps_list(mac, &s), no = accounts_unlinked(mac, &old);
	for (int i = 0; i < n; i++)
		s[i].seq = (unsigned long)account_in(mac, s[i].name, p, &mine);
	if (view_make(mac, p, NULL) < 0)
		return X_FAIL;
	printf("ready /proc/%d/root%s\nhome home/%s\n", (int)getpid(), VIEW, p->pw_name);
	for (int i = 0; i < n; i++)
		if (s[i].seq)
			printf("snap %s %lld %d %d\n", s[i].name, s[i].time, s[i].problems, s[i].damaged);
	for (int i = 0; i < no; i++)
		if (!strcmp(old[i].login, p->pw_name))
			printf("unlinked %s %u\n", old[i].login, (unsigned)old[i].uid);
	/* (nothing of the disk stays open in a process that's about to be theirs) */
	for (int fd = 3; fd < 256; fd++)
		close(fd);
	become(p);
	/* (they may look through /proc at what this process can see: only as themselves, and only to read) */
	prctl(PR_SET_DUMPABLE, 1);
	puts("end");
	fflush(stdout);
	char b[64];
	ssize_t r;
	while ((r = read(0, b, sizeof b)) > 0 || (r < 0 && errno == EINTR))
		;
	return 0;
}

/* ---- */

static int rename_new(const char *from, const char *to)
{
	int r = (int)syscall(SYS_renameat2, AT_FDCWD, from, AT_FDCWD, to, RENAME_NOREPLACE);
	struct stat st;
	if (r && (errno == EINVAL || errno == ENOSYS)) {      /* (a filesystem that can't promise it) */
		if (!lstat(to, &st)) {
			errno = EEXIST;
			return -1;
		}
		r = rename(from, to);
	}
	return r;
}

/* What's in the way goes in the Trash, as Files' own Move to Trash does it */
static int to_trash(const char *path, const char *home)
{
	char *base = TESTING && getenv("G4_BACKUP_TRASH") ? xstrdup(getenv("G4_BACKUP_TRASH")) : xasprintf("%s/.local/share/Trash", home);
	struct stat st;
	int dir = !lstat(path, &st) && S_ISDIR(st.st_mode), shut = dir && !(st.st_mode & S_IWUSR);
	if (dir && mounted_in(path)) {          /* (put in since it was looked at) */
		free(base);
		errno = EBUSY;
		return -1;
	}
	if (shut)                       /* (a folder can't be moved by an owner who can't write in it) */
		chmod(path, (st.st_mode & 07777) | S_IWUSR);
	char *files = xasprintf("%s/files", base), *info = xasprintf("%s/info", base);
	const char *name = strrchr(path, '/') + 1;
	mkdirs(files, 0700);
	mkdirs(info, 0700);
	int r = -1;
	for (int i = 0; r && i < 1000; i++) {
		char num[16] = "";
		if (i)
			snprintf(num, sizeof num, ".%d", i + 1);
		char *ti = xasprintf("%s/%.200s%s.trashinfo", info, name, num), *tf = xasprintf("%s/%.200s%s", files, name, num);
		int fd = open(ti, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
		if (fd >= 0) {
			time_t t = time(NULL);
			struct tm tm;
			char when[32] = "";
			if (localtime_r(&t, &tm))
				strftime(when, sizeof when, "%Y-%m-%dT%H:%M:%S", &tm);
			dprintf(fd, "[Trash Info]\nPath=");
			for (const unsigned char *c = (const unsigned char *)path; *c; c++)
				if ((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || strchr("/._-~", *c))
					dprintf(fd, "%c", *c);
				else
					dprintf(fd, "%%%02X", *c);
			dprintf(fd, "\nDeletionDate=%s\n", when);
			close(fd);
			r = rename_new(path, tf);
			int e = errno;
			if (!r && shut)
				chmod(tf, st.st_mode & 07777);
			if (r)
				unlink(ti);
			if (r && e != EEXIST)
				i = 1000;
			errno = e;
		} else if (errno != EEXIST) {
			i = 1000;
		}
		free(ti);
		free(tf);
	}
	if (r && shut) {
		int e = errno;
		chmod(path, st.st_mode & 07777);
		errno = e;
	}
	free(files);
	free(info);
	free(base);
	return r;
}

/* Is what's asked for still as it was backed up? Read as root, before anything else: the manifest is root's. coarse: the
 * backup's times are whole seconds. */
static int still_good(int mac, const char *snap, const char *path, Strs *bad, int *coarse)
{
	int dir = open_ours(mac, snap), r, found = 0, files = 0, fine = 0;
	Manifest m;
	size_t n = strlen(path);
	manifest_open(&m, dir, "manifest");
	while ((r = manifest_next(&m)) == 1) {
		if (strncmp(m.path, path, n) || (m.path[n] && m.path[n] != '/'))
			continue;
		found = 1;
		unsigned char h[16];
		long long size;
		struct stat st;
		int gone = fstatat(dir, m.path, &st, AT_SYMLINK_NOFOLLOW);
		if (m.type == 'f' ? hash_file(dir, m.path, h, &size, 0) || size != m.size || memcmp(h, m.md5, 16) : gone)
			strs_push(bad, xstrdup(m.path));
		files += m.type == 'f';
		fine |= !gone && m.type == 'f' && st.st_mtim.tv_nsec;
	}
	if (r < 0) {
		/* (the list can't say it isn't there: the backup itself can) */
		int fd = open_beneath(dir, path, O_PATH);
		if (fd >= 0)
			close(fd);
		found |= fd >= 0;
		strs_push(bad, xstrdup("manifest"));
	}
	manifest_close(&m);
	if (dir >= 0)
		close(dir);
	*coarse = files && !fine;
	return found;
}

static char *day_of(const char *snap)     /* 000012_2026-12-22_10-15-00: 2026-12-22 */
{
	return xasprintf("%.10s", snap + 7);
}

/* split: the half of rsync that writes is a program of its own (main.c's --as-receiver), without the power to read
 * everything that the half that reads has. It writes in the working folder. */
static void rsync_copy_args(Strs *a, int coarse, const char *split)
{
	static const char *const common[] = {"rsync", "-aHAX", "--numeric-ids", "--sparse", "--no-inc-recursive", "--outbuf=L", "--info=progress2",
		"--chmod=Du+w,Fug-s"};         /* (dirs_lock, afterwards; and no program comes back able to run as its owner) */
	for (size_t i = 0; i < sizeof common / sizeof *common; i++)
		strs_add(a, "%s", common[i]);
	/* A disk that keeps whole seconds can't say if a file has changed since within one: then what's in them decides. */
	strs_add(a, coarse ? "--modify-window=0" : "--modify-window=-1");
	if (coarse)
		strs_add(a, "--checksum");
	if (split) {
		strs_add(a, "--rsh=%s --as-receiver", split);
		strs_add(a, "--secluded-args");
		strs_add(a, "--whole-file");
	}
}

/* ---- is there room on the Mac's disk? A full one can't even be logged in to, so that's seen to before anything's copied ---- */

typedef struct { int over, coarse; InoMap links; unsigned long long bytes; } Want;   /* over: the folder it's put back over, or -1 */

static int want_add(int dir, const char *name, const char *rel, const struct stat *st, void *u)
{
	Want *w = u;
	struct stat now;
	static const unsigned char none[16];
	(void)dir;
	(void)name;
	/* (not through a link: where a folder has become one since, it comes back as a folder, with a copy of its own of all that's in it) */
	int fd = w->over >= 0 ? open_beneath(w->over, rel, O_PATH) : -1;
	int here = fd >= 0 && !fstat(fd, &now) && (now.st_mode & S_IFMT) == (st->st_mode & S_IFMT);
	if (fd >= 0)
		close(fd);
	if (S_ISREG(st->st_mode)) {
		/* (rsync's own rule: the same size and the same date, and it isn't copied) */
		if (here && now.st_size == st->st_size && now.st_mtim.tv_sec == st->st_mtim.tv_sec &&
		    (w->coarse || now.st_mtim.tv_nsec == st->st_mtim.tv_nsec))
			return 0;
		if (st->st_nlink > 1) {
			if (ino_get(&w->links, st->st_ino))
				return 0;
			ino_put(&w->links, st->st_ino, none);
		}
		unsigned long long size = (unsigned long long)st->st_size, held = (unsigned long long)st->st_blocks * 512;
		w->bytes += held < size ? held : size;
	}
	if (!here || S_ISREG(st->st_mode))
		w->bytes += 4096;
	return 0;
}

/* FROM, a file or a folder, into the folder INTO; or, over: put back over what's in INTO. As the person. 0: there's room. */
static int room_here(const char *from, const char *into, int over, int coarse)
{
	Want w = {-1, coarse, {0}, 0};
	struct stat st;
	struct statvfs v;
	if (lstat(from, &st) || statvfs(into, &v))
		return 0;              /* (what's wrong will be said when it's copied) */
	if (over)
		w.over = open(into, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	int top = S_ISDIR(st.st_mode) ? open(from, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW) : -1;
	if (top >= 0)
		walk(top, "", st.st_dev, 300, want_add, &w);
	else
		want_add(-1, "", "", &st, &w);
	if (top >= 0)
		close(top);
	if (w.over >= 0)
		close(w.over);
	ino_free(&w.links);
	/* (and for a lot of it, some over: other programs need room as well) */
	unsigned long long spare = w.bytes / 16, room = (unsigned long long)v.f_bavail * v.f_frsize;
	spare = spare > 256ull << 20 ? 256ull << 20 : spare;
	if (w.bytes + spare <= room)
		return 0;
	printf("need %llu\nfree %llu\n", w.bytes + spare, room);
	fputs("g4-backup: There isn't enough room on this Mac's disk.\n", stderr);
	return X_FULL;
}

/* All that's been copied into this folder's disk is on it, not only in memory: before what was there is moved out of the
 * way, and before anybody's told it's done. */
static int on_disk(const char *folder)
{
	int fd = open(folder, O_RDONLY | O_DIRECTORY | O_CLOEXEC), bad = fd < 0 || syncfs(fd), e = errno;
	if (fd >= 0)
		close(fd);
	if (bad)
		fprintf(stderr, "g4-backup: This Mac's disk couldn't keep it all: %s\n", strerror(e));
	return bad ? e == ENOSPC || e == EDQUOT ? X_FULL : X_FAIL : 0;
}

/* The folder a restore copies into first is locked for as long as it's in use. One that isn't is what the power, or
 * something else, cut short: only copies, and nobody would ever find them. */
#define TMP ".g4-restore-"
static void leftovers_clear(const char *into)
{
	int in = open(into, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	DIR *d = in < 0 ? NULL : fdopendir(dup(in));
	struct dirent *e;
	Strs old = {0};
	while (d && (e = readdir(d)))
		if (!strncmp(e->d_name, TMP, sizeof TMP - 1) && strlen(e->d_name) == sizeof TMP - 1 + 6)
			strs_add(&old, "%s", e->d_name);
	if (d)
		closedir(d);
	for (int i = 0; i < old.n; i++) {
		struct stat st;
		int fd = openat(in, old.v[i], O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
		time_t now = time(NULL);
		if (fd >= 0 && !fstat(fd, &st) && st.st_uid == geteuid() && (st.st_mtime < now - 60 || st.st_mtime > now) && !flock(fd, LOCK_EX | LOCK_NB))
			remove_tree_at(in, old.v[i]);
		if (fd >= 0)
			close(fd);
	}
	strs_free(&old);
	if (in >= 0)
		close(in);
}

/* The last of what's read with more than the person's own rights: the folders to lock again later. From then on it's only
 * the person themselves. */
static void read_last(uid_t who, const char *from, Strs *shut)
{
	if (!who)
		only_reading(READ_ALL);
	dirs_shut(from, shut);
	if (!who && only_reading(READ_NO)) {
		fputs("g4-backup: can't become the person it's for\n", stderr);
		_exit(X_FAIL);
	}
}

/* rsync couldn't read some of it (23, 24): because the disk has been pulled out? (A busy Mac says so a second or two after the first of them.) */
static int pulled_out(int r)
{
	for (int i = 0; i < 40 && (r == 23 || r == 24); i++, usleep(50000))
		if (disk_gone())
			return 1;
	return 0;
}

/* How it went; and "missing PATH" for each thing rsync couldn't give (it names them as they're FROM or TO) */
static int copy_result(int r, Strs *problems, int full, const char *from, const char *to)
{
	r = pulled_out(r) ? -X_NODISK : r;
	if (r == -X_NODISK)
		fputs("g4-backup: The backup disk isn't connected any more.\n", stderr);
	const char *const tops[] = {from, to};
	Strs said = {0};
	for (int i = 0; i < problems->n; i++) {
		if (i < 50)
			fprintf(stderr, "g4-backup: %s\n", problems->v[i]);
		char *a = strchr(problems->v[i], '"'), *b = a ? strstr(a, "\",\"") : NULL;   /* (lgetxattr("FILE","TAG",0)) */
		if (a && !b)
			b = strrchr(problems->v[i], '"');
		char *path = b > a ? xasprintf("%.*s", (int)(b - a - 1), a + 1) : xstrdup("");
		path_unescape(path);
		const char *rel = path[0] == '/' ? NULL : path;
		for (int k = 0; k < 2 && !rel; k++) {
			size_t n = strlen(tops[k]);
			if (!strncmp(path, tops[k], n) && path[n] == '/')
				rel = path + n + 1;
		}
		int again = !rel || !*rel;
		for (int k = 0; k < said.n && !again; k++)
			again = !strcmp(said.v[k], rel);
		if (!again) {
			char *e = path_escape(rel);
			printf("missing %s\n", e);
			free(e);
			strs_add(&said, "%s", rel);
		}
		free(path);
	}
	strs_free(&said);
	if (full)
		fprintf(stderr, "g4-backup: There isn't enough room on this Mac's disk.\n");
	else if (r > 0 && r != 23 && r != 24)
		fprintf(stderr, "g4-backup: The files couldn't be copied (rsync %d).\n", r);
	return r < 0 ? -r : full ? X_FULL : r == 23 || r == 24 ? X_PARTLY : r ? X_FAIL : 0;
}

/* From here on things change, so it goes on to its end by itself, whatever becomes of the window it was asked from. If that has gone
 * already, it doesn't begin. */
static int begin(void)
{
	struct pollfd asked = {STDOUT_FILENO, 0, 0};
	if (poll(&asked, 1, 0) > 0 && (asked.revents & POLLERR))
		return 0;
	job_alone();
	printf("begun %d\n", (int)getpid());
	fflush(stdout);
	return 1;
}

/* A home folder that's put back in part is some of one date and some of another, and by the look of it nobody could tell. So for as
 * long as it takes there's a note in it, which stays if the power goes, or whatever else stops it. */
#define UNFINISHED "Restoring Isn't Finished.txt"
static void unfinished(const char *base, const char *day, const char *aside)     /* (no day: it's finished) */
{
	int dir = open(base, O_RDONLY | O_DIRECTORY | O_CLOEXEC), fd;
	struct stat st;
	if (dir < 0 || fstat(dir, &st))
		return;
	unlinkat(dir, UNFINISHED, 0);
	if (day && (fd = openat(dir, UNFINISHED, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644)) >= 0) {
		dprintf(fd, "The files in this folder were being put back from the backup of %s, and that stopped before it had finished.\n"
			    "So some of them are from that date, and some are as they were.\n\n"
			    "What was replaced is in the folder \"%s\".\n\n"
			    "To finish: in Backups, choose that date, then Restore Everything. This note goes when that's done.\n", day, strrchr(aside, '/') + 1);
		fsync(fd);
		close(fd);
	}
	const struct timespec was[2] = {st.st_atim, st.st_mtim};
	futimens(dir, was);             /* (the note's coming and going isn't a change to the folder) */
	fsync(dir);
	close(dir);
}

/* restore SNAP PATH [--to FOLDER] [--replace | --keep-both] [--merge] [--user LOGIN] [--anyway]
 * PATH is in the home folder; "." is all of it. Without --to, it goes back where it was. */
int cmd_restore(int argc, char **argv, uid_t who)
{
	const char *snap = NULL, *rel = NULL, *to = NULL, *login = NULL;
	int replace = 0, both = 0, merge = 0, anyway = 0;
	for (int i = 0; i < argc; i++) {
		if (!strcmp(argv[i], "--replace")) replace = 1;
		else if (!strcmp(argv[i], "--keep-both")) both = 1;
		else if (!strcmp(argv[i], "--merge")) merge = 1;
		else if (!strcmp(argv[i], "--anyway")) anyway = 1;
		else if (!strcmp(argv[i], "--to") && i + 1 < argc) to = argv[++i];
		else if (!strcmp(argv[i], "--user") && i + 1 < argc) login = argv[++i];
		else if (!strcmp(argv[i], "--") && i + 2 == argc) rel = argv[++i];
		else if (!snap) snap = argv[i];
		else if (!rel) rel = argv[i];
		else return X_USAGE;
	}
	int whole = rel && !strcmp(rel, ".");
	if (!snap || !rel || !snap_seq(snap, NULL) || (!whole && !safe_rel(rel)) || (to && to[0] != '/') ||
	    replace + both + merge > 1 || (merge && !whole) || (whole && !merge && !to))
		return X_USAGE;
	if (who && login) {
		complain("Only an administrator can restore someone else's files.");
		return X_FAIL;
	}
	struct passwd *p = account(who, login);
	if (!p || (!who && !login) || p->pw_uid < FIRST_UID || p->pw_uid > LAST_UID) {
		complain("Whose files? Say --user and a login name.");
		return X_USAGE;
	}
	if (home_waits(p->pw_dir) || (to && home_waits(to))) {
		complain("The disk with %s on it isn't mounted, so nothing was restored.", to && home_waits(to) ? to : "the home folders");
		return X_FAIL;
	}
	/* (looked up with that person's own rights: the way there is theirs to change) */
	setfsgid(p->pw_gid);
	setfsuid(p->pw_uid);
	mounts_keep_in(to ? to : p->pw_dir);
	setfsuid(0);
	setfsgid(0);
	int readonly, mac = open_mac(&readonly);
	if (mac < 0)
		return X_NODISK;
	Old old;
	/* (it's kept for as long as this runs: a backup made meanwhile, on a full disk, would delete the oldest) */
	int is = open_ours(mac, snap);
	if (is < 0 || snap_hold(mac, snap, 0) == -1) {
		if (disk_lost())
			return X_NODISK;
		complain("There's no backup with that name.");
		return X_FAIL;
	}
	close(is);
	/* (pulled out as it was read, nothing on it looks right: that's not what's wrong with it) */
	int whose = account_in(mac, snap, p, &old);
	if (!whose && disk_lost())
		return X_NODISK;
	if (!whose) {
		Old *v;
		int n = accounts_in(mac, snap, &v), same = 0;
		for (int i = 0; i < n; i++)
			same |= !strcmp(v[i].login, p->pw_name);
		if (same)
			complain("The %s in this backup had another user number, so it may be somebody else. If it's the same person, an administrator can "
				 "say so: sudo g4-backup link %s %s", p->pw_name, p->pw_name, p->pw_name);
		else
			complain("There's no home folder of %s's in this backup.", p->pw_name);
		return same ? X_WHOSE : X_FAIL;
	}
	char *home = xasprintf("home/%s", old.login), *path = whole ? xstrdup(home) : xasprintf("%s/%s", home, rel);
	Strs bad = {0}, problems = {0}, a = {0};
	int coarse, there = still_good(mac, snap, path, &bad, &coarse);
	if ((!there || bad.n) && disk_lost())
		return X_NODISK;
	if (!there) {
		complain("That isn't in this backup.");
		return X_FAIL;
	}
	for (int i = 0; i < bad.n; i++) {
		char *e = path_escape(bad.v[i] + (strncmp(bad.v[i], home, strlen(home)) ? 0 : strlen(home) + 1));
		printf("damaged %s\n", e);
		free(e);
	}
	fflush(stdout);
	if (bad.n && !anyway) {
		fprintf(stderr, "g4-backup: The copy in this backup is damaged. Try another date.\n");
		return X_DAMAGED;
	}
	if (view_make(mac, p, snap) < 1)
		return X_FAIL;
	close(mac);
	/* An administrator who asks for somebody gets that person all of it, also what they couldn't read themselves: with that
	 * one power, for as long as it's copied. All of it still becomes the person's own. */
	char self[PATH_MAX] = "";
	if (!who) {
		ssize_t l = readlink("/proc/self/exe", self, sizeof self - 1);
		if (l <= 0 || strpbrk(self, " '\""))
			return X_FAIL;
		prctl(PR_SET_KEEPCAPS, 1);
	}
	become(p);
	if (!who && only_reading(READ_HAND_ON)) {
		fputs("g4-backup: can't become the person it's for\n", stderr);
		return X_FAIL;
	}

	char *top = xasprintf("%s/%s/home/%s", VIEW, snap, p->pw_name), *from = whole ? xstrdup(top) : xasprintf("%s/%s", top, rel), *day = day_of(snap);
	const char *split = who ? NULL : self;
	Strs shut = {0};
	int r, full = 0;
	job_progress = 1;
	if (merge) {
		if ((r = room_here(from, to ? to : p->pw_dir, 1, coarse)))
			return r;
		/* Put back over what's there now; whatever is replaced is kept, in a folder of its own. */
		char *aside = NULL;
		struct stat st;
		for (int i = 0; !aside; i++) {
			aside = i ? xasprintf("%s/Before Restoring %s (%d)", to ? to : p->pw_dir, day, i + 1)
				  : xasprintf("%s/Before Restoring %s", to ? to : p->pw_dir, day);
			if (!lstat(aside, &st)) {
				free(aside);
				aside = NULL;
			}
		}
		if (split && chdir(to ? to : p->pw_dir)) {
			fprintf(stderr, "g4-backup: Can't write in %s: %s\n", to ? to : p->pw_dir, strerror(errno));
			return X_FAIL;
		}
		if (!begin())
			return X_STOPPED;
		unfinished(to ? to : p->pw_dir, day, aside);
		rsync_copy_args(&a, coarse, split);
		strs_add(&a, "--exclude=/" UNFINISHED);
		strs_add(&a, "--backup");
		strs_add(&a, "--backup-dir=%s", aside);
		strs_add(&a, "%s/", from);
		if (split)
			strs_add(&a, "here:.");
		else
			strs_add(&a, "%s/", to ? to : p->pw_dir);
		r = rsync_run(a.v, -1, "", NULL, &problems, &full);
		read_last(who, from, &shut);
		r = copy_result(r, &problems, full, top, to ? to : p->pw_dir);
		dirs_lock(&shut, to ? to : p->pw_dir);
		int kept = !r || r == X_PARTLY ? on_disk(to ? to : p->pw_dir) : 0;
		r = kept ? kept : r;
		if (!lstat(aside, &st))
			printf("aside %s\n", aside);
		if (!r || r == X_PARTLY) {
			unfinished(to ? to : p->pw_dir, NULL, NULL);
			printf("restored %s\n", to ? to : p->pw_dir);
		}
		return r;
	}

	const char *slash = strrchr(rel, '/'), *name = slash ? slash + 1 : rel;
	char *into = to ? xstrdup(to) : slash ? xasprintf("%s/%.*s", p->pw_dir, (int)(slash - rel), rel) : xstrdup(p->pw_dir);
	char *called = whole ? xasprintf("Home Folder %s", day) : xstrdup(name);
	char *target = xasprintf("%s/%s", into, called);
	struct stat st;
	if (mkdirs(into, 0755) || stat(into, &st) || !S_ISDIR(st.st_mode)) {
		fprintf(stderr, "g4-backup: Can't make the folder %s: %s\n", into, strerror(errno));
		return X_FAIL;
	}
	if (!lstat(target, &st) && !replace && !both) {
		fprintf(stderr, "g4-backup: %s is there already.\n", target);
		return X_EXISTS;
	}
	/* (in the Trash with the folder it's mounted in, that disk would be emptied when the Trash is) */
	if (replace && !lstat(target, &st) && S_ISDIR(st.st_mode) && mounted_in(target)) {
		fprintf(stderr, "g4-backup: Another disk is mounted in %s. Eject it first. Nothing was changed.\n", target);
		return X_FAIL;
	}
	leftovers_clear(into);
	if ((r = room_here(from, into, 0, coarse)))
		return r;
	if (!begin())
		return X_STOPPED;
	/* Copied beside where it goes, and only renamed into place once all of it is there. */
	char *tmp = xasprintf("%s/" TMP "XXXXXX", into);
	int lock = mkdtemp(tmp) ? open(tmp, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW) : -1;
	if (lock < 0) {
		fprintf(stderr, "g4-backup: Can't write in %s: %s\n", into, strerror(errno));
		return X_FAIL;
	}
	flock(lock, LOCK_EX | LOCK_NB);
	char *got = xasprintf("%s/%s", tmp, called);
	if (split && ((whole && mkdir(got, 0700)) || chdir(whole ? got : tmp))) {
		fprintf(stderr, "g4-backup: Can't write in %s: %s\n", into, strerror(errno));
		return X_FAIL;
	}
	rsync_copy_args(&a, coarse, split);
	strs_add(&a, whole ? "%s/" : "%s", from);
	if (split)
		strs_add(&a, "here:.");
	else
		strs_add(&a, "%s/", whole ? got : tmp);
	r = rsync_run(a.v, -1, "", NULL, &problems, &full);
	read_last(who, from, &shut);
	if (split && chdir("/"))
		return X_FAIL;
	r = copy_result(r, &problems, full, top, whole ? got : tmp);
	/* Some of it couldn't be read: the rest is still theirs to have, if there is any. */
	int partly = r == X_PARTLY && !lstat(got, &st);
	r = partly ? 0 : r == X_PARTLY ? X_FAIL : r;
	r = r ? r : on_disk(into);
	/* But never in the place of what's there now, which may well be all of it, and newer: only beside it. */
	int beside = partly && !lstat(target, &st);
	char *kept = beside ? xstrdup(target) : NULL;
	if (!r && !beside && replace && !lstat(target, &st) && to_trash(target, p->pw_dir)) {
		fprintf(stderr, "g4-backup: Can't move the one that's there now to the Trash (%s), so nothing was changed.\n", strerror(errno));
		r = X_FAIL;
	}
	if (!r && (beside || rename_new(got, target))) {
		r = beside || errno == EEXIST ? X_EXISTS : X_FAIL;
		const char *dot = strrchr(called, '.');
		int stem = dot && dot != called && !strchr(dot, ' ') ? (int)(dot - called) : (int)strlen(called);
		for (int i = 1; r == X_EXISTS && (both || beside) && i < 1000; i++) {
			char num[16] = "";
			if (i > 1)
				snprintf(num, sizeof num, " %d", i);
			free(target);
			target = xasprintf("%s/%.*s (%sfrom %s%s)%s", into, stem, called, partly ? "part, " : "", day, num, called + stem);
			r = !rename_new(got, target) ? 0 : errno == EEXIST ? X_EXISTS : X_FAIL;
		}
		if (r)
			fprintf(stderr, "g4-backup: Can't put it in %s: %s\n", into, strerror(errno));
	}
	if (!r)
		dirs_lock(&shut, target);
	int here = open(into, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (here >= 0)
		remove_tree_at(here, strrchr(tmp, '/') + 1);
	r = r ? r : on_disk(into);
	if (!r) {
		char *e = path_escape(target);
		printf("restored %s\n", e);
		if (kept && !both)              /* (what was to be replaced wasn't) */
			printf("kept %s\n", path_escape(kept));
	}
	return !r && partly ? X_PARTLY : r;
}
