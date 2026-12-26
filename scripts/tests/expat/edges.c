/* SPDX-License-Identifier: GPL-2.0-or-later */
/* For expat-less-work.sh: expat's limit for growth, exactly at its edges. Built from expat's own source (xmlparse.c is included, so that its counters can
 * be set), once as it is and once with the patch. "edges function": the function that decides, with totals one byte below, at and above each threshold,
 * factors one step below, at and above each maximum, and sums that no longer fit 64 bits, against the same rule written here once more. "edges
 * documents": whole documents by the public functions, with every threshold up to 4,000 bytes, and around the 8 MB that apply unless a program asks for others. */
#include "xmlparse.c"
#include <math.h>
#include <stdio.h>
typedef unsigned long long u64;
static unsigned long tried, allowed, wrong, below, at, wraps;

static void one(XML_Parser p, u64 direct, u64 indirect, u64 extra, u64 threshold, float most)
{
	p->m_accounting.countBytesDirect = direct; p->m_accounting.countBytesIndirect = indirect;
	p->m_accounting.activationThresholdBytes = threshold; p->m_accounting.maximumAmplificationFactor = most;
	int r = accountingCurrentAmplificationTolerated(p, extra);
	u64 out = direct + indirect, all; if (__builtin_add_overflow(out, extra, &all)) { all = ~0ull; wraps++; }      /* (as expat: only the last sum is checked) */
	volatile float a = (float)indirect, b = (float)extra, ind = a + b, d = (float)(direct ? direct : 22), sum = d + ind, factor = sum / d;
	int want = all < threshold || factor <= most;
	tried++; allowed += r != 0; below += threshold && all == threshold - 1; at += all == threshold;
	if (r != want && wrong++ < 5) printf("WRONG: direct %llu indirect %llu extra %llu threshold %llu most %a: %d\n", direct, indirect, extra, threshold, most, r);
	if (p->m_accounting.countBytesDirect != direct || p->m_accounting.countBytesIndirect != indirect) wrong++;
	printf("%d", r);
}

static void function(void)
{
	static const u64 T[] = { 0, 1, 2, 22, 1000, 8388607, 8388608, 8388609, 1 << 24, (1 << 24) + 1, 0xffffffffull, 0x100000000ull, 1ull << 53, (1ull << 53) + 1, 1ull << 63, ~0ull - 1, ~0ull };
	static const u64 D[] = { 0, 1, 21, 22, 23, 1000, 83886, 83887, 8388608, 0xffffffffull, 1ull << 40, 1ull << 63 };
	static const float M[] = { 1.0f, 1.5f, 3.0f, 100.0f, 1e6f, INFINITY };
	XML_Parser p = XML_ParserCreate(NULL);
	/* totals beside each threshold, all in what's counted, all in what's still to come, and half in each */
	for (size_t t = 0; t < sizeof T / sizeof *T; t++) for (size_t d = 0; d < sizeof D / sizeof *D; d++) for (int k = -2; k <= 2; k++) {
		u64 total = T[t] + k; if (total < D[d]) continue;
		u64 rest = total - D[d];
		for (size_t m = 0; m < sizeof M / sizeof *M; m++) { one(p, D[d], rest, 0, T[t], M[m]); one(p, D[d], 0, rest, T[t], M[m]); one(p, D[d], rest / 2, rest - rest / 2, T[t], M[m]); }
	}
	/* factors beside each maximum, some bytes and some steps of a float away, with the threshold just reached, just not, and far off */
	for (size_t d = 0; d < sizeof D / sizeof *D; d++) for (size_t m = 0; m + 1 < sizeof M / sizeof *M; m++) for (int k = -3; k <= 3; k++) {
		u64 base = D[d] ? D[d] : 22; long double want = (long double)base * ((long double)M[m] - 1) + k;
		if (want < 0 || want > 1.8e19L) continue;
		u64 ind = (u64)want, total = D[d] + ind; float up = nextafterf(M[m], INFINITY), down = nextafterf(M[m], 0);
		for (int e = 0; e < 2; e++) for (int j = -1; j <= 1; j++) { u64 i = e ? 0 : ind, x = e ? ind : 0; one(p, D[d], i, x, total + j, M[m]); one(p, D[d], i, x, total + j, up); one(p, D[d], i, x, total + j, down); }
	}
	/* sums that no longer fit */
	for (size_t t = 0; t < sizeof T / sizeof *T; t++) for (size_t d = 0; d < sizeof D / sizeof *D; d++) for (size_t m = 0; m < sizeof M / sizeof *M; m++) for (u64 k = 0; k < 4; k++) {
		one(p, D[d], 5, ~0ull - k, T[t], M[m]); one(p, D[d], 5, ~0ull - D[d] - 5 - k, T[t], M[m]); one(p, D[d], 5, ~0ull - D[d] - 5 + k, T[t], M[m]); one(p, D[d], ~0ull - k, k, T[t], M[m]);
	}
	printf("\n"); XML_ParserFree(p);
	fprintf(stderr, "%lu questions (%lu one byte below the threshold, %lu exactly at it, %lu sums that don't fit): %lu allowed, %lu not; %lu wrong\n", tried, below, at, wraps, allowed, tried - allowed, wrong);
}

static int parse(const char *s, size_t n, size_t piece, long long threshold, float most)
{
	XML_Parser p = XML_ParserCreate(NULL); enum XML_Status r = XML_STATUS_OK; XML_SetHashSalt(p, 77);
	if (threshold >= 0) XML_SetBillionLaughsAttackProtectionActivationThreshold(p, threshold);
	if (most > 0) XML_SetBillionLaughsAttackProtectionMaximumAmplification(p, most);
	for (size_t i = 0; i < n && r == XML_STATUS_OK; i += piece) r = XML_Parse(p, s + i, n - i < piece ? n - i : piece, i + piece >= n);
	int e = XML_GetErrorCode(p); printf("%d %ld\n", e, (long)XML_GetCurrentByteIndex(p)); XML_ParserFree(p); return e;
}

static void documents(int around)      /* (the edge is at 926 letters) */
{
	static char s[200000]; unsigned long ok = 0, limit = 0, other = 0;
	size_t n = sprintf(s, "<!DOCTYPE r [<!ENTITY a 'aaaaaaaaaaaaaaaaaaaa'><!ENTITY b '&a;&a;&a;&a;&a;&a;&a;&a;&a;&a;'>]><r>&b;&b;&b;&b;&b;&b;&b;</r>");
	for (int t = 0; t <= 4000; t++) for (int m = 0; m < 3; m++) { int e = parse(s, n, m == 2 ? 7 : n, t, m == 1 ? 12.0f : 1.0f); if (e == 0) ok++; else if (e == XML_ERROR_AMPLIFICATION_LIMIT_BREACH) limit++; else other++; }
	fprintf(stderr, "every threshold up to 4,000 bytes: %lu documents go through, %lu grow too much, %lu end otherwise\n", ok, limit, other); if (!ok || !limit || other) wrong++;
	/* 8 MB, unless a program asks for others: 144 entities make nearly all of it, single letters what's missing, one more in each document */
	ok = limit = other = 0;
	for (int k = 926 - around; k < 926 + around; k++) {
		n = sprintf(s, "<!DOCTYPE r [<!ENTITY a '"); memset(s + n, 'a', 1000); n += 1000; n += sprintf(s + n, "'><!ENTITY b '"); for (int i = 0; i < 100; i++) n += sprintf(s + n, "&a;");
		n += sprintf(s + n, "'>]><r>"); for (int i = 0; i < 83; i++) n += sprintf(s + n, "&b;"); for (int i = 0; i < 61; i++) n += sprintf(s + n, "&a;");
		memset(s + n, 'x', k); n += k; n += sprintf(s + n, "</r>"); int e = parse(s, n, n, -1, 0); if (e == 0) ok++; else if (e == XML_ERROR_AMPLIFICATION_LIMIT_BREACH) limit++; else other++;
	}
	fprintf(stderr, "beside 8 MB: %lu documents go through, %lu grow too much, %lu end otherwise\n", ok, limit, other); if (!ok || !limit || other) wrong++;
}

int main(int argc, char **argv) { if (argc > 1 && !strcmp(argv[1], "documents")) documents(argc > 2 ? atoi(argv[2]) : 200); else function(); return wrong != 0; }
