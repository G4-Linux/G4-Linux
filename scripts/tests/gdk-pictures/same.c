/* SPDX-License-Identifier: GPL-2.0-or-later */
/* For gdk-pictures-altivec.sh: GDK's conversion of a picture for cairo without our patch (plain_paint) and with it (new_paint). Every colour with
 * every transparency, and pictures of 1 to 79 points across that begin at each place in 16 bytes: the same bytes, and none beside the picture. */
#include <gdk/gdk.h>
#include <stdlib.h>
#include <string.h>
void plain_paint(cairo_surface_t *, const GdkPixbuf *);
void new_paint(cairo_surface_t *, const GdkPixbuf *);
static long n, bad;

static void both(GdkPixbuf *p, int shift)
{
	int w = gdk_pixbuf_get_width(p), h = gdk_pixbuf_get_height(p), stride = 4 * w + 4 * (w % 3);
	cairo_format_t f = gdk_pixbuf_get_has_alpha(p) ? CAIRO_FORMAT_ARGB32 : CAIRO_FORMAT_RGB24;
	size_t size = stride * h + 64;
	guchar *m[2];
	for (int k = 0; k < 2; k++) {
		if (posix_memalign((void **)&m[k], 16, size)) exit(2);
		memset(m[k], 0x5a, size);
		cairo_surface_t *s = cairo_image_surface_create_for_data(m[k] + 16 + 4 * shift, f, w, h, stride);
		(k ? new_paint : plain_paint)(s, p);
		cairo_surface_destroy(s);
	}
	bad += !!memcmp(m[0], m[1], size);
	n++;
	free(m[0]);
	free(m[1]);
}

int main(void)
{
	GdkPixbuf *all = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, 256, 256);
	guchar *p = gdk_pixbuf_get_pixels(all);
	for (int a = 0; a < 256; a++)
		for (int c = 0; c < 256; c++) {
			guchar *q = p + a * gdk_pixbuf_get_rowstride(all) + 4 * c;
			q[0] = c; q[1] = 255 - c; q[2] = c ^ 0x55; q[3] = a;
		}
	both(all, 0);
	srand(3);
	for (int w = 1; w < 80; w++)
		for (int alpha = 0; alpha < 2; alpha++)
			for (int from = 0; from < 16; from += alpha ? 4 : 1)
				for (int shift = 0; shift < 4; shift++) {
					int ch = 3 + alpha, stride = w * ch + 5;
					guchar *in;
					if (posix_memalign((void **)&in, 16, stride * 3 + 32)) return 2;
					for (int i = 0; i < stride * 3 + 32; i++) in[i] = rand() >> 6;
					GdkPixbuf *x = gdk_pixbuf_new_from_data(in + from, GDK_COLORSPACE_RGB, alpha, 8, w, 3, stride, NULL, NULL);
					both(x, shift);
					g_object_unref(x);
					free(in);
				}
	g_print("%ld pictures, %ld differ\n", n, bad);
	return bad != 0;
}
