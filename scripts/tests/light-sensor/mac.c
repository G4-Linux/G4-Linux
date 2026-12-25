/* SPDX-License-Identifier: GPL-2.0-or-later
 * mac.c: what pbbuttonsd meets on a Mac, from files in /mac (scripts/tests/light-sensor.sh). In /etc/ld.so.preload.
 *   /mac/written       every level written to a backlight, one a line, with the time before it. Each write takes as
 *                      long as radeon's driver does over one (0.2 s)
 *   /mac/sensor        the light sensor's four bytes, for the I2C one and the PMU's
 *   /mac/env           the PMU's byte about the lid (1: closed) and the mains (4)
 *   /mac/keyboard      every level of the keyboard's light
 *   /mac/keys          a FIFO for /dev/input/event0: a key pressed is a struct input_event written to it
 *   /mac/held-up       seconds that pbbuttonsd waits before its first level (if it's there)
 *   /mac/device-tree, /mac/pmu   in place of those in /proc */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <dirent.h>
#include <time.h>
#include <unistd.h>

#define REAL(f) ((__typeof__(&f))dlsym(RTLD_NEXT, #f))
int __ioctl_time64(int fd, unsigned long what, ...);
static int pmu = -1, adb = -1, i2c = -1;
static unsigned char ask[32];

static const char *there(const char *path, char *buf, size_t n)
{
	if (!strncmp(path, "/proc/device-tree", 17) || !strncmp(path, "/proc/pmu", 9)) {
		snprintf(buf, n, "/mac/%s", path + 6);
		return buf;
	}
	return path;
}
static int level_file(const char *p) { return !strncmp(p, "/sys/class/backlight/", 21) && strstr(p, "/brightness"); }
static void stamp(char *buf, size_t n)
{
	struct timespec t;
	usleep(200000);
	clock_gettime(CLOCK_MONOTONIC, &t);
	snprintf(buf, n, "%lld.%03ld ", (long long)t.tv_sec, t.tv_nsec / 1000000);
}
/* The level written last, as a file to read. */
static const char *level_now(char *buf, size_t n)
{
	char line[64], last[64] = "0\n";
	FILE *f = REAL(fopen64)("/mac/written", "r");
	while (f && fgets(line, sizeof line, f))
		if (strchr(line, ' '))
			snprintf(last, sizeof last, "%s", strchr(line, ' ') + 1);
	if (f)
		fclose(f);
	snprintf(buf, n, "/mac/level.%d", (int)getpid());
	if ((f = REAL(fopen64)(buf, "w"))) {
		fputs(last, f);
		fclose(f);
	}
	return buf;
}

FILE *fopen64(const char *path, const char *mode)
{
	char buf[300], t[40];
	if (level_file(path)) {
		static int before;
		FILE *h;
		if (*mode == 'r')
			return REAL(fopen64)(level_now(buf, sizeof buf), mode);
		if (!before++ && (h = REAL(fopen64)("/mac/held-up", "r"))) {
			sleep(fgetc(h) - '0');
			fclose(h);
		}
		FILE *f = REAL(fopen64)("/mac/written", "a");
		stamp(t, sizeof t);
		if (f)
			fputs(t, f);
		return f;
	}
	return REAL(fopen64)(there(path, buf, sizeof buf), mode);
}

DIR *opendir(const char *path)
{
	char buf[300];
	return REAL(opendir)(there(path, buf, sizeof buf));
}

int open64(const char *path, int flags, ...)
{
	char buf[300], t[40];
	va_list a;
	va_start(a, flags);
	int mode = va_arg(a, int), fd;
	va_end(a);
	if (!strcmp(path, "/dev/pmu"))
		return pmu = REAL(open64)("/mac/interrupts", O_RDWR);     /* (a FIFO: no interrupts come) */
	if (!strncmp(path, "/dev/input/event", 16))
		return REAL(open64)(path[16] == '0' && !path[17] ? "/mac/keys" : "/none", O_RDWR);
	if (!strcmp(path, "/dev/adb"))
		return adb = REAL(open64)("/dev/null", O_RDWR);
	if (!strncmp(path, "/dev/i2c-", 9))
		return i2c = REAL(open64)("/mac/sensor", O_RDONLY);
	if (level_file(path)) {
		if ((flags & O_ACCMODE) == O_RDONLY)
			return REAL(open64)(level_now(buf, sizeof buf), flags);
		fd = REAL(open64)("/mac/written", O_WRONLY | O_APPEND);
		stamp(t, sizeof t);
		if (REAL(write)(fd, t, strlen(t)) < 0)
			abort();
		return fd;
	}
	return REAL(open64)(there(path, buf, sizeof buf), flags, mode);
}

int close(int fd)
{
	if (fd == i2c)
		i2c = -1;
	return REAL(close)(fd);
}

/* (The name glibc gives it in programs with a 64-bit time.) */
int __ioctl_time64(int fd, unsigned long what, ...)
{
	va_list a;
	va_start(a, what);
	void *arg = va_arg(a, void *);
	va_end(a);
	return fd >= 0 && (fd == pmu || fd == adb || fd == i2c) ? 0 : REAL(__ioctl_time64)(fd, what, arg);
}

static void keyboard(int level)
{
	FILE *f = REAL(fopen64)("/mac/keyboard", "a");
	if (f) {
		fprintf(f, "%d\n", level);
		fclose(f);
	}
}

ssize_t write(int fd, const void *buf, size_t n)
{
	const unsigned char *b = buf;
	if (fd >= 0 && fd == adb) {
		memset(ask, 0, sizeof ask);
		memcpy(ask, b, n < sizeof ask ? n : sizeof ask);
		if (n == 5 && b[1] == 0x4f && !b[2])
			keyboard(b[4]);
		return n;
	}
	if (fd >= 0 && fd == i2c) {
		if (n == 3)
			keyboard(b[1] << 4 | b[2] >> 4);
		return n;
	}
	return REAL(write)(fd, buf, n);
}

static int bytes(const char *file, unsigned char *to, int n)
{
	int fd = REAL(open64)(file, O_RDONLY), got = fd < 0 ? 0 : REAL(read)(fd, to, n);
	if (fd >= 0)
		REAL(close)(fd);
	return got;
}

ssize_t read(int fd, void *buf, size_t n)
{
	unsigned char *b = buf, s[4] = {0};
	if (fd < 0 || fd != adb)
		return REAL(read)(fd, buf, n);
	if (ask[0] != 6)                /* PMU_PACKET; nothing on the ADB */
		return 0;
	b[0] = ask[1];
	switch (ask[1]) {
	case 0xea: b[1] = 12; return 2;                         /* PMU_GET_VERSION */
	case 0xdc: return 1 + bytes("/mac/env", b + 1, 1);      /* PMU_GET_COVER */
	case 0x4f:                                              /* the 5,8's and 5,9's sensor, low byte first */
		bytes("/mac/sensor", s, 4);
		b[1] = s[1]; b[2] = s[0]; b[3] = s[3]; b[4] = s[2];
		return 5;
	}
	return 0;
}
