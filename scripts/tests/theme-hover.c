/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Every kind of button, without the pointer and with it: do its words fade, or its edge go too bright for dark, when the pointer is on it?
 * GTK_THEME=G4:dark ./T dark [PICTURE.png], then GTK_THEME=G4 ./T light, with the theme in XDG_DATA_DIRS. A ground painted as an image
 * (Delete's red) only the picture shows; so do the number box's signs.
 *   cc -o T scripts/tests/theme-hover.c $(pkg-config --cflags --libs gtk+-3.0) -lm */
#include <gtk/gtk.h>
#include <math.h>
typedef struct { double words; gboolean image, bright; char *colours; } Look;
static gboolean dark; static int found, seen; static GdkRGBA window; static double least; static GdkRGBA dimmest;
static double lin(double v) { return v <= .03928 ? v / 12.92 : pow((v + .055) / 1.055, 2.4); }
static double lum(const GdkRGBA *c) { return .2126 * lin(c->red) + .7152 * lin(c->green) + .0722 * lin(c->blue); }
static double contrast(const GdkRGBA *a, const GdkRGBA *b) { double x = lum(a), y = lum(b); return (MAX(x, y) + .05) / (MIN(x, y) + .05); }
static GdkRGBA over(GdkRGBA t, GdkRGBA u) { GdkRGBA r = {t.red * t.alpha + u.red * (1 - t.alpha), t.green * t.alpha + u.green * (1 - t.alpha), t.blue * t.alpha + u.blue * (1 - t.alpha), 1}; return r; }
static void words(GtkWidget *w, gpointer ground)
{
	if ((GTK_IS_LABEL(w) && *gtk_label_get_text(GTK_LABEL(w))) || GTK_IS_CELL_VIEW(w) || GTK_IS_IMAGE(w)) {
		GtkStyleContext *s = gtk_widget_get_style_context(w); GdkRGBA c; gtk_style_context_get_color(s, gtk_style_context_get_state(s), &c);
		c = over(c, *(GdkRGBA *)ground); if (contrast(&c, ground) < least) { least = contrast(&c, ground); dimmest = c; }
	}
	if (GTK_IS_CONTAINER(w)) gtk_container_forall(GTK_CONTAINER(w), words, ground);
}
static Look look(GtkWidget *w, gboolean pointer)
{
	if (pointer) gtk_widget_set_state_flags(w, GTK_STATE_FLAG_PRELIGHT, FALSE); else gtk_widget_unset_state_flags(w, GTK_STATE_FLAG_PRELIGHT);
	for (int i = 0; i < 150; i++) { gtk_main_iteration_do(FALSE); g_usleep(2000); }        /* (a change of colour may take a moment) */
	GtkStyleContext *s = gtk_widget_get_style_context(w); GtkStateFlags f = gtk_style_context_get_state(s); GdkRGBA *bg, *bc; GtkBorder bw; cairo_pattern_t *im = NULL;
	gtk_style_context_get(s, f, "background-color", &bg, "border-top-color", &bc, "background-image", &im, NULL); gtk_style_context_get_border(s, f, &bw);
	GdkRGBA g = over(*bg, window); least = 99; words(w, &g);
	g_autofree char *a = gdk_rgba_to_string(&dimmest), *b = gdk_rgba_to_string(&g), *e = gdk_rgba_to_string(bc);
	return (Look){least, im != NULL, bw.top && bc->alpha > .25 && dark && lum(bc) > .5, g_strdup_printf("%s on %s, edge %s: %.1f", a, b, bw.top ? e : "none", least)};
}
static void each(GtkWidget *w, gpointer name)
{
	if (GTK_IS_BUTTON(w) && gtk_widget_get_mapped(w)) {
		Look a = look(w, FALSE), b = look(w, TRUE); seen++;
		gboolean fades = !b.image && b.words < 4 && b.words < a.words * .8, bright = b.bright && !a.bright;
		printf("%s %s %-20s %s%s\n                                with the pointer on it: %s%s%s\n", fades || bright ? "FAULT" : "ok   ", dark ? "dark " : "light", (char *)name, a.colours, a.image ? " (an image)" : "",
			b.colours, b.image ? " (an image)" : "", bright ? " TOO BRIGHT" : ""); found += fades || bright; g_free(a.colours); g_free(b.colours);
	}
	if (GTK_IS_CONTAINER(w)) gtk_container_forall(GTK_CONTAINER(w), each, name);
}
int main(int c, char **v)
{
	gtk_init(&c, &v); dark = c > 1 && !strcmp(v[1], "dark");
	GtkWidget *win = gtk_window_new(0), *g = gtk_flow_box_new(), *x; gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(g), 0); gtk_flow_box_set_min_children_per_line(GTK_FLOW_BOX(g), 4); gtk_window_set_default_size(GTK_WINDOW(win), 760, 320);
	struct { const char *n; GtkWidget *w; } a[40]; int n = 0;
#define A(name, y) (a[n].n = name, a[n++].w = (y))
#define CLASS(y, k) gtk_style_context_add_class(gtk_widget_get_style_context(y), k)
	A("button", gtk_button_new_with_label("Button")); x = gtk_button_new_with_label("Default"); CLASS(x, "suggested-action"); A("button suggested", x); x = gtk_button_new_with_label("Delete"); CLASS(x, "destructive-action"); A("button destructive", x);
	x = gtk_toggle_button_new_with_label("Toggle"); gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(x), 1); A("toggle on", x); A("toggle off", gtk_toggle_button_new_with_label("Toggle"));
	x = gtk_button_new_with_label("Flat"); gtk_button_set_relief(GTK_BUTTON(x), GTK_RELIEF_NONE); A("button flat", x);
	x = gtk_check_button_new_with_label("Check"); gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(x), 1); A("check", x); A("radio", gtk_radio_button_new_with_label(NULL, "Radio"));
	x = gtk_combo_box_text_new(); gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(x), "Pop-up"); gtk_combo_box_set_active(GTK_COMBO_BOX(x), 0); A("pop-up", x);
	A("font button", gtk_font_button_new()); A("file button", gtk_file_chooser_button_new("File", 0)); A("link", gtk_link_button_new_with_label("http://x", "Link"));
	x = gtk_menu_button_new(); gtk_button_set_label(GTK_BUTTON(x), "Menu"); GtkWidget *m = gtk_menu_new(); gtk_menu_shell_append(GTK_MENU_SHELL(m), gtk_menu_item_new_with_label("One")); gtk_menu_button_set_popup(GTK_MENU_BUTTON(x), m); A("menu button", x);
	A("button with a sign", gtk_button_new_from_icon_name("list-add-symbolic", GTK_ICON_SIZE_BUTTON)); A("spinbutton", gtk_spin_button_new_with_range(0, 9, 1));
	x = gtk_toolbar_new(); gtk_toolbar_set_style(GTK_TOOLBAR(x), GTK_TOOLBAR_TEXT); gtk_toolbar_insert(GTK_TOOLBAR(x), gtk_tool_button_new(NULL, "Tool"), 0); gtk_toolbar_set_show_arrow(GTK_TOOLBAR(x), FALSE); A("toolbar", x);
	x = gtk_box_new(0, 0); CLASS(x, "linked"); gtk_container_add(GTK_CONTAINER(x), gtk_button_new_with_label("One")); gtk_container_add(GTK_CONTAINER(x), gtk_button_new_with_label("Two")); A("linked", x);
	x = gtk_info_bar_new_with_buttons("Info", 1, NULL); A("info bar", x);
	for (int i = 0; i < n; i++) gtk_container_add(GTK_CONTAINER(g), a[i].w);
	gtk_container_add(GTK_CONTAINER(win), g); gtk_widget_show_all(win); for (int i = 0; i < 300; i++) { gtk_main_iteration_do(FALSE); g_usleep(2000); }
	if (!gtk_style_context_lookup_color(gtk_widget_get_style_context(win), "g4_window", &window)) { puts("this isn't the G4 theme"); return 2; }
	for (int i = 0; i < n; i++) each(a[i].w, (gpointer)a[i].n);
	printf("%s: %d buttons, %d faults\n", dark ? "dark" : "light", seen, found);
	if (c > 2) { GdkWindow *gw = gtk_widget_get_window(win); GdkPixbuf *p = gdk_pixbuf_get_from_window(gw, 0, 0, gdk_window_get_width(gw), gdk_window_get_height(gw)); gdk_pixbuf_save(p, v[2], "png", NULL, NULL); }
	return found != 0;
}
