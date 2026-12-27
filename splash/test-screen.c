/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The boot screen when its screen changes under it (the graphics chip's driver takes over from Open
 * Firmware's framebuffer), or has too few colours until then; and as it hands the screen over, to X
 * or to someone at the keyboard. And the still picture the live CD's first program has it draw.
 * The kernel's part is played by the functions below. All of it twice: with drivers that map the display's own
 * memory, and (test-screen kept) with one that keeps a copy of the screen and is told what's new on it.
 * make test-screen */
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <linux/fb.h>
#include <linux/kd.h>
#include <linux/vt.h>

/* ---- The screens: each new one replaces the last, whose descriptor and picture are dead then ---- */

enum { SCREEN_FD = 1000, X_FD = 7000, TTY0_FD = 7001, OUR_FD = 7002 };
static struct { int w, h, bpp, pitch, there, ox, oy, kept, mapped, drawn, aw, ah; unsigned char *mem; } s[256];
static int kept;                        /* new screens are such as the driver keeps a copy of */
static int n = -1, opened, open_now;    /* the newest; how often one was opened, and how many are open */
static int on_display = -1;             /* the one the display shows: a driver's new one isn't there until it's asked for */
static uint32_t shown_first;            /* and the picture that was on it as it came there */
static int asked, refused;              /* how often it was asked for; the driver won't */
static uint32_t picture(int *spilt);

static int ox, oy;                      /* where in a new screen's memory its first pixel is */
static int aw, ah;                      /* and how large it is, if it's larger than the screen: for a second display */
static void new_screen(int w, int h, int bits)
{
	n++;
	s[n].kept = kept;
	s[n].w = w; s[n].h = h; s[n].bpp = bits; s[n].there = 1;
	s[n].ox = ox;
	s[n].oy = oy;
	s[n].aw = aw > w ? aw : w;
	s[n].ah = ah > h ? ah : h;
	s[n].pitch = s[n].aw * bits / 8 + 64;   /* (rows are longer than what's seen of them) */
	s[n].mem = malloc((size_t)s[n].pitch * (oy + s[n].ah));
	memset(s[n].mem, 0x5a, (size_t)s[n].pitch * (oy + s[n].ah));
}

/* ---- The consoles ---- */

static int front = 8, wanted, x_graphics, x_process, x_takes_after, when_released = -1;
static int ours_graphics, ours_process, as_it_came = -1;        /* our own console, and how it was as it came to the front */
static int flushed;

static int fake_open(const char *path, int flags, ...)
{
	(void)flags;
	if (!strcmp(path, "/dev/tty7"))
		return X_FD;
	if (!strcmp(path, "/dev/tty8"))
		return OUR_FD;
	if (strcmp(path, "/dev/fb0") || n < 0 || !s[n].there) {
		errno = ENODEV;
		return -1;
	}
	opened++;
	open_now++;
	return SCREEN_FD + n;
}

/* (A screen that's gone: freed as it's let go, so that drawing on it afterwards is caught.) */
static uint32_t still_picture;          /* what was on the last one */
static void let_go(int i)
{
	int spilt;
	if (i == n)
		still_picture = picture(&spilt);
	free(s[i].mem);
	s[i].mem = NULL;
}

static int fake_close(int fd)
{
	if (fd >= SCREEN_FD && fd < SCREEN_FD + 256) {
		open_now--;
		if (!s[fd - SCREEN_FD].mapped && s[fd - SCREEN_FD].mem)
			let_go(fd - SCREEN_FD);
	}
	return 0;
}

static int fake_ioctl(int fd, unsigned long what, ...)
{
	va_list ap;
	va_start(ap, what);
	void *arg = va_arg(ap, void *);
	va_end(ap);
	if (fd >= SCREEN_FD && fd < SCREEN_FD + 256) {
		int i = fd - SCREEN_FD;
		if (i != n || !s[i].there) {
			errno = ENODEV;
			return -1;
		}
		if (what == FBIOGET_VSCREENINFO) {
			struct fb_var_screeninfo *v = arg;
			memset(v, 0, sizeof *v);
			v->xres = s[i].w; v->yres = s[i].h; v->bits_per_pixel = s[i].bpp;
			v->xoffset = s[i].ox; v->yoffset = s[i].oy;
			v->xres_virtual = s[i].aw; v->yres_virtual = s[i].oy + s[i].ah;
			v->red = s[i].bpp == 32 ? (struct fb_bitfield){16, 8, 0} : (struct fb_bitfield){11, 5, 0};
			v->green = s[i].bpp == 32 ? (struct fb_bitfield){8, 8, 0} : (struct fb_bitfield){5, 6, 0};
			v->blue = s[i].bpp == 32 ? (struct fb_bitfield){0, 8, 0} : (struct fb_bitfield){0, 5, 0};
		} else if (what == FBIOPUT_VSCREENINFO) {       /* (the same mode again: only by force) */
			struct fb_var_screeninfo *v = arg;
			int spilt;
			asked++;
			if (refused || (int)v->xres != s[i].w || (int)v->yres != s[i].h || (int)v->bits_per_pixel != s[i].bpp) {
				errno = EINVAL;
				return -1;
			}
			if (v->activate == (FB_ACTIVATE_NOW | FB_ACTIVATE_FORCE)) {
				on_display = i;
				shown_first = picture(&spilt);
			}
		} else {
			struct fb_fix_screeninfo *f = arg;
			memset(f, 0, sizeof *f);
			f->visual = FB_VISUAL_TRUECOLOR;
			f->line_length = s[i].pitch;
			f->smem_len = s[i].pitch * (s[i].oy + s[i].ah);
			snprintf(f->id, sizeof f->id, "%s", s[i].kept ? "nouveaudrmfb" : i % 2 ? "radeondrmfb" : "OFfb ATY,Rage12");
		}
		return 0;
	}
	if (fd == TTY0_FD && what == VT_GETSTATE) {
		((struct vt_stat *)arg)->v_active = front;
		return 0;
	}
	if (fd == OUR_FD && what == KDSETMODE)
		ours_graphics = (long)arg == KD_GRAPHICS;
	if (fd == OUR_FD && what == VT_SETMODE)
		ours_process = ((struct vt_mode *)arg)->mode == VT_PROCESS;
	if (fd == TTY0_FD && what == VT_ACTIVATE) {
		front = (int)(long)arg;
		as_it_came = ours_graphics && ours_process;
	}
	if (fd == X_FD && what == KDSETMODE)
		x_graphics = (long)arg == KD_GRAPHICS;
	if (fd == X_FD && what == VT_GETMODE)
		((struct vt_mode *)arg)->mode = x_process ? VT_PROCESS : VT_AUTO;
	if (fd == OUR_FD && what == VT_RELDISP) {
		front = wanted;
		when_released = x_graphics;
	}
	return 0;
}

static void *fake_mmap(void *a, size_t len, int prot, int flags, int fd, off_t off)
{
	(void)a; (void)len; (void)prot; (void)flags; (void)off;
	int i = fd - SCREEN_FD;
	if (i != n || !s[i].there) {
		errno = ENODEV;
		return MAP_FAILED;
	}
	s[i].mapped = 1;
	return s[i].mem;
}

static int fake_munmap(void *a, size_t len)
{
	(void)len;
	for (int i = 0; i <= n; i++)
		if (s[i].mapped && a == s[i].mem) {
			s[i].mapped = 0;
			let_go(i);
			return 0;
		}
	abort();
}

/* The kernel's side of a write to a screen that it keeps a copy of (drm_fb_helper.c): the rectangle around all
 * that's new, brought to the display with the next frame. */
static int ahead, not_ahead;            /* the program lets nothing come between; writes when it didn't */
static size_t held, held_most;          /* bytes written so at a time */
static int undrawn;                     /* writes to a screen that hadn't had all of its rows, whole, from the first to the last */
static int dirty[4] = {1 << 30, 1 << 30, 0, 0}, writes;
static double brought;                  /* bytes to the display */
static int fail_at, fail_short;         /* that write, and all after it, fail; or are cut short */
static void frame(void)
{
	if (dirty[0] < dirty[2] && dirty[1] < dirty[3])
		brought += (double)(dirty[2] - dirty[0]) * (dirty[3] - dirty[1]);
	dirty[0] = dirty[1] = 1 << 30;
	dirty[2] = dirty[3] = 0;
}
static ssize_t fake_pwrite(int fd, const void *what, size_t len, off_t at)
{
	int i = fd - SCREEN_FD;
	writes++;
	not_ahead += !ahead;
	if (i != n || !s[i].there) {
		errno = ENODEV;
		return -1;
	}
	if (!s[i].kept)                 /* (such a screen is drawn on, not written to) */
		abort();
	if (fail_at && writes >= fail_at) {
		if (!fail_short) {
			errno = EPERM;
			return -1;
		}
		len /= 2;
	}
	if (at < 0 || (size_t)at + len > (size_t)s[i].pitch * (s[i].oy + s[i].ah))
		abort();
	memcpy(s[i].mem + at, what, len);
	held += len;
	if (held > held_most)
		held_most = held;
	if (s[i].drawn < s[i].ah) {
		if (len == (size_t)s[i].aw * s[i].bpp / 8 && (size_t)at == (size_t)s[i].pitch * (s[i].oy + s[i].drawn) + (size_t)s[i].ox * s[i].bpp / 8)
			s[i].drawn++;
		else
			undrawn++;
	}
	int y0 = (int)(at / s[i].pitch), y1 = (int)((at + len + s[i].pitch - 1) / s[i].pitch);
	int x0 = 0, x1 = s[i].pitch;
	if (y1 - y0 == 1) {
		x0 = (int)(at % s[i].pitch);
		x1 = x0 + (int)len;
	}
	if (x0 < dirty[0]) dirty[0] = x0;
	if (y0 < dirty[1]) dirty[1] = y0;
	if (x1 > dirty[2]) dirty[2] = x1;
	if (y1 > dirty[3]) dirty[3] = y1;
	return (ssize_t)len;
}
static int fake_setscheduler(int pid, int policy, const struct sched_param *how)
{
	(void)pid; (void)how;
	ahead = policy == SCHED_FIFO;
	held = 0;
	return 0;
}

static int fake_fsync(int fd)
{
	flushed += fd == SCREEN_FD + n;
	return 0;
}

/* Time passes only here. */
static double clock_now = 100, driver_at, front_at;     /* when the driver comes, and when another console does */
static int fake_usleep(unsigned us)
{
	frame();
	clock_now += us / 1e6;
	if (driver_at && clock_now >= driver_at) {
		driver_at = 0;
		new_screen(1280, 854, 32);
	}
	if (front_at && clock_now >= front_at) {
		front_at = 0;
		front = 7;
	}
	if (x_takes_after && !--x_takes_after)
		x_process = x_graphics = 1;
	return 0;
}
static int fake_gettime(int which, struct timespec *t)
{
	(void)which;
	t->tv_sec = (time_t)clock_now;
	t->tv_nsec = (long)((clock_now - t->tv_sec) * 1e9);
	return 0;
}

#define open fake_open
#define close fake_close
#define ioctl fake_ioctl
#define mmap fake_mmap
#define munmap fake_munmap
#define fsync fake_fsync
#define pwrite fake_pwrite
#define sched_setscheduler fake_setscheduler
#define usleep fake_usleep
#define clock_gettime fake_gettime
#define SPLASH_TEST
#define RC_DIR "test-rc"        /* (in a folder of the test's own) */
#include "g4-splash.c"
#undef open
#undef close

static int failed;
static void check(const char *what, int ok)
{
	printf("%s: %s\n", ok ? "ok" : "FAIL", what);
	failed += !ok;
}

/* The picture on the newest screen, and on nothing but it: the ends of the rows are as they were. */
static uint32_t picture(int *spilt)
{
	uint32_t h = 2166136261u;
	*spilt = 0;
	for (int y = 0; y < s[n].h; y++) {
		unsigned char *row = s[n].mem + (size_t)(s[n].oy + y) * s[n].pitch + (size_t)s[n].ox * (s[n].bpp / 8);
		for (int x = 0; x < s[n].w * s[n].bpp / 8; x++)
			h = (h ^ row[x]) * 16777619u;
		for (int x = s[n].w * s[n].bpp / 8; x < s[n].pitch - s[n].ox * (s[n].bpp / 8); x++)
			*spilt += row[x] != 0x5a;
		for (int x = -s[n].ox * (s[n].bpp / 8); x < 0; x++)
			*spilt += row[x] != 0x5a;
	}
	for (int i = 0; i < s[n].pitch * s[n].oy; i++)
		*spilt += s[n].mem[i] != 0x5a;
	return h;
}

/* Someone looking at the newest screen, all the time. */
static unsigned char *as_it_was;
static volatile int eye_shut, looks, changed;
static void *eye(void *mem)
{
	size_t size = (size_t)s[n].pitch * s[n].h;
	for (; !eye_shut; looks++)
		changed += memcmp(mem, as_it_was, size) != 0;
	return NULL;
}

/* What a boot that had that screen from the start would show. */
static uint32_t from_the_start(int w, int h, int bits, double shown, int words)
{
	int spilt;
	close_screen();
	new_screen(w, h, bits);
	open_screen();
	words_at = words;
	draw_afresh(shown);
	return picture(&spilt);
}

/* The filling, a step for each frame that shows one, and the words fading in: what the start-up does. */
static void fill(int steps)
{
	draw_afresh(0);
	frame();
	brought = 0;
	for (int i = 0; i < steps; i++) {
		int a = LW * i / steps, b = LW * (i + 1) / steps;
		draw_columns(a - 8, b + 9, b);
		fade_words((i + 1.0) / steps);
		frame();
	}
}

/* A driver that keeps a copy of the screen: what it's told is new, and when it won't be told. */
static void told(void)
{
	int spilt;
	static const int size[][3] = {{640, 480, 16}, {800, 600, 32}, {1024, 768, 32}, {1024, 768, 16}, {1280, 854, 32}, {1440, 900, 32}, {1920, 1200, 32}};
	for (unsigned i = 0; i < sizeof size / sizeof size[0]; i++) {
		char what[80];
		uint32_t p[2];
		double all = 0;
		for (kept = 0; kept < 2; kept++) {
			ox = i % 2 * 8;         /* (within what's left of a row) */
			oy = i % 3 * 5;
			close_screen();
			new_screen(size[i][0], size[i][1], size[i][2]);
			open_screen();
			words_at = 0;
			fill(100);
			p[kept] = picture(&spilt);
			failed += spilt != 0;
			all = 100.0 * s[n].pitch * LH;
		}
		ox = oy = 0;
		snprintf(what, sizeof what, "%d by %d, %d bits: the same picture", size[i][0], size[i][1], size[i][2]);
		check(what, p[0] == p[1] && !spilt);
		printf("    to the display for a filling: %.1f MB, not %.1f\n", brought / 1e6, all / 1e6);
		check("...and little of it to the display at each step", brought > 0 && brought < all / 12);
	}
	kept = 1;
	check("nothing came between the rows", writes > 0 && !not_ahead && !ahead);
	check("...nor had to wait for more than 128 KB and a row", held_most > 0 && held_most <= (128 << 10) + 1920 * 4);
	check("a screen's first writes are all of it, and nothing we haven't drawn", !undrawn);

	uint32_t whole = from_the_start(1024, 768, 32, 0.7, 256);
	for (int short_ones = 0; short_ones < 2; short_ones++)
		for (int at = 1; at < 2200; at += 433) {        /* in the first drawing, the strip or the words */
			close_screen();
			new_screen(1024, 768, 32);
			open_screen();
			words_at = 256;
			writes = 0;
			fail_at = at;
			fail_short = short_ones;
			draw_afresh(0.7);
			int stopped = writes, there = s[n].mapped;
			fail_at = 0;
			uint32_t p = picture(&spilt);
			if (at <= 768 + LH + TH)
				check(short_ones ? "a write cut short: mapped, and the picture is whole" : "a write refused: mapped, and the picture is whole",
				      there && stopped == at && p == whole && !spilt && !ahead);
			else
				check("(none of them refused)", !there && p == whole && !spilt);
		}
	close_screen();
	new_screen(1024, 768, 32);
	open_screen();
	draw_afresh(0.2);
	s[n].there = 0;                 /* gone in the middle of it all */
	draw_columns(0, LW, 0.3 * LW);
	draw_words(200);
	check("a screen that goes while it's drawn on: neither written nor mapped, and no harm", !s[n].mapped && fb && !ahead);
	check("...and then there's none", keep_screen() == 0 && !fb && open_now == 0);
	new_screen(1024, 768, 32);
	check("...until there's another", keep_screen() == 2);
	words_at = 200;
	draw_afresh(0.7);
	check("...that has the whole picture", picture(&spilt) == from_the_start(1024, 768, 32, 0.7, 200));
	close_screen();
	n = -1;
	opened = open_now = 0;
	words_at = 0;
}

int main(int argc, char **argv)
{
	int spilt;
	(void)argv;
	choose_colours("/nowhere");
	if (argc > 1)
		told();
	check("no screen", open_screen() != NULL && !fb && keep_screen() == 0);

	new_screen(1024, 768, 32);
	check("a screen", !open_screen() && fb && W == 1024 && H == 768);
	draw_afresh(0);
	check("it stays", keep_screen() == 1 && keep_screen() == 1 && opened == 1);
	check("...and nobody asks for it", !asked);
	draw_columns(0, LW, 0.25 * LW);

	new_screen(1280, 800, 32);
	check("the driver's screen, larger", keep_screen() == 2 && W == 1280 && H == 800);
	draw_on_new(0.25);
	uint32_t p = picture(&spilt);
	check("...is put on the display, with the picture on it already", on_display == n && shown_first == p);
	check("...asked for once, and it stays", asked == 1 && keep_screen() == 1);
	check("nothing drawn past its edge", !spilt);
	check("only it is open", open_now == 1);
	check("the picture of a quarter of the way", p == from_the_start(1280, 800, 32, 0.25, 0));

	words_at = 130;                 /* the words half there */
	new_screen(1440, 900, 16);
	check("one of 16 bits", keep_screen() == 2 && bpp == 16);
	draw_afresh(0.6);
	p = picture(&spilt);
	check("nothing drawn past its edge, 16 bits", !spilt);
	check("the picture, words and all", p == from_the_start(1440, 900, 16, 0.6, 130));

	/* Two displays: the screen is as large as the smaller one, and the larger one shows all of the memory. (A driver of
	 * the kernel's: with an odd number here, or one that keeps a copy.) */
	words_at = 0;
	aw = 1600; ah = 1024;
	do
		new_screen(1440, 900, 32);
	while (!kept && !(n % 2));
	check("two displays: the smaller one's size", keep_screen() == 2 && W == 1440 && H == 900 && AW == 1600 && AH == 1024);
	draw_afresh(0.3);
	int bare = 0, uneven = 0;
	for (int y = 0; y < 1024; y++) {
		uint32_t *row = (uint32_t *)(void *)(s[n].mem + (size_t)y * s[n].pitch);
		for (int x = y < 900 ? 1440 : 0; x < 1600; x++) {
			bare += row[x] == 0x5a5a5a5a;
			uneven += row[x] != (y < 900 ? row[1599] : ((uint32_t *)(void *)(s[n].mem + 899u * s[n].pitch))[1599]);
		}
		bare += 1000 * (row[1600] != 0x5a5a5a5a);
	}
	check("...the rest of the larger one is dark, too, and nothing past its edge", !bare && !uneven);
	p = picture(&spilt);
	aw = ah = 0;
	check("...and the picture is the one of a screen by itself", p == from_the_start(1440, 900, 32, 0.3, 0));

	words_at = 0;
	new_screen(1280, 1024, 32);
	refused = 1;
	keep_screen();
	draw_on_new(0.5);
	check("one that isn't put on the display when asked: drawn on all the same", on_display != n && keep_screen() == 1 &&
	      picture(&spilt) == from_the_start(1280, 1024, 32, 0.5, 0) && !spilt);
	refused = 0;

	s[n].there = 0;
	check("the screen goes", keep_screen() == 0 && !fb && open_now == 0);
	check("still none", keep_screen() == 0 && open_now == 0);
	new_screen(1024, 768, 32);
	check("then there's one", keep_screen() == 2 && fb && open_now == 1);
	draw_afresh(0.6);
	close_screen();
	new_screen(1024, 768, 8);
	check("one we can't draw on (8 bits)", keep_screen() == 0 && !fb && open_now == 0);

	/* The still picture, before there's a system: the same as the one that comes after it. */
	words_at = 0;
	new_screen(1024, 768, 32);
	front = 1;
	check("the still picture is drawn", !draw_still());
	check("...it's shown, and the screen let go", flushed == 1 && !fb && open_now == 0);
	check("...on the console that's in front", front == 1 && !ours_graphics && as_it_came == -1);
	check("...and it's the one the start-up screen begins with", still_picture == from_the_start(1024, 768, 32, 0, 0));
	size_t size = (size_t)s[n].pitch * s[n].h;
	as_it_was = malloc(size);
	if (!as_it_was)
		return 2;
	memcpy(as_it_was, s[n].mem, size);
	pthread_t other;
	if (pthread_create(&other, NULL, eye, s[n].mem))
		return 2;
	for (int i = 0; i < 40 || (looks < 20 && i < 4000); i++)
		draw_all();
	eye_shut = 1;
	pthread_join(other, NULL);
	check("...drawn over itself, it's never seen to change", looks >= 20 && !changed);
	free(as_it_was);
	close_screen();
	new_screen(1024, 768, 8);
	check("none at 8 bits", draw_still() && !fb && open_now == 0 && flushed == 1);

	/* Our console. */
	tty0 = TTY0_FD;
	check("a console of our own", !take_console() && tty == OUR_FD && front == 8);
	check("...in graphics mode before it comes to the front: what's on the screen stays", as_it_came == 1);

	/* Open Firmware's 8 bits, and the driver's screen later, or never. */
	char dir[] = "/var/tmp/g4-splash-XXXXXX";
	if (!mkdtemp(dir) || chdir(dir) || mkdir("test-rc", 0755) || mkdir("test-rc/started", 0755) || mkdir("test-rc/starting", 0755))
		return 2;
	planned = 10;
	tty0 = TTY0_FD;
	front = 1;
	double began = clock_now;
	int before = asked;
	driver_at = began + 7;
	check("8 bits, and the driver seven seconds later", !wait_for_screen() && fb && W == 1280 && H == 854);
	check("...no later than that", clock_now - began < 7.5);
	check("...and it isn't asked for: the kernel has put it there, with a text console in front", asked == before && keep_screen() == 1);
	close_screen();
	new_screen(1024, 768, 8);
	began = clock_now;
	front_at = began + 20;
	check("8 bits, and X comes: nothing is drawn", wait_for_screen() && !fb && clock_now - began < 20.5);
	front = 1;
	began = clock_now;
	check("8 bits for good: not waited for past five quiet minutes", wait_for_screen() && !fb && clock_now - began < 302);
	int f = creat("test-rc/up", 0644);      /* (the mark is a link to the service's script) */
	if (f < 0 || symlink("../up", "test-rc/started/display-manager"))
		return 2;
	began = clock_now;
	check("8 bits, and everything has started", wait_for_screen() && clock_now - began < 1);
	stop = 1;
	check("told to stop", wait_for_screen() != NULL);
	stop = 0;

	/* The hand-over. */
	tty = OUR_FD;
	tty0 = TTY0_FD;
	new_screen(1024, 768, 32);
	keep_screen();
	draw_afresh(0.8);
	wanted = 7;
	x_takes_after = 3;
	double t = clock_now;
	hand_over();
	check("X's console is in graphics mode before X is let to it", when_released == 1);
	check("X takes it: we're gone at once", x_process && clock_now - t < 0.1);
	check("...and it's left as X has it", x_graphics);
	p = picture(&spilt);
	check("the picture is whole", p == from_the_start(1024, 768, 32, 1 + 8.0 / LW, 256));

	front = 8; x_graphics = x_process = 0;
	hand_over();
	check("X never takes it: text after 30 s", !x_graphics && clock_now - t > 29 && clock_now - t < 32);

	front = 8; wanted = 1; t = clock_now;
	hand_over();
	check("someone at the keyboard, to another console: X's is text again, at once", front == 1 && !x_graphics && clock_now - t < 0.1);

	front = 8; wanted = 7; stop = 1; t = clock_now;
	hand_over();
	check("told to stop while waiting for X: text", !x_graphics && clock_now - t < 0.1);
	close_screen();
	unlink("test-rc/started/display-manager");
	unlink("test-rc/up");
	rmdir("test-rc/started");
	rmdir("test-rc/starting");
	rmdir("test-rc");
	if (chdir("/") || rmdir(dir))
		return 2;
	printf("%s\n", failed ? "FAILED" : "all as it should be");
	return failed != 0;
}
