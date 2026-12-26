/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * The window: a toolbar (skip back, play, skip forward; what plays, in the middle; the speed, the sleep timer
 * and the volume), a sidebar with Search and the pages, and the page chosen: the newest episodes of every show,
 * the shows by their artwork, what's downloaded, Up Next, and finding shows in the directory. A show's own page
 * is the episode list with the show above it.
 */
#include "podcasts.h"
#include "g4frame.h"
#include "g4glass.h"
#include "g4save.h"
#include "g4transport.h"
#include "g4tr.h"

#define TOP_ROW 52

GtkWidget *app_window;

typedef enum { P_LATEST, P_SHOWS, P_DOWNLOADED, P_QUEUE, P_FIND, P_COUNT, P_SHOW } Page;
static const struct { const char *name, *title, *glyph; } PAGES[P_COUNT] = {
	{"latest", N_("Latest Episodes"), "clock"}, {"shows", N_("Shows"), "tiles"}, {"downloaded", N_("Downloaded"), "down"},
	{"queue", N_("Up Next"), "list"}, {"find", N_("Find Shows"), "find"},
};

static Page page = P_LATEST;
static gint64 show_id;                   /* P_SHOW: which */
static GtkWidget *stack, *sidebar, *search, *play_btn, *panel, *speed_btn, *speed_label, *sleep_btn, *volume, *status;
static GtkWidget *shows_view, *shows_empty, *shows_stack, *shows_title;
static GtkListStore *shows_model;
static GtkWidget *find_entry, *find_list, *find_say;
static gboolean seen = TRUE;
static char *message;
static guint message_timer;

void add_class(GtkWidget *w, const char *c)
{
	gtk_style_context_add_class(gtk_widget_get_style_context(w), c);
}

/* ---- Glyphs of Podcasts' own (g4transport.h draws the rest) ---- */

static void glyphs(cairo_t *cr, const char *g, double cx, double cy, double s)
{
	double l = cx - s / 2, t = cy - s / 2;
	cairo_save(cr);
	cairo_set_line_width(cr, MAX(1.2, s * 0.09));
	cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
	cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
	if (!strcmp(g, "mic")) {
		double r = s * 0.15;
		cairo_arc(cr, cx, t + s * 0.05 + r, r, G_PI, 0);
		cairo_arc(cr, cx, t + s * 0.44, r, 0, G_PI);
		cairo_close_path(cr);
		cairo_fill(cr);
		cairo_arc(cr, cx, t + s * 0.44, s * 0.28, 0, G_PI);
		cairo_stroke(cr);
		cairo_move_to(cr, cx, t + s * 0.72);
		cairo_line_to(cr, cx, t + s * 0.92);
		cairo_move_to(cr, cx - s * 0.18, t + s * 0.92);
		cairo_line_to(cr, cx + s * 0.18, t + s * 0.92);
		cairo_stroke(cr);
	} else if (!strcmp(g, "clock")) {
		cairo_arc(cr, cx, cy, s * 0.42, 0, 2 * G_PI);
		cairo_stroke(cr);
		cairo_move_to(cr, cx, cy - s * 0.25);
		cairo_line_to(cr, cx, cy);
		cairo_line_to(cr, cx + s * 0.18, cy + s * 0.10);
		cairo_stroke(cr);
	} else if (!strcmp(g, "tiles")) {
		for (int i = 0; i < 4; i++)
			cairo_rectangle(cr, l + s * (0.08 + 0.48 * (i % 2)), t + s * (0.08 + 0.48 * (i / 2)), s * 0.36, s * 0.36);
		cairo_fill(cr);
	} else if (!strcmp(g, "down")) {
		cairo_move_to(cr, cx, t + s * 0.10);
		cairo_line_to(cr, cx, t + s * 0.62);
		cairo_move_to(cr, cx - s * 0.22, t + s * 0.42);
		cairo_line_to(cr, cx, t + s * 0.64);
		cairo_line_to(cr, cx + s * 0.22, t + s * 0.42);
		cairo_move_to(cr, l + s * 0.12, t + s * 0.88);
		cairo_line_to(cr, l + s * 0.88, t + s * 0.88);
		cairo_stroke(cr);
	} else if (!strcmp(g, "list")) {
		for (int i = 0; i < 3; i++) {
			double y = t + s * (0.22 + 0.28 * i);
			cairo_arc(cr, l + s * 0.14, y, s * 0.07, 0, 2 * G_PI);
			cairo_fill(cr);
			cairo_move_to(cr, l + s * 0.34, y);
			cairo_line_to(cr, l + s * 0.92, y);
			cairo_stroke(cr);
		}
	} else if (!strcmp(g, "find")) {
		cairo_arc(cr, cx - s * 0.08, cy - s * 0.08, s * 0.30, 0, 2 * G_PI);
		cairo_stroke(cr);
		cairo_move_to(cr, cx + s * 0.15, cy + s * 0.15);
		cairo_line_to(cr, cx + s * 0.40, cy + s * 0.40);
		cairo_stroke(cr);
	} else if (!strcmp(g, "moon")) {
		cairo_arc(cr, cx, cy, s * 0.42, G_PI * 0.12, G_PI * 1.38);
		cairo_arc_negative(cr, cx + s * 0.20, cy - s * 0.14, s * 0.35, G_PI * 1.22, G_PI * 0.28);
		cairo_close_path(cr);
		cairo_fill(cr);
	} else if (!strcmp(g, "add")) {
		cairo_move_to(cr, cx, cy - s * 0.36);
		cairo_line_to(cr, cx, cy + s * 0.36);
		cairo_move_to(cr, cx - s * 0.36, cy);
		cairo_line_to(cr, cx + s * 0.36, cy);
		cairo_stroke(cr);
	} else if (!strcmp(g, "speaker")) {
		cairo_move_to(cr, l + s * 0.10, t + s * 0.38);
		cairo_line_to(cr, l + s * 0.28, t + s * 0.38);
		cairo_line_to(cr, l + s * 0.50, t + s * 0.18);
		cairo_line_to(cr, l + s * 0.50, t + s * 0.82);
		cairo_line_to(cr, l + s * 0.28, t + s * 0.62);
		cairo_line_to(cr, l + s * 0.10, t + s * 0.62);
		cairo_close_path(cr);
		cairo_fill(cr);
		cairo_arc(cr, l + s * 0.50, cy, s * 0.20, -G_PI / 3.2, G_PI / 3.2);
		cairo_stroke(cr);
	}
	cairo_restore(cr);
}

static gboolean on_icon_draw(GtkWidget *w, cairo_t *cr, gpointer glyph)
{
	GdkRGBA c;
	g4_colour(w, "g4_glyph", &c, 0x6b6b70);
	g4_ink(cr, &c, 1);
	double s = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "size"));
	g4_glyph_draw(cr, glyph, gtk_widget_get_allocated_width(w) / 2.0, gtk_widget_get_allocated_height(w) / 2.0, s);
	return FALSE;
}

static GtkWidget *icon(const char *glyph, int size)
{
	GtkWidget *d = gtk_drawing_area_new();
	gtk_widget_set_size_request(d, size + 2, size + 2);
	g_object_set_data(G_OBJECT(d), "size", GINT_TO_POINTER(size));
	g_signal_connect(d, "draw", G_CALLBACK(on_icon_draw), (gpointer)glyph);
	return d;
}

/* ---- The now-playing panel ---- */

gboolean window_seen(void)
{
	return app_window && seen;
}

static gboolean on_message_over(gpointer u)
{
	(void)u;
	message_timer = 0;
	g_clear_pointer(&message, g_free);
	if (panel)
		gtk_widget_queue_draw(panel);
	return G_SOURCE_REMOVE;
}

void window_message(const char *t)
{
	g_free(message);
	message = g_strdup(t);
	if (message_timer)
		g_source_remove(message_timer);
	message_timer = g_timeout_add_seconds(6, on_message_over, NULL);
	if (panel)
		gtk_widget_queue_draw(panel);
}

static gboolean panel_now(G4Now *n, int art, double drag)
{
	double p = 0, len = 0;
	(void)art;
	if (!playing) {
		n->line = g_strdup(message);
		return FALSE;
	}
	g_autofree char *key = art_key(playing->show);
	n->art = art_get(key, ART_PANEL);
	player_position(&p, &len);
	if (drag >= 0)
		p = drag * len;
	n->title = g_strdup(playing->title);
	int c = player_chapter();
	n->line = g_strdup(message ? message : player_waiting && player_on && !player_paused ? _("Connecting…")
			   : c >= 0 ? ((Chapter *)player_chapters()->pdata[c])->title : playing->show_title);
	n->left = g4_clock_text(p, FALSE);
	/* (the time left is by the clock on the wall: less at 1.5 times the speed) */
	n->right = len > 0 ? g4_clock_text(MAX(0, len - p) / player_rate(), TRUE) : NULL;
	n->frac = len > 0 ? p / len : -1;
	return TRUE;
}

static void panel_go(double frac)
{
	double p, len;
	if (player_position(&p, &len) && len > 0)
		player_seek(frac * len);
}

static const G4Panel PANEL = {.width = 300, .height = ART_PANEL + 2, .now = panel_now, .go = panel_go,
			      .placeholder = art_placeholder, .empty = "mic"};

void window_tick(void)
{
	if (panel)
		gtk_widget_queue_draw(panel);
	if (sleep_btn && player_sleep_left() > 0) {
		g_autofree char *t = g_strdup_printf(_("Sleep Timer: %d min left"), (player_sleep_left() + 59) / 60);
		gtk_widget_set_tooltip_text(sleep_btn, t);
	}
}

static char *speed_text(double r)
{
	int c = (int)(r * 100 + 0.5);
	g_autofree char *b = g4_num(c / 100.0, c % 100 == 0 ? 0 : c % 10 == 0 ? 1 : 2);
	return g_strdup_printf("%s×", b);
}

void window_playing_changed(void)
{
	if (!app_window)
		return;
	gboolean on = player_on && !player_paused;
	g4_glyph_button_set(play_btn, on ? "pause" : "play");
	gtk_widget_set_tooltip_text(play_btn, on ? _("Pause") : _("Play"));
	g_autofree char *s = speed_text(player_rate());
	gtk_label_set_text(GTK_LABEL(speed_label), s);
	if (player_sleep_left()) {
		add_class(sleep_btn, "on");
		if (player_sleep_left() == SLEEP_END)
			gtk_widget_set_tooltip_text(sleep_btn, _("Sleep Timer: at the end of this episode"));
	} else {
		gtk_style_context_remove_class(gtk_widget_get_style_context(sleep_btn), "on");
		gtk_widget_set_tooltip_text(sleep_btn, _("Sleep Timer"));
	}
	if ((int)(gtk_range_get_value(GTK_RANGE(volume)) * 100 + 0.5) != (int)(player_volume() * 100 + 0.5))
		gtk_range_set_value(GTK_RANGE(volume), player_volume());
	window_tick();
}

/* ---- The speed's and the sleep timer's menus ---- */

static void on_speed(GtkCheckMenuItem *i, gpointer u)
{
	if (gtk_check_menu_item_get_active(i))
		player_set_rate(GPOINTER_TO_INT(u) / 100.0);
}

static void drop_menu(GtkWidget *m, GtkWidget *from)
{
	gtk_menu_attach_to_widget(GTK_MENU(m), from, NULL);
	gtk_widget_show_all(m);
	g_signal_connect(m, "selection-done", G_CALLBACK(gtk_widget_destroy), NULL);
	gtk_menu_popup_at_widget(GTK_MENU(m), from, GDK_GRAVITY_SOUTH_WEST, GDK_GRAVITY_NORTH_WEST, NULL);
}

static void on_speed_clicked(void)
{
	static const int speeds[] = {80, 100, 125, 150, 175, 200};
	GtkWidget *m = gtk_menu_new();
	GSList *group = NULL;
	for (guint i = 0; i < G_N_ELEMENTS(speeds); i++) {
		g_autofree char *t = speed_text(speeds[i] / 100.0);
		GtkWidget *it = gtk_radio_menu_item_new_with_label(group, t);
		group = gtk_radio_menu_item_get_group(GTK_RADIO_MENU_ITEM(it));
		if ((int)(player_rate() * 100 + 0.5) == speeds[i])
			gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(it), TRUE);
		g_signal_connect(it, "toggled", G_CALLBACK(on_speed), GINT_TO_POINTER(speeds[i]));
		gtk_menu_shell_append(GTK_MENU_SHELL(m), it);
	}
	drop_menu(m, speed_btn);
}

static void on_sleep_item(GtkMenuItem *i, gpointer u)
{
	(void)i;
	player_sleep(GPOINTER_TO_INT(u));
}

static void on_sleep_clicked(void)
{
	static const int minutes[] = {5, 10, 15, 30, 45, 60};
	GtkWidget *m = gtk_menu_new(), *it;
	int left = player_sleep_left();
	if (left) {
		g_autofree char *t = left == SLEEP_END ? g_strdup(_("At the end of this episode"))
						       : g_strdup_printf(_("%d min left"), (left + 59) / 60);
		it = gtk_menu_item_new_with_label(t);
		gtk_widget_set_sensitive(it, FALSE);
		gtk_menu_shell_append(GTK_MENU_SHELL(m), it);
		it = gtk_menu_item_new_with_label(_("Turn Off"));
		g_signal_connect(it, "activate", G_CALLBACK(on_sleep_item), GINT_TO_POINTER(0));
		gtk_menu_shell_append(GTK_MENU_SHELL(m), it);
		gtk_menu_shell_append(GTK_MENU_SHELL(m), gtk_separator_menu_item_new());
	}
	for (guint i = 0; i < G_N_ELEMENTS(minutes); i++) {
		/* TR: when the sleep timer stops the sound */
		g_autofree char *t = minutes[i] == 60 ? g_strdup(_("In 1 Hour")) : g_strdup_printf(_("In %d Minutes"), minutes[i]);
		it = gtk_menu_item_new_with_label(t);
		g_signal_connect(it, "activate", G_CALLBACK(on_sleep_item), GINT_TO_POINTER(minutes[i]));
		gtk_menu_shell_append(GTK_MENU_SHELL(m), it);
	}
	it = gtk_menu_item_new_with_label(_("When This Episode Ends"));
	g_signal_connect(it, "activate", G_CALLBACK(on_sleep_item), GINT_TO_POINTER(SLEEP_END));
	gtk_menu_shell_append(GTK_MENU_SHELL(m), it);
	drop_menu(m, sleep_btn);
}

/* ---- Sheets ---- */

static GtkWidget *sheet(const char *name)
{
	GtkWidget *d = gtk_dialog_new();
	gtk_window_set_title(GTK_WINDOW(d), name);
	gtk_window_set_transient_for(GTK_WINDOW(d), GTK_WINDOW(app_window));
	gtk_window_set_modal(GTK_WINDOW(d), TRUE);
	gtk_window_set_destroy_with_parent(GTK_WINDOW(d), TRUE);
	gtk_window_set_resizable(GTK_WINDOW(d), FALSE);
	add_class(d, "g4-sheet");
	add_class(d, "g4-podcasts");
	return d;
}

static GtkWidget *words(const char *t, const char *cls, int width)
{
	GtkWidget *l = gtk_label_new(t);
	gtk_label_set_xalign(GTK_LABEL(l), 0);
	gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
	gtk_label_set_line_wrap_mode(GTK_LABEL(l), PANGO_WRAP_WORD_CHAR);
	gtk_label_set_max_width_chars(GTK_LABEL(l), width);
	if (cls)
		add_class(l, cls);
	return l;
}

static GtkWidget *ask_sheet(const char *primary, const char *secondary, const char *verb)
{
	GtkWidget *d = sheet(_(APP_NAME)), *box = gtk_dialog_get_content_area(GTK_DIALOG(d));
	gtk_box_set_spacing(GTK_BOX(box), 8);
	gtk_box_pack_start(GTK_BOX(box), words(primary, "sheet-title", 44), FALSE, FALSE, 0);
	if (secondary)
		gtk_box_pack_start(GTK_BOX(box), words(secondary, NULL, 44), FALSE, FALSE, 0);
	if (verb)
		gtk_dialog_add_button(GTK_DIALOG(d), _("Cancel"), GTK_RESPONSE_CANCEL);
	gtk_dialog_add_button(GTK_DIALOG(d), verb ? verb : _("OK"), GTK_RESPONSE_OK);
	gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
	return d;
}

void window_error(const char *primary, const char *secondary)
{
	GtkWidget *d = ask_sheet(primary, secondary, NULL);
	g_signal_connect(d, "response", G_CALLBACK(gtk_widget_destroy), NULL);
	gtk_widget_show_all(d);
}

static GtkWidget *add_sheet, *add_entry, *add_say, *add_ok;

static void on_added(AddResult r, gint64 show, const char *why)
{
	if (r != ADD_FAILED) {
		if (add_sheet)
			gtk_widget_destroy(add_sheet);
		window_open_show(show);
		if (r == ADD_HAVE)
			window_message(_("You have that show already."));
		return;
	}
	if (!add_sheet) {
		window_error(_("The show couldn't be added"), why);
		return;
	}
	gtk_label_set_text(GTK_LABEL(add_say), why);
	gtk_widget_set_sensitive(add_entry, TRUE);
	gtk_widget_set_sensitive(add_ok, TRUE);
	gtk_widget_grab_focus(add_entry);
}

static void on_add_response(GtkDialog *d, int r, gpointer u)
{
	(void)u;
	if (r != GTK_RESPONSE_OK) {
		gtk_widget_destroy(GTK_WIDGET(d));
		return;
	}
	const char *t = gtk_entry_get_text(GTK_ENTRY(add_entry));
	if (!*t)
		return;
	gtk_widget_set_sensitive(add_entry, FALSE);
	gtk_widget_set_sensitive(add_ok, FALSE);
	gtk_label_set_text(GTK_LABEL(add_say), _("Looking…"));
	net_add_show(t, on_added);
}

void window_add(const char *address)
{
	if (add_sheet) {
		if (address && gtk_widget_get_sensitive(add_entry)) {
			gtk_entry_set_text(GTK_ENTRY(add_entry), address);
			gtk_label_set_text(GTK_LABEL(add_say), "");
		}
		gtk_window_present(GTK_WINDOW(add_sheet));
		return;
	}
	add_sheet = sheet(_("Add a Show"));
	g_signal_connect(add_sheet, "destroy", G_CALLBACK(gtk_widget_destroyed), &add_sheet);
	GtkWidget *box = gtk_dialog_get_content_area(GTK_DIALOG(add_sheet));
	gtk_box_set_spacing(GTK_BOX(box), 8);
	gtk_box_pack_start(GTK_BOX(box), words(_("Add a Show by Its Address"), "sheet-title", 50), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(box), words(_("The address of its feed, or of its website."), NULL, 50), FALSE, FALSE, 0);
	add_entry = gtk_entry_new();
	gtk_entry_set_width_chars(GTK_ENTRY(add_entry), 46);
	gtk_entry_set_placeholder_text(GTK_ENTRY(add_entry), _("example.com/feed.xml"));
	gtk_entry_set_activates_default(GTK_ENTRY(add_entry), TRUE);
	if (address)
		gtk_entry_set_text(GTK_ENTRY(add_entry), address);
	gtk_box_pack_start(GTK_BOX(box), add_entry, FALSE, FALSE, 0);
	add_say = words("", "g4-subtitle", 50);
	gtk_label_set_width_chars(GTK_LABEL(add_say), 50);
	gtk_box_pack_start(GTK_BOX(box), add_say, FALSE, FALSE, 0);
	gtk_dialog_add_button(GTK_DIALOG(add_sheet), _("Cancel"), GTK_RESPONSE_CANCEL);
	add_ok = gtk_dialog_add_button(GTK_DIALOG(add_sheet), _("Add"), GTK_RESPONSE_OK);
	gtk_dialog_set_default_response(GTK_DIALOG(add_sheet), GTK_RESPONSE_OK);
	g_signal_connect(add_sheet, "response", G_CALLBACK(on_add_response), NULL);
	gtk_widget_show_all(add_sheet);
}

/* ---- Lists of shows (OPML), in and out ---- */

static void import_these(GPtrArray *shows)
{
	int had = 0;
	for (guint i = 0; i < shows->len; i++) {
		OpmlShow *s = shows->pdata[i];
		if (store_show_by_url(db, s->url))
			had++;
		else
			store_show_add(db, s->url, s->title);
	}
	g_autofree char *t = g_strdup_printf(P_("%u show added.", "%u shows added.", shows->len - (guint)had), shows->len - (guint)had);
	window_message(t);
	window_go("shows");
	window_shows_changed();
	net_refresh(0, FALSE);
}

static void on_import_response(GtkDialog *d, int r, gpointer shows)
{
	if (r == GTK_RESPONSE_OK)
		import_these(shows);
	gtk_widget_destroy(GTK_WIDGET(d));
}

static void import_file(const char *file)
{
	g_autoptr(GError) e = NULL;
	g_autofree char *data = NULL;
	gsize n = 0;
	GStatBuf st;
	if (g_stat(file, &st) == 0 && st.st_size > OPML_MAX_BYTES) {
		window_error(_("That list couldn't be read"), _("It's too long to be a list of podcasts."));
		return;
	}
	if (!g_file_get_contents(file, &data, &n, &e)) {
		window_error(_("That list couldn't be read"), e->message);
		return;
	}
	GPtrArray *shows = opml_read(data, n);
	if (!shows || !shows->len) {
		window_error(_("There are no podcasts in that file"), _("Podcasts reads lists of shows in OPML, as other podcast programs export them."));
		if (shows)
			g_ptr_array_unref(shows);
		return;
	}
	g_autofree char *p = g_strdup_printf(P_("Add the %u show in this list?", "Add the %u shows in this list?", shows->len), shows->len);
	GtkWidget *d = ask_sheet(p, _("Their episodes appear as each one answers."), _("Add"));
	g_signal_connect_data(d, "response", G_CALLBACK(on_import_response), shows, (GClosureNotify)(void (*)(void))g_ptr_array_unref, 0);
	gtk_widget_show_all(d);
}

static void opml_filter(GtkFileChooser *c)
{
	GtkFileFilter *f = gtk_file_filter_new();
	gtk_file_filter_set_name(f, _("Lists of podcasts (OPML)"));
	gtk_file_filter_add_pattern(f, "*.opml");
	gtk_file_filter_add_pattern(f, "*.OPML");
	gtk_file_filter_add_pattern(f, "*.xml");
	gtk_file_chooser_add_filter(c, f);
}

void window_import(const char *file)
{
	if (file) {
		import_file(file);
		return;
	}
	GtkWidget *d = gtk_file_chooser_dialog_new(_("Import Shows"), GTK_WINDOW(app_window), GTK_FILE_CHOOSER_ACTION_OPEN, _("Cancel"),
						   GTK_RESPONSE_CANCEL, _("Import"), GTK_RESPONSE_ACCEPT, NULL);
	opml_filter(GTK_FILE_CHOOSER(d));
	g_autofree char *f = gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT ? gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(d)) : NULL;
	gtk_widget_destroy(d);
	if (f)
		import_file(f);
}

void window_export(void)
{
	GtkWidget *d = gtk_file_chooser_dialog_new(_("Export Shows"), GTK_WINDOW(app_window), GTK_FILE_CHOOSER_ACTION_SAVE, _("Cancel"),
						   GTK_RESPONSE_CANCEL, _("Export"), GTK_RESPONSE_ACCEPT, NULL);
	gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(d), TRUE);
	gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(d), "Podcasts.opml");
	g_autofree char *f = gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT ? gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(d)) : NULL;
	gtk_widget_destroy(d);
	if (!f)
		return;
	g_autoptr(GPtrArray) all = store_shows(db), out = g_ptr_array_new_with_free_func((GDestroyNotify)opml_show_free);
	for (guint i = 0; i < all->len; i++) {
		OpmlShow *s = g_new0(OpmlShow, 1);
		s->title = g_strdup(((Show *)all->pdata[i])->title);
		s->url = g_strdup(((Show *)all->pdata[i])->url);
		g_ptr_array_add(out, s);
	}
	g_autofree char *x = opml_write(out, "Podcasts");
	g_autoptr(GError) e = NULL;
	if (!g4_save_data(f, x, -1, &e))
		window_error(_("The list couldn't be saved"), e->message);
}

/* ---- Preferences ---- */

typedef struct {
	const char *key;
	int otherwise, values[8];
	const char *names[8];
} Choice;
static const Choice CHOICES[] = {
	{"back", 15, {10, 15, 30, 45}, {N_("10 seconds"), N_("15 seconds"), N_("30 seconds"), N_("45 seconds")}},
	{"forward", 30, {15, 30, 45, 60}, {N_("15 seconds"), N_("30 seconds"), N_("45 seconds"), N_("1 minute")}},
	{"limit-mb", 2000, {500, 1000, 2000, 5000, 10000, 0}, {"500 MB", "1 GB", "2 GB", "5 GB", "10 GB", N_("As much as there is")}},
	{"clean-days", 1, {0, 1, 7, -1}, {N_("At once"), N_("After a day"), N_("After a week"), N_("Never")}},
};

static void on_choice(GtkComboBox *c, gpointer u)
{
	const Choice *h = u;
	set_setting(h->key, h->values[gtk_combo_box_get_active(c)]);
	if (g_str_has_prefix(h->key, "limit") || g_str_has_prefix(h->key, "clean"))
		if (store_clean(db, (gint64)setting("limit-mb", 2000) * 1000000, setting("clean-days", 1), 0, playing ? playing->id : 0)) {
			player_library_changed();
			list_reload();
		}
	window_shows_changed();
}

static void on_continue(GtkToggleButton *b, gpointer u)
{
	(void)u;
	set_setting("continue", gtk_toggle_button_get_active(b));
}

static void prefs_row(GtkWidget *g, int row, const char *name, const Choice *h)
{
	GtkWidget *l = gtk_label_new(name), *c = gtk_combo_box_text_new();
	gtk_label_set_xalign(GTK_LABEL(l), 1);
	for (int i = 0; h->names[i]; i++) {
		gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(c), _(h->names[i]));
		if (setting(h->key, h->otherwise) == h->values[i])
			gtk_combo_box_set_active(GTK_COMBO_BOX(c), i);
	}
	g_signal_connect(c, "changed", G_CALLBACK(on_choice), (gpointer)h);
	gtk_grid_attach(GTK_GRID(g), l, 0, row, 1, 1);
	gtk_grid_attach(GTK_GRID(g), c, 1, row, 1, 1);
}

void window_preferences(void)
{
	GtkWidget *d = sheet(_("Preferences")), *g = gtk_grid_new();
	gtk_grid_set_row_spacing(GTK_GRID(g), 10);
	gtk_grid_set_column_spacing(GTK_GRID(g), 10);
	prefs_row(g, 0, _("Skip back:"), &CHOICES[0]);
	prefs_row(g, 1, _("Skip forward:"), &CHOICES[1]);
	prefs_row(g, 2, _("Space for downloads:"), &CHOICES[2]);
	prefs_row(g, 3, _("Remove played downloads:"), &CHOICES[3]);
	GtkWidget *k = gtk_check_button_new_with_label(_("Go on to the next in Up Next when an episode ends"));
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(k), setting("continue", 1));
	g_signal_connect(k, "toggled", G_CALLBACK(on_continue), NULL);
	gtk_grid_attach(GTK_GRID(g), k, 0, 4, 2, 1);
	gtk_grid_attach(GTK_GRID(g), words(_("Episodes you haven't played are never removed to make room."), "g4-subtitle", 46), 0, 5, 2, 1);
	gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(d))), g, FALSE, FALSE, 0);
	GtkWidget *done = gtk_dialog_add_button(GTK_DIALOG(d), _("Done"), GTK_RESPONSE_OK);
	gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
	gtk_widget_grab_focus(done);
	g_signal_connect(d, "response", G_CALLBACK(gtk_widget_destroy), NULL);
	gtk_widget_show_all(d);
}

/* ---- The shows, by their artwork ---- */

/* A cell that draws a show's artwork, read only when it's drawn, and how many new episodes it has */
typedef struct {
	GtkCellRenderer parent;
	gint64 show;
	int fresh;
} ArtCell;
typedef GtkCellRendererClass ArtCellClass;
static GType art_cell_get_type(void);
G_DEFINE_TYPE(ArtCell, art_cell, GTK_TYPE_CELL_RENDERER)

static void art_cell_width(GtkCellRenderer *r, GtkWidget *w, int *min, int *nat)
{
	(void)r; (void)w;
	*min = *nat = ART_GRID;
}

static void art_cell_render(GtkCellRenderer *r, cairo_t *cr, GtkWidget *w, const GdkRectangle *bg, const GdkRectangle *a, GtkCellRendererState f)
{
	(void)bg; (void)f;
	ArtCell *c = (ArtCell *)r;
	double x = a->x + (a->width - ART_GRID) / 2, y = a->y;
	g_autofree char *key = art_key(c->show);
	cairo_surface_t *s = art_get(key, ART_GRID);
	if (s) {
		cairo_set_source_surface(cr, s, x, y);
		cairo_rectangle(cr, x, y, ART_GRID, ART_GRID);
		cairo_fill(cr);
	} else {
		art_placeholder(cr, w, x, y, ART_GRID);
	}
	GdkRGBA ink, accent;
	g4_colour(w, "g4_text", &ink, 0x1d1d1f);
	g4_colour(w, "g4_accent", &accent, 0x0071eb);
	g4_ink(cr, &ink, 0.10);
	cairo_set_line_width(cr, 1);
	cairo_rectangle(cr, x + 0.5, y + 0.5, ART_GRID - 1, ART_GRID - 1);
	cairo_stroke(cr);
	if (c->fresh > 0) {
		g_autofree char *t = c->fresh > 99 ? g_strdup("99+") : g_strdup_printf("%d", c->fresh);
		double bw = MAX(20, 9 + 8 * strlen(t));
		g4_rounded(cr, x + ART_GRID - bw - 6, y + 6, bw, 20, 10);
		g4_ink(cr, &accent, 1);
		cairo_fill(cr);
		cairo_set_source_rgb(cr, 1, 1, 1);
		g4_words(cr, t, x + ART_GRID - bw / 2 - 6, y + 8, bw, 12, 600, 1);
	}
}

static void art_cell_init(ArtCell *c) { (void)c; }
static void art_cell_class_init(ArtCellClass *k)
{
	k->get_preferred_width = art_cell_width;
	k->get_preferred_height = art_cell_width;
	k->render = art_cell_render;
}

enum { S_ID, S_WORDS, S_FRESH, S_NAME };

static void grid_cell(GtkCellLayout *l, GtkCellRenderer *r, GtkTreeModel *m, GtkTreeIter *it, gpointer u)
{
	(void)l; (void)u;
	ArtCell *c = (ArtCell *)r;
	gtk_tree_model_get(m, it, S_ID, &c->show, S_FRESH, &c->fresh, -1);
}

static gint64 shown_at(GtkTreePath *p)
{
	GtkTreeIter it;
	gint64 id = 0;
	if (gtk_tree_model_get_iter(GTK_TREE_MODEL(shows_model), &it, p))
		gtk_tree_model_get(GTK_TREE_MODEL(shows_model), &it, S_ID, &id, -1);
	return id;
}

static void on_show_opened(GtkIconView *v, GtkTreePath *p, gpointer u)
{
	(void)v; (void)u;
	window_open_show(shown_at(p));
}

static void fill_shows(void)
{
	g_autoptr(GPtrArray) all = store_shows(db);
	g_autofree char *find = g_utf8_casefold(gtk_entry_get_text(GTK_ENTRY(search)), -1);
	GtkAdjustment *adj = gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(shows_view));
	double at = gtk_adjustment_get_value(adj);
	gtk_icon_view_set_model(GTK_ICON_VIEW(shows_view), NULL);
	gtk_list_store_clear(shows_model);
	int n = 0;
	for (guint i = 0; i < all->len; i++) {
		Show *s = all->pdata[i];
		g_autofree char *name = g_utf8_casefold(s->title, -1);
		if (*find && !strstr(name, find))
			continue;
		g_autofree char *mk = g_markup_printf_escaped("%s\n<span size=\"smaller\" alpha=\"62%%\">%s</span>", s->title,
							      s->error ? _("Can't be reached just now") : s->author ? s->author : "");
		gtk_list_store_insert_with_values(shows_model, NULL, -1, S_ID, s->id, S_WORDS, mk, S_FRESH, s->fresh, S_NAME, s->title, -1);
		n++;
	}
	gtk_icon_view_set_model(GTK_ICON_VIEW(shows_view), GTK_TREE_MODEL(shows_model));
	gtk_adjustment_set_value(adj, at);
	gtk_stack_set_visible_child_name(GTK_STACK(shows_stack), all->len ? "grid" : "empty");
}

static GtkWidget *pill(const char *t, GCallback cb)
{
	GtkWidget *b = gtk_button_new_with_label(t);
	add_class(b, "pill");
	g_signal_connect(b, "clicked", cb, NULL);
	return b;
}

static void go(Page p);
static void on_find_clicked(GtkButton *b, gpointer u) { (void)b; (void)u; go(P_FIND); gtk_widget_grab_focus(find_entry); }
static void on_add_clicked(GtkButton *b, gpointer u) { (void)b; (void)u; window_add(NULL); }
static void on_import_clicked(GtkButton *b, gpointer u) { (void)b; (void)u; window_import(NULL); }

static GtkWidget *make_shows(void)
{
	GtkWidget *v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	shows_title = gtk_label_new(_("Shows"));
	gtk_label_set_xalign(GTK_LABEL(shows_title), 0);
	add_class(shows_title, "g4-large-title");
	add_class(shows_title, "page-title");
	gtk_box_pack_start(GTK_BOX(v), shows_title, FALSE, FALSE, 0);
	shows_model = gtk_list_store_new(4, G_TYPE_INT64, G_TYPE_STRING, G_TYPE_INT, G_TYPE_STRING);
	shows_view = gtk_icon_view_new();
	GtkIconView *iv = GTK_ICON_VIEW(shows_view);
	gtk_icon_view_set_activate_on_single_click(iv, TRUE);
	gtk_icon_view_set_item_padding(iv, 6);
	gtk_icon_view_set_item_width(iv, ART_GRID);
	gtk_icon_view_set_margin(iv, 14);
	gtk_icon_view_set_row_spacing(iv, 6);
	GtkCellRenderer *a = g_object_new(art_cell_get_type(), NULL), *t = gtk_cell_renderer_text_new();
	gtk_cell_layout_pack_start(GTK_CELL_LAYOUT(iv), a, FALSE);
	gtk_cell_layout_set_cell_data_func(GTK_CELL_LAYOUT(iv), a, grid_cell, NULL, NULL);
	g_object_set(t, "ellipsize", PANGO_ELLIPSIZE_END, "width", ART_GRID, "ypad", 4, NULL);
	gtk_cell_layout_pack_start(GTK_CELL_LAYOUT(iv), t, FALSE);
	gtk_cell_layout_add_attribute(GTK_CELL_LAYOUT(iv), t, "markup", S_WORDS);
	g_signal_connect(iv, "item-activated", G_CALLBACK(on_show_opened), NULL);
	GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_container_add(GTK_CONTAINER(sw), shows_view);
	shows_stack = gtk_stack_new();
	gtk_stack_add_named(GTK_STACK(shows_stack), sw, "grid");

	shows_empty = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
	gtk_widget_set_valign(shows_empty, GTK_ALIGN_CENTER);
	add_class(shows_empty, "empty");
	gtk_box_pack_start(GTK_BOX(shows_empty), icon("mic", 72), FALSE, FALSE, 0);
	GtkWidget *l = gtk_label_new(_("Find Something to Listen To"));
	add_class(l, "big");
	gtk_box_pack_start(GTK_BOX(shows_empty), l, FALSE, FALSE, 0);
	l = gtk_label_new(net_can_search() ? _("Search for a show, add one by its address,\nor bring your list from another program.")
					  : _("Add a show by its address,\nor bring your list from another program."));
	gtk_label_set_justify(GTK_LABEL(l), GTK_JUSTIFY_CENTER);
	add_class(l, "g4-subtitle");
	gtk_box_pack_start(GTK_BOX(shows_empty), l, FALSE, FALSE, 0);
	GtkWidget *bs = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	gtk_widget_set_halign(bs, GTK_ALIGN_CENTER);
	gtk_widget_set_margin_top(bs, 6);
	if (net_can_search())
		gtk_box_pack_start(GTK_BOX(bs), pill(_("Find Shows"), G_CALLBACK(on_find_clicked)), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(bs), pill(_("Add by Address…"), G_CALLBACK(on_add_clicked)), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(bs), pill(_("Import a List…"), G_CALLBACK(on_import_clicked)), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(shows_empty), bs, FALSE, FALSE, 0);
	gtk_stack_add_named(GTK_STACK(shows_stack), shows_empty, "empty");
	gtk_box_pack_start(GTK_BOX(v), shows_stack, TRUE, TRUE, 0);
	return v;
}

/* ---- Finding shows ---- */

static void on_found_added(AddResult r, gint64 show, const char *why)
{
	on_added(r, show, why);
	if (r == ADD_FAILED && find_list)
		gtk_widget_set_sensitive(find_list, TRUE);
}

static void on_found_add(GtkButton *b, gpointer u)
{
	(void)u;
	gint64 have = store_show_by_url(db, g_object_get_data(G_OBJECT(b), "url"));
	if (have) {
		window_open_show(have);
		return;
	}
	gtk_button_set_label(b, _("Adding…"));
	gtk_widget_set_sensitive(find_list, FALSE);
	net_add_show(g_object_get_data(G_OBJECT(b), "url"), on_found_added);
}

typedef struct {
	int serial;
	GtkWidget *image;
} Logo;

static void on_logo(GBytes *b, gpointer u)
{
	Logo *l = u;
	gsize n = 0;
	const guchar *d = b ? g_bytes_get_data(b, &n) : NULL;
	cairo_surface_t *s = d && l->image ? art_decode(d, n, ART_FOUND, ART_FOUND, TRUE) : NULL;
	if (s) {
		gtk_image_set_from_surface(GTK_IMAGE(l->image), s);
		cairo_surface_destroy(s);
	}
	if (l->image)
		g_object_remove_weak_pointer(G_OBJECT(l->image), (gpointer *)&l->image);
	g_free(l);
}

static void clear_found(void)
{
	GList *c = gtk_container_get_children(GTK_CONTAINER(find_list));
	g_list_free_full(c, (GDestroyNotify)gtk_widget_destroy);
}

static void on_found(GPtrArray *found, const char *why, int serial)
{
	(void)serial;
	gtk_widget_set_sensitive(find_list, TRUE);
	if (!found || !found->len) {
		gtk_label_set_text(GTK_LABEL(find_say), why ? why : _("No show has those words. Try others, or fewer."));
		return;
	}
	gtk_widget_hide(find_say);
	for (guint i = 0; i < found->len; i++) {
		Found *f = found->pdata[i];
		GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12), *v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 1);
		add_class(row, "found");
		GtkWidget *im = gtk_image_new();
		gtk_widget_set_size_request(im, ART_FOUND, ART_FOUND);
		gtk_widget_set_valign(im, GTK_ALIGN_START);
		gtk_box_pack_start(GTK_BOX(row), im, FALSE, FALSE, 0);
		const char *parts[] = {f->title, f->author, f->about};
		const char *cls[] = {"found-title", "g4-subtitle", "g4-subtitle"};
		for (int k = 0; k < 3; k++) {
			if (!parts[k])
				continue;
			GtkWidget *l = words(parts[k], cls[k], 40);
			gtk_label_set_ellipsize(GTK_LABEL(l), PANGO_ELLIPSIZE_END);
			gtk_label_set_lines(GTK_LABEL(l), k == 2 ? 2 : 1);
			gtk_box_pack_start(GTK_BOX(v), l, FALSE, FALSE, 0);
		}
		gtk_box_pack_start(GTK_BOX(row), v, TRUE, TRUE, 0);
		GtkWidget *b = pill(store_show_by_url(db, f->url) ? _("Open") : _("Add"), G_CALLBACK(on_found_add));
		gtk_widget_set_valign(b, GTK_ALIGN_CENTER);
		g_autofree char *say = g_strdup_printf("%s\n%s", f->title, f->url);
		gtk_widget_set_tooltip_text(b, say);
		g_object_set_data_full(G_OBJECT(b), "url", g_strdup(f->url), g_free);
		gtk_box_pack_end(GTK_BOX(row), b, FALSE, FALSE, 0);
		gtk_container_add(GTK_CONTAINER(find_list), row);
		if (f->logo) {
			Logo *l = g_new0(Logo, 1);
			l->image = im;
			g_object_add_weak_pointer(G_OBJECT(im), (gpointer *)&l->image);
			net_get(f->logo, 1024 * 1024, on_logo, l);
		}
	}
	gtk_widget_show_all(find_list);
}

static void on_find(GtkEntry *e, gpointer u)
{
	(void)u;
	g_autofree char *t = g_strstrip(g_strdup(gtk_entry_get_text(e)));
	if (!*t)
		return;
	/* (an address, not words) */
	if (strstr(t, "://")) {
		window_add(t);
		return;
	}
	clear_found();
	gtk_label_set_text(GTK_LABEL(find_say), _("Searching…"));
	gtk_widget_show(find_say);
	net_search(t, on_found);
}

static GtkWidget *make_find(void)
{
	GtkWidget *v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0), *top = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	add_class(top, "page-title");
	GtkWidget *l = gtk_label_new(_("Find Shows"));
	gtk_label_set_xalign(GTK_LABEL(l), 0);
	add_class(l, "g4-large-title");
	gtk_box_pack_start(GTK_BOX(top), l, FALSE, FALSE, 0);
	find_entry = gtk_search_entry_new();
	add_class(find_entry, "g4-search");
	gtk_entry_set_placeholder_text(GTK_ENTRY(find_entry), _("A show's name, a person or a subject"));
	g_signal_connect(find_entry, "activate", G_CALLBACK(on_find), NULL);
	gtk_box_pack_start(GTK_BOX(top), find_entry, FALSE, FALSE, 0);
	find_say = words(_("Type what you're after and press Return. Podcasts asks gpodder.net, an open directory,"
			 " and tells it only those words."), "g4-subtitle", 70);
	gtk_box_pack_start(GTK_BOX(top), find_say, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(v), top, FALSE, FALSE, 0);
	find_list = gtk_list_box_new();
	gtk_list_box_set_selection_mode(GTK_LIST_BOX(find_list), GTK_SELECTION_NONE);
	GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_container_add(GTK_CONTAINER(sw), find_list);
	gtk_box_pack_start(GTK_BOX(v), sw, TRUE, TRUE, 0);
	return v;
}

/* ---- What's above an episode list ---- */

static gboolean on_page_art(GtkWidget *w, cairo_t *cr, gpointer u)
{
	(void)u;
	g_autofree char *key = art_key(show_id);
	cairo_surface_t *s = art_get(key, ART_PAGE);
	if (s) {
		cairo_set_source_surface(cr, s, 0, 0);
		cairo_paint(cr);
	} else {
		art_placeholder(cr, w, 0, 0, ART_PAGE);
	}
	return FALSE;
}

static void on_unsubscribe_response(GtkDialog *d, int r, gpointer u)
{
	gint64 id = *(gint64 *)u;
	if (r == GTK_RESPONSE_OK) {
		g_autofree char *key = art_key(id);
		store_show_remove(db, id);
		art_remove(key);
		player_library_changed();
		go(P_SHOWS);
	}
	gtk_widget_destroy(GTK_WIDGET(d));
}

void window_unsubscribe(gint64 id)
{
	Show *s = store_show(db, id);
	if (!s)
		return;
	g_autofree char *p = g_strdup_printf(_("Remove “%s”?"), s->title);
	GtkWidget *d = ask_sheet(p, _("Its episodes, their downloads and where you were in them go too."), _("Remove"));
	g_signal_connect_data(d, "response", G_CALLBACK(on_unsubscribe_response), g_memdup2(&id, sizeof id), (GClosureNotify)(void (*)(void))g_free, 0);
	gtk_widget_show_all(d);
	show_free(s);
}

static void sm_refresh(GtkMenuItem *i, gpointer u) { (void)i; (void)u; net_refresh(show_id, TRUE); window_shows_changed(); }
static void sm_played(GtkMenuItem *i, gpointer u) { (void)i; (void)u; store_all_played(db, show_id); list_reload(); window_shows_changed(); }
static void sm_remove(GtkMenuItem *i, gpointer u) { (void)i; (void)u; window_unsubscribe(show_id); }
static void sm_keep(GtkCheckMenuItem *i, gpointer u)
{
	if (gtk_check_menu_item_get_active(i)) {
		store_show_keep(db, show_id, GPOINTER_TO_INT(u));
		net_wanted();
		list_reload();
	}
}
static void sm_web(GtkMenuItem *i, gpointer u)
{
	(void)i; (void)u;
	Show *s = store_show(db, show_id);
	if (s && s->link)
		gtk_show_uri_on_window(GTK_WINDOW(app_window), s->link, GDK_CURRENT_TIME, NULL);
	show_free(s);
}
static void sm_copy(GtkMenuItem *i, gpointer u)
{
	(void)i; (void)u;
	Show *s = store_show(db, show_id);
	if (s)
		gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), s->url, -1);
	show_free(s);
}

static void add_item(GtkWidget *m, const char *t, GCallback cb)
{
	GtkWidget *i = t ? gtk_menu_item_new_with_label(t) : gtk_separator_menu_item_new();
	if (cb)
		g_signal_connect(i, "activate", cb, NULL);
	gtk_menu_shell_append(GTK_MENU_SHELL(m), i);
}

static void on_show_more(GtkButton *b, gpointer u)
{
	(void)u;
	Show *s = store_show(db, show_id);
	if (!s)
		return;
	GtkWidget *m = gtk_menu_new(), *sub = gtk_menu_new(), *k = gtk_menu_item_new_with_label(_("Download New Episodes"));
	static const struct { int n; const char *t; } keep[] = {{0, N_("None")}, {1, N_("The Newest")}, {3, N_("The Newest 3")}, {10, N_("The Newest 10")}};
	GSList *group = NULL;
	for (guint i = 0; i < G_N_ELEMENTS(keep); i++) {
		GtkWidget *it = gtk_radio_menu_item_new_with_label(group, _(keep[i].t));
		group = gtk_radio_menu_item_get_group(GTK_RADIO_MENU_ITEM(it));
		if (s->keep == keep[i].n)
			gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(it), TRUE);
		g_signal_connect(it, "toggled", G_CALLBACK(sm_keep), GINT_TO_POINTER(keep[i].n));
		gtk_menu_shell_append(GTK_MENU_SHELL(sub), it);
	}
	add_item(m, _("Look for New Episodes"), G_CALLBACK(sm_refresh));
	gtk_menu_item_set_submenu(GTK_MENU_ITEM(k), sub);
	gtk_menu_shell_append(GTK_MENU_SHELL(m), k);
	add_item(m, _("Mark All as Played"), G_CALLBACK(sm_played));
	add_item(m, NULL, NULL);
	if (s->link)
		add_item(m, _("Open Its Website"), G_CALLBACK(sm_web));
	add_item(m, _("Copy Its Address"), G_CALLBACK(sm_copy));
	add_item(m, NULL, NULL);
	add_item(m, _("Remove Show…"), G_CALLBACK(sm_remove));
	drop_menu(m, GTK_WIDGET(b));
	show_free(s);
}

static void on_back(GtkButton *b, gpointer u) { (void)b; (void)u; window_back(); }

static GtkWidget *show_header(Show *s)
{
	GtkWidget *v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8), *h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 14);
	add_class(v, "show-head");
	GtkWidget *back = gtk_button_new_with_label(_("‹ Shows"));
	add_class(back, "back");
	gtk_widget_set_halign(back, GTK_ALIGN_START);
	g_signal_connect(back, "clicked", G_CALLBACK(on_back), NULL);
	gtk_box_pack_start(GTK_BOX(v), back, FALSE, FALSE, 0);
	GtkWidget *art = gtk_drawing_area_new();
	gtk_widget_set_size_request(art, ART_PAGE, ART_PAGE);
	gtk_widget_set_valign(art, GTK_ALIGN_START);
	g_signal_connect(art, "draw", G_CALLBACK(on_page_art), NULL);
	gtk_box_pack_start(GTK_BOX(h), art, FALSE, FALSE, 0);
	GtkWidget *r = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);
	GtkWidget *t = words(s->title, "show-title", 18);
	gtk_label_set_ellipsize(GTK_LABEL(t), PANGO_ELLIPSIZE_END);
	gtk_label_set_lines(GTK_LABEL(t), 2);
	gtk_box_pack_start(GTK_BOX(r), t, FALSE, FALSE, 0);
	if (s->author) {
		GtkWidget *a = words(s->author, "show-author", 24);
		gtk_label_set_ellipsize(GTK_LABEL(a), PANGO_ELLIPSIZE_END);
		gtk_label_set_lines(GTK_LABEL(a), 1);
		gtk_box_pack_start(GTK_BOX(r), a, FALSE, FALSE, 0);
	}
	g_autofree char *n = g_strdup_printf(P_("%d episode", "%d episodes", s->episodes), s->episodes);
	gtk_box_pack_start(GTK_BOX(r), words(n, "g4-subtitle", 24), FALSE, FALSE, 0);
	GtkWidget *more = gtk_button_new_with_label(_("Options"));
	add_class(more, "pill");
	gtk_widget_set_halign(more, GTK_ALIGN_START);
	gtk_widget_set_margin_top(more, 6);
	g_signal_connect(more, "clicked", G_CALLBACK(on_show_more), NULL);
	gtk_box_pack_start(GTK_BOX(r), more, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(h), r, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(v), h, FALSE, FALSE, 0);
	g_autofree char *about = NULL;
	if (s->about) {
		Notes *no = notes_read(s->about, s->link);
		about = clean_line(no->text, 1200);
		notes_free(no);
	}
	const char *say = s->error ? s->error : about;
	if (say) {
		GtkWidget *a = words(say, s->error ? "trouble" : "g4-subtitle", 30);
		gtk_label_set_ellipsize(GTK_LABEL(a), PANGO_ELLIPSIZE_END);
		gtk_label_set_lines(GTK_LABEL(a), 3);
		if (about)
			gtk_widget_set_tooltip_text(a, about);
		gtk_box_pack_start(GTK_BOX(v), a, FALSE, FALSE, 0);
	}
	return v;
}

static GtkWidget *page_header(const char *name, const char *sub)
{
	GtkWidget *v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2), *l = gtk_label_new(name);
	add_class(v, "page-title");
	gtk_label_set_xalign(GTK_LABEL(l), 0);
	add_class(l, "g4-large-title");
	gtk_box_pack_start(GTK_BOX(v), l, FALSE, FALSE, 0);
	if (sub)
		gtk_box_pack_start(GTK_BOX(v), words(sub, "g4-subtitle", 40), FALSE, FALSE, 0);
	return v;
}

static void header(void)
{
	GtkWidget *h = NULL;
	if (page == P_SHOW) {
		Show *s = store_show(db, show_id);
		if (s)
			h = show_header(s);
		show_free(s);
	} else if (page == P_DOWNLOADED) {
		int mb = setting("limit-mb", 2000);
		g_autofree char *used = size_text(store_downloads_size(db));
		g_autofree char *of = mb ? size_text((gint64)mb * 1000000) : NULL;
		/* TR: "1.3 MB of 2.0 GB used": the space downloads take */
		g_autofree char *t = of ? g_strdup_printf(_("%s of %s used"), used, of) : g_strdup_printf(_("%s used"), used);
		h = page_header(_(PAGES[page].title), t);
	} else {
		h = page_header(_(PAGES[page].title), NULL);
	}
	if (h)
		gtk_widget_show_all(h);
	list_place_header(h);
}

/* ---- The pages ---- */

static char *searched;                   /* what the page shown was searched for */
static gint64 typed_on;                  /* the episode that was chosen at the search's last letter */

static void fill_page(void)
{
	const char *q = gtk_entry_get_text(GTK_ENTRY(search));
	g_free(searched);
	searched = g_strdup(q);
	switch (page) {
	case P_SHOWS: fill_shows(); break;
	case P_LATEST: header(); list_set(LIST_LATEST, 0, q); break;
	case P_DOWNLOADED: header(); list_set(LIST_DOWNLOADED, 0, q); break;
	case P_QUEUE: header(); list_set(LIST_QUEUE, 0, q); break;
	case P_SHOW: header(); list_set(LIST_SHOW, show_id, q); break;
	default: break;
	}
}

static void go(Page p)
{
	if (p != page && *gtk_entry_get_text(GTK_ENTRY(search))) {
		g_signal_handlers_block_matched(search, G_SIGNAL_MATCH_ID, g_signal_lookup("search-changed", GTK_TYPE_SEARCH_ENTRY), 0, NULL, NULL, NULL);
		gtk_entry_set_text(GTK_ENTRY(search), "");
		g_signal_handlers_unblock_matched(search, G_SIGNAL_MATCH_ID, g_signal_lookup("search-changed", GTK_TYPE_SEARCH_ENTRY), 0, NULL, NULL, NULL);
	}
	page = p;
	fill_page();
	gtk_stack_set_visible_child_name(GTK_STACK(stack), p == P_SHOWS ? "shows" : p == P_FIND ? "find" : "list");
	/* (a show's page belongs to Shows) */
	GtkListBoxRow *r = gtk_list_box_get_row_at_index(GTK_LIST_BOX(sidebar), p == P_SHOW ? P_SHOWS : (int)p);
	if (gtk_list_box_get_selected_row(GTK_LIST_BOX(sidebar)) != r) {
		g_object_set_data(G_OBJECT(sidebar), "quiet", GINT_TO_POINTER(1));
		gtk_list_box_select_row(GTK_LIST_BOX(sidebar), r);
		g_object_set_data(G_OBJECT(sidebar), "quiet", NULL);
	}
	GAction *a = g_action_map_lookup_action(G_ACTION_MAP(g_application_get_default()), "view");
	if (a)
		g_simple_action_set_state(G_SIMPLE_ACTION(a), g_variant_new_string(PAGES[p == P_SHOW ? P_SHOWS : p].name));
}

void window_go(const char *name)
{
	for (int i = 0; i < (net_can_search() ? P_COUNT : P_FIND); i++)
		if (!strcmp(name, PAGES[i].name))
			go((Page)i);
	if (page == P_FIND)
		gtk_widget_grab_focus(find_entry);
	else if (page == P_SHOWS)
		gtk_widget_grab_focus(shows_view);
	else
		list_focus();
}

void window_open_show(gint64 id)
{
	if (!id)
		return;
	show_id = id;
	go(P_SHOW);
	list_focus();
}

gint64 window_show(void)
{
	return page == P_SHOW ? show_id : 0;
}

void window_back(void)
{
	if (page == P_SHOW)
		window_go("shows");
}

void window_find(void)
{
	gtk_widget_grab_focus(page == P_FIND ? find_entry : search);
}

static guint fill_timer;

static gboolean fill_soon(gpointer u)
{
	(void)u;
	fill_timer = 0;
	if (app_window && page == P_SHOWS)
		fill_shows();
	else if (app_window && page != P_FIND)
		fill_page();
	return G_SOURCE_REMOVE;
}

/* A feed was read, an episode played or came: what's shown again, its place kept. While many feeds are read, once
 * for those that come within half a second, not for each. */
void window_shows_changed(void)
{
	int n = 0;
	if (!app_window)
		return;
	gboolean busy = net_refreshing(&n);
	g_autofree char *t = busy ? g_strdup_printf(P_("Checking %d show…", "Checking %d shows…", n), n) : NULL;
	gtk_label_set_text(GTK_LABEL(status), t ? t : "");
	if (!fill_timer)
		fill_timer = g_timeout_add(busy ? 500 : 30, fill_soon, NULL);
}

void window_art_came(gint64 show)
{
	(void)show;
	if (app_window)
		gtk_widget_queue_draw(stack);
}

/* ---- The sidebar ---- */

static void on_side(GtkListBox *l, GtkListBoxRow *r, gpointer u)
{
	(void)u;
	if (r && !g_object_get_data(G_OBJECT(l), "quiet"))
		go((Page)gtk_list_box_row_get_index(r));
}

/* (from a show's page, a click on Shows, which is chosen already, goes back to them) */
static void on_side_again(GtkListBox *l, GtkListBoxRow *r, gpointer u)
{
	(void)l; (void)u;
	if (page == P_SHOW && gtk_list_box_row_get_index(r) == P_SHOWS)
		go(P_SHOWS);
}

static void on_search(GtkSearchEntry *e, gpointer u)
{
	(void)e; (void)u;
	if (page != P_FIND)
		fill_page();
}

static void on_typed(GtkEditable *e, gpointer u) { (void)e; (void)u; typed_on = list_selected(); }

/* The keyboard is in the list: something was clicked there, be it the episode that was chosen already. (A button may have it after a click too.) */
static gboolean in_list(void)
{
	GtkWidget *f = gtk_window_get_focus(GTK_WINDOW(app_window));
	return f && f != search && !GTK_IS_BUTTON(f);
}

/* What's typed in the search field takes effect 150 ms after its last letter. Something done before that is for what was found, not for the episode
 * chosen earlier: so the search takes effect now, unless an episode has been chosen since. */
gint64 window_chosen(void)
{
	if (page == P_SHOWS || page == P_FIND)
		return 0;                        /* (no episodes there) */
	if (g_strcmp0(searched, gtk_entry_get_text(GTK_ENTRY(search))) && list_selected() == typed_on && !in_list())
		fill_page();
	return list_selected();
}

static void on_add(void) { window_add(NULL); }
static void on_refresh(void) { net_refresh(0, TRUE); window_shows_changed(); }

static GtkWidget *make_sidebar(void)
{
	GtkWidget *side = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	add_class(side, "g4-sidebar");
	add_class(side, "podcasts-sidebar");
	gtk_box_pack_start(GTK_BOX(side), g4_frame_lights_space(TOP_ROW), FALSE, FALSE, 0);
	search = gtk_search_entry_new();
	add_class(search, "search");
	gtk_entry_set_placeholder_text(GTK_ENTRY(search), _("Search"));
	gtk_entry_set_width_chars(GTK_ENTRY(search), 12);
	g_signal_connect(search, "search-changed", G_CALLBACK(on_search), NULL);
	g_signal_connect(search, "changed", G_CALLBACK(on_typed), NULL);
	gtk_box_pack_start(GTK_BOX(side), search, FALSE, FALSE, 0);
	sidebar = gtk_list_box_new();
	for (int i = 0; i < (net_can_search() ? P_COUNT : P_FIND); i++) {
		GtkWidget *h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8), *l = gtk_label_new(_(PAGES[i].title));
		gtk_box_pack_start(GTK_BOX(h), icon(PAGES[i].glyph, 14), FALSE, FALSE, 0);
		gtk_box_pack_start(GTK_BOX(h), l, FALSE, FALSE, 0);
		gtk_container_add(GTK_CONTAINER(sidebar), h);
	}
	g_signal_connect(sidebar, "row-selected", G_CALLBACK(on_side), NULL);
	g_signal_connect(sidebar, "row-activated", G_CALLBACK(on_side_again), NULL);
	gtk_box_pack_start(GTK_BOX(side), sidebar, TRUE, TRUE, 0);
	GtkWidget *foot = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
	add_class(foot, "g4-sidebar-footer");
	GtkWidget *add = g4_glyph_button("add", 12, on_add), *again = g4_glyph_button("forward", 13, on_refresh);
	gtk_widget_set_tooltip_text(add, _("Add a Show by Its Address"));
	gtk_widget_set_tooltip_text(again, _("Look for New Episodes"));
	gtk_box_pack_start(GTK_BOX(foot), add, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(foot), again, FALSE, FALSE, 0);
	status = gtk_label_new("");
	add_class(status, "status");
	gtk_label_set_ellipsize(GTK_LABEL(status), PANGO_ELLIPSIZE_END);
	gtk_label_set_xalign(GTK_LABEL(status), 0);
	gtk_box_pack_start(GTK_BOX(foot), status, TRUE, TRUE, 4);
	gtk_box_pack_start(GTK_BOX(side), foot, FALSE, FALSE, 0);
	return side;
}

/* ---- The window itself ---- */

static const char CSS[] =
	".g4-podcasts, .g4-podcasts label, .g4-podcasts entry, .g4-podcasts button, .g4-podcasts treeview, .g4-podcasts textview,"
	" .g4-podcasts iconview, .g4-podcasts menuitem { font-family: Inter; }"
	".g4-podcasts .podcasts-toolbar { min-height: 52px; padding: 0 12px; }"
	".g4-podcasts button.transport, .g4-podcasts button.transport:hover, .g4-podcasts button.transport:backdrop { padding: 0 3px;"
	"  min-height: 0; min-width: 0; color: alpha(@g4_text, 0.82); background: none; border-color: transparent; box-shadow: none; }"
	".g4-podcasts button.transport:active { color: @g4_text; }"
	".g4-podcasts button.transport:backdrop { color: alpha(@g4_text, 0.55); }"
	".g4-podcasts button.transport.on { color: @g4_accent; }"
	".g4-podcasts .podcasts-toolbar button.speed, .g4-podcasts .podcasts-toolbar button.speed:backdrop { padding: 0 6px; min-width: 34px;"
	"  background: none; border-color: transparent; box-shadow: none; }"
	".g4-podcasts button.speed label { font-size: 9.75pt; font-weight: 600; color: alpha(@g4_text, 0.82); }"
	".g4-podcasts .podcasts-toolbar scale { padding: 0; margin: 0 2px; }"
	".g4-podcasts .podcasts-toolbar scale trough { min-height: 3px; background-color: alpha(@g4_text, 0.18); border: none; }"
	".g4-podcasts .podcasts-toolbar scale highlight { background-color: alpha(@g4_text, 0.55); border: none; }"
	".g4-podcasts .podcasts-toolbar scale slider { min-width: 13px; min-height: 13px; margin: -6px; border-radius: 7px; }"
	".g4-podcasts .podcasts-sidebar { min-width: 180px; }"
	".g4-podcasts .podcasts-sidebar entry.search { margin: 0 10px 10px 10px; }"
	".g4-podcasts .podcasts-sidebar row { min-height: 28px; }"
	".g4-podcasts .g4-sidebar-footer .status { font-size: 8.25pt; color: @g4_text_secondary; }"
	".g4-podcasts .page-title { padding: 16px 20px 10px 20px; }"
	".g4-podcasts .show-head { padding: 10px 16px 12px 16px; border-bottom: 1px solid @g4_separator; }"
	".g4-podcasts .show-title { font-size: 13.5pt; font-weight: 700; }"
	".g4-podcasts .show-author { font-size: 9.75pt; color: @g4_accent; }"
	".g4-podcasts .trouble { font-size: 9.75pt; color: @g4_destructive; }"
	".g4-podcasts button.back, .g4-podcasts button.back:backdrop { padding: 0; min-height: 0; border-color: transparent; background: none;"
	"  box-shadow: none; }"
	".g4-podcasts button.back label { color: @g4_accent; font-size: 9.75pt; }"
	".g4-podcasts button.pill, .g4-podcasts button.pill:backdrop { padding: 3px 12px; min-height: 20px; border-radius: 6px; border: none;"
	"  box-shadow: none; background-color: alpha(@g4_text, 0.07); }"
	".g4-podcasts button.pill:hover { background-color: alpha(@g4_text, 0.11); }"
	".g4-podcasts button.pill:active { background-color: alpha(@g4_text, 0.16); }"
	".g4-podcasts button.pill label { color: @g4_accent; font-weight: 600; font-size: 9.75pt; }"
	".g4-podcasts button.pill:disabled label { opacity: 0.4; }"
	".g4-podcasts .episode-head { padding: 16px 18px 12px 20px; border-bottom: 1px solid @g4_separator; }"
	".g4-podcasts .episode-title { font-size: 12.75pt; font-weight: 700; }"
	".g4-podcasts .ask { padding: 8px 18px 8px 20px; border-bottom: 1px solid @g4_separator; }"
	".g4-podcasts .ask label { font-size: 9pt; }"
	".g4-podcasts textview { font-size: 9.75pt; }"
	".g4-podcasts paned > separator { background: @g4_separator; min-width: 1px; }"
	".g4-podcasts .found { padding: 10px 20px; }"
	".g4-podcasts .found-title { font-weight: 600; font-size: 10.5pt; }"
	".g4-podcasts .empty .big { font-size: 15pt; font-weight: 600; }"
	".g4-podcasts .sheet-title { font-weight: 700; font-size: 10.5pt; }"
	".g4-podcasts scrolledwindow, .g4-podcasts viewport { border: none; }";

static gboolean on_state(GtkWidget *w, GdkEventWindowState *e, gpointer u)
{
	(void)w; (void)u;
	gboolean now = !(e->new_window_state & (GDK_WINDOW_STATE_ICONIFIED | GDK_WINDOW_STATE_WITHDRAWN));
	if (now != seen) {
		seen = now;
		player_library_changed();        /* (its timers) */
		if (seen)
			window_tick();
	}
	return FALSE;
}

static void on_volume(GtkRange *r, gpointer u)
{
	(void)u;
	player_set_volume(gtk_range_get_value(r));
}

static void on_play(void)
{
	if (!playing && !store_queue_first(db) && list_selected() && page != P_SHOWS && page != P_FIND)
		player_play(list_selected(), -1);
	else
		player_toggle();
}

static void on_skip_back(void) { player_skip(-setting("back", 15)); }
static void on_skip_on(void) { player_skip(setting("forward", 30)); }

static gboolean on_delete(GtkWidget *w, GdkEvent *e, gpointer u)
{
	(void)e; (void)u;
	int W, H;
	gtk_window_get_size(GTK_WINDOW(w), &W, &H);
	set_setting("width", W);
	set_setting("height", H);
	return FALSE;
}

static void on_gone(GtkWidget *w, gpointer u)
{
	(void)w; (void)u;
	set_setting("page", page == P_SHOW ? P_SHOWS : (int)page);
	if (message_timer)
		g_source_remove(message_timer);
	message_timer = 0;
	if (fill_timer)
		g_source_remove(fill_timer);
	fill_timer = 0;
	app_window = panel = sleep_btn = NULL;
	player_shutdown();
	net_stop();
	save_settings();
}

static void on_look(GtkSettings *s, GParamSpec *p, gpointer u)
{
	(void)s; (void)p; (void)u;
	if (app_window) {
		list_theme_changed();
		gtk_widget_queue_draw(app_window);
	}
}

static void colour_fallback(void)
{
	for (const char *const *d = g_get_system_data_dirs(); *d; d++) {
		g_autofree char *f = g_build_filename(*d, "themes", "G4", "gtk-3.0", "colors-light.css", NULL);
		if (!g_file_test(f, G_FILE_TEST_EXISTS))
			continue;
		g_autoptr(GtkCssProvider) p = gtk_css_provider_new();
		if (gtk_css_provider_load_from_path(p, f, NULL))
			gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(p),
								  GTK_STYLE_PROVIDER_PRIORITY_FALLBACK);
		return;
	}
}

void window_new(GtkApplication *app)
{
	g4_glyph_more = glyphs;
	colour_fallback();
	g_autoptr(GtkCssProvider) css = gtk_css_provider_new();
	gtk_css_provider_load_from_data(css, CSS, -1, NULL);
	gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);

	app_window = gtk_application_window_new(app);
	gtk_window_set_title(GTK_WINDOW(app_window), _(APP_NAME));
	gtk_window_set_role(GTK_WINDOW(app_window), "g4-podcasts");
	gtk_window_set_icon_name(GTK_WINDOW(app_window), "g4-podcasts");
	gtk_window_set_default_size(GTK_WINDOW(app_window), MAX(720, setting("width", 960)), MAX(440, setting("height", 640)));
	gtk_window_set_position(GTK_WINDOW(app_window), GTK_WIN_POS_CENTER);
	add_class(app_window, "g4-podcasts");
	g_signal_connect(app_window, "window-state-event", G_CALLBACK(on_state), NULL);
	g_signal_connect(app_window, "delete-event", G_CALLBACK(on_delete), NULL);
	g_signal_connect(app_window, "destroy", G_CALLBACK(on_gone), NULL);
	g_signal_connect(gtk_settings_get_default(), "notify::gtk-color-scheme", G_CALLBACK(on_look), NULL);
	g_signal_connect(gtk_settings_get_default(), "notify::gtk-theme-name", G_CALLBACK(on_look), NULL);

	GtkWidget *outer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0), *column = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	gtk_container_add(GTK_CONTAINER(app_window), outer);
	GtkWidget *side = make_sidebar();
	gtk_box_pack_start(GTK_BOX(outer), side, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(outer), column, TRUE, TRUE, 0);

	GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	add_class(top, "g4-toolbar");
	add_class(top, "podcasts-toolbar");
	GtkWidget *back = g4_glyph_button("back", 17, on_skip_back), *on = g4_glyph_button("forward", 17, on_skip_on);
	play_btn = g4_glyph_button("play", 20, on_play);
	gtk_widget_set_tooltip_text(back, _("Skip Back"));
	gtk_widget_set_tooltip_text(on, _("Skip Forward"));
	gtk_box_pack_start(GTK_BOX(top), back, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(top), play_btn, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(top), on, FALSE, FALSE, 0);
	panel = g4_panel_new(&PANEL);
	gtk_box_set_center_widget(GTK_BOX(top), panel);
	volume = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, 1, 0.02);
	gtk_scale_set_draw_value(GTK_SCALE(volume), FALSE);
	gtk_widget_set_size_request(volume, 76, -1);
	gtk_widget_set_can_focus(volume, FALSE);
	gtk_widget_set_tooltip_text(volume, _("Volume"));
	gtk_range_set_value(GTK_RANGE(volume), player_volume());
	g_signal_connect(volume, "value-changed", G_CALLBACK(on_volume), NULL);
	gtk_box_pack_end(GTK_BOX(top), volume, FALSE, FALSE, 0);
	gtk_box_pack_end(GTK_BOX(top), icon("speaker", 14), FALSE, FALSE, 0);
	sleep_btn = g4_glyph_button("moon", 15, on_sleep_clicked);
	gtk_box_pack_end(GTK_BOX(top), sleep_btn, FALSE, FALSE, 2);
	speed_btn = gtk_button_new();
	speed_label = gtk_label_new("1×");
	gtk_container_add(GTK_CONTAINER(speed_btn), speed_label);
	add_class(speed_btn, "speed");
	add_class(speed_btn, "flat");
	gtk_widget_set_valign(speed_btn, GTK_ALIGN_CENTER);
	gtk_widget_set_can_focus(speed_btn, FALSE);
	gtk_widget_set_tooltip_text(speed_btn, _("Speed"));
	g_signal_connect(speed_btn, "clicked", G_CALLBACK((void (*)(void))on_speed_clicked), NULL);
	gtk_box_pack_end(GTK_BOX(top), speed_btn, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(column), top, FALSE, FALSE, 0);

	stack = gtk_stack_new();
	add_class(stack, "g4-content");
	gtk_stack_set_transition_type(GTK_STACK(stack), GTK_STACK_TRANSITION_TYPE_NONE);
	gtk_stack_add_named(GTK_STACK(stack), list_new(), "list");
	gtk_stack_add_named(GTK_STACK(stack), make_shows(), "shows");
	gtk_stack_add_named(GTK_STACK(stack), make_find(), "find");
	gtk_box_pack_start(GTK_BOX(column), stack, TRUE, TRUE, 0);

	g4_glass_attach(GTK_WINDOW(app_window), side);
	g4_frame_integrate(GTK_WINDOW(app_window), side, TOP_ROW);
	gtk_widget_show_all(app_window);

	g_autoptr(GPtrArray) all = store_shows(db);
	window_go(all->len ? PAGES[CLAMP(setting("page", P_LATEST), 0, P_QUEUE)].name : "shows");
	window_playing_changed();
}
