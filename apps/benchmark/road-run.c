/* SPDX-License-Identifier: GPL-2.0-or-later */
/* g4-benchmark --road: how fast pictures go to the graphics chip, come back, and move within its memory. The page (road.c) starts it, as a
 * program of its own: it's stopped by ending it, and whatever X says no to ends only this.
 *
 * It works with a window that nobody sees: redirected (XComposite), it has a picture of its own in the chip's memory, as every window has
 * while the desktop's effects are on. An ordinary pixmap wouldn't do: with 32 MB nouveau keeps those in main memory. So nothing flickers,
 * and the desktop has nothing to draw because of it.
 *
 * Each figure is a picture of 1000 x 640, as large as a web page's. Asking is quick, the work comes later: so each few are followed by one
 * pixel read back, which can't be answered before they're done. After each line it waits for one, and the page draws meanwhile:
 *
 *   ready                 before the first
 *   up|back|chip PART MB/s     one sample, a fifth of a second; PART of this road is done, 0 to 1
 *   up|back|chip done MB/s     the middle of its samples
 *   sorry WHY             it can't be measured here
 *   end                                                                                                                                  */
#include "app.h"

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/XShm.h>
#include <X11/extensions/Xcomposite.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ipc.h>
#include <sys/prctl.h>
#include <sys/shm.h>
#include <time.h>
#include <unistd.h>

enum { WIDE = 1000, HIGH = 640, BY = 74, SAMPLES = 20 };	/* BY: how far the chip moves it, as a page that scrolls */
#define SAMPLE 0.2	/* seconds */
#define PIECE 0.04	/* so long until the next pixel read back: what's still under way when it's stopped */

static Display *d;
static Window window;
static GC gc;
static XImage *there, *back;
static XShmSegmentInfo seg[2];
static int wrong;

static int on_error(Display *q, XErrorEvent *e) { (void)q; if (!wrong) wrong = e->error_code; return 0; }

static double now(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

/* A line, and its answer: without one the page is gone */
static void say(const char *fmt, ...) G_GNUC_PRINTF(1, 2);
static void say(const char *fmt, ...)
{
	va_list a;
	va_start(a, fmt);
	vprintf(fmt, a);
	va_end(a);
	putchar('\n');
	if (fflush(stdout)) exit(0);
	for (int c; (c = getchar()) != '\n';) if (c == EOF) exit(0);
}

static void sorry(const char *why)
{
	say("sorry %s", why);
	exit(1);
}

static XImage *shared(int i)
{
	XImage *m = XShmCreateImage(d, DefaultVisual(d, DefaultScreen(d)), 24, ZPixmap, NULL, &seg[i], WIDE, HIGH);
	if (!m || m->bits_per_pixel != 32 || m->bytes_per_line != WIDE * 4) sorry("the display doesn't have 32 bits for a pixel");
	seg[i].shmid = shmget(IPC_PRIVATE, WIDE * HIGH * 4, IPC_CREAT | 0600);
	seg[i].shmaddr = m->data = shmat(seg[i].shmid, NULL, 0);
	seg[i].readOnly = False;
	if (seg[i].shmid < 0 || m->data == (char *)-1) sorry("there's no memory to share with the display");
	XShmAttach(d, &seg[i]);
	XSync(d, False);
	shmctl(seg[i].shmid, IPC_RMID, NULL);	/* it goes when both have let go of it, whatever happens */
	if (wrong) sorry("the display can't share memory with this program");
	return m;
}

/* One pixel read back: all that was asked before is done */
static void done(void)
{
	XImage *i = XGetImage(d, window, 0, 0, 1, 1, AllPlanes, ZPixmap);
	if (i) XDestroyImage(i); else wrong = 1;
}

enum { UP, BACK, CHIP };
static const char *const names[] = { "up", "back", "chip" };

static void once(int road)
{
	if (road == UP) XShmPutImage(d, window, gc, there, 0, 0, 0, 0, WIDE, HIGH, False);
	else if (road == BACK) { if (!XShmGetImage(d, window, back, 0, 0, AllPlanes)) wrong = 1; }
	else XCopyArea(d, window, window, gc, 0, BY, WIDE, HIGH - BY, 0, 0);
}

static double sample(int road, int *pieces)
{
	double began = now(), last = began, t;
	long n = 0;
	do {
		for (int i = 0; i < *pieces; i++, n++) once(road);
		if (road != BACK) done();
		t = now();
		/* (at most twice as many as before: the first can be far too quick) */
		int fit = t > last ? (int)(*pieces * PIECE / (t - last)) : *pieces * 2;
		*pieces = CLAMP(fit, 1, MIN(*pieces * 2, 500));
		last = t;
	} while (t - began < SAMPLE && !wrong);
	if (wrong) sorry("the display said no");
	return (double)n * WIDE * (road == CHIP ? HIGH - BY : HIGH) * 4 / (t - began) / 1e6;
}

static int by_size(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }

/* Did it really get there? What's in the window has to be the picture that was sent, from line FROM on. */
static void check(int from)
{
	const uint32_t *a = (const uint32_t *)(void *)there->data + from * WIDE, *b = (const uint32_t *)(void *)back->data;
	memset(back->data, 0, WIDE * HIGH * 4);
	if (!XShmGetImage(d, window, back, 0, 0, AllPlanes) || wrong) sorry("the display said no");
	for (int i = 0; i < WIDE * (HIGH - from); i++) if ((a[i] ^ b[i]) & 0xffffff) sorry("what came back isn't what was sent");
}

int road_run(void)
{
	int op, ev, er, s;
	prctl(PR_SET_PDEATHSIG, SIGKILL);
	if (!(d = XOpenDisplay(NULL))) sorry("there's no display");
	XSetErrorHandler(on_error);
	s = DefaultScreen(d);
	if (DisplayWidth(d, s) < WIDE || DisplayHeight(d, s) < HIGH) sorry("the screen is too small");
	if (DefaultDepth(d, s) != 24) sorry("the display doesn't have 24 bits for a pixel's colour");
	if (!XShmQueryExtension(d)) sorry("the display can't share memory");
	if (!XQueryExtension(d, "Composite", &op, &ev, &er)) sorry("the display can't keep a window's picture by itself");
	XSetWindowAttributes a = { .override_redirect = True };
	Window top = XCreateWindow(d, RootWindow(d, s), -20, -20, 1, 1, 0, 24, InputOutput, DefaultVisual(d, s), CWOverrideRedirect, &a);
	/* (at the screen's corner by its numbers: X reads nothing back into shared memory from beyond the edge) */
	window = XCreateWindow(d, top, 20, 20, WIDE, HIGH, 0, 24, InputOutput, DefaultVisual(d, s), 0, NULL);
	XCompositeRedirectWindow(d, window, CompositeRedirectManual);
	XMapWindow(d, window);
	XMapWindow(d, top);
	XGCValues v = { .graphics_exposures = False };
	gc = XCreateGC(d, window, GCGraphicsExposures, &v);
	there = shared(0);
	back = shared(1);
	uint32_t *p = (uint32_t *)(void *)there->data;
	for (uint32_t i = 0; i < WIDE * HIGH; i++) p[i] = (i * 2654435761u) >> 8;

	/* pictures for a second and a half, not counted: a processor that saves power is at full speed by then */
	int pieces[3] = { 1, 1, 1 };
	say("ready");
	for (double end = now() + 1.5; now() < end;) sample(UP, &pieces[UP]);
	for (int road = UP; road <= CHIP; road++) {
		double got[SAMPLES];
		sample(road, &pieces[road]);
		for (int i = 0; i < SAMPLES; i++) {
			got[i] = sample(road, &pieces[road]);
			say("%s %.3f %.1f", names[road], (i + 1) / (double)SAMPLES, got[i]);
		}
		qsort(got, SAMPLES, sizeof *got, by_size);
		once(UP);
		if (road == CHIP) once(CHIP);
		check(road == CHIP ? BY : 0);
		say("%s done %.1f", names[road], (got[SAMPLES / 2 - 1] + got[SAMPLES / 2]) / 2);
	}
	say("end");
	XCloseDisplay(d);
	return 0;
}
