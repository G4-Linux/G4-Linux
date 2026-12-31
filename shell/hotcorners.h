/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * hotcorners.h: Hot Corners (g4-shell): System Settings > Desktop & Dock >
 * Hot Corners… writes ~/.config/g4linux/hot-corners, and g4-shell --open hotcorners has it
 * read again:
 *
 *   top-left=none
 *   top-right=notification-center
 *   bottom-left=launchpad
 *   bottom-right=desktop
 *
 * Each corner: none (the default), launchpad, notification-center, lock-screen (g4-lock
 * --now), or g4-compositor's overview: mission-control, application-windows or desktop,
 * asked for through _G4_OVERVIEW on the root window (all, app or desktop), as F9-F11
 * would. Without the compositor running, desktop is g4-wm's: _NET_SHOWING_DESKTOP, which
 * hides the workspace's windows until the corner is reached again or one is chosen; the
 * other two then do nothing (Settings shows them greyed, saying what they need).
 *
 * A corner with something to do gets a window of its own: one pixel, input only and
 * above the rest, whose EnterNotify is the pointer reaching the corner. Nothing else: no
 * timer, no looking where the pointer is; a corner with nothing to do has no window. Not
 * while a button is held (a drag), nor when a grab moved the pointer (a menu).
 *
 * Once only, until the pointer has gone: having acted, the window grows to HC_NEAR pixels
 * square, and only the pointer leaving that (not a window put over it, as Launchpad's)
 * makes it one pixel again, ready. So a pointer pressed into the corner, wavering a pixel
 * or two, doesn't open and close Launchpad over and over. A corner made with the pointer
 * already in it (g4-shell starting again, a corner just chosen) starts so too: it doesn't
 * lock the screen as the session starts.
 *
 * They're above every window, and have to be put there again whenever windows came or another is
 * in front: g4-wm lays all the others right below a new window that comes on top, so above the
 * corners, the desktop's too, which covers the whole screen. While a film or a game is in front
 * that fills the screen, they're below everything (hotcorners_stack), and the pointer is its own.
 *
 * And a corner that's reached looks what is there, and does nothing over whatever fills the
 * screen (hc_covered): a film behind another window, or an old game that asks no window
 * manager, which nobody hears of here.
 */

#define HC_NEAR 6

static const char *const hc_names[4] = {"top-left", "top-right", "bottom-left", "bottom-right"};
static Window hc_win[4];
static char *hc_action[4];
static gboolean hc_spent[4];                /* acted: waiting for the pointer to go */
static Window hc_front;                     /* the window in front */

static gboolean hc_any(void) { return hc_win[0] || hc_win[1] || hc_win[2] || hc_win[3]; }

/* The corner's window: one pixel, or HC_NEAR square once it has acted. */
static void hc_place(int i, int size)
{
	/* (The main display's corners.) */
	XMoveResizeWindow(dpy, hc_win[i], MX + (i & 1 ? SW - size : 0), MY + (i & 2 ? SH - size : 0), size, size);
}

/* Whether the compositor is drawing the screen (it holds _NET_WM_CM_Sn): All Windows,
 * Application Windows and its Desktop are its. */
static gboolean hc_compositor(void)
{
	char name[32];
	g_snprintf(name, sizeof name, "_NET_WM_CM_S%d", DefaultScreen(dpy));
	return XGetSelectionOwner(dpy, atom(name)) != None;
}

static void hc_act(const char *what)
{
	if (!strcmp(what, "launchpad"))
		launchpad_toggle();
	else if (!strcmp(what, "notification-center"))
		note_on_bar(gtk_widget_get_parent(note_area), NULL, NULL);   /* (as its menu bar item clicked) */
	else if (!strcmp(what, "lock-screen"))
		run("g4-lock --now");
	else {
		const char *v = !strcmp(what, "mission-control") ? "all" : !strcmp(what, "application-windows") ? "app"
			      : !strcmp(what, "desktop") ? "desktop" : NULL;
		if (v && !strcmp(v, "desktop") && !hc_compositor()) {
			/* No compositor to slide the windows aside: g4-wm hides them, and the
			 * corner again (or choosing one) brings them back. */
			unsigned long n = 0, *on = prop(root, "_NET_SHOWING_DESKTOP", &n);
			tell(root, "_NET_SHOWING_DESKTOP", !(n && on[0]), 0, 0);
			if (on)
				XFree(on);
		} else if (v)
			XChangeProperty(dpy, root, atom("_G4_OVERVIEW"), XA_STRING, 8, PropModeReplace, (const unsigned char *)v, strlen(v));
	}
}

/* Is there a window at the corner that fills the screen, whoever put it there? Through all of them, not the topmost
 * alone: the menu bar or the Dock may have been brought over a film. (Only what can be seen and takes the pointer:
 * not the other corners, the Dock's edge, nor the compositor's own window; and the desktop's doesn't count, dh_fills.) */
static gboolean hc_covered(int i)
{
	Window r, parent, *kids = NULL;
	gboolean covered = FALSE;
	unsigned int n = 0;
	int x = MX + (i & 1 ? SW - 1 : 0), y = MY + (i & 2 ? SH - 1 : 0);
	gdk_x11_display_error_trap_push(gdk_display_get_default());
	if (XQueryTree(dpy, root, &r, &parent, &kids, &n) && kids) {
		for (unsigned int k = n; k-- > 0 && !covered;) {
			XWindowAttributes a;
			if (!XGetWindowAttributes(dpy, kids[k], &a) || a.map_state != IsViewable || a.class != InputOutput ||
			    x < a.x || y < a.y || x >= a.x + a.width + 2 * a.border_width || y >= a.y + a.height + 2 * a.border_width)
				continue;
			covered = !shaped_to_nothing(kids[k]) && dh_fills(kids[k]);
		}
		XFree(kids);
	}
	gdk_x11_display_error_trap_pop_ignored(gdk_display_get_default());
	return covered;
}

static void hotcorners_stack(void);

static GdkFilterReturn hc_event(GdkXEvent *x, GdkEvent *e, gpointer u)
{
	(void)e; (void)u;
	XEvent *ev = (XEvent *)x;
	if (ev->type == PropertyNotify && hc_front && ev->xproperty.window == hc_front && ev->xproperty.atom == atom("_NET_WM_STATE"))
		hotcorners_stack();
	if (ev->type != EnterNotify && ev->type != LeaveNotify)
		return GDK_FILTER_CONTINUE;
	for (int i = 0; i < 4; i++)
		if (hc_win[i] && ev->xcrossing.window == hc_win[i]) {
			XCrossingEvent *c = &ev->xcrossing;
			if (ev->type == EnterNotify && !hc_spent[i] && c->mode == NotifyNormal &&
			    !(c->state & (Button1Mask | Button2Mask | Button3Mask)) && !hc_covered(i)) {
				hc_spent[i] = TRUE;
				hc_place(i, HC_NEAR);
				hc_act(hc_action[i]);
			} else if (ev->type == LeaveNotify && hc_spent[i]) {
				/* Gone from the corner (not just covered): ready again. */
				int px = c->x_root - MX, py = c->y_root - MY;
				int dx = i & 1 ? SW - 1 - px : px, dy = i & 2 ? SH - 1 - py : py;
				if (dx >= HC_NEAR || dy >= HC_NEAR) {
					hc_spent[i] = FALSE;
					hc_place(i, 1);
				}
			}
			return GDK_FILTER_REMOVE;
		}
	return GDK_FILTER_CONTINUE;
}

/* The screen changed size: each corner's window to its new corner. */
static void hotcorners_moved(void)
{
	for (int i = 0; i < 4; i++)
		if (hc_win[i])
			hc_place(i, hc_spent[i] ? HC_NEAR : 1);
}

/* Above every window; or, while a film or a game is in front and fills the screen, below them all. */
static void hotcorners_stack(void)
{
	if (!hc_any())
		return;
	gboolean film = hc_front && dh_fills(hc_front);      /* (g4-wm gives a window its size before it says "full screen", or "not any more") */
	for (int i = 0; i < 4; i++)
		if (hc_win[i])
			(film ? XLowerWindow : XRaiseWindow)(dpy, hc_win[i]);
	XFlush(dpy);
}

/* This window is in front now (None: nothing is). It says when it fills the screen, or no longer does. */
static void hotcorners_front(Window w)
{
	if (w && w != hc_front && hc_any()) {
		gdk_x11_display_error_trap_push(gdk_display_get_default());
		XWindowAttributes at;
		if (XGetWindowAttributes(dpy, w, &at) && !(at.your_event_mask & PropertyChangeMask))
			XSelectInput(dpy, w, at.your_event_mask | PropertyChangeMask);
		gdk_x11_display_error_trap_pop_ignored(gdk_display_get_default());
	}
	hc_front = w;
}

static void hotcorners_load(void)
{
	static gboolean filtering;
	g_autofree char *f = settings_file("hot-corners"), *text = NULL;
	g_file_get_contents(f, &text, NULL, NULL);
	for (int i = 0; i < 4; i++) {
		g_free(hc_action[i]);
		hc_action[i] = conf_get(text, hc_names[i]);
		gboolean wanted = hc_action[i] && *hc_action[i] && strcmp(hc_action[i], "none");
		if (!wanted && hc_win[i]) {
			XDestroyWindow(dpy, hc_win[i]);
			hc_win[i] = 0;
		} else if (wanted && !hc_win[i]) {
			XSetWindowAttributes a = {.override_redirect = True, .event_mask = EnterWindowMask | LeaveWindowMask};
			hc_spent[i] = FALSE;
			hc_win[i] = XCreateWindow(dpy, root, MX + (i & 1 ? SW - 1 : 0), MY + (i & 2 ? SH - 1 : 0), 1, 1, 0, 0, InputOnly,
						  CopyFromParent, CWOverrideRedirect | CWEventMask, &a);
			XStoreName(dpy, hc_win[i], "g4-hot-corner");
			Window r, child;
			int px, py, wx, wy;
			unsigned int m;
			if (!XQueryPointer(dpy, root, &r, &child, &px, &py, &wx, &wy, &m))
				px = py = -HC_NEAR;
			px -= MX;
			py -= MY;
			if ((i & 1 ? SW - 1 - px : px) < HC_NEAR && (i & 2 ? SH - 1 - py : py) < HC_NEAR &&
			    px >= 0 && py >= 0 && px < SW && py < SH) {
				hc_spent[i] = TRUE;         /* (already there: not until it has gone) */
				hc_place(i, HC_NEAR);
			}
			XMapRaised(dpy, hc_win[i]);
		}
		if (wanted && !filtering) {
			gdk_window_add_filter(NULL, hc_event, NULL);
			filtering = TRUE;
		}
	}
	hc_front = None;                    /* (nothing asked of it while there was no corner) */
	hotcorners_front(last_active);
	hotcorners_stack();
	XFlush(dpy);
}
