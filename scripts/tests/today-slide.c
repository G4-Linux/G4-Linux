/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Today's panel slides in once it's drawn, never before (see today-slide.sh): its own code, with every place it's put written down,
 * and its drawing held up for a while, as a busy G4 does. */
#include <gtk/gtk.h>

static void put(GtkWindow *w, int x, int y);
#define gtk_window_move put
#include "../../apps/today/panel.c"
#undef gtk_window_move




static int moves, early, wrong;
static gint64 asked, first_in;

static void put(GtkWindow *w, int x, int y)
{
	gtk_window_move(w, x, y);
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
	return wrong != 0;
}
