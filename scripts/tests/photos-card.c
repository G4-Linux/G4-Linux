/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Photos' import (apps/photos/import.c) from a camera's card, without the rest of its window: photos-card.sh runs it.
 *   make FILE N       a picture, N its number
 *   look CARD         what it says of a card
 *   import CARD       the same, once everything new has been imported, and what it said in passing
 * With MISSED=FILE the list of the folder that FILE is in breaks off without it, as at a bad place on the card. */
#define _GNU_SOURCE
#include "import.c"
#include <dirent.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>

#define WITH_A_BAD_PLACE(type, name) \
	struct type *name(DIR *d) \
	{ \
		static __thread DIR *broken; \
		const char *missed = getenv("MISSED"); \
		struct type *(*real)(DIR *) = (struct type *(*)(DIR *))dlsym(RTLD_NEXT, #name); \
		struct type *e = real(d); \
		if (e && missed && !strcmp(e->d_name, missed)) { \
			broken = d; \
			e = real(d); \
		} \
		if (!e && broken == d) { \
			broken = NULL; \
			errno = EIO; \
		} \
		return e; \
	}
WITH_A_BAD_PLACE(dirent, readdir)
WITH_A_BAD_PLACE(dirent64, readdir64)

GtkWidget *main_window;
static GMainLoop *loop;
static char *said;
static int copied = -1;

/* The rest of Photos */
void index_finished(void) {}
void window_progress(int a, int b) { (void)a; (void)b; }
void window_library_changed(void) {}
void window_after_import(gint64 id) { (void)id; }
void window_toast(const char *t) { g_free(said); said = g_strdup(t); }
void window_alert(const char *a, const char *b) { g_free(said); said = g_strdup_printf("%s: %s", a, b); }
struct Grid {char *words; int items;};
static Grid a_grid;
Grid *grid_new(void) { return &a_grid; }
GtkWidget *grid_widget(Grid *g) { (void)g; return gtk_label_new(""); }
void grid_set_calls(Grid *g, const GridCalls *c) { (void)g; (void)c; }
GPtrArray *grid_selection(Grid *g) { (void)g; return g_ptr_array_new(); }
void grid_set(Grid *g, GPtrArray *photos, GridStyle style, const char *title, const char *subtitle)
{
	(void)photos; (void)style; (void)title;
	g_free(g->words);
	g->words = g_strdup(subtitle);
}

static gboolean settled(gpointer u)
{
	(void)u;
	if (!items || busy)
		return G_SOURCE_CONTINUE;
	g_main_loop_quit(loop);
	return G_SOURCE_REMOVE;
}

static void wait(void)
{
	g_timeout_add(20, settled, NULL);
	g_main_loop_run(loop);
}

int main(int argc, char **argv)
{
	if (argc < 3)
		return 2;
	if (!strcmp(argv[1], "make")) {
		g_autoptr(GdkPixbuf) p = gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, 64 + 8 * atoi(argv[3]), 48);
		gdk_pixbuf_fill(p, 0x336699ff + ((guint32)atoi(argv[3]) << 20));
		return !gdk_pixbuf_save(p, argv[2], "jpeg", NULL, NULL);
	}
	gtk_init(NULL, NULL);
	g_autoptr(GError) e = NULL;
	if (!db_open(&e)) {
		fprintf(stderr, "%s\n", e->message);
		return 3;
	}
	loop = g_main_loop_new(NULL, FALSE);
	main_window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	gtk_container_add(GTK_CONTAINER(main_window), import_page());
	gtk_widget_show_all(main_window);
	import_open(argv[2]);
	wait();
	if (!strcmp(argv[1], "import")) {
		on_all(NULL, NULL);
		wait();
		g_autoptr(GPtrArray) all = db_library();
		copied = (int)all->len;
	}
	printf("%s | %s", a_grid.words, gtk_label_get_text(GTK_LABEL(note)));
	if (copied >= 0)
		printf(" | in the library: %d | %s", copied, said ? said : "");
	printf("\n");
	db_close();
	return 0;
}
