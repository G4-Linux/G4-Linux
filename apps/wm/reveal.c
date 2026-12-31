/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Full screen: the window has the whole screen, the menu bar and the
 * Dock out of the way; the pointer at the top edge of the screen brings the menu bar over
 * it, at the bottom edge the Dock (or at the left or right, if the Dock is there), and they
 * go again once the pointer has left them (not while one of their menus is open, nor while
 * a button is held). A Dock that hides (it reserves no room) doesn't come.
 *
 * The edges are two invisible windows, a pixel high, across the full-screen window's
 * screen and above it, there only while a full-screen window is in front. Brought over it,
 * the panels are in a layer of their own above full screen (stack.c's L_REVEAL).
 *
 * Not over a game: a full-screen window that hides the pointer (as SDL games do) is
 * steering with the mouse, not reaching for the menu bar, so its edges bring nothing up
 * (XFixes says when the pointer's picture changes: over the full-screen window, a blank
 * one is a game's). And a button held down keeps a panel up only if it was pressed
 * there: one held since before (firing, in a game) doesn't.
 *
 * Nor for a pointer that was resting at the edge already when the window went full screen:
 * nobody reached for anything. A game that starts so holds the pointer from then on, and
 * the menu bar would lie over it for good. It has to leave the edge first. */
#include "wm.h"

#include <X11/extensions/Xfixes.h>
#include <time.h>

#define REVEAL_CHECK_MS 120     /* how often, while shown, it looks whether the pointer has left */

static Window edge[2];          /* 0: the top edge, 1: the Dock's */
static int dock_edge = 3;       /* which that is, as struts count them: 0 left, 1 right, 3 the bottom; -1: none */
static bool shown[2];           /* the menu bar (0) or the Dock (1) brought over full screen */
static bool up[2];              /* the edge is there */
static bool resting[2];         /* the pointer was on it when it came: not till it has left */
static Rect on;                 /* the screen the full-screen window is on */
static double next_check;
static unsigned held_at_reveal[2];  /* the buttons already down when the panel came up */
static int cursor_event = -1;   /* XFixesCursorNotify, with XFixes */
static Client *hid_cursor;      /* the full-screen window that hides the pointer (a game) */
static Cursor blank;            /* the edges' pointer over such a window: none either */

void reveal_init(void)
{
	int ev, er;
	if (!XFixesQueryExtension(dpy, &ev, &er))
		return;
	cursor_event = ev + XFixesCursorNotify;
	XFixesSelectCursorInput(dpy, root, XFixesDisplayCursorNotifyMask);
	Pixmap p = XCreatePixmap(dpy, root, 1, 1, 1);
	XColor black = {0};
	blank = XCreatePixmapCursor(dpy, p, p, &black, &black, 0, 0);
	XFreePixmap(dpy, p);
}

static double now_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

/* Which edge a panel belongs to: the strut it reserves, else the half of the screen it's in. */
static int side_of(Client *c)
{
	if (c->strut[2] > 0)
		return 0;
	if (c->strut[0] > 0 || c->strut[1] > 0 || c->strut[3] > 0)
		return 1;
	Rect f = frame_rect(c);
	return f.y + f.h / 2 < sh / 2 ? 0 : 1;
}

bool reveal_over_fullscreen(Client *c)
{
	return c->type == T_DOCK && shown[side_of(c)];
}

/* Where the Dock is, by the room it reserves. */
static int find_dock_edge(void)
{
	for (Client *c = clients; c; c = c->next)
		if (c->type == T_DOCK && c->visible)
			for (int s = 0; s < 4; s++)
				if (s != 2 && c->strut[s] > 0)
					return s;
	return -1;
}

static Rect edge_rect(int i)
{
	if (i && dock_edge == 0)
		return (Rect){on.x, on.y, 1, on.h};
	if (i && dock_edge == 1)
		return (Rect){on.x + on.w - 1, on.y, 1, on.h};
	return (Rect){on.x, i ? on.y + on.h - 1 : on.y, on.w, 1};
}

/* Where the pointer keeps a panel up: its window, and what's between that and its edge of the screen (a Classic Dock floats
 * a little off it, and the pointer that brings it is on the very edge); of a Dock at the side, whose window has room for
 * names, only as far as its icons grow. */
static Rect panel_rect(Client *c)
{
	Rect f = frame_rect(c), m = monitor_of(c);
	int right = f.x + f.w;
	if (c->strut[0] > 0) {
		f.w = MIN(right, (int)c->strut[0] + 48) - m.x;
		f.x = m.x;
	} else if (c->strut[1] > 0) {
		f.x = MAX(f.x, sw - (int)c->strut[1] - 48);
		f.w = m.x + m.w - f.x;
	} else if (c->strut[3] > 0) {
		f.h = m.y + m.h - f.y;
	}
	return f;
}

static Client *fullscreen_in_front(void)
{
	if (!active || !active->visible)
		return NULL;
	return layer_of(active) == L_FULLSCREEN ? active : NULL;
}

/* The pointer's picture changed (XFixes). Over the full-screen window in front, is it
 * blank? Then that window is a game's, and its edges bring nothing up. */
bool reveal_cursor_event(XEvent *e)
{
	if (cursor_event < 0 || e->type != cursor_event)
		return false;
	Client *f = fullscreen_in_front();
	Window rw, cw;
	int px, py, wx, wy;
	unsigned mask;
	if (!f || !XQueryPointer(dpy, root, &rw, &cw, &px, &py, &wx, &wy, &mask) || (cw != f->frame && cw != f->win))
		return true;            /* (over an edge, a panel or another window: says nothing of it) */
	XFixesCursorImage *img = XFixesGetCursorImage(dpy);
	bool empty = true;
	for (int i = 0; img && empty && i < img->width * img->height; i++)
		empty = !(img->pixels[i] & 0xff000000UL);
	if (img)
		XFree(img);
	Client *was = hid_cursor;
	hid_cursor = empty ? f : NULL;
	if (was != hid_cursor) {
		debug("the full-screen window %s the pointer", empty ? "hides" : "shows");
		for (int i = 0; i < 2; i++)
			if (edge[i])
				XDefineCursor(dpy, edge[i], hid_cursor ? blank : None);
	}
	return true;
}

static bool inside(Rect r, int x, int y, int margin)
{
	return x >= r.x - margin && x < r.x + r.w + margin && y >= r.y - margin && y < r.y + r.h + margin;
}

static void hide(int i)
{
	if (shown[i]) {
		shown[i] = false;
		dirty_stack = true;
		debug("the %s back under the full-screen window", i ? "Dock" : "menu bar");
	}
}

/* After each restack: the edges there (and on top) while a full-screen window is in front. */
void reveal_update(void)
{
	Client *f = fullscreen_in_front();
	if (hid_cursor && hid_cursor != f)
		hid_cursor = NULL;      /* (another window in front: it will say) */
	if (!f) {
		for (int i = 0; i < 2; i++) {
			if (edge[i])
				XUnmapWindow(dpy, edge[i]);
			up[i] = resting[i] = false;
			hide(i);
		}
		return;
	}
	on = monitor_of(f);
	dock_edge = find_dock_edge();
	for (int i = 0; i < 2; i++) {
		if (i && dock_edge < 0) {
			if (edge[i])
				XUnmapWindow(dpy, edge[i]);
			up[i] = resting[i] = false;
			hide(i);
			continue;
		}
		if (!edge[i]) {
			XSetWindowAttributes a = {.override_redirect = True, .event_mask = EnterWindowMask | LeaveWindowMask};
			edge[i] = XCreateWindow(dpy, root, 0, 0, 1, 1, 0, 0, InputOnly, CopyFromParent,
						CWOverrideRedirect | CWEventMask, &a);
		}
		XDefineCursor(dpy, edge[i], hid_cursor ? blank : None);
		Rect at = edge_rect(i);
		XMoveResizeWindow(dpy, edge[i], at.x, at.y, at.w, at.h);
		/* (Out of the way while its panel is shown: a click at the very top of the
		 * screen is the menu bar's.) */
		if (shown[i]) {
			XUnmapWindow(dpy, edge[i]);
			up[i] = false;
			continue;
		}
		if (!up[i]) {
			Window rw, cw;
			int px, py, wx, wy;
			unsigned mask;
			resting[i] = XQueryPointer(dpy, root, &rw, &cw, &px, &py, &wx, &wy, &mask) &&
				inside(at, px, py, 0);
			up[i] = true;
		}
		XMapRaised(dpy, edge[i]);
	}
}

/* Is one of the panel's menus open: a window of its own (override-redirect) showing just
 * below the menu bar, or just above the Dock (beside it, at the side)? */
static bool menu_open(int i, Rect panel)
{
	Window r, p, *kids = NULL;
	unsigned n = 0;
	bool open = false;
	if (!XQueryTree(dpy, root, &r, &p, &kids, &n))
		return false;
	for (unsigned k = 0; k < n && !open; k++) {
		if (kids[k] == edge[0] || kids[k] == edge[1] || find_client(kids[k]))
			continue;
		XWindowAttributes a;
		if (!XGetWindowAttributes(dpy, kids[k], &a) || !a.override_redirect || a.map_state != IsViewable ||
		    a.class == InputOnly || a.width < 8 || a.height < 8)
			continue;
		if (i == 0)
			open = a.y >= panel.y && a.y <= panel.y + panel.h + 8;
		else if (dock_edge == 0)
			open = a.x >= panel.x && a.x <= panel.x + panel.w + 8;
		else if (dock_edge == 1)
			open = a.x + a.width >= panel.x - 8 && a.x + a.width <= panel.x + panel.w;
		else
			open = a.y + a.height >= panel.y - 8 && a.y + a.height <= panel.y + panel.h;
	}
	if (kids)
		XFree(kids);
	return open;
}

/* The pointer reached an edge: that panel over the full-screen window. (Or left it.) */
bool reveal_enter(XCrossingEvent *e)
{
	for (int i = 0; i < 2; i++)
		if (edge[i] && e->window == edge[i]) {
			if (e->type == LeaveNotify) {
				resting[i] = false;
				return true;
			}
			if (!shown[i] && fullscreen_in_front() && !hid_cursor && !resting[i]) {
				shown[i] = true;
				held_at_reveal[i] = e->state & (Button1Mask | Button2Mask | Button3Mask);
				next_check = now_ms() + REVEAL_CHECK_MS;
				dirty_stack = true;
				debug("the %s over the full-screen window", i ? "Dock" : "menu bar");
			}
			return true;
		}
	return false;
}

long reveal_wait_ms(void)
{
	if (!shown[0] && !shown[1])
		return -1;
	double left = next_check - now_ms();
	return left < 0 ? 0 : (long)left + 1;
}

/* Now and then while shown: gone once the pointer has left it. */
void reveal_timer(void)
{
	if ((!shown[0] && !shown[1]) || now_ms() < next_check)
		return;
	next_check = now_ms() + REVEAL_CHECK_MS;
	if (!fullscreen_in_front()) {
		hide(0);
		hide(1);
		return;
	}
	Window rw, cw;
	int px, py, wx, wy;
	unsigned mask = 0;
	if (!XQueryPointer(dpy, root, &rw, &cw, &px, &py, &wx, &wy, &mask))
		return;
	for (int i = 0; i < 2; i++) {
		if (!shown[i])
			continue;
		/* (a button pressed since it came up: a menu or a drag of the panel's; one held
		 * since before isn't the panel's) */
		unsigned held = mask & (Button1Mask | Button2Mask | Button3Mask);
		held_at_reveal[i] &= held;
		bool keep = held & ~held_at_reveal[i];
		for (Client *c = clients; c && !keep; c = c->next)
			if (c->type == T_DOCK && c->visible && side_of(c) == i) {
				Rect f = panel_rect(c);
				keep = inside(f, px, py, 2) || menu_open(i, f);
			}
		if (!keep)
			hide(i);
	}
}
