/* SPDX-License-Identifier: GPL-2.0-or-later */
/* linger.h: staying open a while after the last window closes, so
 * the next window opens at once (on a G4, a fresh start takes a second or two of GTK
 * starting again; a window from a running app, under half a second).
 *
 * When the last window closes the app holds itself open for five minutes, then quits by
 * its own Quit. It goes sooner if memory runs low: looked at when the last window closes
 * and once a minute while waiting, and at no other time (no timer runs otherwise). A
 * new window ends the wait. Quit itself (Ctrl-Q, the menu bar, the Dock) quits at once.
 * A second copy (the NO_UNIQUE switch, or no session bus) quits with its last window,
 * as before: no later start would find it.
 *
 * It also gives the app a "quit" action (app.quit on the session bus), so the Dock can
 * quit it when it has no window to close. That action is the app's own Quit where it
 * has one (Notes, Stickies and Text: they save or ask about unsaved changes first);
 * otherwise it asks each window to close, as its close button would, and the app
 * quits once the last has gone, without waiting. An app's own Quit must end the app
 * (g_application_quit), not just close its windows, or it would stay a while.
 *
 * Waiting: started ahead of time, out of sight. With G4_WAITING=1 (the Dock's programs, once the Mac is quiet
 * after login: g4-shell's ready.h) the app starts and draws its window as ever, but the window is marked
 * _G4_WAITING before it's mapped, and g4-wm keeps it out of sight and out of every list. The next start of any
 * kind (the Dock's click, a command, a file to open) is handed over to it as always; the app is told first
 * (FRESH: what a day or a changed file has made old is put right), the start is handled, and the mark comes off:
 * the window is there. linger_came() is TRUE while that start is handled, for an app that would open another
 * window at each (Text). An app that can wait calls linger_can_wait after linger_install; one that can't
 * doesn't, and isn't on ready.h's list. While it waits an app asks nothing, says nothing and plays nothing
 * (linger_waiting()), and sends nothing over the network. If the app is running already, a waiting start ends at
 * once. SIGUSR1 ends one that still waits, and does nothing to one that has been shown.
 *
 * The same file is in each app that lingers (calculator, guide, lathe, notes, stickies, text) or that only waits
 * (settings: it goes with its window, as ever): each is packed from its own folder.
 *
 *   G4_NO_LINGER=1         quit with the last window, as before
 *   G4_LINGER_SECONDS=N    wait N seconds, not 300 (for tests); looked at every N/5 s
 *   G4_LINGER_LOW_KB=N     "low": less than N kB available (for tests) */
#pragma once

#include <glib-unix.h>
#include <gtk/gtk.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/resource.h>

static struct {
	GtkApplication *app;
	void (*quit)(void);     /* the app's own Quit, or NULL: g_application_quit */
	guint timer;
	int left;               /* looks left before it goes */
	gboolean held;
	gboolean quitting;      /* asked to quit: go with the last window, not after it */
	gboolean waiting;       /* started ahead of time, its window out of sight */
	gboolean came;          /* the start being handled is the one it waited for */
	void (*fresh)(void);
	void (*before)(GApplication *, GVariant *);     /* GtkApplication's own */
	void (*after)(GApplication *, GVariant *);
} linger;

/* Little memory left: under a tenth of the Mac's, or 48 MB, available (MemAvailable). */
static gboolean linger_memory_low(void)
{
	FILE *f = fopen("/proc/meminfo", "r");
	if (!f)
		return FALSE;
	char line[128];
	long total = 0, avail = -1, v;
	while (fgets(line, sizeof line, f)) {
		if (sscanf(line, "MemTotal: %ld", &v) == 1)
			total = v;
		else if (sscanf(line, "MemAvailable: %ld", &v) == 1)
			avail = v;
	}
	fclose(f);
	const char *low = g_getenv("G4_LINGER_LOW_KB");
	long limit = low ? atol(low) : MAX(48 * 1024, total / 10);
	return avail >= 0 && avail < limit;
}

static void linger_quit(void)
{
	if (linger.quit)
		linger.quit();
	else
		g_application_quit(G_APPLICATION(linger.app));
}

static void linger_stop(void)
{
	if (linger.timer)
		g_source_remove(linger.timer);
	linger.timer = 0;
	if (linger.held) {
		linger.held = FALSE;
		g_application_release(G_APPLICATION(linger.app));
	}
}

static gboolean linger_tick(gpointer u)
{
	(void)u;
	if (--linger.left > 0 && !linger_memory_low())
		return G_SOURCE_CONTINUE;
	linger.timer = 0;
	linger_quit();
	linger_stop();
	return G_SOURCE_REMOVE;
}

static void linger_on_removed(GtkApplication *app, GtkWindow *w, gpointer u)
{
	(void)w;
	(void)u;
	if (gtk_application_get_windows(app) || linger.held)
		return;
	if (linger.quitting || linger_memory_low()) {
		linger_quit();
		return;
	}
	const char *s = g_getenv("G4_LINGER_SECONDS");
	int secs = s && atoi(s) > 0 ? atoi(s) : 300;
	linger.left = 5;
	g_application_hold(G_APPLICATION(app));
	linger.held = TRUE;
	linger.timer = g_timeout_add_seconds(MAX(1, secs / 5), linger_tick, NULL);
}

static void linger_on_added(GtkApplication *app, GtkWindow *w, gpointer u)
{
	(void)app;
	(void)w;
	(void)u;
	linger.quitting = FALSE;        /* (a new window: someone is using it after all) */
	linger_stop();
}

static void linger_on_quit_action(GSimpleAction *a, GVariant *p, gpointer u)
{
	(void)a;
	(void)p;
	(void)u;
	if (linger.quit) {
		linger_stop();
		linger.quit();
		return;
	}
	GList *open = g_list_copy(gtk_application_get_windows(linger.app));
	if (!open) {
		linger_stop();
		linger_quit();
		return;
	}
	linger.quitting = TRUE;
	for (GList *l = open; l; l = l->next)
		gtk_window_close(l->data);
	g_list_free(open);
}

/* Before g_application_run. QUIT: the app's own Quit (NULL: g_application_quit). */
static G_GNUC_UNUSED void linger_install(GtkApplication *app, void (*quit)(void))
{
	linger.app = app;
	linger.quit = quit;
	if (!g_action_map_lookup_action(G_ACTION_MAP(app), "quit")) {
		GSimpleAction *a = g_simple_action_new("quit", NULL);
		g_signal_connect(a, "activate", G_CALLBACK(linger_on_quit_action), NULL);
		g_action_map_add_action(G_ACTION_MAP(app), G_ACTION(a));
		g_object_unref(a);
	}
	if (g_getenv("G4_NO_LINGER") || (g_application_get_flags(G_APPLICATION(app)) & G_APPLICATION_NON_UNIQUE))
		return;
	g_signal_connect(app, "window-added", G_CALLBACK(linger_on_added), NULL);
	g_signal_connect_after(app, "window-removed", G_CALLBACK(linger_on_removed), NULL);
}

/* ---- Waiting out of sight ---- */

static G_GNUC_UNUSED gboolean linger_waiting(void) { return linger.waiting; }
static G_GNUC_UNUSED gboolean linger_came(void) { return linger.came; }

/* Every window of the app's own is marked before it's mapped: its main one, and any it opens meanwhile. */
static gboolean linger_on_realize(GSignalInvocationHint *h, guint n, const GValue *v, gpointer u)
{
	(void)h;
	(void)n;
	(void)u;
	GtkWidget *w = g_value_get_object(v);
	if (!linger.waiting)
		return FALSE;           /* (no more to mark) */
	const gulong one = 1;
	if (GTK_IS_WINDOW(w) && gtk_window_get_window_type(GTK_WINDOW(w)) == GTK_WINDOW_TOPLEVEL)
		gdk_property_change(gtk_widget_get_window(w), gdk_atom_intern_static_string("_G4_WAITING"),
				    gdk_atom_intern_static_string("CARDINAL"), 32, GDK_PROP_MODE_REPLACE, (const guchar *)&one, 1);
	return TRUE;
}

/* It was started to give way to everything, and to be the first to go when memory is short: no longer. (Each of
 * its threads has a priority of its own. Going back up is allowed where the login lets it: g4-dm.) */
static void linger_like_any_other(void)
{
	g_autoptr(GDir) d = g_dir_open("/proc/self/task", 0, NULL);
	for (const char *n; d && (n = g_dir_read_name(d));)
		if (setpriority(PRIO_PROCESS, (id_t)atoi(n), 0))
			break;
	FILE *f = fopen("/proc/self/oom_score_adj", "w");
	if (f) {
		fputs("0", f);
		fclose(f);
	}
}

/* Another start has come over the bus: GApplication calls these two round its "activate", "open" and "command-line".
 * (GLib 2.88 calls them round the program's own first start as well, 2.84 doesn't. That one isn't what it waits for, and
 * is told by its coming before the main loop runs, where all that the bus brings is handled.) */
static void linger_before_start(GApplication *app, GVariant *data)
{
	if (linger.waiting && g_main_depth() > 0) {
		linger.waiting = FALSE;
		linger.came = TRUE;
		linger_like_any_other();
	}
	linger.before(app, data);
	if (linger.came && linger.fresh)
		linger.fresh();
}

static void linger_after_start(GApplication *app, GVariant *data)
{
	linger.after(app, data);
	if (!linger.came)
		return;
	linger.came = FALSE;
	GList *all = gtk_window_list_toplevels();
	for (GList *l = all; l; l = l->next)
		if (gtk_window_get_window_type(l->data) == GTK_WINDOW_TOPLEVEL && gtk_widget_get_window(l->data))
			gdk_property_delete(gtk_widget_get_window(l->data), gdk_atom_intern_static_string("_G4_WAITING"));
	g_list_free(all);
}

/* Not wanted after all (memory is short, or it has grown old): gone, unless it has just been shown. */
static gboolean linger_on_leave(gpointer u)
{
	(void)u;
	if (linger.waiting)
		g_application_quit(G_APPLICATION(linger.app));
	return G_SOURCE_CONTINUE;
}

/* Is there one running? Then this start has nothing to do; anything handed over would bring that one forward. */
static gint linger_on_options(GApplication *app, GVariantDict *o, gpointer u)
{
	(void)o;
	(void)u;
	g_autoptr(GError) e = NULL;
	if (!linger.waiting)
		return -1;
	if (!g_application_register(app, NULL, &e) || g_application_get_is_remote(app))
		return 0;
	return -1;
}

/* GTK is there now, and the app hasn't made a window yet (linger_can_wait came before its own "startup"). */
static void linger_on_startup(GApplication *app, gpointer u)
{
	(void)app;
	(void)u;
	g_type_class_unref(g_type_class_ref(GTK_TYPE_WIDGET));
	g_signal_add_emission_hook(g_signal_lookup("realize", GTK_TYPE_WIDGET), 0, linger_on_realize, NULL, NULL);
}

/* After linger_install, if that's called, and before the app's own signals are connected. FRESH (or NULL): what has grown old while it waited put right, before the start is handled. */
static G_GNUC_UNUSED void linger_can_wait(GtkApplication *app, void (*fresh)(void))
{
	const char *w = g_getenv("G4_WAITING");
	gboolean wanted = w && *w == '1';
	g_unsetenv("G4_WAITING");       /* (not for what it starts) */
	if (!wanted)
		return;
	if (g_application_get_flags(G_APPLICATION(app)) & G_APPLICATION_NON_UNIQUE)
		exit(0);                /* (nobody could ever hand over to it) */
	linger.app = app;
	linger.waiting = TRUE;
	linger.fresh = fresh;
	GApplicationClass *k = G_APPLICATION_GET_CLASS(app);
	linger.before = k->before_emit;
	linger.after = k->after_emit;
	k->before_emit = linger_before_start;
	k->after_emit = linger_after_start;
	g_unix_signal_add(SIGUSR1, linger_on_leave, NULL);
	g_signal_connect(app, "handle-local-options", G_CALLBACK(linger_on_options), NULL);
	g_signal_connect(app, "startup", G_CALLBACK(linger_on_startup), NULL);
}
