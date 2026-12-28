/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The shutdown screen's eye for messages, on made-up consoles, and the line for a slow
 * shutdown clear of the G4 at every size.   make test-down */
#define DOWN_TEST
#include "g4-splash-down.c"

#define ROWS 48
#define COLS 128
static uint16_t cell[2 + ROWS * COLS];
static int failed;

static void write_row(int y, const char *s, int ink)
{
	for (int x = 0; x < COLS; x++)
		cell[2 + y * COLS + x] = (uint16_t)((s && *s ? (unsigned char)*s : ' ') | (x < 4 || (s && *s == '!') ? ink : 7) << 8), s = s && *s ? s + 1 : s;
}

static void save(int n)
{
	((unsigned char *)cell)[0] = ROWS;
	((unsigned char *)cell)[1] = COLS;
	if (pwrite(con[n].fd, cell, sizeof cell, 0) != (ssize_t)sizeof cell)
		exit(2);
}

static void scroll(void)
{
	memmove(cell + 2, cell + 2 + COLS, (ROWS - 1) * COLS * 2);
	write_row(ROWS - 1, "", 7);
}

static uint32_t picture(void)
{
	uint32_t h = 2166136261u;
	for (size_t i = 0; i < (size_t)fix.line_length * H; i++)
		h = hash(h, fb[i]);
	return h;
}

static void save_picture(const char *name)
{
	FILE *f = fopen(name, "wb");
	fprintf(f, "P6\n%d %d\n255\n", W, H);
	for (int i = 0; i < W * H; i++) {
		uint32_t v = ((uint32_t *)fb)[i];
		unsigned char c[3] = {(unsigned char)(v >> 16), (unsigned char)(v >> 8), (unsigned char)v};
		fwrite(c, 1, 3, f);
	}
	fclose(f);
}

static void expect(const char *what, int got, int want)
{
	printf("%s: %s\n", got == want ? "ok" : "FAIL", what);
	failed += got != want;
}

int main(void)
{
	for (int n = 0; n <= CONSOLES; n++)
		con[n].fd = -1;
	for (int n = 1; n <= 7; n += 6) {
		FILE *f = tmpfile();
		if (!f)
			return 2;
		con[n].fd = fileno(f);
	}
	expect("consoles with nothing on them", look(1), 0);
	write_row(3, " * WARNING: from start-up", 6);
	save(1);
	expect("a warning that was there before", look(1), 0);
	expect("...still there", look(0), 0);
	scroll();
	write_row(9, " * Stopping cupsd ...", 2);
	save(1);
	expect("...scrolled, and an ordinary line", look(0), 0);
	expect("the console last written to", latest, 1);
	write_row(10, " * WARNING: netmount is waiting for a disk", 6);
	save(1);
	expect("OpenRC waits for something", look(0), 1);
	expect("...said once", look(0), 0);
	write_row(12, " * Remounting / read only failed", 4);
	save(7);
	expect("an error on another console", look(0), 7);
	write_row(20, " * Unmounting /home            [ !! ]", 2);
	for (int x = 0; x < COLS; x++)
		if ((cell[2 + 20 * COLS + x] & 255) == '!')
			cell[2 + 20 * COLS + x] = '!' | 4 << 8;
	save(7);
	expect("a step that failed", look(0), 7);
	if (ftruncate(con[7].fd, 100))
		return 2;
	expect("a console cut short", look(0), 0);

	static const int size[][2] = {{640, 480}, {800, 600}, {1024, 768}, {1152, 768}, {1280, 800}, {1280, 854}, {1440, 900}, {1680, 1050}, {1920, 1200}};
	for (unsigned i = 0; i < sizeof size / sizeof size[0]; i++) {
		char what[64];
		W = AW = size[i][0]; H = AH = size[i][1]; bpp = 32;
		var.red = (struct fb_bitfield){16, 8, 0};
		var.green = (struct fb_bitfield){8, 8, 0};
		var.blue = (struct fb_bitfield){0, 8, 0};
		fix.line_length = W * 4;
		fb = calloc((size_t)W * H, 4);
		rasterise();
		make_lines();
		snprintf(what, sizeof what, "the lines fit at %d by %d", W, H);
		expect(what, TX > 0 && TX + TW < W && TY > LY + LH && TY + TH < H - 4, 1);
		/* One line after another leaves what that one alone would. */
		draw_all();
		say(STAYS_ON_LINE);
		uint32_t alone = picture();
		draw_columns(0, LW, LW + 8);
		say(SLOW_LINE);
		uint32_t other = picture();
		say(NO_RESTART_LINE);
		say(STAYS_ON_LINE);
		draw_columns(0, LW, -8);
		expect("...one in place of another", picture() == alone && other != alone, 1);
		if (i == 2)
			save_picture("down-1024.ppm");
		/* The line at the foot, a step at a time: as if all of it were drawn at each. */
		int same = 1;
		double was = 1;
		draw_all();
		for (double left = 1; same && was > 0; left -= 0.0131) {
			if (left < 0) left = 0;
			draw_foot(was, left);
			uint32_t stepped = picture();
			draw_foot(1, left);
			same = picture() == stepped;
			was = left;
		}
		expect("...and the line at the foot goes as one", same, 1);
		for (int j = 0; j < LINES; j++)
			free(lines[j]);
		text = NULL;
		free(fb);
	}
	return failed != 0;
}
