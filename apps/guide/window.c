/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Guide's window: the topics at the left, or what was found while something is looked for; the page at the right;
 * back and forward, the words' size and the search over both. */
#include "guide.h"

#include <string.h>
#include "g4tr.h"
#define G4MENU_OWN_KEYS         /* (on_key reads them: Command or Control) */
#include "g4menu.h"
#include "g4glass.h"
#include "g4frame.h"

#define FRAME_ROW 38            /* the toolbar's row, which the window's lights share (g4frame.h) */
#define FRAME_LIGHTS 76

typedef struct { int topic, place; } Step;

static struct {
	GtkWidget *win, *back, *fwd, *search, *stack, *topics, *found, *none, *none_words, *view;
	Book *book;
	GArray *history;        /* of Step */
	int at;                 /* the one showing (-1: none yet) */
	double size;
	gboolean quiet;         /* (a list being filled or chosen in here) */
} w = {.at = -1};

static void add_class(GtkWidget *x, const char *c) { gtk_style_context_add_class(gtk_widget_get_style_context(x), c); }

static void named(GtkWidget *x, const char *name)
{
	AtkObject *a = gtk_widget_get_accessible(x);
	if (a)
		atk_object_set_name(a, name);
}

/* ---- What's kept: the words' size, and the window's ---- */

static char *conf(void) { return g_build_filename(g_get_user_config_dir(), "g4linux", "guide.ini", NULL); }

static void settings_save(void)
{
	g_autoptr(GKeyFile) k = g_key_file_new();
	g_autofree char *f = conf(), *dir = g_path_get_dirname(f);
	int x = 0, y = 0;
	g_key_file_set_integer(k, "Guide", "TextSize", (int)w.size);
	if (w.win && !gtk_window_is_maximized(GTK_WINDOW(w.win))) {
		gtk_window_get_size(GTK_WINDOW(w.win), &x, &y);
		g_key_file_set_integer(k, "Guide", "Width", x);
		g_key_file_set_integer(k, "Guide", "Height", y);
	}
	g_mkdir_with_parents(dir, 0700);
	g_key_file_save_to_file(k, f, NULL);
}

static void settings_load(int *width, int *height)
{
	g_autoptr(GKeyFile) k = g_key_file_new();
	g_autofree char *f = conf();
	g_key_file_load_from_file(k, f, G_KEY_FILE_NONE, NULL);
	int s = g_key_file_get_integer(k, "Guide", "TextSize", NULL), x = g_key_file_get_integer(k, "Guide", "Width", NULL),
	    y = g_key_file_get_integer(k, "Guide", "Height", NULL);
	w.size = s ? CLAMP(s, SIZE_LEAST, SIZE_MOST) : SIZE_NORMAL;
	*width = x ? CLAMP(x, 520, 4000) : 860;
	*height = y ? CLAMP(y, 320, 4000) : 640;
}

/* ---- Pages ---- */

static void buttons(void)
{
	gboolean back = w.at > 0, fwd = w.at + 1 < (int)w.history->len;
	gtk_widget_set_sensitive(w.back, back);
	gtk_widget_set_sensitive(w.fwd, fwd);
	GAction *a;
	if ((a = g_action_map_lookup_action(G_ACTION_MAP(w.win), "back")))
		g_simple_action_set_enabled(G_SIMPLE_ACTION(a), back);
	if ((a = g_action_map_lookup_action(G_ACTION_MAP(w.win), "forward")))
		g_simple_action_set_enabled(G_SIMPLE_ACTION(a), fwd);
}

static int showing(void) { return w.at >= 0 ? g_array_index(w.history, Step, w.at).topic : -1; }

static void choose_topic(int topic)
{
	w.quiet = TRUE;
	GList *rows = gtk_container_get_children(GTK_CONTAINER(w.topics));
	for (GList *l = rows; l; l = l->next)
		if (GPOINTER_TO_INT(g_object_get_data(l->data, "topic")) == topic) {
			gtk_list_box_select_row(GTK_LIST_BOX(w.topics), l->data);
			GtkAdjustment *a = gtk_list_box_get_adjustment(GTK_LIST_BOX(w.topics));
			GtkAllocation r;
			gtk_widget_get_allocation(l->data, &r);
			if (a && r.height > 1)
				gtk_adjustment_clamp_page(a, r.y, r.y + r.height);
		}
	g_list_free(rows);
	w.quiet = FALSE;
}

static const char *looked_for(void) { return gtk_entry_get_text(GTK_ENTRY(w.search)); }

static void draw_page(int topic)
{
	Page *p = book_page(w.book, topic, NULL);
	Topic *t = w.book->topics->pdata[topic];
	if (p)
		view_show(w.view, p, w.book, w.size, looked_for());
	else
		view_message(w.view, t->title, _("This page isn\xe2\x80\x99t on this Mac."), w.size);
	gtk_window_set_title(GTK_WINDOW(w.win), t->title);
	choose_topic(topic);
	buttons();
}

static void keep_place(void)
{
	if (w.at >= 0)
		g_array_index(w.history, Step, w.at).place = view_place(w.view);
}

static void go(int topic, int block)
{
	keep_place();
	if (topic != showing() || block != 0) {
		if (topic != showing() || w.at < 0) {
			g_array_set_size(w.history, (guint)(w.at + 1));
			if (w.history->len >= 200) {
				g_array_remove_index(w.history, 0);
				w.at--;
			}
			Step s = {topic, 0};
			g_array_append_val(w.history, s);
			w.at++;
		}
		draw_page(topic);
	}
	view_go(w.view, MAX(block, 0));
}

static void go_history(int by)
{
	if (w.at + by < 0 || w.at + by >= (int)w.history->len)
		return;
	keep_place();
	w.at += by;
	Step s = g_array_index(w.history, Step, w.at);
	draw_page(s.topic);
	view_go_place(w.view, s.place);
}

static void run(const char *program, const char *arg)
{
	const char *argv[] = {program, arg, NULL};
	g_autoptr(GError) e = NULL;
	if (!g_spawn_async(NULL, (char **)argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, &e))
		g_printerr("g4-guide: %s\n", e->message);
}

/* A link in a page (page.h says which there are), or a page named by who opened the guide. */
static void follow(const char *link)
{
	if (!link_ok(link))
		return;
	if (g_str_has_prefix(link, "https://"))
		gtk_show_uri_on_window(GTK_WINDOW(w.win), link, gtk_get_current_event_time(), NULL);
	else if (g_str_has_prefix(link, "settings:"))
		run("g4-settings", link + 9);
	else {
		const char *hash = strchr(link, '#');
		g_autofree char *id = hash ? g_strndup(link, (gsize)(hash - link)) : g_strdup(link);
		int topic = *id ? book_find(w.book, id) : showing();
		Page *p = topic >= 0 ? book_page(w.book, topic, NULL) : NULL;
		if (topic >= 0)
			go(topic, p && hash ? page_heading(p, hash + 1) : 0);
	}
}

static void resize(double to)
{
	to = CLAMP(to, SIZE_LEAST, SIZE_MOST);
	if (to == w.size || showing() < 0)
		return;
	/* (the same words at the top, in the new size) */
	int place = view_place(w.view);
	w.size = to;
	draw_page(showing());
	view_go_place(w.view, place);
	settings_save();
}

/* ---- The topics ---- */

static GtkWidget *label(const char *text, const char *class)
{
	GtkWidget *l = gtk_label_new(text);
	gtk_label_set_xalign(GTK_LABEL(l), 0);
	gtk_label_set_ellipsize(GTK_LABEL(l), PANGO_ELLIPSIZE_END);
	if (class)
		add_class(l, class);
	return l;
}

static void section(GtkListBoxRow *row, GtkListBoxRow *before, gpointer u)
{
	(void)u;
	const char *s = g_object_get_data(G_OBJECT(row), "section"), *b = before ? g_object_get_data(G_OBJECT(before), "section") : NULL;
	if (!s || !g_strcmp0(s, b)) {
		gtk_list_box_row_set_header(row, NULL);
		return;
	}
	if (gtk_list_box_row_get_header(row))
		return;
	GtkWidget *l = label(s, "g4-sidebar-heading");
	gtk_widget_show(l);
	gtk_list_box_row_set_header(row, l);
}

static void fill_topics(void)
{
	for (guint i = 0; i < w.book->topics->len; i++) {
		Topic *t = w.book->topics->pdata[i];
		GtkWidget *row = gtk_list_box_row_new();
		gtk_container_add(GTK_CONTAINER(row), label(t->title, NULL));
		g_object_set_data(G_OBJECT(row), "topic", GINT_TO_POINTER((int)i));
		g_object_set_data(G_OBJECT(row), "section", t->section);        /* (the book's, kept as long as the window) */
		gtk_container_add(GTK_CONTAINER(w.topics), row);
	}
	gtk_widget_show_all(w.topics);
}

static void on_topic(GtkListBox *l, GtkListBoxRow *row, gpointer u)
{
	(void)l; (void)u;
	if (row && !w.quiet)
		go(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(row), "topic")), 0);
}

/* ---- What's found ---- */

static void on_found(GtkListBox *l, GtkListBoxRow *row, gpointer u)
{
	(void)l; (void)u;
	if (!row || w.quiet)
		return;
	int topic = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(row), "topic")), block = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(row), "block"));
	if (topic == showing())
		draw_page(topic);               /* (its marks: other words, perhaps, than when it was opened) */
	go(topic, block);
}

static void remove_row(GtkWidget *x, gpointer u) { (void)u; gtk_widget_destroy(x); }

static void on_search(GtkEditable *e, gpointer u)
{
	(void)e; (void)u;
	const char *q = looked_for();
	if (!*q || strspn(q, " ") == strlen(q)) {
		gboolean was = strcmp(gtk_stack_get_visible_child_name(GTK_STACK(w.stack)), "topics") != 0;
		gtk_stack_set_visible_child_name(GTK_STACK(w.stack), "topics");
		if (was && showing() >= 0) {    /* (the marks go) */
			int place = view_place(w.view);
			draw_page(showing());
			view_go_place(w.view, place);
		}
		return;
	}
	w.quiet = TRUE;
	gtk_container_foreach(GTK_CONTAINER(w.found), remove_row, NULL);
	GPtrArray *all = book_search(w.book, q);
	for (guint i = 0; i < all->len; i++) {
		Found *f = all->pdata[i];
		Topic *t = w.book->topics->pdata[f->topic];
		GtkWidget *row = gtk_list_box_row_new(), *b = gtk_box_new(GTK_ORIENTATION_VERTICAL, 1);
		g_autofree char *title = f->heading ? g_strdup_printf("%s \xe2\x80\xba %s", t->title, f->heading) : g_strdup(t->title);   /* no-tr */
		gtk_box_pack_start(GTK_BOX(b), label(title, "found-title"), FALSE, FALSE, 0);
		GtkWidget *x = label(f->words, "found-words");
		gtk_label_set_line_wrap(GTK_LABEL(x), TRUE);
		gtk_label_set_line_wrap_mode(GTK_LABEL(x), PANGO_WRAP_WORD_CHAR);
		gtk_label_set_lines(GTK_LABEL(x), 2);
		gtk_label_set_width_chars(GTK_LABEL(x), 10);
		gtk_label_set_max_width_chars(GTK_LABEL(x), 10);
		gtk_box_pack_start(GTK_BOX(b), x, FALSE, FALSE, 0);
		gtk_container_add(GTK_CONTAINER(row), b);
		g_object_set_data(G_OBJECT(row), "topic", GINT_TO_POINTER(f->topic));
		g_object_set_data(G_OBJECT(row), "block", GINT_TO_POINTER(f->block));
		gtk_container_add(GTK_CONTAINER(w.found), row);
	}
	gtk_widget_show_all(w.found);
	if (!all->len) {
		g_autofree char *s = g_strdup_printf(_("Nothing in the guide about \xe2\x80\x9c%s\xe2\x80\x9d."), q);
		gtk_label_set_text(GTK_LABEL(w.none_words), s);
	}
	gtk_stack_set_visible_child_name(GTK_STACK(w.stack), all->len ? "found" : "none");
	g_ptr_array_unref(all);
	w.quiet = FALSE;
}

static void search_set(const char *s)
{
	gtk_entry_set_text(GTK_ENTRY(w.search), s);
	gtk_editable_set_position(GTK_EDITABLE(w.search), -1);
}

/* Return in the field: the first page found, or the one chosen; Down and Up choose. */
static void pick(int by)
{
	if (strcmp(gtk_stack_get_visible_child_name(GTK_STACK(w.stack)), "found"))
		return;
	GtkListBoxRow *now = gtk_list_box_get_selected_row(GTK_LIST_BOX(w.found)),
		      *to = gtk_list_box_get_row_at_index(GTK_LIST_BOX(w.found), now ? MAX(0, gtk_list_box_row_get_index(now) + by) : 0);
	if (!to)
		return;
	if (to == now)
		on_found(NULL, to, NULL);
	else
		gtk_list_box_select_row(GTK_LIST_BOX(w.found), to);
	GtkAdjustment *a = gtk_list_box_get_adjustment(GTK_LIST_BOX(w.found));
	GtkAllocation r;
	gtk_widget_get_allocation(GTK_WIDGET(to), &r);
	if (a)
		gtk_adjustment_clamp_page(a, r.y, r.y + r.height);
}

static void on_search_return(GtkEntry *e, gpointer u) { (void)e; (void)u; pick(0); }

static gboolean on_search_key(GtkWidget *e, GdkEventKey *ev, gpointer u)
{
	(void)e; (void)u;
	if (ev->keyval != GDK_KEY_Down && ev->keyval != GDK_KEY_Up)
		return FALSE;
	pick(ev->keyval == GDK_KEY_Down ? 1 : -1);
	return TRUE;
}

static void on_search_stop(GtkSearchEntry *e, gpointer u)
{
	(void)e; (void)u;
	search_set("");
	gtk_widget_grab_focus(w.view);
}

/* ---- The menus and keys ---- */

#define ACTION(name, does) static void name(GSimpleAction *a, GVariant *v, gpointer u) { (void)a; (void)v; (void)u; does; }
ACTION(a_close, gtk_window_close(GTK_WINDOW(w.win)))
ACTION(a_find, gtk_widget_grab_focus(w.search))
ACTION(a_back, go_history(-1))
ACTION(a_forward, go_history(1))
ACTION(a_bigger, resize(w.size + 1))
ACTION(a_smaller, resize(w.size - 1))
ACTION(a_normal, resize(SIZE_NORMAL))
ACTION(a_first, go(0, 0))

static const GActionEntry actions[] = {
	{"close", a_close, NULL, NULL, NULL, {0}}, {"find", a_find, NULL, NULL, NULL, {0}}, {"back", a_back, NULL, NULL, NULL, {0}},
	{"forward", a_forward, NULL, NULL, NULL, {0}}, {"bigger", a_bigger, NULL, NULL, NULL, {0}},
	{"smaller", a_smaller, NULL, NULL, NULL, {0}}, {"normal", a_normal, NULL, NULL, NULL, {0}}, {"first", a_first, NULL, NULL, NULL, {0}},
};

static const G4Menu menu[] = {
	{"Guide", NULL, NULL},
	{"Hide Guide", "app.hide", "<Primary>h"}, {"-", NULL, NULL}, {"Quit Guide", "app.quit", "<Primary>q"},
	{"File", NULL, NULL},
	{"Close", "win.close", "<Primary>w"},
	{"Edit", NULL, NULL},
	{"Copy", "app.copy", "<Primary>c"}, {"Select All", "app.select-all", "<Primary>a"},
	{"-", NULL, NULL}, {"Find", "win.find", "<Primary>f"},
	{"View", NULL, NULL},
	{"Bigger Text", "win.bigger", "<Primary>plus"}, {"Smaller Text", "win.smaller", "<Primary>minus"}, {"Normal Text", "win.normal", "<Primary>0"},
	{"Go", NULL, NULL},
	{"Back", "win.back", "<Primary>bracketleft"}, {"Forward", "win.forward", "<Primary>bracketright"},
	{"-", NULL, NULL}, {"First Page", "win.first", "<Primary><Shift>h"},
};

static gboolean on_key(GtkWidget *win, GdkEventKey *e, gpointer u)
{
	(void)win; (void)u;
	if (!(e->state & (GDK_CONTROL_MASK | GDK_MOD4_MASK | GDK_SUPER_MASK)) || (e->state & GDK_MOD1_MASK))
		return FALSE;
	switch (gdk_keyval_to_lower(e->keyval)) {
	case GDK_KEY_f: gtk_widget_grab_focus(w.search); return TRUE;
	case GDK_KEY_bracketleft: go_history(-1); return TRUE;
	case GDK_KEY_bracketright: go_history(1); return TRUE;
	case GDK_KEY_plus: case GDK_KEY_equal: case GDK_KEY_KP_Add: resize(w.size + 1); return TRUE;
	case GDK_KEY_minus: case GDK_KEY_KP_Subtract: resize(w.size - 1); return TRUE;
	case GDK_KEY_0: case GDK_KEY_KP_0: resize(SIZE_NORMAL); return TRUE;
	case GDK_KEY_w: gtk_window_close(GTK_WINDOW(w.win)); return TRUE;
	case GDK_KEY_q: g_action_group_activate_action(G_ACTION_GROUP(app), "quit", NULL); return TRUE;
	case GDK_KEY_h:
		if (e->state & GDK_SHIFT_MASK) {
			go(0, 0);
			return TRUE;
		}
	}
	return FALSE;
}

/* ---- The window ---- */

static gboolean on_delete(GtkWidget *win, GdkEvent *e, gpointer u)
{
	(void)win; (void)e; (void)u;
	settings_save();
	return FALSE;
}

static void on_destroy(GtkWidget *win, gpointer u)
{
	(void)win; (void)u;
	book_free(w.book);
	g_array_unref(w.history);
	memset(&w, 0, sizeof w);
	w.at = -1;
}

static gboolean on_first_draw(GtkWidget *x, cairo_t *cr, gpointer u)
{
	(void)cr; (void)u;
	g_printerr("g4-guide: first page drawn: %.0f ms\n", (double)(g_get_monotonic_time() - app_started) / 1000);
	g_signal_handlers_disconnect_by_func(x, on_first_draw, u);
	return FALSE;
}

static GtkWidget *button(const char *icon, const char *text, const char *name, GCallback does)
{
	GtkWidget *b = icon ? gtk_button_new_from_icon_name(icon, GTK_ICON_SIZE_MENU) : gtk_button_new_with_label(text);
	gtk_widget_set_tooltip_text(b, name);
	named(b, name);
	gtk_widget_set_focus_on_click(b, FALSE);
	g_signal_connect(b, "clicked", does, NULL);
	return b;
}

static void on_back(void) { go_history(-1); }
static void on_forward(void) { go_history(1); }
static void on_smaller(void) { resize(w.size - 1); }
static void on_bigger(void) { resize(w.size + 1); }

static GtkWidget *pair(GtkWidget *a, GtkWidget *b)
{
	GtkWidget *x = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	add_class(x, "linked");
	gtk_widget_set_valign(x, GTK_ALIGN_CENTER);
	gtk_box_pack_start(GTK_BOX(x), a, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(x), b, FALSE, FALSE, 0);
	return x;
}

static GtkWidget *scrolled(GtkWidget *x)
{
	GtkWidget *s = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(s), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_container_add(GTK_CONTAINER(s), x);
	return s;
}

static void on_help_link(void)
{
	search_set("");
	follow("getting-help");
}

static const char css[] =
	".g4-guide .size-small { font-size: 9pt; } .g4-guide .size-big { font-size: 12pt; }"
	".g4-guide .found-list row { padding: 6px 10px 6px 14px; }"
	".g4-guide .found-title { font-weight: 600; }"
	".g4-guide .found-list .found-words { font-size: 8.5pt; color: @g4_text_secondary; }"
	".g4-guide .nothing { padding: 26px 16px; color: @g4_text_secondary; }"
	".g4-guide .page, .g4-guide .page textview, .g4-guide .page text { background-color: @g4_content; color: @g4_text; }"
	".g4-guide .page text selection { background-color: @g4_highlight; color: @g4_text; }";

/* The G4 theme's colour names, for when another GTK theme is in use (at the lowest priority) */
static void colour_fallback(void)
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

static void once(void)
{
	static gboolean done;
	if (done)
		return;
	done = TRUE;
	/* (GTK would slide to each new place in a page, over a fifth of a second: a page opens where it's to be) */
	g_object_set(gtk_settings_get_default(), "gtk-enable-animations", FALSE, NULL);
	colour_fallback();
	GtkCssProvider *p = gtk_css_provider_new();
	gtk_css_provider_load_from_data(p, css, -1, NULL);
	gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(p), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
	g_object_unref(p);
	g4_menus_set(app, menu, G_N_ELEMENTS(menu));
}

static gboolean build(void)
{
	const char *dir = g_getenv("G4_GUIDE_DIR");
	g_autoptr(GError) e = NULL;
	int width, height;
	once();
	settings_load(&width, &height);
	w.book = book_open(dir ? dir : GUIDE_DIR, &e);
	if (!w.book) {
		GtkWidget *d = gtk_message_dialog_new(NULL, 0, GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE, "%s", _("The guide\xe2\x80\x99s pages can\xe2\x80\x99t be read."));
		gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", _("Software Update, in System Settings, can put them back."));
		gtk_window_set_application(GTK_WINDOW(d), app);
		g_signal_connect(d, "response", G_CALLBACK(gtk_widget_destroy), NULL);
		gtk_window_present(GTK_WINDOW(d));
		g_printerr("g4-guide: %s\n", e->message);
		return FALSE;
	}
	w.history = g_array_new(FALSE, FALSE, sizeof(Step));
	w.at = -1;
	w.win = gtk_application_window_new(app);
	add_class(w.win, "g4-guide");
	gtk_window_set_default_size(GTK_WINDOW(w.win), width, height);
	g_action_map_add_action_entries(G_ACTION_MAP(w.win), actions, G_N_ELEMENTS(actions), NULL);

	GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10), *lights = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	add_class(bar, "g4-toolbar");
	gtk_widget_set_size_request(lights, FRAME_LIGHTS - 10, -1);
	gtk_box_pack_start(GTK_BOX(bar), lights, FALSE, FALSE, 0);
	w.back = button("go-previous-symbolic", NULL, _("Back"), on_back);
	w.fwd = button("go-next-symbolic", NULL, _("Forward"), on_forward);
	gtk_box_pack_start(GTK_BOX(bar), pair(w.back, w.fwd), FALSE, FALSE, 0);
	GtkWidget *small = button(NULL, "A", _("Smaller text"), on_smaller), *big = button(NULL, "A", _("Bigger text"), on_bigger);
	add_class(small, "size-small");
	add_class(big, "size-big");
	gtk_box_pack_start(GTK_BOX(bar), pair(small, big), FALSE, FALSE, 0);
	w.search = gtk_search_entry_new();
	gtk_entry_set_placeholder_text(GTK_ENTRY(w.search), _("Search the guide"));
	named(w.search, _("Search the guide"));
	gtk_entry_set_width_chars(GTK_ENTRY(w.search), 26);
	gtk_entry_set_max_length(GTK_ENTRY(w.search), 200);
	gtk_widget_set_valign(w.search, GTK_ALIGN_CENTER);
	gtk_box_pack_end(GTK_BOX(bar), w.search, FALSE, FALSE, 0);

	w.topics = gtk_list_box_new();
	named(w.topics, _("Topics"));
	gtk_list_box_set_header_func(GTK_LIST_BOX(w.topics), section, NULL, NULL);
	w.found = gtk_list_box_new();
	named(w.found, _("Pages found"));
	add_class(w.found, "found-list");
	w.none = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
	add_class(w.none, "nothing");
	w.none_words = gtk_label_new("");
	gtk_label_set_line_wrap(GTK_LABEL(w.none_words), TRUE);
	gtk_label_set_line_wrap_mode(GTK_LABEL(w.none_words), PANGO_WRAP_WORD_CHAR);
	gtk_label_set_max_width_chars(GTK_LABEL(w.none_words), 20);
	gtk_label_set_xalign(GTK_LABEL(w.none_words), 0);
	gtk_box_pack_start(GTK_BOX(w.none), w.none_words, FALSE, FALSE, 0);
	if (book_find(w.book, "getting-help") >= 0) {
		GtkWidget *b = button(NULL, _("Getting help from us"), _("Getting help from us"), on_help_link);
		gtk_widget_set_halign(b, GTK_ALIGN_START);
		gtk_box_pack_start(GTK_BOX(w.none), b, FALSE, FALSE, 0);
	}
	w.stack = gtk_stack_new();
	gtk_stack_add_named(GTK_STACK(w.stack), scrolled(w.topics), "topics");
	gtk_stack_add_named(GTK_STACK(w.stack), scrolled(w.found), "found");
	gtk_stack_add_named(GTK_STACK(w.stack), w.none, "none");
	GtkWidget *side = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0), *body = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0),
		  *all = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	add_class(side, "g4-sidebar");
	gtk_widget_set_size_request(side, 224, -1);
	gtk_box_pack_start(GTK_BOX(side), w.stack, TRUE, TRUE, 0);

	w.view = view_new(follow);
	GtkWidget *page = gtk_scrolled_window_new(NULL, NULL);
	/* (AUTOMATIC across, though the words wrap: with NEVER their width would hold the window's) */
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(page), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
	add_class(page, "page");
	gtk_container_add(GTK_CONTAINER(page), w.view);
	gtk_box_pack_start(GTK_BOX(body), side, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(body), page, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(all), bar, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(all), body, TRUE, TRUE, 0);
	gtk_container_add(GTK_CONTAINER(w.win), all);

	g_signal_connect(w.win, "key-press-event", G_CALLBACK(on_key), NULL);
	g_signal_connect(w.win, "delete-event", G_CALLBACK(on_delete), NULL);
	g_signal_connect(w.win, "destroy", G_CALLBACK(on_destroy), NULL);
	g_signal_connect(w.topics, "row-selected", G_CALLBACK(on_topic), NULL);
	g_signal_connect(w.found, "row-selected", G_CALLBACK(on_found), NULL);
	g_signal_connect(w.search, "changed", G_CALLBACK(on_search), NULL);
	g_signal_connect(w.search, "activate", G_CALLBACK(on_search_return), NULL);
	g_signal_connect(w.search, "key-press-event", G_CALLBACK(on_search_key), NULL);
	g_signal_connect(w.search, "stop-search", G_CALLBACK(on_search_stop), NULL);
	if (g_getenv("G4_GUIDE_TIMING"))
		g_signal_connect_after(w.view, "draw", G_CALLBACK(on_first_draw), NULL);
	g4_glass_attach(GTK_WINDOW(w.win), side);
	g4_frame_integrate(GTK_WINDOW(w.win), bar, FRAME_ROW);
	fill_topics();
	gtk_widget_show_all(all);
	gtk_widget_grab_focus(w.search);
	return TRUE;
}

void window_show(void)
{
	if (w.win)
		gtk_window_present(GTK_WINDOW(w.win));
}

void window_open(const char *link)
{
	gboolean fresh = !w.win;
	if (fresh && !build())
		return;
	if (link && !strchr(link, ':'))         /* (a page of the guide's, no more) */
		follow(link);
	if (showing() < 0)
		go(0, 0);
	window_show();
}

void window_open_for(const char *program)
{
	if (!w.win && !build())
		return;
	g_autofree char *to = book_for_app(w.book, program);
	if (to && *looked_for())
		search_set("");
	window_open(to ? to : NULL);
}

void window_search(const char *words)
{
	if (!w.win && !build())
		return;
	search_set(words);
	pick(0);
	window_open(NULL);
}

/* ---- For the tests ---- */

static void list_names(GtkWidget *x, gpointer o)
{
	if (GTK_IS_LABEL(x))
		g_string_append_printf(o, "| %s ", gtk_label_get_text(GTK_LABEL(x)));
	else if (GTK_IS_CONTAINER(x))
		gtk_container_foreach(GTK_CONTAINER(x), list_names, o);
}

char *window_dump(void)
{
	GString *o = g_string_new(NULL);
	if (!w.win)
		return g_string_free(o, FALSE);
	GtkTextBuffer *b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(w.view));
	GtkTextIter a, z;
	gtk_text_buffer_get_bounds(b, &a, &z);
	g_autofree char *text = gtk_text_buffer_get_slice(b, &a, &z, TRUE);
	GtkTextIter c;
	gtk_text_buffer_get_iter_at_mark(b, &c, gtk_text_buffer_get_insert(b));
	Topic *t = showing() >= 0 ? w.book->topics->pdata[showing()] : NULL;
	gtk_text_view_get_line_at_y(GTK_TEXT_VIEW(w.view), &a, view_place(w.view), NULL);
	g_autofree char *top = NULL, *line = NULL;
	gtk_text_buffer_get_iter_at_offset(b, &a, view_place(w.view));
	z = a;
	gtk_text_iter_forward_to_line_end(&z);
	top = gtk_text_buffer_get_slice(b, &a, &z, TRUE);
	a = z = c;
	gtk_text_iter_set_line_offset(&a, 0);
	gtk_text_iter_forward_to_line_end(&z);
	line = gtk_text_buffer_get_slice(b, &a, &z, TRUE);
	g_string_append_printf(o, "page %s\nat %d of %u\nsize %d\nlist %s\ntop %s\ncaret %s\nfocus %s\n", t ? t->id : "-", w.at + 1, w.history->len, (int)w.size,
			       gtk_stack_get_visible_child_name(GTK_STACK(w.stack)), top, line,
			       gtk_window_get_focus(GTK_WINDOW(w.win)) ? G_OBJECT_TYPE_NAME(gtk_window_get_focus(GTK_WINDOW(w.win))) : "-");
	GList *rows = gtk_container_get_children(GTK_CONTAINER(w.found));
	for (GList *l = rows; l; l = l->next) {
		g_string_append(o, "found ");
		list_names(l->data, o);
		g_string_append_c(o, '\n');
	}
	g_list_free(rows);
	g_string_append_printf(o, "text\n%s\n", text);
	return g_string_free(o, FALSE);
}

void window_step(const char *s)
{
	const char *arg = strchr(s, '=') ? strchr(s, '=') + 1 : "";
	if (g_str_has_prefix(s, "open="))
		window_open(arg);
	else if (g_str_has_prefix(s, "for="))
		window_open_for(arg);
	else if (g_str_has_prefix(s, "search="))
		search_set(arg);
	else if (g_str_has_prefix(s, "follow="))
		follow(arg);
	else if (!strcmp(s, "page"))
		gtk_widget_grab_focus(w.view);
	else if (g_str_has_prefix(s, "do="))
		g_action_group_activate_action(G_ACTION_GROUP(w.win), arg, NULL);
	else if (g_str_has_prefix(s, "size=")) {
		int x = 0, y = 0;
		if (sscanf(arg, "%dx%d", &x, &y) == 2)
			gtk_window_resize(GTK_WINDOW(w.win), x, y);
	}
}
