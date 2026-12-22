/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Values in the vector and floating-point registers, for the tests of what the kernel does with them: every process that
 * uses AltiVec has 32 registers of 16 bytes that must be saved when another one gets the processor, and brought back.
 * Whoever changes how that's done finds out here what it costs, and whether it's still right: all 32 are checked.
 *
 * Between vec_load and vec_right nothing may use a vector register: everything but the AltiVec tests themselves is
 * compiled without them, and those are never at work at the same time. */
#include "bench.h"

#include <string.h>

#ifdef __powerpc__

#define VEC(ins) ".machine push\n\t.machine altivec\n\t" ins "\n\t.machine pop"
#define EACH8(f, a, b, c, d, e, g, h, i) f(a) f(b) f(c) f(d) f(e) f(g) f(h) f(i)
#define ALL32(f) EACH8(f, 0, 1, 2, 3, 4, 5, 6, 7) EACH8(f, 8, 9, 10, 11, 12, 13, 14, 15) \
	EACH8(f, 16, 17, 18, 19, 20, 21, 22, 23) EACH8(f, 24, 25, 26, 27, 28, 29, 30, 31)

static uint32_t pattern(uint32_t seed, int r, int w) { return (seed + (uint32_t)(r * 4 + w)) * 2654435761u; }

NOINLINE void vec_load(uint32_t seed)
{
	uint32_t m[32][4] __attribute__((aligned(16)));
	for (int r = 0; r < 32; r++) for (int w = 0; w < 4; w++) m[r][w] = pattern(seed, r, w);
#define LOAD(r) __asm__ volatile(VEC("lvx " #r ",0,%0") : : "b"(m[r]) : "memory");
	ALL32(LOAD)
}

NOINLINE void vec_touch(void) { __asm__ volatile(VEC("vadduwm 0,0,1\n\tvadduwm 31,31,30")); }

NOINLINE int vec_right(uint32_t seed, uint32_t touches)
{
	uint32_t m[32][4] __attribute__((aligned(16)));
#define STORE(r) __asm__ volatile(VEC("stvx " #r ",0,%0") : : "b"(m[r]) : "memory");
	ALL32(STORE)
	int bad = 0;
	for (int r = 0; r < 32; r++)
		for (int w = 0; w < 4; w++) {
			uint32_t want = pattern(seed, r, w);
			if (r == 0) want += touches * pattern(seed, 1, w);
			if (r == 31) want += touches * pattern(seed, 30, w);
			bad |= m[r][w] != want;
		}
	return !bad;
}

/* f0 to f13: the others belong to whoever called. The kernel saves all 32 either way. */
#define ALL14(f) EACH8(f, 0, 1, 2, 3, 4, 5, 6, 7) f(8) f(9) f(10) f(11) f(12) f(13)
NOINLINE void fp_load(uint32_t seed)
{
	double m[14];
	for (int r = 0; r < 14; r++) m[r] = (double)(seed & 0xffff) + r;
	__asm__ volatile("" : : : "memory");
#define FLOAD(r) __asm__ volatile("lfd " #r ",0(%0)" : : "b"(&m[r]) : "memory");
	ALL14(FLOAD)
}

NOINLINE void fp_touch(void) { __asm__ volatile("fadd 0,0,1"); }

NOINLINE int fp_right(uint32_t seed, uint32_t touches)
{
	double m[14];
#define FSTORE(r) __asm__ volatile("stfd " #r ",0(%0)" : : "b"(&m[r]) : "memory");
	ALL14(FSTORE)
	int bad = 0;
	for (int r = 0; r < 14; r++) bad |= m[r] != (double)(seed & 0xffff) + r + (r ? 0 : (double)touches * ((double)(seed & 0xffff) + 1));
	return !bad;
}

#else

static double held;
void vec_load(uint32_t seed) { (void)seed; }
void vec_touch(void) { }
int vec_right(uint32_t seed, uint32_t touches) { (void)seed; (void)touches; return 1; }
NOINLINE void fp_load(uint32_t seed) { held = seed & 0xffff; }
NOINLINE void fp_touch(void) { held += 1; KEEP(&held); }
NOINLINE int fp_right(uint32_t seed, uint32_t touches) { return held == (double)(seed & 0xffff) + touches; }

#endif
