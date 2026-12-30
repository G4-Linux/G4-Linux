/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * A small picture out of a file from anywhere: what other browsers write beside a bookmark they export,
 * ICON="data:image/png;base64,...", as a square of ICON_SIDE points. Only PNG, of ICON_PNG_MOST bytes and ICON_WIDEST points at
 * most each way, which is known before anything is allocated for it. libpng is given a copy with nothing but the picture in it:
 * the texts and colour profiles a PNG may carry, which can be packed a thousand to one, are left out. What's broken in any way is
 * no picture, and nobody is told. (scripts/tests/browser-import.c) */
#ifndef ICONPNG_H
#define ICONPNG_H
#include <cairo.h>
#include <glib.h>
#include <string.h>

#define ICON_SIDE 16
#define ICON_PNG_MOST (48 << 10)       /* bytes */
#define ICON_WIDEST 256

typedef struct { const guchar *at, *end; } IconFrom;

static cairo_status_t icon_more(void *from, unsigned char *to, unsigned int n)
{
	IconFrom *f = from;
	if ((gsize)(f->end - f->at) < n)
		return CAIRO_STATUS_READ_ERROR;
	memcpy(to, f->at, n);
	f->at += n;
	return CAIRO_STATUS_SUCCESS;
}

static guint32 icon_number(const guchar *p) { return (guint32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

/* The picture's own parts of a PNG, and its size; or NULL. */
static GByteArray *icon_parts(const guchar *d, gsize len, guint32 *wide, guint32 *high)
{
	static const guchar START[] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n', 0, 0, 0, 13, 'I', 'H', 'D', 'R'};
	if (len > ICON_PNG_MOST || len < sizeof START + 17 || memcmp(d, START, sizeof START))
		return NULL;
	*wide = icon_number(d + 16);
	*high = icon_number(d + 20);
	if (!*wide || !*high || *wide > ICON_WIDEST || *high > ICON_WIDEST)
		return NULL;
	GByteArray *o = g_byte_array_sized_new(len);
	g_byte_array_append(o, d, 33);
	for (gsize at = 33; len - at >= 12;) {
		guint32 n = icon_number(d + at);
		const char *name = (const char *)d + at + 4;
		if (n > len - at - 12)
			break;
		if (!memcmp(name, "PLTE", 4) || !memcmp(name, "tRNS", 4) || !memcmp(name, "IDAT", 4) || !memcmp(name, "IEND", 4))
			g_byte_array_append(o, d + at, n + 12);
		if (!memcmp(name, "IEND", 4))
			return o;
		at += n + 12;
	}
	g_byte_array_unref(o);
	return NULL;
}

/* As a square of ICON_SIDE, in the middle of it if it's no square; NULL if there's nothing to be seen. */
static cairo_surface_t *icon_square(cairo_surface_t *big, double wide, double high)
{
	cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, ICON_SIDE, ICON_SIDE);
	cairo_t *cr = cairo_create(s);
	double k = ICON_SIDE / MAX(wide, high);
	cairo_translate(cr, (ICON_SIDE - wide * k) / 2, (ICON_SIDE - high * k) / 2);
	cairo_scale(cr, k, k);
	cairo_set_source_surface(cr, big, 0, 0);
	cairo_pattern_set_filter(cairo_get_source(cr), k == 1 ? CAIRO_FILTER_NEAREST : CAIRO_FILTER_GOOD);
	cairo_paint(cr);
	gboolean good = cairo_status(cr) == CAIRO_STATUS_SUCCESS, seen = FALSE;
	cairo_destroy(cr);
	cairo_surface_flush(s);
	for (int y = 0; good && !seen && y < ICON_SIDE; y++) {
		const guint32 *row = (const guint32 *)(const void *)(cairo_image_surface_get_data(s) + y * cairo_image_surface_get_stride(s));
		for (int x = 0; x < ICON_SIDE; x++)
			seen |= row[x] >> 24 > 16;
	}
	if (seen)
		return s;
	cairo_surface_destroy(s);
	return NULL;
}

static cairo_surface_t *icon_from_png(const guchar *data, gsize len)
{
	guint32 wide, high;
	g_autoptr(GByteArray) parts = icon_parts(data, len, &wide, &high);
	if (!parts)
		return NULL;
	IconFrom from = {parts->data, parts->data + parts->len};
	cairo_surface_t *big = cairo_image_surface_create_from_png_stream(icon_more, &from), *s = NULL;
	if (cairo_surface_status(big) == CAIRO_STATUS_SUCCESS && cairo_image_surface_get_width(big) == (int)wide && cairo_image_surface_get_height(big) == (int)high)
		s = icon_square(big, wide, high);
	cairo_surface_destroy(big);
	return s;
}

/* What ICON="..." has: "data:image/png;base64," and so on. */
static cairo_surface_t *icon_from_words(const char *words)
{
	static const char KIND[] = "data:image/png;base64,";
	if (g_ascii_strncasecmp(words, KIND, sizeof KIND - 1) || strlen(words) > ICON_PNG_MOST / 3 * 4)
		return NULL;
	gsize len = 0;
	g_autofree guchar *data = g_base64_decode(words + sizeof KIND - 1, &len);
	return data ? icon_from_png(data, len) : NULL;
}
#endif
