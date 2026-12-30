/* SPDX-License-Identifier: GPL-2.0-or-later */
/* recorded on|off < FILE: what probe.py --watch wrote on a real Mac, its packets one by one through the driver. For each: the step, the time, fingers
 * (0, 1, 2), what moved the pointer (x, y), the button, and what turned the wheel (parts of a step down and across, whole steps). For run.sh. */
#include "pretend.h"
static struct input_dev *named(const char *n) { int i; for (i = 0; i < 16; i++) if (devices[i] && !strcmp(devices[i]->name, n)) return devices[i]; return NULL; }
int main(int c, char **v)
{
	static char l[4096]; int all = 0, step = -1; memcpy(one, "tpad\1\x90\3\4", 8); one_len = 8; adbhid_init();
#ifdef TWO
	if (c > 1 && !strcmp(v[1], "on") && two_finger_scroll_set("1", &use_two_finger_scroll)) return 1;
#endif
	while (fgets(l, sizeof l, stdin)) {
		char *s, *e; double t; char h[64]; int n;
		if (!strncmp(l, "Every packet", 12)) { all = 1; continue; }
		if (!all) continue;
		if (sscanf(l, "step %d", &step) == 1) continue;
		for (s = l; sscanf(s, "%lf %63[0-9a-f]%n", &t, h, &n) == 2; s += n) {
			unsigned char b[32] = { 0x3c }; int k = 1, left = 0; unsigned q; struct input_dev *p = named("ADB mouse"), *w = named("ADB trackpad scrolling");
			for (e = h; k < 32 && sscanf(e, "%2x", &q) == 1; e += 2) b[k++] = q;
			memset(p->wheels, 0, sizeof p->wheels); if (w) memset(w->wheels, 0, sizeof w->wheels);
			jiffies = step * 1000000UL + (unsigned long)(t * 1000 + .5); at = 0; q = k < 5 ? 1 : b[4] & 8 ? 0 : b[4] & 0x80 ? 1 : 2; interrupt = 1; adbhid_mouse_input(b, k, 1); interrupt = 0; left = strstr(said, " 1 272 1") != NULL;
			printf("%d %.3f %u  %d %d %d  %d %d %d %d\n", step, t, q, p->wheels[REL_X], p->wheels[REL_Y], left, w ? w->wheels[REL_WHEEL_HI_RES] : 0, w ? w->wheels[REL_HWHEEL_HI_RES] : 0, w ? w->wheels[REL_WHEEL] : 0, w ? w->wheels[REL_HWHEEL] : 0);
		}
	}
	return 0;
}
