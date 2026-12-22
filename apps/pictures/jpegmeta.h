/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * What a camera wrote in a JPEG (when, where, with what: its Exif block) and its colour profile, taken from one
 * JPEG and put in another made from it. A picture that's changed is decoded and written anew, which would lose
 * them, and with them the photo's date. The way up is set to upright, as the new one is, and the camera's
 * little preview is wiped: it would still show what was cropped away or drawn over.
 */
#pragma once
#include <glib.h>
#include <string.h>

typedef struct { guint8 *d; gsize n; gboolean le; } JmTiff;

static inline guint jm16(const JmTiff *t, gsize p)
{
	return t->n < 2 || p > t->n - 2 ? 0 : t->le ? t->d[p] | t->d[p + 1] << 8 : t->d[p] << 8 | t->d[p + 1];
}

static inline guint32 jm32(const JmTiff *t, gsize p)
{
	if (t->n < 4 || p > t->n - 4)   /* (p + 4 can come round to 0 in 32 bits) */
		return 0;
	guint32 a = t->d[p], b = t->d[p + 1], c = t->d[p + 2], d = t->d[p + 3];
	return t->le ? a | b << 8 | c << 16 | d << 24 : a << 24 | b << 16 | c << 8 | d;
}

static inline void jm_tidy(guint8 *d, gsize n)
{
	JmTiff t = {d, n, n > 1 && d[0] == 'I'};
	if (n < 8)
		return;
	gsize ifd = jm32(&t, 4);
	guint count = jm16(&t, ifd);
	if (ifd > n)
		return;
	for (guint k = 0; k < count && ifd + 2 + (gsize)k * 12 + 12 <= n; k++) {
		gsize e = ifd + 2 + (gsize)k * 12;
		if (jm16(&t, e) == 0x0112) {
			d[e + 8] = t.le ? 1 : 0;
			d[e + 9] = t.le ? 0 : 1;
		}
	}
	gsize next = ifd + 2 + (gsize)count * 12, two = jm32(&t, next);
	if (next > n - 4 || !two || two > n)
		return;
	memset(d + next, 0, 4);                 /* no second picture */
	gsize at = 0, len = 0;
	count = jm16(&t, two);
	for (guint k = 0; k < count && two + 2 + (gsize)k * 12 + 12 <= n; k++) {
		gsize e = two + 2 + (gsize)k * 12;
		if (jm16(&t, e) == 0x0201)
			at = jm32(&t, e + 8);
		if (jm16(&t, e) == 0x0202)
			len = jm32(&t, e + 8);
	}
	if (at >= 8 && at < n)
		memset(d + at, 0, MIN(len, n - at));
}

/* TO (a JPEG) with FROM's Exif block and colour profile; NULL if there's nothing to add. */
static inline GByteArray *jpeg_with_meta(const guint8 *from, gsize fn, const guint8 *to, gsize tn)
{
	if (fn < 4 || from[0] != 0xff || from[1] != 0xd8 || tn < 4 || to[0] != 0xff || to[1] != 0xd8)
		return NULL;
	GByteArray *keep = g_byte_array_new();
	for (gsize i = 2; i + 4 <= fn && from[i] == 0xff;) {
		guint8 m = from[i + 1];
		if (m == 0xff) {
			i++;
			continue;
		}
		if (m == 0xda || m == 0xd9)
			break;
		gsize len = (gsize)(from[i + 2] << 8 | from[i + 3]);
		if (len < 2 || i + 2 + len > fn)
			break;
		const guint8 *b = from + i + 4;
		if ((m == 0xe1 && len >= 8 && !memcmp(b, "Exif\0\0", 6)) || (m == 0xe2 && len >= 14 && !memcmp(b, "ICC_PROFILE\0", 12))) {
			guint was = keep->len;
			g_byte_array_append(keep, from + i, (guint)(2 + len));
			if (m == 0xe1)
				jm_tidy(keep->data + was + 10, len - 8);
		}
		i += 2 + len;
	}
	if (!keep->len) {
		g_byte_array_unref(keep);
		return NULL;
	}
	/* After the new one's own first block (JFIF), if it has one */
	gsize at = 2;
	if (tn > 6 && to[2] == 0xff && to[3] == 0xe0)
		at = MIN(tn, 4 + (gsize)(to[4] << 8 | to[5]));
	GByteArray *out = g_byte_array_sized_new((guint)(tn + keep->len));
	g_byte_array_append(out, to, (guint)at);
	g_byte_array_append(out, keep->data, keep->len);
	g_byte_array_append(out, to + at, (guint)(tn - at));
	g_byte_array_unref(keep);
	return out;
}
