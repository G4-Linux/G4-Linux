/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * g4-podcasts: Podcasts, G4 Linux's podcast player: your shows, their newest episodes, Up Next, and downloads for
 * when you're offline; it goes on from where you stopped, at the speed you like.
 *
 *   g4-podcasts [ADDRESS|FILE.opml]    a show's address asks to add it; a list (OPML), to import it
 *
 * Settings in ~/.config/g4linux/podcasts.conf. For the tests: G4_PODCASTS_SINK (a GStreamer sink),
 * G4_PODCASTS_DIRECTORY (another directory's address), G4_PODCASTS_NO_UNIQUE=1 (a copy of its own).
 */
#include "podcasts.h"
#include "g4menu.h"
#include "g4save.h"
#include <gst/gst.h>
#include <libxml/parser.h>

GKeyFile *settings;
static char *wanted;                     /* an address or a file it was started with */

static char *settings_file(void)
{
	return g_build_filename(g_get_user_config_dir(), "g4linux", "podcasts.conf", NULL);
}

int setting(const char *key, int otherwise)
{
	return g_key_file_has_key(settings, "Podcasts", key, NULL) ? g_key_file_get_integer(settings, "Podcasts", key, NULL) : otherwise;
}

void set_setting(const char *key, int v)
{
	g_key_file_set_integer(settings, "Podcasts", key, v);
}

void save_settings(void)
{
	g_autofree char *f = settings_file(), *dir = g_path_get_dirname(f), *d = g_key_file_to_data(settings, NULL, NULL);
	g_autoptr(GError) e = NULL;
	g_mkdir_with_parents(dir, 0700);
	if (!g4_save_data(f, d, -1, &e))
		g_printerr("g4-podcasts: the settings weren't saved: %s\n", e->message);
}

/* ---- The menu bar ---- */

#define ACTION(name, ...) \
	static void a_##name(GSimpleAction *a, GVariant *v, gpointer u) { (void)a; (void)v; (void)u; __VA_ARGS__; }
/* (one that's about the episode chosen) */
#define CHOSEN(name, ...) ACTION(name, gint64 id = window_chosen(); if (id) { __VA_ARGS__; })

ACTION(prefs, window_preferences())
ACTION(close, if (app_window) gtk_window_close(GTK_WINDOW(app_window)))
ACTION(add, window_add(NULL))
ACTION(import, window_import(NULL))
ACTION(export, window_export())
ACTION(refresh, net_refresh(window_show(), TRUE); window_shows_changed())
ACTION(remove_show, if (window_show()) window_unsubscribe(window_show()))
ACTION(find, window_find())
ACTION(back, window_back())
ACTION(play, if (playing) player_toggle(); else { gint64 id = window_chosen(); if (id) do_play(id); })
ACTION(next, player_next())
ACTION(skip_back, player_skip(-setting("back", 15)))
ACTION(skip_on, player_skip(setting("forward", 30)))
ACTION(chapter_next, player_chapter_step(1))
ACTION(chapter_back, player_chapter_step(-1))
ACTION(faster, player_set_rate(player_rate() < 1 ? 1 : player_rate() + 0.25))
ACTION(slower, player_set_rate(player_rate() <= 1 ? 0.8 : player_rate() - 0.25))
ACTION(louder, player_set_volume(player_volume() + 0.08); window_playing_changed())
ACTION(quieter, player_set_volume(player_volume() - 0.08); window_playing_changed())
ACTION(current, if (playing) { gint64 id = playing->id; window_open_show(playing->show); list_select(id); })
CHOSEN(play_next, do_queue(id, TRUE))
CHOSEN(play_later, do_queue(id, FALSE))
CHOSEN(download, do_download(id))
CHOSEN(undownload, do_remove_download(id))
CHOSEN(played, do_played(id))

static void a_view(GSimpleAction *a, GVariant *v, gpointer u)
{
	(void)a; (void)u;
	window_go(g_variant_get_string(v, NULL));
}

static void a_sleep(GSimpleAction *a, GVariant *v, gpointer u)
{
	(void)a; (void)u;
	player_sleep(g_variant_get_int32(v));
}

static const GActionEntry actions[] = {
	{"preferences", a_prefs, NULL, NULL, NULL, {0}}, {"close", a_close, NULL, NULL, NULL, {0}},
	{"add", a_add, NULL, NULL, NULL, {0}}, {"import", a_import, NULL, NULL, NULL, {0}}, {"export", a_export, NULL, NULL, NULL, {0}},
	{"refresh", a_refresh, NULL, NULL, NULL, {0}}, {"remove-show", a_remove_show, NULL, NULL, NULL, {0}},
	{"find", a_find, NULL, NULL, NULL, {0}}, {"back", a_back, NULL, NULL, NULL, {0}}, {"play", a_play, NULL, NULL, NULL, {0}},
	{"next", a_next, NULL, NULL, NULL, {0}}, {"skip-back", a_skip_back, NULL, NULL, NULL, {0}},
	{"skip-forward", a_skip_on, NULL, NULL, NULL, {0}}, {"next-chapter", a_chapter_next, NULL, NULL, NULL, {0}},
	{"previous-chapter", a_chapter_back, NULL, NULL, NULL, {0}}, {"faster", a_faster, NULL, NULL, NULL, {0}},
	{"slower", a_slower, NULL, NULL, NULL, {0}}, {"louder", a_louder, NULL, NULL, NULL, {0}},
	{"quieter", a_quieter, NULL, NULL, NULL, {0}}, {"current", a_current, NULL, NULL, NULL, {0}},
	{"play-next", a_play_next, NULL, NULL, NULL, {0}}, {"play-later", a_play_later, NULL, NULL, NULL, {0}},
	{"download", a_download, NULL, NULL, NULL, {0}}, {"remove-download", a_undownload, NULL, NULL, NULL, {0}},
	{"played", a_played, NULL, NULL, NULL, {0}}, {"view", NULL, "s", "'latest'", a_view, {0}}, {"sleep", a_sleep, "i", NULL, NULL, {0}},
};

static const G4Menu menu[] = {
	{"Podcasts", NULL, NULL},
	{"Preferences…", "app.preferences", "<Primary>comma"}, {"-", NULL, NULL},
	{"Hide Podcasts", "app.hide", "<Primary>h"}, {"-", NULL, NULL}, {"Quit Podcasts", "app.quit", "<Primary>q"},
	{"File", NULL, NULL},
	{"Add a Show by Address…", "app.add", "<Primary>n"}, {"Look for New Episodes", "app.refresh", "<Primary>r"}, {"-", NULL, NULL},
	{"Import Shows…", "app.import", NULL}, {"Export Shows…", "app.export", NULL}, {"-", NULL, NULL},
	{"Remove Show…", "app.remove-show", NULL}, {"-", NULL, NULL}, {"Close", "app.close", "<Primary>w"},
	{"Edit", NULL, NULL},
	{"Cut", "app.cut", "<Primary>x"}, {"Copy", "app.copy", "<Primary>c"}, {"Paste", "app.paste", "<Primary>v"},
	{"Select All", "app.select-all", "<Primary>a"}, {"-", NULL, NULL}, {"Find", "app.find", "<Primary>f"},
	{"Episode", NULL, NULL},
	{"Play Next", "app.play-next", "<Primary><Shift>u"}, {"Play Later", "app.play-later", "<Primary>u"}, {"-", NULL, NULL},
	{"Download", "app.download", "<Primary>d"}, {"Remove Download", "app.remove-download", NULL}, {"-", NULL, NULL},
	{"Played", "app.played", "<Primary><Shift>m"},
	{"View", NULL, NULL},
	{"Latest Episodes", "app.view::latest", "<Primary>1"}, {"Shows", "app.view::shows", "<Primary>2"},
	{"Downloaded", "app.view::downloaded", "<Primary>3"}, {"Up Next", "app.view::queue", "<Primary>4"},
	{"Find Shows", "app.view::find", "<Primary>5"}, {"-", NULL, NULL}, {"Back", "app.back", "<Primary>bracketleft"},
	{"Controls", NULL, NULL},
	{"Play", "app.play", "space"}, {"Skip Forward", "app.skip-forward", "<Primary>Right"},
	{"Skip Back", "app.skip-back", "<Primary>Left"}, {"Next in Up Next", "app.next", NULL}, {"-", NULL, NULL},
	{"Next Chapter", "app.next-chapter", "<Primary><Shift>Right"},
	{"Previous Chapter", "app.previous-chapter", "<Primary><Shift>Left"},
	{"Show Current Episode", "app.current", "<Primary>l"}, {"-", NULL, NULL},
	{"Faster", "app.faster", "<Primary>plus"}, {"Slower", "app.slower", "<Primary>minus"},
	{"{Sleep Timer", NULL, NULL},
	{"Off", "app.sleep(0)", NULL}, {"In 15 Minutes", "app.sleep(15)", NULL}, {"In 30 Minutes", "app.sleep(30)", NULL},
	{"In 1 Hour", "app.sleep(60)", NULL}, {"When This Episode Ends", "app.sleep(-1)", NULL},
	{"}", NULL, NULL}, {"-", NULL, NULL},
	{"Increase Volume", "app.louder", "<Primary>Up"}, {"Decrease Volume", "app.quieter", "<Primary>Down"},
};

/* Keys without Command, which a field with the focus would want */
static gboolean on_key(GtkWidget *w, GdkEventKey *e, gpointer u)
{
	(void)u;
	GtkWidget *f = gtk_window_get_focus(GTK_WINDOW(w));
	guint mods = e->state & gtk_accelerator_get_default_mod_mask();
	if (f && GTK_IS_EDITABLE(f)) {
		if (e->keyval == GDK_KEY_Escape && !mods) {
			gtk_entry_set_text(GTK_ENTRY(f), "");
			return TRUE;
		}
		return FALSE;
	}
	if (mods == GDK_CONTROL_MASK || mods == GDK_SUPER_MASK) {
		if (e->keyval == GDK_KEY_equal) {
			a_faster(NULL, NULL, NULL);      /* (Command and + without Shift) */
			return TRUE;
		}
		return FALSE;
	}
	if (mods)
		return FALSE;
	if (e->keyval == GDK_KEY_space) {
		a_play(NULL, NULL, NULL);
		return TRUE;
	}
	if (e->keyval == GDK_KEY_Escape && window_show()) {
		window_back();
		return TRUE;
	}
	return FALSE;
}

/* ---- Starting ---- */

static void take_wanted(void)
{
	g_autofree char *w = g_steal_pointer(&wanted);
	if (!w || !app_window)
		return;
	g_autofree char *file = g_str_has_prefix(w, "file:") ? g_filename_from_uri(w, NULL, NULL) : NULL;
	if (file)
		window_import(file);
	else
		window_add(w);
}

static void activate(GApplication *a, gpointer u)
{
	(void)u;
	if (app_window) {
		gtk_window_present(GTK_WINDOW(app_window));
		take_wanted();
		return;
	}
	g_autoptr(GError) e = NULL;
	db = store_open(&e);
	if (!db) {
		GtkWidget *d = gtk_message_dialog_new(NULL, 0, GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE, _("Podcasts can't open its list of shows"));
		gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", e->message);
		gtk_dialog_run(GTK_DIALOG(d));
		gtk_widget_destroy(d);
		return;
	}
	g_action_map_add_action_entries(G_ACTION_MAP(a), actions, G_N_ELEMENTS(actions), NULL);
	/* (without a directory to search there's no Find Shows) */
	static G4Menu shown[G_N_ELEMENTS(menu)];
	int n = 0;
	for (guint i = 0; i < G_N_ELEMENTS(menu); i++)
		if (net_can_search() || g_strcmp0(menu[i].action, "app.view::find"))
			shown[n++] = menu[i];
	g4_menus_set(GTK_APPLICATION(a), shown, n);
	net_start();
	player_init();
	window_new(GTK_APPLICATION(a));
	g_signal_connect(app_window, "key-press-event", G_CALLBACK(on_key), NULL);
	store_clean(db, (gint64)setting("limit-mb", 2000) * 1000000, setting("clean-days", 1), 0, playing ? playing->id : 0);
	net_refresh(0, FALSE);
	take_wanted();
}

static void open_cb(GApplication *a, GFile **files, int n, const char *hint, gpointer u)
{
	(void)hint;
	if (n > 0) {
		g_free(wanted);
		wanted = g_file_get_uri(files[0]);
	}
	activate(a, u);
}

int main(int argc, char **argv)
{
	g4_tr_init();
	g_set_prgname("g4-podcasts");
	g_set_application_name(APP_NAME);
	gdk_set_program_class(APP_NAME);
	gdk_set_allowed_backends("x11");
	xmlInitParser();                 /* (before any thread uses it) */
	settings = g_key_file_new();
	g_autofree char *sf = settings_file();
	g_key_file_load_from_file(settings, sf, G_KEY_FILE_KEEP_COMMENTS, NULL);
	GtkApplication *app = gtk_application_new(APP_ID, G_APPLICATION_HANDLES_OPEN |
						  (g_getenv("G4_PODCASTS_NO_UNIQUE") ? G_APPLICATION_NON_UNIQUE : 0));
	g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
	g_signal_connect(app, "open", G_CALLBACK(open_cb), NULL);
	int r = g_application_run(G_APPLICATION(app), argc, argv);
	g_object_unref(app);
	store_close(db);
	g_key_file_free(settings);
	return r;
}
