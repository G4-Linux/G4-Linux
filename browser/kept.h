/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Scripts kept ready between visits (WebKit patches 0025 and 0281): how much of the disk they may take, and what becomes of
 * them when a page crashes.
 *
 * settings.ini has the person's choice, scripts-mb= under [engine]: 0 keeps none, up to KEPT_MOST_MB. Without it, 5% of the
 * free disk, from 64 to 256 MB. G4_BROWSER_SCRIPTS_MB= is the same for one start. The engine holds itself to a quarter of what
 * is free as well, whatever is chosen, and keeps nothing more where less than 256 MB would be left.
 *
 * A damaged file must not crash the same page twice. So when a page's process crashes, its scripts are put aside at once, by
 * one rename, and the page starts without any. What wasn't used lately is then put back on a thread of its own, and the rest is
 * deleted; when pages crash twice within KEPT_AGAIN, nothing is put back. A store of some GB is thousands of files: too many to
 * delete while the window waits, and too much to lose for one page. The folder itself stays: the sandbox binds it.
 *
 * The pages' processes may write in this folder, and the Browser, which isn't in their sandbox, sorts and deletes in it. So
 * nothing here goes by a path: every folder is opened within the one it's in, never through a link, and what's in it is
 * renamed and deleted within that. A link is deleted, whatever it points to. Only folders named by eight hexadecimal digits,
 * as the engine names them, and plain files in them are kept. */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <gio/gio.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define KEPT_MOST_MB 4096
#define KEPT_LATELY 3600        /* seconds: the page may have used it, or an earlier one of the same process */
#define KEPT_AGAIN 600          /* seconds */
#define KEPT_SAME 5             /* seconds: tabs that share a process all hear of its one crash */
#define KEPT_ASIDE ".aside"     /* NAME.SINCE-PID-NUMBER.aside: what was used from SINCE on doesn't go back to NAME; 0: nothing */

static int kept_mb(const char *path, const char *dir)
{
	const char *env = g_getenv("G4_BROWSER_SCRIPTS_MB");
	g_autoptr(GKeyFile) k = g_key_file_new();
	g_autofree char *chosen = env && *env ? g_strdup(env) :
		g_key_file_load_from_file(k, path, G_KEY_FILE_NONE, NULL) ? g_key_file_get_string(k, "engine", "scripts-mb", NULL) : NULL;
	if (chosen && g_ascii_isdigit(*chosen))
		return (int)MIN(g_ascii_strtoull(chosen, NULL, 10), KEPT_MOST_MB);
	g_autoptr(GFile) f = g_file_new_for_path(dir);
	g_autoptr(GFileInfo) i = g_file_query_filesystem_info(f, G_FILE_ATTRIBUTE_FILESYSTEM_FREE, NULL, NULL);
	guint64 free_mb = i ? g_file_info_get_attribute_uint64(i, G_FILE_ATTRIBUTE_FILESYSTEM_FREE) >> 20 : 0;
	return (int)CLAMP(free_mb / 20, 64, 256);
}

static gboolean kept_name(const char *name)
{
	return strspn(name, "0123456789abcdefABCDEF") == 8 && (!name[8] || name[8] == '.');
}

static gint64 kept_since(const char *name)
{
	return kept_name(name) && name[8] && g_str_has_suffix(name, KEPT_ASIDE) ? MAX(g_ascii_strtoll(name + 9, NULL, 10), 0) : 0;
}

/* What's put aside from a folder, or a folder that was found in one. */
static gboolean kept_put_aside(int from, const char *name, int root, gint64 since)
{
	static gint number;
	char to[96];
	snprintf(to, sizeof to, "%.8s.%" G_GINT64_FORMAT "-%d-%d" KEPT_ASIDE, kept_name(name) ? name : "00000000", since,
	         (int)getpid(), g_atomic_int_add(&number, 1));
	return renameat(from, name, root, to) == 0;
}

static DIR *kept_open(int in, const char *name)
{
	int fd = openat(in, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	DIR *d = fd < 0 ? NULL : fdopendir(fd);
	if (fd >= 0 && !d)
		close(fd);
	return d;
}

static const char *kept_next(DIR *d)
{
	struct dirent *e;
	while (d && (e = readdir(d)))
		if (strcmp(e->d_name, ".") && strcmp(e->d_name, ".."))
			return e->d_name;
	return NULL;
}

/* One entry of the store that isn't a folder of the engine's. TRUE: there's more to do. */
static gboolean kept_sort_one(int root, const char *name)
{
	gint64 since = kept_since(name), now = g_get_real_time() / G_USEC_PER_SEC;
	DIR *home = NULL;
	if (since) {      /* (opened before the folder that's sorted: see kept_aside) */
		char to[9];
		g_strlcpy(to, name, sizeof to);
		if (!(home = kept_open(root, to))) {
			unlinkat(root, to, 0);
			mkdirat(root, to, 0700);
			home = kept_open(root, to);
		}
	}
	gboolean more = FALSE;
	const char *n;
	DIR *d = kept_open(root, name);
	while ((n = kept_next(d))) {
		struct stat st;
		/* (used later than now: the clock has been set since) */
		if (home && g_str_has_suffix(n, ".jsbc") && fstatat(dirfd(d), n, &st, AT_SYMLINK_NOFOLLOW) == 0 && S_ISREG(st.st_mode) &&
		    st.st_mtime < since && st.st_mtime <= now && fstatat(dirfd(home), n, &st, AT_SYMLINK_NOFOLLOW) != 0 &&
		    renameat(dirfd(d), n, dirfd(home), n) == 0)
			continue;
		if (unlinkat(dirfd(d), n, 0) != 0 && errno == EISDIR)
			more |= kept_put_aside(dirfd(d), n, root, 0);
	}
	if (d)
		closedir(d);
	if (unlinkat(root, name, d ? AT_REMOVEDIR : 0) != 0)
		more |= errno == ENOTEMPTY;
	if (home) {
		unlinkat(dirfd(home), "total", 0);   /* counted anew by the next page that keeps a script */
		closedir(home);
	}
	return more;
}

static gboolean kept_stays(int root, const char *name)
{
	struct stat st;
	return kept_name(name) && !name[8] && fstatat(root, name, &st, AT_SYMLINK_NOFOLLOW) == 0 && S_ISDIR(st.st_mode);
}

/* On its own thread. */
static gpointer kept_sort(gpointer data)
{
	static GMutex one;
	g_autofree char *dir = data;
	int root = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	g_mutex_lock(&one);
	gboolean more = root >= 0;
	for (int round = 0; more && round < 100; round++) {      /* (a folder in a folder takes one more) */
		DIR *all = kept_open(root, ".");
		const char *name;
		more = FALSE;
		while ((name = kept_next(all)))
			if (!kept_stays(root, name))
				more |= kept_sort_one(root, name);
		if (all)
			closedir(all);
	}
	g_mutex_unlock(&one);
	if (root >= 0)
		close(root);
	return NULL;
}

/* since: from when on what was used isn't put back; 0: nothing is; -1: nothing is put aside, and only what an earlier
 * Browser was ended in the middle of is finished. */
static void kept_aside(const char *dir, gint64 since)
{
	int root = dir ? open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC) : -1;
	if (root < 0)
		return;
	gboolean any = FALSE;
	const char *name;
	/* What's aside already first, and then the engine's folder. The thread opens the two the other way round. So whatever it's
	 * at just now, it puts back into a folder that's aside itself by then, or doesn't find what it was to put back. */
	for (int engines = 0; engines < 2; engines++) {
		DIR *d = kept_open(root, ".");
		while ((name = kept_next(d))) {
			if (kept_stays(root, name) != engines)
				continue;
			any |= !engines;
			if (engines ? since >= 0 : !since && kept_since(name))
				any |= kept_put_aside(root, name, root, since);
		}
		if (d)
			closedir(d);
	}
	close(root);
	if (any)
		g_thread_unref(g_thread_new("kept scripts", kept_sort, g_strdup(dir)));
}

/* A page's process has crashed; begun: when that page began to load; steady: now; both by a clock that nobody sets, seconds. */
static void kept_crashed(const char *dir, gint64 begun, gint64 steady)
{
	static gint64 last = -KEPT_AGAIN;
	if (begun < last && steady - last <= KEPT_SAME)
		return;
	gboolean again = steady - last < KEPT_AGAIN;
	last = steady;
	kept_aside(dir, again ? 0 : MAX(g_get_real_time() / G_USEC_PER_SEC - MAX(steady - begun, KEPT_LATELY), 1));
}

/* What the page processes started from now on get. */
static void kept_apply(const char *path, const char *dir)
{
	int mb = kept_mb(path, dir);
	g_autofree char *size = g_strdup_printf("%d", mb);
	kept_aside(dir, mb ? -1 : 0);
	if (mb) {
		g_setenv("WEBKIT_SCRIPT_CACHE_DIR", dir, TRUE);
		g_setenv("WEBKIT_SCRIPT_CACHE_SIZE_MB", size, TRUE);
	} else {
		g_unsetenv("WEBKIT_SCRIPT_CACHE_DIR");
		g_unsetenv("WEBKIT_SCRIPT_CACHE_SIZE_MB");
	}
}
