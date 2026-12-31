/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Bookmarks, when there are many: "Import bookmarks…", from the file that other browsers export (bookmarks-file.h), and a
 * window with all of them, to look through, open, rename and remove. And what a right click on one offers, wherever it is.
 * In the window several can be chosen and removed together, and what went last can come back while it's open.
 * The menu has the first few only. The window's list draws just the rows one sees, however many there are. */
#include "bookmarks-file.h"

static struct {
	GtkWidget *window, *list, *open, *rename, *remove, *undo;
	GtkCellRenderer *icon;         /* takes no room while there are none */
	GtkListStore *store;           /* COL_TITLE, COL_URI, COL_SEEK */
	GtkTreeModel *shown;           /* those that have what's looked for */
	char *seek;
	GPtrArray *gone;               /* what was removed last: each a Gone, in the order they had */
	int place;                     /* while those that are chosen are being removed: the first one's row; otherwise -1 */
	Browser *browser;
} all;

typedef struct { guint place; char *line; cairo_surface_t *icon; } Gone;      /* (icon may be NULL) */

static void gone_free(gpointer p)
{
	Gone *g = p;
	g_clear_pointer(&g->icon, cairo_surface_destroy);
	g_free(g->line);
	g_free(g);
}

/* ---- All of them, in a window ---- */

static void all_icons(void)
{
	icons_load();
	g_object_set(all.icon, "visible", g_hash_table_size(icons) > 0, NULL);
}

static void all_add(const char *line, int row)
{
	const char *tab = strchr(line, '\t');
	g_autofree char *uri = g_strndup(line, tab - line), *title = g_utf8_make_valid(tab + 1, -1), *seek = seekable(title, uri);
	gtk_list_store_insert_with_values(all.store, NULL, row, COL_TITLE, title, COL_URI, uri, COL_SEEK, seek, -1);
}

static void all_fill(void)
{
	gtk_tree_view_set_model(GTK_TREE_VIEW(all.list), NULL);
	g_clear_object(&all.shown);
	gtk_list_store_clear(all.store);
	for (guint i = 0; i < marks->len; i++)
		all_add(marks->pdata[i], -1);
}

/* The rows become what the bookmarks are now, and those that haven't changed aren't touched: so the list stays where it was, and
 * the next click finds the row somebody sees there. */
static void all_follow(void)
{
	GtkTreeModel *m = GTK_TREE_MODEL(all.store);
	GtkTreeIter it;
	g_autoptr(GHashTable) now = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	for (guint i = 0; i < marks->len; i++)
		g_hash_table_add(now, g_strndup(marks->pdata[i], strcspn(marks->pdata[i], "\t")));
	gboolean more = gtk_tree_model_get_iter_first(m, &it);
	for (guint i = 0; i < marks->len; i++) {
		const char *line = marks->pdata[i], *tab = strchr(line, '\t');
		g_autofree char *title = g_utf8_make_valid(tab + 1, -1);
		gboolean here = FALSE;
		while (more) {
			g_autofree char *uri = NULL, *was = NULL;
			gtk_tree_model_get(m, &it, COL_URI, &uri, COL_TITLE, &was, -1);
			if (!g_hash_table_contains(now, uri)) {
				more = gtk_list_store_remove(all.store, &it);
				continue;
			}
			here = strlen(uri) == (gsize)(tab - line) && !strncmp(uri, line, tab - line);
			if (here && strcmp(was, title)) {
				g_autofree char *seek = seekable(title, uri);
				gtk_list_store_set(all.store, &it, COL_TITLE, title, COL_SEEK, seek, -1);
			}
			break;
		}
		if (here)
			more = gtk_tree_model_iter_next(m, &it);
		else
			all_add(line, i);
	}
	while (more)
		more = gtk_list_store_remove(all.store, &it);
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

static int all_count(void) { return gtk_tree_selection_count_selected_rows(gtk_tree_view_get_selection(GTK_TREE_VIEW(all.list))); }

/* The addresses of those that are chosen, and a NULL; and which row is the first of them. */
static GPtrArray *all_chosen(int *first)
{
	GtkTreeModel *m;
	GPtrArray *uris = g_ptr_array_new_with_free_func(g_free);
	GList *rows = gtk_tree_selection_get_selected_rows(gtk_tree_view_get_selection(GTK_TREE_VIEW(all.list)), &m);
	if (first)
		*first = rows ? gtk_tree_path_get_indices(rows->data)[0] : -1;
	for (GList *l = rows; l; l = l->next) {
		GtkTreeIter it;
		char *uri = NULL;
		if (gtk_tree_model_get_iter(m, &it, l->data))
			gtk_tree_model_get(m, &it, COL_URI, &uri, -1);
		if (uri)
			g_ptr_array_add(uris, uri);
	}
	g_list_free_full(rows, (GDestroyNotify)gtk_tree_path_free);
	g_ptr_array_add(uris, NULL);
	return uris;
}

/* The one that's chosen; NULL: none is, or several are. */
static char *all_one(void)
{
	g_autoptr(GPtrArray) uris = all_count() == 1 ? all_chosen(NULL) : NULL;
	return uris ? g_strdup(uris->pdata[0]) : NULL;
}

static void on_all_chosen(GtkTreeSelection *s, gpointer unused)
{
	(void)unused;
	int n = gtk_tree_selection_count_selected_rows(s);
	gtk_widget_set_sensitive(all.open, n == 1);
	gtk_widget_set_sensitive(all.rename, n == 1);
	gtk_widget_set_sensitive(all.remove, n > 0);
}

static void all_open(void)
{
	g_autofree char *uri = all_one();
	if (!uri)
		return;
	open_mark(all.browser, uri);
	gtk_window_present(GTK_WINDOW(all.browser->window));
}

static void on_all_open(GtkButton *x, gpointer unused) { (void)x; (void)unused; all_open(); }
static void on_all_row(GtkTreeView *t, GtkTreePath *p, GtkTreeViewColumn *c, gpointer unused) { (void)t; (void)p; (void)c; (void)unused; all_open(); }

static void marks_says(GtkWidget *over, GtkMessageType type, const char *what, const char *more)
{
	GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(over), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, type, GTK_BUTTONS_OK, "%s", what);
	if (more)
		gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", more);
	g_object_ref(d);             /* (its window may go meanwhile, and it then goes too) */
	gtk_dialog_run(GTK_DIALOG(d));
	gtk_widget_destroy(d);
	g_object_unref(d);
}

/* The bookmark with this address gets this name, on the disk and in every window; if it can't be written it is as it was, and
 * they're told. A name is one line without tabs, whatever was typed or pasted. */
static void mark_change(GtkWidget *over, const char *uri, const char *name)
{
	int i = mark_index(uri);
	if (i < 0)          /* (another window was quicker) */
		return;
	g_autoptr(GError) err = NULL;
	g_autofree char *valid = g_utf8_make_valid(name, -1), *title = marks_title(valid), *was = marks->pdata[i];
	marks->pdata[i] = g_strdup_printf("%s\t%s", uri, *title ? title : uri);
	if (save_marks(&err))
		return;
	g_free(marks->pdata[i]);
	marks->pdata[i] = g_steal_pointer(&was);
	marks_changed();
	marks_says(over, GTK_MESSAGE_WARNING, "The bookmarks couldn’t be saved.", err->message);
}

/* These are the bookmarks now, on the disk and in every window; if they can't be written those that were stay, and it's told. */
static gboolean marks_become(GtkWidget *over, GPtrArray *now)
{
	g_autoptr(GError) err = NULL;
	GPtrArray *was = marks;
	marks = now;
	gboolean good = save_marks(&err);
	if (!good) {
		marks = was;
		marks_changed();
	}
	g_ptr_array_unref(good ? was : now);
	if (!good)
		marks_says(over, GTK_MESSAGE_WARNING, "The bookmarks couldn’t be saved.", err->message);
	return good;
}

static void all_can_undo(void) { gtk_widget_set_sensitive(all.undo, all.gone != NULL); }

/* The bookmarks with these addresses go (the last address is NULL). While the window with all of them is open, they can come back. */
static void marks_remove(GtkWidget *over, char **uris)
{
	g_autoptr(GHashTable) going = g_hash_table_new(g_str_hash, g_str_equal), went = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	g_autoptr(GPtrArray) gone = g_ptr_array_new_with_free_func(gone_free);
	GPtrArray *stay = g_ptr_array_new_with_free_func(g_free);
	while (*uris)
		g_hash_table_add(going, *uris++);
	for (guint i = 0; i < marks->len; i++) {
		const char *line = marks->pdata[i];
		g_autofree char *uri = g_strndup(line, strcspn(line, "\t"));
		if (!g_hash_table_remove(going, uri)) {
			g_hash_table_remove(went, uri);       /* (there's another one with this address: its icon stays) */
			g_ptr_array_add(stay, g_strdup(line));
			continue;
		}
		Gone *g = g_new0(Gone, 1);
		cairo_surface_t *s = icon_of(uri);
		g->place = i;
		g->line = g_strdup(line);
		g->icon = s ? cairo_surface_reference(s) : NULL;
		g_ptr_array_add(gone, g);
		g_hash_table_add(went, g_steal_pointer(&uri));
	}
	if (!gone->len) {          /* (another window was quicker) */
		g_ptr_array_unref(stay);
		return;
	}
	if (!marks_become(over, stay))
		return;
	GHashTableIter it;
	gpointer uri;
	g_hash_table_iter_init(&it, went);
	while (g_hash_table_iter_next(&it, &uri, NULL))
		icon_drop(uri);
	if (all.window) {
		g_clear_pointer(&all.gone, g_ptr_array_unref);
		all.gone = g_steal_pointer(&gone);
		all_can_undo();
	}
}

static void mark_rename(GtkWidget *over, const char *address)
{
	int i = mark_index(address);
	if (i < 0)
		return;
	g_autofree char *uri = g_strdup(address), *title = g_utf8_make_valid(strchr(marks->pdata[i], '\t') + 1, -1), *name = NULL;
	GtkWidget *d = gtk_dialog_new_with_buttons("Rename Bookmark", GTK_WINDOW(over), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
	                                           "_Cancel", GTK_RESPONSE_CANCEL, "_Rename", GTK_RESPONSE_ACCEPT, NULL);
	GtkWidget *box = gtk_dialog_get_content_area(GTK_DIALOG(d)), *entry = gtk_entry_new(), *where = gtk_label_new(uri);
	gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_ACCEPT);
	gtk_window_set_resizable(GTK_WINDOW(d), FALSE);
	gtk_entry_set_text(GTK_ENTRY(entry), title);
	gtk_entry_set_width_chars(GTK_ENTRY(entry), 44);
	gtk_entry_set_activates_default(GTK_ENTRY(entry), TRUE);
	gtk_label_set_ellipsize(GTK_LABEL(where), PANGO_ELLIPSIZE_MIDDLE);
	gtk_label_set_max_width_chars(GTK_LABEL(where), 44);
	gtk_label_set_xalign(GTK_LABEL(where), 0);
	gtk_widget_set_opacity(where, .6);
	gtk_box_set_spacing(GTK_BOX(box), 8);
	gtk_container_set_border_width(GTK_CONTAINER(box), 12);
	gtk_box_pack_start(GTK_BOX(box), entry, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(box), where, FALSE, FALSE, 0);
	gtk_widget_show_all(d);
	g_object_ref(d);
	if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT)
		name = g_strdup(gtk_entry_get_text(GTK_ENTRY(entry)));
	gtk_widget_destroy(d);
	g_object_unref(d);
	if (name)
		mark_change(over, uri, name);
}

/* ---- A right click on one ---- */

static struct { Browser *browser; char *uri; } picked;

static void on_picked_tab(GtkMenuItem *x, gpointer unused)
{
	(void)x; (void)unused;
	WebKitWebView *v = new_tab(picked.browser, picked.uri, NULL, FALSE);
	g_object_set_data_full(G_OBJECT(v), "next-mark", g_strdup(picked.uri), g_free);
}

static void on_picked_rename(GtkMenuItem *x, GtkWidget *over) { (void)x; mark_rename(over, picked.uri); }
static void on_all_remove(GtkButton *x, gpointer unused);
static void on_picked_remove(GtkMenuItem *x, GtkWidget *over)
{
	(void)x;
	if (over == all.window)
		on_all_remove(NULL, NULL);      /* (it's chosen there, and perhaps others with it) */
	else
		marks_remove(over, (char *[]){picked.uri, NULL});
}

static void mark_menu_at(Browser *b, GtkWidget *over, const char *uri, const GdkEvent *ev)
{
	static GtkWidget *menu;
	if (menu)
		gtk_widget_destroy(menu);
	g_free(picked.uri);
	picked.uri = g_strdup(uri);
	picked.browser = b;
	menu = gtk_menu_new();
	gtk_menu_attach_to_widget(GTK_MENU(menu), over, NULL);      /* (and goes with the window) */
	g_signal_connect(menu, "destroy", G_CALLBACK(gtk_widget_destroyed), &menu);
	const struct { const char *label; GCallback cb; } items[] = {{"Open in new tab", G_CALLBACK(on_picked_tab)}, {"Rename…", G_CALLBACK(on_picked_rename)}, {"Remove", G_CALLBACK(on_picked_remove)}};
	for (gsize i = 0; i < G_N_ELEMENTS(items); i++) {
		GtkWidget *it = gtk_menu_item_new_with_label(items[i].label);
		g_signal_connect(it, "activate", items[i].cb, over);
		gtk_widget_set_sensitive(it, over != all.window || all_count() == 1 || i == G_N_ELEMENTS(items) - 1);
		gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);
	}
	gtk_widget_show_all(menu);
	if (ev)
		gtk_menu_popup_at_pointer(GTK_MENU(menu), ev);
	else
		gtk_menu_popup_at_widget(GTK_MENU(menu), gtk_window_get_focus(GTK_WINDOW(over)), GDK_GRAVITY_SOUTH_WEST, GDK_GRAVITY_NORTH_WEST, NULL);
}

static void mark_menu(Browser *b, const char *uri, const GdkEvent *ev) { mark_menu_at(b, GTK_WIDGET(b->window), uri, ev); }

/* ---- The same in the window ---- */

/* The row that was chosen is gone: the one in its place is chosen, or the last if that was it. */
static void all_choose(GtkTreePath *at)
{
	int n = gtk_tree_model_iter_n_children(all.shown, NULL);
	if (at && n) {
		if (gtk_tree_path_get_indices(at)[0] >= n)
			gtk_tree_path_prev(at);
		gtk_tree_view_set_cursor(GTK_TREE_VIEW(all.list), at, NULL, FALSE);
	}
}

/* For a few there's no question: they can come back. */
static gboolean all_sure(int n)
{
	GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(all.window), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE, "Remove all %d bookmarks?", n);
	gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "Undo brings them back, until you close the window with your bookmarks.");
	gtk_dialog_add_button(GTK_DIALOG(d), "Cancel", GTK_RESPONSE_CANCEL);
	gtk_dialog_add_button(GTK_DIALOG(d), "Remove", GTK_RESPONSE_ACCEPT);
	gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_CANCEL);
	g_object_ref(d);
	gboolean yes = gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT;
	gtk_widget_destroy(d);
	g_object_unref(d);
	return yes;
}

/* Those that are chosen go, and the next one is chosen. */
static void on_all_remove(GtkButton *x, gpointer unused)
{
	(void)x; (void)unused;
	int first, n = all_count();
	if (!n || (n > 1 && n == (int)marks->len && !all_sure(n)))
		return;
	g_autoptr(GPtrArray) uris = all_chosen(&first);
	all.place = first;
	marks_remove(all.window, (char **)uris->pdata);
	all.place = -1;
}

/* One step back: what went last is in its old places again, with its icons, and the first of it is chosen. What has been
 * bookmarked anew in the meantime stays as it is. */
static void on_all_undo(GtkButton *x, gpointer unused)
{
	(void)x; (void)unused;
	if (!all.gone)
		return;
	g_autoptr(GPtrArray) gone = g_steal_pointer(&all.gone);
	g_autoptr(GHashTable) here = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	g_autofree char *first = NULL;
	for (guint i = 0; i < marks->len; i++)
		g_hash_table_add(here, g_strndup(marks->pdata[i], strcspn(marks->pdata[i], "\t")));
	GPtrArray *now = g_ptr_array_new_with_free_func(g_free);
	for (guint i = 0, k = 0; i < marks->len || k < gone->len;) {
		Gone *g = k < gone->len ? gone->pdata[k] : NULL;
		if (!g || (i < marks->len && g->place > now->len)) {
			g_ptr_array_add(now, g_strdup(marks->pdata[i++]));
			continue;
		}
		k++;
		g_autofree char *uri = g_strndup(g->line, strcspn(g->line, "\t"));
		if (g_hash_table_contains(here, uri))
			continue;
		if (g->icon && !icon_of(uri))
			icon_set(uri, cairo_surface_reference(g->icon));
		g_ptr_array_add(now, g_strdup(g->line));
		if (!first)
			first = g_steal_pointer(&uri);
	}
	icons_save_soon();
	if (!marks_become(all.window, now)) {
		if (all.window && !all.gone)
			all.gone = g_steal_pointer(&gone);
		return;
	}
	all_can_undo();
	GtkTreeIter it;
	for (gboolean more = first && gtk_tree_model_get_iter_first(all.shown, &it); more; more = gtk_tree_model_iter_next(all.shown, &it)) {
		g_autofree char *uri = NULL;
		gtk_tree_model_get(all.shown, &it, COL_URI, &uri, -1);
		if (strcmp(uri, first))
			continue;
		GtkTreePath *at = gtk_tree_model_get_path(all.shown, &it);
		gtk_tree_view_set_cursor(GTK_TREE_VIEW(all.list), at, NULL, FALSE);
		gtk_tree_path_free(at);
		break;
	}
}

static void on_all_rename(GtkButton *x, gpointer unused)
{
	(void)x; (void)unused;
	g_autofree char *uri = all_one();
	if (uri)
		mark_rename(all.window, uri);
}

static gboolean on_all_press(GtkWidget *list, GdkEventButton *ev, gpointer unused)
{
	(void)unused;
	GtkTreePath *at = NULL;
	if (ev->state & (GDK_SUPER_MASK | GDK_MOD4_MASK))
		ev->state |= GDK_CONTROL_MASK;      /* (one more with Command, as GTK has it with Ctrl) */
	if (ev->button != 3 || ev->window != gtk_tree_view_get_bin_window(GTK_TREE_VIEW(list)) || !gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(list), ev->x, ev->y, &at, NULL, NULL, NULL))
		return FALSE;
	if (!gtk_tree_selection_path_is_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(list)), at))
		gtk_tree_view_set_cursor(GTK_TREE_VIEW(list), at, NULL, FALSE);
	gtk_tree_path_free(at);
	g_autoptr(GPtrArray) uris = all_chosen(NULL);
	if (uris->pdata[0])
		mark_menu_at(all.browser, all.window, uris->pdata[0], (GdkEvent *)ev);
	return TRUE;
}

static gboolean on_all_menu(GtkWidget *list, gpointer unused)
{
	(void)list; (void)unused;
	g_autoptr(GPtrArray) uris = all_chosen(NULL);
	if (uris->pdata[0])
		mark_menu_at(all.browser, all.window, uris->pdata[0], NULL);
	return TRUE;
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
	if (ev->keyval == GDK_KEY_F2) {
		on_all_rename(NULL, NULL);
		return TRUE;
	}
	guint mods = ev->state & gtk_accelerator_get_default_mod_mask(), key = gdk_keyval_to_lower(ev->keyval);
	gboolean cmd = mods == GDK_CONTROL_MASK || mods == GDK_SUPER_MASK || mods == GDK_MOD4_MASK;
	if (cmd && key == GDK_KEY_z) {
		on_all_undo(NULL, NULL);
		return TRUE;
	}
	if (cmd && key == GDK_KEY_a && (gtk_widget_has_focus(all.list) || !all.seek || !*all.seek)) {      /* (else it's the words one looks for) */
		gtk_widget_grab_focus(all.list);
		gtk_tree_selection_select_all(gtk_tree_view_get_selection(GTK_TREE_VIEW(all.list)));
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
	g_clear_pointer(&all.gone, g_ptr_array_unref);
	all.window = NULL;
}

/* (asked for the rows one sees, no others) */
static void all_icon(GtkTreeViewColumn *c, GtkCellRenderer *r, GtkTreeModel *m, GtkTreeIter *it, gpointer unused)
{
	(void)c; (void)unused;
	g_autofree char *uri = NULL;
	gtk_tree_model_get(m, it, COL_URI, &uri, -1);
	g_object_set(r, "surface", icon_of(uri), NULL);
}

static void all_column(const char *name, int column, int width, PangoEllipsizeMode cut)
{
	GtkCellRenderer *r = gtk_cell_renderer_text_new();
	GtkTreeViewColumn *c = gtk_tree_view_column_new();
	gtk_tree_view_column_set_title(c, name);
	if (column == COL_TITLE) {
		all.icon = gtk_cell_renderer_pixbuf_new();
		gtk_cell_renderer_set_fixed_size(all.icon, ICON_ROOM, ICON_SIDE);
		gtk_tree_view_column_pack_start(c, all.icon, FALSE);
		gtk_tree_view_column_set_cell_data_func(c, all.icon, all_icon, NULL, NULL);
	}
	gtk_tree_view_column_pack_start(c, r, TRUE);
	gtk_tree_view_column_add_attribute(c, r, "text", column);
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
	all.place = -1;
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
	all.rename = gtk_button_new_with_label("Rename…");
	all.undo = gtk_button_new_with_label("Undo");
	all.open = gtk_button_new_with_label("Open");
	/* (The list keeps the focus when one is clicked: else it was drawn anew at the press, which a click then waited for, and
	 * Delete and the arrows were no longer for the list.) */
	GtkWidget *buttons[] = {all.remove, all.rename, all.undo, all.open};
	for (guint i = 0; i < G_N_ELEMENTS(buttons); i++)
		gtk_widget_set_focus_on_click(buttons[i], FALSE);
	gtk_box_pack_start(GTK_BOX(row), all.remove, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(row), all.rename, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(row), all.undo, FALSE, FALSE, 0);
	gtk_box_pack_end(GTK_BOX(row), all.open, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
	all_icons();
	all_fill();
	all_show();

	GtkTreeSelection *s = gtk_tree_view_get_selection(GTK_TREE_VIEW(all.list));
	gtk_tree_selection_set_mode(s, GTK_SELECTION_MULTIPLE);
	on_all_chosen(s, NULL);
	all_can_undo();
	g_signal_connect(s, "changed", G_CALLBACK(on_all_chosen), NULL);
	g_signal_connect(all.list, "row-activated", G_CALLBACK(on_all_row), NULL);
	g_signal_connect(all.open, "clicked", G_CALLBACK(on_all_open), NULL);
	g_signal_connect(all.remove, "clicked", G_CALLBACK(on_all_remove), NULL);
	g_signal_connect(all.rename, "clicked", G_CALLBACK(on_all_rename), NULL);
	g_signal_connect(all.undo, "clicked", G_CALLBACK(on_all_undo), NULL);
	g_signal_connect(all.list, "button-press-event", G_CALLBACK(on_all_press), NULL);
	g_signal_connect(all.list, "popup-menu", G_CALLBACK(on_all_menu), NULL);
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
	if (!all.window)
		return;
	GtkTreePath *at = NULL;
	if (all.place >= 0)
		at = gtk_tree_path_new_from_indices(all.place, -1);
	else
		gtk_tree_view_get_cursor(GTK_TREE_VIEW(all.list), &at, NULL);
	all_icons();
	int rows = gtk_tree_model_iter_n_children(GTK_TREE_MODEL(all.store), NULL);
	if (ABS((int)marks->len - rows) > 50) {      /* (many are imported, or gone: that's quicker with no list looking on) */
		all_fill();
		all_show();
	} else {
		all_follow();
	}
	if (!all_count())
		all_choose(at);
	g_clear_pointer(&at, gtk_tree_path_free);
}

/* An icon has come: it's drawn where the bookmark is, and nothing is made anew. */
static void icon_is_here(const char *uri)
{
	GApplication *app = g_application_get_default();
	for (GList *l = app ? gtk_application_get_windows(GTK_APPLICATION(app)) : NULL; l; l = l->next) {
		Browser *b = g_object_get_data(G_OBJECT(l->data), "browser");
		GList *kids = b && b->bar_row ? gtk_container_get_children(GTK_CONTAINER(b->bar_row)) : NULL;
		for (GList *k = kids; k; k = k->next)
			if (!g_strcmp0(g_object_get_data(G_OBJECT(k->data), "uri"), uri))
				icon_beside(k->data, uri, FALSE);
		g_list_free(kids);
	}
	if (all.window) {
		all_icons();
		gtk_widget_queue_draw(all.list);
	}
}

/* ---- Import ---- */

static void import_says(Browser *b, GtkMessageType type, const char *what, const char *more) { marks_says(GTK_WIDGET(b->window), type, what, more); }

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

/* Their icons, for those bookmarks that have none yet; how many of those that were there already ("known" says WAS_THERE) got one. */
#define WAS_THERE GINT_TO_POINTER(1)
#define IS_NEW GINT_TO_POINTER(2)
static guint import_icons(GHashTable *pictures, GHashTable *known, gboolean *any)
{
	GHashTableIter it;
	gpointer uri, words;
	guint got = 0, was_there = 0;
	g_hash_table_iter_init(&it, pictures);
	while (got < ICONS_MOST && g_hash_table_iter_next(&it, &uri, &words)) {
		cairo_surface_t *s = icon_of(uri) ? NULL : icon_from_words(words);
		if (!s)
			continue;
		icon_set(uri, s);
		got++;
		was_there += g_hash_table_lookup(known, uri) == WAS_THERE;
	}
	*any = got > 0;
	return was_there;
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
	g_autoptr(GHashTable) pictures = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	g_autoptr(GPtrArray) in = marks_read(data, size, pictures);
	if (!in) {
		import_says(b, GTK_MESSAGE_WARNING, "This isn’t a file of bookmarks.",
		            "Export your bookmarks in Firefox, Chrome, Brave or Safari: that makes an HTML file, which can be imported here.");
		return;
	}
	g_autoptr(GHashTable) known = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	for (guint i = 0; i < marks->len; i++)
		g_hash_table_insert(known, g_strndup(marks->pdata[i], strcspn(marks->pdata[i], "\t")), WAS_THERE);
	guint before = marks->len, there = 0;
	for (guint i = 0; i < in->len; i++) {
		const char *line = in->pdata[i];
		g_autofree char *uri = g_strndup(line, strcspn(line, "\t"));
		if (g_hash_table_contains(known, uri)) {
			there++;
			continue;
		}
		g_hash_table_insert(known, g_steal_pointer(&uri), IS_NEW);
		g_ptr_array_add(marks, g_strdup(line));
	}
	guint new = marks->len - before;
	gboolean any = FALSE;
	guint icons_too = import_icons(pictures, known, &any);
	if (new && !save_marks(&err)) {
		g_ptr_array_set_size(marks, before);
		marks_changed();
		import_says(b, GTK_MESSAGE_WARNING, "The bookmarks couldn’t be saved.", err->message);
		return;
	}
	if (any)
		icons_save();
	if (any && !new)
		marks_changed();
	what = new ? g_strdup_printf(new == 1 ? "%u bookmark was imported." : "%u bookmarks were imported.", new) : g_strdup("No bookmarks were imported.");
	GString *w = g_string_new(NULL);
	if (!in->len)
		g_string_append(w, "There are none for websites in this file.");
	else if (there)
		g_string_append_printf(w, there == 1 ? "%u was there already." : "%u were there already.", there);
	if (icons_too)
		g_string_append_printf(w, icons_too == 1 ? " %u of them has its icon now." : " %u of them have their icons now.", icons_too);
	more = g_string_free(w, FALSE);
	import_says(b, GTK_MESSAGE_INFO, what, *more ? more : NULL);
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
