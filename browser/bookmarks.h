/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Bookmarks, when there are many: "Import bookmarks…", from the file that other browsers export (bookmarks-file.h), and a
 * window with all of them, to look through, open and remove. The menu has the first MENU_MARKS only. The window's list
 * draws just the rows one sees, however many there are. */
#include "bookmarks-file.h"

static struct {
	GtkWidget *window, *list, *open, *remove;
	GtkListStore *store;           /* COL_TITLE, COL_URI, COL_SEEK */
	GtkTreeModel *shown;           /* those that have what's looked for */
	char *seek;
	Browser *browser;
} all;

/* ---- All of them, in a window ---- */

static void all_fill(void)
{
	gtk_tree_view_set_model(GTK_TREE_VIEW(all.list), NULL);
	g_clear_object(&all.shown);
	gtk_list_store_clear(all.store);
	for (guint i = 0; i < marks->len; i++) {
		const char *line = marks->pdata[i], *tab = strchr(line, '\t');
		g_autofree char *uri = g_strndup(line, tab - line), *title = g_utf8_make_valid(tab + 1, -1), *seek = seekable(title, uri);
		gtk_list_store_insert_with_values(all.store, NULL, -1, COL_TITLE, title, COL_URI, uri, COL_SEEK, seek, -1);
	}
}

static gboolean all_has(GtkTreeModel *m, GtkTreeIter *it, gpointer unused)
{
	(void)unused;
	g_autofree char *seek = NULL;
	if (!all.seek || !*all.seek)
		return TRUE;
	gtk_tree_model_get(m, it, COL_SEEK, &seek, -1);
	return seek && strstr(seek, all.seek);
}

static void all_show(void)
{
	all.shown = gtk_tree_model_filter_new(GTK_TREE_MODEL(all.store), NULL);
	gtk_tree_model_filter_set_visible_func(GTK_TREE_MODEL_FILTER(all.shown), all_has, NULL, NULL);
	gtk_tree_view_set_model(GTK_TREE_VIEW(all.list), all.shown);
}

static char *all_chosen(void)
{
	GtkTreeIter it;
	GtkTreeModel *m;
	char *uri = NULL;
	if (gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(all.list)), &m, &it))
		gtk_tree_model_get(m, &it, COL_URI, &uri, -1);
	return uri;
}

static void on_all_chosen(GtkTreeSelection *s, gpointer unused)
{
	(void)unused;
	gboolean one = gtk_tree_selection_get_selected(s, NULL, NULL);
	gtk_widget_set_sensitive(all.open, one);
	gtk_widget_set_sensitive(all.remove, one);
}

static void all_open(void)
{
	g_autofree char *uri = all_chosen();
	if (!uri)
		return;
	open_mark(all.browser, uri);
	gtk_window_present(GTK_WINDOW(all.browser->window));
}

static void on_all_open(GtkButton *x, gpointer unused) { (void)x; (void)unused; all_open(); }
static void on_all_row(GtkTreeView *t, GtkTreePath *p, GtkTreeViewColumn *c, gpointer unused) { (void)t; (void)p; (void)c; (void)unused; all_open(); }

/* The one that's chosen goes, and the next is chosen. */
static void on_all_remove(GtkButton *x, gpointer unused)
{
	(void)x; (void)unused;
	g_autofree char *uri = all_chosen();
	int i = mark_index(uri);
	if (i < 0)
		return;
	GtkTreePath *at = NULL;
	gtk_tree_view_get_cursor(GTK_TREE_VIEW(all.list), &at, NULL);
	g_ptr_array_remove_index(marks, i);
	save_marks(NULL);
	int n = gtk_tree_model_iter_n_children(all.shown, NULL);
	if (at && n) {
		if (gtk_tree_path_get_indices(at)[0] >= n)
			gtk_tree_path_prev(at);
		gtk_tree_view_set_cursor(GTK_TREE_VIEW(all.list), at, NULL, FALSE);
	}
	if (at)
		gtk_tree_path_free(at);
}

static void on_all_seek(GtkSearchEntry *e, gpointer unused)
{
	(void)unused;
	g_free(all.seek);
	all.seek = g_utf8_casefold(gtk_entry_get_text(GTK_ENTRY(e)), -1);
	gtk_tree_model_filter_refilter(GTK_TREE_MODEL_FILTER(all.shown));
}

static gboolean on_all_key(GtkWidget *w, GdkEventKey *ev, gpointer unused)
{
	if ((ev->keyval == GDK_KEY_Delete || ev->keyval == GDK_KEY_BackSpace) && gtk_widget_has_focus(all.list)) {
		on_all_remove(NULL, NULL);
		return TRUE;
	}
	return on_settings_key(w, ev, unused);      /* (Escape, and Ctrl or Command with W) */
}

static void on_all_gone(GtkWidget *w, gpointer unused)
{
	(void)w; (void)unused;
	g_clear_object(&all.shown);
	g_clear_object(&all.store);
	g_clear_pointer(&all.seek, g_free);
	all.window = NULL;
}

static void all_column(const char *name, int column, int width, PangoEllipsizeMode cut)
{
	GtkCellRenderer *r = gtk_cell_renderer_text_new();
	GtkTreeViewColumn *c = gtk_tree_view_column_new_with_attributes(name, r, "text", column, NULL);
	g_object_set(r, "ellipsize", cut, "single-paragraph-mode", TRUE, NULL);
	gtk_tree_view_column_set_sizing(c, GTK_TREE_VIEW_COLUMN_FIXED);
	gtk_tree_view_column_set_fixed_width(c, width);
	gtk_tree_view_column_set_resizable(c, TRUE);
	gtk_tree_view_column_set_expand(c, TRUE);
	gtk_tree_view_append_column(GTK_TREE_VIEW(all.list), c);
}

static void on_all_marks(GtkMenuItem *item, Browser *b)
{
	(void)item;
	if (all.window && all.browser == b) {
		gtk_window_present(GTK_WINDOW(all.window));
		return;
	}
	if (all.window)
		gtk_widget_destroy(all.window);
	all.browser = b;
	GtkWidget *w = all.window = gtk_window_new(GTK_WINDOW_TOPLEVEL), *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
	gtk_window_set_title(GTK_WINDOW(w), "Bookmarks");
	gtk_window_set_default_size(GTK_WINDOW(w), 640, 460);
	gtk_window_set_transient_for(GTK_WINDOW(w), GTK_WINDOW(b->window));
	gtk_window_set_destroy_with_parent(GTK_WINDOW(w), TRUE);
	gtk_window_set_position(GTK_WINDOW(w), GTK_WIN_POS_CENTER_ON_PARENT);
	gtk_window_set_type_hint(GTK_WINDOW(w), GDK_WINDOW_TYPE_HINT_DIALOG);
	gtk_container_set_border_width(GTK_CONTAINER(box), 12);
	gtk_container_add(GTK_CONTAINER(w), box);

	GtkWidget *seek = gtk_search_entry_new();
	gtk_entry_set_placeholder_text(GTK_ENTRY(seek), "Search bookmarks");
	gtk_box_pack_start(GTK_BOX(box), seek, FALSE, FALSE, 0);
	all.store = gtk_list_store_new(N_COLS, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
	all.list = gtk_tree_view_new();
	gtk_tree_view_set_enable_search(GTK_TREE_VIEW(all.list), FALSE);
	all_column("Title", COL_TITLE, 300, PANGO_ELLIPSIZE_END);
	all_column("Address", COL_URI, 300, PANGO_ELLIPSIZE_MIDDLE);
	gtk_tree_view_set_fixed_height_mode(GTK_TREE_VIEW(all.list), TRUE);
	GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
	gtk_container_add(GTK_CONTAINER(sw), all.list);
	gtk_box_pack_start(GTK_BOX(box), sw, TRUE, TRUE, 0);
	GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	all.remove = gtk_button_new_with_label("Remove");
	all.open = gtk_button_new_with_label("Open");
	gtk_box_pack_start(GTK_BOX(row), all.remove, FALSE, FALSE, 0);
	gtk_box_pack_end(GTK_BOX(row), all.open, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
	all_fill();
	all_show();

	GtkTreeSelection *s = gtk_tree_view_get_selection(GTK_TREE_VIEW(all.list));
	on_all_chosen(s, NULL);
	g_signal_connect(s, "changed", G_CALLBACK(on_all_chosen), NULL);
	g_signal_connect(all.list, "row-activated", G_CALLBACK(on_all_row), NULL);
	g_signal_connect(all.open, "clicked", G_CALLBACK(on_all_open), NULL);
	g_signal_connect(all.remove, "clicked", G_CALLBACK(on_all_remove), NULL);
	g_signal_connect(seek, "search-changed", G_CALLBACK(on_all_seek), NULL);
	g_signal_connect(w, "key-press-event", G_CALLBACK(on_all_key), NULL);
	g_signal_connect(w, "destroy", G_CALLBACK(on_all_gone), NULL);
	gtk_widget_show_all(w);
}

/* One more, or one fewer, or many more: whatever shows them does so again. */
static void marks_changed(void)
{
	if (bar_on)
		bars_again();
	if (all.window) {
		all_fill();
		all_show();
	}
}

/* ---- Import ---- */

static void import_says(Browser *b, GtkMessageType type, const char *what, const char *more)
{
	GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(b->window), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, type, GTK_BUTTONS_OK, "%s", what);
	if (more)
		gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", more);
	gtk_dialog_run(GTK_DIALOG(d));
	gtk_widget_destroy(d);
}

/* What a file has, up to MARKS_FILE_MOST bytes. */
static char *import_file(const char *path, gsize *size, GError **err)
{
	g_autoptr(GFile) f = g_file_new_for_path(path);
	if (!g_file_test(path, G_FILE_TEST_IS_REGULAR)) {
		g_set_error_literal(err, G_IO_ERROR, G_IO_ERROR_NOT_REGULAR_FILE, "It isn’t a file that can be read.");
		return NULL;
	}
	g_autoptr(GFileInputStream) in = g_file_read(f, NULL, err);
	g_autofree char *data = in ? g_malloc(MARKS_FILE_MOST + 1) : NULL;
	if (!in || !g_input_stream_read_all(G_INPUT_STREAM(in), data, MARKS_FILE_MOST + 1, size, NULL, err))
		return NULL;
	if (*size > MARKS_FILE_MOST) {
		g_set_error_literal(err, G_IO_ERROR, G_IO_ERROR_FAILED, "It’s larger than 8 MB, too large for a file of bookmarks.");
		return NULL;
	}
	return g_steal_pointer(&data);
}

static void import_marks(Browser *b, const char *path)
{
	g_autoptr(GError) err = NULL;
	gsize size = 0;
	g_autofree char *data = import_file(path, &size, &err), *what = NULL, *more = NULL;
	if (!data) {
		import_says(b, GTK_MESSAGE_WARNING, "This file couldn’t be read.", err->message);
		return;
	}
	g_autoptr(GPtrArray) in = marks_read(data, size);
	if (!in) {
		import_says(b, GTK_MESSAGE_WARNING, "This isn’t a file of bookmarks.",
		            "Export your bookmarks in Firefox, Chrome, Brave or Safari: that makes an HTML file, which can be imported here.");
		return;
	}
	g_autoptr(GHashTable) known = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	for (guint i = 0; i < marks->len; i++)
		g_hash_table_add(known, g_strndup(marks->pdata[i], strcspn(marks->pdata[i], "\t")));
	guint before = marks->len, there = 0;
	for (guint i = 0; i < in->len; i++) {
		const char *line = in->pdata[i];
		if (g_hash_table_add(known, g_strndup(line, strcspn(line, "\t"))))
			g_ptr_array_add(marks, g_strdup(line));
		else
			there++;
	}
	guint new = marks->len - before;
	if (new && !save_marks(&err)) {
		g_ptr_array_set_size(marks, before);
		marks_changed();
		import_says(b, GTK_MESSAGE_WARNING, "The bookmarks couldn’t be saved.", err->message);
		return;
	}
	what = new ? g_strdup_printf(new == 1 ? "%u bookmark was imported." : "%u bookmarks were imported.", new) : g_strdup("No bookmarks were imported.");
	more = !in->len ? g_strdup("There are none for websites in this file.") :
	       there ? g_strdup_printf(there == 1 ? "%u was there already." : "%u were there already.", there) : NULL;
	import_says(b, GTK_MESSAGE_INFO, what, more);
}

static void on_import(GtkMenuItem *item, Browser *b)
{
	(void)item;
	GtkWidget *d = gtk_file_chooser_dialog_new("Import Bookmarks", GTK_WINDOW(b->window), GTK_FILE_CHOOSER_ACTION_OPEN,
	                                           "_Cancel", GTK_RESPONSE_CANCEL, "_Import", GTK_RESPONSE_ACCEPT, NULL);
	GtkFileFilter *html = gtk_file_filter_new(), *any = gtk_file_filter_new();
	gtk_file_filter_set_name(html, "Exported bookmarks (HTML)");
	gtk_file_filter_add_pattern(html, "*.[hH][tT][mM]");
	gtk_file_filter_add_pattern(html, "*.[hH][tT][mM][lL]");
	gtk_file_filter_set_name(any, "All files");
	gtk_file_filter_add_pattern(any, "*");
	gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(d), html);
	gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(d), any);
	gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_ACCEPT);
	const char *dir = g_get_user_special_dir(G_USER_DIRECTORY_DOWNLOAD);
	if (dir)
		gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(d), dir);
	g_autofree char *path = gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT ? gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(d)) : NULL;
	gtk_widget_destroy(d);
	if (path)
		import_marks(b, path);
}
