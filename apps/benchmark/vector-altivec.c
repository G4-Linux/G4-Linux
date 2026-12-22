/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The AltiVec half of vector.c: the only file that's compiled with AltiVec, and only run where the processor has it. */
#include "bench.h"
#include "vector.h"

#ifdef __ALTIVEC__
#include <altivec.h>
#undef bool
#undef pixel

typedef __vector unsigned char v8;
typedef __vector unsigned short v16;
typedef __vector unsigned int v32;
typedef __vector signed short vs16;
typedef __vector signed int vs32;
typedef __vector float vf;

NOINLINE void blend_altivec(uint32_t *o, const uint32_t *s, const uint32_t *d)
{
	const v8 alpha = { 0, 0, 0, 0, 4, 4, 4, 4, 8, 8, 8, 8, 12, 12, 12, 12 };	/* each pixel's first byte, four times */
	const v8 high = { 0, 16, 2, 18, 4, 20, 6, 22, 8, 24, 10, 26, 12, 28, 14, 30 };	/* the upper halves of even and odd products, in order */
	const v16 half = vec_splat_u16(1) << vec_splat_u16(7), eight = vec_splat_u16(8);
	for (int i = 0; i < PIXELS; i += 4) {
		v8 a = vec_ld(0, (const unsigned char *)(s + i)), b = vec_ld(0, (const unsigned char *)(d + i));
		v8 n = vec_nor(vec_perm(a, a, alpha), vec_perm(a, a, alpha));
		v16 e = vec_add(vec_mule(b, n), half), f = vec_add(vec_mulo(b, n), half);
		e = vec_add(e, vec_sr(e, eight));
		f = vec_add(f, vec_sr(f, eight));
		vec_st(vec_add(a, vec_perm((v8)e, (v8)f, high)), 0, (unsigned char *)(o + i));
	}
}

NOINLINE void saxpy_altivec(float *o, const float *x, const float *y, float a)
{
	float one[4] __attribute__((aligned(16))) = { a, a, a, a };
	vf k = vec_ld(0, one);
	for (int i = 0; i < FLOATS; i += 16) {
		const float *p = x + i, *q = y + i;
		float *r = o + i;
		vf a0 = vec_madd(k, vec_ld(0, p), vec_ld(0, q)), a1 = vec_madd(k, vec_ld(16, p), vec_ld(16, q));
		vf a2 = vec_madd(k, vec_ld(32, p), vec_ld(32, q)), a3 = vec_madd(k, vec_ld(48, p), vec_ld(48, q));
		vec_st(a0, 0, r); vec_st(a1, 16, r); vec_st(a2, 32, r); vec_st(a3, 48, r);
	}
}

NOINLINE uint32_t sad_altivec(const unsigned char *cur, const unsigned char *ref)
{
	v32 t = vec_splat_u32(0);
	uint32_t r[4] __attribute__((aligned(16)));
	for (int m = 0; m < MOVES; m++) {
		v8 shift = vec_lvsl(0, ref + m);
		for (int y = 0; y < 16; y++) {
			const unsigned char *p = ref + y * WIDE + m;
			v8 a = vec_ld(y * WIDE, cur), b = vec_perm(vec_ld(0, p), vec_ld(15, p), shift);
			t = vec_sum4s(vec_sub(vec_max(a, b), vec_min(a, b)), t);
		}
	}
	vec_st(t, 0, r);
	return r[0] + r[1] + r[2] + r[3];
}

NOINLINE void fir_altivec(int32_t *o, const int16_t *s, const int16_t *k)
{
	vs16 k0 = vec_ld(0, k), k1 = vec_ld(16, k);
	for (int i = 0; i < SOUNDS; i++) {
		const int16_t *p = s + i;
		v8 shift = vec_lvsl(0, (const unsigned char *)p);
		vs16 a = vec_ld(0, p), b = vec_ld(16, p), c = vec_ld(31, p);
		vs32 t = vec_msum(vec_perm(a, b, shift), k0, vec_splat_s32(0));
		t = vec_msum(vec_perm(b, c, shift), k1, t);
		t = vec_add(t, vec_sld(t, t, 8));
		t = vec_add(t, vec_sld(t, t, 4));
		vec_ste(t, 0, o + i);
	}
}

NOINLINE void transform_altivec(float *o, const float *p, const float *m)
{
	vf m0 = vec_ld(0, m), m1 = vec_ld(16, m), m2 = vec_ld(32, m), m3 = vec_ld(48, m), zero = (vf)vec_splat_u32(0);
	for (int i = 0; i < 4 * POINTS; i += 8) {
		vf a = vec_ld(0, p + i), b = vec_ld(16, p + i);
		vf x = vec_madd(m0, vec_splat(a, 0), zero), y = vec_madd(m0, vec_splat(b, 0), zero);
		x = vec_madd(m1, vec_splat(a, 1), x); y = vec_madd(m1, vec_splat(b, 1), y);
		x = vec_madd(m2, vec_splat(a, 2), x); y = vec_madd(m2, vec_splat(b, 2), y);
		x = vec_madd(m3, vec_splat(a, 3), x); y = vec_madd(m3, vec_splat(b, 3), y);
		vec_st(x, 0, o + i); vec_st(y, 16, o + i);
	}
}

NOINLINE uint32_t search_altivec(const unsigned char *s, unsigned char c)	/* from an aligned place, and it's there */
{
	unsigned char m[16] __attribute__((aligned(16)));
	for (int i = 0; i < 16; i++) m[i] = c;
	v8 k = vec_ld(0, m);
	const unsigned char *p = s;
	while (!vec_any_eq(vec_ld(0, p), k)) p += 16;
	while (*p != c) p++;
	return (uint32_t)(p - s);
}
#endif
