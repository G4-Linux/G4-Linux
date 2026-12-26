/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * The blur of frosted glass (glass.h): three times the mean of the 2r + 1 pixels about
 * each pixel, across and then down.
 *
 * A pass reaches r pixels further, so a rectangle needs what lies 3r about it, and no
 * more: the part that's worked out shrinks by r on each side a pass, and after the third
 * it's the rectangle. Down goes along with across, over a ring of the last 2r + 1 rows,
 * so each pass goes through the picture in memory once, and two rows are done at a time.
 *
 * With AltiVec where the compiler has it; the plain C beside it gives the same pixels. The
 * byte of a pixel that isn't a colour may hold anything on the way, and is 0 in the end.
 */
#ifndef G4_FROST_H
#define G4_FROST_H
#include <glib.h>
#include <string.h>
#if defined __ALTIVEC__ && G_BYTE_ORDER == G_BIG_ENDIAN
#include <altivec.h>
#define FROST_VEC 1
#endif

#define FROST_MOST 63     /* the widest r: the division below is exact up to there (n <= 128) */
#define FROST_ROOM 8      /* pixels before a row's first, and at least as many after its last */
#define FROST_AHEAD 32    /* pixels: the picture is larger than the cache, so its rows are asked for ahead */

typedef struct {
	int r;
	guint mul, shift;     /* sum / (2r + 1) is sum * mul >> 16 >> shift */
} FrostBox;

static FrostBox frost_box(int r)
{
	FrostBox b = {r, 0, 0};
	guint n = 2 * r + 1;
	while (2u << b.shift <= n)
		b.shift++;
	b.mul = (65536u << b.shift) / n + 1;
	return b;
}

#ifdef FROST_VEC
typedef __vector unsigned char FrostBytes;
typedef __vector unsigned short FrostSums;
typedef __vector unsigned int FrostPixels;

static inline FrostSums frost_mean(FrostSums s, FrostSums mul, FrostSums shift)
{
	const FrostBytes upper = {0, 1, 16, 17, 4, 5, 20, 21, 8, 9, 24, 25, 12, 13, 28, 29};
	return vec_sr((FrostSums)vec_perm((FrostBytes)vec_mule(s, mul), (FrostBytes)vec_mulo(s, mul), upper), shift);
}
#define FROST_ALL(v) ((FrostSums){v, v, v, v, v, v, v, v})
#endif

/* Across rows a and b, into ta and tb: the pixels from..to, FROM a multiple of 4 (and up to 3 more). */
static void frost_across(const guint32 *a, const guint32 *b, guint32 *ta, guint32 *tb, int from, int to, const FrostBox *x)
{
	guint16 s[8] __attribute__((aligned(16))) = {0};
	for (int i = from - x->r; i <= from + x->r; i++) {
		guint32 c = a[i], d = b[i];
		s[1] += c >> 16 & 255; s[2] += c >> 8 & 255; s[3] += c & 255;
		s[5] += d >> 16 & 255; s[6] += d >> 8 & 255; s[7] += d & 255;
	}
#ifdef FROST_VEC
	const FrostBytes none = vec_splat_u8(0);
	const FrostBytes first = {0, 1, 2, 3, 8, 9, 10, 11, 16, 17, 18, 19, 24, 25, 26, 27}, second = vec_add(first, vec_splat_u8(4));
	const FrostSums mul = FROST_ALL(x->mul), shift = FROST_ALL(x->shift);
	const guint32 *oa = a + from - x->r, *ob = b + from - x->r, *ia = a + from + x->r + 1, *ib = b + from + x->r + 1;
	const FrostBytes out = vec_lvsl(0, oa), in = vec_lvsl(0, ia);     /* (rows a and b lie alike) */
	FrostPixels oa0 = vec_ld(0, oa), ob0 = vec_ld(0, ob), ia0 = vec_ld(0, ia), ib0 = vec_ld(0, ib);
	FrostSums sum = vec_ld(0, s);
	for (int i = from; i < to; i += 4) {
		__builtin_prefetch(ia + FROST_AHEAD);
		__builtin_prefetch(ib + FROST_AHEAD);
		FrostPixels oa1 = vec_ld(16, oa), ob1 = vec_ld(16, ob), ia1 = vec_ld(16, ia), ib1 = vec_ld(16, ib);
		FrostPixels ova = vec_perm(oa0, oa1, out), ovb = vec_perm(ob0, ob1, out), iva = vec_perm(ia0, ia1, in), ivb = vec_perm(ib0, ib1, in);
		FrostBytes o01 = (FrostBytes)vec_mergeh(ova, ovb), o23 = (FrostBytes)vec_mergel(ova, ovb), i01 = (FrostBytes)vec_mergeh(iva, ivb), i23 = (FrostBytes)vec_mergel(iva, ivb);
		FrostSums m0, m1, m2, m3;
#define FROST_NEXT(o, i) sum = vec_sub(vec_add(sum, (FrostSums)(i)), (FrostSums)(o))
		m0 = frost_mean(sum, mul, shift); FROST_NEXT(vec_mergeh(none, o01), vec_mergeh(none, i01));
		m1 = frost_mean(sum, mul, shift); FROST_NEXT(vec_mergel(none, o01), vec_mergel(none, i01));
		m2 = frost_mean(sum, mul, shift); FROST_NEXT(vec_mergeh(none, o23), vec_mergeh(none, i23));
		m3 = frost_mean(sum, mul, shift); FROST_NEXT(vec_mergel(none, o23), vec_mergel(none, i23));
#undef FROST_NEXT
		FrostBytes m01 = vec_pack(m0, m1), m23 = vec_pack(m2, m3);
		vec_st((FrostPixels)vec_perm(m01, m23, first), 0, ta + i);
		vec_st((FrostPixels)vec_perm(m01, m23, second), 0, tb + i);
		oa0 = oa1; ob0 = ob1; ia0 = ia1; ib0 = ib1;
		oa += 4; ob += 4; ia += 4; ib += 4;
	}
#else
	for (int row = 0; row < 2; row++) {
		const guint32 *p = row ? b : a;
		guint32 *t = row ? tb : ta;
		guint sr = s[4 * row + 1], sg = s[4 * row + 2], sb = s[4 * row + 3], mul = x->mul, shift = 16 + x->shift;
		for (int i = from; i < to; i++) {
			t[i] = sr * mul >> shift << 16 | sg * mul >> shift << 8 | sb * mul >> shift;
			guint32 out = p[i - x->r], in = p[i + x->r + 1];
			sr += (in >> 16 & 255) - (out >> 16 & 255);
			sg += (in >> 8 & 255) - (out >> 8 & 255);
			sb += (in & 255) - (out & 255);
		}
	}
#endif
}

/* Down by a row: the row T takes the place of the ring's oldest, and of the sums what they
 * were with that one; the row in the ring's middle, if TO isn't NULL. */
static void frost_down(guint32 *ring, const guint32 *t, guint16 *sums, guint32 *to_row, int from, int to, const FrostBox *x)
{
#ifdef FROST_VEC
	const FrostBytes none = vec_splat_u8(0);
	const FrostSums mul = FROST_ALL(x->mul), shift = FROST_ALL(x->shift);
	for (int i = from; i < to; i += 4) {
		FrostBytes old = (FrostBytes)vec_ld(0, ring + i), new = (FrostBytes)vec_ld(0, t + i);
		FrostSums h = vec_ld(0, sums + 4 * i), l = vec_ld(16, sums + 4 * i);
		h = vec_sub(vec_add(h, (FrostSums)vec_mergeh(none, new)), (FrostSums)vec_mergeh(none, old));
		l = vec_sub(vec_add(l, (FrostSums)vec_mergel(none, new)), (FrostSums)vec_mergel(none, old));
		vec_st((FrostPixels)new, 0, ring + i);
		vec_st(h, 0, sums + 4 * i);
		vec_st(l, 16, sums + 4 * i);
		if (to_row)
			vec_st((FrostPixels)vec_pack(frost_mean(h, mul, shift), frost_mean(l, mul, shift)), 0, to_row + i);
	}
#else
	guint mul = x->mul, shift = 16 + x->shift;
	for (int i = from; i < to; i++) {
		guint32 old = ring[i], new = t[i];
		guint16 *s = sums + 4 * i;
		s[1] += (new >> 16 & 255) - (old >> 16 & 255);
		s[2] += (new >> 8 & 255) - (old >> 8 & 255);
		s[3] += (new & 255) - (old & 255);
		ring[i] = new;
		if (to_row)
			to_row[i] = s[1] * mul >> shift << 16 | s[2] * mul >> shift << 8 | s[3] * mul >> shift;
	}
#endif
}

/* The w x h pixels at x, y of a picture of pw x ph (its pixels at p, ps from row to row), blurred, into out (os
 * from row to row). Beyond the picture's edges its outermost pixels go on. */
static void frost_blur(const guint32 *p, int ps, int pw, int ph, int x, int y, int w, int h, int r, guint32 *out, int os)
{
	const FrostBox box = frost_box(r = CLAMP(r, 1, FROST_MOST));
	const int m = 3 * r, W = w + 2 * m, H = h + 2 * m, n = 2 * r + 1, stride = (FROST_ROOM + W + FROST_ROOM + 8 + 3) & ~3;
	guint32 *all = g_aligned_alloc((gsize)H + n + 2 + 2, stride * 4, 16), *ring = all + H * stride, *ta = ring + n * stride, *tb = ta + stride;
	guint16 *sums = (guint16 *)(tb + stride);

	for (int j = 0; j < H; j++) {
		const guint32 *from = p + CLAMP(y - m + j, 0, ph - 1) * ps;
		guint32 *to = all + j * stride;
		int x0 = x - m - FROST_ROOM, left = CLAMP(-x0, 0, stride), right = CLAMP(pw - x0, left, stride);
		for (int i = 0; i < left; i++)
			to[i] = from[0];
		memcpy(to + left, from + x0 + left, (right - left) * 4);
		for (int i = right; i < stride; i++)
			to[i] = from[pw - 1];
	}
	for (int pass = 0; pass < 3; pass++) {
		int from = (FROST_ROOM + (pass + 1) * r) & ~3, to = FROST_ROOM + W - (pass + 1) * r, j0 = pass * r, j1 = H - pass * r;
		memset(ring, 0, n * stride * 4);
		memset(sums, 0, stride * 8);
		for (int j = j0; j < j1; j += 2) {
			const guint32 *a = all + j * stride;
			frost_across(a, j + 1 < j1 ? a + stride : a, ta, tb, from, to, &box);
			for (int k = j; k < MIN(j + 2, j1); k++)
				frost_down(ring + (k - j0) % n * stride, k == j ? ta : tb, sums, k - j0 >= 2 * r ? all + (k - r) * stride : NULL, from, to, &box);
		}
	}
	for (int j = 0; j < h; j++) {
		const guint32 *from = all + (m + j) * stride + FROST_ROOM + m;
		for (int i = 0; i < w; i++)
			out[j * os + i] = from[i] & 0xffffff;
	}
	g_aligned_free(all);
}
#endif
