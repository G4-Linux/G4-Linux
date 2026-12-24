/* SPDX-License-Identifier: GPL-2.0-or-later */
/* glyphs MODE FONT...: hints and draws every glyph of each font and prints one sum per font, to compare two builds of FreeType.
 * MODE: "sizes FLAGS FROM TO"  all sizes from FROM to TO, in the order of the glyphs
 *       "orders FLAGS SIZE N"  one size, with N orders: from the first, from the last, mixed, and those that have a character first, as programs do; each with the face opened anew; also the table of styles
 *       "map"                  the table of styles by itself, asked for before any glyph */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_OUTLINE_H
#include FT_MODULE_H
#include FT_MULTIPLE_MASTERS_H
typedef struct { FT_Face face; FT_UInt n; FT_UShort *styles; } Globals;	/* (the beginning of AF_FaceGlobalsRec) */
typedef struct { FT_Face face; FT_UShort *map; } Map;
static uint32_t add(uint32_t h, const void *p, size_t n) { const uint8_t *b = p; while (n--) h = (h ^ *b++) * 16777619u; return h; }
static uint32_t glyph(FT_Face f, FT_UInt g, int flags)
{
	uint32_t h = 2166136261u; int e = FT_Load_Glyph(f, g, flags); h = add(h, &e, sizeof e); if (e) return h; FT_GlyphSlot s = f->glyph; h = add(h, &s->metrics, sizeof s->metrics); h = add(h, &s->advance, sizeof s->advance); long d[2] = { s->lsb_delta, s->rsb_delta }; h = add(h, d, sizeof d);
	if (s->format == FT_GLYPH_FORMAT_OUTLINE) h = add(h, s->outline.points, s->outline.n_points * sizeof *s->outline.points);
	if (s->format != FT_GLYPH_FORMAT_BITMAP) e = FT_Render_Glyph(s, FT_LOAD_TARGET_MODE(flags)); int m[5] = { e, s->bitmap_left, s->bitmap_top, s->bitmap.width, s->bitmap.rows }; h = add(h, m, sizeof m); for (unsigned y = 0; !e && y < s->bitmap.rows; y++) h = add(h, s->bitmap.buffer + (long)y * s->bitmap.pitch, abs(s->bitmap.pitch)); return h;
}
int main(int c, char **v)
{
	FT_Library l; if (FT_Init_FreeType(&l)) return 1; int a = 2, flags = 0, from = 0, to = 0, mode = v[1][0]; if (mode != 'm') { flags = strtol(v[2], 0, 0); from = atoi(v[3]); to = atoi(v[4]); a = 5; }
	for (; a < c; a++) for (int idx = 0, faces = 1; idx < faces; idx++) {
		FT_Face f; if (FT_New_Face(l, v[a], idx, &f)) { printf("%s not opened\n", v[a]); continue; } faces = f->num_faces; int inst = f->style_flags >> 16; const char *b = strrchr(v[a], '/'); b = b ? b + 1 : v[a]; if (!FT_IS_SCALABLE(f)) { FT_Done_Face(f); continue; }
		for (int in = 0; in <= (inst ? 1 : 0); in++) {
			int face = idx | (in ? inst << 16 : 0); uint32_t h = 2166136261u, st = 0; long n = f->num_glyphs;
			if (mode == 'm') { FT_Face g; FT_New_Face(l, v[a], face, &g); Map m = { g, 0 }; int e = FT_Property_Get(l, "autofitter", "glyph-to-script-map", &m); if (!e) h = add(h, m.map, n * 2); printf("%s %d map %d %08x\n", b, face, e, h); FT_Done_Face(g); }
			else if (mode == 's') { FT_Face g; FT_New_Face(l, v[a], face, &g); for (int s = from; s <= to; s++) { FT_Set_Pixel_Sizes(g, 0, s); for (long i = 0; i < n; i++) { uint32_t x = glyph(g, i, flags); h = add(h, &x, 4); } } printf("%s %d %ld glyphs %08x\n", b, face, n, h); FT_Done_Face(g); }
			else for (int o = 0; o < to; o++) { FT_Face g; FT_New_Face(l, v[a], face, &g); FT_Set_Pixel_Sizes(g, 0, from); uint32_t *x = calloc(n, 4), *p = malloc(n * 4), r = 7 + o; for (long i = 0; i < n; i++) p[i] = o == 1 ? n - 1 - i : i; if (o == 3) { long k = 0; FT_UInt q; char *had = calloc(n, 1); for (FT_ULong ch = FT_Get_First_Char(g, &q); q; ch = FT_Get_Next_Char(g, ch, &q)) if (q < n && !had[q]) { had[q] = 1; p[k++] = q; } for (long i = 0; i < n; i++) if (!had[i]) p[k++] = i; free(had); }
				else if (o > 1) for (long i = n - 1; i > 0; i--) { r = r * 1103515245 + 12345; long j = (r >> 8) % (i + 1); uint32_t t = p[i]; p[i] = p[j]; p[j] = t; }
				for (long i = 0; i < n; i++) x[p[i]] = glyph(g, p[i], flags); h = add(2166136261u, x, n * 4); Globals *gl = g->autohint.data; st = gl ? add(2166136261u, gl->styles, n * 2) : 0; printf("%s %d order %d %08x styles %08x\n", b, face, o, h, st); free(x); free(p); FT_Done_Face(g); }
			fflush(stdout);
		}
		FT_Done_Face(f);
	}
	return 0;
}
