/* SPDX-License-Identifier: GPL-2.0-or-later */
/* access-keys.c: Accessibility's sticky, slow, bounce and mouse keys (apps/settings/access.c), with keys
 * really pressed on a test X server (XTEST), never on the screen in use. Run by access.sh. */
#include "access.h"
#include "apply.h"

#include <X11/XKBlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/XTest.h>
#include <X11/keysym.h>
#include <stdio.h>
#include <unistd.h>

static Display *d;
static Window w;
static int fails;

static void key(KeySym s, int ms)
{
	KeyCode k = XKeysymToKeycode(d, s);
	XTestFakeKeyEvent(d, k, True, 0);
	XSync(d, False);
	usleep(ms * 1000);
	XTestFakeKeyEvent(d, k, False, 0);
	XSync(d, False);
	usleep(60000);
}

/* How many presses of s came, and the modifiers with the last. */
static int got(KeySym s, unsigned *state)
{
	XEvent e;
	int n = 0;
	*state = 0;
	XSync(d, False);
	usleep(100000);
	while (XPending(d)) {
		XNextEvent(d, &e);
		if (e.type == KeyPress && XLookupKeysym(&e.xkey, 0) == s) {
			n++;
			*state = e.xkey.state;
		}
	}
	return n;
}

static void check(const char *what, int ok)
{
	printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	fails += !ok;
}

static void where(int *x, int *y)
{
	Window r, c;
	int i;
	unsigned m;
	XQueryPointer(d, w, &r, &c, x, y, &i, &i, &m);
}

int main(void)
{
	unsigned st;
	int n, x0, y0, x, y;
	d = XOpenDisplay(NULL);
	if (!d)
		return 2;
	AccessPrefs off, p;
	access_load(&off);
	XSetWindowAttributes a = {.override_redirect = True};
	w = XCreateSimpleWindow(d, DefaultRootWindow(d), 300, 300, 200, 200, 0, 0, 0);
	XChangeWindowAttributes(d, w, CWOverrideRedirect, &a);
	XSelectInput(d, w, KeyPressMask);
	XMapRaised(d, w);
	XSync(d, False);
	usleep(200000);
	XSetInputFocus(d, w, RevertToParent, CurrentTime);

	key(XK_Shift_L, 20); key(XK_a, 20);
	n = got(XK_a, &st);
	check("off: Shift, then a, is a plain a", n == 1 && !(st & ShiftMask));

	p = off; p.sticky = TRUE;
	check("sticky keys accepted by X", access_apply_keys(d, &p));
	key(XK_Shift_L, 20); key(XK_a, 20);
	n = got(XK_a, &st);
	check("sticky: Shift, then a, is Shift-a", n == 1 && (st & ShiftMask));
	key(XK_a, 20);
	n = got(XK_a, &st);
	check("sticky: for one key only", n == 1 && !(st & ShiftMask));
	key(XK_Super_L, 20); key(XK_Shift_L, 20); key(XK_z, 20);
	n = got(XK_z, &st);
	check("sticky: Command, Shift, z, one after another", n == 1 && (st & ShiftMask) && (st & Mod4Mask));
	key(XK_Shift_L, 20); key(XK_Shift_L, 20); key(XK_a, 20); key(XK_a, 20);
	n = got(XK_a, &st);
	check("sticky: pressed twice, it stays down", n == 2 && (st & ShiftMask));
	key(XK_Shift_L, 20); key(XK_a, 20);
	n = got(XK_a, &st);
	check("sticky: once more lets it go", n == 1 && !(st & ShiftMask));

	p = off; p.slow = TRUE; p.slow_delay = 300;
	access_apply_keys(d, &p);
	key(XK_a, 60);
	n = got(XK_a, &st);
	check("slow: a brushed key is ignored", n == 0);
	key(XK_a, 450);
	n = got(XK_a, &st);
	check("slow: a held key counts", n >= 1);

	p = off; p.bounce = TRUE; p.bounce_delay = 400;
	access_apply_keys(d, &p);
	key(XK_a, 20); key(XK_a, 20);
	n = got(XK_a, &st);
	check("bounce: twice quickly is once", n == 1);
	usleep(700000);

	p = off; p.mouse = TRUE;
	access_apply_keys(d, &p);
	XTestFakeMotionEvent(d, -1, 500, 400, 0);
	XSync(d, False);
	where(&x0, &y0);
	key(XK_KP_Right, 900);
	where(&x, &y);
	printf("     (moved %d, %d in 0.9 s)\n", x - x0, y - y0);
	check("mouse keys: the keypad's 6 moves right", x > x0 + 20 && y == y0);

	access_apply_keys(d, &off);
	where(&x0, &y0);
	key(XK_KP_Right, 400);
	where(&x, &y);
	check("off again: it doesn't", x == x0 && y == y0);
	XkbDescPtr k = XkbGetMap(d, 0, XkbUseCoreKbd);
	XkbGetControls(d, XkbAllControlsMask, k);
	check("off again: keys still repeat", (k->ctrls->enabled_ctrls & XkbRepeatKeysMask) != 0);
	XkbFreeKeyboard(k, 0, True);
	XCloseDisplay(d);
	printf("%d failed\n", fails);
	return fails != 0;
}
