/* SPDX-License-Identifier: GPL-2.0-or-later */
/* What a run says: the result file (schema/g4-bench-1.schema.json), the same for people, and two results compared. */
#define _GNU_SOURCE
#include "bench.h"

#include <math.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>

#define FORMAT 1

/* Pairs whose ratio says something by itself: b's work is a's, done another way. */
const struct ratio ratios[] = {
	{ "AltiVec, mixing pictures", "cpu.vec.blend.altivec", "cpu.vec.blend.scalar" },
	{ "AltiVec, numbers with a point", "cpu.vec.saxpy.altivec", "cpu.vec.saxpy.scalar" },
	{ "AltiVec, comparing video pictures", "cpu.vec.sad.altivec", "cpu.vec.sad.scalar" },
	{ "AltiVec, filtering sound", "cpu.vec.fir.altivec", "cpu.vec.fir.scalar" },
	{ "AltiVec, turning points in space", "cpu.vec.transform.altivec", "cpu.vec.transform.scalar" },
	{ "AltiVec, finding a letter", "cpu.vec.search.altivec", "cpu.vec.search.scalar" },
	{ "A switch without AltiVec's registers, against with", "kernel.switch", "kernel.switch.altivec" },
	{ "This Mac's best copy, against the C library's", "mem.move.altivec-dcbt-dcbz.8m", "libc.memcpy.8m" },
	{ "Branches it can foresee, against ones it can't", "cpu.branch.steady", "cpu.branch.random" },
	{ NULL, NULL, NULL }
};

static const char *const states[] = { "ok", "skipped", "failed" };

static void field(FILE *f, const char *key, const char *v)
{
	json_puts(f, key);
	putc(':', f);
	if (v && *v) json_puts(f, v); else fputs("null", f);
}

static void number(FILE *f, const char *key, double v)
{
	json_puts(f, key);
	putc(':', f);
	json_putn(f, v);
}

static double speed_ratio(double a, double b, int lower) { return lower ? b / a : a / b; }	/* how many times as fast a is */

int result_write(const struct run *r, FILE *f)
{
	const struct machine *m = &r->m;
	fprintf(f, "{\n\"format\":\"g4-bench\",\"version\":%d,\n\"program\":{\"version\":\"%s\",\"compiler\":", FORMAT, BENCH_VERSION);
	json_puts(f, "gcc " __VERSION__);
#ifdef __powerpc__
	fputs(",\"processor\":\"powerpc\"},\n", f);
#else
	fputs(",\"processor\":\"other\"},\n", f);
#endif
	field(f, "date", r->date);
	fprintf(f, ",\n\"run\":{\"mode\":\"%s\",\"rounds\":%d,", r->o.full ? "full" : "quick", r->rounds);
	number(f, "seconds", r->took);
	fprintf(f, ",\"seed\":%u,", r->o.seed);
	field(f, "only", r->o.only);
	fprintf(f, ",\"finished\":%s},\n\"mac\":{", r->finished ? "true" : "false");
	field(f, "model", m->model); putc(',', f);
	field(f, "processor", m->processor); putc(',', f);
	field(f, "pvr", m->pvr);
	fprintf(f, ",\"processors\":%d,\"altivec\":%s,", m->cpus, m->altivec ? "true" : "false");
	number(f, "clock_mhz", m->clock_mhz > 0 ? m->clock_mhz : NAN); putc(',', f);
	number(f, "clock_top_mhz", m->clock_top_mhz > 0 ? m->clock_top_mhz : NAN); putc(',', f);
	number(f, "clock_measured_mhz", r->mhz_most > 0 ? r->mhz_most : NAN); putc(',', f);
	number(f, "bus_mhz", m->bus_mhz > 0 ? m->bus_mhz : NAN); putc(',', f);
	number(f, "timebase_mhz", clock_is_timebase ? timebase_hz / 1e6 : NAN);
	fprintf(f, ",\"memory_mb\":%ld,\"caches\":[", m->memory);
	for (int i = 0; i < m->ncaches; i++)
		fprintf(f, "%s{\"level\":%d,\"type\":\"%s\",\"kb\":%ld,\"line\":%ld,\"ways\":%ld}", i ? "," : "", m->cache[i].level, m->cache[i].type, m->cache[i].bytes / 1024, m->cache[i].line, m->cache[i].ways);
	fputs("],", f);
	field(f, "graphics", m->card);
	fputs("},\n\"system\":{", f);
	field(f, "name", m->os); putc(',', f);
	number(f, "update", m->update >= 0 ? m->update : NAN); putc(',', f);
	field(f, "kernel", m->kernel); putc(',', f);
	field(f, "kernel_build", m->build); putc(',', f);
	field(f, "command_line", m->cmdline); putc(',', f);
	field(f, "c_library", m->libc);
	fprintf(f, ",\"c_library_linked\":\"%s\",", m->linked_static ? "static" : "dynamic");
	field(f, "c_library_code", m->libc_id); putc(',', f);
	field(f, "c_library_tunables", m->tunables);
	fputs(",\"packages\":{", f);
	for (int i = 0; i < m->npackages; i++) { if (i) putc(',', f); field(f, m->package[i].name, m->package[i].version); }
	fprintf(f, "},\"page_bytes\":%ld},\n\"conditions\":{\"quiet\":%s,", m->page, r->nnotes ? "false" : "true");
	number(f, "up_s", r->up); putc(',', f);
	number(f, "busy_before", r->busy_before); putc(',', f);
	number(f, "busy_during", r->busy_other); putc(',', f);
	number(f, "clock_fastest_mhz", r->mhz_most > 0 ? r->mhz_most : NAN); putc(',', f);
	number(f, "clock_slowest_mhz", r->mhz_least > 0 ? r->mhz_least : NAN); putc(',', f);
	field(f, "timed_by", clock_is_timebase ? "time base" : "kernel's clock"); putc(',', f);
	field(f, "power", m->power);
	fputs(",\"temperatures\":[", f);
	for (int i = 0; i < r->nsensors; i++) {
		fputs(i ? ",{" : "{", f);
		field(f, "sensor", r->sensor[i].name); putc(',', f);
		number(f, "start", r->sensor[i].first); putc(',', f);
		number(f, "most", r->sensor[i].most); putc(',', f);
		number(f, "end", r->sensor[i].last); putc('}', f);
	}
	fputs("]},\n\"notes\":[", f);
	for (int i = 0; i < r->nnotes; i++) {
		fputs(i ? ",{" : "{", f);
		field(f, "kind", r->note[i].kind); putc(',', f);
		field(f, "text", r->note[i].text); putc('}', f);
	}
	fputs("],\n\"ratios\":[", f);
	int some = 0;
	for (int i = 0; ratios[i].title; i++) {
		const struct outcome *a = NULL, *b = NULL;
		for (int k = 0; k < r->nout; k++) {
			if (r->out[k].state == OK && !strcmp(r->out[k].t->name, ratios[i].a)) a = &r->out[k];
			if (r->out[k].state == OK && !strcmp(r->out[k].t->name, ratios[i].b)) b = &r->out[k];
		}
		if (!a || !b || !(a->mid.middle > 0) || !(b->mid.middle > 0)) continue;
		fputs(some++ ? ",{" : "{", f);
		field(f, "title", ratios[i].title); putc(',', f);
		field(f, "test", ratios[i].a); putc(',', f);
		field(f, "against", ratios[i].b); putc(',', f);
		number(f, "times", speed_ratio(a->mid.middle, b->mid.middle, unit_better(a->t->unit) == LOWER)); putc('}', f);
	}
	fputs("],\n\"tests\":[", f);
	for (int i = 0; i < r->nout; i++) {
		const struct outcome *o = &r->out[i];
		fputs(i ? ",\n{" : "\n{", f);
		field(f, "name", o->t->name); putc(',', f);
		field(f, "group", o->t->group); putc(',', f);
		field(f, "title", o->t->title); putc(',', f);
		field(f, "unit", units[o->t->unit]);
		fprintf(f, ",\"better\":\"%s\",\"state\":\"%s\",", unit_better(o->t->unit) == LOWER ? "lower" : "higher", states[o->state]);
		field(f, "why", o->state == OK ? NULL : o->why);
		fputs(",\"flags\":[", f);
		const char *sep = "";
		if (o->f_clock) { fputs("\"clock\"", f); sep = ","; }
		if (o->f_load) { fprintf(f, "%s\"load\"", sep); sep = ","; }
		if (o->f_noisy) fprintf(f, "%s\"noisy\"", sep);
		fputs("],", f);
		/* A test that failed in any round has no number: a wrong answer isn't a speed. */
		int ok = o->state == OK && o->nrounds;
		number(f, "median", ok ? o->mid.middle : NAN); putc(',', f);
		number(f, "low", ok ? o->mid.low : NAN); putc(',', f);
		number(f, "high", ok ? o->mid.high : NAN); putc(',', f);
		number(f, "mad", ok ? o->mad : NAN);
		fputs(",\"rounds\":[", f);
		for (int k = 0, n = 0; ok && k < o->nrounds; k++) {
			const struct round *q = &o->r[k];
			if (q->state != OK) continue;
			fprintf(f, "%s{\"loops\":%llu,\"mhz\":[", n++ ? "," : "", (unsigned long long)q->loops);
			json_putn(f, q->mhz[0] > 0 ? q->mhz[0] : NAN); putc(',', f);
			json_putn(f, q->mhz[1] > 0 ? q->mhz[1] : NAN);
			putc(']', f); putc(',', f);
			number(f, "other", q->stolen >= 0 ? round(q->stolen * 1000) / 1000 : NAN);
			fprintf(f, ",\"again\":%s,", q->again ? "true" : "false");
			number(f, "temperature", q->temperature);
			fputs(",\"samples\":[", f);
			for (int s = 0; s < q->n; s++) { if (s) putc(',', f); json_putn(f, q->v[s]); }
			fputs("]}", f);
		}
		fputs("]}", f);
	}
	fputs("\n]\n}\n", f);
	return !ferror(f);
}

/* ---- A result read again ---- */

static struct json *result_open(const char *file)
{
	char why[160] = "";
	struct json *j = json_file(file, why, sizeof why);
	if (!j) { fprintf(stderr, "g4-bench: %s: %s\n", file, why); return NULL; }
	if (strcmp(json_str(j, "format", ""), "g4-bench")) { fprintf(stderr, "g4-bench: %s isn't a result of g4-bench\n", file); json_free(j); return NULL; }
	if (json_num(j, "version", 0) != FORMAT) { fprintf(stderr, "g4-bench: %s is in format %.0f, and this g4-bench reads %d\n", file, json_num(j, "version", 0), FORMAT); json_free(j); return NULL; }
	return j;
}

static const struct json *find(const struct json *result, const char *name)
{
	const struct json *t = json_get(result, "tests");
	for (t = t ? t->child : NULL; t; t = t->next) if (!strcmp(json_str(t, "name", ""), name)) return t;
	return NULL;
}

static int good(const struct json *t) { return t && !strcmp(json_str(t, "state", ""), "ok") && json_num(t, "median", 0) > 0; }

static const char *brief(double v, char *b, size_t n)
{
	int d = !(v > 0) ? 0 : v >= 99.95 ? 0 : v >= 9.995 ? 1 : v >= 0.9995 ? 2 : 3;
	snprintf(b, n, "%.*f", d, v);
	return b;
}

static void about(const struct json *j, const char *lead)
{
	const struct json *m = json_get(j, "mac"), *s = json_get(j, "system"), *r = json_get(j, "run"), *q = json_get(j, "conditions");
	double clock;
	int digits;
	const char *unit = clock_unit(mac_clock(m), &clock, &digits);
	printf("%s%s, %s, %.*f %s, %.0f MB\n", lead, json_str(m, "model", "?"), json_str(m, "processor", "?"), digits, clock, unit, json_num(m, "memory_mb", 0));
	printf("%*s%s, Linux %s, %s (%s)\n", (int)strlen(lead), "", json_str(s, "name", "?"), json_str(s, "kernel", "?"), json_str(s, "c_library", "?"), json_str(s, "c_library_linked", "?"));
	printf("%*s%s, a %s run of %.0f rounds in %.0f s", (int)strlen(lead), "", json_str(j, "date", "?"), json_str(r, "mode", "?"), json_num(r, "rounds", 0), json_num(r, "seconds", 0));
	const struct json *t = json_get(q, "temperatures");
	t = t ? t->child : NULL;
	if (t) printf(", %.0f to %.0f degrees C", json_num(t, "start", NAN), json_num(t, "most", NAN));
	printf("\n");
	const struct json *n = json_get(j, "notes");
	for (n = n ? n->child : NULL; n; n = n->next) printf("%*s! %s\n", (int)strlen(lead), "", json_str(n, "text", ""));
}

int show(const char *file, int details)
{
	struct json *j = result_open(file);
	char a[32], b[64];
	if (!j) return 2;
	about(j, "");
	for (int g = 0; groups[g]; g++) {
		const struct json *t = json_get(j, "tests");
		int n = 0;
		for (t = t ? t->child : NULL; t; t = t->next) {
			if (strcmp(json_str(t, "group", ""), groups[g])) continue;
			if (!n++) printf("\n%s\n", group_titles[g]);
			const char *state = json_str(t, "state", "failed");
			if (strcmp(state, "ok")) { printf("  %-46s %10s  %s\n", json_str(t, "title", "?"), state, json_str(t, "why", "")); continue; }
			double m = json_num(t, "median", NAN), low = json_num(t, "low", NAN), high = json_num(t, "high", NAN);
			b[0] = 0;
			if (high > 0) snprintf(b, sizeof b, "+-%.1f%%", (high - low) / 2 / m * 100);
			printf("  %-46s %10s %-8s %-8s", json_str(t, "title", "?"), brief(m, a, sizeof a), json_str(t, "unit", ""), b);
			const struct json *f = json_get(t, "flags");
			for (f = f ? f->child : NULL; f; f = f->next) if (f->str) printf(" (%s)", f->str);
			if (details) printf("  %s", json_str(t, "name", ""));
			printf("\n");
		}
	}
	const struct json *r = json_get(j, "ratios");
	if (r && r->child) printf("\nHow many times as fast\n");
	for (r = r ? r->child : NULL; r; r = r->next) printf("  %-54s %.2f\n", json_str(r, "title", ""), json_num(r, "times", NAN));
	json_free(j);
	return 0;
}

/* ---- Two results, or two sets of them ---- */

struct pair { const char *name, *title, *group, *unit; int lower, judged, real; const char *problem; double ma, mb; struct change c; };

static void side_free(struct side *s)
{
	for (int f = 0; f < s->files; f++) free(s->medians[f]);
	free(s->medians); free(s->rounds);
}

static double side_middle(const struct side *s)
{
	double *v, m;
	int n = 0, c = 0;
	for (int i = 0; i < s->files; i++) n += s->rounds[i];
	v = calloc((size_t)n + 1, sizeof *v);
	for (int i = 0; i < s->files; i++) for (int k = 0; k < s->rounds[i]; k++) v[c++] = s->medians[i][k];
	m = median(v, c);
	free(v);
	return m;
}

static void differs(const struct json *a, const struct json *b, const char *part, const char *key, const char *what)
{
	const char *x = json_str(json_get(a, part), key, "?"), *y = json_str(json_get(b, part), key, "?");
	if (strcmp(x, y)) printf("! Not the same %s: %s, and %s. That alone can change the numbers.\n", what, x, y);
}

/* A quick run and a full one come out differently with nothing changed (on the PowerBook: fork 9%, a pipe 6%, the second-level cache 5%): in the
 * quick one other tests ran before each, and for less time. So they aren't held against each other. Nor are two versions of g4-bench. */
static int mixed(struct json **a, int na, struct json **b, int nb)
{
	const char *v = json_str(json_get(a[0], "program"), "version", "?");
	int another = 0;
	for (int i = 1; i < na; i++) another |= strcmp(v, json_str(json_get(a[i], "program"), "version", "?")) != 0;
	for (int i = 0; i < nb; i++) another |= strcmp(v, json_str(json_get(b[i], "program"), "version", "?")) != 0;
	if (another && !compare_anyway) { fprintf(stderr, "g4-bench: results of two versions of g4-bench can't be compared: the newer one measures differently. Take two of one version (or --anyway).\n"); return 1; }
	const char *m = json_str(json_get(a[0], "run"), "mode", "?");
	int other = 0;
	for (int i = 1; i < na; i++) other |= strcmp(m, json_str(json_get(a[i], "run"), "mode", "?")) != 0;
	for (int i = 0; i < nb; i++) other |= strcmp(m, json_str(json_get(b[i], "run"), "mode", "?")) != 0;
	if (other) fprintf(stderr, compare_anyway ? "! Quick runs and full ones: they differ by up to 10%% with nothing changed.\n"
		: "g4-bench: a quick run and a full one can't be compared: they differ by up to 10%% with nothing changed. Take two of one kind (or --anyway).\n");
	return other && !compare_anyway;
}

static void close_all(struct json **j, int n)
{
	for (int i = 0; j && i < n; i++) json_free(j[i]);
	free(j);
}

static struct json **open_all(char **f, int n)
{
	struct json **j = calloc((size_t)n + 1, sizeof *j);
	for (int i = 0; i < n; i++) if (!(j[i] = result_open(f[i]))) { close_all(j, i); return NULL; }
	return j;
}

/* The clock this run usually had: nine tenths of its measurements are no higher. (One that came out too high can't make all the others look slow.) */
static int up(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }
static double usual_clock(const struct json *file)
{
	int n = 0, room = 0;
	double *v = NULL, r;
	const struct json *t = json_get(file, "tests");
	for (t = t ? t->child : NULL; t; t = t->next) {
		const struct json *q = json_get(t, "rounds");
		for (q = q ? q->child : NULL; q; q = q->next) {
			const struct json *m = json_get(q, "mhz");
			for (m = m ? m->child : NULL; m; m = m->next) {
				if (m->type != JNUM || !(m->num > 0)) continue;
				if (n == room) v = realloc(v, (size_t)(room = room * 2 + 256) * sizeof *v);
				v[n++] = m->num;
			}
		}
	}
	if (!n) return 0;
	qsort(v, (size_t)n, sizeof *v, up);
	r = v[(n - 1) * 9 / 10];
	free(v);
	return r;
}

/* What a round says about itself: others had over a fifth of the processor (less than that the middle of its samples bears: a
 * desktop is never quite still), or the clock was down. Never looks at the result, so leaving such rounds out favours nobody. */
int compare_anyway;
enum { CALM, LOAD, CLOCK };
static int disturbance(const struct json *round, double clock)
{
	if (compare_anyway) return CALM;
	if (json_num(round, "other", 0) > 0.2) return LOAD;
	const struct json *m = json_get(round, "mhz");
	for (m = m ? m->child : NULL; m; m = m->next) if (m->type == JNUM && m->num > 0 && m->num < 0.97 * clock) return CLOCK;
	return CALM;
}

/* Was a test disturbed in most of its rounds? Then what it says is about whoever disturbed it, and no arithmetic makes that good. */
static const char *disturbed(const struct json *t, double clock)
{
	int n = 0, c[3] = { 0, 0, 0 };
	const struct json *q = json_get(t, "rounds");
	for (q = q ? q->child : NULL; q; q = q->next) { n++; c[disturbance(q, clock)]++; }
	if ((n - c[CALM]) * 2 <= n) return NULL;
	return c[LOAD] >= c[CLOCK] ? "other programs had over a fifth of the processor in most of its rounds (--anyway judges it all the same)"
		: "the processor's clock was down in most of its rounds (--anyway judges it all the same)";
}

/* The middle of each round that nobody disturbed. */
static double *medians_of(const struct json *t, double clock, int *n, int *left)
{
	const struct json *r = json_get(t, "rounds");
	double *m = calloc((size_t)json_len(r) + 1, sizeof *m);
	*n = 0;
	for (r = r ? r->child : NULL; r; r = r->next) {
		if (disturbance(r, clock) != CALM) { ++*left; continue; }
		const struct json *s = json_get(r, "samples");
		int c = 0;
		double *v = calloc((size_t)json_len(s) + 1, sizeof *v);
		for (s = s ? s->child : NULL; s; s = s->next) if (s->type == JNUM && s->num > 0) v[c++] = s->num;
		if (c) m[(*n)++] = median(v, c);
		free(v);
	}
	return m;
}

static double when(const struct json *j)
{
	struct tm t;
	memset(&t, 0, sizeof t);
	if (sscanf(json_str(j, "date", ""), "%d-%d-%dT%d:%d:%d", &t.tm_year, &t.tm_mon, &t.tm_mday, &t.tm_hour, &t.tm_min, &t.tm_sec) != 6) return NAN;
	t.tm_year -= 1900; t.tm_mon--;
	return (double)timegm(&t);
}

/* How many starts of the Mac are these results from? 0: some don't say. */
static int starts(struct json **j, int n)
{
	int c = 0;
	double at[64];
	for (int i = 0; i < n; i++) {
		int k = 0;
		double up = json_num(json_get(j[i], "conditions"), "up_s", -1), s = when(j[i]) - up;
		if (up < 0 || c == 64 || !(s > 0)) return 0;
		while (k < c && fabs(at[k] - s) > 60) k++;		/* the clock is set right now and then */
		if (k == c) at[c++] = s;
	}
	return c;
}

/* Hours from the last result of one side to the first of the other, or 0 if they were taken in turns (or it's not known) */
static double apart(struct json **a, int na, struct json **b, int nb)
{
	double t[2][2] = { { INFINITY, -INFINITY }, { INFINITY, -INFINITY } };
	for (int i = 0; i < na + nb; i++) {
		double s = when(i < na ? a[i] : b[i - na]), *q = t[i >= na];
		if (!(s > 0)) return 0;
		q[0] = fmin(q[0], s); q[1] = fmax(q[1], s);
	}
	double gap = fmax(t[1][0] - t[0][1], t[0][0] - t[1][1]);
	return gap > 0 ? gap / 3600 : 0;
}

/* B against A. A difference counts when Holm's test over ALL the tests compared says it's not chance (under 5% for even one
 * wrong claim among them), and when it's at least `least`: two starts of the same Mac can differ by a percent or
 * two, and one file a side can't know by how much. */
int compare(char **fa, int na, char **fb, int nb, double least, int json, int all)
{
	struct json **a = open_all(fa, na), **b = open_all(fb, nb);
	if (!a || !b || mixed(a, na, b, nb)) { close_all(a, na); close_all(b, nb); return 2; }
	const struct json *t = json_get(a[0], "tests");
	int n = 0, m = 0, left = 0;
	double *ca90 = calloc((size_t)na + 1, sizeof *ca90), *cb90 = calloc((size_t)nb + 1, sizeof *cb90);
	for (int i = 0; i < na; i++) ca90[i] = usual_clock(a[i]);
	for (int i = 0; i < nb; i++) cb90[i] = usual_clock(b[i]);
	struct pair *p = calloc((size_t)json_len(t) + 1, sizeof *p);
	struct side *sa = calloc((size_t)json_len(t) + 1, sizeof *sa), *sb = calloc((size_t)json_len(t) + 1, sizeof *sb);
	for (t = t ? t->child : NULL; t; t = t->next) {
		const char *name = json_str(t, "name", "");
		struct pair *q = &p[n];
		if (!find(b[0], name)) continue;
		q->name = name;
		q->title = json_str(t, "title", name); q->group = json_str(t, "group", ""); q->unit = json_str(t, "unit", "");
		q->lower = !strcmp(json_str(t, "better", ""), "lower");
		int there = 0;
		for (int side = 0; side < 2; side++) {
			struct side *s = side ? &sb[n] : &sa[n];
			int files = side ? nb : na;
			s->files = files;
			s->rounds = calloc((size_t)files, sizeof *s->rounds);
			s->medians = calloc((size_t)files, sizeof *s->medians);
			for (int i = 0; i < files; i++) {
				const struct json *x = find(side ? b[i] : a[i], name);
				const char *st = json_str(x, "state", "missing");
				if (!strcmp(st, "failed")) q->problem = side ? "it failed in the second" : "it failed in the first";
				if (x && strcmp(json_str(x, "unit", ""), q->unit)) q->problem = "it isn't the same test in both";
				if (good(x) && !q->problem) q->problem = disturbed(x, side ? cb90[i] : ca90[i]);
				s->medians[i] = medians_of(good(x) ? x : NULL, side ? cb90[i] : ca90[i], &s->rounds[i], &left);
				there |= good(x) << side;
			}
		}
		if (there == 3 || q->problem) n++;
		else { side_free(&sa[n]); side_free(&sb[n]); }		/* skipped on either side: nothing to say */
	}
	for (int i = 0; i < n; i++) m += !p[i].problem;
	double *ps = calloc((size_t)n + 1, sizeof *ps);
	int *which = calloc((size_t)n + 1, sizeof *which), judged = 0;
	char *real = calloc((size_t)n + 1, 1);
	for (int i = 0; i < n; i++) {
		if (p[i].problem) continue;
		p[i].ma = side_middle(&sa[i]); p[i].mb = side_middle(&sb[i]);
		p[i].judged = change_between(&sa[i], &sb[i], m, moves_of(p[i].name), &p[i].c);
		if (!p[i].judged) { p[i].problem = "too few rounds to judge"; continue; }
		ps[judged] = p[i].c.p; which[judged++] = i;
	}
	holm(ps, judged, 0.05, real);
	int faster = 0, slower = 0, same = 0, unsure = 0, broken = 0;
	for (int k = 0; k < judged; k++) p[which[k]].real = real[k] && fabs(log(p[which[k]].c.times)) >= log1p(least);
	for (int i = 0; i < n; i++) {
		int up = p[i].lower ? p[i].c.times < 1 : p[i].c.times > 1;
		if (!p[i].judged) broken++; else if (p[i].real) { if (up) faster++; else slower++; }
		else if (p[i].c.sees > 0.05) unsure++; else same++;
	}

	if (json) {
		printf("{\"format\":\"g4-bench-compare\",\"version\":1,\"least\":%g,\"faster\":%d,\"slower\":%d,\"same\":%d,\"unsure\":%d,\"not_judged\":%d,\"rounds_left_out\":%d,\"tests\":[", least, faster, slower, same, unsure, broken, left);
		for (int i = 0; i < n; i++) {
			const struct pair *q = &p[i];
			double lo = q->lower ? 1 / q->c.high : q->c.low, hi = q->lower ? 1 / q->c.low : q->c.high, s = q->lower ? 1 / q->c.times : q->c.times;
			fputs(i ? ",\n{" : "\n{", stdout);
			field(stdout, "name", q->name); putchar(','); field(stdout, "title", q->title); putchar(','); field(stdout, "group", q->group); putchar(','); field(stdout, "unit", q->unit);
			printf(",\"verdict\":\"%s\",", !q->judged ? "not judged" : q->real ? (s > 1 ? "faster" : "slower") : q->c.sees > 0.05 ? "unsure" : "same");
			field(stdout, "why", q->problem); putchar(',');
			number(stdout, "first", q->ma); putchar(','); number(stdout, "second", q->mb); putchar(',');
			number(stdout, "speed", q->judged ? s : NAN); putchar(','); number(stdout, "low", q->judged ? lo : NAN); putchar(','); number(stdout, "high", q->judged ? hi : NAN); putchar(',');
			number(stdout, "smallest_seen", q->judged ? q->c.sees : NAN); printf("}");
		}
		printf("\n]}\n");
		goto end;
	}

	about(a[0], "First:  ");
	for (int i = 1; i < na; i++) printf("        and %s\n", json_str(a[i], "date", "?"));
	about(b[0], "Second: ");
	for (int i = 1; i < nb; i++) printf("        and %s\n", json_str(b[i], "date", "?"));
	differs(a[0], b[0], "mac", "model", "Mac");
	differs(a[0], b[0], "program", "version", "g4-bench");
	differs(a[0], b[0], "program", "compiler", "compiler of g4-bench");
	differs(a[0], b[0], "system", "c_library_linked", "way of having the C library");
	double ca = mac_clock_measured(json_get(a[0], "mac")), cb = mac_clock_measured(json_get(b[0], "mac"));
	if (ca > 0 && cb > 0 && fabs(ca / cb - 1) > 0.02) printf("! Not the same clock: %.0f MHz, and %.0f. That alone changes the numbers.\n", ca, cb);
	const char *la = json_str(json_get(a[0], "system"), "c_library_code", ""), *lb = json_str(json_get(b[0], "system"), "c_library_code", "");
	int other = strcmp(json_str(json_get(a[0], "system"), "kernel_build", ""), json_str(json_get(b[0], "system"), "kernel_build", "")) != 0;
	for (int side = 0; side < 2; side++)
		if (other && (side ? nb : na) > 1 && starts(side ? b : a, side ? nb : na) == 1)
			printf("! The %s side's results are all from one start of the Mac. Where the kernel's own data lies changes from start to start, and these can't show by how much: small differences in the kernel's tests may be that.\n", side ? "second" : "first");
	double hours = na > 1 && nb > 1 ? apart(a, na, b, nb) : 0;
	if (hours > 0) printf("! The two sides weren't taken in turns: %.1f hours lie between them. Whatever else changed in that time (warmth, what's on the disk) is in the difference too.\n", hours);
	printf("\nKernel %s; C library %s.\n", strcmp(json_str(json_get(a[0], "system"), "kernel_build", ""), json_str(json_get(b[0], "system"), "kernel_build", "")) ? "not the same build" : "the same build",
		!*la || !*lb ? "built in, or not known" : strcmp(la, lb) ? "not the same build" : "the same build");

	const char *last = "";
	char x[32], y[32];
	for (int i = 0; i < n; i++) {
		const struct pair *q = &p[i];
		double lo = q->lower ? 1 / q->c.high : q->c.low, hi = q->lower ? 1 / q->c.low : q->c.high, s = q->lower ? 1 / q->c.times : q->c.times;
		if (!all && q->judged && !q->real) continue;
		if (strcmp(last, q->group)) { last = q->group; int g = 0; while (groups[g] && strcmp(groups[g], q->group)) g++; printf("\n%s\n", groups[g] ? group_titles[g] : q->group); }
		printf("  %-34s ", q->name);
		if (!q->judged) { printf("not judged: %s\n", q->problem); continue; }
		printf("%8s -> %8s %-6s ", brief(q->ma, x, sizeof x), brief(q->mb, y, sizeof y), q->unit);
		if (q->real && s >= 2) printf("FASTER  %.2f times (%.2f to %.2f)", s, lo, hi);
		else if (q->real) printf("%s %+.1f%% (%+.1f to %+.1f)", s > 1 ? "FASTER " : "slower ", (s - 1) * 100, (lo - 1) * 100, (hi - 1) * 100);
		else if (q->c.sees > 0.05) printf("no real difference (it varies: only a change of over %.0f%% would show)", q->c.sees * 100);
		else printf("no real difference (%+.1f%%)", (s - 1) * 100);
		printf("%s\n", q->c.by_file && q->real ? " [by files]" : "");
	}
	printf("\n%d faster, %d slower, %d no real difference, %d vary too much to say", faster, slower, same, unsure);
	if (broken) printf(", %d not judged", broken);
	printf(".\n");
	if (broken * 2 > n) printf("! MOST TESTS COULDN'T BE JUDGED: measure again, with nothing else at work.\n");
	if (left) printf("%d rounds were left out: others had over a fifth of the processor, or its clock was down (--anyway takes them too).\n", left);
	if (!all && same + unsure) printf("(--all shows those too.)\n");
	printf("A difference counts here if it's over %.0f%%, and if chance would make even one like it, among all %d tests, less than once in 20 comparisons.\n", least * 100, judged);
	if (na == 1 && nb == 1) printf("With one run a side, what each test is known to move by from run to run is counted in, and that hides small differences.\n"
		"Give three of each, taken in turns (A1.json,A2.json,A3.json B1.json,B2.json,B3.json), to see more.\n");
end:
	for (int i = 0; i < n; i++) { side_free(&sa[i]); side_free(&sb[i]); }
	free(p); free(sa); free(sb); free(ps); free(which); free(real); free(ca90); free(cb90);
	close_all(a, na); close_all(b, nb);
	return 0;
}

/* ---- Several results of the same thing: which tests differ, and how small a change could be seen in each? ---- */

struct row { const char *name, *unit; double middle; struct spread s; double sees; };
static int by_sees(const void *a, const void *b)
{
	const struct row *x = a, *y = b;
	return (x->sees < y->sees) - (x->sees > y->sees);
}

int spread(char **f, int n)
{
	struct json **j = open_all(f, n);
	if (!j) return 2;
	if (n < 2) { fprintf(stderr, "g4-bench: spread takes two results or more, of the same Mac with nothing changed\n"); close_all(j, n); return 2; }
	const struct json *t = json_get(j[0], "tests");
	struct row *r = calloc((size_t)json_len(t) + 1, sizeof *r);
	int c = 0, sure = 0, left = 0;
	double *usual = calloc((size_t)n + 1, sizeof *usual);
	for (int i = 0; i < n; i++) usual[i] = usual_clock(j[i]);
	for (int i = 1; i < n; i++) {
		differs(j[0], j[i], "mac", "model", "Mac");
		differs(j[0], j[i], "system", "kernel_build", "kernel");
		differs(j[0], j[i], "system", "c_library_code", "C library");
	}
	for (t = t ? t->child : NULL; t; t = t->next) {
		struct side s = { n, calloc((size_t)n, sizeof(int)), calloc((size_t)n, sizeof(double *)) };
		struct change ch;
		struct row *q = &r[c];
		q->name = json_str(t, "name", ""); q->unit = json_str(t, "unit", "");
		for (int i = 0; i < n; i++) {
			const struct json *x = find(j[i], q->name);
			s.medians[i] = medians_of(good(x) ? x : NULL, usual[i], &s.rounds[i], &left);
		}
		if (spread_of(&s, &q->s) && change_between(&s, &s, 1, 0, &ch)) { q->middle = side_middle(&s); q->sees = ch.sees; sure += q->s.sure; c++; }
		side_free(&s);
	}
	qsort(r, (size_t)c, sizeof *r, by_sees);
	free(usual);
	printf("%d results, %d tests in all of them. The ones that differ most come first.\n(%d rounds left out: others had over a fifth of the processor, or its clock was down.)\n\n  %-36s %-16s %14s %14s %14s %16s\n", n, c, left, "", "in the middle", "start to start", "round to round", "least to most", "smallest to show");
	for (int i = 0; i < c; i++) {
		char a[32];
		const struct row *q = &r[i];
		printf("  %-36s %9s %-6s %12.1f%%%c %13.1f%% %13.1f%% %15.1f%%\n", q->name, brief(q->middle, a, sizeof a), q->unit, q->s.starts * 100, q->s.sure ? '*' : ' ', q->s.rounds * 100, q->s.range * 100, q->sees * 100);
	}
	printf("\n* %d differ from start to start by more than their rounds explain (of %d, some %.0f would by chance).\n"
		"Smallest to show: the change of ONE test, looked at alone, that %d results before and %d after could tell from chance. For all tests at once it's more.\n", sure, c, c * 0.05, n, n);
	free(r);
	close_all(j, n);
	return 0;
}
