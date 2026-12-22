/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Keeping the index in step with ~/Pictures, in a thread of its own at low priority:
 * every folder walked (not hidden ones), each picture's time and size compared with
 * the index's, and only new or changed ones read (their heads: exif.c), newest first,
 * so the latest photos show soonest. Gone ones leave the library (db_drop), and those
 * that have only moved are followed. The window hears how far it has got, and gets the
 * library again as it grows, so it's usable meanwhile.
 */
#include "photos.h"
#include "db.h"

#include <dirent.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

static gboolean running, again;
static char *root;

const char *library_root(void)
{
	if (!root) {
		const char *over = g_getenv("G4_PHOTOS_ROOT");   /* (the tests') */
		const char *pics = g_get_user_special_dir(G_USER_DIRECTORY_PICTURES);
		root = over ? g_strdup(over) : pics ? g_strdup(pics) : g_build_filename(g_get_home_dir(), "Pictures", NULL);
	}
	return root;
}

gboolean scan_running(void)
{
	return running;
}

typedef struct {
	char *path;
	gint64 mtime, size;
} Found;

static void found_free(Found *f)
{
	g_free(f->path);
	g_free(f);
}

static void walk(const char *dir, GPtrArray *out, int depth)
{
	if (depth > 24)
		return;
	DIR *d = opendir(dir);
	if (!d)
		return;
	struct dirent *e;
	while ((e = readdir(d))) {
		if (e->d_name[0] == '.')
			continue;   /* (hidden: and the thumbnail caches, .Trash...) */
		gboolean pic = image_is_picture(e->d_name);
		if (e->d_type != DT_DIR && e->d_type != DT_UNKNOWN && !(e->d_type == DT_REG && pic))
			continue;
		char *p = g_build_filename(dir, e->d_name, NULL);
		struct stat st;
		if (lstat(p, &st) == 0) {
			if (S_ISDIR(st.st_mode))
				walk(p, out, depth + 1);
			else if (S_ISREG(st.st_mode) && pic && st.st_size > 0) {
				Found *f = g_new(Found, 1);
				f->path = p;
				f->mtime = st.st_mtime;
				f->size = st.st_size;
				g_ptr_array_add(out, f);
				continue;
			}
		}
		g_free(p);
	}
	closedir(d);
}

static int newest_first(gconstpointer a, gconstpointer b)
{
	const Found *x = *(Found *const *)a, *y = *(Found *const *)b;
	return (x->mtime < y->mtime) - (x->mtime > y->mtime);
}

typedef struct {
	int done, total;
	gboolean changed, finished;
} Progress;

static gint64 last_reload;

static gboolean tell(gpointer p)
{
	Progress *pr = p;
	gint64 now = g_get_monotonic_time();
	if (!main_window) {
		/* (--index: no window) */
		if (pr->finished) {
			running = FALSE;
			index_finished();
		}
		g_free(pr);
		return G_SOURCE_REMOVE;
	}
	if (pr->finished) {
		running = FALSE;
		window_progress(0, 0);
		if (pr->changed)
			window_library_changed();
		if (again) {
			again = FALSE;
			scan_start();
		}
	} else {
		window_progress(pr->done, pr->total);
		/* The grid again now and then: more often at first, when it's empty. */
		if (pr->changed && (now - last_reload > 1500000 || pr->done == 200)) {
			last_reload = now;
			window_library_changed();
		}
	}
	g_free(pr);
	return G_SOURCE_REMOVE;
}

static void say(int done, int total, gboolean changed, gboolean finished)
{
	Progress *p = g_new(Progress, 1);
	*p = (Progress){done, total, changed, finished};
	g_idle_add(tell, p);
}

/* A photo renamed or moved outside Photos (its folder renamed in Files, say) is one gone and one new, alike in size and
 * time: it's the same one still, with its heart and its albums. Of several alike, those that kept their names are. */
static char *likeness(const char *path, gint64 mtime, gint64 size, gboolean named)
{
	const char *name = named ? strrchr(path, '/') : NULL;
	return g_strdup_printf("%" G_GINT64_FORMAT " %" G_GINT64_FORMAT " %s", size, mtime, name ? name : "");
}

static int follow_moved(Db *d, GPtrArray *found, GHashTable *known)
{
	int moved = 0;
	for (int named = 1; named >= 0; named--) {
		g_autoptr(GHashTable) gone = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
		g_autoptr(GHashTable) fresh = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
		GHashTableIter it;
		gpointer key, val;
		g_hash_table_iter_init(&it, known);
		while (g_hash_table_iter_next(&it, &key, &val)) {
			Known *k = val;
			if (k->seen)
				continue;
			char *like = likeness(key, k->mtime, k->size, named);
			g_hash_table_replace(gone, like, g_hash_table_contains(gone, like) ? NULL : key);
		}
		if (!g_hash_table_size(gone))
			break;
		for (guint i = 0; i < found->len; i++) {
			Found *f = found->pdata[i];
			if (g_hash_table_contains(known, f->path))
				continue;
			char *like = likeness(f->path, f->mtime, f->size, named);
			g_hash_table_replace(fresh, like, g_hash_table_contains(fresh, like) ? NULL : f);
		}
		g_hash_table_iter_init(&it, fresh);
		while (g_hash_table_iter_next(&it, &key, &val)) {
			Found *f = val;
			const char *was = g_hash_table_lookup(gone, key);
			if (!f || !was || !db_move(d, was, f->path))
				continue;
			((Known *)g_hash_table_lookup(known, was))->seen = TRUE;
			Known *k = g_new(Known, 1);
			*k = (Known){f->mtime, f->size, TRUE};
			g_hash_table_insert(known, g_strdup(f->path), k);
			moved++;
		}
	}
	return moved;
}

static gpointer scan(gpointer u)
{
	(void)u;
	setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 10);
	gint64 t0 = g_get_monotonic_time();
	Db *d = db_thread_open();
	if (!d) {
		say(0, 0, FALSE, TRUE);
		return NULL;
	}
	GPtrArray *found = g_ptr_array_new_with_free_func((GDestroyNotify)found_free);
	GHashTable *known = db_known(d);     /* (first: what's imported while the folders are walked isn't gone) */
	walk(library_root(), found, 0);
	for (guint i = 0; i < found->len; i++) {
		Known *k = g_hash_table_lookup(known, ((Found *)found->pdata[i])->path);
		if (k)
			k->seen = TRUE;
	}
	db_begin(d);
	int moved = follow_moved(d, found, known);
	db_commit(d);
	GPtrArray *todo = g_ptr_array_new();
	for (guint i = 0; i < found->len; i++) {
		Found *f = found->pdata[i];
		Known *k = g_hash_table_lookup(known, f->path);
		if (!k || k->mtime != f->mtime || k->size != f->size)
			g_ptr_array_add(todo, f);
	}
	g_ptr_array_sort(todo, newest_first);
	gboolean changed = FALSE;
	/* (the tests': to watch the window while it's indexing) */
	int slow = g_getenv("G4_PHOTOS_INDEX_DELAY_MS") ? atoi(g_getenv("G4_PHOTOS_INDEX_DELAY_MS")) : 0;
	if (todo->len)
		say(0, (int)todo->len, FALSE, FALSE);
	for (guint i = 0; i < todo->len; i++) {
		if (i % 50 == 0)
			db_begin(d);
		Found *f = todo->pdata[i];
		if (slow)
			g_usleep((gulong)slow * 1000);
		Exif x;
		if (exif_read(f->path, &x)) {
			db_put(d, f->path, f->mtime, f->size, &x);
			changed = TRUE;
		}
		if (i % 50 == 49 || i + 1 == todo->len) {
			db_commit(d);
			say((int)i + 1, (int)todo->len, changed, FALSE);
		}
	}
	/* Gone since. */
	GHashTableIter it;
	gpointer key, val;
	db_begin(d);
	g_hash_table_iter_init(&it, known);
	int gone = 0;
	while (g_hash_table_iter_next(&it, &key, &val))
		if (!((Known *)val)->seen) {
			db_drop(d, key);
			gone++;
		}
	db_commit(d);
	if (g_getenv("G4_PHOTOS_TIMING"))
		g_printerr("g4-photos: indexed %u pictures (%u new or changed, %d moved, %d gone) in %d ms\n", found->len, todo->len,
			   moved, gone, (int)((g_get_monotonic_time() - t0) / 1000));
	g_ptr_array_free(todo, TRUE);
	g_ptr_array_unref(found);
	g_hash_table_destroy(known);
	db_thread_close(d);
	say(0, 0, changed || moved || gone, TRUE);
	return NULL;
}

void scan_start(void)
{
	if (running) {
		again = TRUE;
		return;
	}
	running = TRUE;
	g_thread_unref(g_thread_new("photos-scan", scan, NULL));
}
