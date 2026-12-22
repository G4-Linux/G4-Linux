/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A scanned page is the JPEG the scanner sent, kept as it is: a PDF holds JPEGs as they come,
 * so a page of 300 dots an inch costs a G4 neither the time nor the 25 MB of taking it apart. */
#include "scan.h"
#include "g4save.h"

#include <glib/gstdio.h>
#include <setjmp.h>
#include <jpeglib.h>

#define JPEG_MEMORY (64 << 20)          /* the most the JPEG library may take for a page, */
#define JPEG_PASSES 100                 /* and the most passes a page may come in: they have about ten, and thousands would take hours */

gboolean jpeg_look(const guint8 *d, gsize n, int *w, int *h, int *parts)
{
	if (n < 4 || d[0] != 0xff || d[1] != 0xd8)
		return FALSE;
	for (gsize i = 2; i + 4 <= n;) {
		if (d[i] != 0xff)
			return FALSE;
		guint8 m = d[i + 1];
		if (m == 0xff) {
			i++;
			continue;
		}
		gsize len = (gsize)d[i + 2] << 8 | d[i + 3];
		if (m == 0xda || len < 2)
			return FALSE;
		if (m >= 0xc0 && m <= 0xcf && m != 0xc4 && m != 0xc8 && m != 0xcc) {
			if (len < 8 || i + 10 > n)
				return FALSE;
			*h = d[i + 5] << 8 | d[i + 6];
			*w = d[i + 7] << 8 | d[i + 8];
			*parts = d[i + 9];
			return *w > 0 && *h > 0;
		}
		i += 2 + len;
	}
	return FALSE;
}

/* ---- The JPEG library, its errors caught ---- */

typedef struct {
	struct jpeg_error_mgr m;
	struct jpeg_progress_mgr p;
	jmp_buf out;
} Err;

static void on_error(j_common_ptr c) { longjmp(((Err *)c->err)->out, 1); }
static void on_message(j_common_ptr c, int level) { (void)c; (void)level; }
static void on_pass(j_common_ptr c)
{
	if (((j_decompress_ptr)c)->input_scan_number > JPEG_PASSES)
		on_error(c);
}

static void quiet(Err *e)
{
	jpeg_std_error(&e->m);
	e->m.error_exit = on_error;
	e->m.emit_message = on_message;
	e->p.progress_monitor = on_pass;
}

/* A part of a page, for a scanner that sends the whole glass whatever it's asked: row by row, so it
 * takes little memory. (Into a stream of our own: when jpeg_mem_dest() has had to make its room larger,
 * an error leaves its caller with a pointer to the old one, which it has freed itself.) */
static GBytes *remake(GBytes *b, int x, int y, int w, int h)
{
	gsize n;
	const guint8 *data = g_bytes_get_data(b, &n);
	struct jpeg_decompress_struct d = {0};
	struct jpeg_compress_struct c = {0};
	Err e;
	guint8 *volatile row = NULL;
	char *out = NULL;
	size_t size = 0;
	FILE *volatile to = open_memstream(&out, &size);
	if (!to)
		return NULL;
	quiet(&e);
	d.err = c.err = &e.m;
	if (setjmp(e.out)) {
		jpeg_destroy_decompress(&d);
		jpeg_destroy_compress(&c);
		fclose(to);
		free(out);
		g_free(row);
		return NULL;
	}
	jpeg_create_decompress(&d);
	jpeg_create_compress(&c);
	d.mem->max_memory_to_use = JPEG_MEMORY;
	d.progress = &e.p;
	jpeg_mem_src(&d, data, n);
	jpeg_read_header(&d, TRUE);
	d.out_color_space = d.num_components == 1 ? JCS_GRAYSCALE : JCS_RGB;
	jpeg_start_decompress(&d);
	if (x < 0 || y < 0 || w < 1 || h < 1 || (guint)x + (guint)w > d.output_width || (guint)y + (guint)h > d.output_height)
		longjmp(e.out, 1);
	jpeg_stdio_dest(&c, to);
	c.image_width = (guint)w;
	c.image_height = (guint)h;
	c.input_components = d.output_components;
	c.in_color_space = d.out_color_space;
	jpeg_set_defaults(&c);
	jpeg_set_quality(&c, 90, TRUE);
	c.density_unit = d.density_unit;
	c.X_density = d.X_density;
	c.Y_density = d.Y_density;
	jpeg_start_compress(&c, TRUE);
	row = g_malloc((gsize)d.output_width * (gsize)d.output_components);
	while (d.output_scanline < (guint)(y + h)) {
		JSAMPROW r = row;
		guint at = d.output_scanline;
		jpeg_read_scanlines(&d, &r, 1);
		if (at >= (guint)y) {
			r = row + (gsize)x * (gsize)d.output_components;
			jpeg_write_scanlines(&c, &r, 1);
		}
	}
	jpeg_finish_compress(&c);
	jpeg_abort_decompress(&d);
	jpeg_destroy_decompress(&d);
	jpeg_destroy_compress(&c);
	g_free(row);
	fclose(to);
	return out ? g_bytes_new_with_free_func(out, size, free, out) : NULL;
}

Page *page_new(GBytes *jpeg, int dpi)
{
	gsize n;
	const guint8 *d = g_bytes_get_data(jpeg, &n);
	int w, h, parts;
	if (!d || !jpeg_look(d, n, &w, &h, &parts) || (parts != 1 && parts != 3) || dpi < 1)
		return NULL;
	Page *p = g_new0(Page, 1);
	*p = (Page){g_bytes_ref(jpeg), w, h, parts, dpi};
	return p;
}

void page_free(Page *p)
{
	if (p)
		g_bytes_unref(p->jpeg);
	g_free(p);
}

/* A feeder's pages wait for each other, and a hundred of them are more than a G4 has memory for: each
 * is put in a file of its own, which has no name, so it's gone with the program whatever happens. */
void page_shelve(Page *p)
{
	gsize n;
	const guint8 *d = g_bytes_get_data(p->jpeg, &n);
	if (n < 64 * 1024)
		return;
	g_autofree char *dir = g_build_filename(g_get_user_cache_dir(), "g4linux", NULL);
	g_autofree char *name = g_build_filename(dir, "scan-XXXXXX", NULL);
	g_mkdir_with_parents(dir, 0700);
	int fd = g_mkstemp_full(name, O_RDWR | O_CLOEXEC, 0600);
	if (fd < 0)
		return;
	g_unlink(name);
	gsize at = 0;
	while (at < n) {
		gssize k = write(fd, d + at, n - at);
		if (k < 0 && errno == EINTR)
			continue;
		if (k <= 0)
			break;
		at += (gsize)k;
	}
	GMappedFile *m = at == n ? g_mapped_file_new_from_fd(fd, FALSE, NULL) : NULL;   /* (else it stays in memory) */
	close(fd);
	if (!m)
		return;
	g_bytes_unref(p->jpeg);
	p->jpeg = g_mapped_file_get_bytes(m);
	g_mapped_file_unref(m);
}

gboolean page_cut(Page *p, int x, int y, int w, int h)
{
	GBytes *b = remake(p->jpeg, x, y, w, h);
	if (!b)
		return FALSE;
	g_bytes_unref(p->jpeg);
	p->jpeg = b;
	p->w = w;
	p->h = h;
	return TRUE;
}

/* The page as a file for Photos: with the date it was scanned (EXIF, big-endian, after the JFIF
 * mark that has its dots an inch), unless the scanner put EXIF in itself. */
GBytes *page_dated(const Page *p, gint64 when)
{
	gsize n;
	const guint8 *d = g_bytes_get_data(p->jpeg, &n);
	gsize at = 2;
	if (n > 6 && d[2] == 0xff && d[3] == 0xe0)
		at += 2 + ((gsize)d[4] << 8 | d[5]);
	for (gsize i = at; i + 10 <= n && d[i] == 0xff && d[i + 1] >= 0xe0 && d[i + 1] <= 0xef; i += 2 + ((gsize)d[i + 2] << 8 | d[i + 3]))
		if (d[i + 1] == 0xe1 && !memcmp(d + i + 4, "Exif", 4))
			return g_bytes_ref(p->jpeg);
	g_autoptr(GDateTime) t = g_date_time_new_from_unix_local(when);
	g_autofree char *date = t ? g_date_time_format(t, "%Y:%m:%d %H:%M:%S") : NULL;  /* no-tr: 19 letters and a nought */
	if (!date || strlen(date) != 19 || at > n)
		return g_bytes_ref(p->jpeg);
	/* Two directories: the first has the date and where the second is, the second the date it was made */
	static const guint8 head[] = {
		0xff, 0xe1, 0, 88, 'E', 'x', 'i', 'f', 0, 0, 'M', 'M', 0, 42, 0, 0, 0, 8,
		0, 2, 0x01, 0x32, 0, 2, 0, 0, 0, 20, 0, 0, 0, 60, 0x87, 0x69, 0, 4, 0, 0, 0, 1, 0, 0, 0, 38, 0, 0, 0, 0,
		0, 1, 0x90, 0x03, 0, 2, 0, 0, 0, 20, 0, 0, 0, 60, 0, 0, 0, 0, 0, 0, 0, 0,
	};
	GByteArray *a = g_byte_array_sized_new((guint)n + 100);
	g_byte_array_append(a, d, (guint)at);
	g_byte_array_append(a, head, 70);
	g_byte_array_append(a, (const guint8 *)date, 20);
	g_byte_array_append(a, d + at, (guint)(n - at));
	return g_byte_array_free_to_bytes(a);
}

#define MOST_PIXELS (16u << 20)

cairo_surface_t *page_surface(const Page *p, int max_w, int max_h)
{
	gsize n;
	const guint8 *data = g_bytes_get_data(p->jpeg, &n);
	struct jpeg_decompress_struct d = {0};
	Err e;
	cairo_surface_t *volatile s = NULL;
	quiet(&e);
	d.err = &e.m;
	if (setjmp(e.out)) {
		jpeg_destroy_decompress(&d);
		if (s)
			cairo_surface_destroy(s);
		return NULL;
	}
	jpeg_create_decompress(&d);
	d.mem->max_memory_to_use = JPEG_MEMORY;
	d.progress = &e.p;
	jpeg_mem_src(&d, data, n);
	jpeg_read_header(&d, TRUE);
	d.out_color_space = G_BYTE_ORDER == G_BIG_ENDIAN ? JCS_EXT_XRGB : JCS_EXT_BGRX;
	d.scale_num = 1;
	d.scale_denom = 1;
	while (d.scale_denom < 8 && (d.image_width / (d.scale_denom * 2) >= (guint)max_w || d.image_height / (d.scale_denom * 2) >= (guint)max_h))
		d.scale_denom *= 2;
	jpeg_calc_output_dimensions(&d);
	if ((guint64)d.output_width * d.output_height > MOST_PIXELS)    /* (a size only a broken one says it has) */
		longjmp(e.out, 1);
	jpeg_start_decompress(&d);
	s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, (int)d.output_width, (int)d.output_height);
	if (cairo_surface_status(s) != CAIRO_STATUS_SUCCESS)
		longjmp(e.out, 1);
	cairo_surface_flush(s);
	guint8 *px = cairo_image_surface_get_data(s);
	int stride = cairo_image_surface_get_stride(s);
	while (d.output_scanline < d.output_height) {
		JSAMPROW r = px + (gsize)d.output_scanline * (gsize)stride;
		jpeg_read_scanlines(&d, &r, 1);
	}
	jpeg_finish_decompress(&d);
	jpeg_destroy_decompress(&d);
	cairo_surface_mark_dirty(s);
	return s;
}

/* ---- The PDF ---- */

typedef struct {
	FILE *f;
	GArray *at;             /* each object's place in the file */
} Pdf;

static void obj(Pdf *p)
{
	gint64 here = ftello(p->f);
	g_array_append_val(p->at, here);
	fprintf(p->f, "%u 0 obj\n", p->at->len);
}

gboolean pdf_write(GPtrArray *pages, const char *path, GError **error)
{
	char *tmp = g4_save_begin(path, error);
	if (!tmp)
		return FALSE;
	Pdf p = {fopen(tmp, "wbe"), g_array_new(FALSE, FALSE, sizeof(gint64))};
	if (!p.f) {
		int e = errno;
		g_array_unref(p.at);
		g4_save_abandon(tmp);
		return g4_save_fail(error, e);
	}
	g_autoptr(GDateTime) now = g_date_time_new_now_utc();
	g_autofree char *date = g_date_time_format(now, "D:%Y%m%d%H%M%SZ");  /* no-tr */
	fputs("%PDF-1.4\n%\xe2\xe3\xcf\xd3\n", p.f);
	obj(&p);                /* 1 */
	fputs("<< /Type /Catalog /Pages 2 0 R >>\nendobj\n", p.f);
	obj(&p);                /* 2 */
	fputs("<< /Type /Pages /Kids [", p.f);
	for (guint i = 0; i < pages->len; i++)
		fprintf(p.f, " %u 0 R", 4 + i * 3);
	fprintf(p.f, " ] /Count %u >>\nendobj\n", pages->len);
	obj(&p);                /* 3 */
	fprintf(p.f, "<< /Producer (G4 Linux Scan) /CreationDate (%s) >>\nendobj\n", date);
	for (guint i = 0; i < pages->len; i++) {
		const Page *g = pages->pdata[i];
		gsize n;
		const void *d = g_bytes_get_data(g->jpeg, &n);
		char w[G_ASCII_DTOSTR_BUF_SIZE], h[G_ASCII_DTOSTR_BUF_SIZE];
		g_ascii_formatd(w, sizeof w, "%.2f", g->w * 72.0 / g->dpi);
		g_ascii_formatd(h, sizeof h, "%.2f", g->h * 72.0 / g->dpi);
		guint me = p.at->len + 1;
		obj(&p);
		fprintf(p.f, "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 %s %s] /Contents %u 0 R "
			"/Resources << /XObject << /Im %u 0 R >> >> >>\nendobj\n", w, h, me + 1, me + 2);
		g_autofree char *c = g_strdup_printf("q %s 0 0 %s 0 0 cm /Im Do Q", w, h);
		obj(&p);
		fprintf(p.f, "<< /Length %u >>\nstream\n%s\nendstream\nendobj\n", (guint)strlen(c), c);
		obj(&p);
		fprintf(p.f, "<< /Type /XObject /Subtype /Image /Width %d /Height %d /ColorSpace /%s /BitsPerComponent 8 "
			"/Filter /DCTDecode /Length %" G_GSIZE_FORMAT " >>\nstream\n", g->w, g->h,
			g->parts == 1 ? "DeviceGray" : "DeviceRGB", n);
		fwrite(d, 1, n, p.f);
		fputs("\nendstream\nendobj\n", p.f);
	}
	gint64 xref = ftello(p.f);
	fprintf(p.f, "xref\n0 %u\n0000000000 65535 f \n", p.at->len + 1);
	for (guint i = 0; i < p.at->len; i++)
		fprintf(p.f, "%010" G_GINT64_FORMAT " 00000 n \n", g_array_index(p.at, gint64, i));
	fprintf(p.f, "trailer\n<< /Size %u /Root 1 0 R /Info 3 0 R >>\nstartxref\n%" G_GINT64_FORMAT "\n%%%%EOF\n",
		p.at->len + 1, xref);
	g_array_unref(p.at);
	int e = ferror(p.f) ? (errno ? errno : EIO) : 0;
	if (fclose(p.f) != 0 && !e)
		e = errno;
	if (e) {
		g4_save_abandon(tmp);
		return g4_save_fail(error, e);
	}
	return g4_save_commit(tmp, path, error);
}
