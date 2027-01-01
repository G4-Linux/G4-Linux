/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * powerkey.h: the power key asks first (G4 Linux 27).
 *
 * elogind shuts the Mac down the moment the power key is pressed, in good order but without a question, and what
 * wasn't saved is lost. A screen that has gone dark looks like a Mac asleep, and many people wake one with that key.
 *
 * So the desktop asks elogind to leave the key to it (an inhibitor lock, "handle-power-key"), and takes it from the X
 * server instead: the question with Restart, Sleep, Cancel and Shut Down. Where the key only woke the Mac (the screen
 * was off, or dimmed before going off) it does nothing else. While the screen is locked or the screen saver is up,
 * g4-lock has the keyboard and the key doesn't come here.
 *
 * The lock lasts as long as its file is open. With no desktop (the login window, a desktop that has stopped) the key
 * shuts the Mac down as before, and so it does where elogind says no: the key is taken only once the lock is there.
 *
 * A picture that has frozen must not take the key with it: it's the one way left to shut down in good order. So a
 * thread asks twice a minute whether the X server (over a connection of its own) and the desktop still answer. If one
 * of them doesn't within ten seconds, the lock is let go, and asked for again once both are back.
 *
 * Included by g4-shell.c after keepawake.h; powerkey_start() beside keepawake_start().
 */
#include <X11/extensions/scrnsaver.h>
#include <gio/gunixfdlist.h>
#include <poll.h>
#include <xcb/xcb.h>

#define POWER_WOKE_MS 500    /* the screen came on this long before the key at most: the key did it */
#define POWER_WAIT_MS 200    /* g4-lock has brightened a dimmed screen by then, and said so */

#define POWER_BEAT_S 30      /* how often the thread asks */
#define POWER_STILL_MS 10000 /* no answer for so long: frozen */

static int power_lock = -1;              /* elogind's; the thread takes it away with an atomic exchange */
static GMutex power_mutex;
static GCond power_cond;
static gboolean power_here;              /* the desktop has answered the thread */
static gboolean power_watched;           /* there is a thread */
static KeyCode key_power;
static int saver_event = -1;             /* MIT-SCREEN-SAVER's events */
static gboolean was_lit, was_undimmed;   /* (ever: X's clock has no time that means never) */
static Time lit_at, undimmed_at, power_at;
static guint power_timer;

static gboolean power_ask(gpointer u)
{
	(void)u;
	power_timer = 0;
	Atom type;
	int format;
	unsigned long n = 0, left;
	unsigned char *v = NULL;
	XGetWindowProperty(dpy, root, atom("_G4_LOCK_DIMMED"), 0, 1, False, AnyPropertyType, &type, &format, &n, &left, &v);
	if (v)
		XFree(v);
	if (n || (was_undimmed && (gint32)(undimmed_at - power_at) >= -POWER_WOKE_MS) || questions)
		return G_SOURCE_REMOVE;
	g_autofree char *q = g_strdup_printf(_("Shut down the %s now?"), machine_kind());
	switch (question(q, _("Save your work first: programs that are open will close."), _("Shut Down"), TRUE)) {
	case GTK_RESPONSE_OK: run("loginctl poweroff"); break;
	case ANSWER_RESTART:  run("loginctl reboot"); break;
	case ANSWER_SLEEP:    run("loginctl suspend"); break;
	}
	return G_SOURCE_REMOVE;
}

/* Every event comes by here (X's about the screen saver names no window we know): when the screen came on, or was brightened. */
static void powerkey_woke(XEvent *ev)
{
	if (saver_event >= 0 && ev->type == saver_event + ScreenSaverNotify) {
		XScreenSaverNotifyEvent *s = (XScreenSaverNotifyEvent *)ev;
		if (s->state == ScreenSaverOff) {
			lit_at = s->time;
			was_lit = TRUE;
		}
	} else if (ev->type == PropertyNotify && ev->xproperty.state == PropertyDelete && ev->xproperty.atom == atom("_G4_LOCK_DIMMED")) {
		undimmed_at = ev->xproperty.time;
		was_undimmed = TRUE;
	}
}

/* The root window's events; TRUE: it was the power key. */
static gboolean powerkey_event(XEvent *ev)
{
	if (ev->type != KeyPress || !key_power || ev->xkey.keycode != key_power)
		return FALSE;
	power_at = ev->xkey.time;
	if (!questions && !power_timer && !(was_lit && (guint32)(power_at - lit_at) <= POWER_WOKE_MS))
		power_timer = g_timeout_add(POWER_WAIT_MS, power_ask, NULL);
	return TRUE;
}

/* (again when the keyboard's layout has changed: grab_volume_keys) */
static void powerkey_grab(void)
{
	if (g_atomic_int_get(&power_lock) < 0)
		return;
	key_power = XKeysymToKeycode(dpy, XF86XK_PowerOff);
	gdk_x11_display_error_trap_push(gdk_display_get_default());
	if (key_power)
		XGrabKey(dpy, key_power, AnyModifier, root, False, GrabModeAsync, GrabModeAsync);
	gdk_x11_display_error_trap_pop_ignored(gdk_display_get_default());
}

static void power_bus_there(GObject *o, GAsyncResult *r, gpointer u);

static gboolean power_again(gpointer u)
{
	(void)u;
	if (g_atomic_int_get(&power_lock) < 0)
		g_bus_get(G_BUS_TYPE_SYSTEM, NULL, power_bus_there, NULL);
	return G_SOURCE_REMOVE;
}

static gboolean power_answer(gpointer u)
{
	(void)u;
	g_mutex_lock(&power_mutex);
	power_here = TRUE;
	g_cond_signal(&power_cond);
	g_mutex_unlock(&power_mutex);
	return G_SOURCE_REMOVE;
}

static void power_let_go(const char *who)
{
	int f = g_atomic_int_get(&power_lock);
	if (f >= 0 && g_atomic_int_compare_and_exchange(&power_lock, f, -1)) {
		close(f);
		g_printerr("g4-shell: %s doesn't answer: the power key shuts down without a question\n", who);
	}
}

/* The thread. It waits for each answer to the end, so nothing piles up behind something frozen. */
static gpointer power_watch(gpointer u)
{
	(void)u;
	xcb_connection_t *c = xcb_connect(NULL, NULL);
	while (!xcb_connection_has_error(c)) {
		g_usleep(POWER_BEAT_S * G_USEC_PER_SEC);

		xcb_get_input_focus_cookie_t k = xcb_get_input_focus(c);      /* (the cheapest question there is) */
		xcb_flush(c);
		struct pollfd f = { .fd = xcb_get_file_descriptor(c), .events = POLLIN };
		if (poll(&f, 1, POWER_STILL_MS) == 0)
			power_let_go("the X server");
		free(xcb_get_input_focus_reply(c, k, NULL));

		g_mutex_lock(&power_mutex);
		power_here = FALSE;
		g_idle_add_full(G_PRIORITY_HIGH, power_answer, NULL, NULL);
		gint64 end = g_get_monotonic_time() + POWER_STILL_MS * G_TIME_SPAN_MILLISECOND;
		while (!power_here)
			if (!g_cond_wait_until(&power_cond, &power_mutex, end)) {
				power_let_go("the desktop");
				while (!power_here)
					g_cond_wait(&power_cond, &power_mutex);
			}
		g_mutex_unlock(&power_mutex);

		if (g_atomic_int_get(&power_lock) < 0)
			g_idle_add(power_again, NULL);
	}
	xcb_disconnect(c);
	return NULL;
}

static void power_lock_there(GObject *bus, GAsyncResult *r, gpointer u)
{
	(void)u;
	g_autoptr(GError) e = NULL;
	g_autoptr(GUnixFDList) files = NULL;
	g_autoptr(GVariant) v = g_dbus_connection_call_with_unix_fd_list_finish(G_DBUS_CONNECTION(bus), &files, r, &e);
	gint32 i = -1;
	if (v)
		g_variant_get(v, "(h)", &i);
	int lock = i >= 0 && files ? g_unix_fd_list_get(files, i, &e) : -1;      /* (a copy of our own, closed in the programs we start) */
	if (lock < 0) {
		g_printerr("g4-shell: elogind keeps the power key: %s\n", e ? e->message : "no lock");
		return;
	}
	if (!g_atomic_int_compare_and_exchange(&power_lock, -1, lock)) {
		close(lock);      /* (asked twice) */
		return;
	}
	powerkey_grab();
	if (!power_watched) {
		power_watched = TRUE;
		g_thread_unref(g_thread_new("power key", power_watch, NULL));
	}
}

static void power_bus_there(GObject *o, GAsyncResult *r, gpointer u)
{
	(void)o; (void)u;
	g_autoptr(GError) e = NULL;
	GDBusConnection *c = g_bus_get_finish(r, &e);
	if (!c)
		return;
	g_dbus_connection_set_exit_on_close(c, FALSE);
	g_dbus_connection_call_with_unix_fd_list(c, "org.freedesktop.login1", "/org/freedesktop/login1", "org.freedesktop.login1.Manager",
		"Inhibit", g_variant_new("(ssss)", "handle-power-key", "G4 Linux", "The power key asks first", "block"),
		G_VARIANT_TYPE("(h)"), G_DBUS_CALL_FLAGS_NONE, 10000, NULL, NULL, power_lock_there, NULL);
}

static void powerkey_start(void)
{
	int error;
	if (XScreenSaverQueryExtension(dpy, &saver_event, &error))
		XScreenSaverSelectInput(dpy, root, ScreenSaverNotifyMask);
	else
		saver_event = -1;
	g_bus_get(G_BUS_TYPE_SYSTEM, NULL, power_bus_there, NULL);
}
