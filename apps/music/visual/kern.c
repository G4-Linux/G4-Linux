/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * The loops that touch every pixel, and the FFT. Each is here twice: in plain C, and for
 * AltiVec. The pictures' loops give the same pixels, bit for bit, in both (the plain ones do
 * the sums the way the vector unit does); the FFT agrees to rounding. The test
 * (test/kerntest.c) holds them to that.
 *
 * Pixels are 32-bit words, 0x00RRGGBB in the processor's own order: nothing here cares
 * which way round the bytes are, except the AltiVec half, which only runs big-endian.
 */
#include "vis.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#if defined(__ALTIVEC__) && defined(__BIG_ENDIAN__)
#include <altivec.h>
#undef bool
#define bool _Bool
#undef vector
#undef pixel
#define VEC __vector
#define HAVE_VMX 1
#endif

#define HALF (FFT_N / 2)

/* Twiddles for each radix-4 pass: w, w^2, w^3. */
static struct {
	float re[3][HALF / 4 + 4], im[3][HALF / 4 + 4];
} __attribute__((aligned(16))) tw;
/* Bilinear weights, by sixteenths of a pixel: four bytes (they add up to 128), four times over. */
static uint8_t weights[256][16] __attribute__((aligned(16)));

void *kern_alloc(size_t bytes)
{
	void *p = NULL;
	if (posix_memalign(&p, 64, (bytes + 63) & ~(size_t)63))
		return NULL;
	memset(p, 0, bytes);
	return p;
}

/* ---- The FFT: Stockham's, radix 4, four passes and one of radix 2 (4^4 * 2 = 512) ---- */

static void fft_plain(float *re, float *im)
{
	static _Thread_local float br[HALF] __attribute__((aligned(16))), bi[HALF] __attribute__((aligned(16)));
	float *xr = re, *xi = im, *yr = br, *yi = bi;
	int n = HALF, s = 1;
	for (; n >= 4; n /= 4, s *= 4) {
		int m = n / 4;
		for (int p = 0; p < m; p++) {
			int k = p * s;
			float w1r = tw.re[0][k], w1i = tw.im[0][k], w2r = tw.re[1][k], w2i = tw.im[1][k];
			float w3r = tw.re[2][k], w3i = tw.im[2][k];
			for (int q = 0; q < s; q++) {
				const int a = q + s * p, d = s * m;
				float ar = xr[a], ai = xi[a], b_r = xr[a + d], b_i = xi[a + d];
				float cr = xr[a + 2 * d], ci = xi[a + 2 * d], dr = xr[a + 3 * d], di = xi[a + 3 * d];
				float pr = ar + cr, pi = ai + ci, mr = ar - cr, mi = ai - ci;
				float qr = b_r + dr, qi = b_i + di;
				float jr = b_i - di, ji = dr - b_r;             /* -i (b - d) */
				int o = q + s * 4 * p;
				yr[o] = pr + qr;
				yi[o] = pi + qi;
				float r = mr + jr, i = mi + ji;
				yr[o + s] = r * w1r - i * w1i;
				yi[o + s] = r * w1i + i * w1r;
				r = pr - qr, i = pi - qi;
				yr[o + 2 * s] = r * w2r - i * w2i;
				yi[o + 2 * s] = r * w2i + i * w2r;
				r = mr - jr, i = mi - ji;
				yr[o + 3 * s] = r * w3r - i * w3i;
				yi[o + 3 * s] = r * w3i + i * w3r;
			}
		}
		float *t = xr; xr = yr; yr = t;
		t = xi; xi = yi; yi = t;
	}
	/* (four passes: back in re, im) */
	for (int q = 0; q < HALF / 2; q++) {
		float ar = xr[q], ai = xi[q], b_r = xr[q + HALF / 2], b_i = xi[q + HALF / 2];
		xr[q] = ar + b_r;
		xi[q] = ai + b_i;
		xr[q + HALF / 2] = ar - b_r;
		xi[q + HALF / 2] = ai - b_i;
	}
}

/* ---- Pictures, plainly ---- */

static inline int clamp8(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

/* Four neighbours weighted (x128), the way vec_msum does it. */
static inline uint32_t mix4(const uint32_t *p, int stride, const uint8_t *w, int shift)
{
	return ((p[0] >> shift) & 255) * w[0] + ((p[1] >> shift) & 255) * w[1] + ((p[stride] >> shift) & 255) * w[2] +
	       ((p[stride + 1] >> shift) & 255) * w[3];
}

static void warp_plain(uint32_t *dst, const uint32_t *src, int w, int h, const int32_t *map, const int16_t gain[3], int fade)
{
	int mw = w / WARP_CELL + 1;
	for (int y = 0; y < h; y++) {
		const int32_t *a = map + (y / WARP_CELL) * mw * 2, *b = a + mw * 2;
		int f = y % WARP_CELL;
		for (int c = 0; c < w / WARP_CELL; c++) {
			int32_t u0 = a[c * 2] + ((b[c * 2] - a[c * 2]) / WARP_CELL) * f;
			int32_t v0 = a[c * 2 + 1] + ((b[c * 2 + 1] - a[c * 2 + 1]) / WARP_CELL) * f;
			int32_t u1 = a[c * 2 + 2] + ((b[c * 2 + 2] - a[c * 2 + 2]) / WARP_CELL) * f;
			int32_t v1 = a[c * 2 + 3] + ((b[c * 2 + 3] - a[c * 2 + 3]) / WARP_CELL) * f;
			int32_t du = (u1 - u0) / WARP_CELL, dv = (v1 - v0) / WARP_CELL;
			for (int x = 0; x < WARP_CELL; x++, u0 += du, v0 += dv) {
				const uint32_t *p = src + (v0 >> 16) * w + (u0 >> 16);
				const uint8_t *wt = weights[((v0 >> 8) & 0xf0) | ((u0 >> 12) & 15)];
				int r = (int)((mix4(p, w, wt, 16) * gain[0]) >> 15) - fade;
				int g = (int)((mix4(p, w, wt, 8) * gain[1]) >> 15) - fade;
				int l = (int)((mix4(p, w, wt, 0) * gain[2]) >> 15) - fade;
				*dst++ = (uint32_t)clamp8(r >> 7) << 16 | (uint32_t)clamp8(g >> 7) << 8 | (uint32_t)clamp8(l >> 7);
			}
		}
	}
}

/* The rows of phase and light for line y, from the points eight apart. */
static inline void ramp_plain(uint16_t *out, const uint16_t *a, const uint16_t *b, int f, int cells)
{
	for (int c = 0; c < cells; c++) {
		int16_t d0 = (int16_t)(b[c] - a[c]), d1 = (int16_t)(b[c + 1] - a[c + 1]);
		uint16_t p0 = (uint16_t)(a[c] + (d0 >> 3) * f), p1 = (uint16_t)(a[c + 1] + (d1 >> 3) * f);
		int16_t d = (int16_t)((int16_t)(p1 - p0) >> 3);
		for (int x = 0; x < 8; x++)
			*out++ = (uint16_t)(p0 + d * x);
	}
}

static void shade_plain(uint32_t *dst, int stride, int w, int h, const uint16_t *phase, const int16_t *light, const uint32_t *pal, bool add)
{
	uint16_t ph[1024 + 8], li[1024 + 8];
	int cells = w / SHADE_CELL, mw = cells + 1;
	for (int y = 0; y < h; y++, dst += stride) {
		int r = y / SHADE_CELL, f = y % SHADE_CELL;
		ramp_plain(ph, phase + r * mw, phase + (r + 1) * mw, f, cells);
		ramp_plain(li, (const uint16_t *)light + r * mw, (const uint16_t *)light + (r + 1) * mw, f, cells);
		for (int x = 0; x < w; x++) {
			uint32_t c = pal[ph[x] >> (16 - PAL_BITS)];
			int l = (int16_t)li[x], out[3];
			for (int i = 0; i < 3; i++)
				out[i] = (int)(((c >> (16 - 8 * i)) & 255) << 7) * l >> 15 >> 7;
			if (add)
				for (int i = 0; i < 3; i++)
					out[i] += (dst[x] >> (16 - 8 * i)) & 255;
			dst[x] = (uint32_t)clamp8(out[0]) << 16 | (uint32_t)clamp8(out[1]) << 8 | (uint32_t)clamp8(out[2]);
		}
	}
}

static void kaleido_plain(uint32_t *dst, int stride, int w, int h, const int16_t *map, const int16_t m[4], const int16_t o[2], const uint32_t *tex)
{
	for (int y = 0; y < h; y++, dst += stride)
		for (int x = 0; x < w; x++, map += 2) {
			int u = ((map[0] * m[0] + map[1] * m[1]) >> 14) + o[0], v = ((map[0] * m[2] + map[1] * m[3]) >> 14) + o[1];
			const uint32_t *p = tex + ((v >> 6) & (KAL - 1)) * KAL_STRIDE + ((u >> 6) & (KAL - 1));
			const uint8_t *wt = weights[((v & 0x3c) << 2) | ((u >> 2) & 15)];
			dst[x] = (mix4(p, KAL_STRIDE, wt, 16) >> 7) << 16 | (mix4(p, KAL_STRIDE, wt, 8) >> 7) << 8 |
				 mix4(p, KAL_STRIDE, wt, 0) >> 7;
		}
}

static void blend_plain(uint32_t *dst, const uint32_t *a, const uint32_t *b, int n, int k)
{
	for (int i = 0; i < n; i++) {
		uint32_t out = 0;
		for (int s = 0; s <= 16; s += 8)
			out |= ((((a[i] >> s) & 255) * (uint32_t)(256 - k) + ((b[i] >> s) & 255) * (uint32_t)k) >> 8) << s;
		dst[i] = out;
	}
}

static void dim_plain(uint32_t *px, const int16_t *gain, int n)
{
	for (int i = 0; i < n; i++) {
		uint32_t c = px[i], g = (uint32_t)gain[i], out = 0;
		for (int s = 0; s <= 16; s += 8)
			out |= ((((c >> s) & 255) << 7) * g >> 15 >> 7) << s;
		px[i] = out;
	}
}

static void mirror_plain(uint32_t *dst, const uint32_t *src, int n)
{
	for (int i = 0; i < n; i++)
		dst[i] = src[n - 1 - i];
}

const Kern kern_plain = {"plain C", fft_plain, warp_plain, shade_plain, kaleido_plain, blend_plain, dim_plain, mirror_plain};

/* ---- And for AltiVec ---- */
#if HAVE_VMX
typedef VEC float vf;
typedef VEC unsigned char vu8;
typedef VEC unsigned short vu16;
typedef VEC signed short vs16;
typedef VEC unsigned int vu32;

static inline vf cmul_r(vf r, vf i, vf wr, vf wi) { return vec_nmsub(i, wi, vec_madd(r, wr, (vf)vec_splat_u32(0))); }
static inline vf cmul_i(vf r, vf i, vf wr, vf wi) { return vec_madd(r, wi, vec_madd(i, wr, (vf)vec_splat_u32(0))); }

static inline void put4(float *y, vf a, vf b, vf c, vf d)
{
	vf t0 = vec_mergeh(a, c), t1 = vec_mergel(a, c), t2 = vec_mergeh(b, d), t3 = vec_mergel(b, d);
	vec_st(vec_mergeh(t0, t2), 0, y);
	vec_st(vec_mergel(t0, t2), 16, y);
	vec_st(vec_mergeh(t1, t3), 32, y);
	vec_st(vec_mergel(t1, t3), 48, y);
}

static void fft_vmx(float *re, float *im)
{
	static _Thread_local float br[HALF] __attribute__((aligned(16))), bi[HALF] __attribute__((aligned(16)));
	float *xr = re, *xi = im, *yr = br, *yi = bi;
#define BUTTERFLY(a, d) \
	vf ar = vec_ld(0, xr + (a)), ai = vec_ld(0, xi + (a)), b_r = vec_ld(0, xr + (a) + (d)), b_i = vec_ld(0, xi + (a) + (d)); \
	vf cr = vec_ld(0, xr + (a) + 2 * (d)), ci = vec_ld(0, xi + (a) + 2 * (d)); \
	vf dr = vec_ld(0, xr + (a) + 3 * (d)), di = vec_ld(0, xi + (a) + 3 * (d)); \
	vf pr = vec_add(ar, cr), pi = vec_add(ai, ci), mr = vec_sub(ar, cr), mi = vec_sub(ai, ci); \
	vf qr = vec_add(b_r, dr), qi = vec_add(b_i, di), jr = vec_sub(b_i, di), ji = vec_sub(dr, b_r); \
	vf r1 = vec_add(mr, jr), i1 = vec_add(mi, ji), r2 = vec_sub(pr, qr), i2 = vec_sub(pi, qi); \
	vf r3 = vec_sub(mr, jr), i3 = vec_sub(mi, ji)
	/* The first pass: four butterflies side by side, each with twiddles of its own */
	for (int p = 0; p < HALF / 4; p += 4) {
		BUTTERFLY(p, HALF / 4);
		vf w1r = vec_ld(0, tw.re[0] + p), w1i = vec_ld(0, tw.im[0] + p);
		vf w2r = vec_ld(0, tw.re[1] + p), w2i = vec_ld(0, tw.im[1] + p);
		vf w3r = vec_ld(0, tw.re[2] + p), w3i = vec_ld(0, tw.im[2] + p);
		put4(yr + p * 4, vec_add(pr, qr), cmul_r(r1, i1, w1r, w1i), cmul_r(r2, i2, w2r, w2i), cmul_r(r3, i3, w3r, w3i));
		put4(yi + p * 4, vec_add(pi, qi), cmul_i(r1, i1, w1r, w1i), cmul_i(r2, i2, w2r, w2i), cmul_i(r3, i3, w3r, w3i));
	}
	float *t = xr; xr = yr; yr = t;
	t = xi; xi = yi; yi = t;
	/* The others: four with the same twiddles */
	for (int n = HALF / 4, s = 4; n >= 4; n /= 4, s *= 4) {
		int m = n / 4;
		for (int p = 0; p < m; p++) {
			int k = p * s;
			VEC float wv[2] = {{tw.re[0][k], tw.im[0][k], tw.re[1][k], tw.im[1][k]}, {tw.re[2][k], tw.im[2][k], 0, 0}};
			vf w1r = vec_splat(wv[0], 0), w1i = vec_splat(wv[0], 1), w2r = vec_splat(wv[0], 2), w2i = vec_splat(wv[0], 3);
			vf w3r = vec_splat(wv[1], 0), w3i = vec_splat(wv[1], 1);
			for (int q = 0; q < s; q += 4) {
				BUTTERFLY(q + s * p, s * m);
				float *or = yr + q + s * 4 * p, *oi = yi + q + s * 4 * p;
				vec_st(vec_add(pr, qr), 0, or);
				vec_st(vec_add(pi, qi), 0, oi);
				vec_st(cmul_r(r1, i1, w1r, w1i), 0, or + s);
				vec_st(cmul_i(r1, i1, w1r, w1i), 0, oi + s);
				vec_st(cmul_r(r2, i2, w2r, w2i), 0, or + 2 * s);
				vec_st(cmul_i(r2, i2, w2r, w2i), 0, oi + 2 * s);
				vec_st(cmul_r(r3, i3, w3r, w3i), 0, or + 3 * s);
				vec_st(cmul_i(r3, i3, w3r, w3i), 0, oi + 3 * s);
			}
		}
		t = xr; xr = yr; yr = t;
		t = xi; xi = yi; yi = t;
	}
	for (int q = 0; q < HALF / 2; q += 4) {
		vf ar = vec_ld(0, xr + q), ai = vec_ld(0, xi + q), cr = vec_ld(0, xr + q + HALF / 2), ci = vec_ld(0, xi + q + HALF / 2);
		vec_st(vec_add(ar, cr), 0, xr + q);
		vec_st(vec_add(ai, ci), 0, xi + q);
		vec_st(vec_sub(ar, cr), 0, xr + q + HALF / 2);
		vec_st(vec_sub(ai, ci), 0, xi + q + HALF / 2);
	}
}

/* Two pixels of one line and two of the next (wherever they are), weighed: a word (x128) for each of x, r, g, b. */
static inline vu32 sample(const uint32_t *p, int down, const uint8_t *wt)
{
	static const vu8 by_channel = {0, 4, 16, 20, 1, 5, 17, 21, 2, 6, 18, 22, 3, 7, 19, 23};
	const uint32_t *q = (const uint32_t *)((const char *)p + down);
	vu8 a = (vu8)vec_perm(vec_ld(0, p), vec_ld(7, p), vec_lvsl(0, p));
	vu8 b = (vu8)vec_perm(vec_ld(0, q), vec_ld(7, q), vec_lvsl(0, q));
	return vec_msum(vec_perm(a, b, by_channel), vec_ld(0, wt), vec_splat_u32(0));
}

static void warp_vmx(uint32_t *dst, const uint32_t *src, int w, int h, const int32_t *map, const int16_t gain[3], int fade)
{
	int mw = w / WARP_CELL + 1;
	const vs16 g = {0, gain[0], gain[1], gain[2], 0, gain[0], gain[1], gain[2]};
	const vs16 off = {0, (short)-fade, (short)-fade, (short)-fade, 0, (short)-fade, (short)-fade, (short)-fade};
	const vu16 seven = vec_splat_u16(7);
	for (int y = 0; y < h; y++) {
		const int32_t *a = map + (y / WARP_CELL) * mw * 2, *b = a + mw * 2;
		int f = y % WARP_CELL;
		for (int c = 0; c < w / WARP_CELL; c++) {
			int32_t u = a[c * 2] + ((b[c * 2] - a[c * 2]) / WARP_CELL) * f;
			int32_t v = a[c * 2 + 1] + ((b[c * 2 + 1] - a[c * 2 + 1]) / WARP_CELL) * f;
			int32_t u1 = a[c * 2 + 2] + ((b[c * 2 + 2] - a[c * 2 + 2]) / WARP_CELL) * f;
			int32_t v1 = a[c * 2 + 3] + ((b[c * 2 + 3] - a[c * 2 + 3]) / WARP_CELL) * f;
			int32_t du = (u1 - u) / WARP_CELL, dv = (v1 - v) / WARP_CELL;
			for (int x = 0; x < WARP_CELL; x += 4, dst += 4) {
				vu32 s[4];
#define ONE(i) \
	s[i] = sample(src + (v >> 16) * w + (u >> 16), w * 4, weights[((v >> 8) & 0xf0) | ((u >> 12) & 15)]); \
	u += du; v += dv
				ONE(0); ONE(1); ONE(2); ONE(3);
#undef ONE
				vs16 lo = (vs16)vec_pack(s[0], s[1]), hi = (vs16)vec_pack(s[2], s[3]);
				lo = vec_sra(vec_madds(lo, g, off), seven);
				hi = vec_sra(vec_madds(hi, g, off), seven);
				vec_st((vu32)vec_packsu(lo, hi), 0, dst);
			}
		}
	}
}

static inline void ramp_vmx(uint16_t *out, const uint16_t *a, const uint16_t *b, int f, int cells)
{
	static const vu16 count = {0, 1, 2, 3, 4, 5, 6, 7};
	uint16_t edge[136] __attribute__((aligned(16)));
	uint16_t step[136] __attribute__((aligned(16)));
	for (int c = 0; c <= cells; c++)
		edge[c] = (uint16_t)(a[c] + ((int16_t)(b[c] - a[c]) >> 3) * f);
	for (int c = 0; c < cells; c++)
		step[c] = (uint16_t)((int16_t)(edge[c + 1] - edge[c]) >> 3);
	for (int c = 0; c < cells; c += 8) {
		vu16 e = vec_ld(0, edge + c), s = vec_ld(0, step + c);
		uint16_t *o = out + c * 8;
#define ONE(i) vec_st(vec_mladd(count, vec_splat(s, i), vec_splat(e, i)), 16 * i, o)
		ONE(0); ONE(1); ONE(2); ONE(3); ONE(4); ONE(5); ONE(6); ONE(7);
#undef ONE
	}
}

/* px * light, four pixels: the same sums as the plain one's. */
static inline vu8 lit(vu8 c, vs16 l0, vs16 l1)
{
	const vu8 zero = vec_splat_u8(0);
	const vu16 seven = vec_splat_u16(7);
	const vs16 none = vec_splat_s16(0);
	vs16 hi = (vs16)vec_sl((vu16)vec_mergeh(zero, c), seven), lo = (vs16)vec_sl((vu16)vec_mergel(zero, c), seven);
	hi = vec_sra(vec_madds(hi, l0, none), seven);
	lo = vec_sra(vec_madds(lo, l1, none), seven);
	return vec_packsu(hi, lo);
}

static const vu8 four_a = {0, 1, 0, 1, 0, 1, 0, 1, 2, 3, 2, 3, 2, 3, 2, 3}, four_b = {4, 5, 4, 5, 4, 5, 4, 5, 6, 7, 6, 7, 6, 7, 6, 7};
static const vu8 four_c = {8, 9, 8, 9, 8, 9, 8, 9, 10, 11, 10, 11, 10, 11, 10, 11};
static const vu8 four_d = {12, 13, 12, 13, 12, 13, 12, 13, 14, 15, 14, 15, 14, 15, 14, 15};

static void shade_vmx(uint32_t *dst, int stride, int w, int h, const uint16_t *phase, const int16_t *light, const uint32_t *pal, bool add)
{
	uint16_t ph[1024 + 64] __attribute__((aligned(16))), li[1024 + 64] __attribute__((aligned(16)));
	uint32_t row[1024 + 8] __attribute__((aligned(16)));
	int cells = w / SHADE_CELL, mw = cells + 1;
	for (int y = 0; y < h; y++, dst += stride) {
		int r = y / SHADE_CELL, f = y % SHADE_CELL;
		ramp_vmx(ph, phase + r * mw, phase + (r + 1) * mw, f, cells);
		ramp_vmx(li, (const uint16_t *)light + r * mw, (const uint16_t *)light + (r + 1) * mw, f, cells);
		for (int x = 0; x < w; x += 4) {
			row[x] = pal[ph[x] >> (16 - PAL_BITS)];
			row[x + 1] = pal[ph[x + 1] >> (16 - PAL_BITS)];
			row[x + 2] = pal[ph[x + 2] >> (16 - PAL_BITS)];
			row[x + 3] = pal[ph[x + 3] >> (16 - PAL_BITS)];
		}
		for (int x = 0; x < w; x += 8) {
			vs16 l = (vs16)vec_ld(0, li + x);
			vu8 a = lit((vu8)vec_ld(0, row + x), vec_perm(l, l, four_a), vec_perm(l, l, four_b));
			vu8 b = lit((vu8)vec_ld(16, row + x), vec_perm(l, l, four_c), vec_perm(l, l, four_d));
			if (add) {
				a = vec_adds(a, (vu8)vec_ld(0, dst + x));
				b = vec_adds(b, (vu8)vec_ld(16, dst + x));
			}
			vec_st((vu32)a, 0, dst + x);
			vec_st((vu32)b, 16, dst + x);
		}
	}
}

static void kaleido_vmx(uint32_t *dst, int stride, int w, int h, const int16_t *map, const int16_t m[4], const int16_t o[2], const uint32_t *tex)
{
	const vu32 seven = vec_splat_u32(7);
	for (int y = 0; y < h; y++, dst += stride)
		for (int x = 0; x < w; x += 4, map += 8) {
			vu32 s[4];
#define ONE(i) do { \
	int fu = map[2 * i], fv = map[2 * i + 1]; \
	int u = ((fu * m[0] + fv * m[1]) >> 14) + o[0], v = ((fu * m[2] + fv * m[3]) >> 14) + o[1]; \
	s[i] = vec_sr(sample(tex + ((v >> 6) & (KAL - 1)) * KAL_STRIDE + ((u >> 6) & (KAL - 1)), KAL_STRIDE * 4, \
			     weights[((v & 0x3c) << 2) | ((u >> 2) & 15)]), seven); } while (0)
			ONE(0); ONE(1); ONE(2); ONE(3);
#undef ONE
			vec_st((vu32)vec_pack(vec_pack(s[0], s[1]), vec_pack(s[2], s[3])), 0, dst + x);
		}
}

static void blend_vmx(uint32_t *dst, const uint32_t *a, const uint32_t *b, int n, int k)
{
	const vu8 zero = vec_splat_u8(0);
	const vu16 eight = vec_splat_u16(8);
	VEC unsigned short kk = {(unsigned short)k, (unsigned short)(256 - k), 0, 0, 0, 0, 0, 0};
	vu16 kb = vec_splat(kk, 0), ka = vec_splat(kk, 1);
	for (int i = 0; i < n; i += 4) {
		vu8 pa = (vu8)vec_ld(0, a + i), pb = (vu8)vec_ld(0, b + i);
		vu16 hi = vec_mladd((vu16)vec_mergeh(zero, pa), ka, vec_mladd((vu16)vec_mergeh(zero, pb), kb, vec_splat_u16(0)));
		vu16 lo = vec_mladd((vu16)vec_mergel(zero, pa), ka, vec_mladd((vu16)vec_mergel(zero, pb), kb, vec_splat_u16(0)));
		vec_st((vu32)vec_pack(vec_sr(hi, eight), vec_sr(lo, eight)), 0, dst + i);
	}
}

static void dim_vmx(uint32_t *px, const int16_t *gain, int n)
{
	for (int i = 0; i < n; i += 8) {
		vs16 l = vec_ld(0, gain + i);
		vec_st((vu32)lit((vu8)vec_ld(0, px + i), vec_perm(l, l, four_a), vec_perm(l, l, four_b)), 0, px + i);
		vec_st((vu32)lit((vu8)vec_ld(16, px + i), vec_perm(l, l, four_c), vec_perm(l, l, four_d)), 16, px + i);
	}
}

static void mirror_vmx(uint32_t *dst, const uint32_t *src, int n)
{
	static const vu8 turn = {12, 13, 14, 15, 8, 9, 10, 11, 4, 5, 6, 7, 0, 1, 2, 3};
	for (int i = 0; i < n; i += 4) {
		vu32 v = vec_ld(0, src + n - 4 - i);
		vec_st(vec_perm(v, v, turn), 0, dst + i);
	}
}

static const Kern kern_vmx = {"AltiVec", fft_vmx, warp_vmx, shade_vmx, kaleido_vmx, blend_vmx, dim_vmx, mirror_vmx};
const Kern *kern_altivec = &kern_vmx;
#else
const Kern *kern_altivec = NULL;
#endif

const Kern *K = &kern_plain;

void kern_init(void)
{
	static bool done;
	if (done)
		return;
	done = true;
	for (int i = 0; i < 3; i++)
		for (int k = 0; k < HALF / 4; k++) {
			double a = -2 * M_PI * (i + 1) * k / HALF;
			tw.re[i][k] = (float)cos(a);
			tw.im[i][k] = (float)sin(a);
		}
	for (int v = 0; v < 16; v++)
		for (int u = 0; u < 16; u++) {
			int w11 = (u * v + 1) / 2, w01 = u * 8 - w11, w10 = v * 8 - w11, w00 = 128 - w11 - w01 - w10;
			for (int c = 0; c < 4; c++) {
				uint8_t *w = weights[v * 16 + u] + c * 4;
				w[0] = (uint8_t)w00;
				w[1] = (uint8_t)w01;
				w[2] = (uint8_t)w10;
				w[3] = (uint8_t)w11;
			}
		}
	const char *plain = getenv("G4_MUSIC_PLAIN");
	K = kern_altivec && !(plain && *plain == '1') ? kern_altivec : &kern_plain;
}
