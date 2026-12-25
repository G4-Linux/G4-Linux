/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The stand-in's names again, for a 32-bit system with 64-bit time: there the libraries call __stat64_time64, __fstat64_time64, __ioctl_time64 and
 * __fcntl_time64, which Mesa's drm-shim doesn't know. Compiled with _TIME_BITS=64, so that stat() here is __stat64_time64. */
#define _GNU_SOURCE
#undef _FILE_OFFSET_BITS
#undef _TIME_BITS
#define _FILE_OFFSET_BITS 64
#define _TIME_BITS 64
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

extern int old_ioctl(int, unsigned long, ...) __asm__("ioctl");
extern int old_fcntl(int, int, ...) __asm__("fcntl");
extern int old_access(const char *, int) __asm__("access");
struct shim_fd; extern struct shim_fd *drm_shim_fd_lookup(int);
#define REAL(name) ({ static void *p; if (!p) p = dlsym(RTLD_NEXT, name); p; })

static int node(struct stat *s) { memset(s, 0, sizeof *s); s->st_rdev = makedev(226, 128); s->st_mode = S_IFCHR; return 0; }
int stat(const char *restrict path, struct stat *restrict s)
{
	if (!strcmp(path, "/dev/dri/renderD128")) { old_access(path, F_OK); return node(s); }
	if (!strcmp(path, "/sys/dev/char/226:128/device/drm")) return 0;
	if (!strncmp(path, "/dev/dri/", 9)) { errno = ENOENT; return -1; }
	return ((int (*)(const char *, struct stat *))REAL("__stat64_time64"))(path, s);
}
int fstat(int fd, struct stat *s) { return drm_shim_fd_lookup(fd) ? node(s) : ((int (*)(int, struct stat *))REAL("__fstat64_time64"))(fd, s); }
int ioctl(int fd, unsigned long r, ...) { va_list a; va_start(a, r); void *p = va_arg(a, void *); va_end(a); return drm_shim_fd_lookup(fd) ? old_ioctl(fd, r, p) : ((int (*)(int, unsigned long, ...))REAL("__ioctl_time64"))(fd, r, p); }
int fcntl(int fd, int c, ...) { va_list a; va_start(a, c); void *p = va_arg(a, void *); va_end(a); return drm_shim_fd_lookup(fd) ? old_fcntl(fd, c, p) : ((int (*)(int, int, ...))REAL("__fcntl_time64"))(fd, c, p); }
extern char *old_realpath(const char *, char *) __asm__("realpath");
char *__realpath_chk(const char *path, char *out, size_t n) { (void)n; return old_realpath(path, out); }
