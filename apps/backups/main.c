/* SPDX-License-Identifier: GPL-2.0-or-later */
/* g4-backup: G4 Linux's backups, the part that does the work. Backups (g4-backups) is its window. */
#include "engine.h"

#include <signal.h>
#include <sys/resource.h>
#include <sys/time.h>
#include <sys/file.h>
#include <sys/random.h>

static const char usage[] =
	"g4-backup: dated copies of the home folders on another disk\n"
	"\n"
	"  status                      how the backups are, as key=value\n"
	"  disks                       the disks here, and which can hold backups\n"
	"  setup UUID [--every daily|weekly|manual] [--system yes|no]\n"
	"                              keep this Mac's backups on that disk\n"
	"  set every=...|system=...    change that\n"
	"  forget                      stop backing up; the backups stay on the disk\n"
	"  run [--auto] [--background] back up now; --auto: only if it's time, and not on battery\n"
	"  stop                        stop a backup under way (the next goes on from there)\n"
	"  list                        the backups there are\n"
	"  verify [--all | BACKUP]     read the newest (or every, or that) backup and check each file\n"
	"  problems                    what the last backup couldn't copy\n"
	"  restore BACKUP PATH [--to FOLDER] [--replace | --keep-both] [--user LOGIN] [--anyway]\n"
	"                              PATH in the home folder back where it was, or into FOLDER\n"
	"  restore BACKUP . --merge | --to FOLDER\n"
	"                              the whole home folder: over the one here, or into FOLDER\n"
	"  remove BACKUP               delete a backup\n"
	"  accounts                    accounts in the backups that are nobody's on this Mac now\n"
	"  link OLD[:NUMBER] LOGIN     that old account is LOGIN's: the same person, after a clean install\n"
	"  unlink OLD[:NUMBER]         take that back\n"
	"  scan                        the backups, and copies of home folders, on the disks connected\n"
	"  import [--measure] backup UUID MAC BACKUP|latest LOGIN NEW-LOGIN\n"
	"  import [--measure] copy UUID FOLDER NEW-LOGIN\n"
	"                              a home folder from any Mac's backup into an account here\n"
	"\n"
	"When the disk is full, the oldest backups are deleted until there's room: never the newest, never the\n"
	"newest of those with the fewest problems (a home folder that wasn't there is the worst of them), and\n"
	"none at all if that still wouldn't be enough.\n";

/* A board from the spares shelf can have a blank serial number, or one that's all noughts: every such Mac's, and no mark of this one */
static int says_which(const char *b, ssize_t n)
{
	int seen = 0;
	char last = 0;
	for (ssize_t i = 0; i < n; i++)
		if (((b[i] >= '1' && b[i] <= '9') || ((b[i] | 32) >= 'a' && (b[i] | 32) <= 'z')) && b[i] != last) {
			seen++;
			last = b[i];
		}
	return seen >= 4;
}

/* A mark of this Mac's hardware, so a clean install finds its own backups again */
static void hardware(char out[33])
{
	static const char *const from[] = {P("/proc/device-tree/serial-number"), P("/sys/class/dmi/id/product_uuid"), P("/etc/machine-id")};
	char b[256];
	ssize_t n = 0;
	for (size_t i = 0; n <= 0 && i < sizeof from / sizeof *from; i++) {
		int fd = open(from[i], O_RDONLY | O_CLOEXEC);
		if (fd >= 0) {
			n = read(fd, b, sizeof b);
			close(fd);
			if (!says_which(b, n))
				n = 0;
		}
	}
	out[0] = 0;
	if (n <= 0)
		return;
	MD5 m;
	unsigned char d[16];
	md5_init(&m);
	md5_add(&m, "g4-backup", 9);
	md5_add(&m, b, (size_t)n);
	md5_end(&m, d);
	md5_hex(d, out);
}

static int every_ok(const char *v) { return !strcmp(v, "daily") || !strcmp(v, "weekly") || !strcmp(v, "manual"); }
static int yes_no(const char *v) { return !strcmp(v, "yes") || !strcmp(v, "no"); }

/* A secret on both this Mac and the disk, so that another disk can't be passed off as it (mac_open) */
static int key_new(int mac)
{
	unsigned char r[16];
	char hex[34];
	if (getrandom(r, sizeof r, 0) != sizeof r)
		return -1;
	md5_hex(r, hex);
	strcat(hex, "\n");
	mkdirs(P("/etc/g4linux"), 0755);
	for (int i = 0; i < 2; i++) {
		int dir = i ? AT_FDCWD : mac;
		const char *path = i ? KEY_FILE : "key", *new = i ? KEY_FILE ".new" : "key.new";
		unlinkat(dir, new, 0);
		int fd = openat(dir, new, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
		int bad = fd < 0 || write_all(fd, hex, strlen(hex)) || fsync(fd);
		if (fd >= 0)
			close(fd);
		if (bad || renameat(dir, new, dir, path))
			return -1;
	}
	return 0;
}

static int cmd_setup(int argc, char **argv)
{
	const char *uuid = argc ? argv[0] : "", *every = "daily", *system = "no";
	for (int i = 1; i < argc; i += 2)
		if (i + 1 < argc && !strcmp(argv[i], "--every") && every_ok(argv[i + 1]))
			every = argv[i + 1];
		else if (i + 1 < argc && !strcmp(argv[i], "--system") && yes_no(argv[i + 1]))
			system = argv[i + 1];
		else
			return X_USAGE;
	if (!*uuid || strlen(uuid) > 60)
		return X_USAGE;
	if (take_lock(0)) {
		complain("A backup is under way. Stop it first.");
		return X_BUSY;
	}
	int readonly = 0, root = disk_attach(uuid, &readonly);
	const Disk k = disk_used;
	if (root < 0)
		return X_NODISK;
	if (readonly) {
		complain("This disk is locked: it can be read but not written to.");
		return X_FAIL;
	}
	int folder = folder_open(root, 1);
	if (folder < 0)
		return X_FAIL;
	char hw[33], host[256] = "Mac", name[300] = "";
	hardware(hw);
	gethostname(host, sizeof host - 1);
	DIR *d = fdopendir(dup(folder));
	struct dirent *e;
	while (d && hw[0] && (e = readdir(d))) {
		char *p = xasprintf("%s/mac", e->d_name);
		Keys m = {0};
		if (e->d_name[0] != '.' && !keys_read_at(folder, p, &m) && !strcmp(keys_get(&m, "hardware", ""), hw))
			snprintf(name, sizeof name, "%s", e->d_name);
		keys_free(&m);
		free(p);
	}
	if (d)
		closedir(d);
	int fresh = !name[0];
	if (fresh) {
		unsigned char r[4];
		if (getrandom(r, sizeof r, 0) != sizeof r)
			return X_FAIL;
		for (char *c = host; *c; c++)
			if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9')))
				*c = '-';
		snprintf(name, sizeof name, "%.40s-%02x%02x%02x%02x", host[0] == '-' ? "Mac" : host, r[0], r[1], r[2], r[3]);
		gethostname(host, sizeof host - 1);
	}
	Keys m = {0};
	int mac = -1;
	keys_set(&m, "name", "%s", host);
	keys_set(&m, "hardware", "%s", hw);
	if ((fresh && mkdirat(folder, name, 0755)) || (mac = open_ours(folder, name)) < 0 ||
	    fchmod(mac, 0755) || key_new(mac) || keys_write_at(mac, "mac", &m, 0644) || syncfs(mac)) {
		complain("Can't write to this disk: %s", strerror(errno));
		return X_FAIL;
	}
	Keys c = {0}, st = {0};
	keys_set(&c, "uuid", "%s", k.uuid);
	keys_set(&c, "label", "%s", k.label[0] ? k.label : k.name);
	keys_set(&c, "folder", "%s", name);
	keys_set(&c, "every", "%s", every);
	keys_set(&c, "system", "%s", system);
	mkdirs(P("/etc/g4linux"), 0755);
	if (keys_write_at(AT_FDCWD, CONF, &c, 0644)) {
		complain("Can't write %s: %s", CONF, strerror(errno));
		return X_FAIL;
	}
	state_disk(&st, mac);
	state_save(&st);
	unlink(RUN_DIR "/desktop/offer");
	say("backups go on %s (%s), in %s%s", k.dev, k.uuid, name, fresh ? "" : ", which was there already");
	printf("%s %s\n", fresh ? "new" : "found", name);
	/* (after a clean install: whose older backups an administrator may want to give to whom) */
	Old *v;
	snprintf(mac_name, sizeof mac_name, "%.255s", name);
	int no = accounts_unlinked(mac, &v);
	for (int i = 0; i < no; i++)
		printf("unlinked %s %u\n", v[i].login, (unsigned)v[i].uid);
	return 0;
}

static int cmd_set(int argc, char **argv)
{
	Keys c;
	if (keys_read_at(AT_FDCWD, CONF, &c)) {
		complain("No backup disk has been chosen yet.");
		return X_NODISK;
	}
	for (int i = 0; i < argc; i++)
		if (!strncmp(argv[i], "every=", 6) && every_ok(argv[i] + 6))
			keys_set(&c, "every", "%s", argv[i] + 6);
		else if (!strncmp(argv[i], "system=", 7) && yes_no(argv[i] + 7))
			keys_set(&c, "system", "%s", argv[i] + 7);
		else
			return X_USAGE;
	return argc && !keys_write_at(AT_FDCWD, CONF, &c, 0644) ? 0 : X_USAGE;
}

static void put(const char *key, const char *val)
{
	char *v = path_escape(val);
	printf("%s=%s\n", key, v);
	free(v);
}

/* A g4-backup that has the lock: its PID, or 0 */
static pid_t running(void)
{
	Keys k;
	pid_t pid = 0;
	if (!keys_read_at(AT_FDCWD, RUN_DIR "/status", &k)) {
		pid = (pid_t)keys_num(&k, "pid", 0);
		char *p = xasprintf("/proc/%d/comm", (int)pid), b[32] = "";
		int fd = open(p, O_RDONLY | O_CLOEXEC);
		if (fd < 0 || read(fd, b, sizeof b - 1) <= 0 || strncmp(b, "g4-backup", 9) || strncmp(b, "g4-backups", 10) == 0)
			pid = 0;
		if (fd >= 0)
			close(fd);
		free(p);
	}
	keys_free(&k);
	return pid;
}

static int cmd_status(void)
{
	Keys c, s, r;
	int have = !keys_read_at(AT_FDCWD, CONF, &c);
	Disk k;
	printf("configured=%d\n", have);
	if (!have)
		return 0;
	for (int i = 0; i < c.n; i++)
		put(c.kv[i].key, c.kv[i].val);
	printf("connected=%d\n", !disk_find(keys_get(&c, "uuid", ""), &k));
	if (!keys_read_at(AT_FDCWD, STATE_DIR "/state", &s))
		for (int i = 0; i < s.n; i++)
			put(s.kv[i].key, s.kv[i].val);
	if (running() && !keys_read_at(AT_FDCWD, RUN_DIR "/status", &r))
		for (int i = 0; i < r.n; i++) {
			char *n = xasprintf("now-%s", r.kv[i].key);
			put(n, r.kv[i].val);
			free(n);
		}
	return 0;
}

static int cmd_disks(void)
{
	Disk *v;
	int n = disks_list(&v), old = 1;
	/* A disk that's just been changed for another: until udev has looked at it, its name would be the other's. */
	for (int t = 0; t < 10; t++) {
		old = 0;
		for (int i = 0; i < n; i++)
			old |= v[i].old_words;
		if (!old)
			break;
		usleep(300000);
		free(v);
		n = disks_list(&v);
	}
	for (int i = 0; i < n; i++) {
		if (v[i].old_words)
			continue;
		put("disk", v[i].uuid);
		put("ident", v[i].ident);
		put("device", v[i].dev);
		put("label", v[i].label);
		put("name", v[i].name);
		put("type", v[i].type);
		printf("size=%llu\nexternal=%d\nsystem=%d\nusable=%d\n", v[i].size, v[i].external, v[i].is_system, v[i].usable);
		put("why", v[i].why);
		puts("");
	}
	return 0;
}

static int cmd_stop(void)
{
	int fd = open(RUN_DIR "/lock", O_RDWR | O_CLOEXEC | O_NOFOLLOW);
	char b[16] = "";
	if (fd < 0 || !flock(fd, LOCK_EX | LOCK_NB) || pread(fd, b, sizeof b - 1, 0) <= 0 || atoi(b) < 2 || running() != atoi(b)) {
		complain("No backup is under way.");
		return X_FAIL;
	}
	if (kill(atoi(b), SIGTERM))
		return X_FAIL;
	kill(atoi(b), SIGCONT);         /* (one that stands still, too) */
	return 0;
}

static int mac_ro(int *mac)
{
	Keys c;
	int ro;
	if (keys_read_at(AT_FDCWD, CONF, &c)) {
		complain("No backup disk has been chosen yet.");
		return X_NODISK;
	}
	int root = disk_attach(keys_get(&c, "uuid", ""), &ro);
	*mac = root < 0 ? -1 : mac_open(root, &c);
	return *mac < 0 ? X_NODISK : 0;
}

static int cmd_list(void)
{
	int mac, r = mac_ro(&mac);
	Snap *s;
	if (r)
		return r;
	int n = snaps_list(mac, &s);
	for (int i = 0; i < n; i++)
		printf("%s %lld %d %d\n", s[i].name, s[i].time, s[i].problems, s[i].damaged);
	return 0;
}

/* The old accounts in the backups that are nobody's here: LOGIN NUMBER NAME */
static int cmd_accounts(void)
{
	int mac, r = mac_ro(&mac);
	Old *v;
	if (r)
		return r;
	int n = accounts_unlinked(mac, &v);
	for (int i = 0; i < n; i++) {
		char *e = path_escape(v[i].name);
		printf("%s %u %s\n", v[i].login, (unsigned)v[i].uid, e);
		free(e);
	}
	return 0;
}

static int cmd_remove(const char *name)
{
	int mac, r;
	if (!snap_seq(name, NULL))
		return X_USAGE;
	if (take_lock(0)) {
		complain("A backup is under way.");
		return X_BUSY;
	}
	if ((r = mac_ro(&mac)))
		return r;
	if (snap_hold(mac, name, 1) == -1) {
		complain("Files are being restored from that backup. Delete it when that's done.");
		return X_BUSY;
	}
	if (snap_delete(mac, name)) {
		complain("That backup couldn't be deleted: %s", strerror(errno));
		return X_FAIL;
	}
	syncfs(mac);
	Keys st;
	if (keys_read_at(AT_FDCWD, STATE_DIR "/state", &st))
		memset(&st, 0, sizeof st);
	state_disk(&st, mac);
	state_save(&st);
	return 0;
}

/* Whose a line is: the home folder it names first */
static int whose(const char *l, const User *u, int nu)
{
	const char *first = NULL;
	int is = -1;
	for (int i = 0; i < nu; i++) {
		char *in[2] = {xstrdup(u[i].home), xasprintf("home/%s", u[i].login)};
		for (int k = 0; k < 2; k++) {
			for (const char *p = l; (p = strstr(p, in[k])); p++) {
				char end = p[strlen(in[k])];
				if ((end == '/' || end == ')' || end == '"' || end == ',' || !end) && (!first || p < first)) {
					first = p;
					is = i;
				}
			}
			free(in[k]);
		}
	}
	return is;
}

/* What the last backup couldn't copy: all of it for root; for anyone else, what's theirs, and how much more there is */
static int cmd_problems(uid_t who)
{
	int fd = open(STATE_DIR "/problems", O_RDONLY | O_CLOEXEC);
	FILE *f = fd < 0 ? NULL : fdopen(fd, "r");
	char *l = NULL;
	size_t cap = 0;
	ssize_t n;
	User *u;
	int nu = users_list(&u), me = -1;
	for (int i = 0; i < nu; i++)
		if (u[i].uid == who)
			me = i;
	int others = 0;
	while (f && (n = getline(&l, &cap, f)) > 0) {
		if (l[n - 1] == '\n')
			l[n - 1] = 0;
		int is = who ? whose(l, u, nu) : -1;
		if (!who || (is >= 0 ? is == me : !strchr(l, '/')))
			puts(l);
		else
			others++;
	}
	if (others)
		printf("And %d more, in other people's home folders or the Mac's own settings.\n", others);
	return 0;
}

static int background(void)
{
	pid_t p = fork();
	if (p)
		_exit(p < 0 ? X_FAIL : 0);
	setsid();
	if (fork())
		_exit(0);
	int n = open("/dev/null", O_RDWR);
	dup2(n, 0);
	dup2(n, 1);
	dup2(n, 2);
	if (n > 2)
		close(n);
	return 0;
}

/* From udev: a filesystem has appeared. The backup disk: back up, if it's time. Another disk that could be it,
 * when none has been chosen: leave word (RUN_DIR/desktop/offer) for the desktop to ask, once. */
static int cmd_plugged(const char *dev)
{
	Keys c;
	Disk *v;
	/* (nor while the Mac's being set up: the disk may have somebody's only copy of their files on it, to bring) */
	if (!access(P("/etc/g4linux/setup-pending"), F_OK) || !access("/etc/runlevels/boot/g4-live", F_OK))
		return 0;              /* the CD's own system: nothing of it is worth keeping */
	background();
	sleep(2);                  /* (let udev write down what it has found) */
	int have = !keys_read_at(AT_FDCWD, CONF, &c);
	/* (a disk that was there when the Mac was started: the desktop comes first) */
	for (long s; have && (s = still_starting()); )
		sleep((unsigned)s);
	int n = disks_list(&v);
	for (int i = 0; i < n; i++) {
		if (strcmp(v[i].dev, dev))
			continue;
		if (have)
			return strcasecmp(v[i].uuid, keys_get(&c, "uuid", "")) ? 0 : cmd_run(1, 0);
		if (v[i].is_system || (!TESTING && (!v[i].external || v[i].size < 8000000000ull)) || !strcmp(v[i].type, "iso9660"))
			return 0;
		Keys o = {0};
		keys_set(&o, "uuid", "%s", v[i].uuid);
		keys_set(&o, "device", "%s", v[i].dev);
		keys_set(&o, "label", "%s", v[i].label[0] ? v[i].label : v[i].name);
		keys_set(&o, "size", "%llu", v[i].size);
		keys_set(&o, "usable", "%d", v[i].usable);
		mkdirs(RUN_DIR "/desktop", 0755);
		keys_write_at(AT_FDCWD, RUN_DIR "/desktop/offer", &o, 0644);
		return 0;
	}
	return 0;
}

int main(int argc, char **argv)
{
	const char *cmd = argc > 1 ? argv[1] : "", *px = getenv("PKEXEC_UID");
	uid_t who = px ? (uid_t)strtoul(px, NULL, 10) : getuid();
	if (px && !who && strcmp(px, "0"))
		return X_USAGE;
	/* restore.c's rsync starts its other half with this: the half that writes, and mustn't have the power to read everything */
	if (argc > 4 && !strcmp(cmd, "--as-receiver") && getuid()) {
		if (only_reading(READ_NO))
			return X_FAIL;
		execv("/usr/bin/rsync", argv + 3);
		return 14;
	}
	/* Nothing of the caller's surroundings is kept. */
	char *trash = TESTING && getenv("G4_BACKUP_TRASH") ? xstrdup(getenv("G4_BACKUP_TRASH")) : NULL;
	clearenv();
	setenv("PATH", "/usr/sbin:/usr/bin:/sbin:/bin", 1);
	setenv("LC_ALL", "C", 1);
	if (trash)
		setenv("G4_BACKUP_TRASH", trash, 1);
	for (int fd = 0; fd < 3; fd++)
		if (fcntl(fd, F_GETFD) < 0 && open("/dev/null", O_RDWR) != fd)
			return X_FAIL;
	umask(022);
	/* (nor the signals it ignores or holds back, or an alarm it has set: with SIGCHLD ignored, nobody learns that rsync has
	 * failed) */
	sigset_t none;
	sigemptyset(&none);
	static const struct itimerval off;
	setitimer(ITIMER_REAL, &off, NULL);
	setitimer(ITIMER_VIRTUAL, &off, NULL);
	setitimer(ITIMER_PROF, &off, NULL);
	for (int s = 1; s < 32; s++)
		signal(s, SIG_DFL);
	sigprocmask(SIG_SETMASK, &none, NULL);
	/* (nor its limits: one on how big a file can be would end rsync at the first that's bigger) */
	if (!geteuid()) {
		static const int free_of[] = {RLIMIT_FSIZE, RLIMIT_CPU, RLIMIT_DATA, RLIMIT_AS};
		struct rlimit l = {RLIM_INFINITY, RLIM_INFINITY};
		for (size_t i = 0; i < sizeof free_of / sizeof *free_of; i++)
			setrlimit(free_of[i], &l);
		l.rlim_cur = 8 << 20;
		setrlimit(RLIMIT_STACK, &l);
		if (!getrlimit(RLIMIT_NOFILE, &l) && l.rlim_cur < 1024) {
			l.rlim_cur = 1024;
			l.rlim_max = l.rlim_max < 1024 ? 1024 : l.rlim_max;
			setrlimit(RLIMIT_NOFILE, &l);
		}
	}
	int n = argc - 2;
	char **a = argv + 2;

	if (!strcmp(cmd, "status") && !n)
		return cmd_status();
	if (!strcmp(cmd, "disks") && !n)
		return cmd_disks();
	if (!*cmd || !strcmp(cmd, "--help") || !strcmp(cmd, "help")) {
		fputs(usage, stdout);
		return 0;
	}
	if (geteuid() != 0) {
		fprintf(stderr, "g4-backup: this needs an administrator: sudo g4-backup %s\n", cmd);
		return X_FAIL;
	}
	int r = X_USAGE;
	if (!strcmp(cmd, "setup"))
		r = cmd_setup(n, a);
	else if (!strcmp(cmd, "set"))
		r = cmd_set(n, a);
	else if (!strcmp(cmd, "forget") && !n) {
		r = unlink(CONF) && errno != ENOENT ? X_FAIL : 0;
		unlink(STATE_DIR "/state");
		unlink(STATE_DIR "/problems");
		unlink(RUN_DIR "/desktop/attention");
	} else if (!strcmp(cmd, "run")) {
		int automatic = 0, bg = 0, bad = 0;
		for (int i = 0; i < n; i++)
			if (!strcmp(a[i], "--auto")) automatic = 1;
			else if (!strcmp(a[i], "--background")) bg = 1;
			else bad = 1;
		if (!bad) {
			if (bg)
				background();
			r = cmd_run(automatic, !automatic);
		}
	} else if (!strcmp(cmd, "stop") && !n)
		r = cmd_stop();
	else if (!strcmp(cmd, "list") && !n)
		r = cmd_list();
	else if (!strcmp(cmd, "verify") && n <= 2) {
		int bg = n && !strcmp(a[n - 1], "--background");
		n -= bg;
		if (n <= 1 && (!n || !strcmp(a[0], "--all") || snap_seq(a[0], NULL))) {
			if (bg)
				background();
			r = cmd_verify(n && strcmp(a[0], "--all") ? a[0] : NULL, n && !strcmp(a[0], "--all"), who);
		}
	} else if (!strcmp(cmd, "problems") && !n)
		r = cmd_problems(who);
	else if (!strcmp(cmd, "browse") && !n)
		r = cmd_browse(who);
	else if (!strcmp(cmd, "restore"))
		r = cmd_restore(n, a, who);
	else if (!strcmp(cmd, "remove") && n == 1)
		r = cmd_remove(a[0]);
	else if (!strcmp(cmd, "accounts") && !n)
		r = cmd_accounts();
	else if ((!strcmp(cmd, "link") && n == 2) || (!strcmp(cmd, "unlink") && n == 1)) {
		int mac;
		if (!(r = mac_ro(&mac)))
			r = cmd_link(mac, a[0], n == 2 ? a[1] : NULL);
	} else if (!strcmp(cmd, "scan") && !n)
		r = cmd_scan();
	else if (!strcmp(cmd, "import"))
		r = cmd_import(n, a);
	else if (!strcmp(cmd, "plugged") && n == 1)
		r = cmd_plugged(a[0]);
	if (r == X_USAGE)
		fprintf(stderr, "g4-backup: that isn't something g4-backup does; g4-backup --help says what is\n");
	fflush(stdout);
	disk_detach();
	return r;
}
