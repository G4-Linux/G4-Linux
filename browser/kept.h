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
 * one rename, and the page starts without any; what wasn't used lately is then put back on a thread of its own, and the rest is
 * deleted. A store of some GB is thousands of files: too many to delete while the window waits, and too much to lose for one
 * page. The folder itself stays: the sandbox binds it. */
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <string.h>
#include <unistd.h>

#define KEPT_MOST_MB 4096
#define KEPT_LATELY 3600        /* seconds: the page may have used it, or an earlier one of the same process */
#define KEPT_ASIDE ".aside"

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

static void kept_delete(const char *folder)
{
	GDir *d = g_dir_open(folder, 0, NULL);
	const char *name;
	while (d && (name = g_dir_read_name(d))) {
		g_autofree char *file = g_build_filename(folder, name, NULL);
		g_unlink(file);
	}
	if (d)
		g_dir_close(d);
	if (g_rmdir(folder) != 0)
		g_unlink(folder);
}

/* On its own thread: sorts every NAME.SINCE-NUMBER.aside. What was used from SINCE on is deleted, the rest goes back to NAME. */
static gpointer kept_sort(gpointer data)
{
	static GMutex one;
	g_autofree char *dir = data;
	g_mutex_lock(&one);
	gint64 now = g_get_real_time() / G_USEC_PER_SEC;
	GDir *all = g_dir_open(dir, 0, NULL);
	const char *name;
	while (all && (name = g_dir_read_name(all))) {
		if (!g_str_has_suffix(name, KEPT_ASIDE))
			continue;
		size_t dot = strcspn(name, ".");
		gint64 since = g_ascii_strtoll(name + dot + 1, NULL, 10);
		g_autofree char *aside = g_build_filename(dir, name, NULL), *home = g_strndup(aside, strlen(aside) - strlen(name) + dot);
		GDir *d = g_dir_open(aside, 0, NULL);
		if (d)
			g_mkdir_with_parents(home, 0700);
		while (d && (name = g_dir_read_name(d))) {
			g_autofree char *from = g_build_filename(aside, name, NULL), *to = g_build_filename(home, name, NULL);
			GStatBuf st;
			/* (used later than now: the clock has been set since) */
			if (g_str_has_suffix(name, ".jsbc") && g_stat(from, &st) == 0 && st.st_mtime < since && st.st_mtime <= now && !g_file_test(to, G_FILE_TEST_EXISTS))
				g_rename(from, to);
		}
		if (d)
			g_dir_close(d);
		kept_delete(aside);
		g_autofree char *total = g_build_filename(home, "total", NULL);
		g_unlink(total);   /* counted anew by the next page that keeps a script */
	}
	if (all)
		g_dir_close(all);
	g_mutex_unlock(&one);
	return NULL;
}

/* used: how long the page that crashed had been open, seconds; or -1 at the Browser's start, which only finishes what an
 * earlier one was ended in the middle of. */
static void kept_aside(const char *dir, gint64 used)
{
	static int number;
	GDir *d = dir ? g_dir_open(dir, 0, NULL) : NULL;
	if (!d)
		return;
	const char *name;
	gboolean any = FALSE;
	while ((name = g_dir_read_name(d))) {
		if (used >= 0 && !g_str_has_suffix(name, KEPT_ASIDE)) {
			g_autofree char *from = g_build_filename(dir, name, NULL);
			g_autofree char *to = g_strdup_printf("%s.%" G_GINT64_FORMAT "-%d-%d" KEPT_ASIDE, from,
			                                      g_get_real_time() / G_USEC_PER_SEC - MAX(used, KEPT_LATELY), (int)getpid(), number++);
			any |= g_rename(from, to) == 0;
		} else
			any |= g_str_has_suffix(name, KEPT_ASIDE);
	}
	g_dir_close(d);
	if (any)
		g_thread_unref(g_thread_new("kept scripts", kept_sort, g_strdup(dir)));
}
