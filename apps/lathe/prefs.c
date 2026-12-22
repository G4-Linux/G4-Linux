/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Lathe's preferences: ~/.config/g4linux/lathe.ini */
#include "lathe.h"

#include <string.h>
#include "g4tr.h"

Prefs prefs;

static char *ini(void) { return g_build_filename(g_get_user_config_dir(), "g4linux", "lathe.ini", NULL); }

static void get_int(GKeyFile *k, const char *key, int lo, int hi, int *out)
{
	GError *e = NULL;
	int v = g_key_file_get_integer(k, "Lathe", key, &e);
	if (!e && v >= lo && v <= hi)
		*out = v;
	g_clear_error(&e);
}

static void get_bool(GKeyFile *k, const char *key, gboolean *out)
{
	GError *e = NULL;
	gboolean v = g_key_file_get_boolean(k, "Lathe", key, &e);
	if (!e)
		*out = v;
	g_clear_error(&e);
}

void prefs_load(void)
{
	edit_look = (EditLook){g_strdup("JetBrains Mono"), 11, 4, TRUE, TRUE, TRUE, FALSE, TRUE};
	prefs = (Prefs){g_strdup(""), 960, 640, 210};
	g_autofree char *path = ini();
	g_autoptr(GKeyFile) k = g_key_file_new();
	if (!g_key_file_load_from_file(k, path, G_KEY_FILE_NONE, NULL))
		return;
	char *s = g_key_file_get_string(k, "Lathe", "font", NULL);
	if (s && *s) {
		g_free(edit_look.font);
		edit_look.font = s;
	} else {
		g_free(s);
	}
	get_int(k, "font-size", 6, 48, &edit_look.size);
	get_int(k, "tab-width", 1, 16, &edit_look.tab);
	get_bool(k, "line-numbers", &edit_look.numbers);
	get_bool(k, "close-brackets", &edit_look.pairs);
	get_bool(k, "folding", &edit_look.folding);
	get_bool(k, "spaces", &edit_look.spaces);
	get_bool(k, "wrap", &edit_look.wrap);
	get_int(k, "width", 400, 8000, &prefs.width);
	get_int(k, "height", 300, 8000, &prefs.height);
	get_int(k, "sidebar", 120, 1200, &prefs.side);
	s = g_key_file_get_string(k, "Lathe", "language-servers", NULL);
	if (s) {
		g_free(prefs.servers);
		prefs.servers = s;
	}
}

void prefs_save(void)
{
	g_autofree char *path = ini();
	g_autofree char *dir = g_path_get_dirname(path);
	g_mkdir_with_parents(dir, 0700);
	g_autoptr(GKeyFile) k = g_key_file_new();
	g_key_file_load_from_file(k, path, G_KEY_FILE_KEEP_COMMENTS, NULL);
	g_key_file_set_string(k, "Lathe", "font", edit_look.font);
	g_key_file_set_integer(k, "Lathe", "font-size", edit_look.size);
	g_key_file_set_integer(k, "Lathe", "tab-width", edit_look.tab);
	g_key_file_set_boolean(k, "Lathe", "line-numbers", edit_look.numbers);
	g_key_file_set_boolean(k, "Lathe", "close-brackets", edit_look.pairs);
	g_key_file_set_boolean(k, "Lathe", "folding", edit_look.folding);
	g_key_file_set_boolean(k, "Lathe", "spaces", edit_look.spaces);
	g_key_file_set_boolean(k, "Lathe", "wrap", edit_look.wrap);
	g_key_file_set_integer(k, "Lathe", "width", prefs.width);
	g_key_file_set_integer(k, "Lathe", "height", prefs.height);
	g_key_file_set_integer(k, "Lathe", "sidebar", prefs.side);
	g_key_file_set_string(k, "Lathe", "language-servers", prefs.servers);
	g_autoptr(GError) err = NULL;
	if (!g_key_file_save_to_file(k, path, &err))
		g_printerr("g4-lathe: can't keep the preferences: %s\n", err->message);
}

/* ---- The window ---- */

static GtkWidget *shown;

static void changed(void)
{
	prefs_save();
	edit_look_changed();
	wins_look();
	panel_look();
}

static void on_font(GtkFontButton *b, gpointer u)
{
	(void)u;
	PangoFontDescription *d = gtk_font_chooser_get_font_desc(GTK_FONT_CHOOSER(b));
	if (d && pango_font_description_get_family(d)) {
		g_free(edit_look.font);
		edit_look.font = g_strdup(pango_font_description_get_family(d));
		if (pango_font_description_get_size(d) > 0)
			edit_look.size = CLAMP(pango_font_description_get_size(d) / PANGO_SCALE, 6, 48);
		changed();
	}
	if (d)
		pango_font_description_free(d);
}

static void on_tab(GtkSpinButton *b, gpointer u)
{
	(void)u;
	edit_look.tab = gtk_spin_button_get_value_as_int(b);
	changed();
}

static void on_check(GtkToggleButton *b, gboolean *what)
{
	*what = gtk_toggle_button_get_active(b);
	changed();
}

static gboolean only_mono(const PangoFontFamily *f, const PangoFontFace *face, gpointer u)
{
	(void)face; (void)u;
	return pango_font_family_is_monospace((PangoFontFamily *)f);
}

/* The servers Lathe knows how to start, and the program each needs */
static const struct { const char *lang, *name, *cmd; } known[] = {
	{"c", N_("C and C++"), "clangd"}, {"python", "Python", "pylsp"}, {"rust", "Rust", "rust-analyzer"}, {"go", "Go", "gopls"},
	{"javascript", "JavaScript", "typescript-language-server --stdio"}, {"sh", "Shell", "bash-language-server start"},
};

static gboolean server_on(const char *lang)
{
	g_auto(GStrv) l = g_strsplit(prefs.servers, ";", -1);
	for (char **p = l; *p; p++)
		if (g_str_has_prefix(*p, lang) && (*p)[strlen(lang)] == '=')
			return TRUE;
	return FALSE;
}

static void on_server(GtkToggleButton *b, gpointer u)
{
	guint i = GPOINTER_TO_UINT(u);
	gboolean on = gtk_toggle_button_get_active(b);
	GString *s = g_string_new(NULL);
	g_auto(GStrv) l = g_strsplit(prefs.servers, ";", -1);
	g_autofree char *key = g_strconcat(known[i].lang, "=", NULL);
	for (char **p = l; *p; p++)
		if (**p && !g_str_has_prefix(*p, key))
			g_string_append_printf(s, "%s%s", s->len ? ";" : "", *p);
	if (on)
		g_string_append_printf(s, "%s%s%s", s->len ? ";" : "", key, known[i].cmd);
	g_free(prefs.servers);
	prefs.servers = g_string_free(s, FALSE);
	prefs_save();
}

static GtkWidget *row(GtkWidget *g, int *y, const char *label, GtkWidget *w)
{
	if (label) {
		GtkWidget *l = gtk_label_new(label);
		gtk_widget_set_halign(l, GTK_ALIGN_END);
		gtk_widget_set_valign(l, GTK_ALIGN_START);
		gtk_widget_set_margin_top(l, 3);
		gtk_grid_attach(GTK_GRID(g), l, 0, *y, 1, 1);
	}
	gtk_widget_set_halign(w, GTK_ALIGN_START);
	gtk_grid_attach(GTK_GRID(g), w, 1, (*y)++, 1, 1);
	return w;
}

static void check(GtkWidget *g, int *y, const char *label, const char *text, gboolean *what)
{
	GtkWidget *c = gtk_check_button_new_with_label(text);
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(c), *what);
	g_signal_connect(c, "toggled", G_CALLBACK(on_check), what);
	row(g, y, label, c);
}

void prefs_show(GtkWindow *parent)
{
	if (shown) {
		gtk_window_present(GTK_WINDOW(shown));
		return;
	}
	shown = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	GtkWindow *w = GTK_WINDOW(shown);
	gtk_window_set_title(w, _("Preferences"));
	gtk_window_set_resizable(w, FALSE);
	gtk_window_set_application(w, app);
	gtk_window_set_type_hint(w, GDK_WINDOW_TYPE_HINT_DIALOG);
	if (parent)
		gtk_window_set_transient_for(w, parent);
	g_signal_connect(w, "destroy", G_CALLBACK(gtk_widget_destroyed), &shown);

	GtkWidget *g = gtk_grid_new();
	gtk_grid_set_column_spacing(GTK_GRID(g), 10);
	gtk_grid_set_row_spacing(GTK_GRID(g), 8);
	gtk_container_set_border_width(GTK_CONTAINER(g), 22);
	int y = 0;
	g_autofree char *font = g_strdup_printf("%s %d", edit_look.font, edit_look.size);
	GtkWidget *f = gtk_font_button_new_with_font(font);
	gtk_font_chooser_set_filter_func(GTK_FONT_CHOOSER(f), only_mono, NULL, NULL);
	gtk_font_button_set_title(GTK_FONT_BUTTON(f), _("Editor Font"));
	g_signal_connect(f, "font-set", G_CALLBACK(on_font), NULL);
	row(g, &y, _("Font:"), f);
	GtkWidget *t = gtk_spin_button_new_with_range(1, 16, 1);
	gtk_spin_button_set_value(GTK_SPIN_BUTTON(t), edit_look.tab);
	g_signal_connect(t, "value-changed", G_CALLBACK(on_tab), NULL);
	row(g, &y, _("Tab width:"), t);
	check(g, &y, NULL, _("Indent new files with spaces"), &edit_look.spaces);
	check(g, &y, _("Show:"), _("Line numbers"), &edit_look.numbers);
	check(g, &y, NULL, _("Long lines wrapped to the window"), &edit_look.wrap);
	check(g, &y, NULL, _("Arrows to fold code"), &edit_look.folding);
	check(g, &y, _("Typing:"), _("Close brackets and quotes"), &edit_look.pairs);
	for (guint i = 0; i < G_N_ELEMENTS(known); i++) {
		g_auto(GStrv) argv = g_strsplit(known[i].cmd, " ", 2);
		g_autofree char *have = g_find_program_in_path(argv[0]);
		g_autofree char *text = /* TR: a language, and the program that knows it */
			g_strdup_printf(have ? _("%s, with %s") : _("%s, with %s (not installed)"), _(known[i].name), argv[0]);
		GtkWidget *c = gtk_check_button_new_with_label(text);
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(c), server_on(known[i].lang));
		gtk_widget_set_sensitive(c, have || server_on(known[i].lang));
		g_signal_connect(c, "toggled", G_CALLBACK(on_server), GUINT_TO_POINTER(i));
		row(g, &y, i ? NULL : _("Language servers:"), c);
	}
	GtkWidget *note = gtk_label_new(_("A language server suggests words, finds definitions and marks mistakes.\n"
					"It works from the next file you open, and needs memory of its own."));
	add_class(note, "g4-subtitle");
	gtk_label_set_xalign(GTK_LABEL(note), 0);
	row(g, &y, NULL, note);
	gtk_container_add(GTK_CONTAINER(w), g);
	gtk_widget_show_all(shown);
	gtk_window_present(w);
}
