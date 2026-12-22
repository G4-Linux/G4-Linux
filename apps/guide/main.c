/* SPDX-License-Identifier: GPL-2.0-or-later */
/* g4-guide: Guide, G4 Linux's user guide.
 *
 *   g4-guide [PAGE | PAGE#HEADING]     a page (the first, if none is given)
 *   g4-guide --for PROGRAM             the page about a program: "NAME Help" in every program's menus (g4menu.h)
 *   g4-guide --search WORDS            the pages with those words
 *
 * One window. It stays running a while after that's closed, as our other programs do, so the next Help is quick. */
#include "guide.h"
#include "linger.h"

#include <stdlib.h>
#include <string.h>
#include "g4tr.h"

GtkApplication *app;
gint64 app_started;

/* G4_GUIDE_TEST: steps for scripts/tests/guide.sh, one at a time (window_step), "key=<Primary>f", "dump=FILE", "quit" */
static char **steps;

static void press(const char *arg)
{
	guint key;
	GdkModifierType mods;
	GtkWindow *win = gtk_application_get_active_window(app);
	gtk_accelerator_parse(arg, &key, &mods);
	if (!win || !key)
		return;
	GdkEvent *e = gdk_event_new(GDK_KEY_PRESS);
	e->key.window = g_object_ref(gtk_widget_get_window(GTK_WIDGET(win)));
	e->key.time = GDK_CURRENT_TIME;
	e->key.keyval = key;
	e->key.state = mods;
	GdkKeymapKey *keys;
	int n;
	if (gdk_keymap_get_entries_for_keyval(gdk_keymap_get_for_display(gdk_display_get_default()), key, &keys, &n)) {
		e->key.hardware_keycode = (guint16)keys[0].keycode;
		g_free(keys);
	}
	gdk_event_set_device(e, gdk_seat_get_keyboard(gdk_display_get_default_seat(gdk_display_get_default())));
	gtk_main_do_event(e);
	gdk_event_free(e);
}

static gboolean step(gpointer u)
{
	static int at;
	(void)u;
	const char *s = steps[at++];
	if (!s) {
		g_printerr("g4-guide: test: finished\n");
		return G_SOURCE_REMOVE;
	}
	if (!strcmp(s, "quit"))
		g_application_quit(G_APPLICATION(app));
	else if (g_str_has_prefix(s, "key="))
		press(s + 4);
	else if (g_str_has_prefix(s, "dump=")) {
		g_autofree char *d = window_dump();
		g_file_set_contents(s + 5, d, -1, NULL);
	} else
		window_step(s);
	return G_SOURCE_CONTINUE;
}

static int on_command_line(GApplication *a, GApplicationCommandLine *cl, gpointer u)
{
	(void)a; (void)u;
	GVariantDict *o = g_application_command_line_get_options_dict(cl);
	const char *program = NULL, *search = NULL;
	g_auto(GStrv) pages = NULL;
	g_variant_dict_lookup(o, "for", "&s", &program);
	g_variant_dict_lookup(o, "search", "&s", &search);
	g_variant_dict_lookup(o, G_OPTION_REMAINING, "^as", &pages);
	if (search)
		window_search(search);
	else if (program)
		window_open_for(program);
	else
		window_open(pages ? pages[0] : NULL);
	if (g_getenv("G4_GUIDE_TEST") && !steps) {
		const char *ms = g_getenv("G4_GUIDE_TEST_MS");
		steps = g_strsplit(g_getenv("G4_GUIDE_TEST"), "|", -1);
		g_timeout_add_full(G_PRIORITY_LOW, ms ? (guint)atoi(ms) : 300, step, NULL, NULL);
	}
	return 0;
}

static gboolean have_session_bus(void)
{
	if (g_getenv("DBUS_SESSION_BUS_ADDRESS"))
		return TRUE;
	g_autofree char *bus = g_build_filename(g_get_user_runtime_dir(), "bus", NULL);
	return g_file_test(bus, G_FILE_TEST_EXISTS);
}

int main(int argc, char **argv)
{
	g4_tr_init();
	app_started = g_get_monotonic_time();
	g_set_prgname("g4-guide");
	g_set_application_name(_("Guide"));
	gdk_set_program_class("Guide");
	gtk_window_set_default_icon_name("g4-guide");
	gboolean unique = have_session_bus() && !g_getenv("G4_GUIDE_NO_UNIQUE");
	app = gtk_application_new(APP_ID, G_APPLICATION_HANDLES_COMMAND_LINE | (unique ? G_APPLICATION_DEFAULT_FLAGS : G_APPLICATION_NON_UNIQUE));
	static const GOptionEntry options[] = {
		{"for", 0, 0, G_OPTION_ARG_STRING, NULL, N_("Open the page about a program"), "PROGRAM"},
		{"search", 0, 0, G_OPTION_ARG_STRING, NULL, N_("Open the pages with these words"), "WORDS"},
		{G_OPTION_REMAINING, 0, 0, G_OPTION_ARG_STRING_ARRAY, NULL, NULL, "[PAGE]"}, {NULL, 0, 0, 0, NULL, NULL, NULL},
	};
	g_application_add_main_option_entries(G_APPLICATION(app), options);
	linger_install(app, NULL);
	g_signal_connect(app, "command-line", G_CALLBACK(on_command_line), NULL);
	int status = g_application_run(G_APPLICATION(app), argc, argv);
	g_object_unref(app);
	return status;
}
