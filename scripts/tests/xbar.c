/* SPDX-License-Identifier: GPL-2.0-or-later */
/* xbar: for compositor-bar.sh: a menu bar (a dock across the top, 24 high) and a plain window (300x200 at 700,80), drawn in as
 * asked, and what the screen shows of them. Commands, one a line:
 *   large bar|win N   all of it in colour N
 *   small bar|win N   a small part of it
 *   look bar|win        the colours the screen shows there now: the large part's, and the small part's */
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <stdio.h>
#include <string.h>

static Display *d;
static Window win[2];
static GC gc;
static const int at[2][4] = {{0, 0, 1024, 24}, {700, 80, 300, 200}};

static void fill(int k, int n, int small)
{
	XSetForeground(d, gc, (unsigned long)n * 0x101820 + 0x202020);
	if (small) XFillRectangle(d, win[k], gc, 60, 0, 60, 24);
	else XFillRectangle(d, win[k], gc, 0, 0, at[k][2], at[k][3]);
	XSync(d, False);
}

static int colour(int x, int y)
{
	XImage *i = XGetImage(d, DefaultRootWindow(d), x, y, 1, 1, AllPlanes, ZPixmap);
	unsigned long v = i ? XGetPixel(i, 0, 0) & 0xffffff : 0;
	if (i) XDestroyImage(i);
	for (int n = 0; n < 8; n++) if (v == (unsigned long)n * 0x101820 + 0x202020) return n;
	return -1;
}

int main(void)
{
	if (!(d = XOpenDisplay(NULL))) return 2;
	Window root = DefaultRootWindow(d);
	for (int k = 0; k < 2; k++) {
		win[k] = XCreateSimpleWindow(d, root, at[k][0], at[k][1], at[k][2], at[k][3], 0, 0, 0x202020);
		XStoreName(d, win[k], k ? "XbarWin" : "XbarBar");
		XSizeHints h = {.flags = USPosition | PPosition, .x = at[k][0], .y = at[k][1]};
		XSetWMNormalHints(d, win[k], &h);
		Atom dock = XInternAtom(d, "_NET_WM_WINDOW_TYPE_DOCK", False);
		if (!k) XChangeProperty(d, win[k], XInternAtom(d, "_NET_WM_WINDOW_TYPE", False), XA_ATOM, 32, PropModeReplace, (unsigned char *)&dock, 1);
		XMapWindow(d, win[k]);
	}
	gc = XCreateGC(d, win[0], 0, NULL);
	XSync(d, False);
	char line[80], what[20], which[20];
	setvbuf(stdout, NULL, _IOLBF, 0);
	while (fgets(line, sizeof line, stdin)) {
		int n = 0;
		if (sscanf(line, "%19s %19s %d", what, which, &n) < 2) continue;
		int k = !strcmp(which, "win");
		if (!strcmp(what, "large") || !strcmp(what, "small")) fill(k, n, what[0] == 's');
		else {
			Window child;
			int x, y;
			XTranslateCoordinates(d, win[k], root, 0, 0, &x, &y, &child);
			printf("%d %d\n", colour(x + 200, y + 12), colour(x + 90, y + 12));
		}
	}
	return 0;
}
