/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The shell: the pictures a program gives its own window (_NET_WM_ICON). build.sh takes the function out of
 * g4-shell.c with its longs made 32 bits, as they are on the G4. */
#include <gtk/gtk.h>

static const uint8_t *given;
static size_t given_len;

static guint32 *prop(guint32 w, const char *name, guint32 *n)
{
	*n = given_len / 4;
	guint32 *v = g_malloc(*n * 4 + 1);
	for (guint32 i = 0; i < *n; i++)        /* (the low byte first, whatever runs this) */
		v[i] = given[4 * i] | given[4 * i + 1] << 8 | given[4 * i + 2] << 16 | (guint32)given[4 * i + 3] << 24;
	return v;
}

/* As it answers where sizes are 32 bits. */
static GdkPixbuf *pixbuf_new(GdkColorspace c, gboolean a, int bits, int w, int h)
{
	return w <= 0 || h <= 0 || (guint64)w * 4 * h > G_MAXINT32 ? NULL : gdk_pixbuf_new(c, a, bits, w, h);
}

static cairo_surface_t *icon_from_pixbuf(GdkPixbuf *p)
{
	g_assert(p);
	return NULL;
}

#define gdk_pixbuf_new pixbuf_new
#define XFree g_free
#define Window guint32
#include "shell_icon.part.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	given = data;
	given_len = size;
	icon_of_window(1);
	return 0;
}
