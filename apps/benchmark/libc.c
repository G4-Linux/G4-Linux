/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The C library's own memory and string functions, as programs call them: through the library that's installed, whichever
 * way it chose for this processor. (In a static g4-bench it's the library that was built in: the result says which.)
 *
 * Small sizes in nanoseconds a call, large ones in MB/s. "mix" is sizes and alignments as programs have them, in an order
 * the processor can't foresee: most calls are small, and there it's the choosing that costs, not the copying. */
#include "bench.h"

#include <stdlib.h>
#include <string.h>

#define K 1024L
#define M (1024L * K)
#define MIX 512
enum what { COPY, MOVE_UP, MOVE_DOWN, SET, SET0, CMP, LEN, CHR, STRCMP, STRCPY };

struct call { uint16_t n, d, s; };

static size_t mixed(uint32_t *s)
{
	uint32_t r = rnd(s) % 100, x = rnd(s);
	return r < 40 ? 1 + x % 16 : r < 75 ? 17 + x % 48 : r < 95 ? 65 + x % 192 : 257 + x % 768;
}

/* a: bytes, 0 for the mix; b: what; c: how far source and destination are off a line, as 0xDS */
static enum state libc_prepare(struct bench *b)
{
	size_t n = (size_t)b->t->a, room = n ? n + 4096 : 4096;
	unsigned char *d = b->p[0] = pages(b, room), *s = b->p[1] = pages(b, room);
	fill_random(s, room, 19);
	for (size_t i = 0; i < room; i++) s[i] |= 1;		/* no zero: these are strings too */
	memcpy(d, s, room);
	b->p[2] = calloc(MIX, sizeof(struct call));
	struct call *c = b->p[2];
	uint32_t r = 23;
	for (int i = 0; i < MIX; i++) {
		c[i].n = (uint16_t)mixed(&r);
		c[i].d = (uint16_t)(rnd(&r) % 32);
		c[i].s = (uint16_t)(rnd(&r) % 32);
	}
	if (b->t->b == LEN || b->t->b == STRCMP || b->t->b == STRCPY || b->t->b == CHR) {
		size_t end = (size_t)(b->t->c & 15) + (n ? n : 0);
		if (n) s[end] = 0;
		if (n) d[(size_t)(b->t->c >> 4 & 15) + n] = 0;
		if (!n) {		/* the mix of strings: each in a place of its own, with its end */
			char *t = b->p[3] = pages(b, (size_t)MIX * 1088);
			fill_random(t, (size_t)MIX * 1088, 29);
			for (size_t i = 0; i < (size_t)MIX * 1088; i++) t[i] |= 1;
			for (int i = 0; i < MIX; i++) t[(size_t)i * 1088 + c[i].s + c[i].n] = 0;
		}
	}
	if (b->t->b == STRCMP && n) memcpy(d + (b->t->c >> 4 & 15), s + (b->t->c & 15), n + 1);
	/* what one loop's answers add up to */
	switch (b->t->b) {
	case LEN: if (n) b->golden = 16 * (uint32_t)n; else for (int i = 0; i < MIX; i++) b->golden += c[i].n; break;
	case CHR: b->golden = 16 * (uint32_t)n; break;
	default: b->golden = 0;
	}
	return OK;
}

static NOINLINE void libc_run(struct bench *b)
{
	size_t n = (size_t)b->t->a, off = (size_t)b->t->c;
	unsigned char *d = (unsigned char *)b->p[0] + (off >> 4 & 15), *s = (unsigned char *)b->p[1] + (off & 15);
	int times = n && n < 64 * K ? 16 : 1;
	uint32_t sum = 0;
	for (uint64_t l = b->loops; l; l--)
		for (int k = 0; k < times; k++) {
			HIDE(d); HIDE(s); HIDE(n);
			switch (b->t->b) {
			case COPY: memcpy(d, s, n); break;
			case MOVE_DOWN: memmove(b->p[0], (char *)b->p[0] + 64, n); break;	/* over itself */
			case MOVE_UP: memmove((char *)b->p[0] + 64, b->p[0], n); break;
			case SET: memset(d, 0x5a, n); break;
			case SET0: memset(d, 0, n); break;
			case CMP: sum += (uint32_t)(memcmp(d, s, n) != 0); break;
			case LEN: sum += (uint32_t)strlen((char *)s); break;
			case CHR: sum += (uint32_t)((unsigned char *)memchr(s, 0, n + 1) - s); break;
			case STRCMP: sum += (uint32_t)(strcmp((char *)d, (char *)s) != 0); break;
			case STRCPY: strcpy((char *)d, (char *)s); break;
			}
			KEEP(b->p[0]);
		}
	b->sum += sum;
}

static NOINLINE void mix_run(struct bench *b)
{
	uint32_t sum = 0;
	for (uint64_t l = b->loops; l; l--) {
		const struct call *c = b->p[2], *e = c + MIX;
		unsigned char *d = b->p[0], *s = b->p[1];
		const char *t = b->p[3];
		HIDE(d); HIDE(s); HIDE(t);
		switch (b->t->b) {
		case COPY: for (; c < e; c++) { memcpy(d + c->d, s + c->s, c->n); KEEP(d); } break;
		case SET0: for (; c < e; c++) { memset(d + c->d, 0, c->n); KEEP(d); } break;
		case CMP: for (; c < e; c++) { sum += (uint32_t)(memcmp(d + c->d, s + c->d, c->n) != 0); KEEP(d); } break;
		case LEN: for (; c < e; c++, t += 1088) { sum += (uint32_t)strlen(t + c->s); KEEP(t); } break;
		}
	}
	b->sum += sum;
}

/* The answers added up are right if the engine says so; the memory has to be right too. */
static enum state libc_check(struct bench *b)
{
	size_t n = (size_t)b->t->a, off = (size_t)b->t->c;
	const unsigned char *d = (unsigned char *)b->p[0] + (off >> 4 & 15), *s = (unsigned char *)b->p[1] + (off & 15), *all = b->p[0];
	if (b->sum != (uint32_t)b->done * b->golden) return no(b, FAILED, "the answers came out wrong");
	if (n && (b->t->b == COPY || b->t->b == STRCPY) && !same(d, s, n)) return no(b, FAILED, "the copy isn't like the original");
	if (n && (b->t->b == SET || b->t->b == SET0)) {
		for (size_t i = 0; i < n; i++) if (d[i] != (b->t->b == SET ? 0x5a : 0)) return no(b, FAILED, "wrong data at byte %lu", (unsigned long)i);
		if (all[(off >> 4 & 15) + n] != ((unsigned char *)b->p[1])[(off >> 4 & 15) + n]) return no(b, FAILED, "it wrote past its end");
	}
	if (b->t->b == MOVE_DOWN || b->t->b == MOVE_UP) {	/* once more, from what's known: many moves on top of each other leave little to see */
		unsigned char *m = b->p[0], *o = b->p[1];
		size_t to = b->t->b == MOVE_UP ? 64 : 0, from = 64 - to;
		memcpy(m, o, n + 64);
		memmove(m + to, m + from, n);
		for (size_t i = 0; i < n + 64; i++)
			if (m[i] != (i >= to && i < to + n ? o[i - to + from] : o[i])) return no(b, FAILED, "wrong data at byte %lu", (unsigned long)i);
	}
	if (!n && b->t->b == COPY) {		/* the last loop's calls again, a byte at a time */
		unsigned char want[4096];
		const struct call *c = b->p[2];
		memcpy(want, b->p[1], 4096);
		for (int r = 0; r < 2; r++)
			for (int i = 0; i < MIX; i++)
				for (size_t k = 0; k < c[i].n; k++) want[c[i].d + k] = ((unsigned char *)b->p[1])[c[i].s + k];
		for (size_t i = 0; i < 4096; i++) if (all[i] != want[i]) return no(b, FAILED, "wrong data at byte %lu", (unsigned long)i);
	}
	return OK;
}

#define CALLS(name, title, what, n, off, f) { name, "memory", title, NS, 16, (f) | BUSY, n, what, off, libc_prepare, libc_run, libc_check, NULL }
#define BYTES(name, title, what, n, off, f) { name, "memory", title, MBS, (n) * ((n) < 64 * K ? 16.0 : 1.0), (f) | BUSY, n, what, off, libc_prepare, libc_run, libc_check, NULL }
#define MIXED(name, title, what, f) { name, "memory", title, NS, MIX, (f) | BUSY, 0, what, 0, libc_prepare, mix_run, libc_check, NULL }

const struct test libc_tests[] = {
	MIXED("libc.memcpy.mix", "memcpy, sizes as programs use them", COPY, QUICK),
	CALLS("libc.memcpy.8", "memcpy of 8 bytes", COPY, 8, 0, 0), CALLS("libc.memcpy.32", "memcpy of 32 bytes", COPY, 32, 0, 0),
	CALLS("libc.memcpy.100", "memcpy of 100 bytes", COPY, 100, 0, 0), CALLS("libc.memcpy.256", "memcpy of 256 bytes", COPY, 256, 0, 0),
	BYTES("libc.memcpy.1k", "memcpy of 1 KB", COPY, K, 0, 0), BYTES("libc.memcpy.4k", "memcpy of 4 KB", COPY, 4 * K, 0, QUICK),
	BYTES("libc.memcpy.128k", "memcpy of 128 KB", COPY, 128 * K, 0, 0), BYTES("libc.memcpy.1m", "memcpy of 1 MB", COPY, M, 0, 0),
	BYTES("libc.memcpy.8m", "memcpy of 8 MB", COPY, 8 * M, 0, QUICK),
	CALLS("libc.memcpy.100.off", "memcpy of 100 bytes, not aligned", COPY, 100, 0x31, 0),
	BYTES("libc.memcpy.4k.off", "memcpy of 4 KB, not aligned", COPY, 4 * K, 0x31, 0), BYTES("libc.memcpy.8m.off", "memcpy of 8 MB, 4 bytes off", COPY, 8 * M, 0x04, 0),
	BYTES("libc.memmove.4k.down", "memmove of 4 KB over itself, down", MOVE_DOWN, 4 * K, 0, 0), BYTES("libc.memmove.4k.up", "memmove of 4 KB over itself, up", MOVE_UP, 4 * K, 0, 0),
	MIXED("libc.memset.mix", "memset to 0, sizes as programs use them", SET0, QUICK),
	CALLS("libc.memset.32", "memset of 32 bytes to 0", SET0, 32, 0, 0), CALLS("libc.memset.256", "memset of 256 bytes to 0", SET0, 256, 0, 0),
	BYTES("libc.memset.4k", "memset of 4 KB to 0", SET0, 4 * K, 0, QUICK), BYTES("libc.memset.4k.5a", "memset of 4 KB to 0x5a", SET, 4 * K, 0, 0),
	BYTES("libc.memset.128k", "memset of 128 KB to 0", SET0, 128 * K, 0, 0),
	BYTES("libc.memset.8m", "memset of 8 MB to 0", SET0, 8 * M, 0, QUICK), BYTES("libc.memset.8m.5a", "memset of 8 MB to 0x5a", SET, 8 * M, 0, 0),
	MIXED("libc.memcmp.mix", "memcmp, sizes as programs use them", CMP, QUICK),
	CALLS("libc.memcmp.32", "memcmp of 32 bytes", CMP, 32, 0, 0), BYTES("libc.memcmp.4k", "memcmp of 4 KB", CMP, 4 * K, 0, 0),
	BYTES("libc.memcmp.1m", "memcmp of 1 MB", CMP, M, 0, 0),
	MIXED("libc.strlen.mix", "strlen, lengths as programs use them", LEN, QUICK),
	CALLS("libc.strlen.8", "strlen of 8 bytes", LEN, 8, 0, 0), CALLS("libc.strlen.64", "strlen of 64 bytes", LEN, 64, 3, 0), BYTES("libc.strlen.4k", "strlen of 4 KB", LEN, 4000, 3, 0),
	CALLS("libc.memchr.64", "memchr through 64 bytes", CHR, 64, 3, 0), BYTES("libc.memchr.4k", "memchr through 4 KB", CHR, 4000, 3, 0),
	CALLS("libc.strcmp.32", "strcmp of 32 bytes", STRCMP, 32, 0x33, 0), CALLS("libc.strcpy.32", "strcpy of 32 bytes", STRCPY, 32, 0x33, 0),
	{ 0 }
};
