/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * power-speed.c: Automatic's rules (shell/power-speed.h) on loads of every shape, against the rules they replace: a look a
 * second, up at half busy. A look between the seconds comes only if the processor is at work then (g4-power.c: rest()). A model of a Mac: work waits its turn, takes longer at the lowest speed, and stands still while the
 * speed changes; the processor's time is counted as Linux does (a tick of 4 ms, told in tens of ms). Times here come from the
 * model (the speeds and the 35 ms of a 12-inch PowerBook, or a 7447A's half speed and 2 ms), not from a Mac.
 *   gcc -O2 -Wall -o t scripts/tests/power-speed.c && ./t
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../shell/power-speed.h"

struct mac { double low; int stop; };
static const struct mac pb12 = {765.0 / 998.0, 35}, a7447 = {0.5, 2};
struct job { double at, work; int key; };          /* ms; work at full speed; begun by a key or a click */
struct result { int ups, downs, looks; double shortest_up, shortest_down, late, end, first, down, mean; };   /* late: how much later than at full speed all along, all jobs together; first, down: when it first went up, and down; looks: those between the seconds */
static int patience = 8;                           /* 8 on the battery, 30 on the adapter */

static int fails;
#define CHECK(ok, ...) do { int o_ = (ok); printf("%s ", o_ ? "ok  " : "FAIL"); printf(__VA_ARGS__); printf("\n"); fails += !o_; } while (0)
static double rnd(void) { return rand() / (RAND_MAX + 1.0); }

static struct result run(const struct mac *m, int new_rules, const struct job *j, int n, double ms, double noise, int from_low)
{
	struct result r = {.shortest_up = 1e9, .shortest_down = 1e9};
	struct speed s = {.high = !from_low, .patience = patience};
	double todo = 0, full = 0, busy = 0, total = 0, stop = 0, left = 0, changed = -1e9;
	long long next = 1000 - (long long)(1000 * rnd()), look = 0, old_t = 0, old_b = 0;
	int a = 0, quiet = 0, waits[4096], nw = 0; double fulls[4096];
	for (double t = 0; t < ms; t += 4) {
		while (a < n && j[a].at <= t) { todo += j[a].work; full += j[a].work; if (nw < 4096) { waits[nw] = a; fulls[nw++] = full; } a++; }
		/* this tick */
		int b = 0;
		if (stop > 0) { stop -= 4; b = 1; }
		else if (todo > 0) { double w = 4 * (s.high ? 1 : m->low); if (w > todo) w = todo; todo -= w; left += w; b = 1; }
		else if (rnd() < noise) b = 1;
		busy += 4 * b; total += 4;
		if (full > 0) { double done = full - todo; while (nw > 0 && fulls[0] <= done + 1e-6) { r.late += t + 4 - j[waits[0]].at - j[waits[0]].work; memmove(waits, waits + 1, --nw * sizeof *waits); memmove(fulls, fulls + 1, nw * sizeof *fulls); r.end = t + 4; } }
		if (stop > 0) continue;
		long long T = (long long)total / 10 * 10, B = (long long)busy / 10 * 10; int what = SPEED_STAYS;
		if (new_rules) {
			if (t >= next) { what = speed_second(&s, T, B); next += 1000; look = (long long)t + (s.close ? SPEED_EVERY : SPEED_AWAKE); }
			else if (!s.high && b && t >= look) { what = speed_look(&s, T, B); r.looks++; look = (long long)t + (s.close ? SPEED_EVERY : SPEED_AWAKE); }
		} else if (t >= next) {
			int pc = T > old_t ? (int)(100 * (B - old_b) / (T - old_t)) : 0; old_t = T; old_b = B; next += 1000;
			if (pc >= 50) { quiet = 0; if (!s.high) { s.high = 1; what = SPEED_UP; } }
			else if (pc < 20) { if (++quiet >= 8 && s.high) { s.high = 0; what = SPEED_DOWN; } }
			else quiet = 0;
		}
		if (what != SPEED_STAYS) {
			double d = t - changed;
			if (what == SPEED_UP) { if (!r.ups++) r.first = t; if (d < r.shortest_down) r.shortest_down = d; } else { if (!r.downs++) r.down = t; if (d < r.shortest_up) r.shortest_up = d; }
			changed = t; stop = m->stop;
		}
	}
	(void)left;
	return r;
}

/* the same load a hundred times, the second's look falling anywhere */
static struct result many(const struct mac *m, int rules, const struct job *j, int n, double ms, double noise)
{
	struct result all = {.shortest_up = 1e9, .shortest_down = 1e9};
	srand(20261224);
	for (int i = 0; i < 100; i++) {
		struct result r = run(m, rules, j, n, ms, noise, 1);
		all.ups += r.ups; all.downs += r.downs; all.late += r.late / 100; all.looks += r.looks;
		all.mean += r.first / 100; if (r.first > all.first) all.first = r.first;      /* (the longest of the hundred) */
		if (r.shortest_up < all.shortest_up) all.shortest_up = r.shortest_up;
		if (r.shortest_down < all.shortest_down) all.shortest_down = r.shortest_down;
	}
	return all;
}

int main(void)
{
	static struct job j[4096];     /* (whether a key began it makes no difference any more) */
	const struct mac *macs[] = {&pb12, &a7447}; const char *names[] = {"12-inch", "7447A"};
	for (int k = 0; k < 2; k++) {
		const struct mac *m = macs[k]; struct result o, w; int n;
		printf("== %s\n", names[k]);
		w = run(m, 1, NULL, 0, 3600e3, 0.05, 1);
		CHECK(w.ups == 0, "an hour at rest (5%% busy): no change (%d)", w.ups);
		CHECK(w.looks < 6 * 3600, "... and %.1f looks a second on the way, each while the processor is awake anyway", w.looks / 3600.0);
		w = run(m, 1, NULL, 0, 20e3, 0.03, 0);
		CHECK(w.downs == 1 && w.down >= 7000 && w.down <= 10000, "from full speed, down after 8 quiet seconds (%.1f s)", w.down / 1000);
		patience = 30; w = run(m, 1, NULL, 0, 50e3, 0.03, 0); patience = 8;
		CHECK(w.downs == 1 && w.down >= 29000 && w.down <= 32000, "... and after 30 on the power adapter (%.1f s)", w.down / 1000);
		static const double works[] = {200, 500, 1000, 3000};
		for (int i = 0; i < 4; i++) {
			j[0] = (struct job){1500, works[i], 1};
			o = many(m, 0, j, 1, 14e3, 0.02); w = many(m, 1, j, 1, 14e3, 0.02);
			CHECK(w.late <= o.late + (works[i] < 400 ? 10 : 0), "%4.0f ms of work: done %3.0f ms later than at full speed all along; before, %3.0f", works[i], w.late, o.late);
		}
		j[0] = (struct job){1500, 3000, 0};
		o = many(m, 0, j, 1, 14e3, 0.02); w = many(m, 1, j, 1, 14e3, 0.02);
		CHECK(w.late < o.late, "3 s of work nobody asked for: %3.0f ms later; before, %3.0f", w.late, o.late);
		CHECK(w.ups == 100 && w.first - 1500 <= 200, "... at full speed after %.0f ms, %.0f at the latest; before, %.0f and %.0f", w.mean - 1500, w.first - 1500, o.mean - 1500, o.first - 1500);
		for (n = 0; n < 600; n++) j[n] = (struct job){1500 + 6 * n, 5, 0};
		o = many(m, 0, j, n, 14e3, 0.02); w = many(m, 1, j, n, 14e3, 0.02);
		CHECK(w.ups == 100 && w.first - 1500 <= 200, "600 small programs one after another (5 of every 6 ms busy): after %.0f ms, %.0f at the latest; before, %.0f and %.0f", w.mean - 1500, w.first - 1500, o.mean - 1500, o.first - 1500);
		for (n = 0; n < 600; n++) j[n] = (struct job){1000 + 500 * n, 25, 0};
		w = run(m, 1, j, n, 305e3, 0.02, 1);
		CHECK(w.ups == 0, "a cursor that blinks twice a second, 25 ms of work each: no change (%d)", w.ups);
		for (n = 0; n < 600; n++) j[n] = (struct job){1000 + 200 * n, 25, 1};
		w = run(m, 1, j, n, 125e3, 0.02, 1);
		CHECK(w.ups == 0, "typing for two minutes, 25 ms of work a key: no change (%d)", w.ups);
		for (n = 0; n < 200; n++) j[n] = (struct job){1000 + 15000 * n, m == &a7447 ? 45 : 70, 1};
		w = run(m, 1, j, n, 3000e3, 0.02, 1);
		CHECK(w.ups <= 2, "a key with %d ms of work every 15 s, for 50 minutes: up %d times", m == &a7447 ? 45 : 70, w.ups);
		for (n = 0; n < 200; n++) j[n] = (struct job){1000 + 15000 * n, 170, 1};
		w = run(m, 1, j, n, 3000e3, 0.02, 1);
		CHECK(w.ups <= 4, "a key with 170 ms of work every 15 s, for 50 minutes: up %d times, then it's learnt", w.ups);
		for (n = 0; n < 200; n++) j[n] = (struct job){1000 + 15000 * n, n < 100 ? 120 : 1500, 1};
		w = run(m, 1, j, n, 3000e3, 0.02, 1);
		CHECK(w.ups >= 100, "then real work every time: up again (%d)", w.ups);
		/* anything at all: never down sooner than 7 s after going up (8 looks), and in all no slower than before */
		srand(7); double lo = 0, ln = 0, su = 1e9; int uo = 0, un = 0;
		for (int i = 0; i < 400; i++) {
			double at = 0; n = 0;
			while (at < 290e3 && n < 4000) { at += rnd() < 0.5 ? 100 * rnd() : 20000 * rnd() * rnd(); double e = rnd(); j[n].work = 4 + 4000 * e * e * e * e * e; j[n].at = at; j[n++].key = rnd() < 0.7; }
			unsigned seed = rand(); srand(seed); o = run(m, 0, j, n, 300e3, 0.03, 1); srand(seed); w = run(m, 1, j, n, 300e3, 0.03, 1); srand(seed + 1);
			lo += o.late; ln += w.late; uo += o.ups; un += w.ups; if (w.shortest_up < su) su = w.shortest_up;
		}
		CHECK(su >= 7000, "400 loads of every shape, 33 hours: never down sooner than %.1f s after going up", su / 1000);
		CHECK(ln < lo, "... and the work waited %.0f s in all; before, %.0f (up %d times; before, %d)", ln / 1000, lo / 1000, un, uo);
	}
	printf(fails ? "%d FAILED\n" : "all as it should be\n", fails);
	return !!fails;
}
