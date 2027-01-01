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
 * Included by g4-shell.c after keepawake.h; powerkey_start() beside keepawake_start().
 */
#include <X11/extensions/scrnsaver.h>
#include <gio/gunixfdlist.h>

#define POWER_WOKE_MS 500    /* the screen came on this long before the key at most: the key did it */
#define POWER_WAIT_MS 200    /* g4-lock has brightened a dimmed screen by then, and said so */

static int power_lock = -1;              /* elogind's, open for good */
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
	if (power_lock < 0)
		return;
	key_power = XKeysymToKeycode(dpy, XF86XK_PowerOff);
	gdk_x11_display_error_trap_push(gdk_display_get_default());
	if (key_power)
		XGrabKey(dpy, key_power, AnyModifier, root, False, GrabModeAsync, GrabModeAsync);
	gdk_x11_display_error_trap_pop_ignored(gdk_display_get_default());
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
	if (i >= 0 && files)
		power_lock = g_unix_fd_list_get(files, i, &e);      /* (a copy of our own, closed in the programs we start) */
	if (power_lock < 0)
		g_printerr("g4-shell: elogind keeps the power key: %s\n", e ? e->message : "no lock");
	powerkey_grab();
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
