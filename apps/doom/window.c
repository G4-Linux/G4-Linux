/* SPDX-License-Identifier: GPL-2.0-or-later */
/* g4-doom-window: Doom's window, for somebody with games of their own, and its few words when something is missing. g4-doom starts it; with
 * nothing but the first episode there, nobody sees it.
 *
 *   --choose           every game on this Mac: Return or a double-click plays it
 *   --hint             a notification, once: how the full game gets here
 *   --missing WHAT, --needs WHAT, --not-doom FILE, --other-game FILE      why it doesn't start, and what to do */
#include "g4tr.h"
#include "wad.h"

#include <glib/gstdio.h>
#include <gtk/gtk.h>
#include <string.h>
#include <unistd.h>

#ifndef BINDIR
#define BINDIR "/usr/bin"
#endif

static GtkWidget *win, *list, *play_button;
static Wad all[WAD_MOST];
static int n_all;

static void start(char *const *files)
{
	char *a[70] = {BINDIR "/g4-doom", "--picked"};
	int n = 2;
	for (; *files && n < 69; files++)
		a[n++] = *files;
	a[n] = NULL;
	execv(a[0], a);
	g_printerr("g4-doom-window: %s can't be started\n", a[0]);
	exit(1);
}

static void say(const char *title, const char *text)
{
	GtkWidget *d = gtk_message_dialog_new(win ? GTK_WINDOW(win) : NULL, GTK_DIALOG_MODAL, GTK_MESSAGE_INFO, GTK_BUTTONS_OK, "%s", title);
	gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", text);
	gtk_window_set_title(GTK_WINDOW(d), _("Doom"));
	gtk_window_set_position(GTK_WINDOW(d), win ? GTK_WIN_POS_CENTER_ON_PARENT : GTK_WIN_POS_CENTER);
	gtk_dialog_run(GTK_DIALOG(d));
	gtk_widget_destroy(d);
}

/* ---- The list ---- */

static const char *about(const Wad *w)
{
	if (w->own)
		return NULL;
	return w->kind == WAD_SHAREWARE ? _("The first episode, free to play and to share") :
	       w->kind == WAD_FREEDOOM1 || w->kind == WAD_FREEDOOM2 ? _("A free game of its own, for Doom's engine") : NULL;
}

static void fill(void)
{
	gboolean full = FALSE;
	for (GtkListBoxRow *r; (r = gtk_list_box_get_row_at_index(GTK_LIST_BOX(list), 0));)
		gtk_widget_destroy(GTK_WIDGET(r));
	n_all = wad_find(all, WAD_MOST);
	for (int i = 0; i < n_all; i++)
		full |= all[i].own && (all[i].kind == WAD_DOOM || all[i].kind == WAD_ULTIMATE);
	for (int i = 0; i < n_all; i++) {
		const Wad *w = &all[i];
		/* (whoever has the whole of Doom has its first episode too) */
		if (w->kind == WAD_OTHER || (w->kind == WAD_SHAREWARE && full))
			continue;
		g_autofree char *file = g_path_get_basename(w->path), *shown = g_filename_display_name(file), *dir = g_path_get_dirname(w->path), *where = NULL;
		const char *home = g_get_home_dir();
		if (g_str_has_prefix(dir, home) && (dir[strlen(home)] == '/' || !dir[strlen(home)]))
			where = g_strconcat("~", dir + strlen(home), NULL);
		else
			where = g_strdup(dir);
		if (w->kind == WAD_ADDON && g_str_has_suffix(shown, "."))
			shown[strlen(shown) - 1] = 0;
		g_autofree char *under = about(w) ? g_strdup(about(w)) :
			w->kind == WAD_ADDON ? g_strdup_printf(/* TR: %s is a folder */ _("An add-on, in %s"), where) :
			g_strdup_printf(/* TR: the file's name, then its folder */ _("Your own: %1$s, in %2$s"), shown, where);
		GtkWidget *row = gtk_list_box_row_new(), *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12), *words = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
		GtkWidget *icon = gtk_image_new_from_icon_name(w->kind == WAD_FREEDOOM1 || w->kind == WAD_FREEDOOM2 || w->kind == WAD_FREEDM ? "g4-freedoom" : "g4-doom", GTK_ICON_SIZE_DND);
		gtk_image_set_pixel_size(GTK_IMAGE(icon), 40);
		GtkWidget *a = gtk_label_new(w->kind == WAD_ADDON ? shown : wad_titles[w->kind]), *b = gtk_label_new(under);
		PangoAttrList *bold = pango_attr_list_new();
		pango_attr_list_insert(bold, pango_attr_weight_new(PANGO_WEIGHT_BOLD));
		gtk_label_set_attributes(GTK_LABEL(a), bold);
		pango_attr_list_unref(bold);
		gtk_label_set_xalign(GTK_LABEL(a), 0);
		gtk_label_set_xalign(GTK_LABEL(b), 0);
		gtk_label_set_ellipsize(GTK_LABEL(a), PANGO_ELLIPSIZE_MIDDLE);
		gtk_label_set_ellipsize(GTK_LABEL(b), PANGO_ELLIPSIZE_MIDDLE);
		gtk_style_context_add_class(gtk_widget_get_style_context(b), "dim-label");
		gtk_box_pack_start(GTK_BOX(words), a, FALSE, FALSE, 0);
		gtk_box_pack_start(GTK_BOX(words), b, FALSE, FALSE, 0);
		gtk_widget_set_valign(words, GTK_ALIGN_CENTER);
		gtk_box_pack_start(GTK_BOX(box), icon, FALSE, FALSE, 0);
		gtk_box_pack_start(GTK_BOX(box), words, TRUE, TRUE, 0);
		gtk_container_set_border_width(GTK_CONTAINER(box), 8);
		gtk_container_add(GTK_CONTAINER(row), box);
		g_object_set_data(G_OBJECT(row), "wad", (gpointer)w);
		gtk_container_add(GTK_CONTAINER(list), row);
	}
	gtk_widget_show_all(list);
	GtkListBoxRow *r = gtk_list_box_get_row_at_index(GTK_LIST_BOX(list), 0);
	if (r)
		gtk_list_box_select_row(GTK_LIST_BOX(list), r);
	gtk_widget_set_sensitive(play_button, r != NULL);
}

static void play_row(GtkListBoxRow *r)
{
	const Wad *w = r ? g_object_get_data(G_OBJECT(r), "wad") : NULL;
	if (!w)
		return;
	if (w->kind == WAD_ADDON && !wad_base(all, n_all, w)) {
		say(_("This add-on needs the full game"), w->maps2 ? _("It was made for Doom II. Open your own DOOM2.WAD with Doom once, or get Freedoom from the App Store: it plays with that too.") :
			_("It was made for the full Doom. Open your own DOOM.WAD with Doom once, or get Freedoom from the App Store: it plays with that too."));
		return;
	}
	char *f[] = {(char *)w->path, NULL};
	start(f);
}
static void on_row(GtkListBox *l, GtkListBoxRow *r, gpointer d) { (void)l; (void)d; play_row(r); }
static void on_play(GtkButton *b, gpointer d) { (void)b; (void)d; play_row(gtk_list_box_get_selected_row(GTK_LIST_BOX(list))); }

/* ---- Games of their own ---- */

/* Files that were dropped here or chosen: from another disk they're copied to the Doom folder, since a CD or a stick goes away again. */
static void take(char **files)
{
	int games = 0, wrong = 0;
	g_autofree char *bad = NULL, *trouble = NULL;
	for (; *files; files++) {
		Wad w;
		GStatBuf a, h;
		WadKind k = wad_look(*files, &w);
		if (k == WAD_NOT || k == WAD_OTHER) {
			wrong++;
			g_free(bad);
			bad = g_filename_display_basename(*files);
			continue;
		}
		if (!g_stat(*files, &a) && !g_stat(g_get_home_dir(), &h) && a.st_dev != h.st_dev) {
			g_autofree char *name = g_path_get_basename(*files), *to = g_build_filename(wad_folder(), name, NULL);
			g_mkdir_with_parents(wad_folder(), 0755);
			g_autoptr(GFile) from = g_file_new_for_path(*files), dest = g_file_new_for_path(to);
			g_autoptr(GError) e = NULL;
			if (!g_file_copy(from, dest, G_FILE_COPY_NONE, NULL, NULL, NULL, &e) && !g_error_matches(e, G_IO_ERROR, G_IO_ERROR_EXISTS)) {
				g_free(trouble);
				trouble = g_strdup(e->message);
				continue;
			}
		} else
			wad_remember(*files);
		games++;
	}
	fill();
	if (trouble)
		say(_("The game couldn't be copied"), trouble);
	else if (wrong && !games) {
		g_autofree char *t = g_strdup_printf(_("“%s” isn't a Doom game"), bad);
		say(t, _("Doom's games are files that end in .WAD, such as DOOM.WAD or DOOM2.WAD."));
	}
}

static void on_drop(GtkWidget *w, GdkDragContext *c, int x, int y, GtkSelectionData *s, guint info, guint t, gpointer d)
{
	(void)w; (void)x; (void)y; (void)info; (void)d;
	g_auto(GStrv) uris = gtk_selection_data_get_uris(s);
	g_autoptr(GPtrArray) f = g_ptr_array_new_with_free_func(g_free);
	for (char **u = uris; u && *u; u++) {
		char *p = g_filename_from_uri(*u, NULL, NULL);
		if (p)
			g_ptr_array_add(f, p);
	}
	gtk_drag_finish(c, f->len > 0, FALSE, t);
	g_ptr_array_add(f, NULL);
	take((char **)f->pdata);
}

static void on_add(GtkButton *b, gpointer d)
{
	(void)b; (void)d;
	GtkWidget *c = gtk_file_chooser_dialog_new(_("Add a Game"), GTK_WINDOW(win), GTK_FILE_CHOOSER_ACTION_OPEN, _("Cancel"), GTK_RESPONSE_CANCEL, _("Add"), GTK_RESPONSE_ACCEPT, NULL);
	GtkFileFilter *f = gtk_file_filter_new();
	gtk_file_filter_set_name(f, _("Doom's games (.WAD)"));
	gtk_file_filter_add_pattern(f, "*.[wW][aA][dD]");
	gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(c), f);
	gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(c), TRUE);
	gtk_dialog_set_default_response(GTK_DIALOG(c), GTK_RESPONSE_ACCEPT);
	GSList *l = gtk_dialog_run(GTK_DIALOG(c)) == GTK_RESPONSE_ACCEPT ? gtk_file_chooser_get_filenames(GTK_FILE_CHOOSER(c)) : NULL;
	gtk_widget_destroy(c);
	g_autoptr(GPtrArray) p = g_ptr_array_new_with_free_func(g_free);
	for (GSList *i = l; i; i = i->next)
		g_ptr_array_add(p, i->data);
	g_slist_free(l);
	g_ptr_array_add(p, NULL);
	if (p->len > 1)
		take((char **)p->pdata);
}

static gboolean on_key(GtkWidget *w, GdkEventKey *e, gpointer d)
{
	(void)w; (void)d;
	if (e->keyval == GDK_KEY_Escape || ((e->state & (GDK_CONTROL_MASK | GDK_META_MASK | GDK_SUPER_MASK)) && (e->keyval == GDK_KEY_w || e->keyval == GDK_KEY_q))) {
		gtk_main_quit();
		return TRUE;
	}
	return FALSE;
}

static int choose(void)
{
	win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	gtk_window_set_title(GTK_WINDOW(win), _("Doom"));
	gtk_window_set_icon_name(GTK_WINDOW(win), "g4-doom");
	gtk_window_set_default_size(GTK_WINDOW(win), 480, 380);
	gtk_window_set_position(GTK_WINDOW(win), GTK_WIN_POS_CENTER);
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12), *scroll = gtk_scrolled_window_new(NULL, NULL), *buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	gtk_container_set_border_width(GTK_CONTAINER(box), 16);
	gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(scroll), GTK_SHADOW_IN);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	list = gtk_list_box_new();
	gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(list), FALSE);
	g_signal_connect(list, "row-activated", G_CALLBACK(on_row), NULL);
	gtk_container_add(GTK_CONTAINER(scroll), list);
	gtk_box_pack_start(GTK_BOX(box), scroll, TRUE, TRUE, 0);
	GtkWidget *how = gtk_label_new(_("Have the full game? Drop its .WAD files here, such as DOOM.WAD or DOOM2.WAD, or put them in the Doom folder inside Games in your home folder."));
	gtk_label_set_line_wrap(GTK_LABEL(how), TRUE);
	gtk_label_set_xalign(GTK_LABEL(how), 0);
	gtk_label_set_max_width_chars(GTK_LABEL(how), 56);
	gtk_box_pack_start(GTK_BOX(box), how, FALSE, FALSE, 0);
	GtkWidget *more = gtk_button_new_with_label(_("Add a Game…"));
	play_button = gtk_button_new_with_label(C_("a game", "Play"));
	gtk_style_context_add_class(gtk_widget_get_style_context(play_button), "suggested-action");
	g_signal_connect(more, "clicked", G_CALLBACK(on_add), NULL);
	g_signal_connect(play_button, "clicked", G_CALLBACK(on_play), NULL);
	gtk_box_pack_start(GTK_BOX(buttons), more, FALSE, FALSE, 0);
	gtk_box_pack_end(GTK_BOX(buttons), play_button, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(box), buttons, FALSE, FALSE, 0);
	gtk_container_add(GTK_CONTAINER(win), box);
	gtk_drag_dest_set(win, GTK_DEST_DEFAULT_ALL, NULL, 0, GDK_ACTION_COPY);
	gtk_drag_dest_add_uri_targets(win);
	g_signal_connect(win, "drag-data-received", G_CALLBACK(on_drop), NULL);
	g_signal_connect(win, "key-press-event", G_CALLBACK(on_key), NULL);
	g_signal_connect(win, "destroy", G_CALLBACK(gtk_main_quit), NULL);
	fill();
	gtk_widget_show_all(win);
	GtkListBoxRow *r = gtk_list_box_get_row_at_index(GTK_LIST_BOX(list), 0);
	if (r)
		gtk_widget_grab_focus(GTK_WIDGET(r));
	gtk_main();
	return 0;
}

static int hint(void)
{
	g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
	if (!bus)
		return 0;
	g_autoptr(GVariant) r = g_dbus_connection_call_sync(bus, "org.freedesktop.Notifications", "/org/freedesktop/Notifications", "org.freedesktop.Notifications", "Notify",
		g_variant_new("(susssasa{sv}i)", _("Doom"), 0u, "g4-doom", _("Have the full Doom?"),
			_("Open its .WAD file with Doom once, and it's there from then on. Right-click Doom in the Dock for the list."), NULL, NULL, -1),
		NULL, G_DBUS_CALL_FLAGS_NONE, 3000, NULL, NULL);
	return 0;
}

int main(int argc, char **argv)
{
	g4_tr_init();
	const char *what = argc > 1 ? argv[1] : "--choose", *which = argc > 2 ? argv[2] : "";
	if (!strcmp(what, "--hint"))
		return hint();
	g_set_prgname("g4-doom");
	gdk_set_program_class("g4-doom");
	gtk_init(&argc, &argv);
	if (!strcmp(what, "--choose"))
		return choose();
	g_autofree char *name = g_filename_display_basename(which);
	if (!strcmp(what, "--missing")) {
		if (!strcmp(which, "freedoom"))
			say(_("Freedoom isn't on this Mac"), _("You can get it from the App Store."));
		else
			say(_("Doom's first episode is missing"), _("Remove Doom in the App Store and install it again: your saved games stay."));
	} else if (!strcmp(what, "--needs"))
		say(_("This add-on needs the full game"), !strcmp(which, "doom2") ? _("It was made for Doom II. Open your own DOOM2.WAD with Doom once, or get Freedoom from the App Store: it plays with that too.") :
			_("It was made for the full Doom. Open your own DOOM.WAD with Doom once, or get Freedoom from the App Store: it plays with that too."));
	else if (!strcmp(what, "--other-game")) {
		g_autofree char *t = g_strdup_printf(_("“%s” is another game"), name);
		say(t, _("It looks like Heretic, Hexen or Strife. This app plays Doom's own games and those made for them."));
	} else {
		g_autofree char *t = g_strdup_printf(_("“%s” isn't a Doom game"), name);
		say(t, _("Doom's games are files that end in .WAD, such as DOOM.WAD or DOOM2.WAD."));
	}
	return 1;
}
