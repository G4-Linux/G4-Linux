/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A GTK module (GTK_MODULES=/path/hands.so) that works a program as a person would. HANDS has a step on each line:
 *   row TEXT, button TEXT     a click on the list's row, or the button, that says so      menu TEXT   the right button on that row
 *   right TEXT                the right button on those words         tip TEXT   a click on the button whose tooltip says so
 *   key NAME                  to the window in front (Control+f, Control+Shift+w: with those held)
 *   type TEXT                 there too: small letters and numbers       act NAME   an action of the program's
 *   close                     the close button of the window that was clicked in last     wait SECONDS     run COMMAND ($HANDS_PID: the program)
 * Clicks and keys go through the X server, on a connection of the module's own. At the end the program is ended with 0;
 * with 3 when half a minute doesn't bring what a step looks for. */
#include <gtk/gtk.h>
#include <gdk/gdkx.h>
#include <X11/Xutil.h>
#include <X11/extensions/XTest.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static Display *hand;
static char **steps;
static int at, tries;
static Window clicked;

typedef struct {
	GType type;             /* 0: a label; GTK_TYPE_TOOLTIP: whatever has that tooltip */
	const char *text;
	GtkWidget *found;
} Look;

static void look(GtkWidget *w, gpointer data)
{
	Look *l = data;
	if (l->found || !gtk_widget_get_mapped(w))
		return;
	g_autofree char *tip = l->type == GTK_TYPE_TOOLTIP ? gtk_widget_get_tooltip_text(w) : NULL;
	if ((!l->type && GTK_IS_LABEL(w) && strstr(gtk_label_get_text(GTK_LABEL(w)), l->text)) || (tip && strstr(tip, l->text))) {
		l->found = w;
	} else if (l->type && g_type_is_a(G_OBJECT_TYPE(w), l->type)) {
		Look in = {0, l->text, NULL};
		look(w, &in);
		if (GTK_IS_CONTAINER(w))
			gtk_container_forall(GTK_CONTAINER(w), look, &in);
		l->found = in.found ? w : NULL;
	}
	if (!l->found && GTK_IS_CONTAINER(w))
		gtk_container_forall(GTK_CONTAINER(w), look, l);
}

static gboolean click(GType type, const char *text, unsigned button)
{
	Look l = {type, text, NULL};
	GList *tops = gtk_window_list_toplevels();
	for (GList *t = g_list_last(tops); t; t = t->prev)      /* (the newest first) */
		look(t->data, &l);
	g_list_free(tops);
	if (!l.found)
		return FALSE;
	GtkWidget *top = gtk_widget_get_toplevel(l.found);
	int x = 0, y = 0;
	gtk_widget_translate_coordinates(l.found, top, gtk_widget_get_allocated_width(l.found) / 2, gtk_widget_get_allocated_height(l.found) / 2, &x, &y);
	gdk_window_get_root_coords(gtk_widget_get_window(top), x, y, &x, &y);
	clicked = GDK_WINDOW_XID(gtk_widget_get_window(top));
	XRaiseWindow(hand, clicked);    /* (there may be another over it, and nothing here that manages windows) */
	XTestFakeMotionEvent(hand, -1, x, y, 0);
	XTestFakeButtonEvent(hand, button, True, 20);
	XTestFakeButtonEvent(hand, button, False, 40);
	XFlush(hand);
	return TRUE;
}

/* Keys go to the window in front: a question if there is one, else the one that was clicked in last */
static void focus(void)
{
	GtkWidget *front = NULL;
	GList *tops = gtk_window_list_toplevels();
	for (GList *t = tops; t; t = t->next)
		if (gtk_widget_get_mapped(t->data) && gtk_window_get_window_type(t->data) == GTK_WINDOW_TOPLEVEL &&
		    (!front || gtk_window_get_modal(t->data) ||
		     (!gtk_window_get_modal(GTK_WINDOW(front)) && GDK_WINDOW_XID(gtk_widget_get_window(t->data)) == clicked)))
			front = t->data;
	g_list_free(tops);
	if (front)
		XSetInputFocus(hand, GDK_WINDOW_XID(gtk_widget_get_window(front)), RevertToParent, CurrentTime);
}

static KeyCode code(const char *name)
{
	return XKeysymToKeycode(hand, XStringToKeysym(name));
}

static void key(const char *name)
{
	gboolean control = g_str_has_prefix(name, "Control+");
	name += control ? 8 : 0;
	gboolean shift = g_str_has_prefix(name, "Shift+");
	name += shift ? 6 : 0;
	if (control)
		XTestFakeKeyEvent(hand, code("Control_L"), True, 10);
	if (shift)
		XTestFakeKeyEvent(hand, code("Shift_L"), True, 10);
	XTestFakeKeyEvent(hand, code(name), True, 10);
	XTestFakeKeyEvent(hand, code(name), False, 10);
	if (shift)
		XTestFakeKeyEvent(hand, code("Shift_L"), False, 10);
	if (control)
		XTestFakeKeyEvent(hand, code("Control_L"), False, 10);
	XFlush(hand);
}

static void ask_to_close(void)
{
	XEvent e = {.xclient = {.type = ClientMessage, .window = clicked, .format = 32, .message_type = XInternAtom(hand, "WM_PROTOCOLS", False)}};
	e.xclient.data.l[0] = (long)XInternAtom(hand, "WM_DELETE_WINDOW", False);
	XSendEvent(hand, clicked, False, NoEventMask, &e);
	XFlush(hand);
}

/* (by itself: a command may ask something, and only comes back once that's answered) */
static gboolean act(gpointer name)
{
	g_action_group_activate_action(G_ACTION_GROUP(g_application_get_default()), name, NULL);
	return G_SOURCE_REMOVE;
}

static gboolean step(gpointer u)
{
	(void)u;
	const char *s = steps[at];
	if (!s || !*s) {
		g_printerr("hands: done\n");
		_exit(0);
	}
	const char *rest = strchr(s, ' ');
	rest = rest ? rest + 1 : "";
	gboolean did = TRUE;
	if (g_str_has_prefix(s, "row "))
		did = click(GTK_TYPE_LIST_BOX_ROW, rest, 1);
	else if (g_str_has_prefix(s, "menu "))
		did = click(GTK_TYPE_LIST_BOX_ROW, rest, 3);
	else if (g_str_has_prefix(s, "button "))
		did = click(GTK_TYPE_BUTTON, rest, 1);
	else if (g_str_has_prefix(s, "right "))
		did = click(0, rest, 3);
	else if (g_str_has_prefix(s, "run "))
		g_spawn_command_line_async(rest, NULL);
	else if (g_str_has_prefix(s, "tip "))
		did = click(GTK_TYPE_TOOLTIP, rest, 1);
	else if (g_str_has_prefix(s, "key ")) {
		focus();
		key(rest);
	} else if (g_str_has_prefix(s, "type ")) {
		focus();
		for (char letter[2] = {0}; (letter[0] = *rest); rest++)
			key(letter);
	} else if (g_str_has_prefix(s, "act "))
		g_idle_add_full(G_PRIORITY_DEFAULT, act, g_strdup(rest), g_free);
	else if (g_str_has_prefix(s, "wait "))
		did = ++tries > atoi(rest) * 2;
	else if (!strcmp(s, "close"))
		ask_to_close();
	if (did) {
		g_printerr("hands: %s\n", s);
		at++;
		tries = 0;
	} else if (!g_str_has_prefix(s, "wait ") && ++tries > 60) {
		g_printerr("hands: not found: %s\n", s);
		_exit(3);
	}
	return G_SOURCE_CONTINUE;
}

G_MODULE_EXPORT void gtk_module_init(int *c, char ***v)
{
	(void)c; (void)v;
	const char *s = g_getenv("HANDS");
	if (!s || !(hand = XOpenDisplay(NULL)))
		return;
	steps = g_strsplit(s, "\n", -1);
	g_unsetenv("GTK_MODULES");      /* (not for what the program starts) */
	g_autofree char *pid = g_strdup_printf("%d", (int)getpid());
	g_setenv("HANDS_PID", pid, TRUE);
	g_timeout_add(500, step, NULL);
}
