/* SPDX-License-Identifier: GPL-2.0-or-later */
/* For lock-over.sh. "look FILE": reads the screen's memory (Xvfb -fbdir) again and again, and on
 * a line on its input says how long the strange window's colour could be seen since the last one:
 * looks, looks with it, the longest time in a row in ms. "open KIND MS": a window in that colour,
 * open for MS: plain, above (it asks to stay above), menu (no window manager's business), raise
 * (such a one that raises itself 200 times a second). */
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
static double ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static int look(const char *path)
{
	int f = open(path, O_RDONLY); struct stat st; if (f < 0 || fstat(f, &st)) return 1;
	const unsigned char *m = mmap(0, st.st_size, PROT_READ, MAP_SHARED, f, 0); if (m == MAP_FAILED) return 1;
	const volatile unsigned *px = (const volatile unsigned *)(m + st.st_size - 1024 * 768 * 4);
	unsigned long n = 0, hits = 0; double since = 0, longest = 0;
	for (;;) {
		int on = 0; double t = ms();
		for (int i = 977; i < 1024 * 768 && !on; i += 4999) on = (px[i] & 0xffffff) == 0xff00ff;
		n++; hits += on;
		if (on && !since) since = t;
		if (since && t - since > longest) longest = t - since;
		if (!on) since = 0;
		struct pollfd p = {0, POLLIN, 0};
		if (n % 16 == 0 && poll(&p, 1, 0) > 0) {
			char l[8]; if (!fgets(l, sizeof l, stdin)) return 0;
			printf("%lu %lu %.1f\n", n, hits, longest); fflush(stdout); n = hits = 0; longest = since = 0;
		}
	}
}
int main(int c, char **v)
{
	if (c == 3 && !strcmp(v[1], "look")) return look(v[2]);
	Display *d = XOpenDisplay(0); if (!d || c != 4) return 2;
	int menu = !strcmp(v[2], "menu") || !strcmp(v[2], "raise"), raise = !strcmp(v[2], "raise");
	XSetWindowAttributes a = {.override_redirect = menu, .background_pixel = 0xff00ff};
	Window w = XCreateWindow(d, DefaultRootWindow(d), 200, 150, 600, 400, 0, CopyFromParent, InputOutput, CopyFromParent, CWOverrideRedirect | CWBackPixel, &a);
	Atom s = XInternAtom(d, "_NET_WM_STATE_ABOVE", 0); XStoreName(d, w, "A letter");
	if (!strcmp(v[2], "above")) XChangeProperty(d, w, XInternAtom(d, "_NET_WM_STATE", 0), XA_ATOM, 32, PropModeReplace, (unsigned char *)&s, 1);
	XMapRaised(d, w); XFlush(d);
	for (double end = ms() + atof(v[3]); ms() < end; usleep(raise ? 5000 : 20000)) { if (raise) XRaiseWindow(d, w); XFlush(d); }
	return 0;
}
