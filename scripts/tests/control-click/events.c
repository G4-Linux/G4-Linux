/* SPDX-License-Identifier: GPL-2.0-or-later */
/* What a program is sent when the pointer's buttons and the Control key are used, a line each: "button+ 3 control=0" (and
 * shift=1, if it was), "control-", "moved" (once, however far). For control-click.sh. It does things too, asked with a
 * letter, typed on its own keyboard or written to its standard input:
 *   g  take the pointer, as a game does        u  give it back
 *   p  the program in front wants the click    o  Settings' switch off       n  both as they start
 *   s  Sticky Keys on                          t  ... and off
 *   q  say what X thinks is held now           d  how many devices X has, and how many of them know Control-click
 *   x  end */
#include <X11/XKBlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/extensions/XInput2.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static Display *d;
static Window r, w;

static int devices;     /* (not X's own) */

/* That property, on every device that has it (V -1: as it is): how many do. */
static int set(const char *name, int v)
{
	int n, have = 0;
	unsigned char b = v;
	Atom a = XInternAtom(d, name, True);
	XIDeviceInfo *all = XIQueryDevice(d, XIAllDevices, &n);
	devices = 0;
	for (int i = 0; i < n; i++) {
		if (all[i].use == XIMasterPointer || all[i].use == XIMasterKeyboard || !all[i].enabled || strstr(all[i].name, "XTEST")) continue;
		int k;
		Atom *p = XIListProperties(d, all[i].deviceid, &k);
		for (int j = 0; a && j < k; j++)
			if (p[j] == a) {
				if (v >= 0) XIChangeProperty(d, all[i].deviceid, a, XA_INTEGER, 8, XIPropModeReplace, &b, 1);
				have++;
			}
		if (p) XFree(p);
		devices++;
	}
	XIFreeDeviceInfo(all);
	XSync(d, False);
	return have;
}

static int act(int c)
{
	Window a, b;
	int x, y, i, j;
	unsigned m;
	switch (c) {
	case 'g': printf("CC grab %d\n", XGrabPointer(d, w, False, ButtonPressMask | ButtonReleaseMask, GrabModeAsync, GrabModeAsync, None, None, CurrentTime)); break;
	case 'u': XUngrabPointer(d, CurrentTime); XSync(d, False); printf("CC ungrab\n"); break;
	case 'p': printf("CC paused %d\n", set("G4 Control Click Paused", 1) > 0); break;
	case 'o': printf("CC off %d\n", set("G4 Control Click Enabled", 0) > 0); break;
	case 'n': set("G4 Control Click Paused", 0); printf("CC normal %d\n", set("G4 Control Click Enabled", 1) > 0); break;
	case 's': case 't':
		XkbChangeEnabledControls(d, XkbUseCoreKbd, XkbStickyKeysMask, c == 's' ? XkbStickyKeysMask : 0);
		XSync(d, False);
		printf("CC sticky %d\n", c == 's');
		break;
	case 'q': XQueryPointer(d, r, &a, &b, &x, &y, &i, &j, &m); printf("CC held control=%d buttons=%d\n", !!(m & ControlMask), !!(m & 0x1f00)); break;
	case 'd': i = set("G4 Control Click Enabled", -1); printf("CC devices %d, %d with it\n", devices, i); break;
	case 'x': printf("CC end\n"); return 1;
	}
	return 0;
}

int main(void)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
	d = XOpenDisplay(NULL);
	if (!d) return 1;
	int major = 2, minor = 2, moved = 0;
	XIQueryVersion(d, &major, &minor);
	r = DefaultRootWindow(d);
	w = XCreateSimpleWindow(d, r, 0, 0, DisplayWidth(d, 0), DisplayHeight(d, 0), 0, 0, 0x336699);
	XSetWindowAttributes at = {.override_redirect = True};
	XChangeWindowAttributes(d, w, CWOverrideRedirect, &at);
	XSelectInput(d, w, ButtonPressMask | ButtonReleaseMask | PointerMotionMask | KeyPressMask | KeyReleaseMask | StructureNotifyMask);
	XMapRaised(d, w);
	for (XEvent e; XNextEvent(d, &e), e.type != MapNotify;) ;
	XSetInputFocus(d, w, RevertToParent, CurrentTime);
	XkbSetDetectableAutoRepeat(d, True, NULL);
	XSync(d, False);
	printf("CC ready\n");
	struct pollfd p[2] = {{ConnectionNumber(d), POLLIN, 0}, {0, POLLIN, 0}};
	for (int two = 2;;) {
		if (!XPending(d)) {
			poll(p, two, -1);
			if (two == 2 && p[1].revents) {
				char c;
				if (read(0, &c, 1) != 1) two = 1;       /* (no more to read there: keys alone) */
				else if (act(c)) return 0;
			}
			continue;
		}
		XEvent e;
		XNextEvent(d, &e);
		if (e.type == MotionNotify) {
			if (!moved++) printf("CC moved\n");
			continue;
		}
		if (e.type == ButtonPress || e.type == ButtonRelease)
			printf("CC button%s %u control=%d%s\n", e.type == ButtonPress ? "+" : "-", e.xbutton.button, !!(e.xbutton.state & ControlMask),
			       e.xbutton.state & ShiftMask ? " shift=1" : "");
		else if (e.type == KeyPress || e.type == KeyRelease) {
			KeySym k = XLookupKeysym(&e.xkey, 0);
			if (k == XK_Control_L || k == XK_Control_R) printf("CC control%s\n", e.type == KeyPress ? "+" : "-");
			else if (k < 128 && e.type == KeyPress && act((int)k)) return 0;
		} else continue;
		moved = 0;
	}
}
