/* SPDX-License-Identifier: GPL-2.0-or-later */
/* dock-window NAME TITLE X Y W H [COLOUR] [full|cover [MS]]: a window with a program's name, for the tests of the Dock (dock-lib.sh). It
 * says which clicks reach it: "press BUTTON at X Y (screen X Y)". full: over the whole screen, as a film or a game has it.
 * cover: without asking the window manager, as an old game or a locked screen has it (and gone after so many milliseconds). */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
int main(int c, char **v) {
	Display *d = XOpenDisplay(0); int x = atoi(v[3]), y = atoi(v[4]), w = atoi(v[5]), h = atoi(v[6]);
	Window win = XCreateSimpleWindow(d, DefaultRootWindow(d), x, y, w, h, 0, 0, c > 7 ? strtoul(v[7], 0, 16) : 0xffffff);
	XClassHint ch = {v[1], v[1]}; XSetClassHint(d, win, &ch); XStoreName(d, win, v[2]);
	XSizeHints sh = {.flags = USPosition | USSize, .x = x, .y = y, .width = w, .height = h}; XSetWMNormalHints(d, win, &sh);
	Atom del = XInternAtom(d, "WM_DELETE_WINDOW", 0); XSetWMProtocols(d, win, &del, 1);
	if (c > 8 && !strcmp(v[8], "full")) { Atom fs = XInternAtom(d, "_NET_WM_STATE_FULLSCREEN", 0); XChangeProperty(d, win, XInternAtom(d, "_NET_WM_STATE", 0), XA_ATOM, 32, PropModeReplace, (unsigned char *)&fs, 1); }
	XSelectInput(d, win, ExposureMask | ButtonPressMask);
	if (c > 8 && !strcmp(v[8], "cover")) { XSetWindowAttributes a = {.override_redirect = True}; XChangeWindowAttributes(d, win, CWOverrideRedirect, &a); if (c > 9) { alarm(atoi(v[9]) / 1000); } }
	XMapRaised(d, win);
	setvbuf(stdout, 0, _IOLBF, 0);
	GC g = XCreateGC(d, win, 0, 0);
	for (XEvent e;;) { XNextEvent(d, &e);
		if (e.type == ClientMessage) return 0;
		if (e.type == ButtonPress) printf("press %d at %d %d (screen %d %d)\n", e.xbutton.button, e.xbutton.x, e.xbutton.y, e.xbutton.x_root, e.xbutton.y_root);
		if (e.type == Expose) for (int i = 20; i < 4000; i += 40) XDrawLine(d, win, g, 0, i, 4000, i);
	}
}
