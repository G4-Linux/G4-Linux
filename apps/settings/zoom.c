/* SPDX-License-Identifier: GPL-2.0-or-later */
/* g4-zoom: the screen larger round the pointer (Settings > Accessibility > Zoom). g4-settingsd runs it only
 * while Zoom is switched on; with it off there is no such process, no key taken and nothing drawn.
 *
 *   Command-Option-=   larger            Command-Option--   smaller
 *   Command-Option-8   to the last size, and back to normal
 *   Control and scroll (two fingers on a trackpad), unless "zoom-scroll=no"
 *
 * It says how large on the root window: _G4_ZOOM (CARDINAL, 1000 is normal; no property at normal size).
 * A compositor that can enlarge the whole screen says so with _G4_CAN_ZOOM (CARDINAL 1) on the window that
 * owns _NET_WM_CM_Sn, and does it. Where there's none (Smooth effects off, a Radeon 9200) this draws a strip
 * across the half of the screen the pointer isn't in, with what's round the pointer, larger. The strip
 * takes no clicks, is drawn only when something there changed, and never for more than a third of the time.
 * It goes away while the screen is locked or has a screen saver: that covers it, and each would come back to
 * the front over the other for as long as that lasts.
 *
 *   g4-zoom [--no-scroll]
 * Xlib, XRender, XFixes and XDamage: all on the disc for GTK. */
#define _GNU_SOURCE                 /* ppoll */
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/Xdamage.h>
#include <X11/extensions/Xfixes.h>
#include <X11/extensions/Xrender.h>
#include <X11/extensions/shape.h>
#include <X11/keysym.h>

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <time.h>
#include <unistd.h>

#define NORMAL 1000
#define MOST 8000
#define FRAME 66.0                  /* ms between the strip's pictures, at least */

static Display *dpy;
static Window root, strip, manager;     /* manager: the compositor's own window */
static Atom a_zoom, a_can, a_cm, a_lock;
static int zoom = NORMAL, last = 2000, SW, SH;
static int strip_up, strip_low, can_zoom, covered;    /* covered: the lock or a screen saver has the screen */
static int fixes_event, damage_event;
static Damage damage;
static Picture from, to, arrow;
static int arrow_w, arrow_h, arrow_x, arrow_y;
static int dirty = 1, px = -1, py = -1;
static volatile sig_atomic_t stop;

static void on_term(int s) { (void)s; stop = 1; }
/* (a window can go between being named and being asked about: not a reason to end) */
static int on_error(Display *d, XErrorEvent *e) { (void)d; (void)e; return 0; }

static double now_ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

/* ---- Who enlarges ---- */

static int read_can(void)
{
	Atom type;
	int format, can = 0;
	unsigned long n, left;
	unsigned char *v = NULL;
	if (manager && XGetWindowProperty(dpy, manager, a_can, 0, 1, False, XA_CARDINAL, &type, &format, &n, &left, &v) == Success && v) {
		can = type == XA_CARDINAL && format == 32 && n == 1 && *(unsigned long *)v == 1;
		XFree(v);
	}
	return can;
}

static int read_covered(void)       /* what g4-lock says of the screen: "unlocked", or it has it */
{
	Atom type;
	int format, has = 0;
	unsigned long n, left;
	unsigned char *v = NULL;
	if (XGetWindowProperty(dpy, root, a_lock, 0, 4, False, XA_STRING, &type, &format, &n, &left, &v) == Success && v) {
		has = n > 0 && strcmp((char *)v, "unlocked");
		XFree(v);
	}
	return has;
}

static void find_manager(void)
{
	manager = XGetSelectionOwner(dpy, a_cm);
	if (manager)
		XSelectInput(dpy, manager, PropertyChangeMask | StructureNotifyMask);
	can_zoom = read_can();
}

/* ---- The strip ---- */

static void new_arrow(void)
{
	XFixesCursorImage *c = XFixesGetCursorImage(dpy);
	if (arrow)
		XRenderFreePicture(dpy, arrow);
	arrow = None;
	if (!c)
		return;
	arrow_w = c->width;
	arrow_h = c->height;
	arrow_x = c->xhot;
	arrow_y = c->yhot;
	uint32_t *b = arrow_w > 0 && arrow_h > 0 ? malloc((size_t)arrow_w * arrow_h * 4) : NULL;
	if (b) {
		for (int i = 0; i < arrow_w * arrow_h; i++)
			b[i] = (uint32_t)c->pixels[i];      /* (an unsigned long each) */
		const uint16_t one = 1;
		XImage im = {.width = arrow_w, .height = arrow_h, .format = ZPixmap, .data = (char *)b,
			     .byte_order = *(const char *)&one ? LSBFirst : MSBFirst, .bitmap_unit = 32, .bitmap_bit_order = MSBFirst,
			     .bitmap_pad = 32, .depth = 32, .bytes_per_line = arrow_w * 4, .bits_per_pixel = 32};
		XInitImage(&im);
		Pixmap p = XCreatePixmap(dpy, root, arrow_w, arrow_h, 32);
		GC gc = XCreateGC(dpy, p, 0, NULL);
		XPutImage(dpy, p, gc, &im, 0, 0, 0, 0, arrow_w, arrow_h);
		XFreeGC(dpy, gc);
		arrow = XRenderCreatePicture(dpy, p, XRenderFindStandardFormat(dpy, PictStandardARGB32), 0, NULL);
		XFreePixmap(dpy, p);
		XRenderSetPictureFilter(dpy, arrow, FilterBilinear, NULL, 0);
		free(b);
	}
	XFree(c);
}

static void strip_hide(void)
{
	if (!strip_up)
		return;
	strip_up = 0;
	XUnmapWindow(dpy, strip);
	XDamageDestroy(dpy, damage);
	damage = None;
}

static int strip_h(void) { return SH * 2 / 5; }

static void strip_show(void)
{
	if (strip_up)
		return;
	if (!strip) {
		XSetWindowAttributes a = {.override_redirect = True, .background_pixmap = None, .event_mask = ExposureMask, .border_pixel = 0};
		strip = XCreateWindow(dpy, root, 0, 0, SW, strip_h(), 0, CopyFromParent, InputOutput, CopyFromParent,
				      CWOverrideRedirect | CWBackPixmap | CWEventMask | CWBorderPixel, &a);
		XStoreName(dpy, strip, "Zoom");
		XserverRegion none = XFixesCreateRegion(dpy, NULL, 0);      /* (clicks go through it) */
		XFixesSetWindowShapeRegion(dpy, strip, ShapeInput, 0, 0, none);
		XFixesDestroyRegion(dpy, none);
		XRenderPictFormat *f = XRenderFindVisualFormat(dpy, DefaultVisual(dpy, DefaultScreen(dpy)));
		XRenderPictureAttributes in = {.subwindow_mode = IncludeInferiors};
		from = XRenderCreatePicture(dpy, root, f, CPSubwindowMode, &in);
		XRenderSetPictureFilter(dpy, from, FilterBilinear, NULL, 0);
		to = XRenderCreatePicture(dpy, strip, f, 0, NULL);
	}
	damage = XDamageCreate(dpy, root, XDamageReportNonEmpty);
	new_arrow();
	px = -1;
	strip_up = dirty = 1;
}

static void scale_to(Picture p, double z)
{
	XTransform t = {{{XDoubleToFixed(1 / z), 0, 0}, {0, XDoubleToFixed(1 / z), 0}, {0, 0, XDoubleToFixed(1)}}};
	XRenderSetPictureTransform(dpy, p, &t);
}

static void strip_draw(int x, int y)
{
	double z = zoom / 1000.0;
	int h = strip_h(), sw = (int)(SW / z), sh = (int)(h / z), low = y < SH / 2;
	/* (the half the pointer isn't in; it changes sides only once the pointer is well past the middle) */
	if (px >= 0 && low != strip_low && abs(y - SH / 2) < SH / 12)
		low = strip_low;
	if (px < 0 || low != strip_low) {
		strip_low = low;
		XMoveResizeWindow(dpy, strip, 0, low ? SH - h : 0, SW, h);
		XMapRaised(dpy, strip);
	}
	int sx = x - sw / 2, sy = y - sh / 2;
	int top = low ? 0 : h, foot = low ? SH - h : SH;        /* (never of itself) */
	sx = sx < 0 ? 0 : sx > SW - sw ? SW - sw : sx;
	sy = sy > foot - sh ? foot - sh : sy;
	sy = sy < top ? top : sy;
	XRaiseWindow(dpy, strip);
	scale_to(from, z);
	XRenderComposite(dpy, PictOpSrc, from, None, to, (int)(sx * z), (int)(sy * z), 0, 0, 0, 0, SW, h);
	if (arrow) {
		scale_to(arrow, z);
		XRenderComposite(dpy, PictOpOver, arrow, None, to, 0, 0, 0, 0, (int)((x - arrow_x - sx) * z), (int)((y - arrow_y - sy) * z),
				 (int)(arrow_w * z), (int)(arrow_h * z));
	}
	XRenderColor line = {0x6000, 0x6000, 0x6000, 0xffff};
	XRenderFillRectangle(dpy, PictOpSrc, to, &line, 0, low ? 0 : h - 2, SW, 2);
	px = x;
	py = y;
}

/* ---- How large ---- */

static void set_zoom(int z)
{
	z = z < NORMAL + 40 ? NORMAL : z > MOST ? MOST : z;
	if (z != zoom) {
		zoom = z;
		unsigned long v = z;
		if (z == NORMAL)
			XDeleteProperty(dpy, root, a_zoom);
		else {
			last = z;
			XChangeProperty(dpy, root, a_zoom, XA_CARDINAL, 32, PropModeReplace, (unsigned char *)&v, 1);
		}
	}
	if (zoom == NORMAL || can_zoom || covered)
		strip_hide();
	else
		strip_show();
	dirty = 1;
}

/* ---- The keys ---- */

static const unsigned locks[] = {0, LockMask, Mod2Mask, LockMask | Mod2Mask};
static KeySym const syms[] = {XK_equal, XK_minus, XK_8, XK_KP_Add, XK_KP_Subtract};

static void take_keys(int scroll)
{
	XUngrabKey(dpy, AnyKey, AnyModifier, root);
	for (unsigned l = 0; l < 4; l++) {
		for (unsigned i = 0; i < sizeof syms / sizeof *syms; i++) {
			KeyCode k = XKeysymToKeycode(dpy, syms[i]);
			/* (with Shift too: many keyboards have = or 8 on a key's upper half) */
			for (unsigned shift = 0; k && shift <= ShiftMask; shift += ShiftMask)
				XGrabKey(dpy, k, Mod1Mask | Mod4Mask | shift | locks[l], root, False, GrabModeAsync, GrabModeAsync);
		}
		for (int b = Button4; scroll && b <= Button5; b++)
			XGrabButton(dpy, b, ControlMask | locks[l], root, False, ButtonPressMask, GrabModeAsync, GrabModeAsync, None, None);
	}
}

static int key_does(KeySym s)
{
	return s == XK_equal || s == XK_plus || s == XK_KP_Add ? '+' : s == XK_minus || s == XK_KP_Subtract ? '-' : s == XK_8 ? '8' : 0;
}

static void on_key(XKeyEvent *e)
{
	/* The sign it types as it's pressed (a Japanese keyboard's - is = with Shift), or else the key's other one: Shift
	 * doesn't matter where only one of them is Zoom's (a German keyboard's = is on the 0, a French one's 8 on the !). */
	int shift = !!(e->state & ShiftMask), does = key_does(XLookupKeysym(e, shift));
	if (!does)
		does = key_does(XLookupKeysym(e, !shift));
	if (does == '+')
		set_zoom(zoom * 5 / 4);
	else if (does == '-')
		set_zoom(zoom * 4 / 5);
	else if (does == '8')
		set_zoom(zoom == NORMAL ? last : NORMAL);
}

int main(int argc, char **argv)
{
	int scroll = !(argc > 1 && !strcmp(argv[1], "--no-scroll"));
	prctl(PR_SET_PDEATHSIG, SIGTERM);       /* (g4-settingsd's: it goes with it) */
	dpy = XOpenDisplay(NULL);
	if (!dpy)
		return 1;
	XSetErrorHandler(on_error);
	int screen = DefaultScreen(dpy), err, ev, major = 5, minor = 0;
	root = RootWindow(dpy, screen);
	SW = DisplayWidth(dpy, screen);
	SH = DisplayHeight(dpy, screen);
	if (!XFixesQueryExtension(dpy, &fixes_event, &err) || !XFixesQueryVersion(dpy, &major, &minor) ||
	    !XDamageQueryExtension(dpy, &damage_event, &err) || !XDamageQueryVersion(dpy, &major, &minor) || !XRenderQueryExtension(dpy, &ev, &err)) {
		fprintf(stderr, "g4-zoom: this X server can't\n");
		return 1;
	}
	/* (blocked except while asleep in ppoll: one between looking at stop and sleeping would be missed) */
	sigset_t ends, before;
	sigemptyset(&ends);
	sigaddset(&ends, SIGTERM);
	sigaddset(&ends, SIGINT);
	sigprocmask(SIG_BLOCK, &ends, &before);
	sigdelset(&before, SIGTERM);
	sigdelset(&before, SIGINT);
	struct sigaction sa = {.sa_handler = on_term};
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);
	char name[32];
	snprintf(name, sizeof name, "_NET_WM_CM_S%d", screen);
	a_cm = XInternAtom(dpy, name, False);
	a_can = XInternAtom(dpy, "_G4_CAN_ZOOM", False);
	a_zoom = XInternAtom(dpy, "_G4_ZOOM", False);
	a_lock = XInternAtom(dpy, "_G4_LOCK_STATE", False);
	XDeleteProperty(dpy, root, a_zoom);
	XSelectInput(dpy, root, StructureNotifyMask | PropertyChangeMask);
	covered = read_covered();
	XFixesSelectSelectionInput(dpy, root, a_cm, XFixesSetSelectionOwnerNotifyMask | XFixesSelectionWindowDestroyNotifyMask |
							    XFixesSelectionClientCloseNotifyMask);
	XFixesSelectCursorInput(dpy, root, XFixesDisplayCursorNotifyMask);
	find_manager();
	take_keys(scroll);

	double drawn = 0, wait = FRAME;
	while (!stop) {
		while (XPending(dpy)) {
			XEvent e;
			XNextEvent(dpy, &e);
			if (e.type == KeyPress)
				on_key(&e.xkey);
			else if (e.type == ButtonPress)
				set_zoom(e.xbutton.button == Button4 ? zoom * 11 / 10 : zoom * 10 / 11);
			else if (e.type == MappingNotify) {
				XRefreshKeyboardMapping(&e.xmapping);
				if (e.xmapping.request != MappingPointer)
					take_keys(scroll);
			} else if (e.type == ConfigureNotify && e.xconfigure.window == root) {
				SW = e.xconfigure.width;
				SH = e.xconfigure.height;
				px = -1;
				dirty = 1;
			} else if (e.type == fixes_event + XFixesSelectionNotify || (e.type == DestroyNotify && e.xdestroywindow.window == manager)) {
				find_manager();
				set_zoom(zoom);
			} else if (e.type == PropertyNotify && e.xproperty.window == root && e.xproperty.atom == a_lock) {
				covered = read_covered();
				set_zoom(zoom);
			} else if (e.type == PropertyNotify && e.xproperty.window == manager && e.xproperty.atom == a_can) {
				can_zoom = read_can();
				set_zoom(zoom);
			} else if (e.type == fixes_event + XFixesCursorNotify) {
				if (strip_up)
					new_arrow();
				dirty = 1;
			} else if (e.type == damage_event + XDamageNotify) {
				dirty = 1;
			} else if (e.type == Expose) {
				dirty = 1;
			}
		}
		int timeout = -1;
		if (strip_up) {
			double t = now_ms();
			if (t - drawn >= wait) {
				Window r, c;
				int x, y, wx, wy;
				unsigned m;
				if (XQueryPointer(dpy, root, &r, &c, &x, &y, &wx, &wy, &m) && (dirty || x != px || y != py)) {
					dirty = 0;
					strip_draw(x, y);
					XSync(dpy, False);
					/* (our own drawing is damage too: forgotten here, after it) */
					XDamageSubtract(dpy, damage, None, None);
					XSync(dpy, False);
					XEvent e;
					while (XCheckTypedEvent(dpy, damage_event + XDamageNotify, &e)) { }
				}
				drawn = now_ms();
				wait = (drawn - t) * 3 > FRAME ? (drawn - t) * 3 : FRAME;
			}
			timeout = (int)(wait - (now_ms() - drawn)) + 1;
			timeout = timeout < 1 ? 1 : timeout;
		}
		XFlush(dpy);
		if (XPending(dpy))
			continue;
		struct pollfd p = {.fd = ConnectionNumber(dpy), .events = POLLIN};
		struct timespec ts = {timeout / 1000, timeout % 1000 * 1000000L};
		if (ppoll(&p, 1, timeout < 0 ? NULL : &ts, &before) < 0 && errno != EINTR)
			break;
		if (p.revents & (POLLHUP | POLLERR))
			break;
	}
	XDeleteProperty(dpy, root, a_zoom);
	XCloseDisplay(dpy);
	return 0;
}
