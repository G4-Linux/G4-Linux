/* SPDX-License-Identifier: GPL-2.0-or-later */
/* setroot PNG: the picture as the wallpaper (_XROOTPMAP_ID), scaled to the screen; for tests. */
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <cairo-xlib.h>
#include <stdio.h>
int main(int argc, char **argv)
{
	Display *d = XOpenDisplay(NULL);
	if (!d || argc < 2) return 1;
	int s = DefaultScreen(d), w = DisplayWidth(d, s), h = DisplayHeight(d, s);
	Window root = RootWindow(d, s);
	cairo_surface_t *img = cairo_image_surface_create_from_png(argv[1]);
	if (cairo_surface_status(img)) { fprintf(stderr, "can't read %s\n", argv[1]); return 1; }
	Pixmap pm = XCreatePixmap(d, root, w, h, DefaultDepth(d, s));
	cairo_surface_t *xs = cairo_xlib_surface_create(d, pm, DefaultVisual(d, s), w, h);
	cairo_t *c = cairo_create(xs);
	cairo_scale(c, (double)w / cairo_image_surface_get_width(img), (double)h / cairo_image_surface_get_height(img));
	cairo_set_source_surface(c, img, 0, 0);
	cairo_paint(c);
	cairo_destroy(c);
	cairo_surface_destroy(xs);
	Atom a = XInternAtom(d, "_XROOTPMAP_ID", False), e = XInternAtom(d, "ESETROOT_PMAP_ID", False);
	XChangeProperty(d, root, a, XA_PIXMAP, 32, PropModeReplace, (unsigned char *)&pm, 1);
	XChangeProperty(d, root, e, XA_PIXMAP, 32, PropModeReplace, (unsigned char *)&pm, 1);
	XSetWindowBackgroundPixmap(d, root, pm);
	XClearWindow(d, root);
	XSetCloseDownMode(d, RetainPermanent);
	XCloseDisplay(d);
	return 0;
}
