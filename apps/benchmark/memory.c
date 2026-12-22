/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Memory: how long one access takes, by how much memory is in use, and how much goes through in plain C. */
#include "bench.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define K 1024L
#define M (1024L * K)

/* ---- Latency: a chain of pointers, each load waiting for the one before (as lmbench's lat_mem_rd does) ----
 *
 * One place in every 64 bytes: a G4's second-level cache has lines of 64 bytes in two halves of 32, and fetches the
 * second half by itself (MPC7450 User's Manual, 6.7.7.3), so a chain through every 32 bytes would get half of its loads
 * for nothing. The order is random, a page at a time: the processor can't guess the next, and there's one TLB miss for
 * every 64 loads. What the TLB costs has tests of its own: one place in each page. */
struct place { struct place *next; uint32_t number; };

static enum state chain_prepare(struct bench *b)
{
	size_t bytes = (size_t)b->t->a, step = (size_t)b->t->b, pg = 4096, np = bytes / pg, per = step >= pg ? 1 : pg / step, n = 0;
	char *m = pages(b, bytes);
	uint32_t *po = malloc(np * sizeof *po), *lo = malloc(per * sizeof *lo), s = b->seed | 1;
	struct place *first = NULL, *last = NULL;
	for (size_t i = 0; i < np; i++) po[i] = (uint32_t)i;
	for (size_t i = np - 1; i > 0; i--) { size_t j = rnd(&s) % (i + 1); uint32_t x = po[i]; po[i] = po[j]; po[j] = x; }
	for (size_t i = 0; i < np; i++) {
		for (size_t k = 0; k < per; k++) lo[k] = (uint32_t)k;
		for (size_t k = per - 1; k > 0; k--) { size_t j = rnd(&s) % (k + 1); uint32_t x = lo[k]; lo[k] = lo[j]; lo[j] = x; }
		for (size_t k = 0; k < per; k++) {
			/* one place a page: not the same in each, or they'd all want the same few lines of the cache */
			size_t at = step >= pg ? (po[i] * 5 % (pg / LINE)) * LINE : lo[k] * step;
			struct place *p = (struct place *)(void *)(m + po[i] * pg + at);
			p->number = (uint32_t)n++;
			if (last) last->next = p; else first = p;
			last = p;
		}
	}
	last->next = first;
	b->p[0] = first;
	b->n[0] = n;
	free(po); free(lo);
	return OK;
}

#define L4 p = p->next; p = p->next; p = p->next; p = p->next;
#define L16 L4 L4 L4 L4
static NOINLINE void chain_run(struct bench *b)
{
	struct place *p = b->p[0];
	for (uint64_t i = b->loops; i; i--) { L16 L16 L16 L16 }
	KEEP(p);
	b->p[0] = p;
}

static enum state chain_check(struct bench *b)
{
	const struct place *p = b->p[0];
	uint32_t want = (uint32_t)(b->done * 64 % b->n[0]);
	return p->number == want ? OK : no(b, FAILED, "the chain ended at place %u, not %u", (unsigned)p->number, (unsigned)want);
}

/* ---- Bandwidth, in plain C with whole registers ---- */

typedef unsigned long reg;

static uint32_t fold(reg s) { return sizeof s > 4 ? (uint32_t)(s ^ (unsigned long long)s >> 32) : (uint32_t)s; }

static enum state read_prepare(struct bench *b)
{
	size_t bytes = (size_t)b->t->a;
	reg *m = pages(b, bytes), s = 0;
	fill_random(m, bytes, 7);
	for (size_t i = bytes / sizeof *m; i--;) s += m[i];
	b->p[0] = m;
	b->golden = fold(s);
	return OK;
}

static NOINLINE void read_run(struct bench *b)
{
	for (uint64_t l = b->loops; l; l--) {
		const reg *m = b->p[0], *e = m + (size_t)b->t->a / sizeof *m;
		reg s0 = 0, s1 = 0, s2 = 0, s3 = 0;
		HIDE(m);
		for (; m < e; m += 8) {
			s0 += m[0]; s1 += m[1]; s2 += m[2]; s3 += m[3];
			s0 += m[4]; s1 += m[5]; s2 += m[6]; s3 += m[7];
		}
		b->sum += fold(s0 + s1 + s2 + s3);
	}
}

static enum state write_prepare(struct bench *b)
{
	b->p[0] = pages(b, (size_t)b->t->a);
	return OK;
}

static NOINLINE void write_run(struct bench *b)
{
	for (uint64_t l = b->loops; l; l--) {
		reg *m = b->p[0], *e = m + (size_t)b->t->a / sizeof *m, v = (reg)(b->done + l) * 0x01010101u;
		HIDE(m);
		for (; m < e; m += 8) { m[0] = v; m[1] = v; m[2] = v; m[3] = v; m[4] = v; m[5] = v; m[6] = v; m[7] = v; }
		KEEP(b->p[0]);
	}
}

static enum state write_check(struct bench *b)
{
	const reg *m = b->p[0];
	reg want = (reg)(b->done - b->loops + 1) * 0x01010101u;		/* what the last loop wrote */
	for (size_t i = 0; i < (size_t)b->t->a / sizeof *m; i++)
		if (m[i] != want) return no(b, FAILED, "wrong data at byte %lu", (unsigned long)(i * sizeof *m));
	return OK;
}

static enum state copy_prepare(struct bench *b)
{
	size_t bytes = (size_t)b->t->a;
	b->p[0] = pages(b, bytes);
	b->p[1] = pages(b, bytes);
	fill_random(b->p[0], bytes, 11);
	return OK;
}

static NOINLINE void copy_run(struct bench *b)
{
	for (uint64_t l = b->loops; l; l--) {
		const reg *s = b->p[0], *e = s + (size_t)b->t->a / sizeof *s;
		reg *d = b->p[1];
		HIDE(s); HIDE(d);
		for (; s < e; s += 8, d += 8) {
			reg a0 = s[0], a1 = s[1], a2 = s[2], a3 = s[3], a4 = s[4], a5 = s[5], a6 = s[6], a7 = s[7];
			d[0] = a0; d[1] = a1; d[2] = a2; d[3] = a3; d[4] = a4; d[5] = a5; d[6] = a6; d[7] = a7;
		}
		KEEP(b->p[1]);
	}
}

static enum state copy_check(struct bench *b)
{
	return same(b->p[0], b->p[1], (size_t)b->t->a) ? OK : no(b, FAILED, "the copy isn't like the original");
}

/* ---- As STREAM does it (McCalpin): numbers of 8 bytes, in arrays far larger than any cache, and only the bytes the
 * program asked for are counted. 1 million of them, the least its rules allow, are 8 MB: 4 times the largest
 * cache a G4 has (2 MB). STREAM gives the best of ten tries; this gives the median, which is lower. ---- */
#define SN 1000000

static enum state stream_prepare(struct bench *b)
{
	for (int k = 0; k < 3; k++) {
		double *d = b->p[k] = pages(b, SN * sizeof *d);
		for (size_t i = 0; i < SN; i++) d[i] = k == 0 ? 0 : (double)((i * (size_t)(k + 2)) & 1023);
	}
	return OK;
}

static NOINLINE void stream_run(struct bench *b)
{
	for (uint64_t l = b->loops; l; l--) {
		double *restrict a = b->p[0], *restrict x = b->p[1], *restrict y = b->p[2], q = 3;
		HIDE(a); HIDE(x); HIDE(y);
		__asm__ volatile("" : "+m"(q));
		switch (b->t->a) {
		case 0: for (size_t i = 0; i < SN; i++) a[i] = x[i]; break;
		case 1: for (size_t i = 0; i < SN; i++) a[i] = q * x[i]; break;
		case 2: for (size_t i = 0; i < SN; i++) a[i] = x[i] + y[i]; break;
		default: for (size_t i = 0; i < SN; i++) a[i] = x[i] + q * y[i];
		}
		KEEP(a);
	}
}

static enum state stream_check(struct bench *b)
{
	const double *a = b->p[0];
	for (size_t i = 0; i < SN; i++) {
		double x = (double)(i * 3 & 1023), y = (double)(i * 4 & 1023);
		double want = b->t->a == 0 ? x : b->t->a == 1 ? 3 * x : b->t->a == 2 ? x + y : x + 3 * y;	/* small whole numbers: exact */
		if (a[i] != want) return no(b, FAILED, "number %lu is wrong", (unsigned long)i);
	}
	return OK;
}

#define LATENCY(n, bytes, f) { "mem.latency." n, "memory", "One load, " n " in use", NS, 64, (f) | BUSY, bytes, LINE, 0, chain_prepare, chain_run, chain_check, NULL }
#define TLB(n, count) { "mem.tlb." n, "memory", "One load, in one of " n " pages", NS, 64, BUSY, count * 4096L, 4096, 0, chain_prepare, chain_run, chain_check, NULL }
#define BAND(n, bytes, f) \
	{ "mem.read." n, "memory", "Reading, " n " at a time", MBS, bytes, (f) | BUSY, bytes, 0, 0, read_prepare, read_run, NULL, NULL }, \
	{ "mem.write." n, "memory", "Writing, " n " at a time", MBS, bytes, (f) | BUSY, bytes, 0, 0, write_prepare, write_run, write_check, NULL }, \
	{ "mem.copy." n, "memory", "Copying, " n " at a time", MBS, bytes, (f) | BUSY, bytes, 0, 0, copy_prepare, copy_run, copy_check, NULL }
#define STREAM(n, k, bytes, f) { "mem.stream." n, "memory", "STREAM's " n, MBS, bytes, (f) | BUSY, k, 0, 0, stream_prepare, stream_run, stream_check, NULL }

const struct test memory_tests[] = {
	LATENCY("16k", 16 * K, QUICK), LATENCY("64k", 64 * K, 0), LATENCY("128k", 128 * K, QUICK), LATENCY("256k", 256 * K, 0),
	LATENCY("384k", 384 * K, 0), LATENCY("768k", 768 * K, 0), LATENCY("1m", M, 0), LATENCY("2m", 2 * M, 0),
	LATENCY("4m", 4 * M, 0), LATENCY("8m", 8 * M, QUICK),
	TLB("64", 64), TLB("512", 512), TLB("4096", 4096),
	BAND("8k", 8 * K, 0), BAND("128k", 128 * K, 0), BAND("1m", M, 0), BAND("8m", 8 * M, QUICK),
	STREAM("copy", 0, SN * 16.0, 0), STREAM("scale", 1, SN * 16.0, 0), STREAM("add", 2, SN * 24.0, 0), STREAM("triad", 3, SN * 24.0, 0),
	{ 0 }
};
