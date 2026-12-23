/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Graphics, part 1: what the X server and its driver do for a desktop. In g4-bench-x, a program of its own, as g4-bench needs no display.
 *
 * Asking costs nearly nothing, the drawing comes later and somewhere else: so each run() ends by reading one pixel back, which can't be answered before
 * all of it is done. What was drawn is looked at afterwards: once more from something known, and every pixel compared. */
#include "bench.h"

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/XShm.h>
#include <X11/extensions/Xrender.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ipc.h>
#include <sys/shm.h>
#include <unistd.h>

enum { FILL, SCROLL, SHOW, PUT, SHM, GET, OVER, SCALE, TEXT, ROUND };	/* a: what; b: how many pixels each way; c: 1 into a pixmap, not a window */
enum { WIDE = 640, HIGH = 520, LETTERS = 80, LW = 10, LH = 14 };

static Display *d;
static Drawable to, from;
static Window window;
static GC gc;
static Visual *visual;
static XImage *image;		/* what goes to the screen */
static XShmSegmentInfo seg;
static Picture source, target, pen;
static GlyphSet letters;
static int wrong;		/* X said no to something */

static int on_error(Display *q, XErrorEvent *e) { (void)q; if (!wrong) wrong = e->error_code; return 0; }

/* The one pixel read back */
static void done(void)
{
	XImage *i = XGetImage(d, to, 0, 0, 1, 1, AllPlanes, ZPixmap);
	if (i) XDestroyImage(i); else wrong = 1;
}

static XImage *picture(int n, uint32_t seed)
{
	XImage *i = XCreateImage(d, visual, 24, ZPixmap, 0, malloc((size_t)n * (size_t)n * 4), (unsigned)n, (unsigned)n, 32, n * 4);
	if (!i || i->bits_per_pixel != 32) return NULL;
	const uint16_t one = 1;
	i->byte_order = *(const char *)&one ? LSBFirst : MSBFirst;	/* in this processor's order, whatever the server's is: Xlib turns it if it must */
	uint32_t s = seed | 1, *p = (uint32_t *)(void *)i->data;
	for (int k = 0; k < n * n; k++) p[k] = rnd(&s) & 0xffffff;
	return i;
}

/* A window that never appears, behind a lock screen, mustn't be waited for in every single test. */
int x_shown(void *display, unsigned long w)
{
	XEvent e;
	XMapRaised(display, w);
	for (int i = 0; i < 300; i++) { if (XCheckWindowEvent(display, w, ExposureMask, &e)) return 1; usleep(10000); }
	return 0;
}

static enum state x_prepare(struct bench *b)
{
	int n = (int)b->t->b, kind = (int)b->t->a, ev, er;
	if (!(d = XOpenDisplay(NULL))) return no(b, SKIPPED, "there's no display");
	XSetErrorHandler(on_error);
	int s = DefaultScreen(d);
	visual = DefaultVisual(d, s);
	if (DefaultDepth(d, s) != 24) return no(b, SKIPPED, "the display has %d bits a pixel's colour, not 24", DefaultDepth(d, s));
	if (DisplayWidth(d, s) < WIDE || DisplayHeight(d, s) < HIGH) return no(b, SKIPPED, "the display is smaller than %d x %d", WIDE, HIGH);
	XSetWindowAttributes a = { .override_redirect = True, .event_mask = ExposureMask, .background_pixel = 0x203040 };
	window = XCreateWindow(d, RootWindow(d, s), (DisplayWidth(d, s) - WIDE) / 2, (DisplayHeight(d, s) - HIGH) / 2, WIDE, HIGH, 0, 24, InputOutput, visual, CWOverrideRedirect | CWEventMask | CWBackPixel, &a);
	if (!x_shown(d, window)) return no(b, SKIPPED, "its window can't be seen (is the screen locked?)");
	to = window;
	if (b->t->c) to = XCreatePixmap(d, window, WIDE, HIGH, 24);
	XGCValues v = { .graphics_exposures = False };
	gc = XCreateGC(d, to, GCGraphicsExposures, &v);
	XSetForeground(d, gc, 0x102030);
	XFillRectangle(d, to, gc, 0, 0, WIDE, HIGH);
	if (kind == ROUND || kind == FILL) return OK;

	image = picture(n, 73);
	if (!image) return no(b, SKIPPED, "the display doesn't have 32 bits for a pixel");
	from = XCreatePixmap(d, window, (unsigned)n, (unsigned)n, 24);
	XPutImage(d, from, gc, image, 0, 0, 0, 0, (unsigned)n, (unsigned)n);
	if (kind == SCROLL || kind == GET) XPutImage(d, to, gc, image, 0, 0, 0, 0, (unsigned)n, (unsigned)n);
	if (kind == SHM) {
		if (!XShmQueryExtension(d)) return no(b, SKIPPED, "the display can't share memory");
		XImage *i = XShmCreateImage(d, visual, 24, ZPixmap, NULL, &seg, (unsigned)n, (unsigned)n);
		if (!i || i->byte_order != image->byte_order) return no(b, SKIPPED, "the display can't share memory with this program");
		seg.shmid = shmget(IPC_PRIVATE, (size_t)(i->bytes_per_line * n), IPC_CREAT | 0600);
		seg.shmaddr = i->data = shmat(seg.shmid, NULL, 0);
		seg.readOnly = False;
		XShmAttach(d, &seg);
		XSync(d, False);
		shmctl(seg.shmid, IPC_RMID, NULL);	/* it goes when both have let go of it, whatever happens */
		if (wrong || seg.shmaddr == (char *)-1) return no(b, SKIPPED, "the display can't share memory with this program");
		memcpy(i->data, image->data, (size_t)n * (size_t)n * 4);
		image = i;
	}
	if (kind == OVER || kind == SCALE || kind == TEXT) {
		if (!XRenderQueryExtension(d, &ev, &er)) return no(b, SKIPPED, "the display has no XRender");
		target = XRenderCreatePicture(d, to, XRenderFindVisualFormat(d, visual), 0, NULL);
		XRenderColor c = { 0x8080, 0x4040, 0, 0x8080 };		/* half solid: (128, 64, 0), weighed already */
		if (kind == TEXT) {
			XRenderColor ink = { 0xffff, 0xffff, 0, 0xffff };
			XGlyphInfo g[26];
			Glyph id[26];
			char bits[26][LH][LW + 2] = { 0 };
			pen = XRenderCreateSolidFill(d, &ink);
			letters = XRenderCreateGlyphSet(d, XRenderFindStandardFormat(d, PictStandardA8));
			/* each letter another pattern, with nothing in between ink and none: then every pixel is known */
			for (int l = 0; l < 26; l++) {
				id[l] = (Glyph)(97 + l);
				g[l] = (XGlyphInfo){ .width = LW, .height = LH, .x = 0, .y = 0, .xOff = LW, .yOff = 0 };
				for (int y = 0; y < LH; y++) for (int x = 0; x < LW; x++) bits[l][y][x] = (x + y * (l + 1)) % 3 ? 0 : (char)0xff;
			}
			XRenderAddGlyphs(d, letters, id, g, 26, &bits[0][0][0], sizeof bits);
		} else if (kind == OVER) {
			Pixmap p = XCreatePixmap(d, window, (unsigned)n, (unsigned)n, 32);
			source = XRenderCreatePicture(d, p, XRenderFindStandardFormat(d, PictStandardARGB32), 0, NULL);
			XRenderFillRectangle(d, PictOpSrc, source, &c, 0, 0, (unsigned)n, (unsigned)n);
		} else {
			XRenderPictureAttributes r = { .repeat = RepeatPad };
			XTransform half = { { { XDoubleToFixed(0.5), 0, 0 }, { 0, XDoubleToFixed(0.5), 0 }, { 0, 0, XDoubleToFixed(1) } } };
			source = XRenderCreatePicture(d, from, XRenderFindVisualFormat(d, visual), CPRepeat, &r);
			XRenderSetPictureTransform(d, source, &half);
			XRenderSetPictureFilter(d, source, FilterBilinear, NULL, 0);
		}
	}
	XSync(d, False);
	return wrong ? no(b, SKIPPED, "the display can't do that (X error %d)", wrong) : OK;
}

static uint32_t colour(uint64_t i) { return (uint32_t)(i * 2654435761u) & 0xffffff; }
static void line_of_text(uint64_t i, char *t) { for (int k = 0; k < LETTERS; k++) t[k] = (char)(97 + (i + (uint64_t)k * 7) % 26); }

static void draw(const struct bench *b, uint64_t i)
{
	unsigned n = (unsigned)b->t->b;
	int x = n < 100 ? (int)(i * 37 % (WIDE - n)) : (int)(i & 7), y = n < 100 ? (int)(i * 53 % (HIGH - n)) : (int)(i >> 3 & 7);
	char t[LETTERS];
	switch (b->t->a) {
	case FILL: XSetForeground(d, gc, colour(i)); XFillRectangle(d, to, gc, x, y, n, n); break;
	case SCROLL: XCopyArea(d, to, to, gc, 0, i & 1 ? 0 : 16, n, n - 16, 0, i & 1 ? 16 : 0); break;	/* up and down again */
	case SHOW: XCopyArea(d, from, to, gc, 0, 0, n, n, x, y); break;
	case PUT: XPutImage(d, to, gc, image, 0, 0, x, y, n, n); break;
	case SHM: XShmPutImage(d, to, gc, image, 0, 0, x, y, n, n, False); if (i % 8 == 7) XSync(d, False); break;
	case GET: { XImage *g = XGetImage(d, to, 0, 0, n, n, AllPlanes, ZPixmap); if (g) XDestroyImage(g); else wrong = 1; break; }
	case OVER: case SCALE: XRenderComposite(d, b->t->a == OVER ? PictOpOver : PictOpSrc, source, None, target, 0, 0, 0, 0, x, y, n, n); break;
	case TEXT: line_of_text(i, t); XRenderCompositeString8(d, PictOpOver, pen, target, NULL, letters, 0, 0, 0, 0, t, LETTERS / 2); 
		XRenderCompositeString8(d, PictOpOver, pen, target, NULL, letters, 0, 0, 0, (int)(i % 32 * 16), t + LETTERS / 2, LETTERS / 2); break;
	case ROUND: XSync(d, False); break;
	}
}

static void x_run(struct bench *b)
{
	for (uint64_t i = 0; i < b->loops; i++) draw(b, b->done + i);
	if (b->t->a != ROUND && b->t->a != GET) done();
}

static int far_off(uint32_t a, uint32_t b, int by)
{
	for (int s = 0; s < 24; s += 8) { int e = (int)(a >> s & 255) - (int)(b >> s & 255); if (e > by || e < -by) return 1; }
	return 0;
}

/* Once more, from what's known, and every pixel looked at */
static enum state x_check(struct bench *b)
{
	int n = (int)b->t->b, kind = (int)b->t->a, by = kind == OVER || kind == SCALE ? 3 : 0;
	const uint64_t i = 64 * 26 * 16 + 1;		/* at 1, 0 */
	const uint32_t back = 0x405060;
	char t[LETTERS];
	if (wrong || b->sum) return no(b, FAILED, "X error %d", wrong);
	if (kind == ROUND) return OK;
	XSetForeground(d, gc, back);
	XFillRectangle(d, to, gc, 0, 0, WIDE, HIGH);
	if (kind == SCROLL || kind == GET) { XPutImage(d, to, gc, image, 0, 0, 0, 0, (unsigned)n, (unsigned)n); if (kind == SCROLL) XCopyArea(d, to, to, gc, 0, 16, (unsigned)n, (unsigned)n - 16, 0, 0); }
	else if (kind == SCALE) { XSetForeground(d, gc, 0x336699); XFillRectangle(d, from, gc, 0, 0, (unsigned)n, (unsigned)n); draw(b, i); }	/* one colour, larger, is that colour */
	else draw(b, i);
	line_of_text(i, t);
	XImage *g = XGetImage(d, to, 0, 0, WIDE, HIGH, AllPlanes, ZPixmap);
	if (!g || wrong) return no(b, FAILED, "X error %d", wrong);
	int small = n < 100, x0 = small ? (int)(i * 37 % (uint64_t)(WIDE - n)) : (int)(i & 7), y0 = small ? (int)(i * 53 % (uint64_t)(HIGH - n)) : (int)(i >> 3 & 7);
	if (kind == SCROLL || kind == GET) x0 = y0 = 0;
	const uint32_t *p = image ? (const uint32_t *)(void *)image->data : NULL;
	for (int y = 0; y < HIGH; y++) for (int x = 0; x < WIDE; x++) {
		int in = x >= x0 && x < x0 + n && y >= y0 && y < y0 + n, k = (y - y0) * n + x - x0;
		uint32_t want = back, is = (uint32_t)XGetPixel(g, x, y) & 0xffffff;
		if (kind == TEXT) {
			int row = (int)(i % 32 * 16);
			for (int half = 0; half < 2; half++) {
				int top = half ? row : 0;
				if (y < top || y >= top + LH || x >= LETTERS / 2 * LW) continue;
				int l = t[half * LETTERS / 2 + x / LW] - 97;
				if ((x % LW + (y - top) * (l + 1)) % 3 == 0) want = 0xffff00;
			}
		} else if (in) switch (kind) {
			case FILL: want = colour(i); break;
			case SCROLL: want = y < n - 16 ? p[k + 16 * n] : p[k]; break;
			case OVER: want = (128 + 0x40 * 127 / 255) << 16 | (64 + 0x50 * 127 / 255) << 8 | 0x60 * 127 / 255; break;
			case SCALE: want = 0x336699; break;
			default: want = p[k];
		}
		if (far_off(is, want, by)) return no(b, FAILED, "the pixel at %d, %d is %06x, not %06x", x, y, (unsigned)is, (unsigned)want);
	}
	XDestroyImage(g);
	return OK;
}

static void x_finish(struct bench *b) { (void)b; if (d) { if (seg.shmaddr) XShmDetach(d, &seg); XCloseDisplay(d); } }

#define DRAW(name, title, unit, amount, what, n, pixmap, f) { name, "graphics", title, unit, amount, f, what, n, pixmap, x_prepare, x_run, x_check, x_finish }
#define SQUARE(n) ((double)(n) * (n))

const struct test x_tests[] = {
	DRAW("x.ask", "A question to the X server and its answer", US, 1, ROUND, 0, 0, QUICK),
	DRAW("x.fill.10", "Small rectangles, 10 x 10", MOPS, 1, FILL, 10, 0, 0), DRAW("x.fill.500", "Large rectangles, 500 x 500", MOPS, SQUARE(500), FILL, 500, 0, QUICK),
	DRAW("x.scroll", "Scrolling 500 x 500", MOPS, 500.0 * 484, SCROLL, 500, 0, QUICK),
	DRAW("x.show.500", "A finished picture to the window", MOPS, SQUARE(500), SHOW, 500, 0, QUICK), DRAW("x.show.pixmap.500", "A finished picture to another", MOPS, SQUARE(500), SHOW, 500, 1, 0),
	DRAW("x.put.500", "A picture sent to the window", MBS, SQUARE(500) * 4, PUT, 500, 0, 0), DRAW("x.put.shm.500", "The same through shared memory", MBS, SQUARE(500) * 4, SHM, 500, 0, QUICK),
	DRAW("x.put.shm.pixmap.500", "The same, to a picture", MBS, SQUARE(500) * 4, SHM, 500, 1, 0), DRAW("x.put.32", "Icons sent, 32 x 32", MBS, SQUARE(32) * 4, PUT, 32, 0, 0),
	DRAW("x.get.500", "A picture read back from the window", MBS, SQUARE(500) * 4, GET, 500, 0, 0),
	DRAW("x.over.500", "A see-through picture laid over", MOPS, SQUARE(500), OVER, 500, 0, QUICK), DRAW("x.over.32", "The same, 32 x 32", MOPS, SQUARE(32), OVER, 32, 0, 0),
	DRAW("x.scale.500", "A picture shown at twice its size", MOPS, SQUARE(500), SCALE, 500, 0, 0),
	DRAW("x.text", "Letters", MOPS, LETTERS, TEXT, 0, 0, QUICK), DRAW("x.text.pixmap", "Letters, into a picture", MOPS, LETTERS, TEXT, 0, 1, 0),
	{ 0 }
};
