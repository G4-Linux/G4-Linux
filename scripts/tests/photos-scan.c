/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Photos' library (apps/photos/db.c, scan.c) without its window, a step at a time, as Photos' starts are: photos-scan.sh runs it.
 *   make FILE N       a picture, N its number
 *   scan              look through Pictures, as Photos does when it opens
 *   mark NAME...      a heart, and into the album "Holiday"
 *   delete NAME       as Delete in Photos leaves it (Recently Deleted)
 * Then the library: each photo's name, * with a heart, + in the album; and how many are in Recently Deleted. */
#include "photos.h"
#include "db.h"
#include <stdio.h>
#include <stdlib.h>

GtkWidget *main_window;
static GMainLoop *loop;
void index_finished(void) { g_main_loop_quit(loop); }
void window_progress(int a, int b) { (void)a; (void)b; }
void window_library_changed(void) {}

static const char *short_name(const Photo *p)
{
	return p->path + strlen(library_root()) + 1;
}

static Photo *named(GPtrArray *l, const char *name)
{
	for (guint i = 0; i < l->len; i++)
		if (!strcmp(short_name(l->pdata[i]), name))
			return l->pdata[i];
	fprintf(stderr, "no photo %s\n", name);
	exit(3);
}

static int by_path(gconstpointer a, gconstpointer b)
{
	return strcmp((*(Photo *const *)a)->path, (*(Photo *const *)b)->path);
}

int main(int argc, char **argv)
{
	if (argc < 2)
		return 2;
	if (!strcmp(argv[1], "make")) {
		g_autoptr(GdkPixbuf) p = gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, 64 + 8 * atoi(argv[3]), 48);
		gdk_pixbuf_fill(p, 0x336699ff + ((guint32)atoi(argv[3]) << 20));
		return !gdk_pixbuf_save(p, argv[2], "jpeg", NULL, NULL);
	}
	g_autoptr(GError) e = NULL;
	if (!db_open(&e)) {
		fprintf(stderr, "%s\n", e->message);
		return 3;
	}
	g_autoptr(GPtrArray) all = db_library(), albums = db_albums();
	gint64 album = albums->len ? ((Album *)albums->pdata[0])->id : 0;
	if (!strcmp(argv[1], "scan")) {
		loop = g_main_loop_new(NULL, FALSE);
		scan_start();
		g_main_loop_run(loop);
	} else if (!strcmp(argv[1], "mark")) {
		if (!album)
			album = db_album_new("Holiday");
		for (int i = 2; i < argc; i++) {
			gint64 id = named(all, argv[i])->id;
			db_set_favourite(id, TRUE);
			db_album_add(album, id);
		}
	} else if (!strcmp(argv[1], "delete")) {
		db_set_deleted(named(all, argv[2])->id, "in-the-trash.jpg", 1798000000);
	}
	g_autoptr(GPtrArray) now = db_library(), deleted = db_deleted();
	g_autoptr(GArray) in = db_album_photos(album);
	g_ptr_array_sort(now, by_path);
	for (guint i = 0; i < now->len; i++) {
		Photo *p = now->pdata[i];
		gboolean there = FALSE;
		for (guint k = 0; k < in->len; k++)
			there = there || g_array_index(in, gint64, k) == p->id;
		printf("%s%s%s%s", i ? " " : "", short_name(p), p->fav ? "*" : "", there ? "+" : "");
	}
	printf("%s%u deleted\n", now->len ? ", " : "", deleted->len);
	db_close();
	return 0;
}
