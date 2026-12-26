// SPDX-License-Identifier: GPL-2.0-or-later
// Books: a book's menu is open while another book is put in the Books folder, which is read again then. The menu stays, and what it does is done to the
// book it was opened for. The whole program runs (its main() is books_main here), with real mouse clicks. One case for each run. By books-menu-reread.sh.
#include "library.c"

int books_main(int argc, char **argv);
static const char *which;
static int wrong;

static void check(gboolean good, const char *what, const char *got)
{
	if (!good) {
		wrong++;
		g_print("     %s: %s\n", what, got && *got ? got : "nothing");
	}
}

static void wait_ms(int ms)
{
	for (gint64 end = g_get_monotonic_time() + ms * 1000; g_get_monotonic_time() < end; )
		if (!g_main_context_iteration(NULL, FALSE))
			g_usleep(1000);
}

static GtkWidget *tile_of(GtkWidget *w, const char *title)
{
	if (GTK_IS_EVENT_BOX(w)) {
		g_autofree char *tip = gtk_widget_get_tooltip_text(w);
		if (!g_strcmp0(tip, title))
			return w;
	}
	GtkWidget *found = NULL;
	if (GTK_IS_CONTAINER(w)) {
		g_autoptr(GList) kids = gtk_container_get_children(GTK_CONTAINER(w));
		for (GList *k = kids; k && !found; k = k->next)
			found = tile_of(k->data, title);
	}
	return found;
}

static void right_click(GtkWidget *w)
{
	GdkEvent *e = gdk_event_new(GDK_BUTTON_PRESS);
	e->button.window = g_object_ref(gtk_widget_get_window(w));
	e->button.time = GDK_CURRENT_TIME;
	e->button.x = e->button.y = 20;
	e->button.button = 3;
	gdk_event_set_device(e, gdk_seat_get_pointer(gdk_display_get_default_seat(gdk_display_get_default())));
	gtk_main_do_event(e);
	gdk_event_free(e);
}

static gboolean chosen(const char *words)
{
	g_autoptr(GList) tops = gtk_window_list_toplevels();
	for (GList *l = tops; l; l = l->next) {
		GtkWidget *m = gtk_bin_get_child(GTK_BIN(l->data));
		if (!GTK_IS_MENU(m) || !gtk_widget_get_mapped(m))
			continue;
		g_autoptr(GList) items = gtk_container_get_children(GTK_CONTAINER(m));
		for (GList *i = items; i; i = i->next)
			if (!g_strcmp0(gtk_menu_item_get_label(i->data), words)) {
				gtk_menu_shell_activate_item(GTK_MENU_SHELL(m), i->data, TRUE);
				return TRUE;
			}
	}
	return FALSE;
}

/* An item of the menu that's open. After it Books can be clicked again: no menu has the mouse and keyboard. */
static void choose(const char *words)
{
	check(chosen(words), "the menu", "it isn't there any more");
	wait_ms(300);
	check(!gtk_grab_get_current(), "nothing in Books can be clicked", "a menu that's gone has the mouse and keyboard");
}

static char *names_in(const char *dir)
{
	GString *s = g_string_new(NULL);
	const char *f;
	g_autoptr(GPtrArray) a = g_ptr_array_new_with_free_func(g_free);
	g_autoptr(GDir) d = g_dir_open(dir, 0, NULL);
	while (d && (f = g_dir_read_name(d)))
		g_ptr_array_add(a, g_strdup(f));
	g_ptr_array_sort(a, cmp_names);
	for (guint i = 0; i < a->len; i++)
		g_string_append_printf(s, "%s%s", i ? " " : "", (char *)a->pdata[i]);
	return g_string_free(s, FALSE);
}

static void another_book_comes(void)
{
	guint was = books->len;
	g_spawn_command_line_sync("sh -c 'cp \"$HOME\"/more/* \"$HOME\"/Books/'", NULL, NULL, NULL, NULL);
	for (int i = 0; i < 1500 && (scanning || rescan_id || books->len == was); i++)
		wait_ms(10);
	check(books->len > was, "the new book", "it isn't in the library");
	wait_ms(100);
}

static void open_menu(const char *title)
{
	GtkWidget *t = tile_of(grid, title);
	check(t != NULL, "there's to be a tile", title);
	if (t)
		right_click(t);
	wait_ms(300);
}

/* What's in the Trash, and that nothing else is gone from the folder. */
static void trashed_is(const char *want, guint left)
{
	wait_ms(400);
	g_autofree char *dir = g_build_filename(g_get_home_dir(), ".local/share/Trash/files", NULL), *is = names_in(dir), *say = NULL;
	say = g_strdup_printf("in the Trash is to be: %s; is", *want ? want : "nothing");
	check(!strcmp(is, want), say, is);
	g_autofree char *b = books_dir(), *there = names_in(b);
	g_auto(GStrv) names = g_strsplit(there, " ", -1);
	g_autofree char *n = g_strdup_printf("%u", g_strv_length(names));
	check(g_strv_length(names) == left, "books in the folder", n);
}

#define CASE(name) if (!strcmp(which, name))
static gboolean start(gpointer u)
{
	(void)u;
	for (int i = 0; i < 1500 && (scanning || books->len < 40); i++)
		wait_ms(10);
	g_signal_emit_by_name(seg_lib, "clicked");
	wait_ms(400);
	CASE("Move to Trash, and another book comes while the menu is open") {
		open_menu("book07");
		another_book_comes();
		choose("Move to Trash");
		trashed_is("book07.pdf", 40);
	}
	CASE("Move to Trash, and another book comes twice") {
		open_menu("book31");
		another_book_comes();
		g_spawn_command_line_sync("sh -c 'cp \"$HOME\"/more/* \"$HOME\"/Books/again.pdf'", NULL, NULL, NULL, NULL);
		wait_ms(1500);
		choose("Move to Trash");
		trashed_is("book31.pdf", 41);
	}
	CASE("Another book comes, and the menu is left with Escape") {
		open_menu("book07");
		another_book_comes();
		GtkWidget *g = gtk_grab_get_current();
		if (GTK_IS_MENU_SHELL(g) && gtk_widget_get_mapped(g))
			g_signal_emit_by_name(g, "cancel");
		wait_ms(300);
		check(!gtk_grab_get_current(), "nothing in Books can be clicked", "a menu that's gone has the mouse and keyboard");
		trashed_is("", 41);
	}
	CASE("Move to Trash, and nothing comes") {
		open_menu("book07");
		choose("Move to Trash");
		trashed_is("book07.pdf", 39);
	}
	fflush(stdout);
	_exit(wrong ? 1 : 0);
}

int main(int argc, char **argv)
{
	which = argv[1];
	argv[1] = argv[0];
	g_timeout_add(1500, start, NULL);
	return books_main(argc - 1, argv + 1);
}
