/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * pacebench: things that move on a G4's desktop, each for some seconds, and the processor time X, the compositor,
 * the window manager and everything together took meanwhile (/proc/PID/schedstat or stat, /proc/stat). How many pictures
 * came of it the compositor says itself (g4-compositor --debug). For the pace of the pictures (compositor-pace.sh
 * has the rule's own test).
 *
 *   pacebench X-PID COMPOSITOR-PID WM-PID STAGE...
 *     drag W H SECONDS     a window of that size taken by its title bar and moved about, a hundred positions a second (XTEST)
 *     film HZ SECONDS      640 x 360 drawn so many times a second, in a window that stands still
 *     both HZ SECONDS      a window of 480 x 320 dragged while the film goes on
 *     open N               a window opened and closed N times
 *     dock N               a window put into the Dock and brought back N times
 *   (DISPLAY and XAUTHORITY as the desktop's. A click or key by a person meanwhile isn't looked for.)
 *   cc -O2 -o pacebench pacebench.c -lX11 -lXext -lXtst -lm
 */
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/XShm.h>
#include <X11/extensions/XTest.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ipc.h>
#include <sys/shm.h>
#include <time.h>
#include <unistd.h>

static Display *d;
static int pid[3];
static double t0;
static unsigned long long at[5];

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static void until(double t) { double s = t - now(); if (s > 0) { struct timespec n = {(time_t)s, (long)((s - (time_t)s) * 1e9)}; nanosleep(&n, NULL); } }
static void nap(double s) { until(now() + s); }

static unsigned long long ran(int p)
{
	/* (Its time so far, in ns: by schedstat, or, on a kernel without that, by the ticks in stat, 10 ms each.) */
	char f[64], line[1024]; unsigned long long n = 0, u = 0, k = 0;
	snprintf(f, sizeof f, "/proc/%d/schedstat", p);
	FILE *s = fopen(f, "r");
	if (s) { if (fscanf(s, "%llu", &n) != 1) n = 0; fclose(s); return n; }
	snprintf(f, sizeof f, "/proc/%d/stat", p);
	if (!(s = fopen(f, "r"))) return 0;
	if (fgets(line, sizeof line, s) && strrchr(line, ')')) sscanf(strrchr(line, ')') + 2, "%*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %llu %llu", &u, &k);
	fclose(s);
	return (u + k) * (1000000000ull / (unsigned long long)sysconf(_SC_CLK_TCK));
}
static unsigned long long busy(void)
{
	unsigned long long v[8] = {0};
	FILE *s = fopen("/proc/stat", "r");
	if (!s) return 0;
	if (fscanf(s, "cpu %llu %llu %llu %llu %llu %llu %llu %llu", v, v + 1, v + 2, v + 3, v + 4, v + 5, v + 6, v + 7) < 7) v[0] = 0;
	fclose(s);
	return (v[0] + v[1] + v[2] + v[5] + v[6]) * (1000000000ull / sysconf(_SC_CLK_TCK));
}
static void begin(void) { XSync(d, False); nap(0.7); for (int i = 0; i < 3; i++) at[i] = ran(pid[i]); at[3] = busy(); at[4] = ran(getpid()); t0 = now(); }
static void end(const char *what)
{
	double s = now() - t0;
	unsigned long long all = busy() - at[3];
	double me = (ran(getpid()) - at[4]) / 1e7 / s;
	printf("%-26s %5.2f s; %% of the processor: X %5.1f, compositor %5.1f, g4-wm %4.1f; this %4.1f; all %5.1f\n", what, s, (ran(pid[0]) - at[0]) / 1e7 / s,
	       (ran(pid[1]) - at[1]) / 1e7 / s, (ran(pid[2]) - at[2]) / 1e7 / s, me, all / 1e7 / s);
	fflush(stdout);
}

static Window window(const char *name, int x, int y, int w, int h)
{
	Window v = XCreateSimpleWindow(d, DefaultRootWindow(d), x, y, w, h, 0, 0, 0xf4f4f6);
	XSizeHints sh = {.flags = USPosition | PPosition, .x = x, .y = y};
	XClassHint ch = {(char *)"pacebench", (char *)"Pacebench"};
	XSetWMNormalHints(d, v, &sh); XSetClassHint(d, v, &ch); XStoreName(d, v, name);
	Pixmap p = XCreatePixmap(d, v, w, h, DefaultDepth(d, DefaultScreen(d)));       /* (something to look at) */
	GC g = XCreateGC(d, p, 0, NULL);
	XSetForeground(d, g, 0xf4f4f6); XFillRectangle(d, p, g, 0, 0, w, h);
	for (int i = 0; i < h / 22; i++) { XSetForeground(d, g, i % 5 ? 0x8a8a90 : 0x2f6fd6); XFillRectangle(d, p, g, 18, 14 + i * 22, (w - 36) * (60 + i * 37 % 40) / 100, 8); }
	XSetWindowBackgroundPixmap(d, v, p); XFreeGC(d, g);
	XSelectInput(d, v, StructureNotifyMask);
	XMapWindow(d, v); XSync(d, False);
	return v;
}
static void place(Window v, int *x, int *y) { Window c; XTranslateCoordinates(d, v, DefaultRootWindow(d), 0, 0, x, y, &c); }

/* A film: SysV shared memory, as players do without the chip's own scaler. */
static struct { Window w; GC g; XImage *im; XShmSegmentInfo s; int n; } film;
static void film_open(void)
{
	film.w = window("Film", 350, 330, 640, 360);
	film.g = XCreateGC(d, film.w, 0, NULL);
	film.im = XShmCreateImage(d, DefaultVisual(d, DefaultScreen(d)), DefaultDepth(d, DefaultScreen(d)), ZPixmap, NULL, &film.s, 640, 360);
	film.s.shmid = shmget(IPC_PRIVATE, (size_t)film.im->bytes_per_line * 360, IPC_CREAT | 0600);
	film.s.shmaddr = film.im->data = shmat(film.s.shmid, NULL, 0); film.s.readOnly = False;
	XShmAttach(d, &film.s); XSync(d, False); shmctl(film.s.shmid, IPC_RMID, NULL);
	nap(1.2);
}
static void film_picture(void)
{
	unsigned int c = 0x203040u + (unsigned int)film.n * 0x030201u;
	for (int y = 0; y < 360; y++) {
		unsigned int *q = (unsigned int *)(void *)(film.im->data + y * film.im->bytes_per_line);
		for (int x = 0; x < 640; x += 1) q[x] = c + (unsigned int)((x >> 4) * 0x040404);
	}
	XShmPutImage(d, film.w, film.g, film.im, 0, 0, 0, 0, 640, 360, False); XFlush(d); film.n++;
}
static void film_close(void) { XShmDetach(d, &film.s); XSync(d, False); XDestroyWindow(d, film.w); XSync(d, False); nap(0.8); }

static void drag(Window v, double secs, double film_hz)
{
	int x, y; place(v, &x, &y);
	int px = x + 200, py = y - 12;
	XTestFakeMotionEvent(d, -1, px, py, 0); XFlush(d); nap(0.3);
	XTestFakeButtonEvent(d, 1, True, 0); XFlush(d); nap(0.05);
	double a = now(), next = a;
	for (int i = 1; i <= secs * 100; i++) {
		double t = i / 100.0;
		XTestFakeMotionEvent(d, -1, px + (int)(110 * sin(t * 2.9)), py + (int)(60 * (1 - cos(t * 2.3))), 0); XFlush(d);
		if (film_hz > 0 && now() >= next) { film_picture(); next += 1 / film_hz; }
		until(a + t);
	}
	XTestFakeButtonEvent(d, 1, False, 0); XFlush(d);
}

int main(int argc, char **argv)
{
	if (argc < 5 || !(d = XOpenDisplay(NULL))) { fprintf(stderr, "pacebench X-PID COMPOSITOR-PID WM-PID STAGE...\n"); return 2; }
	for (int i = 0; i < 3; i++) pid[i] = atoi(argv[1 + i]);
	const char *s = argv[4];
	double v[3] = {0};
	for (int i = 0; i < 3 && 5 + i < argc; i++) v[i] = atof(argv[5 + i]);
	char what[80];
	if (!strcmp(s, "drag")) {
		Window w = window("Dragged", 130, 90, (int)v[0], (int)v[1]); nap(1.2);
		snprintf(what, sizeof what, "drag %dx%d", (int)v[0], (int)v[1]);
		begin(); drag(w, v[2], 0); end(what);
		XDestroyWindow(d, w);
	} else if (!strcmp(s, "film")) {
		film_open(); snprintf(what, sizeof what, "film %g a second", v[0]);
		begin(); double a = now(); for (int i = 0; i < v[0] * v[1]; i++) { film_picture(); until(a + (i + 1) / v[0]); } end(what); film_close();
	} else if (!strcmp(s, "both")) {
		film_open(); Window w = window("Dragged", 60, 70, 480, 320); nap(1.2);
		snprintf(what, sizeof what, "drag beside a film of %g", v[0]);
		begin(); drag(w, v[1], v[0]); end(what); XDestroyWindow(d, w); film_close();
	} else if (!strcmp(s, "open") || !strcmp(s, "dock")) {
		Window w = window("Opened", 200, 110, 620, 420); nap(1.2);
		snprintf(what, sizeof what, "%s, %d times", s[0] == 'o' ? "open and close" : "into the Dock and back", (int)v[0]);
		begin();
		for (int i = 0; i < v[0]; i++) {
			if (s[0] == 'o') XWithdrawWindow(d, w, DefaultScreen(d)); else XIconifyWindow(d, w, DefaultScreen(d));
			XFlush(d); nap(0.8);
			XMapWindow(d, w); XFlush(d); nap(0.8);
		}
		end(what); XDestroyWindow(d, w);
	} else return 2;
	XSync(d, False); nap(0.3);
	return 0;
}
