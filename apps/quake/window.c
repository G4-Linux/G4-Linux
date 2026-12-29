/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The few words of g4-quake, g4-quake2 and g4-quake3 (GAME=1, 2, 3): how the full game gets here, and why something doesn't start. The
 * launcher (main.c) starts it; most people never see it.
 *
 *   --add              how the full game gets here; opens its folder
 *   --hint             a notification, once: that it can
 *   --some FILES, --update FILES, --missing, --no-3d */
#include "g4tr.h"

#include <gtk/gtk.h>
#include <string.h>

#if GAME == 1
#define PROG "g4-quake"
#define NAME "Quake"
#define OWN "Quake"
#define FILES _("The full game's files are PAK0.PAK and PAK1.PAK, in the ID1 folder of your CD or of your copy from a shop.")
#elif GAME == 2
#define PROG "g4-quake2"
#define NAME "Quake II"
#define OWN "Quake II"
#define FILES _("The full game's file is pak0.pak, in the baseq2 folder of your CD or of your copy from a shop. Add pak1.pak and pak2.pak too: they're the game's last update.")
#else
#define PROG "g4-quake3"
#define NAME "Quake III Arena"
#define OWN "Quake III Arena"
#define FILES _("The full game's file is pak0.pk3, in the baseq3 folder of your CD or of your copy from a shop. Add pak1.pk3 to pak8.pk3 too: they're the game's last update, and it doesn't start without them.")
#endif

static void open_folder(void)
{
	g_autofree char *dir = g_build_filename(g_get_home_dir(), "Games", OWN, NULL);
	g_mkdir_with_parents(dir, 0755);
	const char *a[] = {"g4-files", dir, NULL};
	g_autoptr(GError) e = NULL;
	if (!g_spawn_async(NULL, (char **)a, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, &e)) {
		g_autofree char *uri = g_filename_to_uri(dir, NULL, NULL);
		gtk_show_uri_on_window(NULL, uri, GDK_CURRENT_TIME, NULL);
	}
}

static void say(const char *title, const char *text, gboolean folder)
{
	GtkWidget *d = gtk_message_dialog_new(NULL, 0, GTK_MESSAGE_INFO, GTK_BUTTONS_NONE, "%s", title);
	gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", text);
	if (folder)
		gtk_dialog_add_button(GTK_DIALOG(d), _("Open the Folder"), GTK_RESPONSE_APPLY);
	gtk_dialog_add_button(GTK_DIALOG(d), _("OK"), GTK_RESPONSE_OK);
	gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
	gtk_window_set_title(GTK_WINDOW(d), NAME);
	gtk_window_set_icon_name(GTK_WINDOW(d), PROG);
	gtk_window_set_position(GTK_WINDOW(d), GTK_WIN_POS_CENTER);
	if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_APPLY)
		open_folder();
	gtk_widget_destroy(d);
}

static int hint(void)
{
	g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
	if (!bus)
		return 0;
	g_autofree char *title = g_strdup_printf(/* TR: %s is a game */ _("Have the full %s?"), NAME);
	g_autofree char *text = g_strdup_printf(/* TR: %s is a game */ _("You can play it here too. Right-click %s in the Dock or in Launchpad and choose “Add the Full Game…”."), NAME);
	g_autoptr(GVariant) r = g_dbus_connection_call_sync(bus, "org.freedesktop.Notifications", "/org/freedesktop/Notifications", "org.freedesktop.Notifications", "Notify",
		g_variant_new("(susssasa{sv}i)", NAME, 0u, PROG, title, text, NULL, NULL, -1), NULL, G_DBUS_CALL_FLAGS_NONE, 3000, NULL, NULL);
	return 0;
}

int main(int argc, char **argv)
{
	g4_tr_init();
	const char *what = argc > 1 ? argv[1] : "--add", *files = argc > 2 ? argv[2] : "";
	if (!strcmp(what, "--hint"))
		return hint();
	g_set_prgname(PROG);
	gdk_set_program_class(PROG);
	gtk_init(&argc, &argv);
	g_autofree char *title = NULL, *text = NULL;
	if (!strcmp(what, "--some")) {
		title = g_strdup_printf(/* TR: the first %s is a game */ _("Your %s isn't complete yet"), NAME);
		text = g_strdup_printf(/* TR: the first %s is a list of files, the second a folder */ _("Still missing, or only partly copied: %s. Put it in the folder %s, beside the others. The free version starts now."), files, "Games/" OWN);
		say(title, text, TRUE);
	} else if (!strcmp(what, "--update")) {
		title = g_strdup_printf(_("Your %s is without its last update"), NAME);
		text = g_strdup_printf(_("It plays, but some of its faults were only mended by the update: %s. If you have them, put them beside the others. This is only said once."), files);
		say(title, text, FALSE);
	} else if (!strcmp(what, "--missing")) {
		title = g_strdup_printf(_("%s can't start"), NAME);
		say(title, _("Its files are missing, or the disk is full. If there's room, remove the game in the App Store and install it again: your saved games stay."), FALSE);
	} else if (!strcmp(what, "--no-3d")) {
		title = g_strdup_printf(_("%s needs 3D graphics"), NAME);
		say(title, _("It draws with the graphics chip, and that isn't possible on this computer, or not at the moment. Without it the game would be far too slow."), FALSE);
	} else {
		title = g_strdup_printf(_("Add the full %s"), NAME);
		text = g_strdup_printf(/* TR: the first %s says which files; the second is a folder */ _("%s\n\nCopy them to the folder %s, then start the game again. The free version stays where it is."), FILES, "Games/" OWN);
		say(title, text, TRUE);
	}
	return 0;
}
