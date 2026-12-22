/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * A GTK 3 module for the tests: which buttons, fields, switches and sliders of a program can't be reached on this screen: off it, or
 * cut off by their own window, and not in something that scrolls that way. $G4_REACH_FILE always has what's true now, a line for each
 * window ("window TITLE" WxH+X+Y) and under it one for each such control ("out of reach ..."). It is loaded with GTK_MODULES=/PATH/reach.so. */
#include <gtk/gtk.h>

typedef struct {
	GtkWidget *top;
	int x, y;                       /* the window's place */
	gboolean across, down;          /* inside something that scrolls that way */
	GdkRectangle seen;              /* what can be seen of the window */
	GString *out;
} Look;

static char *words(GtkWidget *w)
{
	if (GTK_IS_LABEL(w))
		return g_strdup(gtk_label_get_text(GTK_LABEL(w)));
	char *r = NULL;
	if (GTK_IS_CONTAINER(w)) {
		GList *l = gtk_container_get_children(GTK_CONTAINER(w));
		for (GList *i = l; i && !r; i = i->next)
			r = words(i->data);
		g_list_free(l);
	}
	return r ? r : gtk_widget_get_tooltip_text(w);
}

static void look_at(GtkWidget *w, gpointer p)
{
	Look k = *(Look *)p;
	int x = 0, y = 0;
	if (!gtk_widget_get_mapped(w) || !gtk_widget_translate_coordinates(w, k.top, 0, 0, &x, &y))
		return;
	GtkAllocation a;
	gtk_widget_get_allocation(w, &a);
	x += k.x, y += k.y;
	if ((GTK_IS_BUTTON(w) || GTK_IS_ENTRY(w) || GTK_IS_SWITCH(w) || GTK_IS_SCALE(w)) && a.width > 1 && a.height > 1 &&
	    ((!k.across && (x < k.seen.x || x + a.width > k.seen.x + k.seen.width)) ||
	     (!k.down && (y < k.seen.y || y + a.height > k.seen.y + k.seen.height)))) {
		g_autofree char *t = words(w);
		g_string_append_printf(k.out, "out of reach %s \"%s\" %dx%d+%d+%d\n", G_OBJECT_TYPE_NAME(w), t ? t : "", a.width, a.height, x, y);
	}
	if (GTK_IS_SCROLLED_WINDOW(w)) {
		GtkPolicyType h, v;
		gtk_scrolled_window_get_policy(GTK_SCROLLED_WINDOW(w), &h, &v);
		k.across |= h != GTK_POLICY_NEVER;
		k.down |= v != GTK_POLICY_NEVER;
	}
	if (GTK_IS_CONTAINER(w))
		gtk_container_forall(GTK_CONTAINER(w), look_at, &k);
}

static gboolean look(gpointer u)
{
	static char *was;
	const char *file = u;
	GdkRectangle screen = {0, 0, gdk_screen_width(), gdk_screen_height()};
	GString *out = g_string_new(NULL);
	GList *tops = gtk_window_list_toplevels();
	for (GList *l = tops; l; l = l->next) {
		GdkWindow *g = gtk_widget_get_window(l->data);
		if (!g || !gtk_widget_get_mapped(l->data) || gtk_window_get_window_type(l->data) == GTK_WINDOW_POPUP)
			continue;
		Look k = {.top = l->data, .out = out};
		gdk_window_get_origin(g, &k.x, &k.y);
		GdkRectangle me = {k.x, k.y, gdk_window_get_width(g), gdk_window_get_height(g)};
		if (!gdk_rectangle_intersect(&me, &screen, &k.seen))
			k.seen = (GdkRectangle){0, 0, 0, 0};
		const char *t = gtk_window_get_title(l->data);
		g_string_append_printf(out, "window \"%s\" %dx%d+%d+%d\n", t ? t : "", me.width, me.height, me.x, me.y);
		look_at(l->data, &k);
	}
	g_list_free(tops);
	if (g_strcmp0(was, out->str))
		g_file_set_contents(file, out->str, -1, NULL);
	g_free(was);
	was = g_string_free(out, FALSE);
	return G_SOURCE_CONTINUE;
}

G_MODULE_EXPORT void gtk_module_init(gint *argc, gchar ***argv)
{
	(void)argc; (void)argv;
	static gboolean done;
	const char *file = g_getenv("G4_REACH_FILE");
	if (file && !done)
		g_timeout_add(200, look, g_strdup(file));
	done = TRUE;
}
