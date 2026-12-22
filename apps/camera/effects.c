/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The effects: each one pass over the picture, with a table or a little arithmetic. */
#include "camera.h"

#include <string.h>
#include "g4tr.h"

static const char *const names[FX_COUNT] = {N_("Normal"), N_("Mono"), N_("Sepia"), N_("Noir"), N_("Warm"), N_("Vivid"), N_("Poster"), N_("Twin"), N_("Blocks")};

const char *fx_name(Fx f) { return f < FX_COUNT ? names[f] : ""; }

static inline guint8 cl(int v) { return (guint8)(v < 0 ? 0 : v > 255 ? 255 : v); }

static void by_light(Pic *p, const guint32 t[256])
{
	guint32 *d = p->px, *end = d + (gsize)p->w * p->h;
	for (; d < end; d++) {
		guint32 v = *d;
		*d = t[(((v >> 16) & 255) * 77 + ((v >> 8) & 255) * 151 + (v & 255) * 28) >> 8];
	}
}

static void by_channel(Pic *p, const guint8 r[256], const guint8 g[256], const guint8 b[256])
{
	guint32 *d = p->px, *end = d + (gsize)p->w * p->h;
	for (; d < end; d++) {
		guint32 v = *d;
		*d = (guint32)r[(v >> 16) & 255] << 16 | (guint32)g[(v >> 8) & 255] << 8 | b[v & 255];
	}
}

void fx_apply(Pic *p, Fx f)
{
	guint32 t[256];
	guint8 r[256], g[256], b[256];
	switch (f) {
	case FX_MONO:
	case FX_SEPIA:
	case FX_NOIR:
		for (int i = 0; i < 256; i++) {
			/* (Noir: an S-curve, dark darker and light lighter) */
			int s = i < 128 ? i * i / 128 : 255 - (255 - i) * (255 - i) / 128;
			t[i] = f == FX_MONO ? i * 0x010101u
			     : f == FX_NOIR ? cl(s) * 0x010101u
			     : (guint32)cl(i * 270 / 256 + 14) << 16 | (guint32)cl(i * 235 / 256 + 6) << 8 | cl(i * 185 / 256);
		}
		by_light(p, t);
		break;
	case FX_WARM:
	case FX_POSTER:
		for (int i = 0; i < 256; i++) {
			int s = (i * 4 / 256) * 85;
			r[i] = f == FX_WARM ? cl(i * 278 / 256 + 6) : cl(s);
			g[i] = f == FX_WARM ? cl(i * 258 / 256 + 2) : cl(s);
			b[i] = f == FX_WARM ? cl(i * 216 / 256) : cl(s);
		}
		by_channel(p, r, g, b);
		break;
	case FX_VIVID: {
		guint32 *d = p->px, *end = d + (gsize)p->w * p->h;
		for (; d < end; d++) {
			int R = (*d >> 16) & 255, G = (*d >> 8) & 255, B = *d & 255, l = (R * 77 + G * 151 + B * 28) >> 8;
			*d = (guint32)cl(R + ((R - l) * 5 >> 3)) << 16 | (guint32)cl(G + ((G - l) * 5 >> 3)) << 8 |
			     cl(B + ((B - l) * 5 >> 3));
		}
		break;
	}
	case FX_TWIN:           /* the left half, and its reflection */
		for (int y = 0; y < p->h; y++) {
			guint32 *d = p->px + (gsize)y * p->w;
			for (int x = 0; x < p->w / 2; x++)
				d[p->w - 1 - x] = d[x];
		}
		break;
	case FX_BLOCKS: {
		int n = MAX(2, MAX(p->w, p->h) / 48);
		for (int y = 0; y < p->h; y += n) {
			int bh = MIN(n, p->h - y);
			guint32 *row = p->px + (gsize)y * p->w;
			const guint32 *mid = p->px + (gsize)(y + bh / 2) * p->w;
			for (int x = 0; x < p->w; x += n) {
				int bw = MIN(n, p->w - x);
				guint32 v = mid[x + bw / 2];
				for (int i = 0; i < bw; i++)
					row[x + i] = v;
			}
			for (int j = 1; j < bh; j++)
				memcpy(row + (gsize)j * p->w, row, (gsize)p->w * 4);
		}
		break;
	}
	default: break;
	}
}

void pic_mirror(Pic *p)
{
	for (int y = 0; y < p->h; y++) {
		guint32 *a = p->px + (gsize)y * p->w, *b = a + p->w - 1;
		while (a < b) {
			guint32 v = *a;
			*a++ = *b;
			*b-- = v;
		}
	}
}

/* Between two pixels, f of 256: red and blue at once, then green. */
static inline guint32 mix(guint32 a, guint32 b, guint32 f)
{
	guint32 rb = a & 0xff00ff, g = a & 0xff00;
	rb += (((b & 0xff00ff) - rb) * f) >> 8;
	g += (((b & 0xff00) - g) * f) >> 8;
	return (rb & 0xff00ff) | (g & 0xff00);
}

void pic_scale(const Pic *p, Pic *out, int ox, int oy, int w, int h)
{
	if (!p->px || !out->px || w <= 0 || h <= 0 || ox < 0 || oy < 0 || ox + w > out->w || oy + h > out->h)
		return;
	if (w == p->w && h == p->h) {
		for (int y = 0; y < h; y++)
			memcpy(out->px + (gsize)(oy + y) * out->w + ox, p->px + (gsize)y * p->w, (gsize)w * 4);
		return;
	}
	/* Much smaller (the effects' tiles): the nearest pixel does. */
	gboolean rough = w * 2 <= p->w;
	guint32 sx = (guint32)(((guint64)p->w << 16) / w), sy = (guint32)(((guint64)p->h << 16) / h);
	for (int y = 0; y < h; y++) {
		gint64 fy = (gint64)y * sy + sy / 2 - 32768;
		fy = CLAMP(fy, 0, ((gint64)(p->h - 1) << 16));
		int y0 = (int)(fy >> 16), y1 = MIN(y0 + 1, p->h - 1);
		guint32 vf = (guint32)(fy & 0xffff) >> 8;
		const guint32 *a = p->px + (gsize)y0 * p->w, *b = p->px + (gsize)y1 * p->w;
		guint32 *d = out->px + (gsize)(oy + y) * out->w + ox;
		gint64 fx = (gint64)(sx / 2) - 32768, last = (gint64)(p->w - 1) << 16;
		for (int x = 0; x < w; x++, fx += sx) {
			gint64 c = CLAMP(fx, 0, last);
			int x0 = (int)(c >> 16);
			if (rough) {
				d[x] = a[x0];
				continue;
			}
			int x1 = MIN(x0 + 1, p->w - 1);
			guint32 f = (guint32)(c & 0xffff) >> 8;
			guint32 t = mix(a[x0], a[x1], f);
			d[x] = vf ? mix(t, mix(b[x0], b[x1], f), vf) : t;
		}
	}
}
