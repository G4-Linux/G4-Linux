/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Lathe's windows: a project's files, tabs in one or two sides, the find bar, the menus,
 * saving and closing. */
#include "lathe.h"
#include "g4menu.h"
#include "g4glass.h"
#include "g4frame.h"

#include <glib/gstdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define FRAME_ROW 38            /* the toolbar's row, which the window's lights share (g4frame.h) */
#define FRAME_LIGHTS 74

static char *last_dir;

/* ---- Small things ---- */

void add_class(GtkWidget *w, const char *c) { gtk_style_context_add_class(gtk_widget_get_style_context(w), c); }

GtkWidget *glyph_button(const char *icon, const char *tip, const char *action)
{
	GtkWidget *b = gtk_button_new_from_icon_name(icon, GTK_ICON_SIZE_MENU);
	gtk_widget_set_tooltip_text(b, tip);
	gtk_widget_set_focus_on_click(b, FALSE);
	gtk_widget_set_valign(b, GTK_ALIGN_CENTER);
	if (action)
		gtk_actionable_set_action_name(GTK_ACTIONABLE(b), action);
	atk_object_set_name(gtk_widget_get_accessible(b), tip);
	return b;
}

static gint64 file_mtime(const char *path)
{
	struct stat st;
	if (!path || stat(path, &st) != 0)
		return 0;
	return (gint64)st.st_mtim.tv_sec * 1000000 + st.st_mtim.tv_nsec / 1000;
}

char *path_in(const char *root, const char *path)
{
	gsize n = root ? strlen(root) : 0;
	if (n && !strncmp(path, root, n) && path[n] == '/')
		return g_strdup(path + n + 1);
	const char *home = g_get_home_dir();
	n = strlen(home);
	if (!strncmp(path, home, n) && path[n] == '/')
		return g_strconcat("~", path + n, NULL);
	return g_strdup(path);
}

static GtkWidget *question(Win *w, GtkMessageType type, const char *what, const char *why)
{
	GtkWidget *m = gtk_message_dialog_new(w ? w->win : NULL, GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, type, GTK_BUTTONS_NONE,
					      "%s", what);
	if (why)
		gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(m), "%s", why);
	gtk_window_set_title(GTK_WINDOW(m), APP_NAME);
	add_class(m, "g4-sheet");
	return m;
}

void tell(Win *w, const char *what, const char *why)
{
	GtkWidget *m = question(w, GTK_MESSAGE_WARNING, what, why);
	gtk_dialog_add_button(GTK_DIALOG(m), _("OK"), GTK_RESPONSE_OK);
	gtk_dialog_run(GTK_DIALOG(m));
	gtk_widget_destroy(m);
}

gboolean ask_wary;

int ask(Win *w, const char *what, const char *why, ...)
{
	GtkWidget *m = question(w, GTK_MESSAGE_WARNING, what, why);
	va_list ap;
	va_start(ap, why);
	const char *label;
	int last = GTK_RESPONSE_CANCEL;
	while ((label = va_arg(ap, const char *))) {
		last = va_arg(ap, int);
		gtk_dialog_add_button(GTK_DIALOG(m), label, last);
	}
	va_end(ap);
	/* (Return is for the last, but never to let something in without its being read) */
	gtk_dialog_set_default_response(GTK_DIALOG(m), ask_wary ? GTK_RESPONSE_CANCEL : last);
	ask_wary = FALSE;
	int r = gtk_dialog_run(GTK_DIALOG(m));
	gtk_widget_destroy(m);
	return r == GTK_RESPONSE_DELETE_EVENT ? GTK_RESPONSE_CANCEL : r;
}

char *ask_text(Win *w, const char *what, const char *ok, const char *start)
{
	GtkWidget *m = question(w, GTK_MESSAGE_OTHER, what, NULL);
	GtkWidget *e = gtk_entry_new();
	gtk_entry_set_text(GTK_ENTRY(e), start ? start : "");
	gtk_entry_set_activates_default(GTK_ENTRY(e), TRUE);
	gtk_entry_set_width_chars(GTK_ENTRY(e), 32);
	gtk_container_add(GTK_CONTAINER(gtk_message_dialog_get_message_area(GTK_MESSAGE_DIALOG(m))), e);
	gtk_widget_show(e);
	gtk_dialog_add_button(GTK_DIALOG(m), _("Cancel"), GTK_RESPONSE_CANCEL);
	gtk_dialog_add_button(GTK_DIALOG(m), ok, GTK_RESPONSE_OK);
	gtk_dialog_set_default_response(GTK_DIALOG(m), GTK_RESPONSE_OK);
	const char *dot = start ? strrchr(start, '.') : NULL;
	gtk_widget_grab_focus(e);
	if (dot && dot > start)         /* (a name to change: not its ending) */
		gtk_editable_select_region(GTK_EDITABLE(e), 0, (int)g_utf8_pointer_to_offset(start, dot));
	int r = gtk_dialog_run(GTK_DIALOG(m));
	char *s = r == GTK_RESPONSE_OK ? g_strstrip(g_strdup(gtk_entry_get_text(GTK_ENTRY(e)))) : NULL;
	gtk_widget_destroy(m);
	if (s && !*s)
		g_clear_pointer(&s, g_free);
	return s;
}

/* ---- Windows and views ---- */

static Win *win_of(gpointer gw) { return gw ? g_object_get_data(G_OBJECT(gw), "lathe-win") : NULL; }

GList *app_wins(void)
{
	GList *out = NULL;
	for (GList *l = gtk_application_get_windows(app); l; l = l->next)
		if (win_of(l->data))
			out = g_list_append(out, win_of(l->data));
	return out;
}

Win *win_front(void)
{
	GList *l = app_wins();
	Win *w = l ? l->data : NULL;
	g_list_free(l);
	return w;
}

static View *view_of(GtkWidget *page) { return page ? g_object_get_data(G_OBJECT(page), "lathe-view") : NULL; }

static View *side_view(Win *w, int side)
{
	GtkNotebook *nb = GTK_NOTEBOOK(w->nb[side]);
	int n = gtk_notebook_get_current_page(nb);
	return n < 0 ? NULL : view_of(gtk_notebook_get_nth_page(nb, n));
}

/* A height or width that goes with the text's size (Settings > Accessibility > Text size) */
int text_px(int px)
{
	int dpi = 0;
	g_object_get(gtk_settings_get_default(), "gtk-xft-dpi", &dpi, NULL);
	return dpi > 96 * 1024 ? (int)((gint64)px * dpi / (96 * 1024)) : px;
}

/* The typing goes to it. A tab made this moment is realized first: the key that made it is let go of there. */
void view_focus(View *v)
{
	GtkWidget *e = GTK_WIDGET(v->e);
	if (!gtk_widget_get_realized(e) && gtk_widget_get_realized(GTK_WIDGET(v->d->w->win)) && gtk_widget_is_visible(e))
		gtk_widget_realize(e);
	gtk_widget_grab_focus(e);
}

View *win_view(Win *w)
{
	if (w->closing)
		return NULL;
	View *v = side_view(w, w->side_on);
	return v ? v : side_view(w, !w->side_on);
}

Doc *win_find_doc(Win *w, const char *path)
{
	for (guint i = 0; path && i < w->docs->len; i++) {
		Doc *d = w->docs->pdata[i];
		if (d->path && !strcmp(d->path, path))
			return d;
	}
	return NULL;
}

/* ---- Documents ---- */

static void problem_clear(gpointer p) { g_free(((Problem *)p)->text); }

static void find_again(Win *w);

static void on_buf(Buf *b, Pos a, Pos old_end, Pos new_end, const char *text, int len, gpointer data)
{
	(void)b; (void)text; (void)len;
	Doc *d = data;
	for (guint i = 0; i < d->problems->len; i++) {
		Problem *p = &g_array_index(d->problems, Problem, i);
		p->a = pos_shift(p->a, a, old_end, new_end, TRUE);
		p->z = pos_shift(p->z, a, old_end, new_end, TRUE);
	}
	if (new_end.line != old_end.line)
		for (guint i = 0; i < d->changes->len; i++) {
			DiffLine *l = &g_array_index(d->changes, DiffLine, i);
			if (l->now > a.line)
				l->now = MAX(a.line, l->now + new_end.line - old_end.line);
		}
	recovery_changed(d);
	lsp_changed(d);
}

Doc *doc_new(Win *w, const char *name)
{
	Doc *d = g_new0(Doc, 1);
	d->w = w;
	d->b = buf_new();
	d->fmt.enc = ENC_UTF8;
	d->views = g_ptr_array_new();
	d->problems = g_array_new(FALSE, TRUE, sizeof(Problem));
	g_array_set_clear_func(d->problems, problem_clear);
	d->changes = g_array_new(FALSE, TRUE, sizeof(DiffLine));
	if (name) {
		d->name = g_strdup(name);
	} else {
		for (int n = 1; !d->name; n++) {
			g_autofree char *s = n == 1 ? g_strdup(_("Untitled")) : g_strdup_printf(_("Untitled %d"), n);
			gboolean used = FALSE;
			for (guint i = 0; i < w->docs->len; i++)
				used |= !strcmp(((Doc *)w->docs->pdata[i])->name, s);
			if (!used)
				d->name = g_steal_pointer(&s);
		}
	}
	buf_set_lang(d->b, lang_by_id("text"));
	buf_listen(d->b, on_buf, d);
	g_ptr_array_add(w->docs, d);
	return d;
}

static void doc_free(Doc *d)
{
	lsp_closed(d);
	if (d->recovery_timer)
		g_source_remove(d->recovery_timer);
	if (d->look_timer)
		g_source_remove(d->look_timer);
	g_ptr_array_remove(d->w->docs, d);
	if (d->w->info_doc == d) {
		d->w->info_doc = NULL;
		gtk_widget_hide(d->w->info);
	}
	buf_free(d->b);
	g_ptr_array_free(d->views, TRUE);
	g_array_free(d->problems, TRUE);
	g_array_free(d->changes, TRUE);
	if (d->diff)
		g_array_free(d->diff, TRUE);
	g_free(d->diff_of);
	g_free(d->path);
	g_free(d->name);
	g_free(d->recovery);
	g_free(d);
}

void doc_look(Doc *d)
{
	for (guint i = 0; i < d->views->len; i++) {
		View *v = d->views->pdata[i];
		edit_set_problems(v->e, d->problems);
		edit_set_changes(v->e, d->changes);
	}
	if (win_view(d->w) && win_view(d->w)->d == d)
		win_status(d->w);
}

static void view_label(View *v)
{
	gtk_label_set_text(GTK_LABEL(v->label), v->d->name);
	atk_object_set_name(gtk_widget_get_accessible(GTK_WIDGET(v->e)), v->d->name);
	gtk_widget_set_visible(v->dot, !v->d->diff && buf_modified(v->d->b));
	g_autofree char *tip = v->d->path ? path_in(NULL, v->d->path) : NULL;
	atk_object_set_description(gtk_widget_get_accessible(v->label), tip ? tip : "");
}

static void pointer_at(Win *w, int *x, int *y)
{
	gdk_device_get_position(gdk_seat_get_pointer(gdk_display_get_default_seat(gtk_widget_get_display(GTK_WIDGET(w->win)))), NULL, x, y);
}

/* A tip is for a pointer that came to a tab, not for a tab that came to the pointer, and never over the palette */
static gboolean on_tab_tip(GtkWidget *x, int px, int py, gboolean keys, GtkTooltip *t, View *v)
{
	(void)x; (void)px; (void)py;
	Win *w = v->d->w;
	int rx, ry;
	pointer_at(w, &rx, &ry);
	if (!v->d->path || palette_shown(w) || (!keys && rx == w->still_x && ry == w->still_y))
		return FALSE;
	g_autofree char *tip = path_in(NULL, v->d->path);
	gtk_tooltip_set_text(t, tip);
	return TRUE;
}

void tips_rest(Win *w)
{
	pointer_at(w, &w->still_x, &w->still_y);
	gtk_widget_trigger_tooltip_query(GTK_WIDGET(w->win));
}

void doc_changed_name(Doc *d)
{
	for (guint i = 0; i < d->views->len; i++)
		view_label(d->views->pdata[i]);
	win_status(d->w);
}

static void doc_set_path(Doc *d, const char *path)
{
	char *p = g_canonicalize_filename(path, NULL);
	g_free(d->path);
	d->path = p;
	g_free(d->name);
	d->name = g_filename_display_basename(p);
	Line *l = buf_line(d->b, 0);
	buf_set_lang(d->b, lang_for(p, l->s, l->len));
	g_free(last_dir);
	last_dir = g_path_get_dirname(p);
}

static gboolean doc_read(Doc *d, const char *path, Enc enc, gboolean quiet)
{
	g_autoptr(GError) e = NULL;
	gsize len;
	g_autoptr(GByteArray) ends = NULL;
	char *text = file_load(path, enc, &len, &d->fmt, &ends, &e);
	if (!text) {
		if (!quiet) {
			g_autofree char *name = g_filename_display_basename(path);
			g_autofree char *what = g_strdup_printf(_("“%s” can’t be opened."), name);
			tell(d->w, what, e->message);
		}
		return FALSE;
	}
	buf_set_text(d->b, text, len);
	if (ends)
		buf_set_ends(d->b, ends->data, (int)ends->len);
	d->exists = TRUE;
	d->mtime = file_mtime(path);
	g_array_set_size(d->problems, 0);
	g_array_set_size(d->changes, 0);
	return TRUE;
}

/* Read again, the views kept where they were */
static void doc_reload(Doc *d, Enc enc)
{
	g_autofree int *top = g_new0(int, d->views->len + 1), *line = g_new0(int, d->views->len + 1);
	for (guint i = 0; i < d->views->len; i++) {
		View *v = d->views->pdata[i];
		top[i] = edit_top(v->e);
		line[i] = edit_cursor(v->e).at.line;
		edit_command(v->e, "unfold-all");
		edit_goto(v->e, 0, 0, -1);
	}
	d->unread = file_mtime(d->path);        /* (before it's said: that window's going brings win_check() again) */
	if (!doc_read(d, d->path, enc, FALSE))
		return;
	d->unread = 0;
	doc_set_path(d, d->path);
	recovery_drop(d);
	for (guint i = 0; i < d->views->len; i++) {
		View *v = d->views->pdata[i];
		edit_goto(v->e, line[i], 0, -1);
		edit_set_top(v->e, top[i]);
		gtk_widget_queue_draw(GTK_WIDGET(v->e));
	}
	lsp_closed(d);
	lsp_opened(d);
	doc_changed_name(d);
	git_doc(d);
}

static gboolean doc_write(Doc *d, const char *path)
{
	gsize len;
	g_autofree char *text = buf_text(d->b, &len);
	g_autoptr(GByteArray) ends = buf_ends(d->b);
	g_autoptr(GError) e = NULL;
	gboolean ok = file_save(path, text, len, &d->fmt, ends, &e);
	if (!ok && g_error_matches(e, G_CONVERT_ERROR, G_CONVERT_ERROR_ILLEGAL_SEQUENCE)) {
		g_autofree char *what = g_strdup_printf(_("“%s” has characters %s can’t hold."), d->name, enc_name(d->fmt.enc));
		if (ask(d->w, what, _("It can be saved as Unicode (UTF-8) instead."), _("Cancel"), GTK_RESPONSE_CANCEL, _("Save as UTF-8"), GTK_RESPONSE_OK,
			NULL) != GTK_RESPONSE_OK)
			return FALSE;
		d->fmt.enc = ENC_UTF8;
		g_clear_error(&e);
		ok = file_save(path, text, len, &d->fmt, ends, &e);
	}
	if (!ok) {
		g_autofree char *name = g_filename_display_basename(path);
		g_autofree char *what = g_strdup_printf(_("“%s” can’t be saved."), name);
		tell(d->w, what, e->message);
		return FALSE;
	}
	buf_saved(d->b);
	d->exists = TRUE;
	d->mtime = file_mtime(path);
	recovery_drop(d);
	return TRUE;
}

static gboolean doc_save_as(Doc *d)
{
	GtkWidget *dlg = gtk_file_chooser_dialog_new(_("Save As"), d->w->win, GTK_FILE_CHOOSER_ACTION_SAVE, _("_Cancel"), GTK_RESPONSE_CANCEL, _("_Save"),
						     GTK_RESPONSE_ACCEPT, NULL);
	GtkFileChooser *fc = GTK_FILE_CHOOSER(dlg);
	gtk_file_chooser_set_do_overwrite_confirmation(fc, TRUE);
	gtk_dialog_set_default_response(GTK_DIALOG(dlg), GTK_RESPONSE_ACCEPT);
	if (d->path)
		gtk_file_chooser_set_filename(fc, d->path);
	else {
		gtk_file_chooser_set_current_folder(fc, d->w->root ? d->w->root : last_dir ? last_dir : g_get_home_dir());
		gtk_file_chooser_set_current_name(fc, d->name);
	}
	g_autofree char *path = gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_ACCEPT ? gtk_file_chooser_get_filename(fc) : NULL;
	gtk_widget_destroy(dlg);
	if (!path || !doc_write(d, path))
		return FALSE;
	lsp_closed(d);
	doc_set_path(d, path);
	lsp_opened(d);
	doc_changed_name(d);
	files_stale(d->w);
	git_look(d->w);
	session_soon(d->w);
	return TRUE;
}

gboolean doc_save(Doc *d)
{
	if (d->diff)
		return TRUE;
	if (!d->path)
		return doc_save_as(d);
	gint64 now = file_mtime(d->path);
	if (d->exists && now && now != d->mtime) {
		g_autofree char *what = g_strdup_printf(_("Another program has changed “%s” since you opened it."), d->name);
		int r = ask(d->w, what, _("Saving puts your version in place of the one on the disk."), _("Cancel"), GTK_RESPONSE_CANCEL, _("Save Anyway"),
			    GTK_RESPONSE_OK, NULL);
		if (r != GTK_RESPONSE_OK)
			return FALSE;
	}
	gboolean fresh = !d->exists;
	if (!doc_write(d, d->path))
		return FALSE;
	if (d->w->info_doc == d)
		gtk_widget_hide(d->w->info);
	lsp_saved(d);
	doc_changed_name(d);
	git_doc(d);
	git_look(d->w);
	if (fresh)
		files_stale(d->w);
	return TRUE;
}

/* ---- Tabs ---- */

static void close_view(View *v, gboolean ask_first);

static void on_tab_close(GtkButton *b, View *v) { (void)b; close_view(v, TRUE); }

static gboolean on_tab_press(GtkWidget *w, GdkEventButton *e, View *v)
{
	(void)w;
	if (e->button != 2 || e->type != GDK_BUTTON_PRESS)
		return FALSE;
	close_view(v, TRUE);
	return TRUE;
}

static void on_moved(Edit *e, View *v) { (void)e; lsp_moved(v); win_status(v->d->w); }
static void on_typed(Edit *e, guint c, View *v) { (void)e; lsp_typed(v, c); }
static void on_definition(Edit *e, View *v) { (void)e; lsp_definition(v); }
static gboolean on_edit_key(GtkWidget *w, GdkEventKey *k, View *v) { (void)w; return lsp_key(v, k); }

static gboolean on_edit_focus(GtkWidget *w, GdkEventFocus *f, View *v)
{
	(void)w; (void)f;
	int side = gtk_widget_is_ancestor(v->page, v->d->w->nb[1]);
	if (side != v->d->w->side_on) {
		v->d->w->side_on = side;
		win_status(v->d->w);
	}
	return FALSE;
}

static void on_context(Edit *e, GdkEvent *ev, View *v)
{
	(void)v;
	GMenu *m = g_menu_new(), *s = g_menu_new();
	g_menu_append(s, _("Cut"), "win.edit::cut");
	g_menu_append(s, _("Copy"), "win.edit::copy");
	g_menu_append(s, _("Paste"), "win.edit::paste");
	g_menu_append_section(m, NULL, G_MENU_MODEL(s));
	g_object_unref(s);
	s = g_menu_new();
	g_menu_append(s, _("Go to Definition"), "win.definition");
	g_menu_append(s, _("Select Every Match"), "win.edit::every-same");
	g_menu_append(s, _("Toggle Comment"), "win.edit::comment");
	g_menu_append(s, _("Find in Project"), "win.search");
	g_menu_append_section(m, NULL, G_MENU_MODEL(s));
	g_object_unref(s);
	GtkWidget *menu = gtk_menu_new_from_model(G_MENU_MODEL(m));
	g_object_unref(m);
	gtk_menu_attach_to_widget(GTK_MENU(menu), GTK_WIDGET(e), NULL);
	g_signal_connect(menu, "selection-done", G_CALLBACK(gtk_widget_destroy), NULL);
	gtk_menu_popup_at_pointer(GTK_MENU(menu), ev);
}

static View *view_new(Doc *d, int side)
{
	Win *w = d->w;
	View *v = g_new0(View, 1);
	v->d = d;
	v->e = LATHE_EDIT(edit_new(d->b));
	v->page = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_overlay_scrolling(GTK_SCROLLED_WINDOW(v->page), FALSE);
	gtk_container_add(GTK_CONTAINER(v->page), GTK_WIDGET(v->e));
	g_object_set_data(G_OBJECT(v->page), "lathe-view", v);
	g_signal_connect(v->e, "moved", G_CALLBACK(on_moved), v);
	g_signal_connect(v->e, "typed", G_CALLBACK(on_typed), v);
	g_signal_connect(v->e, "definition", G_CALLBACK(on_definition), v);
	g_signal_connect(v->e, "context", G_CALLBACK(on_context), v);
	g_signal_connect(v->e, "key-press-event", G_CALLBACK(on_edit_key), v);
	g_signal_connect(v->e, "focus-in-event", G_CALLBACK(on_edit_focus), v);
	if (d->diff)
		edit_set_diff(v->e, d->diff);
	edit_set_problems(v->e, d->problems);
	edit_set_changes(v->e, d->changes);
	edit_set_find(v->e, w->finding);
	g_ptr_array_add(d->views, v);

	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4), *ev = gtk_event_box_new();
	gtk_event_box_set_visible_window(GTK_EVENT_BOX(ev), FALSE);
	gtk_event_box_set_above_child(GTK_EVENT_BOX(ev), FALSE);
	GtkWidget *x = gtk_button_new_from_icon_name("window-close-symbolic", GTK_ICON_SIZE_MENU);
	gtk_button_set_relief(GTK_BUTTON(x), GTK_RELIEF_NONE);
	gtk_widget_set_focus_on_click(x, FALSE);
	gtk_widget_set_valign(x, GTK_ALIGN_CENTER);
	gtk_widget_set_tooltip_text(x, _("Close (Command-W)"));
	add_class(x, "tab-close");
	g_signal_connect(x, "clicked", G_CALLBACK(on_tab_close), v);
	g_signal_connect(ev, "button-press-event", G_CALLBACK(on_tab_press), v);
	gtk_widget_set_has_tooltip(ev, TRUE);
	g_signal_connect(ev, "query-tooltip", G_CALLBACK(on_tab_tip), v);
	v->label = gtk_label_new(d->name);
	gtk_label_set_ellipsize(GTK_LABEL(v->label), PANGO_ELLIPSIZE_MIDDLE);
	gtk_label_set_width_chars(GTK_LABEL(v->label), 7);
	v->dot = gtk_label_new("●");
	add_class(v->dot, "tab-dot");
	gtk_widget_set_no_show_all(v->dot, TRUE);
	gtk_box_pack_start(GTK_BOX(box), x, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(box), v->label, TRUE, TRUE, 0);
	gtk_box_pack_end(GTK_BOX(box), v->dot, FALSE, FALSE, 2);
	gtk_container_add(GTK_CONTAINER(ev), box);
	gtk_widget_show_all(ev);
	gtk_widget_show_all(v->page);
	GtkNotebook *nb = GTK_NOTEBOOK(w->nb[side]);
	gtk_notebook_insert_page(nb, v->page, ev, gtk_notebook_get_current_page(nb) + 1);
	gtk_notebook_set_tab_reorderable(nb, v->page, TRUE);
	gtk_notebook_set_tab_detachable(nb, v->page, TRUE);
	tips_rest(w);
	gtk_container_child_set(GTK_CONTAINER(nb), v->page, "tab-expand", TRUE, "tab-fill", TRUE, NULL);
	view_label(v);
	return v;
}

static void sides_shown(Win *w)
{
	gboolean any0 = gtk_notebook_get_n_pages(GTK_NOTEBOOK(w->nb[0])) > 0, any1 = gtk_notebook_get_n_pages(GTK_NOTEBOOK(w->nb[1])) > 0;
	gtk_widget_set_visible(w->nb[1], any1);
	gtk_widget_set_visible(w->nb[0], any0 || !any1);
	gtk_stack_set_visible_child_name(GTK_STACK(w->stack), any0 || any1 ? "editors" : "empty");
	if (!any1 && w->side_on)
		w->side_on = 0;
	if (!any0 && any1)
		w->side_on = 1;
}

static void close_view(View *v, gboolean ask_first)
{
	Doc *d = v->d;
	Win *w = d->w;
	if (ask_first && d->views->len == 1 && !d->diff && buf_modified(d->b)) {
		if (d->asking)
			return;
		d->asking = TRUE;
		g_autofree char *what = g_strdup_printf(_("Do you want to save the changes to “%s”?"), d->name);
		int r = ask(w, what, _("Your changes will be lost if you don’t save them."), _("Don’t Save"), GTK_RESPONSE_REJECT, _("Cancel"), GTK_RESPONSE_CANCEL,
			    _("Save"), GTK_RESPONSE_ACCEPT, NULL);
		d->asking = FALSE;
		if (r == GTK_RESPONSE_CANCEL || (r == GTK_RESPONSE_ACCEPT && !doc_save(d)))
			return;
		recovery_drop(d);
	}
	lsp_view_gone(v);
	g_ptr_array_remove(d->views, v);
	GtkWidget *page = v->page;
	g_signal_handlers_disconnect_by_data(v->e, v);
	g_object_set_data(G_OBJECT(page), "lathe-view", NULL);
	gtk_widget_destroy(page);
	g_free(v);
	if (!d->views->len)
		doc_free(d);
	if (w->closing)
		return;
	sides_shown(w);
	View *now = win_view(w);
	if (now)
		view_focus(now);
	win_status(w);
	session_soon(w);
}

View *win_show_doc(Win *w, Doc *d)
{
	View *v = NULL;
	for (guint i = 0; i < d->views->len; i++) {
		View *k = d->views->pdata[i];
		if (!v || gtk_widget_is_ancestor(k->page, w->nb[w->side_on]))
			v = k;
	}
	if (!v)
		v = view_new(d, w->side_on);
	sides_shown(w);
	int side = gtk_widget_is_ancestor(v->page, w->nb[1]);
	w->side_on = side;
	gtk_notebook_set_current_page(GTK_NOTEBOOK(w->nb[side]), gtk_notebook_page_num(GTK_NOTEBOOK(w->nb[side]), v->page));
	view_focus(v);
	win_status(w);
	return v;
}

View *win_open(Win *w, const char *path, int line, int col, int end_col)
{
	g_autofree char *p = g_canonicalize_filename(path, NULL);
	Doc *d = win_find_doc(w, p);
	if (!d) {
		/* an empty new file gives its tab up */
		View *old = win_view(w);
		gboolean spare = old && !old->d->path && !old->d->diff && !buf_modified(old->d->b) && old->d->b->n == 1 && !old->d->b->longest &&
				 old->d->views->len == 1;
		d = doc_new(w, "");
		if (g_file_test(p, G_FILE_TEST_EXISTS) && !doc_read(d, p, ENC_AUTO, FALSE)) {
			doc_free(d);
			return NULL;
		}
		doc_set_path(d, p);
		win_show_doc(w, d);
		if (spare)
			close_view(old, FALSE);
		lsp_opened(d);
		git_doc(d);
		panel_doc(d);
		session_soon(w);
	}
	View *v = win_show_doc(w, d);
	if (line >= 0)
		edit_goto(v->e, line, col, end_col);
	tree_select(w, p);
	return v;
}

static void on_switch(GtkNotebook *nb, GtkWidget *page, guint n, Win *w)
{
	(void)n;
	if (w->closing)
		return;
	View *v = view_of(page);
	w->side_on = GTK_WIDGET(nb) == w->nb[1];
	if (v && v->d->path)
		tree_select(w, v->d->path);
	win_status(w);
	session_soon(w);
}

static void on_pages(GtkNotebook *nb, GtkWidget *page, guint n, Win *w)
{
	(void)nb; (void)page; (void)n;
	if (!w->closing)
		sides_shown(w);
}

/* A tab dragged to the other side leaves one and comes to the other: the typing goes with it */
static void on_page_gone(GtkNotebook *nb, GtkWidget *page, guint n, Win *w)
{
	w->dragged = page;
	on_pages(nb, page, n, w);
}

static gboolean focus_later(gpointer data)
{
	Win *w = data;
	w->focus_later = 0;
	View *v = win_view(w);
	if (v)
		view_focus(v);
	return G_SOURCE_REMOVE;
}

static void on_page_come(GtkNotebook *nb, GtkWidget *page, guint n, Win *w)
{
	on_pages(nb, page, n, w);
	if (page != w->dragged || w->closing)
		return;
	w->dragged = NULL;
	w->side_on = nb == GTK_NOTEBOOK(w->nb[1]);
	if (!w->focus_later)
		w->focus_later = g_idle_add(focus_later, w);
}

/* ---- The status line and the title ---- */

static void enable(Win *w, const char *name, gboolean on)
{
	GAction *a = g_action_map_lookup_action(G_ACTION_MAP(w->win), name);
	if (a)
		g_simple_action_set_enabled(G_SIMPLE_ACTION(a), on);
}

static char *problem_count(int errors, int warnings)
{
	g_autofree char *e = g_strdup_printf(P_("%d error", "%d errors", errors), errors), *n = g_strdup_printf(P_("%d warning", "%d warnings", warnings), warnings);
	/* TR: "2 errors", then "1 warning" */
	return !warnings ? g_steal_pointer(&e) : !errors ? g_steal_pointer(&n) : g_strdup_printf(_("%s, %s"), e, n);
}

void win_status(Win *w)
{
	if (w->closing)
		return;
	View *v = win_view(w);
	static const char *const need[] = {"save", "save-as", "revert", "close", "find", "replace", "goto", "split", "edit", "definition", "complete"};
	for (guint i = 0; i < G_N_ELEMENTS(need); i++)
		enable(w, need[i], v != NULL);
	g_autofree char *project = w->root ? g_filename_display_basename(w->root) : g_strdup(v ? v->d->name : APP_NAME);
	gtk_label_set_text(GTK_LABEL(w->title), project);
	const char *branch = git_branch(w);
	int ahead = 0, behind = 0;
	git_counts(w, &ahead, &behind);
	g_autofree char *up = ahead ? g_strdup_printf("  ↑%d", ahead) : NULL, *down = behind ? g_strdup_printf("  ↓%d", behind) : NULL;
	g_autofree char *sub = g_strconcat(branch ? branch : "", up ? up : "", down ? down : "", NULL);
	gtk_label_set_text(GTK_LABEL(w->subtitle), sub);
	gtk_widget_set_visible(gtk_widget_get_parent(w->subtitle), branch != NULL);
	g_autofree char *t = v && w->root ? g_strdup_printf("%s — %s", v->d->name, project) : g_strdup(project);
	gtk_window_set_title(w->win, t);
	if (!v) {
		GtkWidget *l[] = {w->s_place, w->s_lang, w->s_indent, w->s_enc, w->s_problems};
		for (guint i = 0; i < G_N_ELEMENTS(l); i++)
			gtk_label_set_text(GTK_LABEL(l[i]), "");
		return;
	}
	Doc *d = v->d;
	if (gtk_widget_get_visible(v->dot) != (!d->diff && buf_modified(d->b)))
		for (guint i = 0; i < d->views->len; i++)
			view_label(d->views->pdata[i]);
	Caret c = edit_cursor(v->e);
	Line *l = buf_line(d->b, c.at.line);
	int col = (int)g_utf8_strlen(l->s ? l->s : "", c.at.col) + 1;
	g_autofree char *place = NULL;
	if (edit_cursors(v->e) > 1)
		place = g_strdup_printf(P_("%d cursor", "%d cursors", edit_cursors(v->e)), edit_cursors(v->e));
	else if (c.at.line != c.anchor.line) {
		int n = ABS(c.at.line - c.anchor.line) + (pos_max(c.at, c.anchor).col > 0);     /* (up to a line's start: not that line) */
		place = g_strdup_printf(P_("Line %d, Column %d (%d line selected)", "Line %d, Column %d (%d lines selected)", n), c.at.line + 1, col, n);
	} else if (c.at.col != c.anchor.col) {
		int a = MIN(c.at.col, c.anchor.col), z = MAX(c.at.col, c.anchor.col);
		place = g_strdup_printf(_("Line %d, Column %d (%d selected)"), c.at.line + 1, col, (int)g_utf8_strlen(l->s + a, z - a));
	} else
		place = g_strdup_printf(_("Line %d, Column %d"), c.at.line + 1, col);
	gtk_label_set_text(GTK_LABEL(w->s_place), place);
	gtk_label_set_text(GTK_LABEL(w->s_lang), d->diff ? _("Comparison") : _(d->b->lang->name));
	int in = edit_indent(v->e);
	g_autofree char *indent = in ? g_strdup_printf(P_("%d space", "%d spaces", in), in) : g_strdup(_("Tabs"));
	gtk_label_set_text(GTK_LABEL(w->s_indent), indent);
	g_autofree char *enc = d->b->mixed ? g_strdup_printf(_("%s, mixed line endings"), enc_short(d->fmt.enc)) :
			       d->fmt.eol == EOL_LF ? g_strdup(enc_short(d->fmt.enc)) : g_strdup_printf("%s, %s", enc_short(d->fmt.enc), eol_short(d->fmt.eol));
	gtk_label_set_text(GTK_LABEL(w->s_enc), enc);
	int errors = 0, warnings = 0;
	const char *here = NULL;
	for (guint i = 0; i < d->problems->len; i++) {
		Problem *p = &g_array_index(d->problems, Problem, i);
		errors += p->severity == 1;
		warnings += p->severity == 2;
		if (p->a.line == c.at.line && !here)
			here = p->text;
	}
	g_autofree char *first = here ? g_strndup(here, strcspn(here, "\n")) : NULL;
	g_autofree char *pr = here ? g_steal_pointer(&first) :
			      errors || warnings ? problem_count(errors, warnings) : g_strdup("");
	if (!w->said || g_get_monotonic_time() - w->said > 5 * G_USEC_PER_SEC)
		gtk_label_set_text(GTK_LABEL(w->s_problems), pr);
}

void win_say(Win *w, const char *s)
{
	gtk_label_set_text(GTK_LABEL(w->s_problems), s);
	w->said = g_get_monotonic_time();
}

/* ---- The find bar ---- */

static gboolean on(GtkWidget *b) { return gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(b)); }

static void marks_all(Win *w, const Find *f)
{
	for (guint i = 0; i < w->docs->len; i++) {
		Doc *d = w->docs->pdata[i];
		for (guint k = 0; k < d->views->len; k++)
			edit_set_find(((View *)d->views->pdata[k])->e, f);
	}
}

/* How many there are, counted for no longer than a blink */
static void find_say(Win *w)
{
	View *v = win_view(w);
	Find *f = w->finding;
	g_autofree char *s = NULL;
	GtkStyleContext *c = gtk_widget_get_style_context(w->find_text);
	gtk_style_context_remove_class(c, "error");
	gtk_widget_set_tooltip_text(w->find_text, f ? f->why : NULL);
	if (f && f->bad) {
		s = g_strdup(_("Not a pattern"));
		gtk_style_context_add_class(c, "error");
	} else if (f && f->len && v) {
		int n = 0, at = 0, a, z;
		Pos here = pos_min(edit_cursor(v->e).at, edit_cursor(v->e).anchor);
		gint64 stop = g_get_monotonic_time() + 60000;
		gboolean all = TRUE;
		for (int i = 0; i < v->d->b->n && all; i++) {
			Line *l = buf_line(v->d->b, i);
			for (int from = 0; find_in(f, l->s, l->len, from, &a, &z); from = MAX(z, a + 1)) {
				n++;
				if (i == here.line && a == here.col)
					at = n;
			}
			if (!(i & 255) && g_get_monotonic_time() > stop)
				all = FALSE;
		}
		if (!n && all) {
			s = g_strdup(_("Not found"));
			gtk_style_context_add_class(c, "error");
		} else if (at && all)
			s = g_strdup_printf(_("%d of %d"), at, n);
		else
			s = g_strdup_printf(all ? P_("%d found", "%d found", n) : _("%d or more"), n);
	}
	gtk_label_set_text(GTK_LABEL(w->find_count), s ? s : "");
}

static void find_step(Win *w, gboolean back)
{
	View *v = win_view(w);
	Pos a, z;
	if (!v || !w->finding)
		return;
	Caret c = edit_cursor(v->e);
	if (buf_find(v->d->b, w->finding, back ? pos_min(c.at, c.anchor) : pos_max(c.at, c.anchor), back, &a, &z)) {
		edit_goto(v->e, a.line, a.col, z.col);
	}
	find_say(w);
}

static void find_again(Win *w)
{
	Find *old = w->finding;
	w->finding = find_new(gtk_entry_get_text(GTK_ENTRY(w->find_text)), on(w->find_regex), on(w->find_case), on(w->find_word));
	marks_all(w, w->finding);
	find_free(old);
}

/* What's typed is found from where the cursor was: the selection's start stays put */
static void on_find_typed(GtkWidget *x, Win *w)
{
	(void)x;
	find_again(w);
	View *v = win_view(w);
	Pos a, z;
	if (v) {
		Caret c = edit_cursor(v->e);
		if (buf_find(v->d->b, w->finding, pos_min(c.at, c.anchor), FALSE, &a, &z))
			edit_goto(v->e, a.line, a.col, z.col);
	}
	find_say(w);
}

static void find_show(Win *w, gboolean replace)
{
	View *v = win_view(w);
	if (!v)
		return;
	g_autofree char *s = edit_selection(v->e);
	gtk_widget_show(w->find);
	gtk_widget_set_visible(w->find_replace, replace);
	g_signal_handlers_block_by_func(w->find_text, on_find_typed, w);
	if (s && !strchr(s, '\n')) {
		g_autofree char *esc = on(w->find_regex) ? g_regex_escape_string(s, -1) : NULL;
		gtk_entry_set_text(GTK_ENTRY(w->find_text), esc ? esc : s);
	}
	g_signal_handlers_unblock_by_func(w->find_text, on_find_typed, w);
	find_again(w);
	find_say(w);
	gtk_widget_grab_focus(w->find_text);
	gtk_editable_select_region(GTK_EDITABLE(w->find_text), 0, -1);
}

static void find_hide(Win *w)
{
	gtk_widget_hide(w->find);
	marks_all(w, NULL);
	find_free(w->finding);
	w->finding = NULL;
	View *v = win_view(w);
	if (v)
		view_focus(v);
}

static char *replacement(Win *w)
{
	const char *t = gtk_entry_get_text(GTK_ENTRY(w->find_with));
	return g_strdup(t);
}

static void on_replace(GtkButton *b, Win *w)
{
	(void)b;
	View *v = win_view(w);
	if (!v || !w->finding || v->d->b->readonly)
		return;
	Caret c = edit_cursor(v->e);
	Pos a = pos_min(c.at, c.anchor), z = pos_max(c.at, c.anchor);
	Line *l = buf_line(v->d->b, a.line);
	int s, e;
	if (a.line == z.line && find_in(w->finding, l->s, l->len, a.col, &s, &e) && s == a.col && e == z.col) {
		g_autofree char *with = replacement(w), *t = find_expand(w->finding, l->s, l->len, s, with);
		edit_replace(v->e, a, z, t);
	}
	find_step(w, FALSE);
}

static void on_replace_all(GtkButton *b, Win *w)
{
	(void)b;
	View *v = win_view(w);
	if (!v || !w->finding || w->finding->bad)
		return;
	Caret c = edit_cursor(v->e);
	/* in the selection, if it's more than a line; else everywhere */
	Pos a = {0, 0}, z = buf_end_pos(v->d->b);
	if (c.at.line != c.anchor.line) {
		a = pos_min(c.at, c.anchor);
		z = pos_max(c.at, c.anchor);
	}
	g_autofree char *with = replacement(w);
	int n = buf_replace_all(v->d->b, w->finding, with, a, z);
	g_autofree char *s = g_strdup_printf(P_("%d replaced", "%d replaced", n), n);
	win_status(w);
	gtk_label_set_text(GTK_LABEL(w->find_count), s ? s : "");
}

static void on_next(GtkButton *b, Win *w) { (void)b; find_step(w, FALSE); }
static void on_prev(GtkButton *b, Win *w) { (void)b; find_step(w, TRUE); }
static void on_done(GtkButton *b, Win *w) { (void)b; find_hide(w); }

static gboolean on_find_key(GtkWidget *x, GdkEventKey *k, Win *w)
{
	(void)x;
	if (k->keyval == GDK_KEY_Escape) {
		find_hide(w);
		return TRUE;
	}
	if (k->keyval == GDK_KEY_Return || k->keyval == GDK_KEY_KP_Enter) {
		if (x == w->find_with)
			on_replace(NULL, w);
		else
			find_step(w, k->state & GDK_SHIFT_MASK);
		return TRUE;
	}
	return FALSE;
}

static GtkWidget *find_toggle(Win *w, GtkWidget *box, const char *label, const char *tip)
{
	GtkWidget *b = gtk_toggle_button_new_with_label(label);
	gtk_widget_set_tooltip_text(b, tip);
	gtk_widget_set_focus_on_click(b, FALSE);
	g_signal_connect(b, "toggled", G_CALLBACK(on_find_typed), w);
	gtk_box_pack_start(GTK_BOX(box), b, FALSE, FALSE, 0);
	return b;
}

static GtkWidget *text_button(const char *label, GCallback f, Win *w)
{
	GtkWidget *b = gtk_button_new_with_label(label);
	gtk_widget_set_focus_on_click(b, FALSE);
	g_signal_connect(b, "clicked", f, w);
	return b;
}

static GtkWidget *find_bar(Win *w)
{
	GtkWidget *v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5), *h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	add_class(v, "find-bar");
	w->find_text = gtk_search_entry_new();
	gtk_entry_set_placeholder_text(GTK_ENTRY(w->find_text), _("Find"));
	g_signal_connect(w->find_text, "changed", G_CALLBACK(on_find_typed), w);
	g_signal_connect(w->find_text, "key-press-event", G_CALLBACK(on_find_key), w);
	gtk_box_pack_start(GTK_BOX(h), w->find_text, TRUE, TRUE, 0);
	GtkWidget *how = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	add_class(how, "linked");
	add_class(how, "g4-segmented");
	w->find_case = find_toggle(w, how, "Aa", _("Match capitals and small letters"));
	w->find_word = find_toggle(w, how, _("Word"), _("Whole words only"));
	w->find_regex = find_toggle(w, how, ".*", _("A pattern (regular expression)"));
	gtk_box_pack_start(GTK_BOX(h), how, FALSE, FALSE, 0);
	w->find_count = gtk_label_new("");
	add_class(w->find_count, "find-count");
	gtk_label_set_width_chars(GTK_LABEL(w->find_count), 11);
	gtk_box_pack_start(GTK_BOX(h), w->find_count, FALSE, FALSE, 0);
	GtkWidget *step = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	add_class(step, "linked");
	GtkWidget *p = glyph_button("go-previous-symbolic", _("The one before (Shift-Command-G)"), NULL),
		  *n = glyph_button("go-next-symbolic", _("The next one (Command-G)"), NULL);
	g_signal_connect(p, "clicked", G_CALLBACK(on_prev), w);
	g_signal_connect(n, "clicked", G_CALLBACK(on_next), w);
	gtk_box_pack_start(GTK_BOX(step), p, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(step), n, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(h), step, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(h), text_button(_("Done"), G_CALLBACK(on_done), w), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(v), h, FALSE, FALSE, 0);
	w->find_replace = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	w->find_with = gtk_entry_new();
	gtk_entry_set_placeholder_text(GTK_ENTRY(w->find_with), _("Replace with (\\1 is a pattern’s first group)"));
	g_signal_connect(w->find_with, "key-press-event", G_CALLBACK(on_find_key), w);
	gtk_box_pack_start(GTK_BOX(w->find_replace), w->find_with, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(w->find_replace), text_button(_("Replace"), G_CALLBACK(on_replace), w), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(w->find_replace), text_button(_("Replace All"), G_CALLBACK(on_replace_all), w), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(v), w->find_replace, FALSE, FALSE, 0);
	gtk_widget_show_all(v);
	gtk_widget_set_no_show_all(v, TRUE);
	gtk_widget_hide(v);
	return v;
}

/* ---- Files changed by other programs ---- */

void win_renamed(Win *w, const char *was, const char *now)
{
	gsize n = strlen(was);
	for (guint i = 0; i < w->docs->len; i++) {
		Doc *d = w->docs->pdata[i];
		if (!d->path || strncmp(d->path, was, n) || (d->path[n] && d->path[n] != '/'))
			continue;
		g_autofree char *p = g_strconcat(now, d->path + n, NULL);
		lsp_closed(d);
		doc_set_path(d, p);
		lsp_opened(d);
		doc_changed_name(d);
	}
	session_soon(w);
}

void win_check(Win *w)
{
	for (guint i = 0; i < w->docs->len; i++) {
		Doc *d = w->docs->pdata[i];
		if (!d->path || !d->exists || d->diff)
			continue;
		gint64 now = file_mtime(d->path);
		if (now == d->mtime || now == d->unread || !now)
			continue;
		if (!buf_modified(d->b)) {
			doc_reload(d, d->fmt.enc);
			continue;
		}
		w->info_doc = d;
		g_autofree char *s = g_strdup_printf(_("Another program has changed “%s”."), d->name);
		gtk_label_set_text(GTK_LABEL(w->info_label), s);
		gtk_widget_show(w->info);
	}
}

static void on_info(GtkInfoBar *b, int r, Win *w)
{
	(void)b;
	Doc *d = w->info_doc;
	w->info_doc = NULL;
	gtk_widget_hide(w->info);
	if (!d)
		return;
	if (r == 1)
		doc_reload(d, d->fmt.enc);
	else
		d->mtime = file_mtime(d->path);
}

static void on_active(GObject *o, GParamSpec *p, Win *w)
{
	(void)o; (void)p;
	if (w->closing || !gtk_window_is_active(w->win))
		return;
	win_check(w);
	git_look(w);
	files_stale(w);
}

/* ---- Commands ---- */

static void cmd_new(Win *w) { win_show_doc(w, doc_new(w, NULL)); }

static void cmd_open(Win *w, gboolean folder)
{
	GtkWidget *dlg = gtk_file_chooser_dialog_new(folder ? _("Open Folder") : _("Open"), w->win,
						     folder ? GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER : GTK_FILE_CHOOSER_ACTION_OPEN, _("_Cancel"),
						     GTK_RESPONSE_CANCEL, _("_Open"), GTK_RESPONSE_ACCEPT, NULL);
	GtkFileChooser *fc = GTK_FILE_CHOOSER(dlg);
	gtk_file_chooser_set_select_multiple(fc, !folder);
	gtk_dialog_set_default_response(GTK_DIALOG(dlg), GTK_RESPONSE_ACCEPT);
	gtk_file_chooser_set_current_folder(fc, w->root && !folder ? w->root : last_dir ? last_dir : g_get_home_dir());
	GSList *files = gtk_dialog_run(GTK_DIALOG(dlg)) == GTK_RESPONSE_ACCEPT ? gtk_file_chooser_get_files(fc) : NULL;
	gtk_widget_destroy(dlg);
	for (GSList *l = files; l; l = l->next)
		app_open(l->data);
	g_slist_free_full(files, g_object_unref);
}

static void cmd_split(Win *w)
{
	View *v = win_view(w);
	if (!v)
		return;
	/* the same file in the other side, at the same place; again there: that view goes */
	int other = !w->side_on;
	for (guint i = 0; i < v->d->views->len; i++) {
		View *k = v->d->views->pdata[i];
		if (k != v && gtk_widget_is_ancestor(k->page, w->nb[other])) {
			close_view(k, FALSE);
			return;
		}
	}
	int top = edit_top(v->e);
	Pos at = edit_cursor(v->e).at;
	View *n = view_new(v->d, other);
	gboolean first = !gtk_widget_get_visible(w->nb[1]);
	sides_shown(w);
	if (first)
		gtk_paned_set_position(GTK_PANED(w->halves), gtk_widget_get_allocated_width(w->halves) / 2);
	gtk_notebook_set_current_page(GTK_NOTEBOOK(w->nb[other]), gtk_notebook_page_num(GTK_NOTEBOOK(w->nb[other]), n->page));
	w->side_on = other;
	view_focus(n);
	edit_goto(n->e, at.line, at.col, -1);
	edit_set_top(n->e, top);
	session_soon(w);
}

static void cmd_revert(Win *w)
{
	View *v = win_view(w);
	if (!v || !v->d->path || !v->d->exists)
		return;
	g_autofree char *what = g_strdup_printf(_("Go back to the saved version of “%s”?"), v->d->name);
	if (!buf_modified(v->d->b) || ask(w, what, _("The changes you’ve made since will be lost."), _("Cancel"), GTK_RESPONSE_CANCEL, _("Revert"),
					 GTK_RESPONSE_OK, NULL) == GTK_RESPONSE_OK)
		doc_reload(v->d, v->d->fmt.enc);
}

static void tab_step(Win *w, int d)
{
	GtkNotebook *nb = GTK_NOTEBOOK(w->nb[w->side_on]);
	int n = gtk_notebook_get_n_pages(nb);
	if (n < 1)
		return;
	gtk_notebook_set_current_page(nb, (gtk_notebook_get_current_page(nb) + d + n) % n);
	View *v = win_view(w);
	if (v)
		view_focus(v);
}

static void zoom(int d)
{
	edit_look.size = d ? CLAMP(edit_look.size + d, 6, 48) : 11;
	prefs_save();
	edit_look_changed();
	panel_look();
}

static void next_problem(Win *w)
{
	View *v = win_view(w);
	Problem *best = NULL, *first = NULL;
	if (panel_next(w) || !v)
		return;
	Pos at = edit_cursor(v->e).at;
	for (guint i = 0; i < v->d->problems->len; i++) {
		Problem *p = &g_array_index(v->d->problems, Problem, i);
		if (!first || pos_cmp(p->a, first->a) < 0)
			first = p;
		if (pos_cmp(p->a, at) > 0 && (!best || pos_cmp(p->a, best->a) < 0))
			best = p;
	}
	if (best || first)
		edit_goto(v->e, (best ? best : first)->a.line, (best ? best : first)->a.col, -1);
}

void win_show_side(Win *w, int which)
{
	static const char *const names[] = {"files", "search", "changes"};
	gtk_widget_show(w->side);
	gtk_stack_set_visible_child_name(GTK_STACK(w->side_stack), names[which]);
	for (int i = 0; i < 3; i++)
		if (on(w->side_tab[i]) != (i == which))
			gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w->side_tab[i]), i == which);
	GAction *a = g_action_map_lookup_action(G_ACTION_MAP(w->win), "sidebar");
	g_simple_action_set_state(G_SIMPLE_ACTION(a), g_variant_new_boolean(TRUE));
}

static void on_side_tab(GtkToggleButton *b, Win *w)
{
	if (!gtk_toggle_button_get_active(b))
		return;
	for (int i = 0; i < 3; i++)
		if (GTK_WIDGET(b) == w->side_tab[i])
			win_show_side(w, i);
}

static void act(GSimpleAction *a, GVariant *p, gpointer data)
{
	Win *w = data;
	const char *n = g_action_get_name(G_ACTION(a));
	View *v = win_view(w);
	if (!strcmp(n, "new")) cmd_new(w);
	else if (!strcmp(n, "open")) cmd_open(w, FALSE);
	else if (!strcmp(n, "open-folder")) cmd_open(w, TRUE);
	else if (!strcmp(n, "go")) palette_show(w, "");
	else if (!strcmp(n, "commands")) palette_show(w, ">");
	else if (!strcmp(n, "goto")) palette_show(w, ":");
	else if (!strcmp(n, "save") && v) doc_save(v->d);
	else if (!strcmp(n, "save-as") && v && !v->d->diff) doc_save_as(v->d);
	else if (!strcmp(n, "save-all")) {
		for (guint i = 0; i < w->docs->len; i++)
			if (buf_modified(((Doc *)w->docs->pdata[i])->b) && !doc_save(w->docs->pdata[i]))
				break;
	}
	else if (!strcmp(n, "revert")) cmd_revert(w);
	else if (!strcmp(n, "close")) {
		if (v)
			close_view(v, TRUE);
	}
	else if (!strcmp(n, "close-window")) gtk_window_close(w->win);
	else if (!strcmp(n, "edit") && v) edit_command(v->e, g_variant_get_string(p, NULL));
	else if (!strcmp(n, "find")) find_show(w, FALSE);
	else if (!strcmp(n, "replace")) find_show(w, TRUE);
	else if (!strcmp(n, "find-next") || !strcmp(n, "find-previous")) {
		if (!w->finding)
			find_show(w, FALSE);
		else
			find_step(w, !strcmp(n, "find-previous"));
	}
	else if (!strcmp(n, "search")) {
		g_autofree char *s = v ? edit_selection(v->e) : NULL;
		win_show_side(w, 1);
		search_show(w, s && !strchr(s, '\n') ? s : NULL);
	}
	else if (!strcmp(n, "files")) win_show_side(w, 0);
	else if (!strcmp(n, "changes")) win_show_side(w, 2);
	else if (!strcmp(n, "split")) cmd_split(w);
	else if (!strcmp(n, "next-tab")) tab_step(w, 1);
	else if (!strcmp(n, "previous-tab")) tab_step(w, -1);
	else if (!strcmp(n, "bigger")) zoom(1);
	else if (!strcmp(n, "smaller")) zoom(-1);
	else if (!strcmp(n, "actual-size")) zoom(0);
	else if (!strcmp(n, "definition") && v) lsp_definition(v);
	else if (!strcmp(n, "complete") && v) lsp_complete(v, TRUE);
	else if (!strcmp(n, "next-problem")) next_problem(w);
	else if (!strcmp(n, "tree")) tree_command(w, g_variant_get_string(p, NULL));
	else if (!strcmp(n, "git")) git_net(w, g_variant_get_string(p, NULL));
	else if (!strcmp(n, "terminal")) panel_terminal(w);
	else if (!strcmp(n, "task")) panel_task(w, g_variant_get_string(p, NULL));
	else if (!strcmp(n, "lang") && v) {
		buf_set_lang(v->d->b, lang_by_id(g_variant_get_string(p, NULL)));
		for (guint i = 0; i < v->d->views->len; i++)
			gtk_widget_queue_draw(GTK_WIDGET(((View *)v->d->views->pdata[i])->e));
		win_status(w);
	}
	else if (!strcmp(n, "indent") && v) {
		for (guint i = 0; i < v->d->views->len; i++)
			edit_set_indent(((View *)v->d->views->pdata[i])->e, atoi(g_variant_get_string(p, NULL)));
		win_status(w);
	}
	else if (!strcmp(n, "eol") && v && !v->d->diff) {
		v->d->fmt.eol = (Eol)CLAMP(atoi(g_variant_get_string(p, NULL)), 0, EOL_COUNT - 1);
		buf_set_ends(v->d->b, NULL, 0);
		buf_unsaved(v->d->b);
		recovery_changed(v->d);
		doc_changed_name(v->d);
	}
	else if (!strcmp(n, "reopen") && v && v->d->path && v->d->exists) {
		if (!buf_modified(v->d->b))
			doc_reload(v->d, (Enc)atoi(g_variant_get_string(p, NULL)));
		else
			tell(w, _("Save or revert your changes first."), _("Reopening reads the file again."));
	}
}

void wins_look(void)
{
	for (GList *l = gtk_application_get_windows(app); l; l = l->next) {
		GAction *a = G_IS_ACTION_MAP(l->data) ? g_action_map_lookup_action(G_ACTION_MAP(l->data), "wrap") : NULL;
		if (a)
			g_simple_action_set_state(G_SIMPLE_ACTION(a), g_variant_new_boolean(edit_look.wrap));
	}
}

static void st_wrap(GSimpleAction *a, GVariant *v, gpointer data)
{
	(void)a; (void)data;
	edit_look.wrap = g_variant_get_boolean(v);
	prefs_save();
	edit_look_changed();
	wins_look();
}

static void st_side(GSimpleAction *a, GVariant *v, gpointer data)
{
	Win *w = data;
	gtk_widget_set_visible(w->side, g_variant_get_boolean(v));
	g_simple_action_set_state(a, v);
	session_soon(w);
}

static void st_panel(GSimpleAction *a, GVariant *v, gpointer data)
{
	panel_show(data, g_variant_get_boolean(v));
	g_simple_action_set_state(a, v);
	session_soon(data);
}

static const char *const plain_actions[] = {"new", "open", "open-folder", "go", "commands", "goto", "save", "save-as", "save-all", "revert", "close",
	"close-window", "find", "replace", "find-next", "find-previous", "search", "files", "changes", "split", "next-tab", "previous-tab", "bigger", "smaller",
	"actual-size", "definition", "complete", "next-problem", "terminal"};
static const char *const string_actions[] = {"edit", "tree", "task", "lang", "indent", "eol", "reopen", "git"};

/* ---- The menus ---- */

static const G4Menu menu[] = {
	{APP_NAME, NULL, NULL},
	{"Preferences…", "app.preferences", "<Primary>comma"}, {"-", NULL, NULL}, {"Hide Lathe", "app.hide", "<Primary>h"}, {"-", NULL, NULL},
	{"Quit Lathe", "app.quit", "<Primary>q"},
	{"File", NULL, NULL},
	{"New File", "win.new", "<Primary>n"}, {"New Window", "app.new-window", "<Primary><Shift>n"}, {"-", NULL, NULL},
	{"Open…", "win.open", "<Primary>o"}, {"Open Folder…", "win.open-folder", "<Primary><Shift>o"}, {"+Open Recent", "recent", NULL},
	{"-", NULL, NULL},
	{"Close", "win.close", "<Primary>w"}, {"Close Window", "win.close-window", "<Primary><Shift>w"}, {"Save", "win.save", "<Primary>s"},
	{"Save As…", "win.save-as", "<Primary><Shift>s"}, {"Save All", "win.save-all", "<Primary><Alt>s"}, {"Revert to Saved", "win.revert", NULL},
	{"Edit", NULL, NULL},
	{"Undo", "win.edit::undo", "<Primary>z"}, {"Redo", "win.edit::redo", "<Primary><Shift>z"}, {"-", NULL, NULL},
	{"Cut", "app.cut", "<Primary>x"}, {"Copy", "app.copy", "<Primary>c"}, {"Paste", "app.paste", "<Primary>v"},
	{"Select All", "app.select-all", "<Primary>a"}, {"-", NULL, NULL},
	{"Toggle Comment", "win.edit::comment", "<Primary>slash"}, {"Indent", "win.edit::indent", "<Primary>bracketright"},
	{"Outdent", "win.edit::outdent", "<Primary>bracketleft"},
	{"{Lines", NULL, NULL},
	{"Move Up", "win.edit::line-up", NULL}, {"Move Down", "win.edit::line-down", NULL}, {"Duplicate", "win.edit::duplicate", "<Primary><Shift>d"},
	{"Delete", "win.edit::delete-line", "<Primary><Shift>k"}, {"Select", "win.edit::select-line", NULL},
	{"}", NULL, NULL},
	{"{Cursors", NULL, NULL},
	{"Select the Next Match", "win.edit::next-same", "<Primary>d"}, {"Select Every Match", "win.edit::every-same", "<Primary><Shift>l"}, {"-", NULL, NULL},
	{"Add Cursor Above", "win.edit::cursor-above", NULL}, {"Add Cursor Below", "win.edit::cursor-below", NULL}, {"One Cursor", "win.edit::one-cursor", NULL},
	{"}", NULL, NULL},
	{"{Folding", NULL, NULL},
	{"Fold", "win.edit::fold", "<Primary><Alt>bracketleft"}, {"Unfold", "win.edit::unfold", "<Primary><Alt>bracketright"},
	{"Fold All", "win.edit::fold-all", NULL}, {"Unfold All", "win.edit::unfold-all", NULL},
	{"}", NULL, NULL},
	{"Complete", "win.complete", "<Control>space"},
	{"Find", NULL, NULL},
	{"Find…", "win.find", "<Primary>f"}, {"Find and Replace…", "win.replace", "<Primary><Alt>f"}, {"Find Next", "win.find-next", "<Primary>g"},
	{"Find Previous", "win.find-previous", "<Primary><Shift>g"}, {"-", NULL, NULL}, {"Find in Project…", "win.search", "<Primary><Shift>f"},
	{"Go", NULL, NULL},
	{"Go to File…", "win.go", "<Primary>p"}, {"Go to Line…", "win.goto", "<Primary>l"}, {"Commands…", "win.commands", "<Primary><Shift>p"}, {"-", NULL, NULL},
	{"Go to Definition", "win.definition", "F12"}, {"Matching Bracket", "win.edit::bracket", "<Primary><Shift>backslash"},
	{"Next Problem", "win.next-problem", "F8"}, {"-", NULL, NULL},
	{"Next Tab", "win.next-tab", "<Primary><Shift>bracketright"}, {"Previous Tab", "win.previous-tab", "<Primary><Shift>bracketleft"},
	{"View", NULL, NULL},
	{"Files", "win.files", "<Primary><Shift>e"}, {"Changes", "win.changes", "<Primary><Shift>c"}, {"Show Sidebar", "win.sidebar", "<Primary>b"},
	{"Split Editor", "win.split", "<Primary>backslash"}, {"Wrap Lines", "win.wrap", "<Alt>z"}, {"-", NULL, NULL}, {"+Language", "lang", NULL}, {"+Indentation", "indent", NULL},
	{"+Line Endings", "eol", NULL}, {"+Reopen with Encoding", "reopen", NULL}, {"-", NULL, NULL}, {"Bigger", "win.bigger", "<Primary>plus"},
	{"Smaller", "win.smaller", "<Primary>minus"}, {"Actual Size", "win.actual-size", "<Primary>0"},
	{"Git", NULL, NULL},
	{"Show Changes", "win.changes", NULL}, {"-", NULL, NULL}, {"Pull", "win.git::pull", NULL}, {"Push", "win.git::push", NULL},
	{"Run", NULL, NULL},
	{"Build", "win.task::build", "<Primary><Shift>b"}, {"Run", "win.task::run", "<Primary>r"}, {"Clean", "win.task::clean", NULL},
	{"Stop", "win.task::stop", "<Primary>period"}, {"Edit This Project’s Tasks", "win.task::edit", NULL}, {"-", NULL, NULL},
	{"Show Terminal", "win.panel", "<Primary>j"}, {"New Terminal", "win.terminal", "<Primary><Shift>j"},
};

int menu_count(void) { return G_N_ELEMENTS(menu); }

gboolean menu_nth(int i, const char **group, const char **label, const char **action, const char **key)
{
	if (!menu[i].action || strchr("+=-{}", menu[i].label[0]))
		return FALSE;
	*label = _(menu[i].label);
	*action = menu[i].action;
	*key = menu[i].key;
	*group = "";
	for (int k = i, in = 0; k >= 0; k--) {
		char c = menu[k].label[0];
		in += c == '}';
		if (c == '{' && in-- == 0) {            /* (in a submenu: that's the better name) */
			*group = _(menu[k].label + 1);
			break;
		}
		if (!menu[k].action && !strchr("+=-{}", c)) {
			*group = _(menu[k].label);
			break;
		}
	}
	return TRUE;
}

void win_run(Win *w, const char *action)
{
	g_autofree char *name = NULL;
	g_autoptr(GVariant) target = NULL;
	if (!g_action_parse_detailed_name(action, &name, &target, NULL))
		return;
	GActionGroup *g = g_str_has_prefix(name, "app.") ? G_ACTION_GROUP(app) : G_ACTION_GROUP(w->win);
	g_action_group_activate_action(g, name + 4, target);
}

static void a_prefs(GSimpleAction *a, GVariant *p, gpointer u) { (void)a; (void)p; (void)u; prefs_show(win_front() ? win_front()->win : NULL); }

static void a_new_window(GSimpleAction *a, GVariant *p, gpointer u)
{
	(void)a; (void)p; (void)u;
	Win *w = win_new(NULL);
	cmd_new(w);
}

static void a_recent(GSimpleAction *a, GVariant *p, gpointer u)
{
	(void)a; (void)u;
	g_autoptr(GFile) f = g_file_new_for_path(g_variant_get_string(p, NULL));
	app_open(f);
}

static void a_quit(GSimpleAction *a, GVariant *p, gpointer u) { (void)a; (void)p; (void)u; app_quit(); }

/* Cut, Copy, Paste, Select All from the menu bar: the editor's own, or the field's */
static void a_clip(GSimpleAction *a, GVariant *p, gpointer u)
{
	GtkWidget *f = g4_menu_focus(u);
	if (f && LATHE_IS_EDIT(f))
		edit_command(LATHE_EDIT(f), g_action_get_name(G_ACTION(a)));
	else
		g4_menu_edit(a, p, u);
}

static void recent_menu(void)
{
	GMenu *m = g4_menu_part(app, "recent");
	g_menu_remove_all(m);
	g_auto(GStrv) r = session_recent();
	for (char **p = r; p && *p; p++) {
		g_autofree char *label = path_in(NULL, *p);
		GMenuItem *it = g_menu_item_new(label, NULL);
		g_menu_item_set_action_and_target_value(it, "app.open-recent", g_variant_new_string(*p));
		g_menu_append_item(m, it);
		g_object_unref(it);
	}
}

static void part(const char *name, const char *label, const char *action, const char *target)
{
	GMenuItem *it = g_menu_item_new(label, NULL);
	g_menu_item_set_action_and_target_value(it, action, g_variant_new_string(target));
	g_menu_append_item(g4_menu_part(app, name), it);
	g_object_unref(it);
}

static void menus(void)
{
	static const GActionEntry entries[] = {
		{"preferences", a_prefs, NULL, NULL, NULL, {0}}, {"new-window", a_new_window, NULL, NULL, NULL, {0}},
		{"open-recent", a_recent, "s", NULL, NULL, {0}}, {"quit", a_quit, NULL, NULL, NULL, {0}},
		{"cut", a_clip, NULL, NULL, NULL, {0}}, {"copy", a_clip, NULL, NULL, NULL, {0}}, {"paste", a_clip, NULL, NULL, NULL, {0}},
		{"select-all", a_clip, NULL, NULL, NULL, {0}},
	};
	g_action_map_add_action_entries(G_ACTION_MAP(app), entries, G_N_ELEMENTS(entries), app);
	g4_menus_set(app, menu, G_N_ELEMENTS(menu));
	for (int i = 0; lang_nth(i); i++)
		part("lang", _(lang_nth(i)->name), "win.lang", lang_nth(i)->id);
	part("indent", _("Tabs"), "win.indent", "0");
	part("indent", _("2 Spaces"), "win.indent", "2");
	part("indent", _("4 Spaces"), "win.indent", "4");
	part("indent", _("8 Spaces"), "win.indent", "8");
	for (int i = 0; i < EOL_COUNT; i++) {
		g_autofree char *n = g_strdup_printf("%d", i);
		part("eol", eol_name((Eol)i), "win.eol", n);
	}
	for (int i = 0; i <= ENC_MAC_ROMAN; i++) {
		g_autofree char *n = g_strdup_printf("%d", i);
		part("reopen", enc_name((Enc)i), "win.reopen", n);
	}
}

/* ---- Keys ---- */

static gboolean on_key(GtkWidget *x, GdkEventKey *k, Win *w)
{
	(void)x;
	gboolean ctrl = k->state & GDK_CONTROL_MASK, cmd = k->state & (GDK_SUPER_MASK | GDK_MOD4_MASK);
	/* in the terminal, Control's keys are the shell's; Command's are ours */
	if (panel_has_focus(w) && !cmd)
		return gtk_window_propagate_key_event(w->win, k);
	if (ctrl && (k->keyval == GDK_KEY_Tab || k->keyval == GDK_KEY_ISO_Left_Tab)) {
		tab_step(w, k->state & GDK_SHIFT_MASK ? -1 : 1);
		return TRUE;
	}
	if (k->keyval == GDK_KEY_F12 || k->keyval == GDK_KEY_F8) {      /* (keys without Control: g4menu.h only shows them) */
		win_run(w, k->keyval == GDK_KEY_F12 ? "win.definition" : "win.next-problem");
		return TRUE;
	}
	if (k->keyval == GDK_KEY_Escape && gtk_widget_get_visible(w->find)) {
		View *v = win_view(w);
		if (v && gtk_widget_has_focus(GTK_WIDGET(v->e)) && edit_cursors(v->e) == 1) {
			find_hide(w);
			return TRUE;
		}
	}
	return FALSE;
}

/* ---- Closing ---- */

/* A question is up already, and comes to the front. (The menu bar is another program: its Quit and Close arrive even so,
 * and would take the question's window from under it. About isn't a question: it keeps nothing waiting.) */
static gboolean asked(void)
{
	GList *l = gtk_window_list_toplevels();
	gboolean up = FALSE;
	for (GList *p = l; p; p = p->next)
		if (GTK_IS_DIALOG(p->data) && gtk_window_get_modal(p->data) && gtk_widget_get_visible(p->data)) {
			gtk_window_present(p->data);
			up = TRUE;
		}
	g_list_free(l);
	return up;
}

/* TRUE when nothing unsaved is left in the way */
static gboolean may_close(Win *w)
{
	if (asked())
		return FALSE;
	g_autoptr(GPtrArray) dirty = g_ptr_array_new();
	for (guint i = 0; i < w->docs->len; i++) {
		Doc *d = w->docs->pdata[i];
		if (!d->diff && buf_modified(d->b))
			g_ptr_array_add(dirty, d);
	}
	if (panel_busy(w) && ask(w, _("A program is still running in this window’s terminal."), _("Closing the window ends it."), _("Cancel"), GTK_RESPONSE_CANCEL,
				 _("Close"), GTK_RESPONSE_OK, NULL) != GTK_RESPONSE_OK)
		return FALSE;
	if (!dirty->len)
		return TRUE;
	g_autofree char *what = dirty->len == 1 ? g_strdup_printf(_("Do you want to save the changes to “%s”?"), ((Doc *)dirty->pdata[0])->name) :
				g_strdup_printf(P_("Do you want to save the changes to %u file?", "Do you want to save the changes to %u files?", dirty->len), dirty->len);
	GString *names = g_string_new("");
	for (guint i = 0; dirty->len > 1 && i < MIN(dirty->len, 8); i++)
		g_string_append_printf(names, "%s\n", ((Doc *)dirty->pdata[i])->name);
	if (dirty->len > 8)
		g_string_append(names, "…\n");
	g_string_append_printf(names, "%s%s", dirty->len > 1 ? "\n" : "", _("Your changes will be lost if you don’t save them."));
	int r = ask(w, what, names->str, _("Don’t Save"), GTK_RESPONSE_REJECT, _("Cancel"), GTK_RESPONSE_CANCEL, dirty->len > 1 ? _("Save All") : _("Save"),
		    GTK_RESPONSE_ACCEPT, NULL);
	g_string_free(names, TRUE);
	if (r == GTK_RESPONSE_CANCEL)
		return FALSE;
	for (guint i = 0; i < dirty->len; i++) {
		if (r == GTK_RESPONSE_ACCEPT && !doc_save(dirty->pdata[i]))
			return FALSE;
		recovery_drop(dirty->pdata[i]);
	}
	return TRUE;
}

static void win_gone(Win *w)
{
	if (!w->closing)
		session_save(w);
	w->closing = TRUE;
	g_cancellable_cancel(w->gone);
	while (w->docs->len) {
		Doc *d = w->docs->pdata[0];
		while (d->views->len > 1)
			close_view(d->views->pdata[0], FALSE);
		if (d->views->len)
			close_view(d->views->pdata[0], FALSE);
		else
			doc_free(d);
	}
}

static gboolean on_delete(GtkWidget *x, GdkEvent *e, Win *w)
{
	(void)x; (void)e;
	/* Command-W reaches the window manager, which asks the window to close: with tabs, that's the tab */
	GdkKeymap *km = gdk_keymap_get_for_display(gtk_widget_get_display(GTK_WIDGET(w->win)));
	if (win_view(w) && (gdk_keymap_get_modifier_state(km) & (GDK_MOD4_MASK | GDK_SUPER_MASK)) &&
	    !(gdk_keymap_get_modifier_state(km) & GDK_SHIFT_MASK)) {
		close_view(win_view(w), TRUE);
		return TRUE;
	}
	if (!may_close(w))
		return TRUE;
	win_gone(w);
	return FALSE;
}

static void on_destroy(GtkWidget *x, Win *w)
{
	(void)x;
	win_gone(w);
	lsp_free(w);
	g_object_set_data(G_OBJECT(w->win), "lathe-win", NULL);
	session_open_list();
}

/* The widgets have gone too: nothing can call back now */
static void win_free(gpointer data, GObject *was)
{
	(void)was;
	Win *w = data;
	if (w->session_timer)
		g_source_remove(w->session_timer);
	if (w->focus_later)
		g_source_remove(w->focus_later);
	panel_free(w);
	search_free(w);
	git_free(w);
	tree_free(w);
	find_free(w->finding);
	if (w->files)
		g_ptr_array_unref(w->files);
	g_object_unref(w->gone);
	g_ptr_array_free(w->docs, TRUE);
	g_free(w->root);
	g_free(w);
}

void app_quit(void)
{
	GList *l = app_wins();
	for (GList *p = l; p; p = p->next)
		if (!may_close(p->data)) {
			g_list_free(l);
			return;
		}
	session_open_list();            /* (these windows come back next time) */
	for (GList *p = l; p; p = p->next)
		session_save(p->data);
	g_object_set_data(G_OBJECT(app), "lathe-quitting", app);
	for (GList *p = l; p; p = p->next) {
		win_gone(p->data);
		gtk_widget_destroy(GTK_WIDGET(((Win *)p->data)->win));
	}
	g_list_free(l);
	g_application_quit(G_APPLICATION(app));
}

/* ---- The window ---- */

static GtkWidget *status_label(GtkWidget *box, gboolean end)
{
	GtkWidget *l = gtk_label_new("");
	if (end)
		gtk_box_pack_end(GTK_BOX(box), l, FALSE, FALSE, 0);
	else
		gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 0);
	return l;
}

static void on_resize(GtkWidget *x, GdkRectangle *a, Win *w)
{
	(void)x; (void)a;
	if (!w->closing && !gtk_window_is_maximized(w->win))
		gtk_window_get_size(w->win, &prefs.width, &prefs.height);
	if (!w->closing && gtk_widget_get_visible(w->side) && gtk_widget_get_mapped(w->side))
		prefs.side = MAX(120, gtk_paned_get_position(GTK_PANED(w->across)));
}

static void on_recent_row(GtkButton *b, Win *w)
{
	(void)w;
	g_autoptr(GFile) f = g_file_new_for_path(g_object_get_data(G_OBJECT(b), "path"));
	app_open(f);
}

static GtkWidget *empty_page(Win *w)
{
	GtkWidget *ev = gtk_event_box_new(), *v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	add_class(ev, "g4-content");
	add_class(ev, "empty");
	gtk_widget_set_halign(v, GTK_ALIGN_CENTER);
	gtk_widget_set_valign(v, GTK_ALIGN_CENTER);
	GtkWidget *i = gtk_image_new_from_icon_name("g4-lathe", GTK_ICON_SIZE_DIALOG);
	gtk_image_set_pixel_size(GTK_IMAGE(i), 72);
	gtk_box_pack_start(GTK_BOX(v), i, FALSE, FALSE, 4);
	static const struct { const char *label, *action; } first[] = {{N_("Open Folder…"), "win.open-folder"}, {N_("New File"), "win.new"}};
	GtkWidget *h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	gtk_widget_set_halign(h, GTK_ALIGN_CENTER);
	for (guint k = 0; k < G_N_ELEMENTS(first); k++) {
		GtkWidget *b = gtk_button_new_with_label(_(first[k].label));
		gtk_actionable_set_action_name(GTK_ACTIONABLE(b), first[k].action);
		gtk_box_pack_start(GTK_BOX(h), b, FALSE, FALSE, 0);
	}
	gtk_box_pack_start(GTK_BOX(v), h, FALSE, FALSE, 0);
	g_auto(GStrv) r = w->root ? NULL : session_recent();
	for (int k = 0; r && r[k] && k < 6; k++) {
		g_autofree char *label = path_in(NULL, r[k]);
		GtkWidget *b = gtk_button_new_with_label(label);
		gtk_button_set_relief(GTK_BUTTON(b), GTK_RELIEF_NONE);
		add_class(b, "recent");
		g_object_set_data_full(G_OBJECT(b), "path", g_strdup(r[k]), g_free);
		g_signal_connect(b, "clicked", G_CALLBACK(on_recent_row), w);
		gtk_box_pack_start(GTK_BOX(v), b, FALSE, FALSE, 0);
	}
	gtk_container_add(GTK_CONTAINER(ev), v);
	return ev;
}

static GtkWidget *toolbar(Win *w)
{
	GtkWidget *tb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	add_class(tb, "g4-toolbar");
	GtkWidget *lights = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	gtk_widget_set_size_request(lights, FRAME_LIGHTS - 8, -1);
	gtk_box_pack_start(GTK_BOX(tb), lights, FALSE, FALSE, 0);
	w->b_side = glyph_button("sidebar-show-symbolic", _("Show or hide the sidebar (Command-B)"), "win.sidebar");
	gtk_box_pack_start(GTK_BOX(tb), w->b_side, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(tb), glyph_button("document-new-symbolic", _("New file (Command-N)"), "win.new"), FALSE, FALSE, 0);
	GtkWidget *names = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	w->title = gtk_label_new("");
	add_class(w->title, "project");
	gtk_label_set_ellipsize(GTK_LABEL(w->title), PANGO_ELLIPSIZE_END);
	gtk_box_pack_start(GTK_BOX(names), w->title, FALSE, FALSE, 0);
	w->subtitle = gtk_label_new("");
	GtkWidget *branch = gtk_button_new();
	gtk_container_add(GTK_CONTAINER(branch), w->subtitle);
	gtk_widget_set_focus_on_click(branch, FALSE);
	gtk_widget_set_valign(branch, GTK_ALIGN_CENTER);
	gtk_widget_set_tooltip_text(branch, _("This project’s git branch"));
	add_class(branch, "flat");
	add_class(branch, "branch");
	g_signal_connect_swapped(branch, "clicked", G_CALLBACK(git_branches), w);
	gtk_widget_show_all(branch);
	gtk_widget_set_no_show_all(branch, TRUE);
	gtk_box_pack_start(GTK_BOX(names), branch, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(tb), names, TRUE, TRUE, 6);
	w->b_panel = glyph_button("utilities-terminal-symbolic", _("Show or hide the terminal (Command-J)"), "win.panel");
	w->b_split = glyph_button("view-dual-symbolic", _("Two editors side by side (Command-\\)"), "win.split");
	w->b_run = glyph_button("media-playback-start-symbolic", _("Build and run (Command-R runs)"), NULL);
	g_signal_connect_swapped(w->b_run, "clicked", G_CALLBACK(panel_menu), w);
	GtkWidget *go = gtk_button_new();
	GtkWidget *gb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6), *gl = gtk_label_new(_("Go to File"));
	gtk_box_pack_start(GTK_BOX(gb), gtk_image_new_from_icon_name("edit-find-symbolic", GTK_ICON_SIZE_MENU), FALSE, FALSE, 0);
	gtk_label_set_xalign(GTK_LABEL(gl), 0);
	gtk_box_pack_start(GTK_BOX(gb), gl, TRUE, TRUE, 0);
	gtk_box_pack_end(GTK_BOX(gb), gtk_label_new("⌘P"), FALSE, FALSE, 0);
	gtk_container_add(GTK_CONTAINER(go), gb);
	gtk_widget_set_size_request(go, 190, -1);
	gtk_widget_set_valign(go, GTK_ALIGN_CENTER);
	gtk_widget_set_focus_on_click(go, FALSE);
	add_class(go, "go");
	gtk_actionable_set_action_name(GTK_ACTIONABLE(go), "win.go");
	gtk_box_pack_end(GTK_BOX(tb), go, FALSE, FALSE, 0);
	gtk_box_pack_end(GTK_BOX(tb), w->b_split, FALSE, FALSE, 0);
	gtk_box_pack_end(GTK_BOX(tb), w->b_panel, FALSE, FALSE, 0);
	gtk_box_pack_end(GTK_BOX(tb), w->b_run, FALSE, FALSE, 0);
	return tb;
}

static gboolean on_first_draw(GtkWidget *x, cairo_t *cr, gpointer u)
{
	(void)cr;
	g_signal_handlers_disconnect_by_func(x, on_first_draw, u);
	if (g_getenv("G4_LATHE_TIMING"))
		g_printerr("g4-lathe: first window drawn %d ms after starting\n", (int)((g_get_monotonic_time() - app_started) / 1000));
	return FALSE;
}

Win *win_new(const char *root)
{
	Win *w = g_new0(Win, 1);
	GtkWidget *win = gtk_application_window_new(app);
	w->win = GTK_WINDOW(win);
	w->root = root ? g_canonicalize_filename(root, NULL) : NULL;
	w->docs = g_ptr_array_new();
	w->gone = g_cancellable_new();
	g_object_set_data(G_OBJECT(win), "lathe-win", w);
	g_object_weak_ref(G_OBJECT(win), win_free, w);
	add_class(win, "g4lathe");
	gtk_application_window_set_show_menubar(GTK_APPLICATION_WINDOW(win), FALSE);   /* (the menu bar at the top has them) */
	gtk_window_set_default_size(w->win, prefs.width, prefs.height);

	for (guint i = 0; i < G_N_ELEMENTS(plain_actions); i++) {
		GSimpleAction *a = g_simple_action_new(plain_actions[i], NULL);
		g_signal_connect(a, "activate", G_CALLBACK(act), w);
		g_action_map_add_action(G_ACTION_MAP(win), G_ACTION(a));
		g_object_unref(a);
	}
	for (guint i = 0; i < G_N_ELEMENTS(string_actions); i++) {
		GSimpleAction *a = g_simple_action_new(string_actions[i], G_VARIANT_TYPE_STRING);
		g_signal_connect(a, "activate", G_CALLBACK(act), w);
		g_action_map_add_action(G_ACTION_MAP(win), G_ACTION(a));
		g_object_unref(a);
	}
	const GActionEntry toggles[] = {{"sidebar", NULL, NULL, w->root ? "true" : "false", st_side, {0}}, {"panel", NULL, NULL, "false", st_panel, {0}},
		{"wrap", NULL, NULL, edit_look.wrap ? "true" : "false", st_wrap, {0}}};
	g_action_map_add_action_entries(G_ACTION_MAP(win), toggles, G_N_ELEMENTS(toggles), w);

	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0), *tb = toolbar(w);
	gtk_box_pack_start(GTK_BOX(box), tb, FALSE, FALSE, 0);

	/* The sidebar: files, search, changes */
	w->side = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	add_class(w->side, "g4-sidebar");
	GtkWidget *seg = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	add_class(seg, "linked");
	add_class(seg, "g4-segmented");
	add_class(seg, "side-tabs");
	gtk_box_set_homogeneous(GTK_BOX(seg), TRUE);
	static const char *const tabs[] = {N_("Files"), N_("Search"), N_("Changes")}, *const names[] = {"files", "search", "changes"};
	w->side_stack = gtk_stack_new();
	for (int i = 0; i < 3; i++) {
		w->side_tab[i] = gtk_toggle_button_new_with_label(_(tabs[i]));
		gtk_widget_set_focus_on_click(w->side_tab[i], FALSE);
		gtk_box_pack_start(GTK_BOX(seg), w->side_tab[i], TRUE, TRUE, 0);
		gtk_stack_add_named(GTK_STACK(w->side_stack), i == 0 ? tree_new(w) : i == 1 ? search_new(w) : git_new(w), names[i]);
	}
	gtk_box_pack_start(GTK_BOX(w->side), seg, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(w->side), w->side_stack, TRUE, TRUE, 0);

	/* The editors */
	GtkWidget *mid = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	gtk_box_pack_start(GTK_BOX(mid), w->find = find_bar(w), FALSE, FALSE, 0);
	w->info = gtk_info_bar_new_with_buttons(_("_Reload"), 1, _("_Keep Mine"), 2, NULL);
	w->info_label = gtk_label_new("");
	gtk_label_set_xalign(GTK_LABEL(w->info_label), 0);
	gtk_container_add(GTK_CONTAINER(gtk_info_bar_get_content_area(GTK_INFO_BAR(w->info))), w->info_label);
	g_signal_connect(w->info, "response", G_CALLBACK(on_info), w);
	gtk_widget_show_all(w->info);
	gtk_widget_set_no_show_all(w->info, TRUE);
	gtk_widget_hide(w->info);
	gtk_box_pack_start(GTK_BOX(mid), w->info, FALSE, FALSE, 0);
	w->halves = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
	for (int i = 0; i < 2; i++) {
		w->nb[i] = gtk_notebook_new();
		GtkNotebook *nb = GTK_NOTEBOOK(w->nb[i]);
		gtk_notebook_set_scrollable(nb, TRUE);
		gtk_notebook_set_show_border(nb, FALSE);
		g_autofree char *group = g_strdup_printf("lathe-%p", (void *)w);
		gtk_notebook_set_group_name(nb, group);
		g_signal_connect(nb, "switch-page", G_CALLBACK(on_switch), w);
		g_signal_connect(nb, "page-removed", G_CALLBACK(on_page_gone), w);
		g_signal_connect(nb, "page-added", G_CALLBACK(on_page_come), w);
		if (i)
			gtk_paned_pack2(GTK_PANED(w->halves), w->nb[i], TRUE, FALSE);
		else
			gtk_paned_pack1(GTK_PANED(w->halves), w->nb[i], TRUE, FALSE);
	}
	w->stack = gtk_stack_new();
	gtk_stack_set_homogeneous(GTK_STACK(w->stack), FALSE);
	gtk_stack_add_named(GTK_STACK(w->stack), w->halves, "editors");
	gtk_stack_add_named(GTK_STACK(w->stack), empty_page(w), "empty");
	gtk_box_pack_start(GTK_BOX(mid), w->stack, TRUE, TRUE, 0);

	w->down = gtk_paned_new(GTK_ORIENTATION_VERTICAL);
	gtk_paned_pack1(GTK_PANED(w->down), mid, TRUE, FALSE);
	gtk_paned_pack2(GTK_PANED(w->down), panel_new(w), FALSE, FALSE);
	w->across = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
	gtk_paned_pack1(GTK_PANED(w->across), w->side, FALSE, FALSE);
	gtk_paned_pack2(GTK_PANED(w->across), w->down, TRUE, FALSE);
	gtk_paned_set_position(GTK_PANED(w->across), prefs.side);
	gtk_box_pack_start(GTK_BOX(box), w->across, TRUE, TRUE, 0);

	w->status = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);
	add_class(w->status, "status");
	add_class(w->status, "g4-bottombar");
	w->s_place = status_label(w->status, FALSE);
	w->s_problems = status_label(w->status, FALSE);
	gtk_label_set_ellipsize(GTK_LABEL(w->s_problems), PANGO_ELLIPSIZE_END);
	gtk_box_set_child_packing(GTK_BOX(w->status), w->s_problems, TRUE, TRUE, 0, GTK_PACK_START);
	gtk_label_set_xalign(GTK_LABEL(w->s_problems), 0);
	w->s_enc = status_label(w->status, TRUE);
	w->s_indent = status_label(w->status, TRUE);
	w->s_lang = status_label(w->status, TRUE);
	gtk_box_pack_end(GTK_BOX(box), w->status, FALSE, FALSE, 0);
	gtk_container_add(GTK_CONTAINER(win), box);

	g_signal_connect(win, "key-press-event", G_CALLBACK(on_key), w);
	g_signal_connect(win, "delete-event", G_CALLBACK(on_delete), w);
	g_signal_connect(win, "destroy", G_CALLBACK(on_destroy), w);
	g_signal_connect(win, "notify::is-active", G_CALLBACK(on_active), w);
	g_signal_connect(win, "size-allocate", G_CALLBACK(on_resize), w);
	static gboolean drawn;
	if (!drawn)
		g_signal_connect(win, "draw", G_CALLBACK(on_first_draw), NULL);
	drawn = TRUE;

	g4_glass_attach(w->win, w->side);
	g4_frame_integrate(w->win, tb, FRAME_ROW);
	gtk_widget_show_all(box);
	for (int i = 0; i < 3; i++)
		g_signal_connect(w->side_tab[i], "toggled", G_CALLBACK(on_side_tab), w);
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w->side_tab[0]), TRUE);
	gtk_widget_set_visible(w->side, w->root != NULL);
	if (!w->root)
		g_simple_action_set_state(G_SIMPLE_ACTION(g_action_map_lookup_action(G_ACTION_MAP(win), "sidebar")), g_variant_new_boolean(FALSE));
	panel_show(w, FALSE);
	sides_shown(w);
	win_status(w);
	gtk_window_present(w->win);
	if (w->root) {
		session_note_recent(w->root);
		recent_menu();
		git_look(w);
	}
	session_open_list();
	return w;
}

/* A folder: its project's window. A file: the window whose project it's in, or the front one. */
void app_open(GFile *f)
{
	g_autofree char *path = g_file_get_path(f);
	Win *front = win_front();
	if (!path) {
		g_autofree char *uri = g_file_get_uri(f);
		tell(front, _("Lathe opens files on this computer only."), uri);
		return;
	}
	gboolean dir = g_file_test(path, G_FILE_TEST_IS_DIR);
	GList *l = app_wins();
	Win *in = NULL;
	for (GList *p = l; p; p = p->next) {
		Win *w = p->data;
		if (w->root && (dir ? !strcmp(w->root, path) : g_str_has_prefix(path, w->root) && path[strlen(w->root)] == '/'))
			in = in ? in : w;
	}
	g_list_free(l);
	if (dir) {
		if (in) {
			gtk_window_present(in->win);
			return;
		}
		/* an empty window becomes the project's */
		gboolean spare = front && !front->root && (!front->docs->len || (front->docs->len == 1 && !((Doc *)front->docs->pdata[0])->path &&
								!buf_modified(((Doc *)front->docs->pdata[0])->b)));
		Win *w = win_new(path);
		if (spare) {
			win_gone(front);
			gtk_widget_destroy(GTK_WIDGET(front->win));
		}
		session_restore(w);
		return;
	}
	if (!in)
		in = front ? front : win_new(NULL);
	win_open(in, path, -1, 0, -1);
	gtk_window_present(in->win);
}

/* ---- Starting ---- */

static const char base_css[] =
	".g4lathe .project { font-weight: 600; }\n"
	".g4lathe .branch label { color: @g4_text_secondary; font-size: 9pt; }\n"
	".g4lathe button.go { padding: 0 8px; background-color: @g4_search; }\n"
	".g4lathe button.go label, .g4lathe button.go image { color: @g4_text_secondary; font-size: 9pt; }\n"
	".g4lathe .side-tabs { margin: 8px 10px 8px; }\n"
	".g4lathe .side-tabs button { padding: 0 2px; min-height: 20px; }\n"
	".g4lathe .side-tabs button label { font-size: 9pt; }\n"
	".g4lathe .g4-sidebar treeview.view { padding: 1px 0; }\n"
	".g4lathe .side-note { color: @g4_text_secondary; font-size: 9pt; padding: 8px 12px; }\n"
	".g4lathe .side-form { padding: 0 10px 8px; }\n"
	".g4lathe .status { padding: 2px 12px 3px; }\n"
	".g4lathe .status label { font-size: 8.25pt; color: @g4_text_secondary; }\n"
	".g4lathe .find-bar { padding: 5px 8px; background-color: @g4_window; border-bottom: 1px solid @g4_toolbar_line; }\n"
	".g4lathe .find-bar entry.error { color: @g4_destructive; }\n"
	".g4lathe .find-count { color: @g4_text_secondary; font-size: 9pt; }\n"
	".g4lathe .empty button.recent label { color: @g4_link; }\n"
	/* Tabs, as Files' and Terminal's */
	".g4lathe notebook > header.top { padding: 0; background-color: mix(@g4_toolbar, @g4_text, 0.07); background-image: none;"
	" border: none; border-bottom: 1px solid @g4_toolbar_line; box-shadow: none; }\n"
	".g4lathe notebook > header > tabs { margin: 0; }\n"
	".g4lathe notebook > header > tabs > tab { margin: 0; padding: 1px 4px; min-height: 22px; border: none;"
	" border-radius: 0; border-left: 1px solid @g4_toolbar_line; background-color: transparent; background-image: none;"
	" color: @g4_text_secondary; box-shadow: none; outline: none; }\n"
	".g4lathe notebook > header > tabs > tab:first-child { border-left: none; }\n"
	".g4lathe notebook > header > tabs > tab:hover { background-color: mix(@g4_toolbar, @g4_text, 0.11); }\n"
	".g4lathe notebook > header > tabs > tab:checked { background-color: @g4_content; color: @g4_text; }\n"
	".g4lathe notebook > header > tabs > tab label { font-weight: normal; font-size: 9pt; }\n"
	".g4lathe notebook > header > tabs > arrow { margin: 0; padding: 0; min-width: 16px; }\n"
	".g4lathe .g4-sidebar treeview.view check { border: 1px solid @g4_border; background-color: @g4_control; border-radius: 3px; min-width: 13px; min-height: 13px; }\n"
	".g4lathe .g4-sidebar treeview.view check:checked { background-color: @g4_accent; border-color: @g4_accent; color: @g4_on_accent; }\n"
	".g4lathe tab .tab-dot { font-size: 6.75pt; color: @g4_text_secondary; }\n"
	".g4lathe tab button.tab-close { opacity: 0; min-width: 16px; min-height: 16px; padding: 0; margin: 0;"
	" border-radius: 8px; border: none; background: none; box-shadow: none; color: @g4_text_secondary; }\n"
	".g4lathe tab:hover button.tab-close { opacity: 1; }\n"
	".g4lathe tab button.tab-close:hover { background-color: @g4_hover; color: @g4_text; }\n"
	/* The palette and the completions */
	".g4lathe .palette { background-color: @g4_menu; border: 1px solid @g4_menu_border; border-radius: 8px; padding: 8px; }\n"
	".g4lathe .palette treeview.view { background-color: transparent; }\n"
	".g4lathe .palette treeview.view:selected { background-color: @g4_accent; color: @g4_on_accent; border-radius: 4px; }\n"
	".lathe-complete, .lathe-complete-list { background-color: @g4_menu; }\n"
	".lathe-complete-list { border: 1px solid @g4_menu_border; }\n"
	".lathe-complete treeview.view { background-color: @g4_menu; }\n"
	".lathe-complete treeview.view:selected { background-color: @g4_accent; color: @g4_on_accent; }\n"
	/* The terminal's panel */
	".g4lathe .panel-bar { padding: 2px 8px; background-color: @g4_window; border-top: 1px solid @g4_toolbar_line; border-bottom: 1px solid @g4_toolbar_line; }\n"
	".g4lathe .panel-bar label { font-size: 9pt; }\n"
	".g4lathe .panel-bar button { min-height: 18px; padding: 0 7px; }\n"
	".g4lathe vte-terminal { padding: 2px 3px 2px 5px; }\n"
	".g4lathe .commit textview, .g4lathe .commit text { background-color: @g4_content; color: @g4_text; }\n"
	".g4lathe .commit { border: 1px solid @g4_border; border-radius: 4px; }\n";

/* The G4 theme's colour names (g4_text, g4_accent...), for when another GTK theme is in use (as the other apps) */
static void g4_colour_fallback(void)
{
	for (const char *const *d = g_get_system_data_dirs(); *d; d++) {
		g_autofree char *f = g_build_filename(*d, "themes", "G4", "gtk-3.0", "colors-light.css", NULL);
		if (!g_file_test(f, G_FILE_TEST_EXISTS))
			continue;
		GtkCssProvider *p = gtk_css_provider_new();
		if (gtk_css_provider_load_from_path(p, f, NULL))
			gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(p), GTK_STYLE_PROVIDER_PRIORITY_FALLBACK);
		g_object_unref(p);
		return;
	}
}

void app_startup(void)
{
	prefs_load();
	gdk_set_program_class(APP_NAME);
	gtk_window_set_default_icon_name("g4-lathe");
	menus();
	recent_menu();
	g4_colour_fallback();
	GtkCssProvider *css = gtk_css_provider_new();
	g_autoptr(GError) e = NULL;
	if (!gtk_css_provider_load_from_data(css, base_css, -1, &e))
		g_printerr("g4-lathe: %s\n", e->message);
	gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
	g_object_unref(css);
}
