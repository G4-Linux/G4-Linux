/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A camera's bytes to pixels. Cameras send bytes in an order of their own, so everything is
 * read a byte at a time: the same on any processor. The sums are looked up in tables, as a
 * G4 multiplies slower than it reads. */
#include "camera.h"

#include <setjmp.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <jpeglib.h>

#if G_BYTE_ORDER == G_BIG_ENDIAN
#define JCS_NATIVE JCS_EXT_XRGB
#else
#define JCS_NATIVE JCS_EXT_BGRX
#endif

gboolean pic_size(Pic *p, int w, int h)
{
	if (w <= 0 || h <= 0 || w > MAX_SIDE || h > MAX_SIDE)
		return FALSE;
	gsize n = (gsize)w * h;
	if (n > p->room) {
		guint32 *px = g_try_malloc(n * 4);
		if (!px)
			return FALSE;
		g_free(p->px);
		p->px = px;
		p->room = n;
	}
	p->w = w;
	p->h = h;
	return TRUE;
}

void pic_copy(Pic *to, const Pic *from)
{
	if (pic_size(to, from->w, from->h))
		memcpy(to->px, from->px, (gsize)from->w * from->h * 4);
}

void pic_free(Pic *p)
{
	g_free(p->px);
	memset(p, 0, sizeof *p);
}

/* ---- YUV (BT.601, 16 to 235, as USB cameras are meant to send) ---- */

static int ty[256], trv[256], tgu[256], tgv[256], tbu[256];
static guint8 clamp_[1024];
#define CL(v) clamp_[((v) >> 10) + 384]

static void tables(void)
{
	static gsize once;
	if (!g_once_init_enter(&once))
		return;
	for (int i = 0; i < 256; i++) {
		ty[i] = (int)(1.164383 * 1024 * (i - 16)) + 512;
		trv[i] = (int)(1.596027 * 1024 * (i - 128));
		tgu[i] = (int)(-0.391762 * 1024 * (i - 128));
		tgv[i] = (int)(-0.812968 * 1024 * (i - 128));
		tbu[i] = (int)(2.017232 * 1024 * (i - 128));
	}
	for (int i = 0; i < 1024; i++)
		clamp_[i] = (guint8)CLAMP(i - 384, 0, 255);
	g_once_init_leave(&once, 1);
}

static inline guint32 yuv(int y, int rv, int guv, int bu)
{
	int l = ty[y];
	return (guint32)CL(l + rv) << 16 | (guint32)CL(l + guv) << 8 | CL(l + bu);
}

/* Two pixels in four bytes; at: where Y0, U, Y1 and V are. */
static void packed422(const guint8 *s, int stride, int y0, int u, int y1, int v, Pic *o)
{
	for (int y = 0; y < o->h; y++, s += stride) {
		guint32 *d = o->px + (gsize)y * o->w;
		const guint8 *p = s;
		int x = 0;
		for (; x + 1 < o->w; x += 2, p += 4) {
			int rv = trv[p[v]], g = tgu[p[u]] + tgv[p[v]], bu = tbu[p[u]];
			d[x] = yuv(p[y0], rv, g, bu);
			d[x + 1] = yuv(p[y1], rv, g, bu);
		}
		if (x < o->w)
			d[x] = x ? d[x - 1] : 0;
	}
}

/* A plane of Y, then the colours at half the size each way (step 2: U and V side by side). */
static void planar420(const guint8 *s, int stride, const guint8 *up, const guint8 *vp, int cstride, int step, Pic *o)
{
	for (int y = 0; y < o->h; y++, s += stride) {
		guint32 *d = o->px + (gsize)y * o->w;
		const guint8 *u = up + (gsize)(y / 2) * cstride, *v = vp + (gsize)(y / 2) * cstride;
		int rv = 0, g = 0, bu = 0;
		for (int x = 0; x < o->w; x++) {
			if (!(x & 1)) {
				int a = u[x / 2 * step], b = v[x / 2 * step];
				rv = trv[b];
				g = tgu[a] + tgv[b];
				bu = tbu[a];
			}
			d[x] = yuv(s[x], rv, g, bu);
		}
	}
}

/* FireWire cameras' 4:1:1: U Y0 Y1 V Y2 Y3 for four pixels. */
static void yuv411(const guint8 *s, int stride, Pic *o)
{
	for (int y = 0; y < o->h; y++, s += stride) {
		guint32 *d = o->px + (gsize)y * o->w;
		const guint8 *p = s;
		int x = 0;
		for (; x + 3 < o->w; x += 4, p += 6) {
			int rv = trv[p[3]], g = tgu[p[0]] + tgv[p[3]], bu = tbu[p[0]];
			d[x] = yuv(p[1], rv, g, bu);
			d[x + 1] = yuv(p[2], rv, g, bu);
			d[x + 2] = yuv(p[4], rv, g, bu);
			d[x + 3] = yuv(p[5], rv, g, bu);
		}
		for (; x < o->w; x++)
			d[x] = x ? d[x - 1] : 0;
	}
}

/* A sensor's own picture: each pixel one colour. The two by two at each place has all three.
 * rx, ry: where red is in the pattern. */
static void bayer(const guint8 *s, int stride, int rx, int ry, Pic *o)
{
	for (int y = 0; y < o->h; y++) {
		guint32 *d = o->px + (gsize)y * o->w;
		int yy = MIN(y, o->h - 2);
		const guint8 *a = s + (gsize)yy * stride, *b = a + stride;
		const guint8 *red = (yy & 1) == ry ? a : b, *blue = red == a ? b : a;
		for (int x = 0; x < o->w; x++) {
			int xx = MIN(x, o->w - 2);
			int r = xx + ((xx & 1) != rx), q = xx + ((xx & 1) == rx);
			d[x] = (guint32)red[r] << 16 | (guint32)((red[q] + blue[r]) >> 1) << 8 | blue[q];
		}
	}
}

int pix_stride(Pix f, int w)
{
	switch (f) {
	case PIX_YUYV: case PIX_YVYU: case PIX_UYVY: return (w + 1) / 2 * 4;
	case PIX_YUV411: return (w + 3) / 4 * 6;
	case PIX_RGB24: case PIX_BGR24: return w * 3;
	case PIX_NONE: case PIX_JPEG: return 0;
	default: return w;
	}
}

gsize pix_bytes(Pix f, int stride, int w, int h)
{
	(void)w;
	gsize n = (gsize)stride * h;
	switch (f) {
	case PIX_NONE: case PIX_JPEG: return 0;
	case PIX_YUV420: case PIX_YVU420: return n + 2 * (gsize)((stride + 1) / 2) * ((h + 1) / 2);
	case PIX_NV12: return n + (gsize)((stride + 1) / 2 * 2) * ((h + 1) / 2);
	default: return n;
	}
}

/* ---- JPEG ---- */

typedef struct {
	struct jpeg_error_mgr m;
	struct jpeg_progress_mgr p;
	jmp_buf out;
} Err;

static void on_error(j_common_ptr c) { longjmp(((Err *)c->err)->out, 1); }
static void on_message(j_common_ptr c, int level) { (void)c; (void)level; }
/* (a picture in passes has about ten: one with thousands would keep us busy for an hour) */
static void on_pass(j_common_ptr c)
{
	if (((j_decompress_ptr)c)->input_scan_number > 100)
		on_error(c);
}

static gboolean from_jpeg(const guint8 *data, gsize len, Pic *o)
{
	struct jpeg_decompress_struct c;
	Err e;
	c.err = jpeg_std_error(&e.m);
	e.m.error_exit = on_error;
	e.m.emit_message = on_message;
	if (setjmp(e.out)) {
		jpeg_destroy_decompress(&c);
		return FALSE;
	}
	jpeg_create_decompress(&c);
	c.mem->max_memory_to_use = 48 << 20;    /* (more than any camera's picture needs) */
	e.p.progress_monitor = on_pass;
	c.progress = &e.p;
	jpeg_mem_src(&c, data, len);
	jpeg_read_header(&c, TRUE);
	c.out_color_space = JCS_NATIVE;
	c.dct_method = JDCT_IFAST;
	c.do_fancy_upsampling = FALSE;
	if (!pic_size(o, (int)MIN(c.image_width, 1u << 20), (int)MIN(c.image_height, 1u << 20)))
		longjmp(e.out, 1);
	jpeg_start_decompress(&c);
	while (c.output_scanline < c.output_height) {
		JSAMPROW row = (JSAMPROW)(o->px + (gsize)c.output_scanline * o->w);
		jpeg_read_scanlines(&c, &row, 1);
	}
	jpeg_finish_decompress(&c);
	jpeg_destroy_decompress(&c);
	return TRUE;
}

/* (Into a stream of our own: when jpeg_mem_dest() has had to make its room larger, an error leaves its
 * caller with a pointer to the old one, which it has freed itself.) */
guint8 *pic_to_jpeg(const Pic *p, int quality, gsize *len)
{
	struct jpeg_compress_struct c;
	Err e;
	char *out = NULL;
	size_t n = 0;
	FILE *volatile to = open_memstream(&out, &n);
	*len = 0;
	if (!to)
		return NULL;
	c.err = jpeg_std_error(&e.m);
	e.m.error_exit = on_error;
	e.m.emit_message = on_message;
	if (setjmp(e.out)) {
		jpeg_destroy_compress(&c);
		fclose(to);
		free(out);
		return NULL;
	}
	jpeg_create_compress(&c);
	jpeg_stdio_dest(&c, to);
	c.image_width = p->w;
	c.image_height = p->h;
	c.input_components = 4;
	c.in_color_space = JCS_NATIVE;
	jpeg_set_defaults(&c);
	jpeg_set_quality(&c, quality, TRUE);
	if (quality < 90)
		c.dct_method = JDCT_IFAST;
	jpeg_start_compress(&c, TRUE);
	while (c.next_scanline < c.image_height) {
		JSAMPROW row = (JSAMPROW)(p->px + (gsize)c.next_scanline * p->w);
		jpeg_write_scanlines(&c, &row, 1);
	}
	jpeg_finish_compress(&c);
	jpeg_destroy_compress(&c);
	fclose(to);
	*len = out ? n : 0;
	return (guint8 *)out;
}

/* Walks a JPEG's parts up to the picture itself. Returns where the picture's part (SOS)
 * starts, 0 if it isn't a whole JPEG; *dht: the tables' parts, in order (to may be NULL). */
static gsize jpeg_parts(const guint8 *d, gsize n, gboolean *has, GByteArray *to)
{
	if (n < 4 || d[0] != 0xff || d[1] != 0xd8)
		return 0;
	gsize i = 2;
	while (i + 4 <= n) {
		if (d[i] != 0xff)
			return 0;
		if (d[i + 1] == 0xff) {
			i++;
			continue;
		}
		if (d[i + 1] == 0xda)
			return i;
		gsize len = 2 + ((gsize)d[i + 2] << 8 | d[i + 3]);
		if (len < 4 || i + len > n)
			return 0;
		if (d[i + 1] == 0xc4) {
			*has = TRUE;
			if (to)
				g_byte_array_append(to, d + i, (guint)len);
		}
		i += len;
	}
	return 0;
}

GBytes *jpeg_with_tables(const guint8 *d, gsize n)
{
	/* (the standard's tables, taken from a picture the JPEG library makes with them) */
	static GByteArray *std;
	static gsize once;
	if (g_once_init_enter(&once)) {
		std = g_byte_array_new();
		guint32 px[64] = {0};
		Pic p = {8, 8, px, 64};
		gsize len;
		gboolean has = FALSE;
		guint8 *j = pic_to_jpeg(&p, 75, &len);
		if (j)
			jpeg_parts(j, len, &has, std);
		free(j);
		g_once_init_leave(&once, 1);
	}
	gboolean has = FALSE;
	gsize at = jpeg_parts(d, n, &has, NULL);
	if (!at)
		return NULL;
	if (has || !std->len)
		return g_bytes_new(d, n);
	guint8 *o = g_try_malloc(n + std->len);
	if (!o)
		return NULL;
	memcpy(o, d, at);
	memcpy(o + at, std->data, std->len);
	memcpy(o + at + std->len, d + at, n - at);
	return g_bytes_new_take(o, n + std->len);
}

gboolean pix_to_pic(Pix f, const guint8 *s, gsize len, int w, int h, int stride, Pic *o)
{
	if (f == PIX_JPEG)
		return from_jpeg(s, len, o);
	if (f == PIX_NONE || w < 2 || h < 2 || stride < pix_stride(f, w) || len < pix_bytes(f, stride, w, h) ||
	    !pic_size(o, w, h))
		return FALSE;
	tables();
	int cs = (stride + 1) / 2;
	const guint8 *c = s + (gsize)stride * h;
	switch (f) {
	case PIX_YUYV: packed422(s, stride, 0, 1, 2, 3, o); break;
	case PIX_YVYU: packed422(s, stride, 0, 3, 2, 1, o); break;
	case PIX_UYVY: packed422(s, stride, 1, 0, 3, 2, o); break;
	case PIX_YUV420: planar420(s, stride, c, c + (gsize)cs * ((h + 1) / 2), cs, 1, o); break;
	case PIX_YVU420: planar420(s, stride, c + (gsize)cs * ((h + 1) / 2), c, cs, 1, o); break;
	case PIX_NV12: planar420(s, stride, c, c + 1, cs * 2, 2, o); break;
	case PIX_YUV411: yuv411(s, stride, o); break;
	case PIX_BGGR: bayer(s, stride, 1, 1, o); break;
	case PIX_GBRG: bayer(s, stride, 0, 1, o); break;
	case PIX_GRBG: bayer(s, stride, 1, 0, o); break;
	case PIX_RGGB: bayer(s, stride, 0, 0, o); break;
	case PIX_GREY:
		for (int y = 0; y < h; y++)
			for (int x = 0; x < w; x++)
				o->px[(gsize)y * w + x] = s[(gsize)y * stride + x] * 0x010101u;
		break;
	case PIX_RGB24: case PIX_BGR24: {
		int r = f == PIX_RGB24 ? 0 : 2;
		for (int y = 0; y < h; y++) {
			const guint8 *p = s + (gsize)y * stride;
			for (int x = 0; x < w; x++, p += 3)
				o->px[(gsize)y * w + x] = (guint32)p[r] << 16 | (guint32)p[1] << 8 | p[2 - r];
		}
		break;
	}
	default: return FALSE;
	}
	return TRUE;
}
