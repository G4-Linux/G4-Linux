/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The processor: small pieces of real work, all of it in the first-level cache or near it, so that memory has little say.
 * Every one ends in a number that's known beforehand from another way of working it out. */
#define _GNU_SOURCE
#include "bench.h"

#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <stdlib.h>
#include <string.h>

/* ---- Whole numbers ---- */

#define STEPS 1024
static NOINLINE uint32_t mix(uint32_t x)
{
	for (int i = 0; i < STEPS; i++) {	/* adding, shifting, multiplying, each needing the one before */
		x ^= x << 13; x ^= x >> 17; x ^= x << 5;
		x = x * 1664525u + 1013904223u;
	}
	return x;
}
static enum state mix_prepare(struct bench *b) { b->golden = 0x092d0c47u; return OK; }		/* from tests/golden.py */
static void mix_run(struct bench *b) { for (uint64_t l = b->loops; l; l--) { uint32_t x = 1; HIDE(x); b->sum += mix(x); } }

#define SORT 2048
static int up(const void *a, const void *b) { uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b; return (x > y) - (x < y); }
static uint32_t in_order(const uint32_t *v, int n) { uint32_t h = 0; for (int i = 0; i < n; i++) h = h * 31 + v[i]; return h; }
static enum state sort_prepare(struct bench *b)
{
	uint32_t *v = b->p[0] = pages(b, SORT * 4), *w = b->p[1] = pages(b, SORT * 4), s = 3;
	for (int i = 0; i < SORT; i++) w[i] = v[i] = rnd(&s);
	qsort(w, SORT, 4, up);
	b->golden = in_order(w, SORT);
	return OK;
}
static NOINLINE void sort(uint32_t *v, int n)		/* heapsort: much comparing, moving and branching, always the same amount */
{
	for (int start = n / 2 - 1, end = n - 1; end > 0;) {
		int root;
		uint32_t x;
		if (start >= 0) { root = start--; x = v[root]; }
		else { root = 0; x = v[end]; v[end--] = v[0]; }
		for (int c; (c = 2 * root + 1) <= end; root = c) {
			if (c < end && v[c] < v[c + 1]) c++;
			if (x >= v[c]) break;
			v[root] = v[c];
		}
		v[root] = x;
	}
}
static void sort_run(struct bench *b)
{
	uint32_t *w = b->p[1];
	for (uint64_t l = b->loops; l; l--) {
		const uint32_t *v = b->p[0];
		HIDE(v);
		for (int i = 0; i < SORT; i++) w[i] = v[i];
		sort(w, SORT);
		b->sum += in_order(w, SORT);
	}
}

#define SIEVE 16384
static enum state sieve_prepare(struct bench *b) { b->p[0] = pages(b, SIEVE); b->golden = 1900; return OK; }	/* there are 1900 primes under 16384 */
static NOINLINE uint32_t sieve(unsigned char *m)
{
	uint32_t n = 0;
	for (int i = 0; i < SIEVE; i++) { m[i] = 1; KEEP(m); }
	for (int i = 2; i < SIEVE; i++) if (m[i]) { n++; for (int k = i + i; k < SIEVE; k += i) m[k] = 0; }
	return n;
}
static void sieve_run(struct bench *b) { for (uint64_t l = b->loops; l; l--) b->sum += sieve(b->p[0]); }

static NOINLINE uint32_t gcd(uint32_t x, uint32_t y) { while (y) { uint32_t r = x % y; x = y; y = r; } return x; }
static enum state gcd_prepare(struct bench *b) { b->golden = 1; return OK; }	/* two Fibonacci numbers in a row: 44 divisions, the most there can be, and nothing in common */
static void gcd_run(struct bench *b) { for (uint64_t l = b->loops; l; l--) { uint32_t x = 1836311903u, y = 1134903170u; HIDE(x); HIDE(y); b->sum += gcd(x, y); } }

/* ---- Numbers with a point. Small whole ones, so that every result is exact, whatever the processor does with the last bit. ---- */

#define MAT 24
static enum state matrix_prepare(struct bench *b)
{
	double *m = b->p[0] = pages(b, 3 * MAT * MAT * sizeof *m);
	uint32_t s = 5;
	for (int i = 0; i < 2 * MAT * MAT; i++) m[i] = (double)(rnd(&s) % 100);
	for (int i = 0; i < MAT; i++) for (int j = 0; j < MAT; j++) {
		uint32_t t = 0;
		for (int k = 0; k < MAT; k++) t += (uint32_t)m[i * MAT + k] * (uint32_t)m[MAT * MAT + k * MAT + j];
		b->golden = b->golden * 31 + t;
	}
	return OK;
}
static NOINLINE void matrix(const double *restrict a, const double *restrict x, double *restrict c)
{
	for (int i = 0; i < MAT; i++) for (int j = 0; j < MAT; j += 4) {
		double s0 = 0, s1 = 0, s2 = 0, s3 = 0;
		for (int k = 0; k < MAT; k++) {
			double q = a[i * MAT + k];
			const double *y = x + k * MAT + j;
			s0 += q * y[0]; s1 += q * y[1]; s2 += q * y[2]; s3 += q * y[3];
		}
		c[i * MAT + j] = s0; c[i * MAT + j + 1] = s1; c[i * MAT + j + 2] = s2; c[i * MAT + j + 3] = s3;
	}
}
static void matrix_run(struct bench *b)
{
	double *m = b->p[0], *c = m + 2 * MAT * MAT;
	for (uint64_t l = b->loops; l; l--) {
		uint32_t h = 0;
		HIDE(m);
		matrix(m, m + MAT * MAT, c);
		for (int i = 0; i < MAT * MAT; i++) h = h * 31 + (uint32_t)(int)c[i];
		b->sum += h;
	}
}

#define FFT 1024
static enum state fft_prepare(struct bench *b)
{
	double *d = b->p[0] = pages(b, 2 * FFT * sizeof *d), *in = b->p[1] = pages(b, 2 * FFT * sizeof *d), *w = b->p[2] = pages(b, FFT * sizeof *d);
	uint32_t s = 9;
	(void)d;
	for (int i = 0; i < 2 * FFT; i++) in[i] = (double)(rnd(&s) % 2001) - 1000;
	for (int i = 0; i < FFT / 2; i++) { w[2 * i] = cos(2 * M_PI * i / FFT); w[2 * i + 1] = -sin(2 * M_PI * i / FFT); }
	return OK;
}
static NOINLINE void fft(double *restrict d, const double *restrict in, const double *restrict w)
{
	for (int i = 0; i < FFT; i++) {
		int r = 0;
		for (int k = 1, x = i; k < FFT; k <<= 1, x >>= 1) r = r << 1 | (x & 1);
		d[2 * r] = in[2 * i]; d[2 * r + 1] = in[2 * i + 1];
	}
	for (int half = 1; half < FFT; half <<= 1)
		for (int at = 0; at < FFT; at += 2 * half)
			for (int k = 0; k < half; k++) {
				double *p = d + 2 * (at + k), *q = p + 2 * half, c = w[2 * (k * (FFT / 2 / half))], s = w[2 * (k * (FFT / 2 / half)) + 1];
				double re = q[0] * c - q[1] * s, im = q[0] * s + q[1] * c;
				q[0] = p[0] - re; q[1] = p[1] - im; p[0] += re; p[1] += im;
			}
}
static void fft_run(struct bench *b) { for (uint64_t l = b->loops; l; l--) { double *in = b->p[1]; HIDE(in); fft(b->p[0], in, b->p[2]); KEEP(b->p[0]); } }
static enum state fft_check(struct bench *b)		/* against the plain sum, for some of the 1024 */
{
	const double *d = b->p[0], *in = b->p[1];
	for (int f = 0; f < FFT; f += 73) {
		double re = 0, im = 0;
		for (int i = 0; i < FFT; i++) {
			double a = -2 * M_PI * (double)((long)f * i % FFT) / FFT, c = cos(a), s = sin(a);
			re += in[2 * i] * c - in[2 * i + 1] * s; im += in[2 * i] * s + in[2 * i + 1] * c;
		}
		if (fabs(re - d[2 * f]) > 1e-6 || fabs(im - d[2 * f + 1]) > 1e-6) return no(b, FAILED, "frequency %d is wrong", f);
	}
	return OK;
}

static enum state divide_prepare(struct bench *b) { b->golden = 1234; return OK; }
static NOINLINE double root(double a) { double x = a; for (int i = 0; i < 32; i++) x = 0.5 * (x + a / x); return x; }	/* Newton's square root: each division needs the one before */
static void divide_run(struct bench *b) { for (uint64_t l = b->loops; l; l--) { double a = 1234.0 * 1234.0; __asm__ volatile("" : "+m"(a)); b->sum += (uint32_t)root(a); } }

/* ---- Branches ---- */

#define TURNS 4096
static enum state branch_prepare(struct bench *b)		/* a: random or not */
{
	unsigned char *m = b->p[0] = pages(b, TURNS);
	uint32_t s = 77, r = 0;
	for (int i = 0; i < TURNS; i++) m[i] = b->t->a ? rnd(&s) >> 13 & 1 : (i & 7) != 7;
	for (int i = 0; i < TURNS; i++) r = r * 3 + (m[i] ? 5u : 11u);
	b->golden = r;
	return OK;
}
static NOINLINE uint32_t turns(const unsigned char *m)
{
	uint32_t r = 0;
	for (int i = 0; i < TURNS; i++) {
		r = r * 3;
		if (m[i]) { r += 5; KEEP(m); } else { r += 11; __asm__ volatile("" : "+r"(r)); }	/* two ways that can't become one */
	}
	return r;
}
static void branch_run(struct bench *b) { for (uint64_t l = b->loops; l; l--) { const unsigned char *m = b->p[0]; HIDE(m); b->sum += turns(m); } }

/* A small interpreter, as every script language has: each step jumps to where the last one says. */
enum { ADD, XOR, SHL, SUB, MUL, NOT, ROT, END };
static enum state interpret_prepare(struct bench *b)
{
	unsigned char *m = b->p[0] = pages(b, 2 * TURNS);
	uint32_t s = 99, r = 1;
	for (int i = 0; i < TURNS; i++) { m[2 * i] = (unsigned char)(i == TURNS - 1 ? END : rnd(&s) >> 9 & 7); if (m[2 * i] == END && i < TURNS - 1) m[2 * i] = ADD; m[2 * i + 1] = (unsigned char)(rnd(&s) >> 7); }
	for (int i = 0; i < TURNS - 1; i++) {
		uint32_t k = m[2 * i + 1];
		r = m[2 * i] == ADD ? r + k : m[2 * i] == XOR ? r ^ k * 257 : m[2 * i] == SHL ? r << (k & 3) | 1 : m[2 * i] == SUB ? r - k : m[2 * i] == MUL ? r * (k | 1) : m[2 * i] == NOT ? ~r : r << 7 | r >> 25;
	}
	b->golden = r;
	return OK;
}
static NOINLINE uint32_t interpret(const unsigned char *m)
{
	static const void *const to[] = { &&add, &&xor, &&shl, &&sub, &&mul, &&not, &&rot, &&end };
	uint32_t r = 1, k;
#define NEXT do { k = m[1]; m += 2; goto *to[m[-2]]; } while (0)
	NEXT;
add:	r += k; NEXT;
xor:	r ^= k * 257; NEXT;
shl:	r = r << (k & 3) | 1; NEXT;
sub:	r -= k; NEXT;
mul:	r *= k | 1; NEXT;
not:	r = ~r; NEXT;
rot:	r = r << 7 | r >> 25; NEXT;
end:	return r;
}
static void interpret_run(struct bench *b) { for (uint64_t l = b->loops; l; l--) { const unsigned char *m = b->p[0]; HIDE(m); b->sum += interpret(m); } }

/* ---- Packing: the scheme of LZ4's blocks (a length, letters as they are, how far back to copy from), written for this. ---- */

#define TEXT 65536
static size_t words(unsigned char *t, size_t n)			/* text of a sort: 200 made-up words, the frequent ones more often */
{
	uint32_t s = 1234;
	char w[200][12];
	for (int i = 0; i < 200; i++) { int c = 2 + (int)(rnd(&s) % 8); for (int k = 0; k < c; k++) w[i][k] = (char)('a' + rnd(&s) % 26); w[i][c] = 0; }
	size_t at = 0;
	while (at < n) {
		uint32_t r = rnd(&s) % 200, q = rnd(&s) % 200;
		for (const char *c = w[r * q / 200]; *c && at < n;) t[at++] = (unsigned char)*c++;
		if (at < n) t[at++] = rnd(&s) % 12 ? ' ' : '\n';
	}
	return n;
}
static uint32_t four(const unsigned char *p) { uint32_t x; __builtin_memcpy(&x, p, 4); return x; }
static uint32_t spot(const unsigned char *p) { return ((uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24) * 2654435761u >> 20; }	/* the same on every Mac, so the packed bytes are too */
static unsigned char *length(unsigned char *o, size_t n) { for (; n >= 255; n -= 255) *o++ = 255; *o++ = (unsigned char)n; return o; }

static NOINLINE size_t squeeze(const unsigned char *in, size_t n, unsigned char *out, uint16_t *table)
{
	const unsigned char *p = in, *from = in, *end = in + n, *last = end - 12;
	unsigned char *o = out;
	for (int i = 0; i < 4096; i++) { table[i] = 0; KEEP(table); }
	p++;
	while (p < last) {
		uint32_t h = spot(p);
		const unsigned char *q = in + table[h];
		table[h] = (uint16_t)(p - in);
		if (q >= p || four(q) != four(p)) { p++; continue; }
		size_t lit = (size_t)(p - from), m = 4;
		while (p + m < end - 5 && q[m] == p[m]) m++;
		*o++ = (unsigned char)((lit < 15 ? lit : 15) << 4 | (m - 4 < 15 ? m - 4 : 15));
		if (lit >= 15) o = length(o, lit - 15);
		for (size_t i = 0; i < lit; i++) o[i] = from[i];
		o += lit;
		*o++ = (unsigned char)(p - q); *o++ = (unsigned char)((p - q) >> 8);
		if (m - 4 >= 15) o = length(o, m - 4 - 15);
		from = p += m;
	}
	size_t lit = (size_t)(end - from);
	*o++ = (unsigned char)((lit < 15 ? lit : 15) << 4);
	if (lit >= 15) o = length(o, lit - 15);
	for (size_t i = 0; i < lit; i++) o[i] = from[i];
	return (size_t)(o + lit - out);
}

static NOINLINE size_t expand(const unsigned char *in, size_t n, unsigned char *out)
{
	const unsigned char *end = in + n;
	unsigned char *o = out;
	while (in < end) {
		size_t lit = *in >> 4, m = *in++ & 15;
		if (lit == 15) { unsigned char c; do lit += c = *in++; while (c == 255); }
		for (size_t i = 0; i < lit; i++) o[i] = in[i];
		o += lit; in += lit;
		if (in >= end) break;
		size_t back = in[0] | (size_t)in[1] << 8;
		in += 2;
		if (m == 15) { unsigned char c; do m += c = *in++; while (c == 255); }
		for (m += 4; m; m--, o++) *o = o[-(long)back];
	}
	return (size_t)(o - out);
}

static enum state pack_prepare(struct bench *b)
{
	unsigned char *t = b->p[0] = pages(b, TEXT);
	b->p[1] = pages(b, TEXT * 2); b->p[2] = pages(b, TEXT); b->p[3] = pages(b, 8192);
	words(t, TEXT);
	b->n[0] = squeeze(t, TEXT, b->p[1], b->p[3]);
	b->golden = b->t->a ? TEXT : (uint32_t)b->n[0];
	/* the packed bytes themselves, the same on every processor: tests/golden.py unpacks and adds them up */
	if (b->n[0] != 30730 || crc32_of(b->p[1], b->n[0]) != 0xe465b805u) return no(b, FAILED, "packed to %lu bytes, checksum %08x: that's wrong", (unsigned long)b->n[0], (unsigned)crc32_of(b->p[1], b->n[0]));
	return OK;
}
static void pack_run(struct bench *b)
{
	for (uint64_t l = b->loops; l; l--) {
		const unsigned char *t = b->t->a ? b->p[1] : b->p[0];
		HIDE(t);
		b->sum += (uint32_t)(b->t->a ? expand(t, b->n[0], b->p[2]) : squeeze(t, TEXT, b->p[1], b->p[3]));
	}
}
static enum state pack_check(struct bench *b)
{
	if (b->sum != (uint32_t)b->done * b->golden) return no(b, FAILED, "the wrong length came out");
	if (!b->t->a) expand(b->p[1], b->n[0], b->p[2]);
	return same(b->p[0], b->p[2], TEXT) ? OK : no(b, FAILED, "what was unpacked isn't what was packed");
}

/* ---- Checksums ---- */

static const uint32_t K256[64] = {
	0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
	0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
	0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
	0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2 };
#define R(x, n) ((x) >> (n) | (x) << (32 - (n)))
#define HASH 4096
static NOINLINE uint32_t sha256(const unsigned char *m)		/* of 4096 bytes: 64 blocks, and the one that ends it */
{
	uint32_t h[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 }, w[64];
	for (int n = 0; n <= HASH / 64; n++, m += 64) {
		if (n < HASH / 64) for (int i = 0; i < 16; i++) w[i] = (uint32_t)m[4 * i] << 24 | (uint32_t)m[4 * i + 1] << 16 | (uint32_t)m[4 * i + 2] << 8 | m[4 * i + 3];
		else for (int i = 0; i < 16; i++) w[i] = i == 0 ? 0x80000000u : i == 15 ? HASH * 8 : 0;
		for (int i = 16; i < 64; i++) w[i] = w[i - 16] + (R(w[i - 15], 7) ^ R(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] + (R(w[i - 2], 17) ^ R(w[i - 2], 19) ^ w[i - 2] >> 10);
		uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], k = h[7];
		for (int i = 0; i < 64; i++) {
			uint32_t t = k + (R(e, 6) ^ R(e, 11) ^ R(e, 25)) + ((e & f) ^ (~e & g)) + K256[i] + w[i], u = (R(a, 2) ^ R(a, 13) ^ R(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
			k = g; g = f; f = e; e = d + t; d = c; c = b; b = a; a = t + u;
		}
		h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += k;
	}
	return h[0] ^ h[7];
}
static uint32_t crc_table[256];
static NOINLINE uint32_t crc(const unsigned char *m)
{
	uint32_t r = ~0u;
	for (int i = 0; i < HASH; i++) r = r >> 8 ^ crc_table[(r ^ m[i]) & 255];
	return ~r;
}
static enum state hash_prepare(struct bench *b)
{
	for (uint32_t i = 0; i < 256; i++) { uint32_t r = i; for (int k = 0; k < 8; k++) r = r >> 1 ^ (0xedb88320u & -(r & 1)); crc_table[i] = r; }
	b->p[0] = pages(b, HASH);
	fill_random(b->p[0], HASH, 53);
	b->golden = b->t->a ? 0x55f85c0eu : 0xdc4133e6u;		/* from tests/golden.py: Python's hashlib and zlib */
	return OK;
}
static void hash_run(struct bench *b) { for (uint64_t l = b->loops; l; l--) { const unsigned char *m = b->p[0]; HIDE(m); b->sum += b->t->a ? sha256(m) : crc(m); } }

/* ---- Every processor at once: the same work as one of the tests above, on each, from a common start to the last one's end. ---- */

struct share { struct bench b; pthread_t t; int cpu; pthread_barrier_t *go; struct bench *whole; };
static const struct test *part(const struct test *t) { return t->a < 0 ? &cpu_tests[-t->a - 1] : NULL; }
static void *shared(void *p)
{
	struct share *s = p;
	cpu_set_t c;
	CPU_ZERO(&c); CPU_SET(s->cpu, &c);
	sched_setaffinity(0, sizeof c, &c);
	for (;;) {
		pthread_barrier_wait(s->go);
		s->b.loops = s->whole->loops;
		s->b.t->run(&s->b);
		s->b.done += s->b.loops;
		pthread_barrier_wait(s->go);
	}
	return NULL;
}
static enum state all_prepare(struct bench *b)
{
	cpu_set_t c;
	static pthread_barrier_t go;
	int n = cpus(), k = 0;
	struct share *s = calloc((size_t)n, sizeof *s);
	const struct test *t = part(b->t);
	sched_getaffinity(0, sizeof c, &c);
	pthread_barrier_init(&go, NULL, (unsigned)n + 1);
	for (int i = 0; i < CPU_SETSIZE && k < n; i++) {
		if (!CPU_ISSET(i, &c)) continue;
		s[k].b = *b; s[k].b.t = t; s[k].cpu = i; s[k].go = &go; s[k].whole = b;
		if (t->prepare(&s[k].b) != OK) return no(b, FAILED, "%.150s", s[k].b.why);
		b->seed = s[k].b.seed;
		if (pthread_create(&s[k].t, NULL, shared, &s[k])) return no(b, SKIPPED, "no more threads");
		k++;
	}
	b->p[0] = s; b->p[1] = &go; b->n[0] = (size_t)n;
	return OK;
}
static void all_run(struct bench *b)
{
	pthread_barrier_wait(b->p[1]);
	uint64_t t = ticks();
	pthread_barrier_wait(b->p[1]);
	b->own_ns = ticks_ns(ticks() - t) / (double)b->n[0];		/* so many times the work */
}
static enum state all_check(struct bench *b)
{
	struct share *s = b->p[0];
	for (size_t i = 0; i < b->n[0]; i++) if (s[i].b.sum != (uint32_t)s[i].b.done * s[i].b.golden) return no(b, FAILED, "processor %d's work came out wrong", s[i].cpu);
	return OK;
}

#define WORK(n, title, unit, amount, f, a, prep, run, check) { "cpu." n, "processor", title, unit, amount, (f) | BUSY, a, 0, 0, prep, run, check, NULL }
#define EVERY(n, title, unit, amount, which) { "cpu.all." n, "processor", title, unit, amount, ALLCPUS, -(which) - 1, 0, 0, all_prepare, all_run, all_check, NULL }

const struct test cpu_tests[] = {
	/* the first two are also what "every processor" does: their places count */
	WORK("int.sort", "Sorting numbers", MOPS, SORT, QUICK, 0, sort_prepare, sort_run, NULL),
	WORK("fp.matrix", "Multiplying matrices", MOPS, 2.0 * MAT * MAT * MAT, QUICK, 0, matrix_prepare, matrix_run, NULL),
	WORK("int.mix", "Whole numbers, one step after another", MOPS, STEPS, QUICK, 0, mix_prepare, mix_run, NULL),
	WORK("int.sieve", "Finding primes", MOPS, SIEVE, 0, 0, sieve_prepare, sieve_run, NULL),
	WORK("int.divide", "Dividing whole numbers", NS, 44, 0, 0, gcd_prepare, gcd_run, NULL),
	WORK("fp.fft", "A Fourier transform", MOPS, 5.0 * FFT * 10, QUICK, 0, fft_prepare, fft_run, fft_check),
	WORK("fp.divide", "Dividing numbers with a point", NS, 32, 0, 0, divide_prepare, divide_run, NULL),
	WORK("branch.steady", "Branches it can foresee", NS, TURNS, 0, 0, branch_prepare, branch_run, NULL),
	WORK("branch.random", "Branches it can't foresee", NS, TURNS, QUICK, 1, branch_prepare, branch_run, NULL),
	WORK("branch.interpret", "A small interpreter", NS, TURNS, QUICK, 0, interpret_prepare, interpret_run, NULL),
	WORK("pack.squeeze", "Packing text", MBS, TEXT, QUICK, 0, pack_prepare, pack_run, pack_check),
	WORK("pack.expand", "Unpacking it", MBS, TEXT, QUICK, 1, pack_prepare, pack_run, pack_check),
	WORK("hash.crc32", "A CRC", MBS, HASH, 0, 0, hash_prepare, hash_run, NULL),
	WORK("hash.sha256", "SHA-256", MBS, HASH, QUICK, 1, hash_prepare, hash_run, NULL),
	EVERY("sort", "Every processor sorting", MOPS, SORT, 0),
	EVERY("matrix", "Every processor multiplying matrices", MOPS, 2.0 * MAT * MAT * MAT, 1),
	{ 0 }
};
