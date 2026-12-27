/*
 * g4-splash: G4 Linux's boot screen.
 *
 * The G4 appears in grey on a dark gradient and fills with colour, left to
 * right, as OpenRC starts the machine's services; a third of the way, the
 * release's name fades in under it. The colours are paua's (teal, blue, violet),
 * or the accent colour of whoever logged in last (/etc/g4linux/boot-colour).
 * When the login screen (or the live CD's desktop) takes the display, it
 * steps aside, and its last picture stays until they have drawn something.
 * Esc shows the boot messages instead.
 *
 * It draws on its own virtual console, in graphics mode, so the text of the
 * boot doesn't scribble over it; that text is still on the first console.
 * On a Mac whose graphics driver is a module (the Radeons), Open Firmware's
 * framebuffer is there first: it begins on that, if it has the colours, and
 * carries on on the driver's own.
 *
 *   g4-splash            run if the kernel command line says "splash"
 *   g4-splash --force    run regardless (for trying it out)
 *   g4-splash --demo     fill over five seconds, then exit
 *   g4-splash --still    draw the G4 in grey, as the start begins, and exit: for the live
 *                        CD's first program, while it looks for the disc (live/initramfs/init)
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/kd.h>
#include <linux/vt.h>
#include <math.h>
#include <sched.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include "mark.h"         /* the G4 (branding/art/make-mark.py) */
#ifndef NO_WORDS
#ifndef WORDS_FILE
#define WORDS_FILE "words.h"      /* the release's name (mkwords.c) */
#endif
#include WORDS_FILE
#endif

/* ---- The colours ---- */

static const unsigned char UNLIT[3] = {54, 58, 68};
static const unsigned char PAUA[3][3] = {{31, 193, 160}, {30, 143, 232}, {124, 92, 232}};

/* The accent colours as Dark shows them (apps/settings/appearance.c, the same names). */
static const struct { const char *name; unsigned char rgb[3]; } ACCENTS[] = {
	{"blue", {10, 132, 255}}, {"purple", {165, 80, 167}}, {"pink", {247, 79, 158}}, {"red", {255, 82, 87}},
	{"orange", {247, 130, 27}}, {"yellow", {255, 198, 0}}, {"green", {98, 186, 70}}, {"graphite", {140, 140, 140}},
};
#ifndef BOOT_COLOUR
#define BOOT_COLOUR "/etc/g4linux/boot-colour"
#endif
static unsigned char ramp[3][3];        /* the gradient, left to right */

static double clampd(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }

static double now(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

/* The gradient: the accent named in PATH (one word), lighter to deeper; paua if there is no such
 * file, or anything at all is wrong with it. (An ordinary file is read, and nothing else, so
 * this never waits.) */
static void choose_colours(const char *path)
{
	char word[16];
	ssize_t n = -1;
	struct stat st;
	memcpy(ramp, PAUA, sizeof ramp);
	int fd = open(path, O_RDONLY | O_NONBLOCK | O_NOCTTY | O_NOFOLLOW | O_CLOEXEC);
	if (fd < 0)
		return;
	if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode))
		n = read(fd, word, sizeof word - 1);
	close(fd);
	if (n <= 0)
		return;
	word[n] = 0;
	word[strcspn(word, "\n")] = 0;
	for (size_t i = 0; i < sizeof ACCENTS / sizeof ACCENTS[0]; i++)
		if (!strcmp(word, ACCENTS[i].name))
			for (int k = 0; k < 3; k++) {
				double c = ACCENTS[i].rgb[k];
				ramp[0][k] = (unsigned char)(c + (255 - c) * 0.30);
				ramp[1][k] = (unsigned char)c;
				ramp[2][k] = (unsigned char)(c * 0.76);
			}
}

/* The gradient's colour at T, 0 to 1 */
static void colour_at(double t, unsigned char c[3])
{
	t = clampd(t, 0, 1) * 2;
	int i = t >= 1;
	for (int k = 0; k < 3; k++)
		c[k] = (unsigned char)(ramp[i][k] + (ramp[i + 1][k] - ramp[i][k]) * (t - i) + 0.5);
}

/* ---- The framebuffer ---- */

#ifndef FB_DEV
#define FB_DEV "/dev/fb0"
#endif
static struct fb_var_screeninfo var;
static struct fb_fix_screeninfo fix;
static unsigned char *fb;               /* the first pixel; NULL: there's no screen just now */
static int W, H, bpp;
static int AW, AH;                      /* all that a display shows of the memory: more than W by H with two of different sizes */
static int screen = -1;                 /* FB_DEV */
static void *mapped;
static unsigned char *own;              /* a picture of our own that fb is, and show() writes; NULL: fb is the screen */

static void close_screen(void)
{
	if (mapped)
		munmap(mapped, fix.smem_len);
	free(own);
	if (screen >= 0)
		close(screen);
	fb = own = NULL;
	mapped = NULL;
	screen = -1;
}

/* Where the screen's first pixel is in FB_DEV. */
static size_t first_pixel(void)
{
	return (size_t)var.yoffset * fix.line_length + (size_t)var.xoffset * (bpp / 8);
}

/* Draw on the screen itself: 0 if it can't be mapped. */
static int map_screen(void)
{
	mapped = mmap(NULL, fix.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, screen, 0);
	if (mapped == MAP_FAILED) {
		mapped = NULL;
		return 0;
	}
	fb = (unsigned char *)mapped + first_pixel();
	return 1;
}

/* Does the driver keep a copy of the screen in memory, and bring that to the display itself? All of the
 * kernel's graphics drivers do (nouveau, on the GeForces), except radeon. What's drawn on such a copy where
 * it's mapped is known to the kernel by the page only, and it brings all the rows from the first such page to
 * the last to the display, from end to end: for each step of the filling, a strip some 25 pixels wide, that was
 * a megabyte at 1024 by 768, up to 20 times a second while the Mac was starting. A write() says what it
 * changes. The others (radeon, Open Firmware's screen, the older drivers) map the display's own memory:
 * drawing there costs what's drawn, and nothing else. */
static int kept_in_memory(void)
{
	size_t n = strnlen(fix.id, sizeof fix.id);
	return n > 5 && !memcmp(fix.id + n - 5, "drmfb", 5) && strncmp(fix.id, "radeon", 6);
}

/* Open the screen: NULL, or what's wrong with it. */
static const char *open_screen(void)
{
	W = H = bpp = 0;
	screen = open(FB_DEV, O_RDWR | O_CLOEXEC);
	if (screen < 0 || ioctl(screen, FBIOGET_VSCREENINFO, &var) < 0 || ioctl(screen, FBIOGET_FSCREENINFO, &fix) < 0) {
		close_screen();
		return "no framebuffer";
	}
	W = var.xres; H = var.yres; bpp = var.bits_per_pixel;
	if ((bpp != 32 && bpp != 16) || fix.visual != FB_VISUAL_TRUECOLOR || W < 320 || H < 240) {
		close_screen();
		return "unsupported screen";
	}
	/* With two displays of different sizes the kernel's drivers give the smaller one's as the screen, in a memory that's as
	 * large as both: what lies beside it is seen on the larger one, with whatever was in that memory before. */
	size_t id = strnlen(fix.id, sizeof fix.id);
	AW = W; AH = H;
	if (id > 5 && !memcmp(fix.id + id - 5, "drmfb", 5) && !var.xoffset && !var.yoffset) {
		if ((int)var.xres_virtual > W && (size_t)var.xres_virtual * (bpp / 8) <= fix.line_length)
			AW = var.xres_virtual;
		if ((int)var.yres_virtual > H && (size_t)var.yres_virtual * fix.line_length <= fix.smem_len)
			AH = var.yres_virtual;
	}
	if (kept_in_memory())
		fb = own = calloc(AH, fix.line_length);
	if (!own && !map_screen()) {
		close_screen();
		return "the framebuffer can't be mapped";
	}
	return NULL;
}

/* Columns [X0, X1) of rows [Y0, Y1) of our own picture, to the screen: 0 if it won't take them.
 *
 * The kernel's worker brings to the display, in one go, the rectangle around all that was written since it last
 * did. As a rule it waits for the display's next frame first; but not if X has the display, and then it would
 * go to work after each row, and it maps the whole screen anew each time. So nothing but interrupts comes
 * between our rows; for 128 KB at most, a millisecond or two on the slowest Macs, as others have work to do.
 * (All of a step is less than that. Where it isn't allowed, it just goes on without.) */
static int write_rows(int x0, int y0, int x1, int y1)
{
	struct sched_param first = {.sched_priority = 1}, usual = {.sched_priority = 0};
	size_t size = bpp / 8, n = (x1 - x0) * size;
	int good = 1, some = (int)((128 << 10) / n) + 1;
	for (int y = y0; y < y1 && good;) {
		int end = y1 - y > some ? y + some : y1;
		sched_setscheduler(0, SCHED_FIFO, &first);
		for (; y < end && good; y++) {
			size_t at = (size_t)y * fix.line_length + x0 * size;
			good = pwrite(screen, own + at, n, (off_t)(first_pixel() + at)) == (ssize_t)n;
		}
		sched_setscheduler(0, SCHED_OTHER, &usual);
	}
	return good;
}

/* What was drawn in columns [X0, X1) of rows [Y0, Y1) is to be seen: each drawing ends with this. (The first
 * drawing on a screen is of all of it, draw_all: from then on our own picture has every pixel right.) If the
 * screen won't be written to, it's mapped after all, and the picture so far put there. If it can't be mapped
 * either, it's most likely gone: fb stays our own picture, so that what is drawn meanwhile has somewhere to go,
 * and keep_screen finds out before the next step. */
static void show(int x0, int y0, int x1, int y1)
{
	if (!own)
		return;
	if (x0 < 0) x0 = 0;
	if (y0 < 0) y0 = 0;
	if (x1 > AW) x1 = AW;
	if (y1 > AH) y1 = AH;
	if (x0 >= x1 || y0 >= y1 || write_rows(x0, y0, x1, y1) || !map_screen())
		return;
	for (int y = 0; y < AH; y++)
		memcpy(fb + (size_t)y * fix.line_length, own + (size_t)y * fix.line_length, (size_t)AW * (bpp / 8));
	free(own);
	own = NULL;
}

/* Is the screen still there to draw on? Where the graphics chip's own driver is a module (radeon), it
 * loads after we've begun and takes the screen over from Open Firmware's framebuffer. The one we had open
 * is then gone for good, its memory the driver's, and the new one, as large as the panel, starts black: the
 * boot screen used to end there, with the start-up hardly begun. So this comes before any drawing: 1, it's as it
 * was; 2, it's a new one, and everything is to be drawn again; 0, there's none just now. */
static int keep_screen(void)
{
	struct fb_var_screeninfo v;
	if (screen >= 0 && ioctl(screen, FBIOGET_VSCREENINFO, &v) == 0 &&
	    v.xres == var.xres && v.yres == var.yres && v.bits_per_pixel == var.bits_per_pixel)
		return 1;
	close_screen();
	return open_screen() ? 0 : 2;
}

static uint32_t pack(int r, int g, int b)
{
	return ((uint32_t)(r >> (8 - var.red.length)) << var.red.offset) |
	       ((uint32_t)(g >> (8 - var.green.length)) << var.green.offset) |
	       ((uint32_t)(b >> (8 - var.blue.length)) << var.blue.offset) |
	       (var.transp.length ? ((uint32_t)0xff >> (8 - var.transp.length)) << var.transp.offset : 0);
}

static void put(int x, int y, int r, int g, int b)
{
	unsigned char *p = fb + (size_t)y * fix.line_length + (size_t)x * (bpp / 8);
	uint32_t v = pack(r, g, b);
	if (bpp == 32)
		*(uint32_t *)p = v;
	else if (bpp == 16)
		*(uint16_t *)p = (uint16_t)v;
}

/* The dark gradient, top to bottom. */
static void background(int y, int *r, int *g, int *b)
{
	double t = (double)y / (H - 1);
	*r = (int)(26 + (9 - 26) * t + 0.5);
	*g = (int)(29 + (10 - 29) * t + 0.5);
	*b = (int)(36 + (13 - 36) * t + 0.5);
}

/* ---- The logo, rasterised once ---- */

static int LX, LY, LW, LH;      /* where it sits, and its size, in pixels */
static unsigned char *cover;    /* 0-255: how much of each pixel the letters cover */
static unsigned char (*lit)[3]; /* each column's colour */

/* Eight thin rows to each row of pixels; each crosses the outline (mark.h) an even number of
 * times, and what lies between one crossing and the next is inside. */
static void rasterise(void)
{
	enum { SUB = 8, N = sizeof MARK_EDGES / sizeof MARK_EDGES[0], MAX = 16 };
	LH = H * 232 / 768;
	LW = (int)ceil(MARK_W * LH / MARK_H);
	LX = (W - LW) / 2;
	LY = (H - LH) / 2 - H * 40 / 768;
	free(cover);
	free(lit);
	cover = calloc((size_t)LW * LH, 1);
	lit = calloc(LW, sizeof *lit);
	float s = LH / MARK_H, *sum = calloc(LW + 1, sizeof *sum);
	if (!cover || !lit || !sum)
		exit(1);
	for (int x = 0; x < LW; x++)
		colour_at((double)x / LW, lit[x]);
	for (int y = 0; y < LH; y++) {
		memset(sum, 0, (LW + 1) * sizeof *sum);
		for (int j = 0; j < SUB; j++) {
			float at = (y + (j + 0.5f) / SUB) / s, xs[MAX];
			int n = 0;
			for (int i = 0; i < N && n < MAX; i++) {
				const float *e = MARK_EDGES[i];
				if ((e[1] <= at) == (e[3] <= at))
					continue;
				float x = (e[0] + (at - e[1]) / (e[3] - e[1]) * (e[2] - e[0])) * s;
				int k = n++;
				for (; k > 0 && xs[k - 1] > x; k--)
					xs[k] = xs[k - 1];
				xs[k] = x;
			}
			for (int i = 0; i + 1 < n; i += 2)
				for (int x = (int)xs[i]; x < LW && x < xs[i + 1]; x++)
					sum[x] += fminf(xs[i + 1], x + 1) - fmaxf(xs[i], x);
		}
		for (int x = 0; x < LW; x++)
			cover[y * LW + x] = (unsigned char)clampd(sum[x] * 255 / SUB + 0.5, 0, 255);
	}
	free(sum);
}

/* ---- The release's name, under the G4 ----
 *
 * words.h is a picture of it, made as the package is built (mkwords.c, from os-release), large;
 * here it is made the size this screen wants. Each byte is seven bits of cover, and a last bit
 * for the softer of the two greys. */
#ifdef WORDS
static int TX, TY, TW, TH;
static unsigned char *text;
static const unsigned char NAME[3] = {186, 191, 202}, SOFT[3] = {118, 124, 138};

static void make_words(void)
{
	double s = (double)H / WORDS_FOR;       /* (made for a screen WORDS_FOR rows high) */
	if (WORDS_W * s > W * 0.8)
		s = W * 0.8 / WORDS_W;          /* (a long name) */
	TW = (int)(WORDS_W * s);
	TH = (int)(WORDS_H * s);
	TX = (W - TW) / 2;
	TY = LY + LH + H * 46 / 768;
	free(text);
	text = calloc((size_t)TW * TH, 1);
	for (int y = 0; text && y < TH; y++) {
		int y0 = (int)(y / s), y1 = (int)((y + 1) / s);
		for (int x = 0; x < TW; x++) {
			int x0 = (int)(x / s), x1 = (int)((x + 1) / s), n = 0, c = 0, soft = 0;
			for (int j = y0; j < y1 && j < WORDS_H; j++)
				for (int i = x0; i < x1 && i < WORDS_W; i++, n++) {
					c += WORDS[j][i] >> 1;
					soft |= WORDS[j][i] & 1;
				}
			text[y * TW + x] = n ? (unsigned char)(c / n << 1 | soft) : 0;
		}
	}
}

/* The words, A of 256 there. */
static void draw_words(int a)
{
	for (int y = 0; text && y < TH; y++) {
		int r, g, b;
		background(TY + y, &r, &g, &b);
		for (int x = 0; x < TW; x++) {
			int v = text[y * TW + x], k = (v >> 1) * a / 127;
			if (v < 2)
				continue;
			const unsigned char *c = v & 1 ? SOFT : NAME;
			put(TX + x, TY + y, r + (c[0] - r) * k / 256, g + (c[1] - g) * k / 256, b + (c[2] - b) * k / 256);
		}
	}
	show(TX, TY, TX + TW, TY + TH);
}
#else
static void make_words(void) { }
static void draw_words(int a) { (void)a; }
#endif

/* Called at every step: the words fade in, over 0.8 seconds, once the G4 is a third full. */
static int words_at;            /* of 256 */
static void fade_words(double shown)
{
	if (words_at >= 256 || (!words_at && shown < 1 / 3.0))
		return;
	words_at = words_at + 13 > 256 ? 256 : words_at + 13;
	draw_words(words_at);
}

/* Draw logo columns [x0, x1) with the colour reaching `edge` (in pixels). */
static void draw_columns(int x0, int x1, double edge)
{
	if (x0 < 0) x0 = 0;
	if (x1 > LW) x1 = LW;
	for (int y = 0; y < LH; y++) {
		int br, bg, bb;
		background(LY + y, &br, &bg, &bb);
		for (int x = x0; x < x1; x++) {
			int c = cover[y * LW + x];
			if (!c)
				continue;
			/* A soft edge, eight pixels wide, between colour and grey. */
			double k = clampd((edge - x) / 8.0 + 0.5, 0, 1);
			double fr = UNLIT[0] + (lit[x][0] - UNLIT[0]) * k;
			double fg = UNLIT[1] + (lit[x][1] - UNLIT[1]) * k;
			double fb_ = UNLIT[2] + (lit[x][2] - UNLIT[2]) * k;
			put(LX + x, LY + y, (int)(br + (fr - br) * c / 255),
			    (int)(bg + (fg - bg) * c / 255), (int)(bb + (fb_ - bb) * c / 255));
		}
	}
	show(LX + x0, LY, LX + x1, LY + LH);
}

/* The dark gradient, the G4 in grey and the line of colour at the bottom edge: each pixel once, as it's
 * to be, so that nothing is seen to change where the same picture is there already (--still's). What else a
 * larger display shows goes on with the gradient. */
static void draw_all(void)
{
	for (int y = 0; y < AH; y++) {
		int r, g, b;
		background(y < H ? y : H - 1, &r, &g, &b);
		for (int x = y < H ? W : 0; x < AW; x++)
			put(x, y, r, g, b);
	}
	for (int y = 0; y < H; y++) {
		const unsigned char *c = y >= LY && y < LY + LH ? cover + (size_t)(y - LY) * LW : NULL;
		int r, g, b;
		background(y, &r, &g, &b);
		for (int x = 0; x < W; x++) {
			unsigned char line[3];
			int k = c && x >= LX && x < LX + LW ? c[x - LX] : 0;
			if (y < H - 4) {
				put(x, y, r + (UNLIT[0] - r) * k / 255, g + (UNLIT[1] - g) * k / 255, b + (UNLIT[2] - b) * k / 255);
			} else {
				colour_at((double)x / W, line);
				put(x, y, line[0], line[1], line[2]);
			}
		}
	}
	show(0, 0, AW, AH);
}

/* All of it, as it is with SHOWN of the G4 full: on a screen that's new to us. */
static void draw_afresh(double shown)
{
	rasterise();
	make_words();
	draw_all();
	if (shown > 0)
		draw_columns(0, LW, shown * LW);
	if (words_at)
		draw_words(words_at);
}

/* The same on a screen that came while we were there (keep_screen); then that screen is put on the display. The
 * kernel does that for a new driver's screen by itself only if the console in front is in text mode, and ours is
 * in graphics: the G4 went on filling up where nobody saw it, and the display kept the old screen's last picture,
 * or was black, until X set the mode. */
static void draw_on_new(double shown)
{
	draw_afresh(shown);
	struct fb_var_screeninfo v = var;
	v.activate = FB_ACTIVATE_NOW | FB_ACTIVATE_FORCE;
	ioctl(screen, FBIOPUT_VSCREENINFO, &v);
}

/* ---- Our own console ---- */

static int tty0 = -1, tty = -1, vt = 0;
static struct termios saved;
/* Set when the kernel asks for the console (X or a login wants it). */
static volatile sig_atomic_t release_asked;
static void on_release(int sig) { (void)sig; release_asked = 1; }

static int active_vt(void)
{
	struct vt_stat st;
	return ioctl(tty0, VT_GETSTATE, &st) == 0 ? st.v_active : -1;
}

static int open_console(void)
{
	char path[32];
	snprintf(path, sizeof path, "/dev/tty%d", vt);
	return open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC | O_NOCTTY);
}

/* init makes the console in front its own for each stage of the start-up, and the
 * kernel hangs that console up as the stage ends: what we opened goes dead, though the
 * console stays as we set it. Unnoticed, X's request for the screen reached us but our
 * answer got nowhere, and X waited for it for ever. Open it again. It sets the console back to
 * whole lines, too: Esc was kept there until someone pressed Return, so it did nothing. */
static void keep_console(void)
{
	int mode;
	struct termios t;
	if (tty < 0)
		return;
	if (ioctl(tty, KDGETMODE, &mode) != 0) {
		close(tty);
		tty = open_console();
	}
	if (tcgetattr(tty, &t) == 0 && (t.c_lflag & (ICANON | ECHO))) {
		t.c_lflag &= ~(ICANON | ECHO);
		tcsetattr(tty, TCSANOW, &t);
	}
}

static int take_console(void)
{
	if (tty0 < 0 && (tty0 = open("/dev/tty0", O_RDWR | O_CLOEXEC)) < 0)
		return -1;
	/* A console of its own, never the first: the live CD's desktop and the
	 * logins start there, and X starting on the splash's own console would
	 * go unnoticed, then be switched back to text under it. */
	vt = 8;
	tty = open_console();
	if (tty < 0) {
		if (ioctl(tty0, VT_OPENQRY, &vt) < 0 || vt < 2)
			return -1;
		tty = open_console();
		if (tty < 0)
			return -1;
	}
	/* Process control of the console: the kernel will not switch away from
	 * a console in graphics mode on its own, so it must ask us (SIGUSR1),
	 * and we let go at once. Without this, X starting on another console
	 * waits until the splash gives up, and the login screen never comes. */
	signal(SIGUSR1, on_release);
	signal(SIGUSR2, SIG_IGN);
	struct vt_mode vm = {.mode = VT_PROCESS, .relsig = SIGUSR1, .acqsig = SIGUSR2};
	ioctl(tty, VT_SETMODE, &vm);
	/* In graphics mode before it comes to the front: a console in text mode has its text
	 * drawn then, and with none, the picture that's there (--still's) went black for a moment. */
	ioctl(tty, KDSETMODE, KD_GRAPHICS);
	ioctl(tty0, VT_ACTIVATE, vt);
	ioctl(tty0, VT_WAITACTIVE, vt);
	struct termios t;
	if (tcgetattr(tty, &saved) == 0) {
		t = saved;
		t.c_lflag &= ~(ICANON | ECHO);
		tcsetattr(tty, TCSANOW, &t);
	}
	return 0;
}

/* Give the screen back; to the first console if `show_text`. */
static void release_console(int show_text)
{
	keep_console();
	if (tty >= 0) {
		struct vt_mode vm = {.mode = VT_AUTO};
		ioctl(tty, VT_SETMODE, &vm);
		ioctl(tty, KDSETMODE, KD_TEXT);
		tcsetattr(tty, TCSANOW, &saved);
		if (show_text && active_vt() == vt)
			ioctl(tty0, VT_ACTIVATE, 1);
		close(tty);
		tty = -1;
	}
}

/* ---- How far the boot has got: OpenRC's own records ---- */

#ifndef RC_DIR
#define RC_DIR "/run/openrc"
#endif

static int count_dir(const char *path)
{
	DIR *d = opendir(path);
	struct dirent *e;
	int n = 0;
	if (!d)
		return 0;
	while ((e = readdir(d)))
		if (e->d_name[0] != '.')
			n++;
	closedir(d);
	return n;
}

static int planned;

/* Software Update installing a year's release at start-up (g4-major) says how far it has
 * got in /run/g4linux/update-progress ("FRACTION TEXT"): the G4 fills with that instead,
 * for as long as it takes. 1 if it is installing (*frac set), else 0. */
static int update_progress(double *frac)
{
	FILE *f = fopen("/run/g4linux/update-progress", "r");
	if (!f)
		return 0;
	double v = 0;
	int ok = fscanf(f, "%lf", &v) == 1;
	fclose(f);
	if (ok)
		*frac = clampd(v, 0, 1);
	return ok;
}

/* OpenRC's level: it writes the one it's going to before it does anything else. */
static void run_level(char *level, int size)
{
	*level = 0;
	FILE *f = fopen(RC_DIR "/softlevel", "r");
	if (f) {
		if (fgets(level, size, f))
			level[strcspn(level, "\n")] = 0;
		fclose(f);
	}
}

static double boot_progress(int *done)
{
	double installing;
	if (update_progress(&installing)) {
		*done = 0;
		return installing;
	}
	int started = count_dir(RC_DIR "/started");
	char level[32];
	run_level(level, sizeof level);
	struct stat st;
	*done = stat(RC_DIR "/started/display-manager", &st) == 0 ||
		(strcmp(level, "default") == 0 && count_dir(RC_DIR "/starting") == 0 &&
		 started >= planned - 1);
	if (started >= planned)
		planned = started + 1;      /* services pulled in by others */
	return *done ? 1.0 : (double)started / planned;
}

/* Has the start-up gone quiet at time T? Every service that starts counts as news, so a slow Mac
 * keeps its picture however long it takes in all; five minutes with none, and the text console is
 * more use. A disk being checked after a power cut is one service, and says nothing until it is
 * done: it has half an hour. */
static int gone_quiet(double t)
{
	static int most = -1;
	static double heard;
	struct stat st;
	int started = count_dir(RC_DIR "/started");
	if (started > most) {
		most = started;
		heard = t;
	}
	return t - heard > (lstat(RC_DIR "/starting/fsck", &st) == 0 ? 1800 : 300);
}

/* Has the disk check given up? A disk it can't mend by itself needs a person: OpenRC stops there, and
 * what is left is messages and a login on the first console, no desktop. It leaves no record of that
 * (failed/ is emptied as it goes), but a check that worked is in started/, and this one is nowhere; or
 * still in starting/, with OpenRC itself gone (rc.starting is there for as long as it starts services). */
static int check_failed(double t)
{
	static int checking;
	static double gone;
	struct stat st;
	if (lstat(RC_DIR "/starting/fsck", &st) == 0 && lstat(RC_DIR "/rc.starting", &st) == 0) {
		checking = 1;
		gone = 0;
	} else if (lstat(RC_DIR "/started/fsck", &st) == 0) {
		checking = 0;
	} else if (checking && !gone) {
		gone = t;
	}
	return checking && gone && t - gone >= 1;
}

/* ---- Words on the first console ---- */

#ifndef FIRST_CONSOLE
#define FIRST_CONSOLE "/dev/tty1"
#define FIRST_SCREEN "/dev/vcsa1"       /* begins with: rows, columns, the cursor's column, its row */
#endif

/* It can't hold anything up: if the console won't take it at once, it isn't said. */
static void on_first_console(const char *text)
{
	int c = open(FIRST_CONSOLE, O_WRONLY | O_NONBLOCK | O_NOCTTY | O_CLOEXEC);
	if (c < 0)
		return;
	ssize_t n = write(c, text, strlen(text));
	(void)n;
	close(c);
}

/* What the check said went to the console in front, this one, where nobody would look for it; the first
 * console has only a login to show. So it's said there, above that login. */
static void say_check_failed(void)
{
	on_first_console("\n"
		"This Mac's disk has a fault that G4 Linux couldn't mend by itself, so\n"
		"it hasn't started. Your files are most likely still there.\n"
		"\n"
		"Wait for \"login:\", then log in with your own short name and password.\n"
		"(Nothing shows while you type a password.) Then type these two lines:\n"
		"    sudo fsck -A -f -y\n"
		"    sudo reboot\n"
		"\n"
		"If that doesn't help, start from the G4 Linux CD, copy your files to\n"
		"another disk, and then use First Aid in Disk Utility.\n\n");
}

/* What a service that's starting means to the person waiting for it. */
static const char *waits_for(const char *service)
{
	static const struct { const char *begins, *words; } list[] = {
		{"udev", "its own parts, such as graphics and sound"},
		{"modules", "its own parts, such as graphics and sound"},
		{"root", "its disk"}, {"localmount", "its disk"}, {"swap", "its disk"},
		{"g4-live", "the disc it starts from"},
		{"dhcpcd", "the network"}, {"iwd", "the network"}, {"net", "the network"},
	};
	for (size_t i = 0; i < sizeof list / sizeof *list; i++)
		if (!strncmp(service, list[i].begins, strlen(list[i].begins)))
			return list[i].words;
	return "one of the many things it starts";
}

/* "Still starting", as it is now. One service may have started others: the newest is the one at work. */
static void still_starting(char *text, size_t size)
{
	char name[40] = "", why[240], now_at[60] = "";
	struct timespec newest = {0, 0};
	struct stat st;
	double frac;
	DIR *d = opendir(RC_DIR "/starting");
	struct dirent *e;
	while (d && (e = readdir(d)))
		if (e->d_name[0] != '.' && fstatat(dirfd(d), e->d_name, &st, AT_SYMLINK_NOFOLLOW) == 0 &&
		    (st.st_mtim.tv_sec > newest.tv_sec || (st.st_mtim.tv_sec == newest.tv_sec && st.st_mtim.tv_nsec >= newest.tv_nsec))) {
			newest = st.st_mtim;
			snprintf(name, sizeof name, "%.30s", e->d_name);
		}
	if (d)
		closedir(d);
	if (!strcmp(name, "fsck"))
		snprintf(why, sizeof why, "It's checking its disk for faults. With a large disk that can take\n"
			"an hour or more, and turning the Mac off now could damage files.\n");
	else if (update_progress(&frac))
		snprintf(why, sizeof why, "It's installing an update. That can take an hour or more, and a Mac\n"
			"that's turned off in the middle of it may not start again.\n");
	else
		snprintf(why, sizeof why, "It's waiting for %s.\n%s", waits_for(name),
			gone_quiet(now()) ? "That's taking longer than usual.\n" : "");
	if (*name)
		snprintf(now_at, sizeof now_at, "Now: %s. ", name);
	snprintf(text, size, "\n\033[1mThis Mac is still starting. Please don't turn it off.\033[0m\n\n"
		"%sIt goes on by itself.\n\n(%sStarted so far: %d of %d.)\n\n", why, now_at, count_dir(RC_DIR "/started"), planned);
}

/* Where the first console's cursor is: its column and row; 0 if that can't be known. */
static int first_cursor(int *rows, int *x, int *y)
{
	unsigned char c[4];
	int fd = open(FIRST_SCREEN, O_RDONLY | O_CLOEXEC), ok = fd >= 0 && read(fd, c, 4) == 4;
	if (fd >= 0)
		close(fd);
	if (ok) {
		*rows = c[0];
		*x = c[2];
		*y = c[3];
	}
	return ok;
}

static volatile sig_atomic_t stop;
static void on_signal(int sig) { (void)sig; stop = 1; }

/* ---- The hand-over ----
 *
 * The console X runs on, for g4-dm and the Setup Assistant alike. X goes to it before anything
 * else, and a console in text mode has its text drawn as it comes to the front. This one has none:
 * the screen went black there, and stayed so until X and then the login window had started. In
 * graphics mode nothing is drawn, and our last picture stays (X, started with -background none,
 * keeps what it finds). X sets that mode itself in a moment, and sets text again when it ends. */
#ifndef X_CONSOLE
#define X_CONSOLE "/dev/tty7"
#endif
enum { X_VT = 7 };

/* Let whoever asked for the screen have it. If that's X, stay until it has its console in hand (at
 * once, as a rule). If it isn't, or X never does, that console goes back to text: a console in
 * graphics mode that nobody looks after can't be left from the keyboard. */
static void hand_over(void)
{
	int c = open(X_CONSOLE, O_RDWR | O_NONBLOCK | O_CLOEXEC | O_NOCTTY), taken = 0;
	struct vt_mode vm;
	if (c >= 0)
		ioctl(c, KDSETMODE, KD_GRAPHICS);
	ioctl(tty, VT_RELDISP, 1);
	if (c < 0)
		return;
	if (active_vt() == X_VT && fb) {        /* whole, as it's to be looked at for a while */
		draw_columns(0, LW, LW + 8);
		draw_words(256);
	}
	for (double until = now() + 30; !taken && !stop && active_vt() == X_VT && now() < until; usleep(20000))
		taken = ioctl(c, VT_GETMODE, &vm) == 0 && vm.mode == VT_PROCESS;
	if (!taken)
		ioctl(c, KDSETMODE, KD_TEXT);
	close(c);
}

/* Has someone turned the Mac off, or restarted it, while it was starting? (single: for one person, in text) */
static int going_down(void)
{
	char level[32];
	run_level(level, sizeof level);
	return !strcmp(level, "shutdown") || !strcmp(level, "single");
}

/* This screen is gone and the Mac is still starting: it gave up, or a key put it away. The first console is in
 * front then, and there's nothing on it: OpenRC says only what's wrong there (rc_quiet), the kernel too, and
 * the login comes after the last service. A black screen, that was, with the Mac at work behind it, in the worst
 * case on its disk. So it says that it's starting, and what it waits for, until X is in front, all has started or it's going down.
 * Then the words go, also from above a login that was quicker. What others have written there stays; and once
 * someone writes below the words, or if there's no room for them, they're not brought up to date any more. */
static void say_still_starting(void)
{
	char text[640], said[640] = "", b[700];
	int rows = 0, x = 0, y = 0, left = 0, top = 0, lines = 0, done = 0;
	struct stat st;
	for (; !stop && !going_down() && active_vt() != X_VT && !check_failed(now()); usleep(250000)) {
		boot_progress(&done);
		if (done && lstat(RC_DIR "/rc.starting", &st) != 0)
			break;
		int known = first_cursor(&rows, &x, &y);
		if (*said && (!known || x || y != top + lines))
			continue;
		still_starting(text, sizeof text);
		if (!strcmp(text, said))
			continue;
		if (!*said) {
			left = x;
			top = y;
		}
		lines = 0;
		for (char *c = text; *c; c++)
			lines += *c == '\n';
		if (!known || top + lines >= rows - 1) {
			on_first_console(text);
			return;
		}
		snprintf(b, sizeof b, "\033[%d;%dH\033[J%s", top + 1, left + 1, text);
		on_first_console(b);
		strcpy(said, text);
	}
	if (*said && first_cursor(&rows, &x, &y) && y >= top + lines && y < rows - 1) {
		top += left > 0;        /* (that line was there before) */
		lines -= left > 0;
		snprintf(b, sizeof b, "\0337\033[%d;1H\033[%dM\0338\033[%dA", top + 1, lines, lines);
		on_first_console(b);
	}
	/* (a check that ends because the Mac is going down hasn't failed) */
	if (!stop && !going_down() && check_failed(now()))
		say_check_failed();
}

/* A screen to draw on: NULL once there is one, or what's wrong with the one there is. Open Firmware
 * leaves most Macs at 8 bits, too few for this picture, and a Radeon's own driver takes the screen
 * over some seconds into the start-up. The console stays as it is until then. It isn't waited for
 * once everything has started, someone has another console in front (X, say), or the disk check has
 * given up: there's nothing to show any more. */
static const char *wait_for_screen(void)
{
	int front = active_vt(), done = 0;
	const char *wrong;
	while ((wrong = open_screen()) && !stop && !done && active_vt() == front && !check_failed(now()) && !gone_quiet(now())) {
		usleep(250000);
		boot_progress(&done);
	}
	return wrong;
}

/* The picture as the start begins, on whatever console is in front, and no more: what is said there
 * later (that there's no disc, say) is drawn over it. 0 if it's there. (fsync: the driver may keep a
 * copy of the screen that it shows from time to time.) */
static int draw_still(void)
{
	if (open_screen())
		return 1;
	choose_colours(BOOT_COLOUR);
	draw_afresh(0);
	fsync(screen);
	close_screen();
	return 0;
}

#ifndef SPLASH_TEST
int main(int argc, char **argv)
{
	int force = 0, demo = 0, still = 0;
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--force")) force = 1;
		else if (!strcmp(argv[i], "--demo")) force = demo = 1;
		else if (!strcmp(argv[i], "--still")) still = 1;
		else { fprintf(stderr, "usage: g4-splash [--force|--demo|--still]\n"); return 2; }
	}
	if (!force) {
		char cmd[4096] = "";
		FILE *f = fopen("/proc/cmdline", "r");
		if (f) { if (!fgets(cmd, sizeof cmd, f)) cmd[0] = 0; fclose(f); }
		char *p = cmd;
		int found = 0;
		for (char *tok; (tok = strtok(p, " \n")); p = NULL)
			if (!strcmp(tok, "splash")) found = 1;
		if (!found)
			return 0;
	}
	if (still)
		return draw_still();

	signal(SIGTERM, on_signal);
	signal(SIGINT, on_signal);
	signal(SIGHUP, on_signal);

	planned = count_dir("/etc/runlevels/sysinit") + count_dir("/etc/runlevels/boot") +
		  count_dir("/etc/runlevels/default");
	if (planned < 1)
		planned = 1;

	tty0 = open("/dev/tty0", O_RDWR | O_CLOEXEC);
	const char *wrong = demo ? open_screen() : wait_for_screen();
	if (wrong) {
		fprintf(stderr, "g4-splash: %s (%dx%d, %d bits)\n", wrong, W, H, bpp);
		if (!demo && !stop && (gone_quiet(now()) || check_failed(now())))
			say_still_starting();
		return 1;
	}
	if (take_console() < 0) {
		fprintf(stderr, "g4-splash: no free console\n");
		return 1;
	}

	choose_colours(BOOT_COLOUR);
	draw_afresh(0);

	double start = now(), shown = 0, finished_at = 0, installed = -1e9, screen_at = start;
	int show_text = 0;
	while (!stop) {
		int done = 0;
		double target = demo ? clampd((now() - start) / 5.0, 0, 1) : boot_progress(&done);
		if (demo && target >= 1)
			done = 1;
		/* Glide towards the target: never back, never jumping. */
		double next = shown + (target - shown) * 0.12;
		if (target - shown > 0.002 && next - shown < 0.002) next = shown + 0.002;
		if (next > target) next = target;
		int there = keep_screen();
		if (there == 2)
			draw_on_new(shown);
		if (there) {
			screen_at = now();
			if (next > shown) {
				int a = (int)(shown * LW), b = (int)(next * LW);
				draw_columns(a - 8, b + 9, next * LW);
				shown = next;
			}
			fade_words(shown);
		}
		if (done && shown >= 0.999 && !finished_at)
			finished_at = now();

		/* Someone wants the screen (X, a login): let the switch happen, and
		 * our work is done. */
		keep_console();
		if (release_asked) {
			hand_over();
			break;
		}
		/* Someone else took the screen: our work is done. */
		int act = active_vt();
		if (act > 0 && act != vt)
			break;
		/* Esc: the boot messages, please. */
		char c;
		while (read(tty, &c, 1) == 1)
			if (c == 27) show_text = 1;
		if (show_text)
			break;
		if (demo && finished_at && now() - finished_at > 1.5)
			break;
		/* The disk needs a person: the messages, at once. (Nor is there a picture to keep if the graphics
		 * driver took the screen and gave none back.) */
		if (check_failed(now()) || now() - screen_at > 30) {
			show_text = 1;
			break;
		}
		/* Nothing took over: show the text console's login prompt. (Not while
		 * Software Update installs: that takes as long as it takes.) */
		double frac;
		if (update_progress(&frac))
			installed = now();
		else if ((finished_at && now() - finished_at > 45) ||
			 (gone_quiet(now()) && now() - installed > 300)) {
			show_text = 1;
			break;
		}
		usleep(40000);
	}
	release_console(show_text || demo);
	close_screen();
	if (!demo)
		say_still_starting();
	return 0;
}
#endif
