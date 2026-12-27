// SPDX-License-Identifier: GPL-2.0-or-later
// For menu-changes.sh: a menu that changes while it's open.
//   menu-changes HOW WHAT       HOW it's opened: pointer (a right click), rect (a button's), dock (at a place that's worked out, as the Dock's), sub
//                               (a menu's own menu); at the mouse. WHAT comes when it's open: append, show, model (GMenu's), words, hide, many, none
// Says what's wrong with it afterwards: an entry that's cut off, an arrow, a part outside the screen. Many: more than the screen has room for,
// which may have arrows, but mustn't go on changing.
#include <gtk/gtk.h>
#include <string.h>

static GtkWidget *win, *menu, *root, *late[6];
static GMenu *model;
static const char *what, *how;
static int laid, wrong, high;

static GtkWidget *add(const char *label, gboolean seen)
{
	GtkWidget *it = gtk_menu_item_new_with_label(label);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);
	gtk_widget_set_visible(it, seen);
	return it;
}

static void bad(const char *text)
{
	g_print("%s%s", wrong++ ? "; " : "", text);
}

static gboolean look(gpointer u)
{
	(void)u;
	GtkWidget *top = gtk_widget_get_toplevel(menu), *first = NULL, *last = NULL;
	GList *all = gtk_container_get_children(GTK_CONTAINER(menu));
	int n = 0, x, y, end, ox, oy;
	GtkAllocation a, t;
	GtkRequisition wants;
	for (GList *l = all; l; l = l->next)
		if (gtk_widget_get_visible(l->data)) {
			last = l->data;
			first = first ? first : last;
			n++;
			gtk_widget_get_preferred_size(last, NULL, &wants);
			if (gtk_widget_get_allocated_height(last) < wants.height || gtk_widget_get_allocated_width(last) < wants.width)
				bad("an entry has less room than it needs");
		}
	g_list_free(all);
	gtk_widget_get_allocation(top, &t);
	gtk_widget_get_allocation(last, &a);
	gtk_widget_translate_coordinates(last, top, 0, 0, &x, &end);
	gtk_widget_translate_coordinates(first, top, 0, 0, &x, &y);
	end += a.height;
	gdk_window_get_origin(gtk_widget_get_window(top), &ox, &oy);
	GdkRectangle s;
	gdk_monitor_get_workarea(gdk_display_get_monitor_at_window(gdk_display_get_default(), gtk_widget_get_window(top)), &s);
	int want = !strcmp(what, "hide") ? 4 : !strcmp(what, "many") ? 88 : !strcmp(what, "words") || !strcmp(what, "none") ? 8 : 14;
	if (n != want)
		bad("it hasn't all its entries");
	if (oy < s.y || oy + t.height > s.y + s.height || ox < s.x || ox + t.width > s.x + s.width)
		bad("it's partly outside the screen");
	if (strcmp(what, "many")) {
		if (y < 0 || y > 12)
			bad("the first one isn't at its top");
		if (end > t.height || end < t.height - 12)
			bad("the last one isn't at its end");
	} else if (t.height < s.height - 100)           /* (one over the Dock leaves that free) */
		bad("it isn't as high as the screen");
	if (laid > 24)
		bad("it goes on changing");
	g_print("%s (%d entries, from %d to %d in a menu %d high, at %d,%d; it was %d high)\n", wrong ? "" : "right", n, y, end, t.height, ox, oy, high);
	gtk_main_quit();
	return FALSE;
}

static void on_laid(GtkWidget *w, GdkRectangle *a, gpointer u) { (void)w; (void)a; (void)u; laid++; }

static gboolean change(gpointer u)
{
	(void)u;
	high = gtk_widget_get_allocated_height(gtk_widget_get_toplevel(menu));
	laid = 0;
	g_signal_connect(menu, "size-allocate", G_CALLBACK(on_laid), NULL);
	for (int i = 0; i < 6; i++)
		if (!strcmp(what, "append"))
			add("Appended", TRUE);
		else if (!strcmp(what, "show"))
			gtk_widget_show(late[i]);
		else if (!strcmp(what, "model"))
			g_menu_append(model, "Appended", NULL);
	for (int i = 0; i < 80 && !strcmp(what, "many"); i++)
		add("One of many", TRUE);
	GList *all = gtk_container_get_children(GTK_CONTAINER(menu));
	for (int i = 0; i < 8; i++)
		if (!strcmp(what, "words"))
			gtk_menu_item_set_label(g_list_nth_data(all, i), "Words that have become much longer than they were");
		else if (!strcmp(what, "hide") && i < 4)
			gtk_widget_hide(g_list_nth_data(all, i));
	g_list_free(all);
	g_timeout_add(700, look, NULL);
	return FALSE;
}

/* (as the Dock's: over it, at the bottom of the screen, whatever its height) */
static void place(GtkMenu *m, int *x, int *y, gboolean *push, gpointer u)
{
	(void)u;
	GtkRequisition r;
	gtk_widget_get_preferred_size(GTK_WIDGET(m), NULL, &r);
	*x = 300;
	*y = gdk_window_get_height(gdk_get_default_root_window()) - 80 - r.height;
	*push = FALSE;
}

static gboolean open_sub(gpointer item)
{
	gtk_menu_shell_select_item(GTK_MENU_SHELL(root), item);
	return FALSE;
}

static gboolean open_it(gpointer u)
{
	(void)u;
	GdkWindow *w = gtk_widget_get_window(win);
	GdkDevice *mouse = gdk_seat_get_pointer(gdk_display_get_default_seat(gdk_display_get_default()));
	GdkEvent *e = gdk_event_new(GDK_BUTTON_PRESS);
	int x, y;
	gdk_window_get_device_position(w, mouse, &x, &y, NULL);
	e->button.window = g_object_ref(w);
	e->button.x = x;
	e->button.y = y;
	e->button.button = 3;
	gdk_event_set_device(e, mouse);
	GdkRectangle r = {x, y, 1, 1};
	if (!strcmp(how, "rect"))
		gtk_menu_popup_at_rect(GTK_MENU(menu), w, &r, GDK_GRAVITY_SOUTH_WEST, GDK_GRAVITY_NORTH_WEST, e);
	else if (!strcmp(how, "dock")) {
G_GNUC_BEGIN_IGNORE_DEPRECATIONS
		gtk_menu_popup(GTK_MENU(menu), NULL, NULL, place, NULL, 3, GDK_CURRENT_TIME);
G_GNUC_END_IGNORE_DEPRECATIONS
	} else
		gtk_menu_popup_at_pointer(GTK_MENU(root ? root : menu), e);
	if (root)
		g_timeout_add(300, open_sub, g_object_get_data(G_OBJECT(root), "item"));
	g_timeout_add(root ? 1200 : 600, change, NULL);
	return FALSE;
}

int main(int argc, char **argv)
{
	gtk_init(&argc, &argv);
	how = argv[1];
	what = argv[2];
	win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	gtk_window_set_default_size(GTK_WINDOW(win), 1400, 900);
	gtk_widget_show(win);
	if (!strcmp(what, "model")) {
		model = g_menu_new();
		menu = gtk_menu_new_from_model(G_MENU_MODEL(model));
	} else
		menu = gtk_menu_new();
	for (int i = 0; i < 8; i++)
		if (model)
			g_menu_append(model, "First", NULL);
		else
			add("First", TRUE);
	for (int i = 0; i < 6 && !strcmp(what, "show"); i++)
		late[i] = add("Shown later", FALSE);
	if (!strcmp(how, "sub")) {
		GtkWidget *it = gtk_menu_item_new_with_label("More");
		root = gtk_menu_new();
		gtk_menu_attach_to_widget(GTK_MENU(root), win, NULL);
		gtk_menu_item_set_submenu(GTK_MENU_ITEM(it), menu);
		gtk_menu_shell_append(GTK_MENU_SHELL(root), it);
		gtk_widget_show(it);
		g_object_set_data(G_OBJECT(root), "item", it);
	} else
		gtk_menu_attach_to_widget(GTK_MENU(menu), win, NULL);
	g_timeout_add(500, open_it, NULL);
	gtk_main();
	return wrong != 0;
}
