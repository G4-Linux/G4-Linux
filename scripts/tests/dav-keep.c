/* SPDX-License-Identifier: GPL-2.0-or-later */
/* For dav-keep.sh, two things made of this one file.
 *
 * With -DSHIM, a library to load before a program (LD_PRELOAD), for a folder whose path ends with KEEP_DIR:
 *   KEEP_FAIL=N   the disk fails after N of its names (readdir gives an error, not an end)
 *   KEEP_RUN=CMD  CMD is run, and waited for, just before the KEEP_AT'th of its item files is opened to be read
 *
 * Without it, what somebody does in the window: "forget ID" takes the account away, as the minus in the Accounts pane does
 * (accounts-ui.c), "forget --rename FOLDER NAME" and "forget --delete FOLDER" do that to a calendar or an address book. */
#ifdef SHIM
#define _GNU_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static DIR *the_dir;
static int names, files, ran;

static int ends(const char *s, const char *with)
{
	size_t n = strlen(s), m = with ? strlen(with) : 0;
	return m && n >= m && !strcmp(s + n - m, with);
}

DIR *opendir(const char *path)
{
	static DIR *(*real)(const char *);
	if (!real)
		real = dlsym(RTLD_NEXT, "opendir");
	DIR *d = real(path);
	if (d && getenv("KEEP_FAIL") && ends(path, getenv("KEEP_DIR")))
		the_dir = d, names = 0;
	return d;
}

static int fails(DIR *d)
{
	if (!d || d != the_dir || names++ < atoi(getenv("KEEP_FAIL")))
		return 0;
	errno = EIO;
	return 1;
}

struct dirent *readdir(DIR *d)
{
	static struct dirent *(*real)(DIR *);
	if (!real)
		real = dlsym(RTLD_NEXT, "readdir");
	return fails(d) ? NULL : real(d);
}

struct dirent64 *readdir64(DIR *d)
{
	static struct dirent64 *(*real)(DIR *);
	if (!real)
		real = dlsym(RTLD_NEXT, "readdir64");
	return fails(d) ? NULL : real(d);
}

static void before(const char *path, int flags)
{
	const char *cmd = getenv("KEEP_RUN"), *slash = strrchr(path, '/');
	if (!cmd || ran || (flags & O_ACCMODE) != O_RDONLY || !slash || (!ends(path, ".ics") && !ends(path, ".vcf")))
		return;
	char dir[4096];
	if ((size_t)(slash - path) >= sizeof dir)
		return;
	memcpy(dir, path, slash - path);
	dir[slash - path] = 0;
	if (!ends(dir, getenv("KEEP_DIR")) || ++files != atoi(getenv("KEEP_AT")))
		return;
	ran = 1;
	char *run = strdup(cmd);
	unsetenv("LD_PRELOAD");
	if (system(run) != 0)
		_exit(98);
	free(run);
}

int open(const char *path, int flags, ...)
{
	static int (*real)(const char *, int, ...);
	if (!real)
		real = dlsym(RTLD_NEXT, "open");
	va_list ap;
	va_start(ap, flags);
	int mode = flags & (O_CREAT | O_TMPFILE) ? va_arg(ap, int) : 0;
	va_end(ap);
	before(path, flags);
	return real(path, flags, mode);
}

int open64(const char *path, int flags, ...)
{
	static int (*real)(const char *, int, ...);
	if (!real)
		real = dlsym(RTLD_NEXT, "open64");
	va_list ap;
	va_start(ap, flags);
	int mode = flags & (O_CREAT | O_TMPFILE) ? va_arg(ap, int) : 0;
	va_end(ap);
	before(path, flags);
	return real(path, flags, mode);
}
#else
#include "dav.h"

int main(int argc, char **argv)
{
	if (argc == 4 && !strcmp(argv[1], "--rename"))
		return !vdir_set_name(argv[2], argv[3], NULL, NULL);
	if (argc == 3 && !strcmp(argv[1], "--delete"))
		return !vdir_delete(argv[2], NULL);
	g_autoptr(GPtrArray) list = accounts_load();
	Account *a = argc > 1 ? account_find(list, argv[1]) : NULL;
	if (!a)
		return 1;
	g_ptr_array_remove(list, a);
	if (!accounts_save(list, NULL))
		return 1;
	password_forget(argv[1]);
	for (int i = 0; i < 2; i++) {
		g_autofree char *root = vdir_root(i ? DAV_CARDDAV : DAV_CALDAV), *left = vdir_unsent(root, argv[1]);
		vdir_forget_account(root, argv[1]);
		if (left)
			g_print("not sent: %s\n", left);
	}
	return 0;
}
#endif
