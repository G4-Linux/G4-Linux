/* SPDX-License-Identifier: MIT */
/* controlclick.h by itself: every order in which up to seven things can happen to the two buttons, Control, the switch and
 * the program in front. However it goes, X is told of a press for each release and a release for each press, and when
 * nothing is held any more, nothing is left down. */
#include <assert.h>
#include <stdio.h>
#include "controlclick.h"

enum { MAIN_P, MAIN_R, RIGHT_P, RIGHT_R, CONTROL, SWITCH, PAUSE, KINDS };
static long orders, odd;

static void go(struct controlclick c, int main_n, int right_n, int control, int down[4], int left)
{
	/* (nothing is held: nothing is down, and nothing is remembered) */
	if (!main_n && !right_n) assert(!down[1] && !down[3] && !c.held && !c.right);
	orders++;
	if (!left) return;
	for (int k = 0; k < KINDS; k++) {
		struct controlclick n = c;
		int d[4] = {0, down[1], 0, down[3]}, m = main_n, r = right_n, ctl = control;
		if ((k == MAIN_P && m) || (k == MAIN_R && !m) || (k == RIGHT_P && r) || (k == RIGHT_R && !r)) continue;
		if (k == CONTROL) ctl = !ctl;
		else if (k == SWITCH) n.off = !n.off;
		else if (k == PAUSE) n.paused = !n.paused;
		else {
			int press = k == MAIN_P || k == RIGHT_P, b = k <= MAIN_R ? 1 : 3, out = controlclick_filter(&n, b, press, ctl);
			if (b == 1) m = press; else r = press;
			if (out) {
				if (d[out] == press) odd++;     /* pressed twice, or let go twice */
				d[out] = press;
			}
			/* a press with Control is never the main button's as well, nor one without it the right one's */
			if (k == MAIN_P) assert(ctl && !n.off && !n.paused ? n.held && !d[1] : out == 1 && d[1]);
		}
		go(n, m, r, ctl, d, left - 1);
	}
}

int main(void)
{
	struct controlclick c = {0};
	int down[4] = {0};
	go(c, 0, 0, 0, down, 7);
	assert(!odd);
	/* A trackpad's tap and its button at once: the main button pressed twice, by two fingers, and let go twice. */
	for (int a = 0; a < 2; a++)
		for (int b = 0; b < 2; b++) {
			struct controlclick t = {0};
			int d[4] = {0};
			for (int i = 0; i < 4; i++) {
				int out = controlclick_filter(&t, 1, i < 2, i == 0 ? a : b);
				if (out) d[out] = i < 2;
			}
			assert(!d[1] && !d[3] && !t.held);
		}
	/* By the events' own times. */
	struct controlclick_span s = {0, 0};
	assert(!controlclick_was_down(&s, 5, 0));
	assert(controlclick_was_down(&s, 5, 1));        /* latched, by Sticky Keys */
	s.down = 100;
	assert(controlclick_was_down(&s, 100, 1) && !controlclick_was_down(&s, 99, 1));
	s.up = 160;
	assert(controlclick_was_down(&s, 130, 0) && !controlclick_was_down(&s, 160, 0) && !controlclick_was_down(&s, 90, 0));
	s.down = 200;
	assert(controlclick_was_down(&s, 230, 1) && !controlclick_was_down(&s, 180, 1) && !controlclick_was_down(&s, 230, 0));
	/* The keys. */
	struct controlclick_keys k = {0};
	controlclick_keys_add(&k, 10, 37);
	controlclick_keys_add(&k, 10, 37);
	controlclick_keys_add(&k, 10, 105);
	controlclick_keys_add(&k, 11, 37);
	assert(k.n == 3);
	controlclick_keys_remove(&k, 10, 105);
	assert(k.n == 2);
	controlclick_keys_remove(&k, 10, -1);
	assert(k.n == 1 && k.key[0].device == 11);
	for (int i = 0; i < 9; i++) controlclick_keys_add(&k, 12, i);
	assert(k.n == 4);
	printf("the driver's own sums: %ld orders, none leaves a button down\n", orders);
	return 0;
}
