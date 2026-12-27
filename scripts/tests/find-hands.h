/* SPDX-License-Identifier: GPL-2.0-or-later */
/* For tests that include a program's window.c: keys go to its window as real events, one after another, with nothing in between. So what's done "at once"
 * after a search's last letter comes before the search field has told of it (150 ms), however busy the computer is. */
#pragma once
#include <gtk/gtk.h>

static const char *which;               /* the case */
static int wrong;
static GtkWidget *hands_on;             /* the window */

static void check(gboolean good, const char *what, const char *got)
{
	if (!good) {
		wrong++;
		g_print("     %s: %s\n", what, got && *got ? got : "nothing");
	}
}

static void wait_ms(int ms)
{
	for (gint64 end = g_get_monotonic_time() + ms * 1000; g_get_monotonic_time() < end; )
		if (!g_main_context_iteration(NULL, FALSE))
			g_usleep(1000);
}

static void key(guint k, GdkModifierType m)
{
	GdkKeymapKey *codes = NULL;
	int n = 0;
	gdk_keymap_get_entries_for_keyval(gdk_keymap_get_for_display(gdk_display_get_default()), k, &codes, &n);
	for (int up = 0; up < 2; up++) {
		GdkEvent *e = gdk_event_new(up ? GDK_KEY_RELEASE : GDK_KEY_PRESS);
		e->key.window = g_object_ref(gtk_widget_get_window(hands_on));
		e->key.keyval = k;
		e->key.state = m;
		e->key.hardware_keycode = n ? codes[0].keycode : 0;
		gdk_event_set_device(e, gdk_seat_get_keyboard(gdk_display_get_default_seat(gdk_display_get_default())));
		gtk_main_do_event(e);
		gdk_event_free(e);
	}
	g_free(codes);
}

/* The left button, pressed and let go in W at X, Y. */
G_GNUC_UNUSED static void press_at(GdkWindow *w, double x, double y)
{
	for (int up = 0; up < 2; up++) {
		GdkEvent *e = gdk_event_new(up ? GDK_BUTTON_RELEASE : GDK_BUTTON_PRESS);
		e->button.window = g_object_ref(w);
		e->button.x = x;
		e->button.y = y;
		e->button.button = 1;
		e->button.time = 1000;
		gdk_event_set_device(e, gdk_seat_get_pointer(gdk_display_get_default_seat(gdk_display_get_default())));
		gtk_main_do_event(e);
		gdk_event_free(e);
	}
}

static void letters(const char *s) { for (; *s; s++) key(gdk_unicode_to_keyval(*s), 0); }

/* Every label shown in W, one after another. */
G_GNUC_UNUSED static void labels_in(GtkWidget *w, gpointer s)
{
	if (GTK_IS_LABEL(w) && gtk_widget_get_mapped(w))
		g_string_append_printf(s, "%s%s", ((GString *)s)->len ? " | " : "", gtk_label_get_text(GTK_LABEL(w)));
	if (GTK_IS_CONTAINER(w))
		gtk_container_forall(GTK_CONTAINER(w), labels_in, s);
}

#define CASE(name) if (!strcmp(which, name))
