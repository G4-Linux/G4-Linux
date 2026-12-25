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
 *   up     while the processor is awake it looks every 120 ms, however the work began, and
 *          goes up once the processor has been three quarters busy for that long; if it was
 *          busy for a part of it, it looks every 40 ms for a second. And, as ever, after a
 *          second half busy
 *   down   after so many seconds in a row under a fifth busy (patience: 8 on the battery, 30
 *          on the power adapter, so that a click after some reading finds full speed): so
 *          never up and down in quick turns
 *   less   if it went up for next to nothing (under half a second of work until it became
 *          quiet), it waits for twice as long a piece of work the next time, and four times
 *          after another; work worth it sets that right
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
	int patience;                   /* it goes down after so many quiet seconds in a row (0: 8) */
	int quiet, wasted;              /* quiet seconds in a row; times up for nothing in a row */
	long long total, busy;          /* the processor's time and what of it was busy, at the last second's look (ms) */
	long long up_busy, work;        /* ... busy as it went up, and after the last second that wasn't quiet */
	struct { long long total, busy; } seen[15]; int n;     /* ... at the looks in between, the newest first */
};

/* How long the processor must have been busy (ms), and how often it's looked at: while it's awake, and closely. */
static inline int speed_need(const struct speed *s) { return 120 << s->wasted; }
#define SPEED_AWAKE 120
#define SPEED_EVERY 40

static inline int speed_goes_up(struct speed *s, long long busy)
{
	s->high = 1; s->quiet = 0; s->close = 0; s->n = 0; s->up_busy = s->work = busy;
	return SPEED_UP;
}

/* A look at the lowest speed: the next one SPEED_EVERY later if s->close, or SPEED_AWAKE. */
static inline int speed_look(struct speed *s, long long total, long long busy)
{
	int i = 0;
	if (s->high) return SPEED_STAYS;
	if (s->close) s->close = s->close > SPEED_EVERY ? s->close - SPEED_EVERY : 0;
	else if (s->n && 100 * (busy - s->seen[0].busy) >= 40 * (total - s->seen[0].total)) s->close = 1000;
	else s->n = 0;                          /* (nothing much: it begins anew from here) */
	while (i < s->n && total - s->seen[i].total < speed_need(s)) i++;
	if (i < s->n && 100 * (busy - s->seen[i].busy) >= 75 * (total - s->seen[i].total)) return speed_goes_up(s, busy);
	if (s->n < (int)(sizeof s->seen / sizeof *s->seen)) s->n++;
	for (i = s->n - 1; i > 0; i--) s->seen[i] = s->seen[i - 1];
	s->seen[0].total = total; s->seen[0].busy = busy;
	return SPEED_STAYS;
}

/* The look every second. */
static inline int speed_second(struct speed *s, long long total, long long busy)
{
	int pc = s->total && total > s->total ? (int)(100 * (busy - s->busy) / (total - s->total)) : 0;
	s->total = total; s->busy = busy;
	if (!s->high) return pc >= 50 ? speed_goes_up(s, busy) : speed_look(s, total, busy);
	if (pc >= 20) { s->quiet = 0; s->work = busy; }
	else if (++s->quiet >= (s->patience ? s->patience : 8)) {
		s->high = 0; s->quiet = 0; s->n = 0;
		s->wasted = s->work - s->up_busy < 500 ? s->wasted + (s->wasted < 2) : 0;
		return SPEED_DOWN;
	}
	return SPEED_STAYS;
}

#endif
