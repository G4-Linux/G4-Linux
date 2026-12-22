/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Control and a click are a right click: the input driver does that (xf86-input-libinput, our patch), and leaves the
 * click alone while a program has the pointer to itself. This tells it when else to: an emulator, a virtual machine
 * or a remote screen in front (the machine in it may have its own idea of Control), and a game that fills the screen.
 * A game in a window is left as the rest: Mines wants its right button. Looked at only when another window comes to
 * the front, or that one fills the screen or stops. */
#include <X11/extensions/XInput2.h>

static struct {
	Window win;             /* the window in front, if whether it fills the screen counts */
	int paused;             /* as the driver was last told (-1: not yet) */
} cc = {None, -1};

static void cc_tell(gboolean pause)
{
	if (cc.paused == pause)
		return;
	/* (An X server with another driver doesn't have it: nothing to tell.) */
	Atom a = XInternAtom(dpy, "G4 Control Click Paused", True);
	int op, ev, err, n = 0, major = 2, minor = 4;
	if (!a || !XQueryExtension(dpy, "XInputExtension", &op, &ev, &err))
		return;
	cc.paused = pause;
	gdk_x11_display_error_trap_push(gdk_display_get_default());
	XIQueryVersion(dpy, &major, &minor);
	XIDeviceInfo *all = XIQueryDevice(dpy, XIAllDevices, &n);
	for (int i = 0; all && i < n; i++) {
		if (all[i].use != XISlavePointer)
			continue;
		int props = 0;
		Atom *p = XIListProperties(dpy, all[i].deviceid, &props);
		for (int j = 0; j < props; j++)
			if (p[j] == a) {
				unsigned char v = pause;
				XIChangeProperty(dpy, all[i].deviceid, a, XA_INTEGER, 8, XIPropModeReplace, &v, 1);
			}
		if (p)
			XFree(p);
	}
	if (all)
		XIFreeDeviceInfo(all);
	gdk_x11_display_error_trap_pop_ignored(gdk_display_get_default());
}

/* Is WHAT one of the words of LIST ("Game;Emulator;")? ("TerminalEmulator" isn't an Emulator.) */
static gboolean cc_among(const char *list, const char *what)
{
	g_auto(GStrv) v = g_strsplit(list ? list : "", ";", -1);
	return g_strv_contains((const char *const *)v, what);
}

/* W is in front now (None: nothing is). */
static void cc_front(Window w)
{
	cc.win = None;
	/* (G4 Linux's own are none of these: at login, no program's .desktop file is read for this) */
	if (!w || facts_for(w)->dock || g_str_has_prefix(facts_for(w)->name ? facts_for(w)->name : "", "g4-")) {
		cc_tell(FALSE);
		return;
	}
	GDesktopAppInfo *d = app_info_find(facts_for(w)->name, facts_for(w)->class);
	const char *cats = d ? g_desktop_app_info_get_categories(d) : NULL;
	if (cc_among(cats, "Emulator") || cc_among(cats, "RemoteAccess")) {
		cc_tell(TRUE);
	} else if (!d || cc_among(cats, "Game")) {
		cc.win = w;
		gdk_x11_display_error_trap_push(gdk_display_get_default());
		XWindowAttributes at;
		if (XGetWindowAttributes(dpy, w, &at) && !(at.your_event_mask & PropertyChangeMask))
			XSelectInput(dpy, w, at.your_event_mask | PropertyChangeMask);
		gdk_x11_display_error_trap_pop_ignored(gdk_display_get_default());
		cc_tell(has_atom(w, "_NET_WM_STATE", "_NET_WM_STATE_FULLSCREEN"));
	} else
		cc_tell(FALSE);
}

static void cc_property(const XPropertyEvent *e)
{
	if (cc.win && e->window == cc.win && e->atom == atom("_NET_WM_STATE"))
		cc_tell(has_atom(cc.win, "_NET_WM_STATE", "_NET_WM_STATE_FULLSCREEN"));
}
