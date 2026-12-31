/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Starts one of XScreenSaver's savers (PROGRAM, with ARGS) for G4 Linux's lock screen, which calls it as
 * apps/lock/SAVERS.md says: NAME --window 0xID, or G4_SAVER_WINDOW. XScreenSaver's own take --window-id.
 *
 * First it looks whether OpenGL can draw in that window, and draws on the graphics chip. If not, it ends
 * with 3 ("I can't run here"), and the screen goes black: XScreenSaver's would end with 1, and be started
 * again and again, or draw with the processor until the lock screen kills them.
 *
 *   cc -DPROGRAM='"/usr/libexec/.../pipes"' -DARGS='"--delay", "33000",' starter.c -lGL -lX11 */
#include <GL/gl.h>
#include <GL/glx.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int no(const char *why)
{
	fprintf(stderr, "%s: %s: black instead\n", PROGRAM, why);
	return 3;
}

/* A window that has gone, or OpenGL that won't: the same answer. */
static int x_error(Display *dpy, XErrorEvent *e)
{
	(void)dpy;
	(void)e;
	_exit(3);
}

static const char *why_not(Display *dpy, Window win)
{
	XWindowAttributes a;
	int gl = 0, twice = 0, depth = 0, n = 0;
	if (!XGetWindowAttributes(dpy, win, &a))
		return "no window";
	if (!glXQueryExtension(dpy, NULL, NULL))
		return "no OpenGL here";
	/* They draw straight into the window, so its own visual has to do: two buffers, and depth. */
	XVisualInfo want = {.visualid = XVisualIDFromVisual(a.visual)}, *v = XGetVisualInfo(dpy, VisualIDMask, &want, &n);
	if (!v || glXGetConfig(dpy, v, GLX_USE_GL, &gl) || !gl || glXGetConfig(dpy, v, GLX_DOUBLEBUFFER, &twice) || !twice ||
	    glXGetConfig(dpy, v, GLX_DEPTH_SIZE, &depth) || depth < 16)
		return "OpenGL can't draw 3D in this window";
	GLXContext c = glXCreateContext(dpy, v, NULL, True);
	if (!c || !glXIsDirect(dpy, c) || !glXMakeCurrent(dpy, win, c))
		return "OpenGL doesn't reach the graphics chip";
	const char *r = (const char *)glGetString(GL_RENDERER);
	static const char *const soft[] = {"llvmpipe", "softpipe", "Software Rasterizer", "swrast", "Mesa X11"};
	for (unsigned i = 0; i < sizeof soft / sizeof *soft; i++)
		if (!r || (strstr(r, soft[i]) && !getenv("G4_SAVER_SOFTWARE_OK")))      /* (for tests) */
			return "OpenGL draws with the processor here";
	glXMakeCurrent(dpy, None, NULL);
	glXDestroyContext(dpy, c);
	XFree(v);
	return NULL;
}

int main(int argc, char **argv)
{
	const char *id = getenv("G4_SAVER_WINDOW");
	for (int i = 1; i + 1 < argc; i++)
		if (!strcmp(argv[i], "--window"))
			id = argv[i + 1];
	char *end = NULL;
	unsigned long win = id ? strtoul(id, &end, 0) : 0;
	if (!win || *end)
		return no("no window to draw in (--window 0xID)");
	XSetErrorHandler(x_error);
	Display *dpy = XOpenDisplay(NULL);
	if (!dpy)
		return no("no display");
	const char *why = why_not(dpy, win);
	if (why)
		return no(why);
	XCloseDisplay(dpy);
	char number[32];
	snprintf(number, sizeof number, "0x%lx", win);
	char *const args[] = {(char *)PROGRAM, (char *)"--window-id", number, ARGS NULL};
	execv(PROGRAM, args);
	return no("it isn't there");
}
