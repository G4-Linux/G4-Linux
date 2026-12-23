/* SPDX-License-Identifier: GPL-2.0-or-later */
/* libaroha.so: for the launch page's screenshots only (LD_PRELOAD in shots.sh). The
 * programs on the screenshot screen see their user as a made-up person, Aroha Tane,
 * whose home is the screen's own copy of the sample home ($HOME), so no shot shows the name
 * of whoever ran the VM, and the computer's name is "g4" (not the VM's). Only the running
 * user's own entry changes.
 *
 * And the time of day is the sample home's: G4SITE_CLOCK seconds from the real one (shots.sh), so that
 * every picture has the same morning in it, whenever it was taken. The clocks that measure how long
 * something takes (CLOCK_MONOTONIC) are left alone.
 *
 * And a CD in the drive (sample-discs.py): G4SITE_CD names a file with where each of its songs begins, which answers
 * as a drive with that disc in it does.
 *
 * And the release is G4 Linux 27, not the VM's own: /etc/os-release is G4SITE_OS_RELEASE's file. Its logs are samples
 * too: with G4SITE_LOGS a folder (sample-logs.py), that is /var/log.
 *
 * And for Activity Monitor, the computer is a G4: with G4SITE_G4 a folder (replay.py), its /proc and /sys are the
 * figures recorded on a PowerBook, and it has one processor and that PowerBook's system users. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/cdrom.h>
#include <pwd.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

#define HOST "g4"

static time_t ahead(void)
{
	static int known;
	static time_t s;
	if (!known) {
		const char *e = getenv("G4SITE_CLOCK");
		s = e ? (time_t)atoll(e) : 0;
		known = 1;
	}
	return s;
}

int clock_gettime(clockid_t c, struct timespec *t)
{
	int r = syscall(SYS_clock_gettime, c, t);
	if (!r && (c == CLOCK_REALTIME || c == CLOCK_REALTIME_COARSE))
		t->tv_sec += ahead();
	return r;
}

int gettimeofday(struct timeval *restrict tv, void *restrict tz)
{
	struct timespec t;
	(void)tz;
	clock_gettime(CLOCK_REALTIME, &t);
	tv->tv_sec = t.tv_sec;
	tv->tv_usec = t.tv_nsec / 1000;
	return 0;
}

time_t time(time_t *out)
{
	struct timespec t;
	clock_gettime(CLOCK_REALTIME, &t);
	if (out)
		*out = t.tv_sec;
	return t.tv_sec;
}

/* Where PATH is, for these: in one of the samples, or itself. */
static const char *instead(const char *path)
{
	static __thread char at[2][PATH_MAX];
	static __thread int which;
	if (!path || path[0] != '/')
		return path;
	if (!strcmp(path, "/etc/os-release")) {
		const char *o = getenv("G4SITE_OS_RELEASE");
		return o ? o : path;
	}
	const char *l = NULL;
	if (!strncmp(path, "/var/log", 8) && (!path[8] || path[8] == '/')) {
		l = getenv("G4SITE_LOGS");
		path += l ? 8 : 0;
	} else if (!strncmp(path, "/proc", 5) || !strncmp(path, "/sys/", 5) || !strncmp(path, "/run/g4linux/", 13)) {
		l = strncmp(path, "/proc/self", 10) ? getenv("G4SITE_G4") : NULL;
	}
	if (!l)
		return path;
	which = !which;
	snprintf(at[which], sizeof at[which], "%s%s", l, path);
	return at[which];
}

/* A file made just now, for the pictures, but last changed on a day before: made when it was last changed, not after
 * it, and never read in the future. */
int statx(int dir, const char *restrict path, int flags, unsigned mask, struct statx *restrict s)
{
	int r = syscall(SYS_statx, dir, instead(path), flags, mask, s);
	if (!r && ahead()) {
		if (s->stx_btime.tv_sec > s->stx_mtime.tv_sec)
			s->stx_btime = s->stx_mtime;
		if (s->stx_atime.tv_sec > time(NULL))
			s->stx_atime.tv_sec = time(NULL) - 600;
	}
	return r;
}

#define OPENS(name) \
int name(const char *path, int flags, ...) \
{ \
	va_list ap; \
	va_start(ap, flags); \
	int mode = flags & (O_CREAT | O_TMPFILE) ? va_arg(ap, int) : 0; \
	va_end(ap); \
	return syscall(SYS_openat, AT_FDCWD, instead(path), flags, mode); \
}
OPENS(open)
OPENS(open64)

#define FOPENS(name) \
FILE *name(const char *restrict path, const char *restrict how) \
{ \
	static FILE *(*next)(const char *, const char *); \
	if (!next) \
		next = dlsym(RTLD_NEXT, #name); \
	return next(instead(path), how); \
}
FOPENS(fopen)
FOPENS(fopen64)

int access(const char *path, int how)
{
	return syscall(SYS_faccessat, AT_FDCWD, instead(path), how);
}

#define STATS(name, type) \
int name(const char *restrict path, struct type *restrict s) \
{ \
	static int (*next)(const char *, struct type *); \
	if (!next) \
		next = dlsym(RTLD_NEXT, #name); \
	return next(instead(path), s); \
}
STATS(stat, stat)
STATS(stat64, stat64)
STATS(lstat, stat)
STATS(lstat64, stat64)

/* (whose a recorded process is: replay.py has it in its file's time) */
#define OWNED 1000000
int fstat(int fd, struct stat *s)
{
	static int (*next)(int, struct stat *);
	if (!next)
		next = dlsym(RTLD_NEXT, "fstat");
	int r = next(fd, s);
	if (!r && s->st_mtime >= OWNED && s->st_mtime < OWNED + 65536 && getenv("G4SITE_G4"))
		s->st_uid = s->st_mtime - OWNED == 1000 ? getuid() : s->st_mtime - OWNED;
	return r;
}

/* (the recorded processes aren't here: their numbers may be somebody's, so none is ever signalled) */
int kill(pid_t p, int what)
{
	return getenv("G4SITE_G4") ? 0 : syscall(SYS_kill, p, what);
}

long sysconf(int what)
{
	static long (*next)(int);
	if (!next)
		next = dlsym(RTLD_NEXT, "sysconf");
	return what == _SC_NPROCESSORS_ONLN && getenv("G4SITE_G4") ? 1 : next(what);
}

DIR *opendir(const char *path)
{
	static DIR *(*next)(const char *);
	if (!next)
		next = dlsym(RTLD_NEXT, "opendir");
	return next(instead(path));
}

/* The sample CD: where its songs begin, in sectors, and where the last one ends. */
static int cd_starts(const char *path, int *at)
{
	FILE *f = fopen(path, "re");
	int n = 0;
	while (f && n < 99 && fscanf(f, "%d", at + n) == 1)
		n++;
	if (f)
		fclose(f);
	return n - 1;
}

int ioctl(int fd, unsigned long what, ...)
{
	va_list ap;
	va_start(ap, what);
	void *arg = va_arg(ap, void *);
	va_end(ap);
	const char *cd = getenv("G4SITE_CD");
	if (cd && (what >> 8) == 0x53) {
		char link[64], is[PATH_MAX];
		snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
		ssize_t n = readlink(link, is, sizeof is - 1);
		is[n > 0 ? n : 0] = 0;
		if (!strcmp(is, cd)) {
			int at[99], songs = cd_starts(cd, at);
			struct cdrom_tochdr *h = arg;
			struct cdrom_tocentry *e = arg;
			switch (what) {
			case CDROM_DRIVE_STATUS: return CDS_DISC_OK;
			case CDROM_DISC_STATUS: return CDS_AUDIO;
			case CDROM_MEDIA_CHANGED: return 0;
			case CDROMREADTOCHDR: h->cdth_trk0 = 1; h->cdth_trk1 = songs; return 0;
			case CDROMREADTOCENTRY:
				e->cdte_ctrl = 0;
				e->cdte_addr.lba = at[e->cdte_track == CDROM_LEADOUT ? songs : e->cdte_track - 1];
				return 0;
			}
			errno = EINVAL;
			return -1;
		}
	}
	return syscall(SYS_ioctl, fd, what, arg);
}

int gethostname(char *name, size_t len)
{
	if (!name || len < sizeof HOST)
		return -1;
	memcpy(name, HOST, sizeof HOST);
	return 0;
}

int uname(struct utsname *u)
{
	static int (*real)(struct utsname *);
	if (!real)
		real = dlsym(RTLD_NEXT, "uname");
	int r = real(u);
	if (!r)
		snprintf(u->nodename, sizeof u->nodename, "%s", HOST);
	return r;
}

/* A system user of the recorded PowerBook's (DIR/users: number and name). */
static void recorded(struct passwd *p, uid_t u)
{
	static char name[40];
	char at[PATH_MAX];
	const char *d = getenv("G4SITE_G4");
	snprintf(at, sizeof at, "%s/users", d ? d : "");
	FILE *f = d ? fopen(at, "re") : NULL;
	unsigned n;
	while (f && p && fscanf(f, "%u %39s", &n, name) == 2)
		if (n == u) {
			p->pw_name = name;
			break;
		}
	if (f)
		fclose(f);
}

static void fix(struct passwd *p)
{
	if (p && p->pw_uid == getuid()) {
		p->pw_name = (char *)"aroha";
		p->pw_gecos = (char *)"Aroha Tane";
		p->pw_dir = getenv("HOME") ? getenv("HOME") : (char *)"/home/aroha";
	}
}

struct passwd *getpwuid(uid_t u)
{
	static struct passwd *(*real)(uid_t);
	if (!real)
		real = dlsym(RTLD_NEXT, "getpwuid");
	static struct passwd none;
	struct passwd *p = real(u);
	if (!p && getenv("G4SITE_G4")) {
		p = &none;
		p->pw_uid = u;
	}
	if (u != getuid())
		recorded(p, u);
	fix(p);
	return p && p->pw_name ? p : NULL;
}

int getpwuid_r(uid_t u, struct passwd *pw, char *buf, size_t n, struct passwd **res)
{
	static int (*real)(uid_t, struct passwd *, char *, size_t, struct passwd **);
	if (!real)
		real = dlsym(RTLD_NEXT, "getpwuid_r");
	int r = real(u, pw, buf, n, res);
	if (!r && res && *res)
		fix(*res);
	return r;
}

struct passwd *getpwnam(const char *name)
{
	static struct passwd *(*real)(const char *);
	if (!real)
		real = dlsym(RTLD_NEXT, "getpwnam");
	if (name && !strcmp(name, "aroha"))
		return getpwuid(getuid());
	struct passwd *p = real(name);
	fix(p);
	return p;
}

int getpwnam_r(const char *name, struct passwd *pw, char *buf, size_t n, struct passwd **res)
{
	static int (*real)(const char *, struct passwd *, char *, size_t, struct passwd **);
	if (!real)
		real = dlsym(RTLD_NEXT, "getpwnam_r");
	if (name && !strcmp(name, "aroha"))
		return getpwuid_r(getuid(), pw, buf, n, res);
	int r = real(name, pw, buf, n, res);
	if (!r && res && *res)
		fix(*res);
	return r;
}
