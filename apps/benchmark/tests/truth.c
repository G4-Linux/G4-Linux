/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Does g4-bench tell the truth about samples whose truth is known? Made-up results, thousands of them: with no
 * difference, with one of 5%, with noise that could hide or imitate one. Plus the arithmetic against a table of
 * Student's t, the JSON reader against damaged files, and what's taken out of the kernel's command line.
 * Needs no Linux and no Mac: it builds from stats.c, json.c, report.c and private.c alone. */
#define _GNU_SOURCE
#include "../bench.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* engine.c's and clock.c's part of what report.c needs */
const char *const units[] = { "ns", "us", "ms", "MB/s", "Mop/s", "a second" };
int unit_better(enum unit u) { return u == NS || u == US || u == MS ? LOWER : HIGHER; }
const char *const groups[] = { "processor", "memory", "kernel", "disk", "graphics", NULL };
const char *const group_titles[] = { "Processor", "Memory", "Kernel", "Disk", "Graphics" };
double timebase_hz = 1e9, timebase_off;
int clock_is_timebase;

static int bad, checks;
#define CHECK(x, ...) do { checks++; if (!(x)) { bad++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static uint64_t state = 88172645463325252ull;
static double uniform(void) { state ^= state << 13; state ^= state >> 7; state ^= state << 17; return ((double)(state >> 11) + 0.5) / 9007199254740992.0; }
static double normal(void) { return sqrt(-2 * log(uniform())) * cos(6.283185307179586 * uniform()); }

/* One round's median: a Mac in this round is off by `between`, each sample by `within`, and one sample in twenty is
 * disturbed and takes half as long again. */
static double round_of(double truth, double between, double within)
{
	double v[11], here = truth * exp(between * normal());
	for (int i = 0; i < 11; i++) v[i] = here * exp(within * normal()) * (uniform() < 0.05 ? 1.5 : 1);
	return median(v, 11);
}

static struct side make(int files, int rounds, double truth, double boot, double between, double within)
{
	struct side s = { files, calloc((size_t)files, sizeof(int)), calloc((size_t)files, sizeof(double *)) };
	for (int f = 0; f < files; f++) {
		double here = truth * exp(boot * normal());
		s.rounds[f] = rounds;
		s.medians[f] = calloc((size_t)rounds, sizeof(double));
		for (int i = 0; i < rounds; i++) s.medians[f][i] = round_of(here, between, within);
	}
	return s;
}

static void drop(struct side *s) { for (int f = 0; f < s->files; f++) free(s->medians[f]); free(s->medians); free(s->rounds); }

/* `times` comparisons of `tests` tests each, of which the first `moved` are really different: how many comparisons claim a
 * difference that isn't there, and how many of the real ones are found? By the rule compare() uses. */
static void trial(int times, int tests, int moved, double shift, int files, int rounds, double boot, double moves, double between, double least, double *wrong, double *found)
{
	int w = 0, f = 0;
	double *p = calloc((size_t)tests, sizeof *p), *t = calloc((size_t)tests, sizeof *t);
	char *real = calloc((size_t)tests, 1);
	for (int k = 0; k < times; k++) {
		for (int i = 0; i < tests; i++) {
			struct side a = make(files, rounds, 100, boot, between, 0.01), b = make(files, rounds, i < moved ? 100 * (1 + shift) : 100, boot, between, 0.01);
			struct change c;
			CHECK(change_between(&a, &b, tests, moves, &c), "not judged");
			p[i] = c.p; t[i] = c.times;
			drop(&a); drop(&b);
		}
		holm(p, tests, 0.05, real);
		int any = 0;
		for (int i = 0; i < tests; i++) {
			int claim = real[i] && fabs(log(t[i])) >= log1p(least);
			if (i < moved) f += claim && (t[i] > 1) == (shift > 0); else any |= claim;
		}
		w += any;
	}
	*wrong = (double)w / times;
	*found = moved ? (double)f / times / moved : 0;
	free(p); free(t); free(real);
}

/* What's promised is 5% at the most. A trial of n comparisons sees that give or take: three standard errors are allowed. */
/* "truth --short", for an emulator, which takes a hundred times as long over arithmetic: a twentieth of the made-up results. */
static int part = 1;
static int some(int n) { return n / part; }
static double limit(int n) { return 0.05 + 3 * sqrt(0.05 * 0.95 / n); }

/* ---- Whole files, through compare() itself ---- */

struct made { const char *name, *unit, *better, *state; double truth, between; int busy, slow; };		/* busy, slow: in how many rounds */

static void result(const char *path, const struct made *m, int n, int rounds, double shift, double boot)
{
	FILE *f = fopen(path, "w");
	fprintf(f, "{\"format\":\"g4-bench\",\"version\":1,\"program\":{\"version\":\"1.0\"},\"date\":\"2026-12-23T00:00:00Z\",\"run\":{\"rounds\":%d},\"mac\":{\"model\":\"PowerBook6,2\"},\"system\":{},\"conditions\":{},\"notes\":[],\"tests\":[", rounds);
	for (int i = 0; i < n; i++) {
		double here = m[i].truth * (1 + shift) * exp(boot * normal());
		fprintf(f, "%s{\"name\":\"%s\",\"group\":\"memory\",\"title\":\"%s\",\"unit\":\"%s\",\"better\":\"%s\",\"state\":\"%s\",\"median\":%g,\"rounds\":[", i ? "," : "", m[i].name, m[i].name, m[i].unit, m[i].better, m[i].state, here);
		for (int r = 0; r < rounds; r++) {
			double q = here * exp(m[i].between * normal()) * (r < m[i].busy || r < m[i].slow ? 2.4 : 1);		/* a disturbed round says nonsense, as real ones do */
			fprintf(f, "%s{\"mhz\":[%g,1000],\"other\":%g,\"samples\":[", r ? "," : "", r < m[i].slow ? 765.0 : r == 5 ? 1040 : 1000, r < m[i].busy ? 0.4 : 0.08);
			for (int k = 0; k < 9; k++) fprintf(f, "%s%.6g", k ? "," : "", q * exp(0.005 * normal()));
			fprintf(f, "]}");
		}
		fprintf(f, "]}");
	}
	fprintf(f, "]}\n");
	fclose(f);
}

static struct json *compared(char *a, char *b, double least)
{
	char out[] = "/tmp/g4-bench-truth.XXXXXX", why[100], *fa[] = { a }, *fb[] = { b };
	int fd = mkstemp(out), keep = dup(1);
	fflush(stdout);
	dup2(fd, 1);
	int e = compare(fa, 1, fb, 1, least, 1, 0);
	fflush(stdout);
	dup2(keep, 1);
	close(fd); close(keep);
	struct json *j = json_file(out, why, sizeof why);
	unlink(out);
	CHECK(!e && j, "compare: status %d, %s", e, j ? "" : why);
	return j;
}

static const char *verdict(const struct json *j, const char *name)
{
	const struct json *t = json_get(j, "tests");
	for (t = t ? t->child : NULL; t; t = t->next) if (!strcmp(json_str(t, "name", ""), name)) return json_str(t, "verdict", "");
	return "not there";
}

int main(int argc, char **argv)
{
	if (argc > 1 && !strcmp(argv[1], "--short")) part = 20;
	/* Student's t, from the usual tables (two-sided) */
	static const double table[][3] = { { 0.05, 1, 12.7062 }, { 0.05, 4, 2.77645 }, { 0.05, 8, 2.30600 }, { 0.05, 10, 2.22814 }, { 0.01, 8, 3.35539 }, { 0.001, 8, 5.04131 }, { 0.05, 30, 2.04227 }, { 0.05, 1e6, 1.95997 } };
	for (size_t i = 0; i < sizeof table / sizeof *table; i++) {
		double t = student_t(table[i][0], table[i][1]);
		CHECK(fabs(t / table[i][2] - 1) < 2e-5, "t(%g, %g) = %g, not %g", table[i][0], table[i][1], t, table[i][2]);
	}
	CHECK(student_p(0, 5) == 1 && student_p(INFINITY, 5) == 0, "p at its ends");
	/* The processor's clock, as a result has it and as it's written: with the top speed, and in results from before, which don't say it */
	static const struct { const char *mac, *written; double mhz; } clocks[] = {
		{ "{\"pvr\":\"80020101\",\"clock_mhz\":765,\"clock_top_mhz\":998.4,\"clock_measured_mhz\":996.6}", "1 GHz", 998.4 }, { "{\"pvr\":\"80020101\",\"clock_mhz\":765,\"clock_measured_mhz\":984.065}", "1 GHz", 998.44 },
		{ "{\"pvr\":\"80010201\",\"clock_top_mhz\":1333.33,\"clock_measured_mhz\":1331}", "1.33 GHz", 1333.33 }, { "{\"pvr\":\"80030102\",\"clock_top_mhz\":1499.9,\"clock_measured_mhz\":749}", "1.5 GHz", 1499.9 },
		{ "{\"clock_top_mhz\":1666.6}", "1.67 GHz", 1666.6 }, { "{\"clock_top_mhz\":866.7}", "867 MHz", 866.7 }, { "{\"pvr\":null,\"clock_measured_mhz\":3000}", "3 GHz", 3000 }, { "{\"clock_top_mhz\":null,\"clock_measured_mhz\":null}", "0 MHz", 0 },
	};
	for (size_t i = 0; i < sizeof clocks / sizeof *clocks; i++) {
		char why[100], w[40];
		struct json *m = json_read(clocks[i].mac, strlen(clocks[i].mac), why, sizeof why);
		double v;
		int digits;
		const char *unit = clock_unit(mac_clock(m), &v, &digits);
		snprintf(w, sizeof w, "%.*f %s", digits, v, unit);
		CHECK(m && fabs(mac_clock(m) - clocks[i].mhz) < 0.05 && !strcmp(w, clocks[i].written), "%s: %.2f, %s", clocks[i].mac, mac_clock(m), w);
		json_free(m);
	}
	double v[] = { 5, 1, 9, 3, 100 }, w[] = { 4, 1, 3, 2 };
	CHECK(median(v, 5) == 5 && median(w, 4) == 2.5 && mad(v, 5) == 4, "median %g %g, mad %g", median(v, 5), median(w, 4), mad(v, 5));
	double hp[] = { 0.01, 0.04, 0.03, 0.005 };
	char hr[4];
	holm(hp, 4, 0.05, hr);
	CHECK(hr[0] && !hr[1] && !hr[2] && hr[3], "Holm: %d %d %d %d", hr[0], hr[1], hr[2], hr[3]);

	/* An interval that's said to hold the truth 95 times in 100: does it? */
	int in = 0;
	for (int k = 0; k < some(20000); k++) {
		double m[5];
		for (int i = 0; i < 5; i++) m[i] = 100 * exp(0.02 * normal());
		struct interval q = interval_of(m, 5);
		in += q.low <= 100 && q.high >= 100;
	}
	printf("the interval holds the truth in %.1f%% of %d\n", in * 100.0 / some(20000), some(20000));
	CHECK(part > 1 || (in > 18900 && in < 19300), "that isn't 95%%");

	double wrong, found;
	trial(some(400), 60, 0, 0, 1, 6, 0, 0, 0.01, 0, &wrong, &found);
	printf("quick runs, no difference, 60 tests: %.1f%% of 400 comparisons claim one anywhere\n", wrong * 100);
	CHECK(wrong <= limit(some(400)), "too many");
	trial(some(400), 60, 0, 0, 1, 6, 0, 0, 0.01, 0.02, &wrong, &found);
	printf("  and with the 2%% that compare asks for: %.1f%%\n", wrong * 100);
	CHECK(wrong <= limit(some(400)), "too many");
	trial(some(300), 60, 6, 0.05, 1, 6, 0, 0, 0.01, 0.02, &wrong, &found);
	printf("quick runs, 6 of 60 tests 5%% better: %.1f%% of those found, %.1f%% of comparisons claim a wrong one\n", found * 100, wrong * 100);
	CHECK(found > 0.9 && wrong <= 0.05, "not good enough");
	trial(some(100), 200, 10, 0.05, 1, 8, 0, 0, 0.01, 0.02, &wrong, &found);
	printf("full runs, 10 of 200 tests 5%% better: %.1f%% found, %.1f%% wrong\n", found * 100, wrong * 100);
	CHECK(found > 0.97 && wrong <= 0.05, "not good enough");
	trial(some(2000), 60, 0, 0, 1, 6, 0, 0, 0.10, 0.02, &wrong, &found);
	printf("very noisy (rounds 10%% apart), no difference: %.1f%% of %d comparisons claim one\n", wrong * 100, some(2000));
	CHECK(wrong <= limit(some(2000)), "noise was called a difference");
	trial(some(300), 60, 6, 0.05, 1, 6, 0, 0, 0.10, 0.02, &wrong, &found);
	printf("  and 5%% better in that noise: %.1f%% found (it can't be, and isn't claimed)\n", found * 100);
	CHECK(found < 0.05, "5%% can't be seen in that");
	trial(some(300), 60, 0, 0, 3, 6, 0.02, 0, 0.005, 0.02, &wrong, &found);
	printf("three files a side, starts of the Mac 2%% apart, no difference: %.1f%% claim one\n", wrong * 100);
	CHECK(wrong <= limit(some(300)), "too many");
	trial(some(100), 60, 6, 0.05, 3, 6, 0.002, 0, 0.01, 0.02, &wrong, &found);
	printf("three files a side, 5%% better: %.1f%% found, %.1f%% wrong\n", found * 100, wrong * 100);
	CHECK(found > 0.85 && wrong <= 0.05, "not good enough");
	/* Runs that differ by 2% where their own rounds agree within 0.3%: nothing in one run a side shows that. It has to be known (noise.c). */
	double blind;
	trial(some(300), 60, 0, 0, 1, 8, 0.02, 0, 0.003, 0.02, &blind, &found);
	trial(some(300), 60, 0, 0, 1, 8, 0.02, 0.02, 0.003, 0.02, &wrong, &found);
	printf("one file a side, runs 2%% apart, no difference: %.1f%% claim one, and %.1f%% if it isn't known that they are\n", wrong * 100, blind * 100);
	CHECK(wrong <= limit(some(300)) && blind > 0.9, "too many");
	trial(some(300), 60, 6, 0.25, 1, 8, 0.02, 0.02, 0.003, 0.02, &wrong, &found);
	printf("one file a side, runs 2%% apart and that is known, 25%% better: %.1f%% found, %.1f%% wrong\n", found * 100, wrong * 100);
	CHECK(found > 0.9 && wrong <= limit(some(300)), "not good enough");
	/* As it really is: how much a test moves isn't the same for all of them, and the table comes from a few runs (here the fewest: two), by the rule of tests/noise.py */
	for (int files = 1; files <= 3; files += 2) for (int moved = 0; moved <= 6; moved += 6) {
		int w = 0, f = 0;
		for (int k = 0; k < some(400); k++) {
			double real[60], own[60], p[60], t[60], all = 0;
			char is[60];
			for (int i = 0; i < 60; i++) { real[i] = 0.005 * exp(0.7 * normal()); own[i] = fabs(real[i] * normal() - real[i] * normal()) / sqrt(2); all += own[i] * own[i] / 60; }
			for (int i = 0; i < 60; i++) {
				struct side a = make(files, 8, 100, real[i], 0.003, 0.01), b = make(files, 8, i < moved ? 106 : 100, real[i], 0.003, 0.01);
				struct change c;
				CHECK(change_between(&a, &b, 60, fmax(own[i], sqrt(all)), &c), "not judged");
				p[i] = c.p; t[i] = c.times;
				drop(&a); drop(&b);
			}
			holm(p, 60, 0.05, is);
			int any = 0;
			for (int i = 0; i < 60; i++) if (is[i] && fabs(log(t[i])) >= log1p(0.02)) { if (i < moved) f++; else any = 1; }
			w += any;
		}
		if (moved) printf("  and 6%% better: %.1f%% found\n", f * 100.0 / 6 / some(400));
		else {
			printf("a table from two runs, %d a side, no difference: %.1f%% of %d comparisons claim one\n", files, w * 100.0 / some(400), some(400));
			CHECK((double)w / some(400) <= (part > 1 ? 0.30 : 0.10), "too many");
		}
	}
	struct side few = make(1, 2, 100, 0, 0.01, 0.01), many = make(1, 5, 100, 0, 0.01, 0.01);
	struct change c;
	CHECK(!change_between(&few, &many, 1, 0, &c), "two rounds were judged");
	drop(&few); drop(&many);

	/* The whole way: files, compare, verdicts */
	char a[] = "/tmp/g4-bench-a.XXXXXX", b[] = "/tmp/g4-bench-b.XXXXXX";
	close(mkstemp(a)); close(mkstemp(b));
	struct made m[] = {
		{ "same.rate", "MB/s", "higher", "ok", 330, 0.005, 0, 0 }, { "same.time", "ns", "lower", "ok", 9.02, 0.005, 0, 0 },
		{ "noisy", "MB/s", "higher", "ok", 330, 0.12, 0, 0 }, { "gone", "us", "lower", "skipped", 5, 0.01, 0, 0 }, { "broken", "us", "lower", "failed", 5, 0.01, 0, 0 },
	};
	struct json *j;
	result(a, m, 5, 7, 0, 0); result(b, m, 5, 7, 0, 0);
	j = compared(a, b, 0.02);
	CHECK(!strcmp(verdict(j, "same.rate"), "same"), "same.rate: %s", verdict(j, "same.rate"));
	CHECK(!strcmp(verdict(j, "same.time"), "same"), "same.time: %s", verdict(j, "same.time"));
	CHECK(!strcmp(verdict(j, "noisy"), "unsure"), "noisy: %s", verdict(j, "noisy"));
	CHECK(!strcmp(verdict(j, "gone"), "not there"), "gone: %s", verdict(j, "gone"));
	CHECK(!strcmp(verdict(j, "broken"), "not judged"), "broken: %s", verdict(j, "broken"));
	json_free(j);
	result(b, m, 5, 7, 0.05, 0);
	j = compared(a, b, 0.02);
	CHECK(!strcmp(verdict(j, "same.rate"), "faster"), "a higher rate is faster, not %s", verdict(j, "same.rate"));
	CHECK(!strcmp(verdict(j, "same.time"), "slower"), "a longer time is slower, not %s", verdict(j, "same.time"));
	CHECK(!strcmp(verdict(j, "noisy"), "unsure"), "noisy: %s", verdict(j, "noisy"));
	json_free(j);
	j = compared(a, b, 0.10);
	CHECK(!strcmp(verdict(j, "same.rate"), "same"), "5%% counts, though only 10%% should: %s", verdict(j, "same.rate"));
	json_free(j);
	result(b, m, 5, 2, 0.05, 0);
	j = compared(a, b, 0.02);
	CHECK(!strcmp(verdict(j, "same.rate"), "not judged"), "two rounds: %s", verdict(j, "same.rate"));
	json_free(j);

	/* Damaged files: refused, or read, but never a crash (the sanitizers watch) */
	static char text[200000];
	FILE *f = fopen(a, "r");
	size_t n = fread(text, 1, sizeof text, f);
	fclose(f);
	char why[100];
	int refused = 0;
	for (int k = 0; k < 4000; k++) {
		char *t = malloc(n);
		size_t len = k < 1000 ? (size_t)(uniform() * (double)n) : n;
		memcpy(t, text, n);
		for (int i = 0; k >= 1000 && i < 3; i++) t[(size_t)(uniform() * (double)n)] = (char)(unsigned char)(int)(uniform() * 256);
		char *exact = malloc(len + !len);
		memcpy(exact, t, len);
		j = json_read(exact, len, why, sizeof why);
		refused += !j;
		if (j && k % 10 == 0) {
			f = fopen(b, "w"); fwrite(exact, 1, len, f); fclose(f);
			int keep = dup(1), keep2 = dup(2); char *fa[] = { a }, *fb[] = { b };
			fflush(stdout); freopen("/dev/null", "w", stderr); FILE *o = fopen("/dev/null", "w"); dup2(fileno(o), 1);
			compare(fa, 1, fb, 1, 0.02, k % 20 == 0, 1); show(b, 1);
			fflush(stdout); dup2(keep, 1); dup2(keep2, 2); close(keep); close(keep2); fclose(o);
		}
		json_free(j);
		free(exact); free(t);
	}
	CHECK(refused >= 1000, "only %d of the damaged files were refused", refused);
	char deep[2001];
	memset(deep, '[', 2000);
	CHECK(!json_read(deep, 2000, why, sizeof why), "2000 brackets");
	j = json_read("{\"a\":\"\\u00e9\\ud83d\\ude00\\n\",\"b\":[1,-2.5e3,true,null]}", 53, why, sizeof why);
	CHECK(j && !strcmp(json_str(j, "a", ""), "\xc3\xa9\xf0\x9f\x98\x80\n") && json_len(json_get(j, "b")) == 4, "%s", j ? "wrong text" : why);
	json_free(j);
	unlink(a); unlink(b);

	/* Disturbed in most rounds: never judged, however clear it looks. In a few: it is. And one clock measured too high doesn't spoil the rest. */
	{
		const struct made before[] = { { "calm", "ns", "lower", "ok", 100, 0.004, 0, 0 }, { "busy", "ns", "lower", "ok", 100, 0.004, 6, 0 }, { "slow", "ns", "lower", "ok", 100, 0.004, 0, 5 }, { "a-little", "ns", "lower", "ok", 100, 0.004, 2, 2 } };
		const struct made after[] = { { "calm", "ns", "lower", "ok", 80, 0.004, 0, 0 }, { "busy", "ns", "lower", "ok", 80, 0.004, 0, 0 }, { "slow", "ns", "lower", "ok", 80, 0.004, 0, 0 }, { "a-little", "ns", "lower", "ok", 80, 0.004, 0, 0 } };
		result(a, before, 4, 8, 0, 0); result(b, after, 4, 8, 0, 0);
		for (int turn = 0; turn < 3; turn++) {
			compare_anyway = turn == 2;
			j = turn == 1 ? compared(b, a, 0.02) : compared(a, b, 0.02);
			const char *real = turn == 1 ? "slower" : "faster", *not = turn == 2 ? real : "not judged";
			CHECK(!strcmp(verdict(j, "calm"), real) && !strcmp(verdict(j, "a-little"), real) && !strcmp(verdict(j, "busy"), not) && !strcmp(verdict(j, "slow"), not),
				"disturbed, turn %d: %s, %s, %s, %s", turn, verdict(j, "calm"), verdict(j, "a-little"), verdict(j, "busy"), verdict(j, "slow"));
			json_free(j);
		}
		compare_anyway = 0;
	}

	/* Several starts: a spread of 3% between them is found and is about that; none isn't made up. */
	{
		double lots = 0, none = 0;
		int found = 0, false_ones = 0;
		const double n = some(2000);
		for (int k = 0; k < some(2000); k++) for (int sort = 0; sort < 2; sort++) {
			double v[4][8], *m[4];
			int rounds[4] = { 8, 8, 8, 8 };
			struct side s = { 4, rounds, m };
			struct spread r;
			for (int i = 0; i < 4; i++) { double at = sort ? 0.03 * normal() : 0; m[i] = v[i]; for (int q = 0; q < 8; q++) v[i][q] = 100 * exp(at + 0.01 * normal()); }
			CHECK(spread_of(&s, &r), "it can't say");
			if (sort) lots += r.starts * r.starts, found += r.sure; else none += r.starts, false_ones += r.sure;
		}
		printf("spread, 4 starts: 3%% between them comes out as %.1f%%, found in %.0f%%; none comes out as %.2f%%, claimed in %.1f%%\n", sqrt(lots / n) * 100, found * 100 / n, none * 100 / n, false_ones * 100 / n);
		CHECK(part > 1 || (sqrt(lots / n) > 0.027 && sqrt(lots / n) < 0.033 && found > 0.8 * n), "3%% between starts isn't seen as that");
		CHECK(none / n < 0.004 && false_ones < n * limit(some(2000)), "a spread where there's none: %d", false_ones);
	}

	/* Nothing that names one Mac */
	char out[1024];
	cmdline_clean("root=UUID=0b1c-22 ro quiet radeon.agpmode=-1 ip=10.0.0.4 hostname=petra rootfstype=ext4 cryptdevice=/dev/sda3:x mac=00:11:22:33:44:55 x=00:0a:95:00:00:01 root=/dev/sda3 g4linux.setup=http://h/x", out, sizeof out);
	CHECK(!strcmp(out, "root=... ro quiet radeon.agpmode=-1 ip=... hostname=... rootfstype=ext4 cryptdevice=... mac=... x=... root=/dev/sda3 g4linux.setup=..."), "%s", out);
	/* as an installed Mac has it: a disk's own number under a name of ours */
	cmdline_clean("root=/dev/sda3 ro g4linux.root=0a1b2c3d-1234-5678-9abc-def012345678 vt.global_cursor_default=0 fw_devlink=off video=0123456789abcdef", out, sizeof out);
	CHECK(!strcmp(out, "root=/dev/sda3 ro g4linux.root=... vt.global_cursor_default=0 fw_devlink=off video=..."), "%s", out);
	cmdline_clean("", out, sizeof out);
	CHECK(!*out, "%s", out);
	char small[12];
	cmdline_clean("aaaa bbbb cccc dddd", small, sizeof small);
	CHECK(!strcmp(small, "aaaa bbbb"), "%s", small);

	printf("%d checks, %d failed\n", checks, bad);
	return bad != 0;
}
