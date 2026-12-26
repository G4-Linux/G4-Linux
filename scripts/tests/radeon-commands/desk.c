/* SPDX-License-Identifier: GPL-2.0-or-later */
/* desk: some windows, and things happening to them once a compositor runs, each after a rest: for recording what the desktop's effects draw.
 * Each thing is done with the server held, so that the compositor hears of all of it at once, and draws the same number of pictures every time.
 *   cc -o desk desk.c -lX11 -lm */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
static Display *d; static int s;
static void rest(void) { XUngrabServer(d); XSync(d, 0); usleep(2500000); XGrabServer(d); }
static void prop(Window w, const char *n, Atom t, int k, void *v, int c) { XChangeProperty(d, w, XInternAtom(d, n, 0), t, k == 8 ? 8 : 32, PropModeReplace, v, c); }
static Window win(int x, int y, int w, int h, int depth, const char *type, unsigned long bg)
{
	XVisualInfo v; XMatchVisualInfo(d, s, depth, TrueColor, &v); XSetWindowAttributes a = { 0 }; a.colormap = XCreateColormap(d, RootWindow(d, s), v.visual, AllocNone); a.background_pixel = bg; a.override_redirect = 0;
	Window n = XCreateWindow(d, RootWindow(d, s), x, y, w, h, 0, depth, InputOutput, v.visual, CWColormap | CWBorderPixel | CWBackPixel | CWOverrideRedirect, &a); Atom t = XInternAtom(d, type, 0); prop(n, "_NET_WM_WINDOW_TYPE", XA_ATOM, 32, &t, 1); long st[2] = { 1, 0 }; prop(n, "WM_STATE", XInternAtom(d, "WM_STATE", 0), 32, st, 2);
	XMapWindow(d, n); XSync(d, 0); GC g = XCreateGC(d, n, 0, NULL); for (int i = 0; i < 12; i++) { XSetForeground(d, g, 0xff000000u | (i * 0x152637u & 0xffffff)); XFillRectangle(d, n, g, 10 + i * 13, 10 + i * 9, 40, 30); XDrawLine(d, n, g, 0, i * 20, w, h - i * 20); } XFreeGC(d, g); return n;
}
int main(void)
{
	d = XOpenDisplay(NULL); s = DefaultScreen(d); Window r = RootWindow(d, s); long v;
	Window desk = win(0, 0, 1024, 768, 24, "_NET_WM_WINDOW_TYPE_DESKTOP", 0x4060a0), a = win(100, 80, 420, 300, 24, "_NET_WM_WINDOW_TYPE_NORMAL", 0xe0e0e0), b = win(300, 200, 500, 380, 24, "_NET_WM_WINDOW_TYPE_NORMAL", 0xf4f4f4), dock = win(200, 690, 620, 70, 32, "_NET_WM_WINDOW_TYPE_DOCK", 0x80202020);
	(void)desk; XSync(d, 0); for (int i = 0; i < 240 && !XGetSelectionOwner(d, XInternAtom(d, "_NET_WM_CM_S0", 0)); i++) usleep(250000);
	usleep(6000000); XGrabServer(d);
	prop(r, "_NET_ACTIVE_WINDOW", XA_WINDOW, 32, &b, 1); rest();
	for (int i = 0; i < 4; i++) { XMoveWindow(d, a, 100 + i * 30, 80 + i * 20); rest(); }
	XResizeWindow(d, b, 560, 330); rest(); XRaiseWindow(d, a); rest();
	Window menu = win(400, 120, 180, 260, 32, "_NET_WM_WINDOW_TYPE_POPUP_MENU", 0xe0ffffff); rest(); XUnmapWindow(d, menu); rest();
	v = 0x80000000u; prop(a, "_NET_WM_WINDOW_OPACITY", XA_CARDINAL, 32, &v, 1); rest();
	GC g = XCreateGC(d, b, 0, NULL); for (int i = 0; i < 4; i++) { XSetForeground(d, g, 0x3060c0 * (i + 1)); XFillRectangle(d, b, g, 50 + i * 40, 60, 33, 200); rest(); }
	Window t = win(600, 90, 220, 160, 24, "_NET_WM_WINDOW_TYPE_DIALOG", 0xffeecc); rest(); XDestroyWindow(d, t); rest(); XUnmapWindow(d, b); rest(); XMapWindow(d, b); rest(); XUnmapWindow(d, dock); rest();
	XUngrabServer(d); return 0;
}
