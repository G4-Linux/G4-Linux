/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The project's files, at the left. A folder is read when it's opened, and watched while it
 * is; nothing walks the whole project here. */
#include "lathe.h"

#include <errno.h>
#include <glib/gstdio.h>
#include <string.h>
#include "g4tr.h"

enum { C_NAME, C_PATH, C_DIR, C_ICON, C_READ, N_COLS };

struct Tree {
	Win *w;
	GtkWidget *view, *menu;
	GtkTreeStore *store;
	GHashTable *watch;              /* folder -> GFileMonitor */
	GHashTable *stale;              /* folders to read again */
	guint timer;
	gboolean selecting;
	GIcon *folder;
};

typedef struct { char *name, *key; gboolean dir; } Entry;

static void entry_free(gpointer p)
{
	Entry *e = p;
	g_free(e->name);
	g_free(e->key);
	g_free(e);
}

static int by_name(gconstpointer a, gconstpointer b)
{
	const Entry *x = *(Entry *const *)a, *y = *(Entry *const *)b;
	return x->dir != y->dir ? (x->dir ? -1 : 1) : strcmp(x->key, y->key);
}

static GPtrArray *read_dir(const char *path)
{
	GPtrArray *a = g_ptr_array_new_with_free_func(entry_free);
	GDir *d = g_dir_open(path, 0, NULL);
	const char *n;
	while (d && (n = g_dir_read_name(d))) {
		if (!strcmp(n, ".git") || !strcmp(n, ".DS_Store") || g_str_has_suffix(n, "~"))
			continue;
		g_autofree char *full = g_build_filename(path, n, NULL), *shown = g_filename_display_name(n);
		Entry *e = g_new0(Entry, 1);
		e->name = g_strdup(n);
		e->key = g_utf8_collate_key_for_filename(shown, -1);
		e->dir = g_file_test(full, G_FILE_TEST_IS_DIR);
		g_ptr_array_add(a, e);
	}
	if (d)
		g_dir_close(d);
	g_ptr_array_sort(a, by_name);
	return a;
}

static GIcon *icon_for(const char *name)
{
	g_autofree char *type = g_content_type_guess(name, NULL, 0, NULL);
	return g_content_type_get_icon(type);
}

static gboolean on_stale(gpointer u);

static void on_watch(GFileMonitor *m, GFile *f, GFile *other, GFileMonitorEvent ev, Tree *t)
{
	(void)f; (void)other;
	if (ev == G_FILE_MONITOR_EVENT_CHANGED || ev == G_FILE_MONITOR_EVENT_ATTRIBUTE_CHANGED)
		return;
	if (ev == G_FILE_MONITOR_EVENT_CHANGES_DONE_HINT)
		return;
	g_hash_table_add(t->stale, g_strdup(g_object_get_data(G_OBJECT(m), "dir")));
	if (!t->timer)
		t->timer = g_timeout_add(300, on_stale, t);
}

/* Make parent's rows (NULL: the top's) what the folder holds, keeping the ones still there */
static void fill(Tree *t, GtkTreeIter *parent, const char *path)
{
	GtkTreeModel *m = GTK_TREE_MODEL(t->store);
	g_autoptr(GPtrArray) now = read_dir(path);
	g_autoptr(GHashTable) have = g_hash_table_new(g_str_hash, g_str_equal);
	for (guint i = 0; i < now->len; i++)
		g_hash_table_insert(have, ((Entry *)now->pdata[i])->name, now->pdata[i]);
	GtkTreeIter it;
	gboolean more = gtk_tree_model_iter_children(m, &it, parent);
	while (more) {
		g_autofree char *p = NULL;
		gboolean dir;
		gtk_tree_model_get(m, &it, C_PATH, &p, C_DIR, &dir, -1);
		const char *base = p ? strrchr(p, '/') + 1 : NULL;
		Entry *e = base ? g_hash_table_lookup(have, base) : NULL;
		more = e && e->dir == dir ? gtk_tree_model_iter_next(m, &it) : gtk_tree_store_remove(t->store, &it);
	}
	for (guint i = 0; i < now->len; i++) {
		Entry *e = now->pdata[i];
		if (gtk_tree_model_iter_nth_child(m, &it, parent, (int)i)) {
			g_autofree char *p = NULL;
			gtk_tree_model_get(m, &it, C_PATH, &p, -1);
			if (p && !strcmp(strrchr(p, '/') + 1, e->name))
				continue;
		}
		g_autofree char *full = g_build_filename(path, e->name, NULL), *shown = g_filename_display_name(e->name);
		g_autoptr(GIcon) icon = e->dir ? g_object_ref(t->folder) : icon_for(e->name);
		gtk_tree_store_insert_with_values(t->store, &it, parent, (int)i, C_NAME, shown, C_PATH, full, C_DIR, e->dir, C_ICON, icon, C_READ, FALSE, -1);
		if (e->dir) {           /* (something inside, so that it can be opened) */
			GtkTreeIter in;
			gtk_tree_store_insert_with_values(t->store, &in, &it, 0, C_NAME, "", -1);
		}
	}
	if (parent) {
		gtk_tree_store_set(t->store, parent, C_READ, TRUE, -1);
		if (!now->len)
			gtk_tree_store_insert_with_values(t->store, &it, parent, 0, C_NAME, "", -1);
	}
	if (!g_hash_table_contains(t->watch, path) && g_hash_table_size(t->watch) < 400) {
		g_autoptr(GFile) f = g_file_new_for_path(path);
		GFileMonitor *mon = g_file_monitor_directory(f, G_FILE_MONITOR_WATCH_MOVES, NULL, NULL);
		if (mon) {
			g_object_set_data_full(G_OBJECT(mon), "dir", g_strdup(path), g_free);
			g_signal_connect(mon, "changed", G_CALLBACK(on_watch), t);
			g_hash_table_insert(t->watch, g_strdup(path), mon);
		}
	}
}

/* The row for a path; opened: read the folders on the way */
static gboolean find_row(Tree *t, const char *path, gboolean open, GtkTreeIter *out)
{
	const char *root = t->w->root;
	gsize n = root ? strlen(root) : 0;
	if (!n || strncmp(path, root, n) || path[n] != '/')
		return FALSE;
	g_auto(GStrv) parts = g_strsplit(path + n + 1, "/", -1);
	GtkTreeModel *m = GTK_TREE_MODEL(t->store);
	GtkTreeIter it, parent;
	GtkTreeIter *in = NULL;
	for (char **p = parts; *p; p++) {
		gboolean found = FALSE;
		if (in) {
			gboolean read;
			g_autofree char *dir = NULL;
			gtk_tree_model_get(m, in, C_READ, &read, C_PATH, &dir, -1);
			if (!read) {
				if (!open)
					return FALSE;
				fill(t, in, dir);
			}
		}
		for (gboolean more = gtk_tree_model_iter_children(m, &it, in); more && !found; more = found ? TRUE : gtk_tree_model_iter_next(m, &it)) {
			g_autofree char *q = NULL;
			gtk_tree_model_get(m, &it, C_PATH, &q, -1);
			if (q && !strcmp(strrchr(q, '/') + 1, *p))
				found = TRUE;
			if (found)
				break;
		}
		if (!found)
			return FALSE;
		parent = it;
		in = &parent;
	}
	*out = it;
	return TRUE;
}

static gboolean on_stale(gpointer u)
{
	Tree *t = u;
	t->timer = 0;
	GHashTableIter i;
	gpointer dir;
	g_hash_table_iter_init(&i, t->stale);
	while (g_hash_table_iter_next(&i, &dir, NULL)) {
		GtkTreeIter it;
		if (!strcmp(dir, t->w->root))
			fill(t, NULL, dir);
		else if (g_file_test(dir, G_FILE_TEST_IS_DIR) && find_row(t, dir, FALSE, &it))
			fill(t, &it, dir);
		else
			g_hash_table_remove(t->watch, dir);
	}
	g_hash_table_remove_all(t->stale);
	files_stale(t->w);
	git_look(t->w);
	return G_SOURCE_REMOVE;
}

static void on_expand(GtkTreeView *v, GtkTreeIter *it, GtkTreePath *p, Tree *t)
{
	(void)v; (void)p;
	gboolean read;
	g_autofree char *path = NULL;
	gtk_tree_model_get(GTK_TREE_MODEL(t->store), it, C_READ, &read, C_PATH, &path, -1);
	if (!read && path) {
		/* the stand-in goes after the real rows are there, or the row would close */
		fill(t, it, path);
	}
}

static void open_row(Tree *t, GtkTreePath *p)
{
	GtkTreeIter it;
	g_autofree char *path = NULL;
	gboolean dir;
	if (!gtk_tree_model_get_iter(GTK_TREE_MODEL(t->store), &it, p))
		return;
	gtk_tree_model_get(GTK_TREE_MODEL(t->store), &it, C_PATH, &path, C_DIR, &dir, -1);
	GtkTreeView *v = GTK_TREE_VIEW(t->view);
	if (dir) {
		if (gtk_tree_view_row_expanded(v, p))
			gtk_tree_view_collapse_row(v, p);
		else
			gtk_tree_view_expand_row(v, p, FALSE);
	} else if (path) {
		win_open(t->w, path, -1, 0, -1);
	}
}

static void on_activated(GtkTreeView *v, GtkTreePath *p, GtkTreeViewColumn *c, Tree *t) { (void)v; (void)c; open_row(t, p); }

static char *chosen(Tree *t, gboolean *dir)
{
	GtkTreeIter it;
	char *path = NULL;
	*dir = FALSE;
	if (gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(t->view)), NULL, &it))
		gtk_tree_model_get(GTK_TREE_MODEL(t->store), &it, C_PATH, &path, C_DIR, dir, -1);
	return path;
}

/* Is something in the folder called exactly this? (On a disk that ignores case, asking for README finds readme.) */
static gboolean listed(const char *dir, const char *name)
{
	GDir *d = g_dir_open(dir, 0, NULL);
	const char *n;
	gboolean is = FALSE;
	while (d && !is && (n = g_dir_read_name(d)))
		is = !strcmp(n, name);
	if (d)
		g_dir_close(d);
	return is;
}

/* "readme" to "README" there: renaming at once does nothing, so it's by way of another name */
static gboolean rename_case(const char *path, const char *full)
{
	g_autofree char *by = g_strdup_printf("%s.%08x", path, g_random_int());
	if (g_file_test(by, G_FILE_TEST_EXISTS)) {
		errno = EEXIST;
		return FALSE;
	}
	if (g_rename(path, by) != 0)
		return FALSE;
	if (g_rename(by, full) == 0)
		return TRUE;
	int why = errno;
	g_rename(by, path);
	errno = why;
	return FALSE;
}

void tree_command(Win *w, const char *what)
{
	Tree *t = w->tree;
	if (!w->root)
		return;
	gboolean dir;
	g_autofree char *path = chosen(t, &dir), *in = !path ? g_strdup(w->root) : dir ? g_strdup(path) : g_path_get_dirname(path);
	g_autoptr(GError) e = NULL;
	if (!strcmp(what, "new-file") || !strcmp(what, "new-folder")) {
		gboolean folder = !strcmp(what, "new-folder");
		g_autofree char *name = ask_text(w, folder ? _("New folder’s name") : _("New file’s name"), _("Create"), NULL);
		if (!name)
			return;
		g_autofree char *full = g_build_filename(in, name, NULL);
		if (g_file_test(full, G_FILE_TEST_EXISTS)) {
			tell(w, _("There’s already something by that name."), name);
			return;
		}
		g_autofree char *parent = g_path_get_dirname(full);
		if (g_mkdir_with_parents(folder ? full : parent, 0777) != 0 || (!folder && !g_file_set_contents(full, "", 0, &e))) {
			tell(w, _("It can’t be made here."), e ? e->message : g_strerror(errno));
			return;
		}
		fill(t, NULL, w->root);
		GtkTreeIter it;
		if (strcmp(in, w->root) && find_row(t, in, TRUE, &it))
			fill(t, &it, in);
		if (folder)
			tree_select(w, full);
		else
			win_open(w, full, 0, 0, -1);
		files_stale(w);
		git_look(w);
		return;
	}
	if (!path)
		return;
	g_autoptr(GFile) f = g_file_new_for_path(path);
	if (!strcmp(what, "rename")) {
		g_autofree char *old = g_path_get_basename(path), *name = ask_text(w, _("Rename to"), _("Rename"), old);
		if (!name || !strcmp(name, old))
			return;
		g_autofree char *parent = g_path_get_dirname(path), *full = g_build_filename(parent, name, NULL);
		GStatBuf b;
		g_autofree char *low = g_utf8_casefold(name, -1), *was_low = g_utf8_casefold(old, -1);
		gboolean there = g_lstat(full, &b) == 0,
			 same = there && !strcmp(low, was_low) && !listed(parent, name);
		if (strchr(name, '/') || (there && !same)) {
			tell(w, _("That name can’t be used."), strchr(name, '/') ? _("A name can’t have “/” in it.") : _("There’s already something by that name."));
			return;
		}
		if (same ? !rename_case(path, full) : g_rename(path, full) != 0) {
			tell(w, _("It can’t be renamed."), g_strerror(errno));
			return;
		}
		win_renamed(w, path, full);
	} else if (!strcmp(what, "trash")) {
		g_autofree char *base = g_path_get_basename(path), *q = g_strdup_printf(_("Move “%s” to the Trash?"), base);
		if (ask(w, q, NULL, _("Cancel"), GTK_RESPONSE_CANCEL, _("Move to Trash"), GTK_RESPONSE_OK, NULL) == GTK_RESPONSE_OK && !g_file_trash(f, NULL, &e))
			tell(w, _("It can’t be moved to the Trash."), e->message);
	} else if (!strcmp(what, "show")) {
		g_autofree char *uri = g_filename_to_uri(in, NULL, NULL);
		if (!gtk_show_uri_on_window(w->win, uri, GDK_CURRENT_TIME, &e))
			tell(w, _("Files can’t be opened."), e->message);
	} else if (!strcmp(what, "copy-path")) {
		gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), path, -1);
	}
	files_stale(w);
}

static gboolean on_press(GtkWidget *x, GdkEventButton *e, Tree *t)
{
	GtkTreeView *v = GTK_TREE_VIEW(x);
	GtkTreePath *p = NULL;
	GtkTreeViewColumn *col;
	int cx;
	if (e->window != gtk_tree_view_get_bin_window(v))
		return FALSE;
	gboolean on = gtk_tree_view_get_path_at_pos(v, (int)e->x, (int)e->y, &p, &col, &cx, NULL);
	if (e->button == 3) {
		if (on)
			gtk_tree_view_set_cursor(v, p, NULL, FALSE);
		else
			gtk_tree_selection_unselect_all(gtk_tree_view_get_selection(v));
		gtk_menu_popup_at_pointer(GTK_MENU(t->menu), (GdkEvent *)e);
		gtk_tree_path_free(p);
		return TRUE;
	}
	/* one click opens a file or a folder (the arrow does its own) */
	if (e->button == 1 && e->type == GDK_BUTTON_PRESS && on && !(e->state & gtk_accelerator_get_default_mod_mask())) {
		GdkRectangle r;
		gtk_tree_view_get_cell_area(v, p, col, &r);
		if (e->x >= r.x) {
			gtk_widget_grab_focus(x);
			gtk_tree_view_set_cursor(v, p, NULL, FALSE);
			open_row(t, p);
			gtk_tree_path_free(p);
			return TRUE;
		}
	}
	gtk_tree_path_free(p);
	return FALSE;
}

/* ---- Marks ---- */

const char *mark_colour(char m)
{
	switch (m) {
	case 'A': case 'U': return edit_dark() ? "#6cc070" : "#2f8a3a";
	case 'D': case 'C': return edit_dark() ? "#f2777a" : "#c4302b";
	case 'M': case 'R': return edit_dark() ? "#e2b04a" : "#9a6700";
	}
	return NULL;
}

static void name_data(GtkTreeViewColumn *c, GtkCellRenderer *r, GtkTreeModel *m, GtkTreeIter *it, gpointer u)
{
	(void)c;
	Tree *t = u;
	g_autofree char *path = NULL;
	gtk_tree_model_get(m, it, C_PATH, &path, -1);
	const char *col = path ? mark_colour(git_mark(t->w, path)) : NULL;
	g_object_set(r, "foreground", col, "foreground-set", col != NULL, NULL);
}

static void mark_data(GtkTreeViewColumn *c, GtkCellRenderer *r, GtkTreeModel *m, GtkTreeIter *it, gpointer u)
{
	(void)c;
	Tree *t = u;
	g_autofree char *path = NULL;
	gboolean dir;
	gtk_tree_model_get(m, it, C_PATH, &path, C_DIR, &dir, -1);
	char k = path ? git_mark(t->w, path) : 0, s[8] = {0};
	if (k)
		g_strlcpy(s, dir ? "•" : (char[]){k == 'U' ? '+' : k, 0}, sizeof s);
	g_object_set(r, "text", s, "foreground", mark_colour(k), "foreground-set", k != 0, NULL);
}

void tree_marks(Win *w) { gtk_widget_queue_draw(w->tree->view); }

void tree_select(Win *w, const char *path)
{
	Tree *t = w->tree;
	GtkTreeIter it;
	GtkTreeSelection *s = gtk_tree_view_get_selection(GTK_TREE_VIEW(t->view));
	if (!w->root || !path || !gtk_widget_get_visible(w->side))
		return;
	if (!find_row(t, path, TRUE, &it)) {
		gtk_tree_selection_unselect_all(s);
		return;
	}
	if (gtk_tree_selection_iter_is_selected(s, &it))
		return;
	GtkTreePath *p = gtk_tree_model_get_path(GTK_TREE_MODEL(t->store), &it);
	gtk_tree_view_expand_to_path(GTK_TREE_VIEW(t->view), p);
	gtk_tree_selection_select_iter(s, &it);
	gtk_tree_view_scroll_to_cell(GTK_TREE_VIEW(t->view), p, NULL, FALSE, 0, 0);
	gtk_tree_path_free(p);
}

void tree_root(Win *w)
{
	Tree *t = w->tree;
	gtk_tree_store_clear(t->store);
	g_hash_table_remove_all(t->watch);
	if (w->root)
		fill(t, NULL, w->root);
}

GtkWidget *tree_new(Win *w)
{
	Tree *t = w->tree = g_new0(Tree, 1);
	t->w = w;
	t->folder = g_themed_icon_new("folder-symbolic");       /* (in the text's colour: the small "folder" is dark in Dark too) */
	t->watch = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_object_unref);
	t->stale = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	t->store = gtk_tree_store_new(N_COLS, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_BOOLEAN, G_TYPE_ICON, G_TYPE_BOOLEAN);
	t->view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(t->store));
	GtkTreeView *v = GTK_TREE_VIEW(t->view);
	gtk_tree_view_set_headers_visible(v, FALSE);
	gtk_tree_view_set_enable_search(v, FALSE);
	atk_object_set_name(gtk_widget_get_accessible(t->view), _("Project files"));
	GtkTreeViewColumn *c = gtk_tree_view_column_new();
	gtk_tree_view_column_set_expand(c, TRUE);
	gtk_tree_view_column_set_sizing(c, GTK_TREE_VIEW_COLUMN_FIXED);
	GtkCellRenderer *r = gtk_cell_renderer_pixbuf_new();
	g_object_set(r, "stock-size", GTK_ICON_SIZE_MENU, "xpad", 2, NULL);
	gtk_tree_view_column_pack_start(c, r, FALSE);
	gtk_tree_view_column_add_attribute(c, r, "gicon", C_ICON);
	r = gtk_cell_renderer_text_new();
	g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_MIDDLE, "size-points", 9.5, "ypad", 2, NULL);
	gtk_tree_view_column_pack_start(c, r, TRUE);
	gtk_tree_view_column_add_attribute(c, r, "text", C_NAME);
	gtk_tree_view_column_set_cell_data_func(c, r, name_data, t, NULL);
	r = gtk_cell_renderer_text_new();
	g_object_set(r, "size-points", 9.0, "xpad", 4, "width-chars", 2, "xalign", 1.0, NULL);
	gtk_tree_view_column_pack_end(c, r, FALSE);
	gtk_tree_view_column_set_cell_data_func(c, r, mark_data, t, NULL);
	gtk_tree_view_append_column(v, c);
	gtk_tree_view_set_fixed_height_mode(v, TRUE);
	g_signal_connect(v, "row-expanded", G_CALLBACK(on_expand), t);
	g_signal_connect(v, "row-activated", G_CALLBACK(on_activated), t);
	g_signal_connect(v, "button-press-event", G_CALLBACK(on_press), t);

	GMenu *m = g_menu_new();
	static const char *const items[][2] = {{N_("New File…"), "new-file"}, {N_("New Folder…"), "new-folder"}, {NULL, NULL}, {N_("Rename…"), "rename"},
		{N_("Move to Trash…"), "trash"}, {NULL, NULL}, {N_("Copy Path"), "copy-path"}, {N_("Show in Files"), "show"}};
	GMenu *s = g_menu_new();
	for (guint i = 0; i <= G_N_ELEMENTS(items); i++) {
		if (i == G_N_ELEMENTS(items) || !items[i][0]) {
			g_menu_append_section(m, NULL, G_MENU_MODEL(s));
			g_object_unref(s);
			s = i == G_N_ELEMENTS(items) ? NULL : g_menu_new();
			continue;
		}
		g_autofree char *a = g_strconcat("win.tree::", items[i][1], NULL);
		g_menu_append(s, _(items[i][0]), a);
	}
	t->menu = gtk_menu_new_from_model(G_MENU_MODEL(m));
	g_object_unref(m);
	gtk_menu_attach_to_widget(GTK_MENU(t->menu), t->view, NULL);

	GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_overlay_scrolling(GTK_SCROLLED_WINDOW(sw), FALSE);
	gtk_container_add(GTK_CONTAINER(sw), t->view);
	tree_root(w);
	return sw;
}

void tree_free(Win *w)
{
	Tree *t = w->tree;
	if (t->timer)
		g_source_remove(t->timer);
	g_hash_table_destroy(t->watch);
	g_hash_table_destroy(t->stale);
	g_object_unref(t->store);
	g_object_unref(t->folder);
	g_free(t);
	w->tree = NULL;
}
