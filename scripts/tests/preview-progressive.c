/* SPDX-License-Identifier: GPL-2.0-or-later */
/* For preview-progressive.sh: makes JPEGs of many kinds, and compares the preview that Files makes with apps/files/g4preview.h with the one gdk-pixbuf makes of the whole file.
 *   make DIR PHOTO...      the files, listed on standard output
 *   compare FILE SIZE      "FILE SIZE early|whole: values that differ, the largest difference, the mean"; ends with 1 if a file is taken early that shouldn't be, or a size or turn is wrong
 *   photos FILE TURN SIZE  the same with Photos' picture_load, the photo turned as TURN says
 *   cuts FILE DIR          the file cut off after each scan, and in the middle of each
 *   reads FILE             how often the whole file is read for its preview, and how long both ways take
 *   damage FILE N SEED     N copies with a few bytes changed: both ways must come back, and say the same about whether there is a picture */
#include "g4preview.h"
#include "files-progressive.h"
#include <gio/gio.h>
#include <math.h>
/* Photos' picture_load, as it is, and as if g4preview.h never had an answer and with libjpeg's own way of reading */
#define picture_load photos_now
#include "photos-load.h"
#undef picture_load
#define picture_load photos_whole
#define jerr jerr2
#define is_jpeg is_jpeg2
#define jpeg_fail jpeg_fail2
#define jpeg_quiet jpeg_quiet2
#define jpeg_load jpeg_load2
#define upright upright2
#define jfile jfile2
#define jfile_nothing jfile_nothing2
#define jfile_more jfile_more2
#define jfile_skip jfile_skip2
#define jfile_src __attribute__((unused)) jfile_src2
#define g4_preview_progressive(...) NULL
#include "photos-load-before.h"
#undef g4_preview_progressive
#undef upright
#define upright upright_files
#include <stdlib.h>
#include <unistd.h>

static GdkPixbuf *upright(GdkPixbuf *pb) { if (!pb) return NULL; GdkPixbuf *o = gdk_pixbuf_apply_embedded_orientation(pb); g_object_unref(pb); return o; }

/* ---- Making them ---- */

typedef struct { const char *name; int comps, h, v, script, restart, exif, w, ht; } Kind;
enum { ORDINARY, STANDARD, APART, WHOLE_DC, THREE_BITS, LATE_COLOUR, SEVERAL_BASELINE, MANY };

/* APP1: Exif with the turn as cameras write it; form 1 "II", 2 "MM", 3 cut short, 4 a count too large, 5 a directory outside, 6 as a long */
static void exif(struct jpeg_compress_struct *c, int form, int turn)
{
	guint8 b[64] = "Exif\0\0II*\0\10\0\0\0\1\0\x12\1\3\0\1\0\0\0"; guint n = 6 + 8 + 2 + 12 + 4; b[24] = (guint8)turn;
	if (form == 2) { guint8 m[] = {'M', 'M', 0, '*', 0, 0, 0, 8, 0, 1, 1, 0x12, 0, 3, 0, 0, 0, 1, 0, (guint8)turn, 0, 0}; memcpy(b + 6, m, sizeof m); }
	if (form == 3) n = 26; if (form == 4) b[14] = 200; if (form == 5) { b[10] = 0xF0; b[13] = 0xFF; } if (form == 6) { b[18] = 9; }
	jpeg_write_marker(c, JPEG_APP0 + 1, b, n);
}

static void write_jpeg(GdkPixbuf *src, const char *path, const Kind *k)
{
	GdkPixbuf *p = gdk_pixbuf_scale_simple(src, k->w, k->ht, GDK_INTERP_BILINEAR); struct jpeg_compress_struct c; struct jpeg_error_mgr e; FILE *f = fopen(path, "wb"); static jpeg_scan_info s[400]; int n = 0;
	c.err = jpeg_std_error(&e); jpeg_create_compress(&c); jpeg_stdio_dest(&c, f); c.image_width = k->w; c.image_height = k->ht; c.input_components = k->comps; c.in_color_space = k->comps == 1 ? JCS_GRAYSCALE : k->comps == 4 ? JCS_CMYK : JCS_RGB;
	jpeg_set_defaults(&c); jpeg_set_quality(&c, k->script == STANDARD && k->restart ? 60 : 88, TRUE); if (k->comps == 3) { c.comp_info[0].h_samp_factor = k->h; c.comp_info[0].v_samp_factor = k->v; } c.restart_interval = k->restart;
#define SCAN(ncomp, first, ss, se, ah, al) do { jpeg_scan_info *q = &s[n++]; q->comps_in_scan = ncomp; for (int o = 0; o < (ncomp); o++) q->component_index[o] = (first) + o; q->Ss = ss; q->Se = se; q->Ah = ah; q->Al = al; } while (0)
	int nc = c.num_components;
	switch (k->script) {
	case STANDARD: jpeg_simple_progression(&c); break;
	case APART: for (int z = 0; z < nc; z++) SCAN(1, z, 0, 0, 0, 1); for (int z = 0; z < nc; z++) SCAN(1, z, 1, 63, 0, 0); for (int z = 0; z < nc; z++) SCAN(1, z, 0, 0, 1, 0); break;
	case WHOLE_DC: SCAN(nc, 0, 0, 0, 0, 0); for (int z = 0; z < nc; z++) { SCAN(1, z, 1, 8, 0, 2); SCAN(1, z, 9, 63, 0, 2); SCAN(1, z, 1, 63, 2, 1); SCAN(1, z, 1, 63, 1, 0); } break;
	case THREE_BITS: SCAN(nc, 0, 0, 0, 0, 3); for (int z = 0; z < nc; z++) SCAN(1, z, 1, 63, 0, 0); SCAN(nc, 0, 0, 0, 3, 2); SCAN(nc, 0, 0, 0, 2, 1); SCAN(nc, 0, 0, 0, 1, 0); break;
	case LATE_COLOUR: SCAN(1, 0, 0, 0, 0, 0); SCAN(1, 0, 1, 63, 0, 0); for (int z = 1; z < nc; z++) { SCAN(1, z, 0, 0, 0, 0); SCAN(1, z, 1, 63, 0, 0); } break;
	case MANY: SCAN(1, 0, 0, 0, 0, 0); for (int al = 4; al >= 0; al--) for (int z = 1; z < 64; z++) SCAN(1, 0, z, z, al == 4 ? 0 : al + 1, al); for (int z = 1; z < nc; z++) SCAN(1, z, 0, 63 * 0, 0, 0); for (int z = 1; z < nc; z++) SCAN(1, z, 1, 63, 0, 0); break;
	case SEVERAL_BASELINE: for (int z = 0; z < nc; z++) SCAN(1, z, 0, 63, 0, 0); break; }
	if (n) { c.scan_info = s; c.num_scans = n; }
	jpeg_start_compress(&c, TRUE); if (k->exif) exif(&c, k->exif % 10, k->exif / 10); guint8 *row = g_malloc(k->w * 4); const guint8 *d = gdk_pixbuf_get_pixels(p); int st = gdk_pixbuf_get_rowstride(p), pc = gdk_pixbuf_get_n_channels(p);
	for (int y = 0; y < k->ht; y++) { for (int x = 0; x < k->w; x++) { const guint8 *q = d + (gsize)y * st + x * pc; if (k->comps == 1) row[x] = (q[0] * 77 + q[1] * 150 + q[2] * 29) >> 8; else if (k->comps == 3) memcpy(row + 3 * x, q, 3); else { for (int z = 0; z < 3; z++) row[4 * x + z] = q[z]; row[4 * x + 3] = 230; } } JSAMPROW r = row; jpeg_write_scanlines(&c, &r, 1); }
	jpeg_finish_compress(&c); jpeg_destroy_compress(&c); fclose(f); g_free(row); g_object_unref(p);
}

static int make(const char *dir, int n, char **photos)
{
	static const Kind kinds[] = { {"ordinary", 3, 2, 2, ORDINARY, 0, 0, 2400, 1800}, {"444", 3, 1, 1, STANDARD, 0, 0, 2400, 1800}, {"422", 3, 2, 1, STANDARD, 0, 0, 2400, 1800}, {"420", 3, 2, 2, STANDARD, 0, 0, 2400, 1800}, {"440", 3, 1, 2, STANDARD, 0, 0, 2400, 1800}, {"411", 3, 4, 1, STANDARD, 0, 0, 2400, 1800},
		{"grey", 1, 1, 1, STANDARD, 0, 0, 2400, 1800}, {"cmyk", 4, 1, 1, STANDARD, 0, 0, 2400, 1800}, {"restart-60", 3, 2, 2, STANDARD, 7, 0, 2400, 1800}, {"apart", 3, 2, 2, APART, 0, 0, 2400, 1800}, {"whole-dc", 3, 2, 2, WHOLE_DC, 0, 0, 2400, 1800}, {"three-bits", 3, 2, 2, THREE_BITS, 0, 0, 2400, 1800},
		{"late-colour", 3, 2, 2, LATE_COLOUR, 0, 0, 2400, 1800}, {"several-baseline", 3, 2, 2, SEVERAL_BASELINE, 0, 0, 2400, 1800}, {"many", 3, 2, 2, MANY, 0, 0, 2048, 1536}, {"tiny", 3, 2, 2, STANDARD, 0, 0, 8, 8}, {"one", 3, 2, 2, STANDARD, 0, 0, 1, 1}, {"odd", 3, 2, 2, STANDARD, 0, 0, 2055, 1541}, {"just-fits", 3, 2, 2, STANDARD, 0, 0, 2048, 1536}, {"just-not", 3, 2, 2, STANDARD, 0, 0, 2047, 1535},
		{"wide", 3, 2, 2, STANDARD, 0, 0, 3000, 200}, {"flat", 3, 2, 2, STANDARD, 0, 0, 3000, 5}, {"tall", 3, 2, 2, STANDARD, 0, 0, 200, 3000}, {"exif-cut", 3, 2, 2, STANDARD, 0, 63, 2400, 1800}, {"exif-count", 3, 2, 2, STANDARD, 0, 64, 2400, 1800}, {"exif-outside", 3, 2, 2, STANDARD, 0, 65, 2400, 1800}, {"exif-long", 3, 2, 2, STANDARD, 0, 66, 2400, 1800} };
	for (int i = 0; i < n; i++) { GError *e = NULL; GdkPixbuf *src = gdk_pixbuf_new_from_file(photos[i], &e); if (!src) { fprintf(stderr, "%s\n", e->message); return 2; }
		for (guint k = 0; k < G_N_ELEMENTS(kinds); k++) { g_autofree char *f = g_strdup_printf("%s/%d-%s.jpg", dir, i, kinds[k].name); write_jpeg(src, f, &kinds[k]); puts(f); }
		if (!i) for (int t = 1; t <= 8; t++) for (int form = 1; form <= 2; form++) { Kind k = {"turned", 3, 2, 2, STANDARD, 0, 10 * t + form, 2400, 1600}; g_autofree char *f = g_strdup_printf("%s/%d-turned-%d%s.jpg", dir, i, t, form == 1 ? "le" : "be"); write_jpeg(src, f, &k); puts(f); }
		g_object_unref(src); }
	return 0;
}

/* ---- Comparing ---- */

static GdkPixbuf *early(const char *f, int size) { int w = 0, h = 0; return gdk_pixbuf_get_file_info(f, &w, &h) && w > 0 && h > 0 ? upright(progressive(f, w, h, size)) : NULL; }
static GdkPixbuf *whole(const char *f, int size) { int w = 0, h = 0; if (!gdk_pixbuf_get_file_info(f, &w, &h)) return NULL; return upright(w > size || h > size ? gdk_pixbuf_new_from_file_at_scale(f, size, size, TRUE, NULL) : gdk_pixbuf_new_from_file(f, NULL)); }

static int compare(const char *f, int size, int turn)
{
	g_autoptr(GdkPixbuf) a = turn ? photos_whole(f, turn, size, size) : whole(f, size), b = turn ? photos_now(f, turn, size, size) : early(f, size); g_autofree char *n = g_path_get_basename(f);
	if (!b) { printf("%-26s %3d  as before%s\n", n, size, a ? "" : ", no picture"); return 0; }
	if (!a) { printf("%-26s %3d  EARLY, where there was none\n", n, size); return 1; }
	int W = gdk_pixbuf_get_width(a), H = gdk_pixbuf_get_height(a), most = 0; long bad = 0; double sum = 0;
	if (W != gdk_pixbuf_get_width(b) || H != gdk_pixbuf_get_height(b) || gdk_pixbuf_get_n_channels(a) != gdk_pixbuf_get_n_channels(b)) { printf("%-26s %3d  EARLY is %d x %d, not %d x %d\n", n, size, gdk_pixbuf_get_width(b), gdk_pixbuf_get_height(b), W, H); return 1; }
	for (int y = 0; y < H; y++) for (int x = 0; x < 3 * W; x++) { int d = abs(gdk_pixbuf_get_pixels(a)[(gsize)y * gdk_pixbuf_get_rowstride(a) + x] - gdk_pixbuf_get_pixels(b)[(gsize)y * gdk_pixbuf_get_rowstride(b) + x]); most = MAX(most, d); bad += d != 0; sum += d; }
	printf("%-26s %3d  early, %d x %d: %5.1f %% of the values differ, by %d at most, %.2f on average\n", n, size, W, H, 100. * bad / (3. * W * H), most, sum / (3. * W * H)); return 0;
}

/* bytes this program has read so far */
static double got(void) { char *io = NULL; double v = 0; if (g_file_get_contents("/proc/self/io", &io, NULL, NULL)) sscanf(io, "rchar: %lf", &v); g_free(io); return v; }

/* where the scans begin (0xFFDA) and the file ends */
static int marks(const guint8 *b, gsize n, gsize *at, int most) { int k = 0; gsize i = 2; while (i + 4 < n && k < most) { if (b[i] != 0xFF) { i++; continue; } guint8 m = b[i + 1]; if (m == 0 || m == 0xFF || (m >= 0xD0 && m <= 0xD8)) { i += m == 0xFF ? 1 : 2; continue; } if (m == 0xD9) break; if (m == 0xDA) at[k++] = i; i += 2 + (b[i + 2] << 8 | b[i + 3]); } return k; }

int main(int argc, char **argv)
{
	if (argc > 3 && !strcmp(argv[1], "make")) return make(argv[2], argc - 3, argv + 3);
	if (argc > 3 && !strcmp(argv[1], "compare")) return compare(argv[2], atoi(argv[3]), 0);
	if (argc > 4 && !strcmp(argv[1], "photos")) return compare(argv[2], atoi(argv[4]), atoi(argv[3]));
	if (argc > 2 && !strcmp(argv[1], "reads")) {
		char *b; gsize n; double r[2], t[2]; if (!g_file_get_contents(argv[2], &b, &n, NULL)) return 2; g_free(b);
		for (int k = 0; k < 2; k++) { double a = got(); gint64 at = g_get_monotonic_time(); GdkPixbuf *p = k ? early(argv[2], 256) : NULL; if (!p) p = whole(argv[2], 256); t[k] = (g_get_monotonic_time() - at) / 1e3; r[k] = (got() - a) / n; if (p) g_object_unref(p); }
		printf("read %.2f times (%.2f before), %.0f ms (%.0f before)\n", r[1], r[0], t[1], t[0]); return 0; }
	if (argc > 3 && (!strcmp(argv[1], "cuts") || !strcmp(argv[1], "damage"))) {
		char *b; gsize n, at[64]; if (!g_file_get_contents(argv[2], &b, &n, NULL)) return 2;
		if (argv[1][0] == 'c') { int k = marks((guint8 *)b, n, at, 63); at[k] = n; for (int i = 0; i < k; i++) for (int half = 0; half < 2; half++) { g_autofree char *f = g_strdup_printf("%s/cut-%02d%s.jpg", argv[3], i, half ? "-middle" : "-before"); g_file_set_contents(f, b, half ? (at[i] + at[i + 1]) / 2 : at[i], NULL); puts(f); } g_free(b); return 0; }
		srandom(argc > 4 ? atoi(argv[4]) : 1); int N = atoi(argv[3]), taken = 0, both = 0, onlyearly = 0, neither = 0, most = 0; double slow = 0; long sumd = 0; g_autofree char *f = g_strdup_printf("%s.damaged", argv[2]);
		for (int i = 0; i < N; i++) { char *c = g_memdup2(b, n); int k = 1 + random() % 4; gsize first = i % 3 ? 2 : 2, span = i % 3 == 0 ? MIN(n - 2, 900) : n - 2; while (k--) c[first + random() % span] = (char)random(); g_file_set_contents(f, c, i % 5 ? n : 2 + random() % (n - 2), NULL); g_free(c);
			gint64 t = g_get_monotonic_time(); GdkPixbuf *e = early(f, 256); slow = MAX(slow, (g_get_monotonic_time() - t) / 1e3); GdkPixbuf *w = whole(f, 256); taken += e != NULL; both += e && w; onlyearly += e && !w; neither += !e && !w; if (e && w && gdk_pixbuf_get_width(e) == gdk_pixbuf_get_width(w) && gdk_pixbuf_get_height(e) == gdk_pixbuf_get_height(w)) { int d = 0; for (int y = 0; y < gdk_pixbuf_get_height(e); y++) for (int x = 0; x < 3 * gdk_pixbuf_get_width(e); x++) d = MAX(d, abs(gdk_pixbuf_get_pixels(e)[(gsize)y * gdk_pixbuf_get_rowstride(e) + x] - gdk_pixbuf_get_pixels(w)[(gsize)y * gdk_pixbuf_get_rowstride(w) + x])); most = MAX(most, d); sumd += d > 16; } if (e) g_object_unref(e); if (w) g_object_unref(w); }
		unlink(f); printf("%d damaged copies: %d taken early, %d of them with no picture before; %d with no picture either way; %ld of the pairs more than 16 of 255 apart (%d at most); the slowest early one %.0f ms\n", N, taken, onlyearly, neither, sumd, most, slow); g_free(b); return 0; }
	return 2;
}
