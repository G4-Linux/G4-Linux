/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Today's panel slides in once it's drawn, never before (see today-slide.sh): its own code, with every place it's put written down,
 * and its drawing held up for a while, as a busy G4 does. Then the same beside a compositor that draws windows where they're said to go
 * (_G4_MOVE_TO): the slide is said, the window itself put in its place once and never moved, and nothing is left said. */
#include <gtk/gtk.h>

static void put(GtkWindow *w, int x, int y);
#define gtk_window_move put
#include "../../apps/today/panel.c"
#undef gtk_window_move




static int moves, early, wrong, really;
static gint64 asked, first_in;

static void put(GtkWindow *w, int x, int y)
{
	gtk_window_move(w, x, y);
	really++;
	if (x >= px + PANEL_W || anim_out)
		return;
	moves++;
	if (!first_in)
		first_in = g_get_monotonic_time();
	if (first_draw_pending)
		early++;
}

static gboolean thaw(gpointer u)
{
	gdk_window_thaw_updates(u);
	return G_SOURCE_REMOVE;
}

static gboolean stop(gpointer u)
{
	*(gboolean *)u = TRUE;
	return G_SOURCE_REMOVE;
}

static void run_for(int ms)
{
	gboolean done = FALSE;
	g_timeout_add(ms, stop, &done);
	while (!done)
		g_main_context_iteration(NULL, TRUE);
}

/* Where the panel is said to be (-1: not said). */
static int said_at(GdkWindow *g)
{
	Atom type;
	int format, at = -1;
	unsigned long n = 0, left;
	unsigned char *v = NULL;
	if (XGetWindowProperty(gdk_x11_get_default_xdisplay(), GDK_WINDOW_XID(g), move_to(), 0, 2, False, XA_CARDINAL, &type, &format, &n, &left, &v) == Success && v && n == 2)
		at = (int)((long *)v)[0];
	if (v)
		XFree(v);
	return at;
}

static int said_n, said_first, said_last;
static gboolean said_back;

static gboolean watch(gpointer g)
{
	int at = said_at(g);
	if (at < 0)
		return G_SOURCE_REMOVE;
	if (!said_n || at != said_last) {
		if (said_n && at > said_last)
			said_back = TRUE;
		if (!said_n)
			said_first = at;
		said_n++;
		said_last = at;
	}
	return G_SOURCE_CONTINUE;
}

/* Opened, with its drawing held up for HELD ms: when it began to come in, and whether it was drawn by then. */
static void open_it(const char *what, int held, int least, int most, gboolean drawn)
{
	moves = early = 0;
	first_in = 0;
	asked = g_get_monotonic_time();
	panel_show();
	GdkWindow *g = gtk_widget_get_window(win);
	if (held) {
		gdk_window_freeze_updates(g);
		g_timeout_add(held, thaw, g);
	}
	run_for(MAX(held, 400) + 900);
	int came = first_in ? (int)((first_in - asked) / 1000) : -1, x, y;
	gtk_window_get_position(GTK_WINDOW(win), &x, &y);
	gboolean ok = came >= least && came <= most && (early == 0) == drawn && moves > 0 && x == px;
	printf("%s  %s: it came in after %d ms, in %d steps%s, and stands at %d (its place is %d)\n", ok ? "ok  " : "FAIL", what, came, moves,
	       early ? ", not drawn yet" : ", drawn", x, px);
	wrong += !ok;
	panel_hide();
	run_for(500);
	if (gtk_widget_get_visible(win)) {
		printf("FAIL  %s: closed, it's still there\n", what);
		wrong++;
	}
}

int main(int argc, char **argv)
{
	gtk_init(&argc, &argv);
	keep_running = TRUE;
	panel_build();
	open_it("drawn at once", 0, 0, 700, TRUE);
	open_it("the drawing held up 600 ms", 600, 600, 1100, TRUE);
	open_it("opened again, held up 300 ms", 300, 300, 800, TRUE);
	open_it("never drawn: it comes all the same", 2600, DRAW_WAIT_MS, DRAW_WAIT_MS + 400, FALSE);

	/* A compositor, as far as Today can tell; and what is said on the panel written down as it changes. */
	Display *x = gdk_x11_get_default_xdisplay();
	Window cm = XCreateSimpleWindow(x, DefaultRootWindow(x), -10, -10, 1, 1, 0, 0, 0);
	long one = 1;
	XChangeProperty(x, cm, move_to(), XA_CARDINAL, 32, PropModeReplace, (unsigned char *)&one, 1);
	XSetSelectionOwner(x, gdk_x11_get_xatom_by_name("_NET_WM_CM_S0"), cm, CurrentTime);
	XSync(x, False);
	for (int k = 0; k < 2; k++) {
		really = said_n = said_first = said_last = 0;
		said_back = FALSE;
		panel_show();
		GdkWindow *g = gtk_widget_get_window(win);
		int at_first = said_at(g);
		g_timeout_add(4, watch, g);
		run_for(1500);
		int rx, ry;
		gdk_window_get_origin(g, &rx, &ry);
		gboolean ok = at_first == px + PANEL_W && really == 1 && rx == px && said_n >= 5 && !said_back && said_last < px + 40 && said_at(g) == -1;
		printf("%s  said: from %d to %d in %d places seen, %s; really moved %d time%s, stands at %d; %s\n", ok ? "ok  " : "FAIL", at_first, said_last,
		       said_n, said_back ? "NOT always onwards" : "always onwards", really, really == 1 ? "" : "s", rx, said_at(g) == -1 ? "nothing left said" : "STILL SAID");
		wrong += !ok;
		really = 0;
		panel_hide();
		run_for(60);
		int on_the_way = said_at(g);
		run_for(500);
		ok = on_the_way > px && !gtk_widget_get_visible(win) && really == 0 && said_at(g) == -1;
		printf("%s  said: closed, on its way at %d, then hidden, nothing left said\n", ok ? "ok  " : "FAIL", on_the_way);
		wrong += !ok;
	}
	/* The compositor goes as the panel is open. */
	panel_show();
	run_for(900);
	XDestroyWindow(x, cm);
	XSync(x, False);
	really = 0;
	panel_hide();
	run_for(600);
	gboolean ok = really > 1 && !gtk_widget_get_visible(win) && said_at(gtk_widget_get_window(win)) == -1;
	printf("%s  the compositor gone meanwhile: closed with %d real moves\n", ok ? "ok  " : "FAIL", really);
	wrong += !ok;
	return wrong != 0;
}
