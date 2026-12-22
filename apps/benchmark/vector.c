/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The same work twice: with ordinary instructions here, and with AltiVec in vector-altivec.c. Six things a desktop
 * really does with AltiVec. Both have to give the very same answer, which a third, plainer way works out beforehand. */
#include "bench.h"
#include "vector.h"

#include <string.h>

/* Laying one picture over another: each pixel's four parts, weighed by how solid the upper one is. Two parts at a time in
 * one 32-bit number, which is how pixman does it without AltiVec. */
NOINLINE void blend_scalar(uint32_t *restrict o, const uint32_t *restrict s, const uint32_t *restrict d)
{
	for (int i = 0; i < PIXELS; i++) {
		uint32_t a = 255 - (s[i] >> 24), x = (d[i] & 0xff00ff) * a + 0x800080, y = (d[i] >> 8 & 0xff00ff) * a + 0x800080;
		x = (x + (x >> 8 & 0xff00ff)) >> 8 & 0xff00ff;
		y = (y + (y >> 8 & 0xff00ff)) & 0xff00ff00;
		o[i] = s[i] + (x | y);
	}
}

NOINLINE void saxpy_scalar(float *restrict o, const float *restrict x, const float *restrict y, float a) { for (int i = 0; i < FLOATS; i++) o[i] = a * x[i] + y[i]; }

/* How unlike are two squares of 16 x 16? A video encoder asks that for every place a square could have moved to. */
NOINLINE uint32_t sad_scalar(const unsigned char *cur, const unsigned char *ref)
{
	uint32_t t = 0;
	for (int m = 0; m < MOVES; m++) for (int y = 0; y < 16; y++) for (int x = 0; x < 16; x++) {
		int e = cur[y * WIDE + x] - ref[y * WIDE + x + m];
		t += (uint32_t)(e < 0 ? -e : e);
	}
	return t;
}

NOINLINE void fir_scalar(int32_t *restrict o, const int16_t *restrict s, const int16_t *restrict k)
{
	for (int i = 0; i < SOUNDS; i++) {
		int32_t t = 0;
		for (int j = 0; j < TAPS; j++) t += s[i + j] * k[j];
		o[i] = t;
	}
}

NOINLINE void transform_scalar(float *restrict o, const float *restrict p, const float *restrict m)
{
	for (int i = 0; i < 4 * POINTS; i += 4) {
		float x = p[i], y = p[i + 1], z = p[i + 2], w = p[i + 3];
		for (int r = 0; r < 4; r++) o[i + r] = m[r] * x + m[4 + r] * y + m[8 + r] * z + m[12 + r] * w;
	}
}

NOINLINE uint32_t search_scalar(const unsigned char *s, unsigned char c) { const unsigned char *p = s; while (*p != c) p++; return (uint32_t)(p - s); }

/* ---- */

enum { BLEND, SAXPY, SAD, FIR, TRANSFORM, SEARCH };

static uint32_t hash_words(const void *p, int n) { const uint32_t *w = p; uint32_t h = 0; for (int i = 0; i < n; i++) h = h * 31 + w[i]; return h; }
static uint32_t hash_floats(const float *f, int n) { uint32_t h = 0; for (int i = 0; i < n; i++) h = h * 31 + (uint32_t)(int32_t)f[i]; return h; }

static enum state vector_prepare(struct bench *b)
{
	uint32_t s = 61, h = 0;
	for (int i = 0; i < 3; i++) b->p[i] = pages(b, 32768);
	uint32_t *u = b->p[0], *v = b->p[1];
	float *f = b->p[0], *g = b->p[1];
	unsigned char *c = b->p[0], *r = b->p[1];
	int16_t *a = b->p[0], *k = b->p[1];
	switch (b->t->a) {
	case BLEND:
		for (int i = 0; i < PIXELS; i++) {
			uint32_t w = rnd(&s), al = w >> 24, p = al << 24, q = 0;
			v[i] = rnd(&s) | 0xff000000u;
			for (int j = 0; j < 24; j += 8) p |= ((w >> j & 255) * al / 255) << j;		/* a colour is never stronger than its pixel is solid */
			u[i] = p;
			for (int j = 0; j < 32; j += 8) { uint32_t t = (v[i] >> j & 255) * (255 - al) + 128; q |= ((p >> j & 255) + ((t + (t >> 8)) >> 8)) << j; }
			h = h * 31 + q;
		}
		break;
	case SAXPY:
		for (int i = 0; i < FLOATS; i++) { int x = (int)(rnd(&s) % 2000) - 1000, y = (int)(rnd(&s) % 2000) - 1000; f[i] = (float)x; g[i] = (float)y; h = h * 31 + (uint32_t)(3 * x + y); }
		break;
	case SAD:
		for (int i = 0; i < 16 * WIDE; i++) { c[i] = (unsigned char)(rnd(&s) >> 9); r[i] = (unsigned char)(rnd(&s) >> 9); }
		for (int m = 0; m < MOVES; m++) for (int i = 0; i < 256; i++) { int x = c[i / 16 * WIDE + i % 16], y = r[i / 16 * WIDE + i % 16 + m]; h += (uint32_t)(x > y ? x - y : y - x); }
		break;
	case FIR:
		for (int i = 0; i < SOUNDS + TAPS; i++) a[i] = (int16_t)(rnd(&s) >> 8);
		for (int i = 0; i < TAPS; i++) k[i] = (int16_t)((int)(rnd(&s) % 4001) - 2000);
		for (int i = 0; i < SOUNDS; i++) { long long t = 0; for (int j = TAPS; j--;) t += (long long)a[i + j] * k[j]; h = h * 31 + (uint32_t)(int32_t)t; }
		break;
	case TRANSFORM:
		for (int i = 0; i < 4 * POINTS; i++) f[i] = (float)((int)(rnd(&s) % 200) - 100);
		for (int i = 0; i < 16; i++) g[i] = (float)((int)(rnd(&s) % 20) - 10);
		for (int i = 0; i < 4 * POINTS; i++) { int t = 0; for (int j = 0; j < 4; j++) t += (int)g[4 * j + i % 4] * (int)f[i / 4 * 4 + j]; h = h * 31 + (uint32_t)t; }
		break;
	default:
		for (int i = 0; i < LETTERS; i++) c[i] = (unsigned char)(1 + rnd(&s) % 200);
		c[LETTERS - 5] = 250;
		h = LETTERS - 5;
	}
	b->golden = h;
	return OK;
}

static void vector_run(struct bench *b)
{
	int fast = (int)b->t->b;
	float a = 3;
	for (uint64_t l = b->loops; l; l--) {
		void *x = b->p[0], *y = b->p[1], *o = b->p[2];
		HIDE(x); HIDE(y); HIDE(o);
		__asm__ volatile("" : "+m"(a));
		/* the answer's sum is made once in 16 times: making it costs as much as the work */
		int look = !(l & 15) || l == b->loops;
		uint32_t h = b->golden;
		switch (b->t->a) {
		case BLEND: if (fast) blend_altivec(o, x, y); else blend_scalar(o, x, y); if (look) h = hash_words(o, PIXELS); break;
		case SAXPY: if (fast) saxpy_altivec(o, x, y, a); else saxpy_scalar(o, x, y, a); if (look) h = hash_floats(o, FLOATS); break;
		case SAD: h = fast ? sad_altivec(x, y) : sad_scalar(x, y); break;
		case FIR: if (fast) fir_altivec(o, x, y); else fir_scalar(o, x, y); if (look) h = hash_words(o, SOUNDS); break;
		case TRANSFORM: if (fast) transform_altivec(o, x, y); else transform_scalar(o, x, y); if (look) h = hash_floats(o, 4 * POINTS); break;
		default: h = fast ? search_altivec(x, 250) : search_scalar(x, 250);
		}
		b->sum += h;
	}
}

#ifndef __powerpc__		/* these are skipped anywhere else */
void blend_altivec(uint32_t *o, const uint32_t *s, const uint32_t *d) { blend_scalar(o, s, d); }
void saxpy_altivec(float *o, const float *x, const float *y, float a) { saxpy_scalar(o, x, y, a); }
uint32_t sad_altivec(const unsigned char *c, const unsigned char *r) { return sad_scalar(c, r); }
void fir_altivec(int32_t *o, const int16_t *s, const int16_t *k) { fir_scalar(o, s, k); }
void transform_altivec(float *o, const float *p, const float *m) { transform_scalar(o, p, m); }
uint32_t search_altivec(const unsigned char *s, unsigned char c) { return search_scalar(s, c); }
#endif

#define BOTH_WAYS(n, title, unit, amount, which, f) \
	{ "cpu.vec." n ".scalar", "processor", title ", without AltiVec", unit, amount, (f) | BUSY, which, 0, 0, vector_prepare, vector_run, NULL, NULL }, \
	{ "cpu.vec." n ".altivec", "processor", title ", with AltiVec", unit, amount, (f) | BUSY | ALTIVEC, which, 1, 0, vector_prepare, vector_run, NULL, NULL }

const struct test vector_tests[] = {
	BOTH_WAYS("blend", "Mixing pictures", MOPS, PIXELS, BLEND, QUICK),		/* pixels */
	BOTH_WAYS("saxpy", "Numbers with a point", MOPS, 2.0 * FLOATS, SAXPY, QUICK),
	BOTH_WAYS("sad", "Comparing video pictures", MOPS, 256.0 * MOVES, SAD, 0),	/* pixels */
	BOTH_WAYS("fir", "Filtering sound", MOPS, (double)SOUNDS * TAPS, FIR, 0),
	BOTH_WAYS("transform", "Turning points in space", MOPS, POINTS, TRANSFORM, 0),	/* points */
	BOTH_WAYS("search", "Finding a letter", MBS, LETTERS, SEARCH, 0),
	{ 0 }
};
