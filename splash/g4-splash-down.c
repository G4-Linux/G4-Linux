/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * g4-splash-down: the boot screen backwards, as the Mac shuts down or restarts.
 *
 * The G4 stands full of colour, and the colour ebbs from right to left; the grey G4 left is
 * what the next start begins with. It moves by the clock and nothing waits for it: a quick
 * shutdown just cuts it short, and if it can't draw at once it ends.
 *
 * What people need to see wins over the picture. A warning or an error on a text console
 * (OpenRC's, yellow or red) gives the screen back to that text, as does Esc. After ten
 * seconds one quiet line says that it's still at work, and after a minute anything written
 * since then is shown (OpenRC is told to be quiet: often there's nothing).
 *
 * g4-splash-down.initd starts it, once the desktop has gone. It outlives the other programs
 * and its own disk, so it holds all of itself in memory first. When the disks are closed,
 * g4-splash-end.initd sends SIGQUIT: a line under the picture says what to do if the power
 * doesn't go off (nothing can draw once the kernel has begun that), and it ends, the picture
 * still there. Any other end gives the screen back to the text.
 *
 *   g4-splash-down               as the Mac shuts down
 *   g4-splash-down --restart     as it restarts
 */
static int line;                /* which of down.h's lines (the Makefile has them) */
enum { SLOW_LINE, STAYS_ON_LINE, NO_RESTART_LINE, LINES };
#define SPLASH_TEST             /* (g4-splash's drawing and console, without its main) */
#define WORDS_FILE "down.h"     /* (mkwords.c) */
#include "g4-splash.c"

#ifndef SLOW
#define SLOW 10                 /* seconds: the line */
#define TOO_SLOW 60             /* the text */
#endif
#define EBB 3.2                 /* how long the colour takes to go */

/* ---- The text consoles ---- */

#define CONSOLES 12
static struct { int fd; uint32_t whole; } con[CONSOLES + 1];
static uint32_t known[1024];    /* the warnings that were there before */
static int nknown, latest;      /* latest: the console written to last, 0 for none */

static uint32_t hash(uint32_t h, unsigned v) { return (h ^ v) * 16777619u; }

/* Is this row a warning or an error: OpenRC's star in yellow or red, or a red "!!"? */
static int is_warning(const uint16_t *row, int cols)
{
	for (int x = 0; x < cols; x++) {
		int c = row[x] & 255, ink = row[x] >> 8 & 7;
		if (c == '*' && x < 4 && (ink == 4 || ink == 6))
			return 1;
		if (c == '!' && ink == 4 && x + 1 < cols && (row[x + 1] & 255) == '!')
			return 1;
	}
	return 0;
}

/* Look at them all; the number of a console with a warning that wasn't there before, or 0. */
static int look(int first)
{
	static uint16_t cell[2 + 256 * 128];
	int found = 0;
	for (int n = 1; n <= CONSOLES; n++) {
		if (con[n].fd < 0 || n == vt)
			continue;
		ssize_t got = pread(con[n].fd, cell, sizeof cell, 0);
		const unsigned char *head = (const unsigned char *)cell;
		int rows = head[0], cols = head[1];
		if (got < 4 || !rows || !cols || got < 4 + (ssize_t)rows * cols * 2)
			continue;
		uint32_t whole = 2166136261u;
		for (int y = 0; y < rows; y++) {
			const uint16_t *row = cell + 2 + y * cols;
			uint32_t h = 2166136261u;
			for (int x = 0; x < cols; x++)
				h = hash(h, row[x]);
			whole = hash(whole, h);
			if (!is_warning(row, cols))
				continue;
			int old = 0;
			for (int i = 0; i < nknown && !old; i++)
				old = known[i] == h;
			if (old)
				continue;
			if (nknown < (int)(sizeof known / sizeof known[0]))
				known[nknown++] = h;
			if (!first)
				found = n;
		}
		if (!first && whole != con[n].whole)
			latest = n;
		con[n].whole = whole;
	}
	return found;
}

/* ---- To the end ---- */

/* Every page of it, its libraries and its stack in memory, now and from now on: from here the
 * disk may close, or the disc come out. 0 if it can't be sure of that. */
static int stay_in_memory(void)
{
	volatile char stack[65536];
	for (size_t i = 0; i < sizeof stack; i += 1024)
		stack[i] = 0;
	return mlockall(MCL_CURRENT | MCL_FUTURE) == 0;
}

static volatile sig_atomic_t closed;    /* the disks */
static void on_closed(int sig) { (void)sig; closed = 1; }

/* ---- The picture ---- */

static unsigned char *lines[LINES];     /* the lines, in this screen's size: all as wide as the longest */

static void make_lines(void)
{
	for (line = 0; line < LINES; line++) {
		make_words();
		lines[line] = text;
		text = NULL;
	}
	line = 0;
	text = lines[line];
}

/* That line, and no other. */
static void say(int which)
{
	for (int y = TY; y < TY + TH; y++) {
		int r, g, b;
		background(y, &r, &g, &b);
		for (int x = TX; x < TX + TW; x++)
			put(x, y, r, g, b);
	}
	text = lines[which];
	draw_words(256);        /* (and shows it: as large as what was cleared) */
}

/* The thin line at the foot, which goes with the colour: with LEFT of it left, where WAS of it was. Its end
 * is 24 pixels long, and only what lies between the old end and the new one is drawn: with whole rows, the
 * rectangle the kernel brings to the display (see show()) was as wide as the screen at every step. */
static void draw_foot(double was, double left)
{
	int x0 = left >= 1 ? W : (int)(left * W) - 13, x1 = was >= 1 ? W : (int)(was * W) + 14;
	if (x0 < 0) x0 = 0;
	if (x1 > W) x1 = W;
	for (int y = H - 4; y < H; y++) {
		int r, g, b;
		background(y, &r, &g, &b);
		for (int x = x0; x < x1; x++) {
			unsigned char c[3];
			double k = left >= 1 ? 1 : left <= 0 ? 0 : clampd((left * W - x) / 24 + 0.5, 0, 1);
			colour_at((double)x / W, c);
			put(x, y, (int)(r + (c[0] - r) * k), (int)(g + (c[1] - g) * k), (int)(b + (c[2] - b) * k));
		}
	}
	show(x0, H - 4, x1, H);
}

#ifndef DOWN_TEST
int main(int argc, char **argv)
{
	int restart = argc > 1 && !strcmp(argv[1], "--restart");
	signal(SIGTERM, on_signal);
	signal(SIGQUIT, on_closed);
	signal(SIGHUP, SIG_IGN);
	signal(SIGINT, SIG_IGN);
	/* (Safe graphics is often 8 bits: the text stays, as at start-up.) */
	if (open_screen())
		return 1;
	choose_colours(BOOT_COLOUR);
	rasterise();
	make_lines();
	for (int n = 1; n <= CONSOLES; n++) {
		char path[32];
		snprintf(path, sizeof path, "/dev/vcsa%d", n);
		con[n].fd = open(path, O_RDONLY | O_CLOEXEC);
	}
	if (!stay_in_memory() || take_console() < 0)
		return 1;
	look(1);
	int ours = active_vt() == vt, text_at = 0;
	if (ours) {
		draw_all();
		draw_columns(0, LW, LW + 8);
	}

	double start = now(), shown = LW + 8, foot = 1;
	for (int step = 0; ours && !text_at && !stop && !closed; step++) {
		double t = now() - start, k = clampd((t - 0.4) / EBB, 0, 1);
		double edge = (LW + 16) * (1 - k * k * (3 - 2 * k)) - 8;
		int moved = 0;
		if (edge < shown) {
			draw_columns((int)edge - 8, (int)shown + 9, edge);
			shown = edge;
			/* (The foot in the display's next frame, or the rectangle would reach from the G4 down to it.) */
			usleep(20000);
			double left = k >= 1 ? 0 : clampd(edge / LW, 0, 1);
			draw_foot(foot, left);
			foot = left;
			moved = 1;
		}
		if (t > SLOW && words_at < 256) {
			words_at = words_at + 13 > 256 ? 256 : words_at + 13;
			draw_words(words_at);
		}
		if (step % 6 == 0)
			text_at = look(0);
		if (!text_at && t > TOO_SLOW)
			text_at = latest;       /* (none: the picture and its line stay) */
		keep_console();
		char c;
		while (read(tty, &c, 1) == 1)
			if (c == 27)
				text_at = latest ? latest : 1;
		if (release_asked || active_vt() != vt) {
			ioctl(tty, VT_RELDISP, 1);      /* (someone wants the screen) */
			ours = 0;
		}
		if (!closed)
			usleep(moved ? 20000 : 40000);
	}
	if (ours && closed && !(text_at = look(0))) {
		/* The last of it: the kernel leaves it on the screen as we go, in graphics mode as the console is. */
		draw_columns(0, LW, -8);
		draw_foot(1, 0);
		say(restart ? NO_RESTART_LINE : STAYS_ON_LINE);
		return 0;
	}
	release_console(0);
	if (ours)
		ioctl(tty0, VT_ACTIVATE, text_at ? text_at : latest ? latest : 1);
	return 0;
}
#endif
