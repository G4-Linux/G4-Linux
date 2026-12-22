/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A reminder moved to another list while Today is resting can still be ticked in it (see today-moved.sh). */
#include "../../apps/today/widgets.c"

#include <glib/gstdio.h>

GtkApplication *app;
gboolean panel_dark(void) { return FALSE; }
void panel_hide(void) {}

static GtkWidget *ring_in(GtkWidget *w)
{
	if (g_object_get_data(G_OBJECT(w), "rem"))
		return w;
	GtkWidget *found = NULL;
	GList *kids = GTK_IS_CONTAINER(w) ? gtk_container_get_children(GTK_CONTAINER(w)) : NULL;
	for (GList *k = kids; k && !found; k = k->next)
		found = ring_in(k->data);
	g_list_free(kids);
	return found;
}

/* What the panel does each time it's opened. */
static void opened(void)
{
	GPtrArray *due = reminders_due();
	widgets_update(NULL, due);
	g_ptr_array_unref(due);
}

int main(int argc, char **argv)
{
	gtk_init(&argc, &argv);
	g_autofree char *root = g_build_filename(g_get_user_data_dir(), "g4linux", "reminders", NULL);
	g_autofree char *one = g_build_filename(root, "one", NULL), *two = g_build_filename(root, "two", NULL);
	g_autofree char *here = g_build_filename(one, "milk.ics", NULL), *there = g_build_filename(two, "milk.ics", NULL);
	g_mkdir_with_parents(one, 0700);
	g_mkdir_with_parents(two, 0700);
	g_autoptr(GDateTime) now = g_date_time_new_now_local();
	g_autofree char *day = g_date_time_format(now, "%Y%m%d"), *text = NULL;
	g_autofree char *milk = g_strdup_printf("BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//test//EN\r\nBEGIN:VTODO\r\nUID:milk\r\n"
						"SUMMARY:Milk\r\nDUE;VALUE=DATE:%s\r\nEND:VTODO\r\nEND:VCALENDAR\r\n", day);
	g_assert_true(g_file_set_contents(here, milk, -1, NULL));
	GtkWidget *win = gtk_offscreen_window_new();
	gtk_container_add(GTK_CONTAINER(win), widget_card(W_REMINDERS));
	opened();
	g_assert_nonnull(ring_in(win));
	g_assert_true(g_rename(here, there) == 0);
	opened();
	GdkEventButton click = {.type = GDK_BUTTON_PRESS, .button = 1};
	on_ring(gtk_widget_get_parent(ring_in(win)), &click, NULL);
	gboolean ok = g_file_get_contents(there, &text, NULL, NULL) && strstr(text, "STATUS:COMPLETED") && !g_file_test(here, G_FILE_TEST_EXISTS);
	g_print("%s a reminder moved to another list is ticked where it is now\n", ok ? "PASS" : "FAIL");
	return !ok;
}
