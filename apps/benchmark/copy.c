/* SPDX-License-Identifier: GPL-2.0-or-later */
/* What's the best this Mac can do? The same copy, fill and sum with each kind of register, alone and with each kind of
 * help: a line asked for ahead (dcbt), a stream asked for ahead (dst), and a line of the destination made without reading
 * it first (dcbz). It says what a copy routine in the kernel or the C library could reach here, and by which way.
 *
 * In assembler, so that it's the same work whatever compiler made it. In the first-level cache a 74xx does one load or
 * store a cycle (MPC7450 User's Manual, table 6-7), and a stfd every three: so a copy moves at most 2 bytes a cycle
 * with plain or FP registers, and 8 with AltiVec's. */
#include "bench.h"

#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>

#define K 1024L
#define M (1024L * K)
enum regs { GPR, FPR, VEC, ZERO };
enum help { PLAIN = 0, DCBT = 1, DST = 2, DCBZ = 4 };

#ifdef __powerpc__

/* Each does n bytes, a multiple of 128, both ends on a line. Prefetch: 128 bytes ahead, the best on a PowerBook6,2 among 64 to 256
 * (measured 22 December 2026). dst: 512 bytes from 256 ahead, renewed every 256: they
 * overlap, so that a late one does no harm. */
#define DST_BLOCK 0x00010000		/* 32 vectors (0 means 32), one block */

#define DO_DCBT0 ""
#define DO_DCBT1 "dcbt %[t],%[s]\n\t"
#define DO_DCBZ0 ""
#define DO_DCBZ1 "dcbz 0,%[d]\n\t"

#define GPR_LINE(T, Z) T Z \
	"lwz %[a],0(%[s])\n\t lwz %[b],4(%[s])\n\t lwz %[c],8(%[s])\n\t lwz %[e],12(%[s])\n\t" \
	"stw %[a],0(%[d])\n\t stw %[b],4(%[d])\n\t stw %[c],8(%[d])\n\t stw %[e],12(%[d])\n\t" \
	"lwz %[a],16(%[s])\n\t lwz %[b],20(%[s])\n\t lwz %[c],24(%[s])\n\t lwz %[e],28(%[s])\n\t" \
	"stw %[a],16(%[d])\n\t stw %[b],20(%[d])\n\t stw %[c],24(%[d])\n\t stw %[e],28(%[d])\n\t" \
	"addi %[s],%[s],32\n\t addi %[d],%[d],32\n\t"
#define FPR_LINE(T, Z) T Z \
	"lfd 0,0(%[s])\n\t lfd 1,8(%[s])\n\t lfd 2,16(%[s])\n\t lfd 3,24(%[s])\n\t" \
	"stfd 0,0(%[d])\n\t stfd 1,8(%[d])\n\t stfd 2,16(%[d])\n\t stfd 3,24(%[d])\n\t" \
	"addi %[s],%[s],32\n\t addi %[d],%[d],32\n\t"
#define VEC_LINE(T, Z) T Z \
	"lvx 0,0,%[s]\n\t lvx 1,%[x],%[s]\n\t stvx 0,0,%[d]\n\t stvx 1,%[x],%[d]\n\t" \
	"addi %[s],%[s],32\n\t addi %[d],%[d],32\n\t"

#define COPY(name, LINE1) \
static NOINLINE void name(char *d, const char *s, size_t n, int dst) \
{ \
	unsigned long a, b, c, e; \
	for (const char *end = s + n; s < end;) { \
		if (dst && !((unsigned long)s & 255)) __asm__ volatile(".machine push\n\t.machine altivec\n\tdst %0,%1,0\n\t.machine pop" : : "b"(s + 256), "r"(DST_BLOCK)); \
		__asm__ volatile(".machine push\n\t.machine altivec\n\t" LINE1 LINE1 LINE1 LINE1 ".machine pop" \
			: [s] "+b"(s), [d] "+b"(d), [a] "=&r"(a), [b] "=&r"(b), [c] "=&r"(c), [e] "=&r"(e) \
			: [t] "b"(128), [x] "b"(16) : "memory", "fr0", "fr1", "fr2", "fr3" VCLOBBER); \
	} \
	if (dst) __asm__ volatile(".machine push\n\t.machine altivec\n\tdss 0\n\t.machine pop"); \
}
/* v0 and v1 belong to nobody across a call, and this file is made without AltiVec: the compiler has nothing in them. */
#define VCLOBBER
COPY(gpr, GPR_LINE(DO_DCBT0, DO_DCBZ0))
COPY(gpr_t, GPR_LINE(DO_DCBT1, DO_DCBZ0))
COPY(gpr_z, GPR_LINE(DO_DCBT0, DO_DCBZ1))
COPY(gpr_tz, GPR_LINE(DO_DCBT1, DO_DCBZ1))
COPY(fpr, FPR_LINE(DO_DCBT0, DO_DCBZ0))
COPY(fpr_t, FPR_LINE(DO_DCBT1, DO_DCBZ0))
COPY(fpr_z, FPR_LINE(DO_DCBT0, DO_DCBZ1))
COPY(fpr_tz, FPR_LINE(DO_DCBT1, DO_DCBZ1))
COPY(vec, VEC_LINE(DO_DCBT0, DO_DCBZ0))
COPY(vec_t, VEC_LINE(DO_DCBT1, DO_DCBZ0))
COPY(vec_z, VEC_LINE(DO_DCBT0, DO_DCBZ1))
COPY(vec_tz, VEC_LINE(DO_DCBT1, DO_DCBZ1))

typedef void copier(char *, const char *, size_t, int);
static copier *const copiers[3][4] = { { gpr, gpr_t, gpr_z, gpr_tz }, { fpr, fpr_t, fpr_z, fpr_tz }, { vec, vec_t, vec_z, vec_tz } };
static void move(int regs, int help, char *d, const char *s, size_t n) { copiers[regs][(help & DCBT) | (help & DCBZ) >> 1](d, s, n, help & DST); }

static NOINLINE void fill(int regs, char *d, uint32_t v, size_t n)
{
	uint32_t w[4] __attribute__((aligned(16))) = { v, v, v, v };
	char *end = d + n;
	if (regs == GPR)
		for (; d < end; d += 32) __asm__ volatile("stw %1,0(%0)\n\tstw %1,4(%0)\n\tstw %1,8(%0)\n\tstw %1,12(%0)\n\tstw %1,16(%0)\n\tstw %1,20(%0)\n\tstw %1,24(%0)\n\tstw %1,28(%0)" : : "b"(d), "r"(v) : "memory");
	else if (regs == FPR) {
		double f;
		memcpy(&f, w, 8);
		for (; d < end; d += 32) __asm__ volatile("stfd %1,0(%0)\n\tstfd %1,8(%0)\n\tstfd %1,16(%0)\n\tstfd %1,24(%0)" : : "b"(d), "d"(f) : "memory");
	} else if (regs == VEC) {
		__asm__ volatile(".machine push\n\t.machine altivec\n\tlvx 0,0,%0\n\t.machine pop" : : "b"(w) : "memory");
		for (; d < end; d += 64) __asm__ volatile(".machine push\n\t.machine altivec\n\tstvx 0,0,%0\n\tstvx 0,%1,%0\n\tstvx 0,%2,%0\n\tstvx 0,%3,%0\n\t.machine pop" : : "b"(d), "b"(16), "b"(32), "b"(48) : "memory");
	} else
		for (; d < end; d += 128) __asm__ volatile("dcbz 0,%0\n\tdcbz %1,%0\n\tdcbz %2,%0\n\tdcbz %3,%0" : : "b"(d), "b"(32), "b"(64), "b"(96) : "memory");
}

static NOINLINE uint32_t add(int regs, int help, const char *s, size_t n)
{
	const char *end = s + n;
	if (regs == GPR) {
		uint32_t t = 0, a, b, c, d;
		for (; s < end; s += 32) {
			if (help & DCBT) __asm__ volatile("dcbt %0,%1" : : "b"(128), "r"(s));
			if ((help & DST) && !((unsigned long)s & 255)) __asm__ volatile(".machine push\n\t.machine altivec\n\tdst %0,%1,0\n\t.machine pop" : : "b"(s + 256), "r"(DST_BLOCK));
			__asm__ volatile("lwz %1,0(%5)\n\tlwz %2,4(%5)\n\tlwz %3,8(%5)\n\tlwz %4,12(%5)\n\tadd %0,%0,%1\n\tadd %0,%0,%2\n\tadd %0,%0,%3\n\tadd %0,%0,%4\n\t"
				"lwz %1,16(%5)\n\tlwz %2,20(%5)\n\tlwz %3,24(%5)\n\tlwz %4,28(%5)\n\tadd %0,%0,%1\n\tadd %0,%0,%2\n\tadd %0,%0,%3\n\tadd %0,%0,%4"
				: "+r"(t), "=&r"(a), "=&r"(b), "=&r"(c), "=&r"(d) : "b"(s) : "memory");
		}
		if (help & DST) __asm__ volatile(".machine push\n\t.machine altivec\n\tdss 0\n\t.machine pop");
		return t;
	}
	uint32_t w[4] __attribute__((aligned(16)));
	__asm__ volatile(".machine push\n\t.machine altivec\n\tvxor 0,0,0\n\tvxor 1,1,1\n\t.machine pop");
	for (; s < end; s += 32) {
		if (help & DCBT) __asm__ volatile("dcbt %0,%1" : : "b"(128), "r"(s));
		if ((help & DST) && !((unsigned long)s & 255)) __asm__ volatile(".machine push\n\t.machine altivec\n\tdst %0,%1,0\n\t.machine pop" : : "b"(s + 256), "r"(DST_BLOCK));
		__asm__ volatile(".machine push\n\t.machine altivec\n\tlvx 2,0,%0\n\tlvx 3,%1,%0\n\tvadduwm 0,0,2\n\tvadduwm 1,1,3\n\t.machine pop" : : "b"(s), "b"(16) : "memory");
	}
	__asm__ volatile(".machine push\n\t.machine altivec\n\tvadduwm 0,0,1\n\tstvx 0,0,%0\n\t.machine pop" : : "b"(w) : "memory");
	if (help & DST) __asm__ volatile(".machine push\n\t.machine altivec\n\tdss 0\n\t.machine pop");
	return w[0] + w[1] + w[2] + w[3];
}

#else	/* another kind of processor, for work on this program: plain C, and no help */

static NOINLINE void move(int regs, int help, char *d, const char *s, size_t n)
{
	(void)help;
	if (regs == FPR) for (size_t i = 0; i < n; i += 8) { double x; memcpy(&x, s + i, 8); KEEP(d); memcpy(d + i, &x, 8); }
	else for (size_t i = 0; i < n; i += 4) { uint32_t x; memcpy(&x, s + i, 4); KEEP(d); memcpy(d + i, &x, 4); }
}
static NOINLINE void fill(int regs, char *d, uint32_t v, size_t n)
{
	(void)regs;
	for (size_t i = 0; i < n; i += 4) { KEEP(d); memcpy(d + i, &v, 4); }
}
static NOINLINE uint32_t add(int regs, int help, const char *s, size_t n)
{
	uint32_t t = 0, x;
	(void)regs; (void)help;
	for (size_t i = 0; i < n; i += 4) { memcpy(&x, s + i, 4); t += x; }
	return t;
}
#endif

static enum state can(struct bench *b, int regs, int help)
{
#ifdef __powerpc__
	if ((regs == VEC || (help & DST)) && !has_altivec()) return no(b, SKIPPED, "this processor has no AltiVec");
	if ((regs == ZERO || (help & DCBZ)) && getauxval(AT_DCACHEBSIZE) != 32) return no(b, SKIPPED, "this processor's cache lines aren't 32 bytes");	/* a G5's dcbz clears 128 */
#else
	if (regs == VEC || regs == ZERO || help) return no(b, SKIPPED, "only on a PowerPC");
#endif
	return OK;
}

/* A page more than is copied, before and after: nothing may be written there. (A dcbz too many would.) */
#define EDGE 4096
static enum state move_prepare(struct bench *b)
{
	enum state s = can(b, (int)b->t->b, (int)b->t->c);
	size_t n = (size_t)b->t->a;
	if (s != OK) return s;
	b->p[0] = pages(b, n + 2 * EDGE);
	b->p[1] = pages(b, n + 2 * EDGE);
	fill_random(b->p[0], n + 2 * EDGE, 13);
	memset(b->p[1], 0xa5, n + 2 * EDGE);
	return OK;
}

static void move_run(struct bench *b)
{
	for (uint64_t l = b->loops; l; l--) move((int)b->t->b, (int)b->t->c, (char *)b->p[1] + EDGE, (const char *)b->p[0] + EDGE, (size_t)b->t->a);
}

static enum state edges(struct bench *b)
{
	const unsigned char *d = b->p[1];
	for (size_t i = 0; i < EDGE; i++) if (d[i] != 0xa5 || d[EDGE + (size_t)b->t->a + i] != 0xa5) return no(b, FAILED, "it wrote outside its place");
	return OK;
}

static enum state move_check(struct bench *b)
{
	if (!same((char *)b->p[1] + EDGE, (char *)b->p[0] + EDGE, (size_t)b->t->a)) return no(b, FAILED, "the copy isn't like the original");
	return edges(b);
}

static enum state fill_prepare(struct bench *b)
{
	enum state s = can(b, (int)b->t->b, 0);
	if (s != OK) return s;
	b->p[1] = pages(b, (size_t)b->t->a + 2 * EDGE);
	memset(b->p[1], 0xa5, (size_t)b->t->a + 2 * EDGE);
	return OK;
}

static uint32_t filling(const struct bench *b, uint64_t loop) { return b->t->b == ZERO ? 0 : (uint32_t)loop * 0x01010101u; }

static void fill_run(struct bench *b)
{
	for (uint64_t l = 0; l < b->loops; l++) fill((int)b->t->b, (char *)b->p[1] + EDGE, filling(b, b->done + l), (size_t)b->t->a);
}

static enum state fill_check(struct bench *b)
{
	uint32_t want = filling(b, b->done - 1), x;
	for (size_t i = 0; i < (size_t)b->t->a; i += 4) {
		memcpy(&x, (char *)b->p[1] + EDGE + i, 4);
		if (x != want) return no(b, FAILED, "wrong data at byte %lu", (unsigned long)i);
	}
	return edges(b);
}

static enum state add_prepare(struct bench *b)
{
	enum state s = can(b, (int)b->t->b, (int)b->t->c);
	size_t n = (size_t)b->t->a;
	if (s != OK) return s;
	uint32_t *m = b->p[0] = pages(b, n);
	fill_random(m, n, 17);
	for (size_t i = 0; i < n / 4; i++) b->golden += m[i];
	return OK;
}

static void add_run(struct bench *b)
{
	for (uint64_t l = b->loops; l; l--) b->sum += add((int)b->t->b, (int)b->t->c, b->p[0], (size_t)b->t->a);
}

#define MOVE(r, R, h, H, n, bytes, f) { "mem.move." r h "." n, "memory", "Copying " n ": " r h, MBS, bytes, (f) | BUSY | ((R) == VEC ? ALTIVEC : 0), bytes, R, H, move_prepare, move_run, move_check, NULL }
#define MOVES(r, R, f1, f2) \
	MOVE(r, R, "", PLAIN, "8k", 8 * K, 0), MOVE(r, R, "-dcbz", DCBZ, "8k", 8 * K, 0), \
	MOVE(r, R, "", PLAIN, "128k", 128 * K, 0), MOVE(r, R, "-dcbz", DCBZ, "128k", 128 * K, 0), \
	MOVE(r, R, "", PLAIN, "8m", 8 * M, f1), MOVE(r, R, "-dcbz", DCBZ, "8m", 8 * M, 0), \
	MOVE(r, R, "-dcbt", DCBT, "8m", 8 * M, 0), MOVE(r, R, "-dcbt-dcbz", DCBT | DCBZ, "8m", 8 * M, f2), \
	MOVE(r, R, "-dst", DST, "8m", 8 * M, 0), MOVE(r, R, "-dst-dcbz", DST | DCBZ, "8m", 8 * M, 0)
#define FILL(r, R, n, bytes, f) { "mem.fill." r "." n, "memory", "Filling " n ": " r, MBS, bytes, (f) | BUSY | ((R) == VEC ? ALTIVEC : 0), bytes, R, 0, fill_prepare, fill_run, fill_check, NULL }
#define FILLS(r, R, f) FILL(r, R, "8k", 8 * K, 0), FILL(r, R, "128k", 128 * K, 0), FILL(r, R, "8m", 8 * M, f)
#define ADD(r, R, h, H) { "mem.add." r h ".8m", "memory", "Adding up 8m: " r h, MBS, 8 * M, BUSY | ((R) == VEC ? ALTIVEC : 0), 8 * M, R, H, add_prepare, add_run, NULL, NULL }

const struct test copy_tests[] = {
	MOVES("gpr", GPR, 0, QUICK), MOVES("fpr", FPR, 0, 0), MOVES("altivec", VEC, QUICK, QUICK),
	FILLS("gpr", GPR, 0), FILLS("fpr", FPR, 0), FILLS("altivec", VEC, 0), FILLS("dcbz", ZERO, QUICK),
	ADD("gpr", GPR, "", PLAIN), ADD("gpr", GPR, "-dcbt", DCBT), ADD("gpr", GPR, "-dst", DST),
	ADD("altivec", VEC, "", PLAIN), ADD("altivec", VEC, "-dcbt", DCBT), ADD("altivec", VEC, "-dst", DST),
	{ 0 }
};
