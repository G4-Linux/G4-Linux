/* SPDX-License-Identifier: GPL-2.0-or-later */
/* contacts-sidebar.c: a GTK module for contacts-sidebar.sh, inside Contacts. At SIGUSR1 it writes to $SEES what the window
 * shows: "side", the sidebar's rows with their places on the screen, "people", those listed, a * before the chosen ones,
 * and "made", how many people's rows were made since the start. */
#include <glib-unix.h>
#include <gtk/gtk.h>
#include <signal.h>

static int made;

static gboolean on_add(GSignalInvocationHint *h, guint n, const GValue *v, gpointer u)
{
	(void)h; (void)n; (void)u;
	GtkWidget *row = g_value_get_object(v + 1);
	if (GTK_IS_LIST_BOX(g_value_get_object(v)) && GTK_IS_LIST_BOX_ROW(row) && GTK_IS_EVENT_BOX(gtk_bin_get_child(GTK_BIN(row))))
		made++;
	return TRUE;
}

static void find_label(GtkWidget *w, gpointer label)
{
	if (GTK_IS_LABEL(w))
		*(GtkWidget **)label = w;
	else if (GTK_IS_CONTAINER(w) && !*(GtkWidget **)label)
		gtk_container_forall(GTK_CONTAINER(w), find_label, label);
}

static void see(GtkWidget *w, gpointer to)
{
	if (GTK_IS_LIST_BOX(w)) {
		GtkListBoxRow *r;
		for (int i = 0; (r = gtk_list_box_get_row_at_index(GTK_LIST_BOX(w), i)); i++) {
			GtkWidget *label = NULL;
			GtkAllocation a;
			int x, y;
			find_label(gtk_bin_get_child(GTK_BIN(r)), &label);
			gtk_widget_get_allocation(GTK_WIDGET(r), &a);
			gdk_window_get_root_coords(gtk_widget_get_window(GTK_WIDGET(r)), a.x + 60, a.y + a.height / 2, &x, &y);
			g_string_append_printf(to, "%s %d %d %s%s\n", GTK_IS_EVENT_BOX(gtk_bin_get_child(GTK_BIN(r))) ? "people" : "side", x, y,
					       gtk_list_box_row_is_selected(r) ? "*" : "", label ? gtk_label_get_text(GTK_LABEL(label)) : "?");
		}
	} else if (GTK_IS_CONTAINER(w)) {
		gtk_container_forall(GTK_CONTAINER(w), see, to);
	}
}

static gboolean on_ask(gpointer u)
{
	(void)u;
	GString *s = g_string_new(NULL);
	GList *all = gtk_window_list_toplevels();
	for (GList *l = all; l; l = l->next)
		if (gtk_widget_get_mapped(l->data))
			see(l->data, s);
	g_list_free(all);
	g_string_append_printf(s, "made %d\n", made);
	g_file_set_contents(g_getenv("SEES"), s->str, -1, NULL);
	g_string_free(s, TRUE);
	return G_SOURCE_CONTINUE;
}

G_MODULE_EXPORT void gtk_module_init(int *c, char ***v)
{
	(void)c; (void)v;
	g_type_class_ref(GTK_TYPE_CONTAINER);
	g_signal_add_emission_hook(g_signal_lookup("add", GTK_TYPE_CONTAINER), 0, on_add, NULL, NULL);
	g_unix_signal_add(SIGUSR1, on_ask, NULL);
}
