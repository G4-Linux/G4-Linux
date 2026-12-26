/* SPDX-License-Identifier: GPL-2.0-or-later */
/* gmp-same OLD.so NEW.so [MILLIONS]: do GMP's functions for short numbers give the same with our change as without it? mpn_cnd_add_n,
 * mpn_cnd_sub_n, mpn_add_n, mpn_sub_n, mpn_mul_1, mpn_addmul_1, mpn_submul_1, mpn_mul_basecase, mpn_sqr_basecase, mpn_mul_n and mpn_sqr,
 * 1 to 70 limbs, in place too, with limbs that are mostly 0, all ones, 1, all ones but one, or the top bit alone: where carries go furthest.
 * Every result limb, every carry and every byte around the result is compared.
 * Then CND millions (default 10) of additions under a condition and as many subtractions each of 8, 12, 17 and 64 limbs.
 * Then SIZES millions (default 10) of products each of 8, 12 and 16 limbs, and as many squares, with numbers whose carries run through all limbs, a
 * third of the products of a number with itself (the one overlap GMP allows); and numbers and results against unmapped pages on both sides.
 * On the Mac, or with the disc's compiler and QEMU_CPU=7447a: gcc -O2 -o gmp-same scripts/tests/gmp-same.c -ldl */
#include <dlfcn.h>
#include <signal.h>
#include <sys/mman.h>
#include <unistd.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint32_t limb;
struct lib {
	limb (*cadd)(limb, limb *, const limb *, const limb *, long), (*csub)(limb, limb *, const limb *, const limb *, long);
	limb (*add)(limb *, const limb *, const limb *, long), (*sub)(limb *, const limb *, const limb *, long);
	limb (*mul1)(limb *, const limb *, long, limb), (*addmul1)(limb *, const limb *, long, limb), (*submul1)(limb *, const limb *, long, limb);
	void (*mulb)(limb *, const limb *, long, const limb *, long), (*sqrb)(limb *, const limb *, long), (*muln)(limb *, const limb *, const limb *, long), (*sqr)(limb *, const limb *, long);
} L[2];
static void *sym(void *h, const char *n) { void *p = dlsym(h, n); if (!p) { printf("no %s\n", n); exit(2); } return p; }
static void load(struct lib *l, const char *f)
{
	void *h = dlopen(f, RTLD_NOW | RTLD_LOCAL); if (!h) { puts(dlerror()); exit(2); }
	l->cadd = sym(h, "__gmpn_cnd_add_n"); l->csub = sym(h, "__gmpn_cnd_sub_n"); l->add = sym(h, "__gmpn_add_n"); l->sub = sym(h, "__gmpn_sub_n");
	l->mul1 = sym(h, "__gmpn_mul_1"); l->addmul1 = sym(h, "__gmpn_addmul_1"); l->submul1 = sym(h, "__gmpn_submul_1");
	l->mulb = sym(h, "__gmpn_mul_basecase"); l->sqrb = sym(h, "__gmpn_sqr_basecase"); l->muln = sym(h, "__gmpn_mul_n"); l->sqr = sym(h, "__gmpn_sqr");
}
static uint64_t s = 88172645463325252ull; static uint32_t rnd(void) { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s >> 32; }
static limb one(int how)
{
	switch (how) {
	case 0: return rnd();
	default: { uint32_t r = rnd() % 16; return r < 5 ? 0 : r < 10 ? ~(limb)0 : r == 10 ? 1 : r == 11 ? ~(limb)1 : r == 12 ? 0x80000000u : r == 13 ? 0x7fffffffu : r == 14 ? rnd() : ~(limb)0 - (rnd() & 7); }
	}
}
static void fill(limb *p, long n, int how) { for (long i = 0; i < n; i++) p[i] = one(how); }
/* a number whose carries go far: all ones, all ones but a little, zeros with ones, the top bits alone, or random */
static void far(limb *p, long n)
{
	uint32_t k = rnd() % 8;
	for (long i = 0; i < n; i++) switch (k) {
		case 0: p[i] = ~(limb)0; break;
		case 1: p[i] = rnd() % 5 ? ~(limb)0 : ~(limb)0 - (rnd() & 0xff); break;
		case 2: p[i] = rnd() % 2 ? ~(limb)0 : 0; break;
		case 3: p[i] = rnd() % 3 ? 0xffff0000u | (rnd() >> 16) : rnd(); break;
		case 4: p[i] = 0x80000000u >> (rnd() % 3); break;
		case 5: p[i] = i == n - 1 ? 1 : ~(limb)0; break;
		default: p[i] = rnd(); break;
	}
}
/* CND million additions and as many subtractions under a condition for each size that the elliptic curves have (and 64 limbs), with carries that go far */
static long cnds(long many)
{
	long bad = 0; static limb a[64], b[64], r[2][72], ret[2]; static const int ns[] = {8, 12, 17, 64};
	for (int q = 0; q < 4; q++) { int n = ns[q]; long wrong = 0;
		for (long i = 0; i < 2 * many; i++) {
			int sub = i & 1, place = rnd() % 4; limb cnd = rnd() % 2 ? 1u << (rnd() % 32) : 0; if (rnd() % 4 == 0 && cnd) cnd = rnd() | 1; if (i % 64 < 2) { far(a, n); far(b, n); } else { a[rnd() % n] = one(1); b[rnd() % n] = one(1); if (rnd() % 8 == 0) for (int j = 0; j < n; j++) b[j] = ~a[j]; }
			for (int k = 0; k < 2; k++) { limb *d = r[k] + 4; for (int j = 0; j < n + 8; j++) r[k][j] = 0x5a5a5a5au + j; const limb *u = place == 1 ? d : a, *w = place == 2 ? d : b; if (u == d) memcpy(d, a, 4 * n); if (w == d) memcpy(d, b, 4 * n);
				ret[k] = (sub ? L[k].csub : L[k].cadd)(cnd, d, u, w, n); }
			if (ret[0] != ret[1] || memcmp(r[0], r[1], 4 * (n + 8))) { if (wrong++ < 5) printf("WRONG %s of %d limbs, cnd %08x\n", sub ? "cnd_sub_n" : "cnd_add_n", n, (unsigned)cnd); }
		}
		printf("%d limbs: %ld additions and as many subtractions under a condition, %ld differ\n", n, many, wrong); bad += wrong; fflush(stdout);
	}
	return bad;
}
static void outside(int sig) { (void)sig; static const char m[] = "WRONG: a read or write outside the numbers (an unmapped page)\n"; if (write(1, m, sizeof m - 1)) {} _exit(1); }
static long sizes(long many)
{
	long bad = 0; static limb a[16], b[16], r[2][40]; static const int ns[] = {8, 12, 16};
	for (int q = 0; q < 3; q++) { int n = ns[q]; long wrong = 0;
		for (long i = 0; i < many; i++) {
			int sq = i & 1, same = !sq && rnd() % 3 == 0; far(a, n); if (same) memcpy(b, a, sizeof a); else far(b, n);
			for (int k = 0; k < 2; k++) { for (int j = 0; j < 40; j++) r[k][j] = 0x5a5a5a5au + j; if (sq) L[k].sqrb(r[k] + 4, a, n); else L[k].mulb(r[k] + 4, a, n, same ? a : b, n); }
			if (memcmp(r[0], r[1], sizeof r[0])) { if (wrong++ < 5) printf("WRONG %s of %d limbs%s\n", sq ? "sqr_basecase" : "mul_basecase", n, same ? ", a number with itself" : ""); }
		}
		printf("%d limbs: %ld products and squares, %ld differ\n", n, many, wrong); bad += wrong;
	}
	/* against unmapped pages: each number and the result at the very start and at the very end of a page */
	long pg = sysconf(_SC_PAGESIZE); char *m = mmap(NULL, 3 * pg, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); if (m == MAP_FAILED) { puts("WRONG: no memory"); return 1; }
	mprotect(m, pg, PROT_NONE); mprotect(m + 2 * pg, pg, PROT_NONE); signal(SIGSEGV, outside); signal(SIGBUS, outside); long cases = 0;
	limb *start = (limb *)(m + pg), *end = (limb *)(m + 2 * pg);
	/* (each of the two numbers and the result at the page's start and at its end; the third thing in the middle) */
	static const char at[6][3] = {{'S', 'E', 'M'}, {'E', 'S', 'M'}, {'S', 'M', 'E'}, {'E', 'M', 'S'}, {'M', 'S', 'E'}, {'M', 'E', 'S'}};
	long P = pg / sizeof(limb);
	for (int q = 0; q < 3; q++) for (int where = 0; where < 6; where++) for (int t = 0; t < 200; t++) { int n = ns[q];
#define PLACE(c, len) ((c) == 'S' ? start : (c) == 'E' ? end - (len) : start + P / 2)
		limb *ua = PLACE(at[where][0], n), *ub = PLACE(at[where][1], n), *rr = PLACE(at[where][2], 2 * n); (void)P;
		far(ua, n); far(ub, n); limb want[32], got[32];
		for (int k = 0; k < 2; k++) { if (t & 1) L[k].sqrb(rr, ua, n); else L[k].mulb(rr, ua, n, ub, n); memcpy(k ? got : want, rr, 8 * n); }
		cases++; if (memcmp(want, got, 8 * n)) { if (bad++ < 25) printf("WRONG at a page's edge, %d limbs, case %d\n", n, where); }
	}
	printf("at the edges of unmapped pages: %ld cases, all inside%s\n", cases, bad ? "" : ", the same"); munmap(m, 3 * pg); return bad;
}
#define N 70
#define PAD 4
int main(int c, char **v)
{
	if (c < 3) { fprintf(stderr, "gmp-same OLD.so NEW.so [MILLIONS]\n"); return 2; }
	load(&L[0], v[1]); load(&L[1], v[2]); long many = (c > 3 ? atof(v[3]) : 1) * 1e6, cases = 0, bad = 0; const char *names[] = { "cnd_add_n", "cnd_sub_n", "add_n", "sub_n", "mul_1", "addmul_1", "submul_1", "mul_basecase", "sqr_basecase", "mul_n", "sqr" };
	static limb A[N + 4] __attribute__((aligned(16))), B[N + 4] __attribute__((aligned(16))), r[2][2 * N + 2 * PAD + 4] __attribute__((aligned(16))), ret[2];
	for (long i = 0; i < many; i++) {
		int f = rnd() % 11, how = rnd() % 4 != 0, place = rnd() % 3; long n = 1 + rnd() % (rnd() % 4 ? 16 : N), m = 1 + rnd() % n; limb cnd = rnd() % 3 == 0 ? 0 : rnd() % 2 ? 1 : rnd() | 1u << (rnd() % 32), x = one(how);
		if (f >= 7 && n > 40) n = 1 + n % 40;
		if (f == 8 && n > 20) n = 1 + n % 20;   /* sqr_basecase is for fewer limbs than SQR_TOOM2_THRESHOLD */
		if (m > n || rnd() % 3 == 0) m = n;
		limb *a = A + rnd() % 4, *b = B + rnd() % 4; long from = PAD + rnd() % 4;      /* every place in a vector */
		fill(a, n, how); fill(b, n, how); fill(r[0], 2 * N + 2 * PAD + 4, how); memcpy(r[1], r[0], sizeof r[0]);
		for (int k = 0; k < 2; k++) {
			limb *d = r[k] + from; const limb *u = place == 1 && f < 7 ? d : a, *w = place == 2 && f < 4 ? d : b;
			if (u == d) memcpy(d, a, n * sizeof *d); if (w == d) memcpy(d, b, n * sizeof *d);
			switch (f) {
			case 0: ret[k] = L[k].cadd(cnd, d, u, w, n); break;
			case 1: ret[k] = L[k].csub(cnd, d, u, w, n); break;
			case 2: ret[k] = L[k].add(d, u, w, n); break;
			case 3: ret[k] = L[k].sub(d, u, w, n); break;
			case 4: ret[k] = L[k].mul1(d, u, n, x); break;
			case 5: ret[k] = L[k].addmul1(d, u, n, x); break;
			case 6: ret[k] = L[k].submul1(d, u, n, x); break;
			case 7: ret[k] = 0; L[k].mulb(d, a, n, b, m); break;
			case 8: ret[k] = 0; L[k].sqrb(d, a, n); break;
			case 9: ret[k] = 0; L[k].muln(d, a, b, n); break;
			case 10: ret[k] = 0; L[k].sqr(d, a, n); break;
			}
		}
		cases++;
		if (ret[0] != ret[1] || memcmp(r[0], r[1], sizeof r[0])) { if (bad++ < 20) printf("WRONG %s, %ld limbs (%ld), kind %d, place %d, cnd %08x\n", names[f], n, m, how, place, (unsigned)cnd); }
	}
	printf("%ld cases, %ld differ\n", cases, bad);
	const char *g = getenv("CND"); bad += cnds((g ? atof(g) : 10) * 1e6);
	const char *e = getenv("SIZES"); bad += sizes((e ? atof(e) : 10) * 1e6);
	return bad != 0;
}
