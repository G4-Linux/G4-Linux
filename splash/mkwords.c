/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * mkwords: the boot screen's words as a picture (words.h), made while the package is built so
 * that the boot itself needs no font library.
 *
 *   mkwords OS-RELEASE FONT [LAYOUT] > words.h
 *
 * The name and number are the release's own: VERSION ("27"), and what follows it in PRETTY_NAME
 * ("G4 Linux 27 Tasman"), of any length, in any letters the font has.
 *
 * LAYOUT: name (Tasman), number (Tasman 27, the number softer; the default), or
 * full (G4 Linux 27, and Tasman smaller under it). Or say, and one or more lines of words, softly:
 * they're drawn one at a time (the program's "line" says which), in the middle of the longest's width.
 */
#include <ft2build.h>
#include FT_FREETYPE_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FOR 1843                /* rows of the screen the picture fits as it is: 2.4 times 768 */
#define MAXW 6000
#define MAXH 400

static unsigned char pic[MAXH][MAXW];
static FT_Face face;

static void die(const char *why) { fprintf(stderr, "mkwords: %s\n", why); exit(1); }

static unsigned next_char(const char **p)
{
	const unsigned char *s = (const unsigned char *)*p;
	int n = *s < 0x80 ? 0 : *s >> 5 == 6 ? 1 : *s >> 4 == 14 ? 2 : 3;
	unsigned c = n ? *s & (0x3f >> n) : *s;
	for (s++; n-- && *s; s++)
		c = c << 6 | (*s & 0x3f);
	*p = (const char *)s;
	return c;
}

/* TEXT, PX high, its baseline at Y, from X on; where it ends. DRAW 0 only measures. */
static double set(const char *text, int px, double x, int y, int soft, int draw)
{
	unsigned before = 0;
	FT_Set_Pixel_Sizes(face, 0, px);
	while (*text) {
		unsigned g = FT_Get_Char_Index(face, next_char(&text));
		FT_Vector k = {0, 0};
		if (!g)
			die("the font lacks one of the name's letters");
		if (before)
			FT_Get_Kerning(face, before, g, FT_KERNING_UNFITTED, &k);
		x += k.x / 64.0;
		if (FT_Load_Glyph(face, g, FT_LOAD_NO_HINTING | (draw ? FT_LOAD_RENDER : 0)))
			die("can't draw a letter");
		FT_Bitmap *b = &face->glyph->bitmap;
		for (unsigned j = 0; draw && j < b->rows; j++)
			for (unsigned i = 0; i < b->width; i++) {
				int X = (int)(x + 0.5) + face->glyph->bitmap_left + (int)i, Y = y - face->glyph->bitmap_top + (int)j;
				int v = b->buffer[(int)j * b->pitch + (int)i] >> 1;
				if (v && X >= 0 && X < MAXW && Y >= 0 && Y < MAXH && v > pic[Y][X] >> 1)
					pic[Y][X] = (unsigned char)(v << 1 | soft);
			}
		x += face->glyph->linearHoriAdvance / 65536.0 + px * 0.012;
		before = g;
	}
	return x;
}

static void value(const char *file, const char *key, char *out, size_t n)
{
	FILE *f = fopen(file, "r");
	char line[512];
	size_t k = strlen(key);
	*out = 0;
	if (!f)
		die("can't read os-release");
	while (fgets(line, sizeof line, f))
		if (!strncmp(line, key, k) && line[k] == '=') {
			char *v = line + k + 1;
			v[strcspn(v, "\n")] = 0;
			if (*v == '"' && strlen(v) > 1) {
				v++;
				v[strlen(v) - 1] = 0;
			}
			snprintf(out, n, "%s", v);
		}
	fclose(f);
}

int main(int argc, char **argv)
{
	char number[64], pretty[256], full[128];
	const char *layout = argc > 3 ? argv[3] : "number";
	FT_Library lib;
	if (argc < 3)
		die("usage: mkwords OS-RELEASE FONT [name|number|full|say WORDS...] > words.h");
	int say = !strcmp(layout, "say") ? argc - 4 : 0;
	value(argv[1], "VERSION", number, sizeof number);
	value(argv[1], "PRETTY_NAME", pretty, sizeof pretty);
	char *at = *number ? strstr(pretty, number) : NULL;
	if (!at || !at[strlen(number)] || !at[strlen(number) + 1])
		die("PRETTY_NAME isn't \"G4 Linux VERSION NAME\"");
	const char *name = at + strlen(number) + 1;
	snprintf(full, sizeof full, "%.*s", (int)(at - pretty + strlen(number)), pretty);
	if (FT_Init_FreeType(&lib) || FT_New_Face(lib, argv[2], 0, &face))
		die("can't open the font");

	int w = 0, h;
	if (say > 0) {
		h = 104;
		if (say * h > MAXH)
			die("too many lines");
		for (int i = 0; i < say; i++) {
			double a = set(argv[4 + i], 58, 0, 0, 0, 0);
			w = a + 8 > w ? (int)a + 8 : w;
		}
		for (int i = 0; i < say && w <= MAXW; i++)
			set(argv[4 + i], 58, (w - set(argv[4 + i], 58, 0, 0, 0, 0)) / 2, i * h + 74, 1, 1);
	} else if (!strcmp(layout, "full")) {
		double a = set(full, 74, 0, 0, 0, 0), b = set(name, 54, 0, 0, 0, 0);
		w = (int)(a > b ? a : b) + 8;
		h = 190;
		if (w <= MAXW) {
			set(full, 74, (w - a) / 2, 70, 0, 1);
			set(name, 54, (w - b) / 2, 158, 1, 1);
		}
	} else {
		int with = !strcmp(layout, "number"), px = 76, space = 22;
		double a = set(name, px, 4, 0, 0, 0), b = with ? set(number, px, a + space, 0, 0, 0) : a;
		w = (int)b + 8;
		h = 104;
		if (w <= MAXW) {
			set(name, px, 4, 74, 0, 1);
			if (with)
				set(number, px, a + space, 74, 1, 1);
		}
	}
	if (w > MAXW)
		die("the name is too long");
	printf("/* Made by mkwords%s. */\n#define WORDS words%s\n#define WORDS_FOR %d\n#define WORDS_W %d\n#define WORDS_H %d\n",
	       say > 0 ? "" : " from os-release", say > 0 ? "[line]" : "", FOR, w, h);
	if (say > 0)
		printf("static const unsigned char words[%d][WORDS_H][WORDS_W] = {\n", say);
	else
		printf("static const unsigned char words[WORDS_H][WORDS_W] = ");
	for (int i = 0; i < (say > 0 ? say : 1); i++) {
		printf("{\n");
		for (int y = 0; y < h; y++) {
			printf("{");
			for (int x = 0; x < w; x++)
				printf("%d,", pic[i * h + y][x]);
			printf("},\n");
		}
		printf(say > 0 ? "},\n" : "};\n");
	}
	if (say > 0)
		printf("};\n");
	return 0;
}
