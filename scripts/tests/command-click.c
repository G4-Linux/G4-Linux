/* SPDX-License-Identifier: GPL-2.0-or-later */
/* command-click.sh's window: the three kinds of GTK list where several rows can be chosen. After each click it says
 * which are: "table 0,2 | icons 1 | rows - | menus 1". */
#include <gtk/gtk.h>
#include <stdio.h>

static GtkWidget *tv, *iv, *lb;
static int menus;

static void add(GString *s, int n) { g_string_append_printf(s, "%s%d", s->len && g_ascii_isdigit(s->str[s->len - 1]) ? "," : "", n); }
static void each_row(GtkTreeModel *m, GtkTreePath *p, GtkTreeIter *i, gpointer s) { (void)m; (void)i; add(s, gtk_tree_path_get_indices(p)[0]); }
static gboolean say(gpointer u)
{
	(void)u;
	GString *s = g_string_new("table ");
	gtk_tree_selection_selected_foreach(gtk_tree_view_get_selection(GTK_TREE_VIEW(tv)), each_row, s);
	g_string_append(s, " | icons ");
	GList *l = g_list_reverse(gtk_icon_view_get_selected_items(GTK_ICON_VIEW(iv)));
	l = g_list_sort(l, (GCompareFunc)gtk_tree_path_compare);
	for (GList *k = l; k; k = k->next) add(s, gtk_tree_path_get_indices(k->data)[0]);
	g_string_append(s, " | rows ");
	for (GList *k = gtk_list_box_get_selected_rows(GTK_LIST_BOX(lb)); k; k = k->next) add(s, gtk_list_box_row_get_index(k->data));
	printf("%s | menus %d\n", s->str, menus);
	fflush(stdout);
	return G_SOURCE_REMOVE;
}
static gboolean on_release(GtkWidget *w, GdkEvent *e, gpointer u)
{
	(void)w; (void)u;
	if (e->type == GDK_BUTTON_PRESS && e->button.button == 3) menus++;
	if (e->type == GDK_BUTTON_RELEASE) g_timeout_add(60, say, NULL);
	return FALSE;
}

int main(int argc, char **argv)
{
	gtk_init(&argc, &argv);
	GtkListStore *m = gtk_list_store_new(1, G_TYPE_STRING);
	for (int i = 0; i < 5; i++) gtk_list_store_insert_with_values(m, NULL, -1, 0, "row", -1);
	tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(m));
	gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(tv), FALSE);
	GtkCellRenderer *c = gtk_cell_renderer_text_new();
	gtk_cell_renderer_set_fixed_size(c, -1, 40);
	gtk_tree_view_insert_column_with_attributes(GTK_TREE_VIEW(tv), -1, "", c, "text", 0, NULL);
	gtk_tree_selection_set_mode(gtk_tree_view_get_selection(GTK_TREE_VIEW(tv)), GTK_SELECTION_MULTIPLE);
	iv = gtk_icon_view_new_with_model(GTK_TREE_MODEL(m));
	gtk_icon_view_set_text_column(GTK_ICON_VIEW(iv), 0);
	gtk_icon_view_set_columns(GTK_ICON_VIEW(iv), 1);
	gtk_icon_view_set_selection_mode(GTK_ICON_VIEW(iv), GTK_SELECTION_MULTIPLE);
	lb = gtk_list_box_new();
	gtk_list_box_set_selection_mode(GTK_LIST_BOX(lb), GTK_SELECTION_MULTIPLE);
	for (int i = 0; i < 5; i++) {
		GtkWidget *l = gtk_label_new("row");
		gtk_widget_set_size_request(l, -1, 40);
		gtk_container_add(GTK_CONTAINER(lb), l);
	}
	GtkWidget *w = gtk_window_new(GTK_WINDOW_POPUP), *b = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0), *all[] = {tv, iv, lb};
	gtk_box_set_homogeneous(GTK_BOX(b), TRUE);
	for (int i = 0; i < 3; i++) gtk_box_pack_start(GTK_BOX(b), all[i], TRUE, TRUE, 0);
	gtk_container_add(GTK_CONTAINER(w), b);
	gtk_window_set_default_size(GTK_WINDOW(w), 600, 300);
	gtk_window_move(GTK_WINDOW(w), 0, 0);
	gtk_widget_add_events(w, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK);
	g_signal_connect(w, "event", G_CALLBACK(on_release), NULL);
	for (int i = 0; i < 3; i++) g_signal_connect(all[i], "event", G_CALLBACK(on_release), NULL);
	gtk_widget_show_all(w);
	gtk_tree_selection_unselect_all(gtk_tree_view_get_selection(GTK_TREE_VIEW(tv)));
	printf("ready\n"); fflush(stdout);
	gtk_main();
	return 0;
}
