/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * When Energy Saver's "Automatic" changes the processor's speed: only the rules, with
 * nothing in them but numbers. g4-power.c reads the load and changes the speed;
 * scripts/tests/power-speed.c tries the rules on loads of every shape.
 *
 * A change goes through the PMU on most G4 laptops, and stops the processor for some
 * 35 ms. At the lowest speed of a 12-inch (765 of 998 MHz) work loses that much in
 * 150 ms: a shorter piece of work is done sooner at the speed it began at, and a
 * longer one is better off with the change, the earlier the better. So:
 *
 *   up     after a key or a click, or a second a quarter busy, it looks closely (every
 *          40 ms, for 2 s and 1 s) and goes up once the processor has been three quarters
 *          busy for 120 ms; and, as ever, after a second half busy
 *   down   after 8 seconds in a row under a fifth busy, as ever: so never up and down
 *          in quick turns
 *   less   if it went up for next to nothing (under half a second of work until it went
 *          down again), it waits for twice as long a piece of work the next time, and
 *          four times after another; work worth it sets that right
 *
 * The 7447A changes by itself, between full and half speed, in 1 or 2 ms and without
 * stopping, and at half speed work takes twice as long, so it gains twice as much. The
 * rules are the same: a shorter look would save it some 20 ms more, but typing alone
 * would then ask for full speed, which is also a higher voltage.
 */
#ifndef POWER_SPEED_H
#define POWER_SPEED_H

enum { SPEED_STAYS, SPEED_UP, SPEED_DOWN };

struct speed {
	int high;                       /* it's at full speed */
	int close;                      /* how much longer it looks closely, ms */
	int quiet, wasted;              /* quiet seconds in a row; times up for nothing in a row */
	long long total, busy;          /* the processor's time and what of it was busy, at the last second's look (ms) */
	long long up_busy;              /* ... busy as it went up */
	struct { long long total, busy; } seen[15]; int n;     /* ... at the close looks, the newest first */
};

/* How long the processor must have been busy (ms), and how often it's looked at closely. */
static inline int speed_need(const struct speed *s) { return 120 << s->wasted; }
#define SPEED_EVERY 40

/* Look closely for ms from now on (a key, a click, or something has begun). */
static inline void speed_closely(struct speed *s, int ms, long long total, long long busy)
{
	if (s->high) return;
	if (!s->close) { s->seen[0].total = total; s->seen[0].busy = busy; s->n = 1; }
	if (s->close < ms) s->close = ms;
}

static inline int speed_goes_up(struct speed *s, long long busy)
{
	s->high = 1; s->quiet = 0; s->close = 0; s->up_busy = busy;
	return SPEED_UP;
}

/* A close look. */
static inline int speed_close_look(struct speed *s, long long total, long long busy)
{
	int i = 0;
	if (s->high || !s->close) return SPEED_STAYS;
	s->close = s->close > SPEED_EVERY ? s->close - SPEED_EVERY : 0;
	while (i < s->n && total - s->seen[i].total < speed_need(s)) i++;
	if (i < s->n && 100 * (busy - s->seen[i].busy) >= 75 * (total - s->seen[i].total)) return speed_goes_up(s, busy);
	if (s->n < (int)(sizeof s->seen / sizeof *s->seen)) s->n++;
	for (i = s->n - 1; i > 0; i--) s->seen[i] = s->seen[i - 1];
	s->seen[0].total = total; s->seen[0].busy = busy;
	return SPEED_STAYS;
}

/* The look every second, and the only one at rest. */
static inline int speed_second(struct speed *s, long long total, long long busy)
{
	int pc = s->total && total > s->total ? (int)(100 * (busy - s->busy) / (total - s->total)) : 0;
	s->total = total; s->busy = busy;
	if (!s->high) {
		if (pc >= 50) return speed_goes_up(s, busy);
		if (pc >= 25) speed_closely(s, 1000, total, busy);
		return SPEED_STAYS;
	}
	if (pc >= 20) s->quiet = 0;
	else if (++s->quiet >= 8) {
		s->high = 0; s->quiet = 0;
		s->wasted = busy - s->up_busy < 500 ? s->wasted + (s->wasted < 2) : 0;
		return SPEED_DOWN;
	}
	return SPEED_STAYS;
}

#endif
