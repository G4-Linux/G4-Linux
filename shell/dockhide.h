/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * dockhide.h: a Dock that hides (g4-shell): System Settings > Desktop & Dock > Hide the
 * Dock automatically, Hide=yes in ~/.config/g4linux/dock-place. It leaves the windows the
 * whole screen, slides away once the pointer has left it, and comes back when the pointer
 * reaches its edge of the screen.
 *
 * Its window stays where it is. Out of sight it's nothing to anybody: without a compositor
 * it's cut to nothing; with one it's fully transparent, which the compositor doesn't draw at
 * all, and takes no clicks. GTK draws nothing in it meanwhile (its updates are frozen), and
 * no timer runs.
 *
 * The edge is a window of its own, a pixel deep, input only and above the rest, whose
 * EnterNotify is the pointer reaching it (as a Hot Corner's is: hotcorners.h; the corners
 * are left out). It goes at once, so what's there can be clicked, and DH_ARRIVE later it's
 * looked at once where the pointer is: still at the edge and no button held, and the Dock
 * comes. So a scroll bar at the edge can be reached and used. Something dragged there (a
 * file: XDND) brings it too. No looking at intervals, ever. In front of a window that fills
 * the screen, a film or a game, there's no edge at all; nor under what covers the screen
 * without being in front, as a locked one's does, until that has gone.
 *
 * Where another display goes on beyond its edge it doesn't hide (dock_hides_here): nothing
 * stops the pointer there, and sliding away it would be seen on the other display.
 *
 * It goes DH_LEAVE after the pointer has left it, if it isn't in use: not while one of its
 * menus or folders is open, something's dragged over it, the keyboard has it or Launchpad's
 * up. (While it's out, the edge is there too, for the pointer beside the bar or under it.)
 *
 * The slide goes by the clock, never by a count of frames: a slow Mac draws fewer, and it's
 * as soon over. The Dock is drawn once, into a picture on the X server; a step is that
 * picture copied to its new place (one XCopyArea of the bar's size) and, without a
 * compositor, the window's shape moved with it (one XShapeOffsetShape). With Reduce Motion
 * it's there, or gone, in one step.
 */

#define DH_ARRIVE 350          /* ms at the edge before it comes */
#define DH_LEAVE 450           /* ms after the pointer has gone, before it goes */
#define DH_SHOWN 1600          /* ms it's shown for when its settings change */
#define DH_SLIDE 200           /* ms the whole way takes */
#define DH_OVER 12             /* what may stand over the bar at rest: a count on an icon */

enum { DH_OUT, DH_HIDDEN, DH_COMING, DH_GOING };
static struct {
	int state;
	Window edge;                /* its edge of the screen */
	gboolean edge_up;           /* there now */
	guint arrive, leave, slide; /* timers, each run once (but the slide's) */
	gboolean inside, at_edge;   /* the pointer's on the Dock; or on the edge beside it */
	double at;                  /* where along the Dock it is */
	gboolean dragged;           /* something's dragged at the edge */
	int menus;                  /* of its menus, open */
	Window front;
	gboolean full;              /* the window in front fills the Dock's screen */
	Window cover;               /* what fills it though it isn't in front: watched, till it goes or shrinks */
	Pixmap pic;                 /* the Dock at rest, with as much of nothing on its inner side */
	GC gc;
	cairo_rectangle_int_t r;    /* where it is in the window */
	int s;                      /* how far out of the screen it is now, 0 to deep */
	double from, began, took;
	int steps;                  /* (for the tests, and the next) */
	unsigned long asked;        /* (requests to X a step) */
} dh;

static void dh_come(gboolean at_once);
static void dh_go(gboolean at_once);

/* ---- The edge ---- */

/* There while the Dock's hidden, a pixel deep; or while it's out, where the bar isn't (L to R along it). */
static void dh_edge_place(void)
{
	gboolean want = dock_hides && !dh.full && !dh.arrive && (dh.state == DH_HIDDEN || dh.state == DH_OUT);
	if (!want) {
		if (dh.edge_up)
			XUnmapWindow(dpy, dh.edge);
		dh.edge_up = dh.at_edge = FALSE;
		return;
	}
	if (!dh.edge) {
		XSetWindowAttributes a = {.override_redirect = True, .event_mask = EnterWindowMask | LeaveWindowMask};
		dh.edge = XCreateWindow(dpy, root, 0, 0, 1, 1, 0, 0, InputOnly, CopyFromParent, CWOverrideRedirect | CWEventMask, &a);
		XStoreName(dpy, dh.edge, "g4-dock-edge");
		unsigned long version = 5;
		XChangeProperty(dpy, dh.edge, atom("XdndAware"), XA_ATOM, 32, PropModeReplace, (unsigned char *)&version, 1);
	}
	int deep = dh.state == DH_OUT ? MAX(DOCK_UP, 1) : 1;
	/* (As far from the corners as a Hot Corner is large once it has acted: over it, this would hide from it that the pointer goes.) */
	XRectangle at = dock_side == SIDE_BOTTOM ? (XRectangle){MX + HC_NEAR, MY + SH - deep, SW - 2 * HC_NEAR, deep}
		      : (XRectangle){MX + (dock_side == SIDE_LEFT ? 0 : SW - deep), MY + BAR, deep, SH - BAR - HC_NEAR};
	XMoveResizeWindow(dpy, dh.edge, at.x, at.y, at.width, at.height);
	if (dh.state == DH_OUT && !DOCK_UP) {
		/* (Modern sits on the edge: beside it only, or its last row couldn't be clicked.) */
		int l = (dock_side == SIDE_BOTTOM ? dock_win_x() : dock_win_y()) + dock_bx + (int)floor(dock_l) - (dock_side == SIDE_BOTTOM ? at.x : at.y);
		int r = l + (int)ceil(dock_r - dock_l), all = dock_side == SIDE_BOTTOM ? at.width : at.height, n = 0;
		XRectangle rs[2];
		if (l > 0)
			rs[n++] = dock_side == SIDE_BOTTOM ? (XRectangle){0, 0, l, deep} : (XRectangle){0, 0, deep, l};
		if (r < all)
			rs[n++] = dock_side == SIDE_BOTTOM ? (XRectangle){r, 0, all - r, deep} : (XRectangle){0, r, deep, all - r};
		XShapeCombineRectangles(dpy, dh.edge, ShapeBounding, 0, 0, rs, n, ShapeSet, YXBanded);
	} else {
		XShapeCombineMask(dpy, dh.edge, ShapeBounding, 0, 0, None, ShapeSet);
	}
	if (!dh.edge_up)
		XMapRaised(dpy, dh.edge);
	dh.edge_up = TRUE;
}

/* The bar's another length: the edge beside it with it. */
static void dockhide_shaped(void)
{
	static double l, r;
	if (dock_hides && dh.edge_up && !DOCK_UP && (dock_l != l || dock_r != r))
		dh_edge_place();
	l = dock_l; r = dock_r;
}

/* Windows came, or another is in front: a new one is above everything, the edge too. */
static void dockhide_raise(void)
{
	if (dh.edge_up)
		XRaiseWindow(dpy, dh.edge);
}

/* Does this window (None: the one under the pointer) fill the Dock's screen, as a film or a game does? The desktop's own does
 * too, and doesn't count. */
static gboolean dh_fills(Window top)
{
	Window r, child, *kids = NULL;
	int x, y;
	unsigned int w, h, b, d, n = 0;
	gboolean fills = FALSE;
	gdk_x11_display_error_trap_push(gdk_display_get_default());
	if (top && XGetGeometry(dpy, top, &r, &x, &y, &w, &h, &b, &d) && XTranslateCoordinates(dpy, top, root, 0, 0, &x, &y, &child) &&
	    x <= MX && y <= MY && x + (int)w >= MX + SW && y + (int)h >= MY + SH) {
		fills = !has_atom(top, "_NET_WM_WINDOW_TYPE", "_NET_WM_WINDOW_TYPE_DESKTOP");
		if (XQueryTree(dpy, top, &r, &child, &kids, &n) && kids) {
			for (unsigned int i = 0; i < n && fills; i++)       /* (in its frame) */
				fills = !has_atom(kids[i], "_NET_WM_WINDOW_TYPE", "_NET_WM_WINDOW_TYPE_DESKTOP");
			XFree(kids);
		}
	}
	gdk_x11_display_error_trap_pop_ignored(gdk_display_get_default());
	return fills;
}

/* From now on this window says when it goes. FALSE: it has gone already. */
static gboolean dh_watched(Window w)
{
	XWindowAttributes a;
	gdk_x11_display_error_trap_push(gdk_display_get_default());
	gboolean there = XGetWindowAttributes(dpy, w, &a) && XSelectInput(dpy, w, a.your_event_mask | StructureNotifyMask) &&
			 XGetWindowAttributes(dpy, w, &a) && a.map_state == IsViewable;
	gdk_x11_display_error_trap_pop_ignored(gdk_display_get_default());
	return there;
}

/* Something's dragged at the edge, still: a program that ends in the middle of it says nothing, but then no button is held. */
static gboolean dh_dragging(void)
{
	Window r, c;
	int x, y, wx, wy;
	unsigned int held = 0;
	if (dh.dragged && XQueryPointer(dpy, root, &r, &c, &x, &y, &wx, &wy, &held) && !(held & (Button1Mask | Button2Mask | Button3Mask)))
		dh.dragged = FALSE;
	return dh.dragged;
}

static gboolean dh_arrived(gpointer u)
{
	(void)u;
	dh.arrive = 0;
	Window r, under = None;
	int x, y, wx, wy;
	unsigned int held = 0;
	gboolean here = XQueryPointer(dpy, root, &r, &under, &x, &y, &wx, &wy, &held);
	x -= MX;
	y -= MY;
	int off = dock_side == SIDE_LEFT ? x : dock_side == SIDE_RIGHT ? SW - 1 - x : SH - 1 - y;
	here = here && off >= 0 && off < 3 && x >= 0 && x < SW && y >= 0 && y < SH &&
	       (dh_dragging() || !(held & (Button1Mask | Button2Mask | Button3Mask)));
	if (here && dh_fills(under) && dh_watched(under)) {
		/* (A film that isn't in front, a locked screen: not before that has gone, or another window is in front.) */
		dh.cover = under;
		dh.full = TRUE;
		here = FALSE;
	}
	if (here && dock_hides && dh.state == DH_HIDDEN)
		dh_come(FALSE);
	else
		dh_edge_place();
	return G_SOURCE_REMOVE;
}

static void dh_reached(void)
{
	if (dh.arrive || dh.state != DH_HIDDEN)
		return;
	dh.arrive = g_timeout_add(DH_ARRIVE, dh_arrived, NULL);
	if (!dh.dragged)                /* (what's dragged goes on talking to it) */
		dh_edge_place();
}

/* What's dragged over the edge says so to its window, and wants an answer: not here. */
static void dh_drag_says(const XClientMessageEvent *m)
{
	if (m->message_type == atom("XdndPosition")) {
		XEvent e = {.xclient = {.type = ClientMessage, .display = dpy, .window = (Window)m->data.l[0],
					.message_type = atom("XdndStatus"), .format = 32}};
		e.xclient.data.l[0] = (long)dh.edge;
		gdk_x11_display_error_trap_push(gdk_display_get_default());
		XSendEvent(dpy, (Window)m->data.l[0], False, NoEventMask, &e);
		gdk_x11_display_error_trap_pop_ignored(gdk_display_get_default());
		dh.dragged = TRUE;
		dh_reached();
	} else if (m->message_type == atom("XdndLeave") || m->message_type == atom("XdndDrop")) {
		dh.dragged = FALSE;
		dockhide_let_go();
	}
}

static GdkFilterReturn dh_event(GdkXEvent *x, GdkEvent *e, gpointer u)
{
	(void)e; (void)u;
	XEvent *ev = (XEvent *)x;
	if (ev->type == PropertyNotify && dh.front && ev->xproperty.window == dh.front && ev->xproperty.atom == atom("_NET_WM_STATE"))
		dockhide_front(dh.front);
	if (dh.cover && ev->xany.window == dh.cover &&
	    (ev->type == UnmapNotify || ev->type == DestroyNotify || (ev->type == ConfigureNotify && !dh_fills(dh.cover)))) {
		dh.cover = None;
		dockhide_front(dh.front);
	}
	if (!dh.edge || ev->xany.window != dh.edge)
		return GDK_FILTER_CONTINUE;
	if (ev->type == ClientMessage)
		dh_drag_says(&ev->xclient);
	else if (ev->type == EnterNotify && dh.state == DH_OUT)
		dh.at_edge = TRUE;
	else if (ev->type == EnterNotify && !(ev->xcrossing.state & (Button1Mask | Button2Mask | Button3Mask)))
		dh_reached();
	else if (ev->type == LeaveNotify) {
		dh.at_edge = FALSE;
		dockhide_let_go();
	}
	return GDK_FILTER_REMOVE;
}

/* This window is in front now. */
static void dockhide_front(Window w)
{
	if (!dock_hides)
		return;
	if (w && w != dh.front) {
		gdk_x11_display_error_trap_push(gdk_display_get_default());
		XWindowAttributes at;
		if (XGetWindowAttributes(dpy, w, &at) && !(at.your_event_mask & PropertyChangeMask))
			XSelectInput(dpy, w, at.your_event_mask | PropertyChangeMask);
		gdk_x11_display_error_trap_pop_ignored(gdk_display_get_default());
	}
	dh.front = w;
	dh.full = w && has_atom(w, "_NET_WM_STATE", "_NET_WM_STATE_FULLSCREEN") && dh_fills(w);
	dh_edge_place();
}

/* ---- The slide ---- */

static Window dh_window(void) { return GDK_WINDOW_XID(gtk_widget_get_window(dock)); }

/* The Dock as it is at rest, drawn into a picture of its own; nothing more is drawn in its window till dh_picture_done. */
static void dh_picture(void)
{
	int k = gtk_widget_get_scale_factor(dock), deep = DOCK_H + DH_OVER;
	XWindowAttributes a;
	XGetWindowAttributes(dpy, dh_window(), &a);
	dh.r = dock_rect(0, -DH_OVER, dock_w, deep);
	int w = dh.r.width + (dock_side == SIDE_BOTTOM ? 0 : deep), h = dh.r.height + (dock_side == SIDE_BOTTOM ? deep : 0);
	dh.pic = XCreatePixmap(dpy, dh_window(), w * k, h * k, a.depth);
	dh.gc = XCreateGC(dpy, dh.pic, 0, NULL);         /* (black, and at depth 32 clear) */
	XSetGraphicsExposures(dpy, dh.gc, False);
	XFillRectangle(dpy, dh.pic, dh.gc, 0, 0, w * k, h * k);
	cairo_surface_t *s = cairo_xlib_surface_create(dpy, dh.pic, a.visual, w * k, h * k);
	cairo_surface_set_device_scale(s, k, k);
	cairo_t *cr = cairo_create(s);
	int x = dock_side == SIDE_RIGHT ? deep : 0, y = dock_side == SIDE_BOTTOM ? deep : 0;
	cairo_rectangle(cr, x, y, dh.r.width, dh.r.height);
	cairo_clip(cr);
	cairo_translate(cr, x - dh.r.x, y - dh.r.y);
	on_dock_draw(dock, cr, NULL);
	cairo_destroy(cr);
	cairo_surface_destroy(s);
}

static void dh_picture_done(void)
{
	if (dh.pic) {
		XFreePixmap(dpy, dh.pic);
		XFreeGC(dpy, dh.gc);
	}
	dh.pic = None;
}

/* The Dock S out of the screen. */
static void dh_put(int s)
{
	int k = gtk_widget_get_scale_factor(dock), deep = DOCK_H + DH_OVER, by = (s - dh.s) * k;
	if (!dock_see_through() && by)
		XShapeOffsetShape(dpy, dh_window(), ShapeBounding, dock_side == SIDE_BOTTOM ? 0 : dock_side == SIDE_RIGHT ? by : -by,
				  dock_side == SIDE_BOTTOM ? by : 0);
	int x = dock_side == SIDE_BOTTOM ? 0 : dock_side == SIDE_RIGHT ? deep - s : s, y = dock_side == SIDE_BOTTOM ? deep - s : 0;
	XCopyArea(dpy, dh.pic, dh_window(), dh.gc, x * k, y * k, dh.r.width * k, dh.r.height * k, dh.r.x * k, dh.r.y * k);
	dh.s = s;
}

/* What of the window is uncovered as it slides (the window manager moves its frame's shape after ours) is given its part of the
 * picture, not GTK's idea of it. */
static GdkFilterReturn dh_uncovered(GdkXEvent *x, GdkEvent *e, gpointer u)
{
	(void)e; (void)u;
	XEvent *ev = (XEvent *)x;
	if (ev->type != Expose || !dh.pic || dh.state == DH_OUT)
		return GDK_FILTER_CONTINUE;
	if (ev->xexpose.count == 0)
		dh_put(dh.s);
	return GDK_FILTER_REMOVE;
}

/* Gone from the screen, and nothing drawn in it from now on. */
static void dh_out_of_sight(void)
{
	Window w = dh_window();
	cairo_region_t *none = cairo_region_create();
	if (dock_see_through()) {
		unsigned long clear = 0;
		XChangeProperty(dpy, w, atom("_NET_WM_WINDOW_OPACITY"), XA_CARDINAL, 32, PropModeReplace, (unsigned char *)&clear, 1);
		gdk_window_input_shape_combine_region(gtk_widget_get_window(dock), none, 0, 0);
		cut_dock(NULL);
	} else {
		cut_dock(none);
	}
	cairo_region_destroy(none);
	dh.s = DOCK_H + DH_OVER;
}

static void dh_freeze(gboolean on)
{
	static gboolean frozen;
	if (on != frozen)
		(on ? gdk_window_freeze_updates : gdk_window_thaw_updates)(gtk_widget_get_window(dock));
	frozen = on;
}

/* Where it was going, it is. */
static void dh_there(void)
{
	if (dh.slide)
		g_source_remove(dh.slide);
	dh.slide = 0;
	int deep = DOCK_H + DH_OVER;
	gboolean coming = dh.state == DH_COMING;
	if (hardware_test && dh.steps)
		g_printerr("dock: %s in %d steps, %.0f ms; %lu requests and %d x %d pixels each\n", coming ? "came" : "went", dh.steps,
			   g_get_monotonic_time() / 1e3 - dh.began, dh.asked, dh.r.width, dh.r.height);
	if (coming) {
		dh.state = DH_OUT;
		dock_away = FALSE;
		dock_reshape = TRUE;            /* (its shape was the slide's) */
		dh_picture_done();
		shape_dock();
		dh_freeze(FALSE);
		gtk_widget_queue_draw(dock);
		dh_edge_place();
		if (dh.inside)
			dock_follow(dh.at);
		dockhide_let_go();
	} else {
		if (dh.pic && dh.s != deep)
			dh_put(deep);           /* (nothing left in it, for when it's next seen) */
		dh_out_of_sight();
		dh_picture_done();
		dh.state = DH_HIDDEN;
		dh.inside = dh.at_edge = FALSE;
		dh_edge_place();
	}
}

static gboolean dh_step(gpointer u)
{
	(void)u;
	double t = (g_get_monotonic_time() / 1e3 - dh.began) / dh.took;
	int deep = DOCK_H + DH_OVER, to = dh.state == DH_COMING ? 0 : deep;
	if (t >= 1) {
		dh_put(to);
		dh.steps++;
		dh.slide = 0;
		dh_there();
		return G_SOURCE_REMOVE;
	}
	t = dh.state == DH_COMING ? 1 - (1 - t) * (1 - t) : t * t;
	int s = (int)lround(dh.from + (to - dh.from) * t);
	if (s != dh.s) {
		unsigned long n = NextRequest(dpy);
		dh_put(s);
		XSync(dpy, False);              /* (no faster than the screen follows) */
		dh.asked = NextRequest(dpy) - n;
		dh.steps++;
	}
	return G_SOURCE_CONTINUE;
}

static void dh_slide(int state, gboolean at_once)
{
	int deep = DOCK_H + DH_OVER;
	dh.state = state;
	dh.from = dh.s;
	dh.began = g_get_monotonic_time() / 1e3;
	dh.took = MAX(DH_SLIDE * fabs((state == DH_COMING ? 0 : deep) - dh.from) / deep, 1);
	dh.steps = 0;
	dh.asked = 0;
	dh_edge_place();
	if (at_once || motion_reduced())
		dh_there();
	else if (!dh.slide)
		dh.slide = g_timeout_add(dock_see_through() ? 16 : 33, dh_step, NULL);
}

static void dh_come(gboolean at_once)
{
	if (dh.leave)
		g_source_remove(dh.leave);
	dh.leave = 0;
	if (dh.arrive)
		g_source_remove(dh.arrive);
	dh.arrive = 0;
	if (dh.state == DH_OUT || (dh.state == DH_COMING && !at_once))
		return;
	at_once |= motion_reduced();
	if (dh.state == DH_HIDDEN) {
		if (!at_once) {
			dh_picture();
			if (!dock_see_through()) {
				cairo_region_t *reg, *vis;
				dock_shapes(&reg, &vis);
				cairo_region_translate(vis, dock_side == SIDE_BOTTOM ? 0 : dock_side == SIDE_RIGHT ? dh.s : -dh.s,
						       dock_side == SIDE_BOTTOM ? dh.s : 0);
				cut_dock(vis);
				cairo_region_destroy(reg);
				cairo_region_destroy(vis);
			} else {
				/* (Nothing else in it: the window may never have been drawn yet.) */
				int k = gtk_widget_get_scale_factor(dock);
				XFillRectangle(dpy, dh_window(), dh.gc, 0, 0, dock_win_w() * k, dock_win_h() * k);
			}
			dh_put(dh.s);
		}
		XDeleteProperty(dpy, dh_window(), atom("_NET_WM_WINDOW_OPACITY"));
	}
	dh_slide(DH_COMING, at_once);
}

static void dh_go(gboolean at_once)
{
	if (dh.state != DH_OUT)
		return;
	/* As it is at rest: nothing enlarged, no name, no icon in the air. */
	if (mag_timer)
		g_source_remove(mag_timer);
	if (motion_timer)
		g_source_remove(motion_timer);
	mag_timer = motion_timer = 0;
	mag_amount = 0;
	dock_px = -1;
	hover = tag_item = -1;
	for (guint i = 0; i < items->len; i++)
		((Item *)items->pdata[i])->hop = 0;
	shape_dock();
	dh.s = 0;
	dock_away = TRUE;
	at_once |= motion_reduced();
	if (!at_once)
		dh_picture();
	dh_freeze(TRUE);
	dh_slide(DH_GOING, at_once);
}

/* ---- When ---- */

static gboolean dh_in_use(void)
{
	return dh.inside || dh.at_edge || dh_dragging() || dh.menus || kn.mode == KN_DOCK || sp.win || lp.win || pressed >= 0;
}

static gboolean dh_left(gpointer u)
{
	(void)u;
	dh.leave = 0;
	if (dock_hides && dh.state == DH_OUT && !dh_in_use())
		dh_go(FALSE);
	return G_SOURCE_REMOVE;
}

static void dh_leave_in(int ms)
{
	if (dh.leave)
		g_source_remove(dh.leave);
	dh.leave = g_timeout_add(ms, dh_left, NULL);
}

/* The pointer has left it, or a menu, a folder, a drag or the keyboard has: if nothing else has it, it goes soon. */
static void dockhide_let_go(void)
{
	if (dock_hides && dh.state == DH_OUT && !dh.leave && !dh_in_use())
		dh_leave_in(DH_LEAVE);
}

/* The pointer (or something dragged) is on the Dock, at this place along it; TRUE while it isn't there yet. */
static gboolean dockhide_over(double at)
{
	dh.inside = TRUE;
	dh.at = at;
	if (dh.state == DH_GOING)
		dh_come(FALSE);
	return dock_away;
}

static void dockhide_gone(void)
{
	dh.inside = FALSE;
	dockhide_let_go();
}

/* Wanted now, without the pointer: by the keyboard, or for Launchpad. */
static void dockhide_show(void)
{
	if (dock_hides)
		dh_come(TRUE);
}

static void dh_menu_gone(GtkWidget *menu, gpointer u)
{
	(void)u;
	g_signal_handlers_disconnect_by_func(menu, dh_menu_gone, NULL);
	g_object_set_data(G_OBJECT(menu), "g4-dock-menu", NULL);
	dh.menus--;
	dockhide_let_go();
}

/* A menu of the Dock's opens. */
static void dockhide_menu(GtkWidget *menu)
{
	if (g_object_get_data(G_OBJECT(menu), "g4-dock-menu"))
		return;
	g_object_set_data(G_OBJECT(menu), "g4-dock-menu", menu);
	g_signal_connect(menu, "hide", G_CALLBACK(dh_menu_gone), NULL);
	dh.menus++;
}

/* A slide that's on its way is over at once: the Dock's place or size changes. */
static void dockhide_settle(void)
{
	if (dh.state == DH_COMING || dh.state == DH_GOING)
		dh_there();
}

/* The compositor has come or gone: hidden in the other way. */
static void dockhide_composited(void)
{
	dockhide_settle();
	if (dh.state == DH_HIDDEN)
		dh_out_of_sight();
}

/* The setting, or the Dock's place or size, as it's now read. It's shown for a moment, where it is now. */
static void dockhide_setting(void)
{
	static gboolean on;
	if (dock_hides && !on) {
		gdk_window_add_filter(NULL, dh_event, NULL);
		gdk_window_add_filter(gtk_widget_get_window(dock), dh_uncovered, NULL);
		on = TRUE;
		dockhide_front(active_window());
	} else if (!dock_hides && on) {
		dh_come(TRUE);
		gdk_window_remove_filter(NULL, dh_event, NULL);
		gdk_window_remove_filter(gtk_widget_get_window(dock), dh_uncovered, NULL);
		if (dh.leave)
			g_source_remove(dh.leave);
		dh.leave = 0;
		dh_edge_place();
		on = FALSE;
	}
	if (!on)
		return;
	dh_come(TRUE);
	dh_edge_place();
	dh_leave_in(DH_SHOWN);
}

/* As the desktop starts: out of sight from the first (the window has yet to be shown). */
static void dockhide_begin(void)
{
	if (!dock_hides)
		return;
	dockhide_setting();
	dh_go(TRUE);
}

/* The screen has another size, or another display is the main one. */
static void dockhide_moved(void)
{
	if (dock_hides)
		dh_edge_place();
}
