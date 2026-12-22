/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Disk Utility: G4 Linux's disk tool.
 *
 *   g4-diskutil                  the window (one runs at a time; a second start shows it)
 *   g4-diskutil --erase-for-backups DEVICE IDENT
 *                                Backups asks: the Erase sheet with Linux (ext4) chosen, if DEVICE is still
 *                                the disk that IDENT says; in the one that's running, if one is
 *
 * For tests and screenshots:
 *   --select DEVICE              choose /dev/sdb1 (or DEVICE#fs: a disk's own file system)
 *                                (in the one that's open, if one is)
 *   --sheet NAME                 then open a task's sheet: erase, partition, firstaid, burn,
 *                                restore, info, newimage, newimage-folder, openimage
 *   --size WxH                   the window's size
 *   --write-icon FILE [SIZE]     write the program's icon as a PNG (128 pixels) and stop
 *
 * Everything that changes a disk asks first, in a sheet, and goes through udisks or the
 * helper, so polkit asks for the password. The disk G4 Linux is running from is never
 * changed (model.c locks it; the helper refuses it too). */
#include "diskutil.h"
#include <stdlib.h>
#include <string.h>

/* (in the theme's colours, g4_*: Light and Dark both) */
static const char *CSS =
	"window.g4-diskutil { background-color: @g4_window; }"
	".g4-diskutil label, .g4-diskutil button, .g4-diskutil entry, .g4-diskutil treeview, .g4-diskutil combobox {"
	"  font-family: Inter; font-size: 9.75pt; }"
	".g4-diskutil spinbutton { font-size: 9.75pt; }"
	".g4-diskutil label { color: @g4_text; }"
	".g4-diskutil label:disabled { color: @g4_text_disabled; }"
	/* The toolbar and sidebar are the theme's (.g4-toolbar, .g4-sidebar): each tool a button with its name below */
	".du-toolbar { padding: 6px 14px 5px; }"
	".du-toolbar button { min-height: 22px; min-width: 32px; padding: 0 7px; }"
	".g4-diskutil label.du-tool-label { font-size: 8.25pt; color: @g4_text_secondary; margin: 0 4px; }"
	".g4-diskutil label.du-tool-label:disabled { color: @g4_text_disabled; }"
	".du-sidebar treeview.view { padding: 4px 0; -GtkTreeView-vertical-separator: 2; }"
	".du-sidebar treeview.view.expander { color: @g4_text_secondary; }"
	/* The details */
	".du-pane, .du-pane viewport { background-color: @g4_window; }"
	".du-details { padding: 26px 34px 30px; }"
	".g4-diskutil label.du-empty { color: @g4_text_secondary; font-size: 10.5pt; }"
	".g4-diskutil label.du-title { font-size: 18pt; font-weight: 700; }"
	".g4-diskutil label.du-sub { color: @g4_text_secondary; font-size: 10.5pt; }"
	".g4-diskutil label.du-sub2 { color: @g4_text_secondary; font-size: 9pt; }"
	".du-capbox { border: 1px solid @g4_border; border-radius: 5px; background-color: transparent; }"
	".g4-diskutil label.du-cap { font-size: 15.75pt; font-weight: 300; color: @g4_text; padding: 4px 18px; }"
	".g4-diskutil label.du-capcap { font-size: 7.5pt; color: @g4_text_secondary; letter-spacing: 1px; }"
	".du-sep { background-color: @g4_separator; min-height: 1px; margin-top: 22px; }"
	".du-notice { background-color: @g4_warning_bg; border: 1px solid alpha(#f7821b, 0.45); border-radius: 6px; padding: 8px 12px; margin-top: 16px; color: @g4_text; }"
	".g4-diskutil .du-notice label { font-size: 9pt; color: @g4_text; }"
	".du-info { background-color: mix(@g4_window, @g4_content, 0.5); border: 1px solid @g4_border; border-radius: 5px; padding: 2px 0; }"
	".g4-diskutil label.du-key, .du-val { padding: 8px 14px; }"
	".du-cell { border-bottom: 1px solid @g4_separator; }"
	".du-vsep { background-color: @g4_separator; min-width: 1px; margin: 8px 0; }"
	/* (words on the accent: the rule for every label would make them dark) */
	".g4-diskutil button.suggested-action:not(:disabled) label, .g4-diskutil button.default:not(:disabled) label { color: @g4_on_accent; }"
	".g4-diskutil label.du-error, .du-val.du-error { color: @g4_destructive; }"
	/* Sheets: drop from under the toolbar, with a shadow; the window behind waits */
	".du-scrim { background-color: rgba(0,0,0,0.05); }"
	".du-sheet { background-color: @g4_window; border: 1px solid @g4_border; border-top-width: 0; border-radius: 0 0 9px 9px;"
	"  box-shadow: 0 12px 30px rgba(0,0,0,0.38), 0 0 0 1px rgba(0,0,0,0.04); padding: 20px 22px 16px; margin: 0 26px 34px; }"
	".g4-diskutil label.du-sheet-title { font-weight: 700; }"
	".g4-diskutil label.du-sheet-text { font-size: 9pt; }"
	".g4-diskutil label.du-sheet-note { font-size: 8.25pt; color: @g4_text_secondary; }"
	".g4-diskutil label.du-sheet-note.du-error { color: @g4_destructive; }"
	".du-log, .du-log textview, .du-log textview text { background-color: @g4_content; }"
	".du-log { border: 1px solid @g4_border; }"
	".du-log textview { font-family: monospace; font-size: 8.25pt; color: @g4_text; }"
	".g4-diskutil label.du-howto { background-color: @g4_content; border: 1px solid @g4_separator; border-radius: 6px; padding: 10px 12px; font-size: 9pt; }"
	".du-info-list { min-width: 420px; }"
	".g4-diskutil .du-info-list label.du-key, .g4-diskutil .du-info-list label.du-info-val { padding: 0; }"
	".g4-diskutil .du-info-list label.du-key { color: @g4_text_secondary; }"
	".g4-diskutil expander title label { font-size: 9pt; }";

static int width, height;       /* (--size) */
static GtkCssProvider *css;
static char *select_dev, *open_sheet;

static gboolean do_open_sheet(gpointer u)
{
	(void)u;
	test_reach("list");
#ifdef TEST_HOOKS
	if (g_strcmp0(g_getenv("G4_DISKUTIL_TEST_STOP"), "list") == 0)
		model_test_rebuild();   /* (from what udisks has told so far) */
#endif
	window_open_sheet(open_sheet);
	return G_SOURCE_REMOVE;
}

/* CSS, with every text size in it (px, or pt at 96 to the inch) as much larger as text_scale() says */
static void css_load(void)
{
	GString *o = g_string_new(NULL);
	const char *key = "font-size: ", *p = CSS, *f;
	while ((f = strstr(p, key))) {
		char *unit, n[G_ASCII_DTOSTR_BUF_SIZE];
		f += strlen(key);
		g_string_append_len(o, p, f - p);
		double size = g_ascii_strtod(f, &unit) * (g_str_has_prefix(unit, "pt") ? 96 / 72.0 : 1);
		g_string_append_printf(o, "%s%s", g_ascii_formatd(n, sizeof n, "%.2f", size * text_scale()), "px");
		p = unit + 2;
	}
	g_string_append(o, p);
	gtk_css_provider_load_from_data(css, o->str, -1, NULL);
	g_string_free(o, TRUE);
}

/* The window for that text: 900 x 580, and as much more as larger text needs, where the screen has the room. */
static void window_room(int *w, int *h)
{
	double k = text_scale();
	*w = (int)(900 * MAX(1, k / 1.3));
	*h = (int)(580 * (1 + 0.4 * (k - 1)));
	GdkMonitor *m = gdk_display_get_primary_monitor(gdk_display_get_default());
	if (m || (m = gdk_display_get_monitor(gdk_display_get_default(), 0))) {
		GdkRectangle r;
		gdk_monitor_get_workarea(m, &r);
		*w = CLAMP(r.width - 4, 900, *w);
		*h = CLAMP(r.height - 32, 580, *h);      /* (its title bar) */
	}
}

static gboolean theme_later(gpointer u)
{
	(void)u;
	window_theme_changed();
	return G_SOURCE_REMOVE;
}

/* The desktop turned Light or Dark: once GTK has the new theme, what Disk Utility draws itself follows. */
static void on_theme_changed(GObject *o, GParamSpec *ps, gpointer u)
{
	(void)o;
	(void)ps;
	(void)u;
	g_idle_add(theme_later, NULL);
}

/* Another text size in Settings, or another screen: less room, perhaps */
static void on_text_room(gpointer u)
{
	int w, h, now_w, now_h;
	text_scale_set();
	css_load();
	window_room(&w, &h);
	gtk_window_get_size(main_window(), &now_w, &now_h);
	if (now_w < w || now_h < h)
		gtk_window_resize(main_window(), MAX(w, now_w), MAX(h, now_h));
	on_theme_changed(NULL, NULL, u);
}

/* The G4 theme's colour names (g4_text, g4_accent...), for when another GTK theme is in use: the theme's own
 * colors-light.css at the lowest priority, so when G4 is the theme its colours (Light or Dark) always win. */
static void g4_colour_fallback(void)
{
	for (const char *const *d = g_get_system_data_dirs(); *d; d++) {
		char *f = g_build_filename(*d, "themes", "G4", "gtk-3.0", "colors-light.css", NULL);
		gboolean have = g_file_test(f, G_FILE_TEST_EXISTS);
		if (have) {
			GtkCssProvider *p = gtk_css_provider_new();
			if (gtk_css_provider_load_from_path(p, f, NULL))
				gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(p),
									  GTK_STYLE_PROVIDER_PRIORITY_FALLBACK);
			g_object_unref(p);
		}
		g_free(f);
		if (have)
			return;
	}
}

static void activate(GtkApplication *a, gpointer u)
{
	(void)a;
	(void)u;
	if (main_window()) {
		gtk_window_present(main_window());
		return;
	}
	gdk_set_program_class("Disk Utility");   /* WM_CLASS ("g4-diskutil", "Disk Utility"): the menu bar's name */
	g4_colour_fallback();
	text_scale_set();
	css = gtk_css_provider_new();
	css_load();
	gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(css),
						  GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
	g_signal_connect(gtk_settings_get_default(), "notify::gtk-theme-name", G_CALLBACK(on_theme_changed), NULL);
	g_signal_connect(gtk_settings_get_default(), "notify::gtk-color-scheme", G_CALLBACK(on_theme_changed), NULL);   /* (a switch, by libg4-appearance) */
	if (!width)
		window_room(&width, &height);
	window_new(width, height);
	g_signal_connect_swapped(gtk_settings_get_default(), "notify::gtk-xft-dpi", G_CALLBACK(on_text_room), NULL);
	g_signal_connect_swapped(gdk_screen_get_default(), "monitors-changed", G_CALLBACK(on_text_room), NULL);
	if (select_dev)
		window_select(select_dev);
	if (open_sheet)
		g_timeout_add(500, do_open_sheet, NULL);
}

/* The one that's running gets the words of a second start as well. */
static int on_command_line(GApplication *a, GApplicationCommandLine *c, gpointer u)
{
	int n;
	g_auto(GStrv) v = g_application_command_line_get_arguments(c, &n);
	activate(GTK_APPLICATION(a), u);
	if (n == 4 && !strcmp(v[1], "--erase-for-backups"))
		window_erase_for_backups(v[2], v[3]);
	return 0;
}

static int write_icon(const char *file, int size)
{
	cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
	cairo_t *cr = cairo_create(s);
	draw_app_icon(cr, size);
	cairo_destroy(cr);
	cairo_status_t st = cairo_surface_write_to_png(s, file);
	cairo_surface_destroy(s);
	if (st != CAIRO_STATUS_SUCCESS) {
		g_printerr("g4-diskutil: can't write %s: %s\n", file, cairo_status_to_string(st));
		return 1;
	}
	return 0;
}

/* If Disk Utility is open, the one that's open chooses the disk: a second start only shows its window. */
static void select_in_open_one(const char *device)
{
	g_autoptr(GDBusConnection) bus = g_getenv("G4_DISKUTIL_NO_UNIQUE") ? NULL : g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
	if (!bus)
		return;
	GVariantBuilder v;
	g_variant_builder_init(&v, G_VARIANT_TYPE("av"));
	g_variant_builder_add(&v, "v", g_variant_new_string(device));
	g_autoptr(GVariant) r = g_dbus_connection_call_sync(bus, "org.g4linux.DiskUtility", "/org/g4linux/DiskUtility", "org.gtk.Actions",
							    "Activate", g_variant_new("(sava{sv})", "select", &v, NULL), NULL,
							    G_DBUS_CALL_FLAGS_NO_AUTO_START, 5000, NULL, NULL);
}

int main(int argc, char **argv)
{
	int n = 1;
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--select") && i + 1 < argc)
			select_dev = argv[++i];
		else if (!strcmp(argv[i], "--sheet") && i + 1 < argc)
			open_sheet = argv[++i];
		else if (!strcmp(argv[i], "--size") && i + 1 < argc) {
			if (sscanf(argv[++i], "%dx%d", &width, &height) != 2 || width < 400 || height < 300) {
				g_printerr("g4-diskutil: --size wants WIDTHxHEIGHT\n");
				return 2;
			}
		} else if (!strcmp(argv[i], "--write-icon") && i + 1 < argc) {
			int size = i + 2 < argc ? atoi(argv[i + 2]) : 128;
			return write_icon(argv[i + 1], size > 0 ? size : 128);
		} else if (!strcmp(argv[i], "--help")) {
			g_print("usage: g4-diskutil [--select DEVICE] [--sheet NAME] [--size WxH] | --write-icon FILE [SIZE]\n");
			return 0;
		} else
			argv[n++] = argv[i];
	}
	argc = n;
	if (select_dev)
		select_in_open_one(select_dev);
	g_set_application_name("Disk Utility");
	g_set_prgname("g4-diskutil");
	gdk_set_program_class("Disk Utility");
	GApplicationFlags flags = g_getenv("G4_DISKUTIL_NO_UNIQUE") ? G_APPLICATION_NON_UNIQUE : (GApplicationFlags)0;
	flags |= G_APPLICATION_HANDLES_COMMAND_LINE;
	GtkApplication *app = gtk_application_new("org.g4linux.DiskUtility", flags);
	g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
	g_signal_connect(app, "command-line", G_CALLBACK(on_command_line), NULL);
	int r = g_application_run(G_APPLICATION(app), argc, argv);
	g_object_unref(app);
	return r;
}
