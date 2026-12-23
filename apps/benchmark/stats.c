/* SPDX-License-Identifier: GPL-2.0-or-later */
/* What the samples say, and what they don't.
 *
 * The samples of one round aren't independent: they share the pages the test happened to
 * get, the state of the caches, whatever else the Mac was doing. A hundred of them can agree
 * to a tenth of a percent and the next run be 15% off. (The copies of 1 MB measured on a
 * PowerBook on 22 December 2026 did just that: 331 MB/s in one run, 396 in another.) So
 * what counts is the ROUNDS: each is a process of its own, with fresh memory, in a new
 * order, and gives one number, the median of its samples. Intervals and comparisons are
 * made from those, on a logarithmic scale, as speeds are ratios. (Kalibera and Jones,
 * Rigorous Benchmarking in Reasonable Time, ISMM 2013: repeat at the highest level that
 * varies, not the lowest.) The level above, one start of the Mac to the next, is the
 * files: compare takes several for each side. */
#include "bench.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static int up(const void *a, const void *b)
{
	double x = *(const double *)a, y = *(const double *)b;
	return (x > y) - (x < y);
}

double median(const double *v, int n)
{
	if (n < 1) return NAN;
	double *s = malloc(n * sizeof *s);
	memcpy(s, v, n * sizeof *s);
	qsort(s, n, sizeof *s, up);
	double m = n & 1 ? s[n / 2] : (s[n / 2 - 1] + s[n / 2]) / 2;
	free(s);
	return m;
}

double mad(const double *v, int n)
{
	if (n < 1) return NAN;
	double m = median(v, n), *d = malloc(n * sizeof *d);
	for (int i = 0; i < n; i++) d[i] = fabs(v[i] - m);
	m = median(d, n);
	free(d);
	return m;
}

/* The incomplete beta function, by its continued fraction (Lentz's way), and from it Student's t. */
static double beta_cf(double a, double b, double x)
{
	double c = 1, d = 1 - (a + b) * x / (a + 1);
	if (fabs(d) < 1e-300) d = 1e-300;
	d = 1 / d;
	double h = d;
	for (int m = 1; m < 1000; m++) {
		double e = m * (b - m) * x / ((a + 2 * m - 1) * (a + 2 * m));
		d = 1 + e * d; if (fabs(d) < 1e-300) d = 1e-300;
		c = 1 + e / c; if (fabs(c) < 1e-300) c = 1e-300;
		d = 1 / d; h *= d * c;
		e = -(a + m) * (a + b + m) * x / ((a + 2 * m) * (a + 2 * m + 1));
		d = 1 + e * d; if (fabs(d) < 1e-300) d = 1e-300;
		c = 1 + e / c; if (fabs(c) < 1e-300) c = 1e-300;
		d = 1 / d;
		double s = d * c;
		h *= s;
		if (fabs(s - 1) < 1e-14) break;
	}
	return h;
}

static double beta_part(double a, double b, double x)
{
	if (x <= 0) return 0;
	if (x >= 1) return 1;
	double f = exp(lgamma(a + b) - lgamma(a) - lgamma(b) + a * log(x) + b * log1p(-x));
	return x < (a + 1) / (a + b + 2) ? f * beta_cf(a, b, x) / a : 1 - f * beta_cf(b, a, 1 - x) / b;
}

double student_p(double t, double df)
{
	if (!(df > 0) || isnan(t)) return 1;
	if (isinf(t)) return 0;
	return beta_part(df / 2, 0.5, df / (df + t * t));
}

double student_t(double p, double df)
{
	double low = 0, high = 1;
	if (!(df > 0) || p <= 0) return INFINITY;
	while (student_p(high, df) > p && high < 1e12) high *= 2;
	for (int i = 0; i < 200 && high - low > 1e-12 * high; i++) {
		double m = (low + high) / 2;
		if (student_p(m, df) > p) low = m; else high = m;
	}
	return high;
}

static void mean_var(const double *v, int n, double *mean, double *var)
{
	double s = 0, q = 0;
	for (int i = 0; i < n; i++) s += v[i];
	s /= n;
	for (int i = 0; i < n; i++) q += (v[i] - s) * (v[i] - s);
	*mean = s;
	*var = n > 1 ? q / (n - 1) : 0;
}

struct interval interval_of(const double *rounds, int n)
{
	struct interval r = { median(rounds, n), NAN, NAN };
	if (n < 2) return r;
	double *l = malloc(n * sizeof *l), m, v;
	for (int i = 0; i < n; i++) {
		if (!(rounds[i] > 0)) { free(l); return r; }
		l[i] = log(rounds[i]);
	}
	mean_var(l, n, &m, &v);
	free(l);
	double w = student_t(0.05, n - 1) * sqrt(v / n);
	r.low = exp(m - w);
	r.high = exp(m + w);
	/* the median of the rounds can lie outside an interval about their mean, when one is far off */
	if (r.middle < r.low) r.low = r.middle;
	if (r.middle > r.high) r.high = r.middle;
	return r;
}

/* The finest difference a clock and a "%.6g" can show: where every round came to the very same number, the interval
 * isn't nothing, it's this. */
#define FLOOR 1e-4

/* One side, on a logarithmic scale: the mean of each file's rounds, and how much the rounds of a file differ. */
struct level { int files, rounds; double mean, within, wdf, between; };

static struct level level_of(const struct side *s)
{
	struct level r = { 0 };
	double *m = calloc((size_t)s->files + 1, sizeof *m);
	for (int f = 0; f < s->files; f++) {
		double *l = malloc(((size_t)s->rounds[f] + 1) * sizeof *l), v;
		int c = 0;
		for (int i = 0; i < s->rounds[f]; i++) if (s->medians[f][i] > 0) l[c++] = log(s->medians[f][i]);
		if (c >= 2) {
			mean_var(l, c, &m[r.files++], &v);
			r.within += v * (c - 1); r.wdf += c - 1; r.rounds += c;
		}
		free(l);
	}
	if (r.files) {
		mean_var(m, r.files, &r.mean, &r.between);
		r.between *= r.files - 1;		/* as a sum of squares */
	}
	free(m);
	return r;
}

/* With one file a side, the rounds are what varies: Welch's test, as neither side has to vary as much as the other. With
 * several there are two levels. If the files of a side differ by more than their rounds explain (an F test at a
 * generous 25%, as is usual for deciding whether to pool), the files are the independent things, and there are few
 * of them. How much one start of the Mac differs from the next is taken to be the same on both sides, and so a side with one
 * file gets its share of that doubt too.
 * `moves`: what the middle of a whole run is known to move by from one run to the next, with nothing changed (a standard deviation, as a part:
 * 0.01). The rounds of a run can't show that, so with one file a side it's added. Several files do show it, but three a side are few to tell it
 * from. What's known comes from a few runs itself: it counts for as much as KNOWN files (degrees of freedom), and no more. */
#define KNOWN 7
int change_between(const struct side *a, const struct side *b, int tests, double moves, struct change *c)
{
	struct level x = level_of(a), y = level_of(b);
	if (!x.files || !y.files || x.wdf < 2 || y.wdf < 2) return 0;
	const double least = FLOOR * FLOOR;
	double within = (x.within + y.within) / (x.wdf + y.wdf), bdf = x.files + y.files - 2, va = 0, vb = 0, df = 1;
	c->by_file = 0;
	if (bdf > 0) {
		double each = (x.between + y.between) / bdf, per = (double)(x.rounds + y.rounds) / (x.files + y.files);
		double d2 = x.wdf + y.wdf, f = each * per / (within > least ? within : least);
		if (moves > 0) {
			c->by_file = 1;
			each = (bdf * each + KNOWN * (within / per + moves * moves)) / (bdf + KNOWN);
			va = each / x.files; vb = each / y.files; df = bdf + KNOWN;
		/* the F distribution's upper part is an incomplete beta too */
		} else if (beta_part(d2 / 2, bdf / 2, d2 / (d2 + bdf * f)) < 0.25) {
			c->by_file = 1;
			va = each / x.files; vb = each / y.files; df = bdf;
		}
	}
	if (!c->by_file) {
		va = x.within / x.wdf / x.rounds; vb = y.within / y.wdf / y.rounds;
		if (va < least) va = least;
		if (vb < least) vb = least;
		double both = 2 * moves * moves;	/* (one file each: with more, it was dealt with above) */
		df = (va + vb + both) * (va + vb + both) / (va * va / x.wdf + vb * vb / y.wdf + both * both / KNOWN);
		va += both / 2; vb += both / 2;
	}
	double se = sqrt(va + vb), d = y.mean - x.mean, w = student_t(0.05, df) * se;
	c->times = exp(d);
	c->low = exp(d - w);
	c->high = exp(d + w);
	c->p = student_p(d / se, df);
	c->sees = expm1(student_t(0.05 / (tests > 0 ? tests : 1), df) * se);
	return 1;
}

/* How much a test differs from one start of the Mac to the next, apart from what its rounds differ in each. */
int spread_of(const struct side *s, struct spread *r)
{
	struct level l = level_of(s);
	if (l.files < 2 || l.wdf < 2) return 0;
	double within = l.within / l.wdf, each = l.between / (l.files - 1), per = (double)l.rounds / l.files, low = INFINITY, high = -INFINITY;
	const double least = FLOOR * FLOOR;
	double f = each * per / (within > least ? within : least);
	r->rounds = expm1(sqrt(within));
	r->starts = each > within / per ? expm1(sqrt(each - within / per)) : 0;
	r->sure = beta_part(l.wdf / 2, (l.files - 1) / 2.0, l.wdf / (l.wdf + (l.files - 1) * f)) < 0.05;
	for (int i = 0; i < s->files; i++) {
		double m = median(s->medians[i], s->rounds[i]);
		if (!(m > 0)) continue;
		low = fmin(low, m); high = fmax(high, m);
	}
	r->range = high / low - 1;
	return 1;
}

/* Holm's way with many tests at once: two hundred things compared at "95% sure" would give ten differences where
 * there's none. This keeps the chance that EVEN ONE of those it calls real is noise under alpha, however many there are. */
static const double *holm_p;
static int by_p(const void *a, const void *b)
{
	double x = holm_p[*(const int *)a], y = holm_p[*(const int *)b];
	return (x > y) - (x < y);
}

void holm(const double *p, int n, double alpha, char *real)
{
	int *o = malloc((n + 1) * sizeof *o);
	for (int i = 0; i < n; i++) { o[i] = i; real[i] = 0; }
	holm_p = p;
	qsort(o, n, sizeof *o, by_p);
	for (int i = 0; i < n && p[o[i]] <= alpha / (n - i); i++) real[o[i]] = 1;
	free(o);
}
