/* SPDX-License-Identifier: GPL-2.0-or-later */
/* chip: whether X's drawing on this Mac is right, and how fast it is, with no more than
 * Xlib and Render, so that two drivers for one chip can be compared (g4-rage128).
 *
 *   chip check           draws, reads the screen back and compares every pixel with the
 *                        same drawing done here: fills, copies each way over themselves,
 *                        odd sizes, raster operations, pictures put and read
 *   chip bench [SECONDS [WORDS]]  how many a second, SECONDS each (2): one line for each,
 *                        NAME TAB NUMBER TAB MILLISECONDS-EACH; only those with WORDS in
 *                        their name, if given
 *   chip text [SEED]     pages of letters of every kind X has (smooth, for flat panels, plain),
 *                        among fills and copies, on the screen and off it: one line for each,
 *                        NAME TAB a number made of all its pixels. The processor draws letters
 *                        with every driver, so two drivers' lines are the same if both are right
 *   chip show SECONDS    red, green, blue, white, grey and a ramp, filled by the chip in
 *                        the upper row and put by the processor in the lower: the rows
 *                        look the same if the chip and the processor agree on the colours
 *   chip pointer X Y     puts the pointer there
 *   chip alive           whether X answers
 *   chip vram            (root, no X needed) how fast the processor writes to and reads from
 *                        the chip's memory, as X's fbdev has it mapped (/dev/fb0) and as
 *                        "write combining" (resource0_wc), by 4, 8 and 16 bytes at a time: in
 *                        a part of it that isn't on the screen. What a moved window costs
 *                        on fbdev is this, times its size. Not while X is on r128: it keeps
 *                        pictures there
 *   chip clock           (root) the clock of the screen, and of the chip's own film picture
 *                        (XVideo), as the chip has them now. The film picture can do 125 MHz:
 *                        above that it must run at a half or a quarter
 *   chip film SECONDS    the colours of "show" again, the upper row as a film by XVideo with a
 *                        bar that moves through it, the lower by the processor. Only if
 *                        "clock" has said that it's right
 */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/Xrender.h>
#include <X11/extensions/sync.h>
#include <X11/extensions/XShm.h>
#include <X11/extensions/Xvlib.h>
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <linux/fb.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/ipc.h>
#include <sys/mman.h>
#include <sys/shm.h>
#include <time.h>
#include <unistd.h>

static Display *d;
static Window root, w;
static GC gc;
static Visual *vis;
static int depth, W, H;
static unsigned long all;                /* the bits of a pixel that are shown */

static double now(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec / 1e9;
}

static unsigned long rgb(int r, int g, int b)     /* 0 to 255 each, on this screen's visual */
{
	unsigned long m[3] = {vis->red_mask, vis->green_mask, vis->blue_mask}, p = 0;
	int c[3] = {r, g, b};
	for (int i = 0; i < 3; i++) {
		int sh = __builtin_ctzl(m[i]), n = __builtin_popcountl(m[i]);
		p |= ((unsigned long)c[i] >> (8 - n)) << sh;
	}
	return p;
}

static Window window(int x, int y, int ww, int hh, unsigned long bg)
{
	XSetWindowAttributes a = {.override_redirect = True, .background_pixel = bg, .event_mask = ExposureMask};
	Window n = XCreateWindow(d, root, x, y, ww, hh, 0, depth, InputOutput, vis, CWOverrideRedirect | CWBackPixel, &a);
	XMapRaised(d, n);
	return n;
}

/* ---- check ---- */

static uint32_t seed = 12345;
static uint32_t rnd(void) { return seed = seed * 1103515245u + 12345u; }
static uint32_t *model;                  /* what the window should show */
static int bad, tests;

static XImage *image(int ww, int hh)
{
	XImage *im = XCreateImage(d, vis, depth, ZPixmap, 0, NULL, ww, hh, 32, 0);
	im->data = malloc((size_t)im->bytes_per_line * hh);
	return im;
}

static void same(const char *what)
{
	XImage *g = XGetImage(d, w, 0, 0, W, H, AllPlanes, ZPixmap);
	long wrong = 0;
	int fx = -1, fy = -1;
	for (int y = 0; y < H; y++)
		for (int x = 0; x < W; x++)
			if ((XGetPixel(g, x, y) & all) != (model[y * W + x] & all) && !wrong++)
				fx = x, fy = y;
	tests++;
	if (wrong) {
		bad++;
		printf("WRONG %s: %ld pixels, the first at %d,%d: %06lx, not %06lx\n", what, wrong, fx, fy,
		       XGetPixel(g, fx, fy) & all, model[fy * W + fx] & all);
	} else {
		printf("ok    %s\n", what);
	}
	fflush(stdout);
	XDestroyImage(g);
}

static void noise(void)                  /* a picture nothing else could look like, by the processor */
{
	XImage *im = image(W, H);
	for (int y = 0; y < H; y++)
		for (int x = 0; x < W; x++)
			XPutPixel(im, x, y, model[y * W + x] = (rnd() >> 7 ^ rnd() << 9) & all);
	XPutImage(d, w, gc, im, 0, 0, 0, 0, W, H);
	XDestroyImage(im);
}

static uint32_t rop(int f, uint32_t s, uint32_t t)
{
	switch (f) {
	case GXxor: return s ^ t;
	case GXinvert: return ~t;
	case GXand: return s & t;
	case GXor: return s | t;
	case GXcopyInverted: return ~s;
	case GXclear: return 0;
	case GXset: return ~0u;
	default: return s;
	}
}

static void mfill(int x, int y, int ww, int hh, int f, uint32_t c)
{
	for (int j = y; j < y + hh && j < H; j++)
		for (int i = x; i < x + ww && i < W; i++)
			model[j * W + i] = rop(f, c, model[j * W + i]);
}

static void mcopy(int sx, int sy, int ww, int hh, int dx, int dy)
{
	uint32_t *t = malloc((size_t)ww * hh * 4);
	for (int j = 0; j < hh; j++)
		memcpy(t + j * ww, model + (sy + j) * W + sx, ww * 4);
	for (int j = 0; j < hh; j++)
		memcpy(model + (dy + j) * W + dx, t + j * ww, ww * 4);
	free(t);
}

static int check(void)
{
	W = 640, H = 480;
	model = calloc((size_t)W * H, 4);
	w = window(64, 40, W, H, 0);
	XSync(d, False);
	usleep(200000);
	noise();
	same("a picture put and read back");
	unsigned long c[] = {rgb(255, 0, 0), rgb(0, 255, 0), rgb(0, 0, 255), rgb(255, 255, 255), rgb(18, 52, 86), 0};
	for (int i = 0; i < 6; i++) {
		XSetForeground(d, gc, c[i]);
		XFillRectangle(d, w, gc, 10 + i * 100, 10, 90, 60);
		mfill(10 + i * 100, 10, 90, 60, GXcopy, c[i]);
	}
	same("six colours filled");
	for (int i = 0; i < 400; i++) {
		int x = rnd() / 7 % (W - 70), y = rnd() / 7 % (H - 70), ww = 1 + rnd() / 7 % 69, hh = 1 + rnd() / 7 % 69;
		unsigned long p = rnd() & all;
		XSetForeground(d, gc, p);
		XFillRectangle(d, w, gc, x, y, ww, hh);
		mfill(x, y, ww, hh, GXcopy, p);
	}
	same("400 fills of 1 to 69 pixels a side");
	noise();
	static const int way[8][2] = {{0, -7}, {0, 7}, {-9, 0}, {9, 0}, {5, 3}, {-5, -3}, {5, -3}, {-5, 3}};
	static const char *const say[8] = {"up", "down", "left", "right", "down and right", "up and left", "up and right", "down and left"};
	for (int i = 0; i < 8; i++) {
		char s[80];
		XCopyArea(d, w, w, gc, 100, 90, 401, 303, 100 + way[i][0], 90 + way[i][1]);
		mcopy(100, 90, 401, 303, 100 + way[i][0], 90 + way[i][1]);
		snprintf(s, sizeof s, "a copy over itself, %s", say[i]);
		same(s);
	}
	for (int i = 0; i < 300; i++) {
		int ww = 1 + rnd() / 7 % 200, hh = 1 + rnd() / 7 % 150;
		int a = rnd() / 7 % (W - ww), b = rnd() / 7 % (H - hh), e = rnd() / 7 % (W - ww), f = rnd() / 7 % (H - hh);
		XCopyArea(d, w, w, gc, a, b, ww, hh, e, f);
		mcopy(a, b, ww, hh, e, f);
	}
	same("300 copies of any size, anywhere to anywhere");
	static const int op[] = {GXxor, GXinvert, GXand, GXor, GXclear, GXset};
	static const char *const opn[] = {"xor", "invert", "and", "or", "clear", "set"};
	for (int i = 0; i < 6; i++) {
		char s[80];
		XSetFunction(d, gc, op[i]);
		XSetForeground(d, gc, 0x5a3c96 & all);
		XFillRectangle(d, w, gc, 33 + i * 90, 200, 81, 77);
		mfill(33 + i * 90, 200, 81, 77, op[i], 0x5a3c96);
		XSetFunction(d, gc, GXcopy);
		snprintf(s, sizeof s, "a fill with '%s'", opn[i]);
		same(s);
	}
	/* Pictures kept off the screen: more than video memory has room for, used in turn,
	 * so some are moved out and back. */
	enum { N = 14, PW = 512, PH = 256 };
	Pixmap p[N];
	uint32_t base[N];
	XImage *im = image(PW, PH);
	for (int i = 0; i < N; i++) {
		p[i] = XCreatePixmap(d, root, PW, PH, depth);
		base[i] = rnd();
		for (int y = 0; y < PH; y++)
			for (int x = 0; x < PW; x++)
				XPutPixel(im, x, y, (base[i] + x * 2654435u + y * 40503u) & all);
		XPutImage(d, p[i], gc, im, 0, 0, 0, 0, PW, PH);
	}
	for (int r = 0; r < 40; r++) {
		int i = rnd() / 7 % N, x = rnd() / 7 % (W - PW), y = rnd() / 7 % (H - PH);
		for (int k = 0; k < 6; k++)
			XCopyArea(d, p[i], w, gc, 0, 0, PW, PH, x, y);
		for (int v = 0; v < PH; v++)
			for (int u = 0; u < PW; u++)
				model[(y + v) * W + x + u] = (base[i] + u * 2654435u + v * 40503u) & all;
	}
	same("14 pictures of half a megabyte off the screen, shown in turn");
	XDestroyImage(im);
	for (int i = 0; i < N; i++)
		XFreePixmap(d, p[i]);
	/* A window moved over this one and away: what was under it comes back by itself or is
	 * asked for again; and its own picture goes with it. */
	Window m = window(100, 60, 200, 160, rgb(255, 128, 0));
	for (int i = 0; i < 60; i++)
		XMoveWindow(d, m, 100 + i * 4, 60 + i * 3), XSync(d, False);
	XImage *g = XGetImage(d, m, 0, 0, 200, 160, AllPlanes, ZPixmap);
	long wrong = 0;
	for (int y = 0; y < 160; y++)
		for (int x = 0; x < 200; x++)
			wrong += (XGetPixel(g, x, y) & all) != rgb(255, 128, 0);
	tests++, bad += wrong != 0;
	printf("%s a window moved 60 times: its picture went with it (%ld pixels wrong)\n", wrong ? "WRONG" : "ok   ", wrong);
	printf("%d of %d right\n", tests - bad, tests);
	return bad != 0;
}

/* ---- bench ---- */

static double secs = 2;
static const char *only;                /* these alone */

static void done(void)                   /* X, and the chip, have finished */
{
	XImage *i = XGetImage(d, w, 0, 0, 1, 1, AllPlanes, ZPixmap);
	XDestroyImage(i);
}

#define MEASURE(name, per, ...) do {                                                 \
	if (only && !strstr(name, only))                                             \
		break;                                                               \
	done();                                                                      \
	double t0_ = now(), t_;                                                      \
	long n = 0;                                                                  \
	do {                                                                         \
		for (int k = 0; k < per; k++, n++) { __VA_ARGS__; }                  \
		done();                                                              \
	} while ((t_ = now() - t0_) < secs);                                         \
	printf("%s\t%.1f\t%.3f\n", name, n / t_, t_ * 1000 / n);                     \
	fflush(stdout);                                                              \
} while (0)

static void bench(void)
{
	int sw = DisplayWidth(d, DefaultScreen(d)), sh = DisplayHeight(d, DefaultScreen(d));
	W = sw - 40, H = sh - 40;
	w = window(20, 20, W, H, rgb(90, 120, 160));
	XSync(d, False);
	usleep(300000);
	XImage *im = image(500, 500);
	for (int y = 0; y < 500; y++)
		for (int x = 0; x < 500; x++)
			XPutPixel(im, x, y, rgb(x / 2, y / 2, (x + y) & 255));
	XPutImage(d, w, gc, im, 0, 0, 0, 0, 500, 500);
	Pixmap p = XCreatePixmap(d, root, 500, 500, depth);
	XPutImage(d, p, gc, im, 0, 0, 0, 0, 500, 500);

	Window m = window(60, 60, 500, 400, rgb(236, 236, 236));
	XSetWindowBackgroundPixmap(d, m, p);
	XClearWindow(d, m);
	MEASURE("move a 500x400 window 8 pixels", 4, int s = n / 40 % 2 ? 40 - n % 40 : n % 40; XMoveWindow(d, m, 60 + s * 8, 60 + s * 4));
	XDestroyWindow(d, m);
	MEASURE("scroll 500x500 by 16 lines", 4, XCopyArea(d, w, w, gc, 0, 16, 500, 484, 0, 0));
	MEASURE("copy 500x500 on the screen", 4, XCopyArea(d, w, w, gc, 0, 0, 480, 500, 482, 60));
	XSetForeground(d, gc, rgb(200, 60, 60));
	MEASURE("fill 500x500", 4, XFillRectangle(d, w, gc, 0, 0, 500, 500));
	MEASURE("fill 10x10", 400, XFillRectangle(d, w, gc, n % 60 * 11, n / 60 % 50 * 11, 10, 10));
	MEASURE("show a 500x500 picture kept by X", 4, XCopyArea(d, p, w, gc, 0, 0, 500, 500, 100, 60));
	MEASURE("send a 500x500 picture", 1, XPutImage(d, w, gc, im, 0, 0, 0, 0, 500, 500));

	/* The way a program with a toolkit draws: into a picture off the screen by the
	 * processor (a gradient, text), then onto the window. */
	XShmSegmentInfo si;
	XImage *sm = XShmQueryExtension(d) ? XShmCreateImage(d, vis, depth, ZPixmap, NULL, &si, 500, 500) : NULL;
	if (sm && (si.shmid = shmget(IPC_PRIVATE, (size_t)sm->bytes_per_line * 500, IPC_CREAT | 0600)) >= 0) {
		si.shmaddr = sm->data = shmat(si.shmid, NULL, 0);
		si.readOnly = False;
		XShmAttach(d, &si);
		XSync(d, False);
		shmctl(si.shmid, IPC_RMID, NULL);
		memcpy(sm->data, im->data, (size_t)sm->bytes_per_line * 500);
		MEASURE("send a 500x500 picture in shared memory", 2, XShmPutImage(d, w, gc, sm, 0, 0, 0, 0, 500, 500, False));
	}
	XRenderPictFormat *f = XRenderFindVisualFormat(d, vis), *a8 = XRenderFindStandardFormat(d, PictStandardA8),
		*argb = XRenderFindStandardFormat(d, PictStandardARGB32);
	Picture pw = XRenderCreatePicture(d, w, f, 0, NULL);
	Pixmap ap = XCreatePixmap(d, root, 300, 300, 32), bp = XCreatePixmap(d, root, 500, 500, depth);
	Picture aa = XRenderCreatePicture(d, ap, argb, 0, NULL), pb = XRenderCreatePicture(d, bp, f, 0, NULL);
	XRenderColor half = {0x2000, 0x3000, 0x4000, 0x8000}, ink = {0x1000, 0x1000, 0x1000, 0xffff};
	XRenderFillRectangle(d, PictOpSrc, aa, &half, 0, 0, 300, 300);
	MEASURE("blend a 300x300 shadow on the screen", 1, XRenderComposite(d, PictOpOver, aa, None, pw, 0, 0, 0, 0, 200, 100, 300, 300));

	GlyphSet gs = XRenderCreateGlyphSet(d, a8);
	Glyph ids[26];
	for (int i = 0; i < 26; i++) {
		char bits[12 * 12];
		XGlyphInfo gi = {.width = 9, .height = 12, .x = 0, .y = 10, .xOff = 8, .yOff = 0};
		for (int k = 0; k < 144; k++)
			bits[k] = (k * 37 + i * 11) & 255;
		ids[i] = i;
		XRenderAddGlyphs(d, gs, &ids[i], &gi, 1, bits, sizeof bits);
	}
	char line[60];
	for (int i = 0; i < 60; i++)
		line[i] = i * 7 % 26;
	Picture pen = XRenderCreateSolidFill(d, &ink);
	MEASURE("60 smooth letters on the screen", 20, XRenderCompositeString8(d, PictOpOver, pen, pw, a8, gs, 0, 0, 10, 20 + n % 30 * 16, line, 60));
	XRenderColor paper = {0xf000, 0xf000, 0xf000, 0xffff};
	MEASURE("a page drawn off the screen, then shown", 1,
		XRenderFillRectangle(d, PictOpSrc, pb, &paper, 0, 0, 500, 500);
		for (int y = 0; y < 30; y++)
			XRenderCompositeString8(d, PictOpOver, pen, pb, a8, gs, 0, 0, 10, 16 + y * 16, line, 60);
		XCopyArea(d, bp, w, gc, 0, 0, 500, 500, 60, 60));
	/* What GTK does for every redraw: a picture made for it, filled, its boxes and shades blended
	 * in, some text, copied to the window and thrown away. */
	static const int size[2][2] = {{500, 400}, {200, 60}};
	XRenderColor shade = {0x0800, 0x0800, 0x0800, 0x2000};
	for (int i = 0; i < 2; i++) {
		int ww = size[i][0], hh = size[i][1];
		MEASURE(i ? "a 200x60 redraw as GTK does it" : "a 500x400 redraw as GTK does it", 1,
			Pixmap np = XCreatePixmap(d, w, ww, hh, depth);
			Picture pp = XRenderCreatePicture(d, np, f, 0, NULL);
			XRenderFillRectangle(d, PictOpSrc, pp, &paper, 0, 0, ww, hh);
			for (int k = 0; k < 10; k++)
				XRenderFillRectangle(d, PictOpOver, pp, &shade, k * ww / 20, k * hh / 20, ww / 2, hh / 2);
			for (int y = 16; y < hh; y += 32)
				XRenderCompositeString8(d, PictOpOver, pen, pp, a8, gs, 0, 0, 10, y, line, ww / 10);
			XCopyArea(d, np, w, gc, 0, 0, ww, hh, 60, 60);
			XRenderFreePicture(d, pp);
			XFreePixmap(d, np));
	}
	MEASURE("read 100x100 back", 1, XImage *g = XGetImage(d, w, 0, 0, 100, 100, AllPlanes, ZPixmap); XDestroyImage(g));
}

/* ---- text ---- */

static void page(const char *what, Drawable from, int n)
{
	XImage *g = XGetImage(d, from, 0, 0, W, H, AllPlanes, ZPixmap);
	uint32_t h = 2166136261u;
	for (int y = 0; y < H; y++)
		for (int x = 0; x < W; x++)
			h = (h ^ (XGetPixel(g, x, y) & all)) * 16777619u;
	printf("%s, page %d\t%08x\n", what, n, h);
	fflush(stdout);
	XDestroyImage(g);
}

static int upto(int n) { return (rnd() >> 8) % n; }

/* 26 letters, of 1, 8 or 32 bits (red, green and blue each with its own edge), of many sizes */
static GlyphSet letters(XRenderPictFormat *f, int bits, int big)
{
	GlyphSet gs = XRenderCreateGlyphSet(d, f);
	for (Glyph i = 0; i < 26; i++) {
		int ww = i == 25 ? 0 : 1 + upto(big), hh = i == 25 ? 0 : 1 + upto(big);       /* (a space) */
		int line = ((ww * bits + 31) & ~31) / 8;
		unsigned char *b = calloc(1, line * hh + 4);
		for (int k = 0; k < line * hh; k++)
			b[k] = rnd() >> 9;
		XGlyphInfo gi = {.width = ww, .height = hh, .x = upto(5) - 2, .y = hh * 3 / 4, .xOff = 2 + big * 2 / 3, .yOff = 0};
		XRenderAddGlyphs(d, gs, &i, &gi, 1, (char *)b, line * hh);
		free(b);
	}
	return gs;
}

static void text(uint32_t from)
{
	W = 640, H = 480;
	XRenderPictFormat *vf = XRenderFindVisualFormat(d, vis), *a1 = XRenderFindStandardFormat(d, PictStandardA1),
		*a8 = XRenderFindStandardFormat(d, PictStandardA8), *argb = XRenderFindStandardFormat(d, PictStandardARGB32);
	const struct { const char *name; XRenderPictFormat *f, *mask; int bits; } kind[] = {
		{"smooth letters", a8, a8, 8}, {"smooth letters, one by one", a8, NULL, 8},
		{"letters for flat panels", argb, argb, 32}, {"letters for flat panels, one by one", argb, NULL, 32},
		{"plain letters", a1, a1, 1}, {"plain letters, one by one", a1, NULL, 1}};
	w = window(20, 20, W, H, rgb(240, 240, 240));
	Pixmap off = XCreatePixmap(d, root, W, H, depth), pp = XCreatePixmap(d, root, 37, 29, 32);
	Picture pw = XRenderCreatePicture(d, w, vf, 0, NULL), po = XRenderCreatePicture(d, off, vf, 0, NULL);
	XRenderPictureAttributes rep = {.repeat = RepeatNormal};
	Picture paint = XRenderCreatePicture(d, pp, argb, CPRepeat, &rep);
	XRenderColor c = {0xf000, 0xf000, 0xf000, 0xffff};
	XRenderFillRectangle(d, PictOpSrc, po, &c, 0, 0, W, H);
	XRenderFillRectangle(d, PictOpSrc, paint, &c, 0, 0, 37, 29);
	for (int i = 0; i < 40; i++) {
		XRenderColor q = {upto(0x8000), upto(0x8000), upto(0x8000), 0x8000 + upto(0x8000)};
		XRenderFillRectangle(d, PictOpSrc, paint, &q, upto(37), upto(29), 1 + upto(20), 1 + upto(20));
	}
	XSync(d, False);
	usleep(300000);
	for (unsigned k = 0; k < sizeof kind / sizeof *kind; k++) {
		seed = from + k;
		GlyphSet gs[2] = {letters(kind[k].f, kind[k].bits, 12), letters(kind[k].f, kind[k].bits, 40)};
		for (int n = 1; n <= 6; n++) {
			for (int i = 0; i < 40; i++) {
				int on = n % 2 ? 1 : upto(2);           /* (odd pages all on the screen) */
				Drawable t = on ? w : off;
				Picture pt = on ? pw : po;
				int x = upto(W), y = upto(H), ww = 1 + upto(W / 2), hh = 1 + upto(H / 2);
				XRenderColor q = {upto(0x10000), upto(0x10000), upto(0x10000), i % 3 ? 0xffff : 0x9000};
				Picture ink = i % 5 ? XRenderCreateSolidFill(d, &q) : paint;
				if (i % 7 == 6) {
					XRectangle r[2] = {{x, y, ww, hh}, {upto(W), upto(H), 60, 200}};
					XRenderSetPictureClipRectangles(d, pt, 0, 0, r, 2);
				}
				/* three lines at once, now and then a very long one, partly outside */
				char s[3][700];
				XGlyphElt8 e[3];
				for (int j = 0; j < 3; j++) {
					int len = i == 13 && j == 1 ? 700 : 1 + upto(50);
					for (int m = 0; m < len; m++)
						s[j][m] = upto(26);
					e[j] = (XGlyphElt8){gs[!upto(4)], s[j], len, j ? -upto(300) : 0, j ? 14 + upto(20) : 0};
				}
				XRenderCompositeText8(d, i % 11 == 10 ? PictOpAdd : PictOpOver, ink, pt, kind[k].mask, upto(30), upto(30), x - 60, y, e, 3);
				if (i % 7 == 6)
					XRenderChangePicture(d, pt, CPClipMask, &(XRenderPictureAttributes){.clip_mask = None});
				if (ink != paint)
					XRenderFreePicture(d, ink);
				/* and between them what the chip does */
				XSetForeground(d, gc, rgb(upto(256), upto(256), upto(256)));
				if (i % 4 == 1)
					XFillRectangle(d, t, gc, upto(W), upto(H), 1 + upto(120), 1 + upto(60));
				if (i % 4 == 2)
					XCopyArea(d, t, t, gc, 0, 16, W, H - 16, 0, 0);
				if (i % 4 == 3)
					XCopyArea(d, upto(2) ? w : off, t, gc, 0, 0, ww, hh, x / 2, y / 2);
			}
			page(kind[k].name, w, n);
			page("  the same off the screen", off, n);
		}
		XRenderFreeGlyphSet(d, gs[0]);
		XRenderFreeGlyphSet(d, gs[1]);
	}
}

/* ---- show ---- */

static void show(int s)
{
	static const int c[6][3] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 255}, {128, 128, 128}, {255, 160, 0}};
	W = DisplayWidth(d, DefaultScreen(d)), H = DisplayHeight(d, DefaultScreen(d));
	w = window(0, 0, W, H, rgb(30, 40, 60));
	XSync(d, False);
	usleep(200000);
	int n = W / 7;
	XImage *im = image(n, H / 3);
	for (int i = 0; i < 7; i++) {
		for (int y = 0; y < H / 3; y++)
			for (int x = 0; x < n; x++)
				XPutPixel(im, x, y, i < 6 ? rgb(c[i][0], c[i][1], c[i][2]) : rgb(y * 255 / (H / 3), y * 255 / (H / 3), 0));
		XPutImage(d, w, gc, im, 0, 0, i * n, H / 2 + 10, n - 6, H / 3);
		if (i < 6) {
			XSetForeground(d, gc, rgb(c[i][0], c[i][1], c[i][2]));
			XFillRectangle(d, w, gc, i * n, H / 8, n - 6, H / 3);
		} else {
			for (int y = 0; y < H / 3; y++) {
				XSetForeground(d, gc, rgb(y * 255 / (H / 3), y * 255 / (H / 3), 0));
				XFillRectangle(d, w, gc, i * n, H / 8 + y, n - 6, 1);
			}
		}
	}
	XSync(d, False);
	sleep(s);
}

/* ---- vram ---- */

#define PART (512 * 1024)

/* One way of moving PART bytes: N at a time. */
static void by4(volatile void *to, const volatile void *from)
{
	volatile unsigned *t = to; const volatile unsigned *f = from;
	for (int i = 0; i < PART / 4; i++) t[i] = f[i];
}
static void by8(volatile void *to, const volatile void *from)
{
	volatile double *t = to; const volatile double *f = from;       /* (a G4's only 8-byte load and store) */
	for (int i = 0; i < PART / 8; i++) t[i] = f[i];
}
#ifdef __ALTIVEC__
static void by16(volatile void *to, const volatile void *from)
{
	for (int i = 0; i < PART; i += 16)
		__asm__ volatile("lvx 0,%1,%2\n\tstvx 0,%0,%2" : : "b"(to), "b"(from), "r"(i) : "v0", "memory");
}
#endif

static double rate(void (*move)(volatile void *, const volatile void *), void *to, void *from)
{
	double t0 = now(), t; int n = 0;
	do { move(to, from); n++; } while ((t = now() - t0) < .4);
	return n * (PART / 1048576.0) / t;
}

static int vram(void)
{
	struct fb_fix_screeninfo fix; struct fb_var_screeninfo var;
	int fb = open("/dev/fb0", O_RDWR), wc = -1;
	if (fb < 0 || ioctl(fb, FBIOGET_FSCREENINFO, &fix) || ioctl(fb, FBIOGET_VSCREENINFO, &var)) {
		perror("chip: /dev/fb0");
		return 2;
	}
	/* The first whole megabyte after what the screen shows. */
	unsigned rows = var.yres_virtual > var.yres ? var.yres_virtual : var.yres;
	size_t at = ((size_t) fix.line_length * rows + 0xfffff) & ~(size_t) 0xfffff;
	if (at + PART > fix.smem_len) {
		fprintf(stderr, "chip: no room beside the screen's %zu MB of %u\n", at >> 20, fix.smem_len >> 20);
		return 2;
	}
	glob_t g;
	if (!glob("/sys/class/graphics/fb0/device/resource0_wc", 0, NULL, &g) && g.gl_pathc)
		wc = open(g.gl_pathv[0], O_RDWR);
	void *ram = NULL;
	if (posix_memalign(&ram, 4096, PART))
		return 2;
	memset(ram, 0x55, PART);
	struct { const char *name; int fd; } way[] = {{"as fbdev", fb}, {"write combining", wc}};
	for (int i = 0; i < 2; i++) {
		if (way[i].fd < 0) {
			printf("%s: not to be had\n", way[i].name);
			continue;
		}
		/* (the frame buffer is the start of the chip's first resource) */
		void *v = mmap(NULL, PART, PROT_READ | PROT_WRITE, MAP_SHARED, way[i].fd, at);
		if (v == MAP_FAILED) {
			printf("%s: %s\n", way[i].name, strerror(errno));
			continue;
		}
		struct { const char *name; void (*f)(volatile void *, const volatile void *); } m[] = {
			{"4", by4}, {"8", by8},
#ifdef __ALTIVEC__
			{"16", by16},
#endif
		};
		for (unsigned k = 0; k < sizeof m / sizeof *m; k++) {
			double w = rate(m[k].f, v, ram), r = rate(m[k].f, ram, v);
			printf("%s, by %s bytes: writes %.1f MB/s, reads %.1f MB/s: a 500x400 window %.1f ms\n",
			       way[i].name, m[k].name, w, r, 500 * 400 * 4 / 1048576.0 / w * 1000);
		}
		munmap(v, PART);
	}
	return 0;
}

/* ---- the film picture ---- */

/* Register 8 of the clocks: bits 8 and 9 say by how much the screen's clock is divided for it. */
static int clocks(void)
{
	struct fb_var_screeninfo v;
	int fb = open("/dev/fb0", O_RDWR), r = open("/sys/class/graphics/fb0/device/resource2", O_RDWR);
	if (fb < 0 || r < 0 || ioctl(fb, FBIOGET_VSCREENINFO, &v) || !v.pixclock) {
		perror("chip: the clocks");
		return 2;
	}
	volatile uint8_t *m = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, r, 0);
	if (m == MAP_FAILED) {
		perror("chip: the chip's registers");
		return 2;
	}
	uint8_t was = m[8];                                      /* which clock register is chosen */
	m[8] = 8;                                                /* (without the bit for writing) */
	__sync_synchronize();
	uint32_t e = __builtin_bswap32(*(volatile uint32_t *)(m + 12));
	__sync_synchronize();
	m[8] = was;
	static const int by[4] = {1, 2, 4, 0};
	int n = by[e >> 8 & 3];
	double mhz = 1e6 / v.pixclock, film = n ? mhz / n : 0;
	printf("the screen: %ux%u, %.1f MHz; the film picture: a %s of it, %.1f MHz (register %08x): %s\n", v.xres, v.yres, mhz,
	       n == 1 ? "whole" : n == 2 ? "half" : n == 4 ? "quarter" : "part nobody knows", film, e, n && film <= 125 ? "right" : "TOO FAST");
	return !(n && film <= 125);
}

static int film(int s)
{
	static const int c[6][3] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 255}, {128, 128, 128}, {255, 160, 0}};
	unsigned na = 0; XvAdaptorInfo *a = NULL; XvPortID port = 0;
	if (XvQueryAdaptors(d, root, &na, &a) == Success)
		for (unsigned i = 0; i < na && !port; i++)
			for (unsigned k = 0; k < a[i].num_ports && !port; k++)
				if (a[i].type & XvImageMask && XvGrabPort(d, a[i].base_id + k, CurrentTime) == Success)
					port = a[i].base_id + k;
	if (!port) {
		printf("no film picture here\n");
		return 2;
	}
	W = DisplayWidth(d, DefaultScreen(d)), H = DisplayHeight(d, DefaultScreen(d));
	w = window(0, 0, W, H, rgb(30, 40, 60));
	int n = W / 6, fw = 720, fh = 288;
	XImage *im = image(n, H / 3);
	for (int i = 0; i < 6; i++) {
		for (int y = 0; y < H / 3; y++)
			for (int x = 0; x < n; x++)
				XPutPixel(im, x, y, rgb(c[i][0], c[i][1], c[i][2]));
		XPutImage(d, w, gc, im, 0, 0, i * n, H / 2 + 10, n, H / 3);
	}
	XvImage *f = XvCreateImage(d, port, 0x32315659 /* YV12 */, NULL, fw, fh);     /* what Videos sends: one light, two colours */
	if (!f || !(f->data = malloc(f->data_size)))
		return 2;
	uint8_t *Y = (uint8_t *)f->data + f->offsets[0], *V = (uint8_t *)f->data + f->offsets[1], *U = (uint8_t *)f->data + f->offsets[2];
	double end = now() + s; int shown = 0;
	while (now() < end) {
		int bar = shown * 4 % (fw - 24);
		for (int y = 0; y < fh; y++)
			for (int x = 0; x < fw; x++) {
				const int *p = c[x * 6 / fw]; int in = x >= bar && x < bar + 24;
				Y[y * f->pitches[0] + x] = in ? 16 : 16.5 + .257 * p[0] + .504 * p[1] + .098 * p[2];
				if (!(y & 1) && !(x & 1)) {
					U[y / 2 * f->pitches[2] + x / 2] = in ? 128 : 128.5 - .148 * p[0] - .291 * p[1] + .439 * p[2];
					V[y / 2 * f->pitches[1] + x / 2] = in ? 128 : 128.5 + .439 * p[0] - .368 * p[1] - .071 * p[2];
				}
			}
		XvPutImage(d, port, w, gc, f, 0, 0, fw, fh, 0, H / 8, n * 6, H / 3);
		XSync(d, False);
		shown++;
		usleep(20000);
	}
	XvStopVideo(d, port, w);
	XvUngrabPort(d, port, CurrentTime);
	XSync(d, False);
	printf("%d pictures of a film shown in %d s\n", shown, s);
	return 0;
}

/* How many colours are on the screen, as far as nine of its lines show (a black one has a single one), and for how many
 * seconds nothing was typed, moved or clicked. */
static int seen(void)
{
	unsigned long had[64]; int n = 0;
	W = DisplayWidth(d, DefaultScreen(d)), H = DisplayHeight(d, DefaultScreen(d));
	for (int l = 0; l < 9; l++) {
		XImage *im = XGetImage(d, root, 0, l ? H * l / 9 : 10, W, 1, AllPlanes, ZPixmap);      /* (the first: the menu bar) */
		if (!im)
			return 2;
		for (int x = 0; x < W && n < 64; x++) {
			unsigned long c = XGetPixel(im, x, 0) & all; int i = 0;
			while (i < n && had[i] != c)
				i++;
			if (i == n)
				had[n++] = c;
		}
		XDestroyImage(im);
	}
	int ev, err, major, minor, nc = 0; XSyncValue v; long idle = -1;
	if (XSyncQueryExtension(d, &ev, &err) && XSyncInitialize(d, &major, &minor)) {
		XSyncSystemCounter *c = XSyncListSystemCounters(d, &nc);
		for (int i = 0; i < nc; i++)
			if (!strcmp(c[i].name, "IDLETIME") && XSyncQueryCounter(d, c[i].counter, &v))
				idle = (long)(((double)XSyncValueHigh32(v) * 4294967296. + XSyncValueLow32(v)) / 1000);
		XSyncFreeSystemCounterList(c);
	}
	if (idle < 0)
		return 2;
	printf("%d %ld\n", n, idle);
	return 0;
}

int main(int argc, char **argv)
{
	const char *what = argc > 1 ? argv[1] : "";
	if (!strcmp(what, "vram"))
		return vram();
	if (!strcmp(what, "clock"))
		return clocks();
	if (!(d = XOpenDisplay(NULL))) {
		fprintf(stderr, "chip: no X server on %s\n", XDisplayName(NULL));
		return 2;
	}
	root = DefaultRootWindow(d);
	vis = DefaultVisual(d, DefaultScreen(d));
	depth = DefaultDepth(d, DefaultScreen(d));
	all = vis->red_mask | vis->green_mask | vis->blue_mask;
	gc = XCreateGC(d, root, 0, NULL);
	XSetGraphicsExposures(d, gc, False);
	if (!strcmp(what, "check"))
		return check();
	if (!strcmp(what, "bench")) {
		secs = argc > 2 ? atof(argv[2]) : 2;
		only = argc > 3 ? argv[3] : NULL;
		bench();
		return 0;
	}
	if (!strcmp(what, "text")) {
		text(argc > 2 ? strtoul(argv[2], NULL, 0) : 1);
		return 0;
	}
	if (!strcmp(what, "show")) {
		show(argc > 2 ? atoi(argv[2]) : 5);
		return 0;
	}
	if (!strcmp(what, "film"))
		return film(argc > 2 ? atoi(argv[2]) : 20);
	if (!strcmp(what, "pointer") && argc > 3) {
		XWarpPointer(d, None, root, 0, 0, 0, 0, atoi(argv[2]), atoi(argv[3]));
		XSync(d, False);
		return 0;
	}
	if (!strcmp(what, "alive")) {
		XSync(d, False);
		return 0;
	}
	if (!strcmp(what, "seen"))
		return seen();
	fprintf(stderr, "chip check | bench [SECONDS [WORDS]] | text [SEED] | show SECONDS | film SECONDS | pointer X Y | alive | seen | vram | clock\n");
	return 2;
}
