/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Every control when it is off, in front and behind: an edge or a ground too bright for dark, or too dark for light?
 * GTK_THEME=G4:dark ./T dark [PICTURE.png], then GTK_THEME=G4 ./T light, with the theme in XDG_DATA_DIRS. What is painted
 * as an image (knobs, tracks) only the picture shows.
 *   cc -o T scripts/tests/theme-off.c $(pkg-config --cflags --libs gtk+-3.0) */
#include <gtk/gtk.h>
static gboolean dark; static int found; static const char *top;
static double lum(GdkRGBA *c) { return .2126 * c->red + .7152 * c->green + .0722 * c->blue; }
static void look(GtkWidget *w, gpointer d)
{
	GtkStyleContext *s = gtk_widget_get_style_context(w); const char *wh[] = {"front", "behind"};
	for (int b = 0; b < 2; b++) {
		GtkStateFlags f = (gtk_widget_get_state_flags(w) | GTK_STATE_FLAG_INSENSITIVE) & ~GTK_STATE_FLAG_BACKDROP; if (b) f |= GTK_STATE_FLAG_BACKDROP;
		gtk_style_context_save(s); gtk_style_context_set_state(s, f); GdkRGBA *bc, *bg, *fg; GtkBorder bw;
		gtk_style_context_get(s, f, "border-top-color", &bc, "background-color", &bg, "color", &fg, NULL); gtk_style_context_get_border(s, f, &bw);
		GtkWidgetPath *p = gtk_widget_path_copy(gtk_style_context_get_path(s)); char *ps = gtk_widget_path_to_string(p); const char *q = strrchr(ps, ' '); 
		gboolean e = (bw.top || bw.left) && bc->alpha > .25 && (dark ? lum(bc) > .5 : lum(bc) < .35), g = bg->alpha > .3 && (dark ? lum(bg) > .5 : lum(bg) < .5);
		if (e || g) { char *x = gdk_rgba_to_string(bc), *y = gdk_rgba_to_string(bg); printf("%s %-22s %-14s %s%s edge %s ground %s\n", dark ? "dark " : "light", top, q ? q + 1 : ps, wh[b], e ? " EDGE" : " GROUND", x, y); found++; }
		gtk_style_context_restore(s);
	}
	if (GTK_IS_CONTAINER(w)) gtk_container_forall(GTK_CONTAINER(w), look, d);
}
int main(int c, char **v)
{
	gtk_init(&c, &v); dark = c > 1 && !strcmp(v[1], "dark");
	GtkWidget *win = gtk_window_new(0), *g = gtk_flow_box_new(); gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(g), 0); gtk_flow_box_set_min_children_per_line(GTK_FLOW_BOX(g), 4); gtk_window_set_default_size(GTK_WINDOW(win), 760, 480); gtk_container_add(GTK_CONTAINER(win), g);
	struct { const char *n; GtkWidget *w; } a[60]; int n = 0;
#define A(name, x) (a[n].n = name, a[n++].w = (x))
	A("spinbutton", gtk_spin_button_new_with_range(0, 9, 1)); GtkWidget *sv = gtk_spin_button_new_with_range(0, 9, 1); gtk_orientable_set_orientation(GTK_ORIENTABLE(sv), 1); A("spinbutton vertical", sv);
	GtkWidget *e = gtk_entry_new(); gtk_entry_set_text(GTK_ENTRY(e), "Text"); A("entry", e); A("search", gtk_search_entry_new());
	A("button", gtk_button_new_with_label("Button")); GtkWidget *x = gtk_button_new_with_label("Default"); gtk_style_context_add_class(gtk_widget_get_style_context(x), "suggested-action"); A("button suggested", x);
	x = gtk_button_new_with_label("Delete"); gtk_style_context_add_class(gtk_widget_get_style_context(x), "destructive-action"); A("button destructive", x);
	x = gtk_toggle_button_new_with_label("Toggle"); gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(x), 1); A("toggle on", x); A("toggle off", gtk_toggle_button_new_with_label("Toggle"));
	x = gtk_check_button_new_with_label("Check"); gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(x), 1); A("check on", x); A("check off", gtk_check_button_new_with_label("Check")); A("radio", gtk_radio_button_new_with_label(NULL, "Radio"));
	x = gtk_switch_new(); gtk_switch_set_active(GTK_SWITCH(x), 1); A("switch on", x); A("switch off", gtk_switch_new());
	x = gtk_combo_box_text_new(); gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(x), "Pop-up"); gtk_combo_box_set_active(GTK_COMBO_BOX(x), 0); A("combo", x);
	x = gtk_combo_box_text_new_with_entry(); gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(x), "Combo"); gtk_combo_box_set_active(GTK_COMBO_BOX(x), 0); A("combo with entry", x);
	x = gtk_scale_new_with_range(0, 0, 9, 1); gtk_widget_set_size_request(x, 110, -1); A("scale", x); x = gtk_progress_bar_new(); gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(x), .5); A("progress", x); x = gtk_level_bar_new(); gtk_level_bar_set_value(GTK_LEVEL_BAR(x), .5); A("level", x);
	A("color button", gtk_color_button_new()); A("font button", gtk_font_button_new()); A("file button", gtk_file_chooser_button_new("File", 0)); A("link", gtk_link_button_new("http://x")); A("menu button", gtk_menu_button_new());
	GtkWidget *l = gtk_box_new(0, 0); gtk_style_context_add_class(gtk_widget_get_style_context(l), "linked"); gtk_container_add(GTK_CONTAINER(l), gtk_entry_new()); gtk_container_add(GTK_CONTAINER(l), gtk_button_new_with_label("Go")); A("linked", l);
	x = gtk_text_view_new(); GtkWidget *sw = gtk_scrolled_window_new(0, 0); gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), 1); gtk_container_add(GTK_CONTAINER(sw), x); gtk_widget_set_size_request(sw, 110, 60); A("text", sw);
	x = gtk_notebook_new(); gtk_notebook_append_page(GTK_NOTEBOOK(x), gtk_label_new("Page"), gtk_label_new("One")); gtk_notebook_append_page(GTK_NOTEBOOK(x), gtk_label_new("Page"), gtk_label_new("Two")); A("notebook", x);
	x = gtk_calendar_new(); A("calendar", x); x = gtk_expander_new("More"); A("expander", x); x = gtk_frame_new("Frame"); gtk_container_add(GTK_CONTAINER(x), gtk_label_new("In it")); A("frame", x);
	x = gtk_list_box_new(); gtk_container_add(GTK_CONTAINER(x), gtk_label_new("Row")); A("list", x); A("volume", gtk_volume_button_new());
	for (int i = 0; i < n; i++) { gtk_container_add(GTK_CONTAINER(g), a[i].w); gtk_widget_set_sensitive(a[i].w, FALSE); }
	gtk_widget_show_all(win); for (int i = 0; i < 200; i++) { gtk_main_iteration_do(FALSE); g_usleep(2000); }
	for (int i = 0; i < n; i++) { top = a[i].n; look(a[i].w, NULL); }
	printf("%s: %d controls, %d faults\n", dark ? "dark" : "light", n, found);
	if (c > 2) { GdkWindow *gw = gtk_widget_get_window(win); GdkPixbuf *p = gdk_pixbuf_get_from_window(gw, 0, 0, gdk_window_get_width(gw), gdk_window_get_height(gw)); gdk_pixbuf_save(p, v[2], "png", NULL, NULL); }
	return found != 0;
}
