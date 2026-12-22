/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Artwork. A show's comes as large as 3000 pixels a side: it's decoded once, as it arrives, in the thread that
 * asked for it, and kept at the sizes Podcasts shows (~/.cache/g4linux/podcasts/art/SIZE/); after that a
 * picture is a small file read with no scaling, and stays in memory while there are few enough.
 *
 * A picture is from a stranger: only a JPEG, PNG, GIF or WebP is looked at (by its first bytes, whatever the
 * server calls it), and one more than 6000 pixels a side, or 16 million in all, isn't decoded.
 *
 * Memory: 3000 pixels square is 27 MB or more decoded, a lot for a Mac with 256. A JPEG is made smaller as it's
 * decoded, and so is a PNG, a row at a time, here (the loader would hold all of it). The kinds that have to be
 * decoded whole (an interlaced PNG, GIF, WebP) may only be as large as fits in a thirty-second of the memory.
 * And a PNG's packed words are never unpacked: 8 MB of them can be 8 GB.
 */
#include <png.h>
#include <setjmp.h>
#include <unistd.h>
#include "podcasts.h"
#include "g4save.h"
#include "g4transport.h"

#define KEEP 90

static const int SIZES[] = {ART_GRID, ART_PAGE, ART_PANEL};

typedef struct {
	cairo_surface_t *s;
	guint used;
} Kept;

static GHashTable *kept;                 /* "size/key" */
static guint clock_;
guint art_changes;

char *art_key(gint64 show)
{
	return g_strdup_printf("%" G_GINT64_FORMAT, show);
}

static char *path_of(const char *key, int size)
{
	g_autofree char *sz = g_strdup_printf("%d", size), *f = g_strconcat(key, ".jpg", NULL);
	return g_build_filename(cache_dir(), "art", sz, f, NULL);
}

typedef struct {
	int w, h;                        /* no larger than this... */
	gboolean square;                 /* ...or no smaller, to be cut square */
	gboolean ok;
	double most;                     /* pixels */
} Fit;

static void on_size(GdkPixbufLoader *l, int w, int h, gpointer u)
{
	Fit *f = u;
	if (w < 1 || h < 1 || w > 6000 || h > 6000 || (double)w * h > f->most) {
		f->ok = FALSE;
		gdk_pixbuf_loader_set_size(l, 0, 0);     /* (only looked at: not decoded) */
		return;
	}
	double x = (double)f->w / w, y = (double)f->h / h, k = f->square ? MAX(x, y) : MIN(1, MIN(x, y));
	/* (one pixel wide and thousands high: scaled up to fill the square it would take hundreds of megabytes) */
	if (w * k * h * k > 4e6) {
		f->ok = FALSE;
		gdk_pixbuf_loader_set_size(l, 0, 0);
		return;
	}
	gdk_pixbuf_loader_set_size(l, MAX(1, (int)(w * k + 0.5)), MAX(1, (int)(h * k + 0.5)));
}

static const char *kind_of(const guchar *d, gsize n)
{
	if (n > 12 && d[0] == 0xff && d[1] == 0xd8)
		return "jpeg";
	if (n > 12 && !memcmp(d, "\x89PNG\r\n\x1a\n", 8))
		return "png";
	if (n > 12 && (!memcmp(d, "GIF87a", 6) || !memcmp(d, "GIF89a", 6)))
		return "gif";
	if (n > 12 && !memcmp(d, "RIFF", 4) && !memcmp(d + 8, "WEBP", 4))
		return "webp";
	return NULL;
}

/* ---- A PNG, a row at a time ---- */

typedef struct {
	const guchar *d;
	gsize n;
} Bytes;

static void png_take(png_structp p, png_bytep out, png_size_t n)
{
	Bytes *b = png_get_io_ptr(p);
	if (n > b->n)
		png_error(p, "cut short");
	memcpy(out, b->d, n);
	b->d += n;
	b->n -= n;
}

static void png_quiet(png_structp p, png_const_charp s) { (void)p; (void)s; }
static void png_fail(png_structp p, png_const_charp s) { (void)s; png_longjmp(p, 1); }

/* NULL: not one for this (interlaced, not larger than what's wanted, or broken). Each pixel wanted is the mean of those
 * it stands for. A thin one, or one too large, says so in *no. */
static GdkPixbuf *png_small(const guchar *d, gsize n, const Fit *want, gboolean *no)
{
	Bytes b = {d, n};
	/* (volatile: they're looked at after a longjmp) */
	guchar *volatile row = NULL;
	guint32 *volatile sum = NULL;
	GdkPixbuf *volatile out = NULL;
	volatile gboolean done = FALSE;
	png_infop info = NULL;
	png_structp p = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, png_fail, png_quiet);
	if (!p)
		return NULL;
	info = png_create_info_struct(p);
	if (!info || setjmp(png_jmpbuf(p)))
		goto end;
	png_set_read_fn(p, &b, png_take);
	png_set_user_limits(p, 6000, 6000);
	png_read_info(p, info);
	guint w = png_get_image_width(p, info), h = png_get_image_height(p, info);
	Fit f = *want;
	double x = (double)f.w / w, y = (double)f.h / h, k = f.square ? MAX(x, y) : MIN(1, MIN(x, y));
	if ((double)w * h > 16e6 || w * k * h * k > 4e6) {
		*no = TRUE;
		goto end;
	}
	if (k >= 1 || png_get_interlace_type(p, info) != PNG_INTERLACE_NONE)
		goto end;
	guint W = MAX(1, (guint)(w * k + 0.5)), H = MAX(1, (guint)(h * k + 0.5));
	png_set_expand(p);
	png_set_scale_16(p);
	png_set_gray_to_rgb(p);
	png_set_add_alpha(p, 255, PNG_FILLER_AFTER);
	png_read_update_info(p, info);
	if (png_get_rowbytes(p, info) != (gsize)w * 4)
		goto end;
	row = g_malloc((gsize)w * 4);
	sum = g_new0(guint32, (gsize)W * 5);     /* red, green, blue (each by its alpha), alpha, how many */
	out = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, (int)W, (int)H);
	if (!out)
		goto end;
	guchar *pix = gdk_pixbuf_get_pixels(out);
	int stride = gdk_pixbuf_get_rowstride(out);
	for (guint r = 0, at = 0; r < h; r++) {
		png_read_row(p, row, NULL);
		const guchar *a = row;
		guint32 *s = sum;
		for (guint c = 0, e = 0; c < w; c++, a += 4) {
			s[0] += a[0] * a[3] / 255;
			s[1] += a[1] * a[3] / 255;
			s[2] += a[2] * a[3] / 255;
			s[3] += a[3];
			s[4]++;
			for (e += W; e >= w; e -= w)
				s += 5;
		}
		if ((guint64)(r + 1) * H / h == at)
			continue;
		guchar *o = pix + (gsize)at * stride;
		for (guint c = 0; c < W; c++, o += 4) {
			const guint32 *t = sum + c * 5;
			guint m = MAX(1, t[4]), A = t[3] / m;
			for (int i = 0; i < 3; i++)
				o[i] = A ? MIN(255, (guint)((guint64)t[i] * 255 / MAX(1, t[3]))) : 0;
			o[3] = A;
		}
		memset(sum, 0, (gsize)W * 5 * sizeof *sum);
		at++;
	}
	done = TRUE;
end:
	png_destroy_read_struct(&p, &info, NULL);
	g_free(row);
	g_free(sum);
	if (!done && out) {
		g_object_unref(out);
		out = NULL;
	}
	return out;
}

static GdkPixbuf *cut_square(GdkPixbuf *p, int w, int h);

/* A PNG without its words and its colour profile, which are no use here (NULL: it has none); *LEN is how long it is then */
static guchar *without_words(const guchar *d, gsize n, gsize *len)
{
	guchar *o = NULL;
	gsize to = 8, k;
	for (gsize at = 8; n - at >= 12; at += k) {
		guint32 size;
		memcpy(&size, d + at, 4);
		k = (gsize)MIN((guint64)GUINT32_FROM_BE(size) + 12, (guint64)(n - at));
		const guchar *name = d + at + 4;
		if (!memcmp(name, "zTXt", 4) || !memcmp(name, "iTXt", 4) || !memcmp(name, "tEXt", 4) || !memcmp(name, "iCCP", 4)) {
			if (!o) {
				o = g_malloc(n);
				memcpy(o, d, at);
			}
			continue;
		}
		if (o)
			memcpy(o + to, d + at, k);
		to += k;
	}
	*len = to;
	return o;
}

static GdkPixbuf *decode(const guchar *d, gsize n, int w, int h, gboolean square)
{
	const char *kind = kind_of(d, n);
	g_autofree guchar *plain = !g_strcmp0(kind, "png") ? without_words(d, n, &n) : NULL;
	if (plain)
		d = plain;
	double memory = (double)sysconf(_SC_PHYS_PAGES) * sysconf(_SC_PAGE_SIZE);
	Fit f = {w, h, square, TRUE, !g_strcmp0(kind, "jpeg") ? 16e6 : CLAMP(memory / 32 / 4, 1.5e6, 16e6)};
	if (!g_strcmp0(kind, "png")) {
		gboolean no = FALSE;
		GdkPixbuf *small = png_small(d, n, &f, &no);
		if (small || no)
			return small && square ? cut_square(small, w, h) : small;
	}
	GdkPixbufLoader *l = kind ? gdk_pixbuf_loader_new_with_type(kind, NULL) : NULL;
	if (!l)
		return NULL;
	g_signal_connect(l, "size-prepared", G_CALLBACK(on_size), &f);
	gboolean ok = TRUE;
	for (gsize at = 0; ok && f.ok && at < n; at += 65536)
		ok = gdk_pixbuf_loader_write(l, d + at, MIN(65536, n - at), NULL);
	ok = gdk_pixbuf_loader_close(l, NULL) && ok && f.ok;
	GdkPixbuf *p = ok ? gdk_pixbuf_loader_get_pixbuf(l) : NULL;
	if (p)
		g_object_ref(p);
	g_object_unref(l);
	return p && square ? cut_square(p, w, h) : p;
}

static GdkPixbuf *cut_square(GdkPixbuf *p, int w, int h)
{
	if (p) {
		int W = gdk_pixbuf_get_width(p), H = gdk_pixbuf_get_height(p), s = MIN(W, H);
		if (W != w || H != h) {
			GdkPixbuf *cut = gdk_pixbuf_new_subpixbuf(p, (W - s) / 2, (H - s) / 2, s, s);
			GdkPixbuf *q = s == w ? gdk_pixbuf_copy(cut) : gdk_pixbuf_scale_simple(cut, w, h, GDK_INTERP_BILINEAR);
			g_object_unref(cut);
			g_object_unref(p);
			p = q;
		}
	}
	return p;
}

/* A pixbuf as cairo's own words (0x00RRGGBB in the machine's order, so right on PowerPC and x86 alike), what's
 * see-through laid on white */
static cairo_surface_t *surface(GdkPixbuf *p)
{
	int w = gdk_pixbuf_get_width(p), h = gdk_pixbuf_get_height(p), n = gdk_pixbuf_get_n_channels(p);
	int rs = gdk_pixbuf_get_rowstride(p);
	const guchar *src = gdk_pixbuf_read_pixels(p);
	cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, w, h);
	if (cairo_surface_status(s) != CAIRO_STATUS_SUCCESS) {
		cairo_surface_destroy(s);
		return NULL;
	}
	cairo_surface_flush(s);
	guchar *dst = cairo_image_surface_get_data(s);
	int ds = cairo_image_surface_get_stride(s);
	for (int y = 0; y < h; y++) {
		const guchar *a = src + (gsize)y * rs;
		guint32 *o = (guint32 *)(void *)(dst + (gsize)y * ds);
		for (int x = 0; x < w; x++, a += n) {
			guint A = n == 4 ? a[3] : 255, r = a[0], g = a[1], b = a[2];
			if (A < 255) {
				r = (r * A + 255 * (255 - A)) / 255;
				g = (g * A + 255 * (255 - A)) / 255;
				b = (b * A + 255 * (255 - A)) / 255;
			}
			o[x] = r << 16 | g << 8 | b;
		}
	}
	cairo_surface_mark_dirty(s);
	return s;
}

cairo_surface_t *art_decode(const guchar *data, gsize len, int w, int h, gboolean square)
{
	g_autoptr(GdkPixbuf) p = decode(data, len, w, h, square);
	return p ? surface(p) : NULL;
}

gboolean art_store(const char *key, const char *data, gsize len)
{
	g_autoptr(GdkPixbuf) big = decode((const guchar *)data, len, ART_GRID, ART_GRID, TRUE);
	if (!big)
		return FALSE;
	gboolean ok = TRUE;
	for (guint i = 0; i < G_N_ELEMENTS(SIZES); i++) {
		int s = SIZES[i];
		g_autoptr(GdkPixbuf) p = s == ART_GRID ? g_object_ref(big) : gdk_pixbuf_scale_simple(big, s, s, GDK_INTERP_BILINEAR);
		if (p && gdk_pixbuf_get_has_alpha(p)) {
			GdkPixbuf *flat = gdk_pixbuf_composite_color_simple(p, s, s, GDK_INTERP_NEAREST, 255, 64, 0xffffff, 0xffffff);
			g_object_unref(p);
			p = flat;
		}
		g_autofree char *f = path_of(key, s), *dir = g_path_get_dirname(f), *jpeg = NULL;
		gsize n;
		g_mkdir_with_parents(dir, 0700);
		ok = p && gdk_pixbuf_save_to_buffer(p, &jpeg, &n, "jpeg", NULL, "quality", "90", NULL) &&
		     g4_save_data(f, jpeg, (gssize)n, NULL) && ok;
	}
	return ok;
}

static void kept_free(Kept *k)
{
	if (k->s)
		cairo_surface_destroy(k->s);
	g_free(k);
}

cairo_surface_t *art_get(const char *key, int size)
{
	if (!kept)
		kept = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)kept_free);
	char *id = g_strdup_printf("%d/%s", size, key);
	Kept *k = g_hash_table_lookup(kept, id);
	if (k) {
		g_free(id);
		k->used = ++clock_;
		return k->s;
	}
	if (g_hash_table_size(kept) >= KEEP) {   /* (the least lately used goes) */
		GHashTableIter it;
		gpointer a, b, old = NULL;
		guint oldest = G_MAXUINT;
		g_hash_table_iter_init(&it, kept);
		while (g_hash_table_iter_next(&it, &a, &b))
			if (((Kept *)b)->used < oldest)
				oldest = ((Kept *)b)->used, old = a;
		g_hash_table_remove(kept, old);
	}
	k = g_new0(Kept, 1);
	k->used = ++clock_;
	g_autofree char *f = path_of(key, size);
	g_autoptr(GdkPixbuf) p = gdk_pixbuf_new_from_file(f, NULL);
	k->s = p ? surface(p) : NULL;
	g_hash_table_insert(kept, id, k);
	return k->s;
}

void art_forget(const char *key)
{
	art_changes++;
	for (guint i = 0; kept && i < G_N_ELEMENTS(SIZES); i++) {
		g_autofree char *id = g_strdup_printf("%d/%s", SIZES[i], key);
		g_hash_table_remove(kept, id);
	}
}

void art_remove(const char *key)
{
	art_forget(key);
	for (guint i = 0; i < G_N_ELEMENTS(SIZES); i++) {
		g_autofree char *f = path_of(key, SIZES[i]);
		g_unlink(f);
	}
}

/* A show with no artwork: a plain square, a little darker than what's round it, with a microphone */
void art_placeholder(cairo_t *cr, GtkWidget *w, double x, double y, double size)
{
	GdkRGBA bg, ink;
	g4_colour(w, "g4_content", &bg, 0xffffff);
	g4_colour(w, "g4_text", &ink, 0x1d1d1f);
	cairo_set_source_rgb(cr, bg.red * 0.9 + ink.red * 0.1, bg.green * 0.9 + ink.green * 0.1, bg.blue * 0.9 + ink.blue * 0.1);
	cairo_rectangle(cr, x, y, size, size);
	cairo_fill(cr);
	g4_ink(cr, &ink, 0.28);
	g4_glyph_draw(cr, "mic", x + size / 2, y + size / 2, floor(size * 0.46));
}
