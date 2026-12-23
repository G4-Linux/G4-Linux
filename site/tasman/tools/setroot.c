/* SPDX-License-Identifier: GPL-2.0-or-later */
/* setroot FILE: the screenshot screen's wallpaper at its own (2x) size, as wallpaper
 * setters leave it (Esetroot's convention): a pixmap kept after this exits, named in
 * _XROOTPMAP_ID and ESETROOT_PMAP_ID, so the compositor draws the desktop from it.
 * (g4-shell sets a 1x one; at 2x the compositor would show a quarter of it.) */
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <cairo-xlib.h>
#include <gdk/gdk.h>
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <stdio.h>

int main(int argc, char **argv)
{
	if (argc < 2)
		return 2;
	Display *d = XOpenDisplay(NULL);
	if (!d)
		return 1;
	int s = DefaultScreen(d);
	Window root = RootWindow(d, s);
	int w = DisplayWidth(d, s), h = DisplayHeight(d, s);
	GdkPixbuf *pb = gdk_pixbuf_new_from_file_at_scale(argv[1], w, h, FALSE, NULL);
	if (!pb)
		return 1;
	Pixmap pm = XCreatePixmap(d, root, w, h, DefaultDepth(d, s));
	cairo_surface_t *cs = cairo_xlib_surface_create(d, pm, DefaultVisual(d, s), w, h);
	cairo_t *cr = cairo_create(cs);
	gdk_cairo_set_source_pixbuf(cr, pb, 0, 0);
	cairo_paint(cr);
	cairo_destroy(cr);
	cairo_surface_flush(cs);
	cairo_surface_destroy(cs);
	Atom a = XInternAtom(d, "_XROOTPMAP_ID", False), e = XInternAtom(d, "ESETROOT_PMAP_ID", False);
	XChangeProperty(d, root, a, XA_PIXMAP, 32, PropModeReplace, (unsigned char *)&pm, 1);
	XChangeProperty(d, root, e, XA_PIXMAP, 32, PropModeReplace, (unsigned char *)&pm, 1);
	XSetWindowBackgroundPixmap(d, root, pm);
	XClearWindow(d, root);
	XSetCloseDownMode(d, RetainPermanent);
	XCloseDisplay(d);
	return 0;
}
