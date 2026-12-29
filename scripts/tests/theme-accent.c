/* SPDX-License-Identifier: GPL-2.0-or-later */
/* theme-accent.sh's: draws every common control in every state, and says which have blue in them although the accent
 * is another. (A link's words and the bar that
 * tells something are blue whatever the accent.) */
#include <gtk/gtk.h>
#include <string.h>
typedef GtkWidget *(*Make)(void);
static GtkWidget *cls(GtkWidget *w, const char *c) { gtk_style_context_add_class(gtk_widget_get_style_context(w), c); return w; }
static GtkWidget *b(const char *c) { GtkWidget *w = gtk_button_new_with_label("Button"); return c ? cls(w, c) : w; }
static int blue(GtkWidget *w, int *all, guint32 *which)
{
	GtkAllocation a; gtk_widget_get_allocation(w, &a);
	cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, a.width, a.height); cairo_t *cr = cairo_create(s);
	gtk_widget_draw(w, cr); cairo_destroy(cr); cairo_surface_flush(s);
	int n = 0, st = cairo_image_surface_get_stride(s); unsigned char *d = cairo_image_surface_get_data(s); *all = a.width * a.height;
	for (int y = 0; y < a.height; y++) for (int x = 0; x < a.width; x++) { guint32 p = ((guint32 *)(d + y * st))[x]; int A = p >> 24, r = p >> 16 & 255, g = p >> 8 & 255, bl = p & 255;
		if (A > 60 && bl > r + 45 && bl > g + 20) { n++; *which = p; } }
	cairo_surface_destroy(s); return n;
}
static void states(GtkWidget *w, GtkStateFlags f) { gtk_widget_set_state_flags(w, f, TRUE); if (GTK_IS_CONTAINER(w)) gtk_container_forall(GTK_CONTAINER(w), (GtkCallback)states, GINT_TO_POINTER(f)); }
int main(int argc, char **argv)
{
	gtk_init(&argc, &argv);
	GtkWidget *win = gtk_offscreen_window_new(), *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8); gtk_container_add(GTK_CONTAINER(win), box);
	struct { const char *n; GtkWidget *w; } it[60]; int k = 0;
#define ADD(name, e) do { it[k].n = name; it[k].w = (e); gtk_box_pack_start(GTK_BOX(box), it[k].w, FALSE, FALSE, 0); k++; } while (0)
	ADD("button", b(NULL)); ADD("suggested", b("suggested-action")); ADD("default", b("default")); ADD("destructive", b("destructive-action")); ADD("flat", b("flat")); ADD("suggested flat", cls(b("suggested-action"), "flat"));
	ADD("link", gtk_link_button_new_with_label("http://x", "Link")); ADD("toggle", gtk_toggle_button_new_with_label("Toggle")); ADD("check", gtk_check_button_new_with_label("Check")); ADD("radio", gtk_radio_button_new_with_label(NULL, "Radio"));
	ADD("switch", gtk_switch_new()); GtkWidget *e = gtk_entry_new(); gtk_entry_set_text(GTK_ENTRY(e), "Words"); ADD("entry", e); ADD("search", gtk_search_entry_new()); ADD("spin", gtk_spin_button_new_with_range(0, 9, 1));
	GtkWidget *en = gtk_entry_new(); gtk_entry_set_icon_from_icon_name(GTK_ENTRY(en), GTK_ENTRY_ICON_PRIMARY, "edit-find-symbolic"); gtk_entry_set_progress_fraction(GTK_ENTRY(en), .5); ADD("entry with progress", en);
	GtkWidget *co = gtk_combo_box_text_new(); gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(co), "One"); gtk_combo_box_set_active(GTK_COMBO_BOX(co), 0); ADD("combo", co);
	GtkWidget *sc = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, 9, 1); gtk_range_set_value(GTK_RANGE(sc), 5); ADD("scale", sc);
	GtkWidget *pb = gtk_progress_bar_new(); gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(pb), .5); ADD("progress", pb); GtkWidget *lb = gtk_level_bar_new_for_interval(0, 10); gtk_level_bar_set_value(GTK_LEVEL_BAR(lb), 9); ADD("level", lb);
	GtkWidget *li = gtk_list_box_new(); GtkWidget *l1 = gtk_label_new("Row"); gtk_container_add(GTK_CONTAINER(li), l1); ADD("list", li);
	GtkListStore *ls = gtk_list_store_new(1, G_TYPE_STRING); GtkTreeIter ti; gtk_list_store_append(ls, &ti); gtk_list_store_set(ls, &ti, 0, "Row", -1); GtkWidget *tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(ls)); gtk_tree_view_append_column(GTK_TREE_VIEW(tv), gtk_tree_view_column_new_with_attributes("Head", gtk_cell_renderer_text_new(), "text", 0, NULL)); ADD("tree", tv);
	GtkWidget *tx = gtk_text_view_new(); gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(tx)), "Words", -1); GtkTextIter i1, i2; gtk_text_buffer_get_bounds(gtk_text_view_get_buffer(GTK_TEXT_VIEW(tx)), &i1, &i2); gtk_text_buffer_select_range(gtk_text_view_get_buffer(GTK_TEXT_VIEW(tx)), &i1, &i2); ADD("text", tx);
	GtkWidget *cal = gtk_calendar_new(); ADD("calendar", cal); GtkWidget *mb = gtk_menu_bar_new(), *mi = gtk_menu_item_new_with_label("File"); gtk_menu_shell_append(GTK_MENU_SHELL(mb), mi); ADD("menu bar", mb);
	GtkWidget *mo = gtk_model_button_new(); g_object_set(mo, "text", "Model", NULL); ADD("model button", mo); GtkWidget *nb = gtk_notebook_new(); gtk_notebook_append_page(GTK_NOTEBOOK(nb), gtk_label_new("x"), gtk_label_new("Tab")); gtk_notebook_append_page(GTK_NOTEBOOK(nb), gtk_label_new("y"), gtk_label_new("Tab 2")); ADD("notebook", nb);
	GtkWidget *ln = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0); cls(ln, "linked"); gtk_container_add(GTK_CONTAINER(ln), gtk_toggle_button_new_with_label("A")); gtk_container_add(GTK_CONTAINER(ln), gtk_toggle_button_new_with_label("B")); ADD("linked toggles", ln);
	GtkWidget *ib = gtk_info_bar_new_with_buttons("OK", 1, NULL); ADD("info bar", ib); GtkWidget *sel = gtk_label_new("Label with <a href=\"http://x\">link</a>"); gtk_label_set_use_markup(GTK_LABEL(sel), TRUE); gtk_label_set_selectable(GTK_LABEL(sel), TRUE); ADD("label link", sel);
	GtkWidget *sp = gtk_spinner_new(); gtk_spinner_start(GTK_SPINNER(sp)); ADD("spinner", sp); ADD("colour", gtk_color_button_new()); ADD("exp", gtk_expander_new("More")); GtkWidget *vb = gtk_volume_button_new(); ADD("volume", vb);
	gtk_widget_show_all(win); while (gtk_events_pending()) gtk_main_iteration();
	static const struct { const char *n; GtkStateFlags f; } st[] = {{"normal", 0}, {"under the pointer", GTK_STATE_FLAG_PRELIGHT}, {"pressed", GTK_STATE_FLAG_PRELIGHT | GTK_STATE_FLAG_ACTIVE}, {"on", GTK_STATE_FLAG_CHECKED}, {"on, under the pointer", GTK_STATE_FLAG_CHECKED | GTK_STATE_FLAG_PRELIGHT}, {"on, pressed", GTK_STATE_FLAG_CHECKED | GTK_STATE_FLAG_PRELIGHT | GTK_STATE_FLAG_ACTIVE}, {"focus", GTK_STATE_FLAG_FOCUSED}, {"focus, under the pointer", GTK_STATE_FLAG_FOCUSED | GTK_STATE_FLAG_PRELIGHT}, {"chosen", GTK_STATE_FLAG_SELECTED}, {"chosen, focus", GTK_STATE_FLAG_SELECTED | GTK_STATE_FLAG_FOCUSED}, {"chosen, under the pointer", GTK_STATE_FLAG_SELECTED | GTK_STATE_FLAG_PRELIGHT}, {"off", GTK_STATE_FLAG_INSENSITIVE}, {"on, off", GTK_STATE_FLAG_CHECKED | GTK_STATE_FLAG_INSENSITIVE}, {"behind", GTK_STATE_FLAG_BACKDROP}, {"on, behind", GTK_STATE_FLAG_CHECKED | GTK_STATE_FLAG_BACKDROP}, {"chosen, behind", GTK_STATE_FLAG_SELECTED | GTK_STATE_FLAG_BACKDROP}, {"drop", GTK_STATE_FLAG_DROP_ACTIVE}};
	int looks = 0, found = 0;
	for (int i = 0; i < k; i++) for (guint s = 0; s < G_N_ELEMENTS(st); s++) { states(it[i].w, st[s].f); while (gtk_events_pending()) gtk_main_iteration(); GtkAllocation wa; int nw, nh; gtk_widget_get_preferred_width(win, NULL, &nw); gtk_widget_get_preferred_height(win, NULL, &nh); gtk_widget_get_allocation(win, &wa); wa.width = MAX(wa.width, nw); wa.height = MAX(wa.height, nh); gtk_widget_size_allocate(win, &wa); guint32 p = 0; int all, n = blue(it[i].w, &all, &p); looks++; if (n > 3 && !strstr(it[i].n, "link") && strcmp(it[i].n, "info bar")) { found++; g_print("%s, %s: %d of %d points, e.g. #%06x\n", it[i].n, st[s].n, n, all, p & 0xffffff); } }
	g_print("%d looks, %d with blue\n", looks, found);
	return found != 0;
}
