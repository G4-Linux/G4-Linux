/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Books: an EPUB: the library's look, its cover, all of it, and its pages laid out.
 * An input that isn't a zip is taken as one chapter (the first byte even) or as the
 * package, contents and all (odd), put in a zip here. */
#include "epub.c"
#include "render.c"
#include <pango/pangocairo.h>
#include <unistd.h>

static void zput(struct archive *z, const char *name, const void *d, size_t n)
{
	struct archive_entry *e = archive_entry_new();
	archive_entry_set_pathname(e, name);
	archive_entry_set_size(e, n);
	archive_entry_set_filetype(e, AE_IFREG);
	archive_entry_set_perm(e, 0644);
	archive_write_header(z, e);
	archive_write_data(z, d, n);
	archive_entry_free(e);
}

static void wrap(const char *f, const uint8_t *data, size_t size)
{
	static const char box[] = "<container><rootfiles><rootfile full-path=\"o.opf\"/></rootfiles></container>";
	static const char opf[] = "<package><metadata><title>T</title></metadata><manifest><item id=\"c\" href=\"c.xhtml\"/>"
				  "</manifest><spine><itemref idref=\"c\"/></spine></package>";
	struct archive *z = archive_write_new();
	archive_write_set_format_zip(z);
	archive_write_zip_set_compression_store(z);
	archive_write_open_filename(z, f);
	zput(z, "META-INF/container.xml", box, sizeof box - 1);
	if (data[0] & 1) {
		zput(z, "o.opf", data + 1, size - 1);
		zput(z, "c.xhtml", "<p>x</p>", 8);
		zput(z, "nav.xhtml", data + 1, size - 1);
	} else {
		zput(z, "o.opf", opf, sizeof opf - 1);
		zput(z, "c.xhtml", data + 1, size - 1);
	}
	archive_write_free(z);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	static PangoContext *ctx;
	static cairo_surface_t *surf;
	if (!ctx) {
		ctx = pango_font_map_create_context(pango_cairo_font_map_get_default());
		surf = cairo_image_surface_create(CAIRO_FORMAT_RGB24, 400, 500);
	}
	if (size < 4)
		return 0;
	g_autofree char *f = g_strdup_printf("%s/fuzz-%d.epub", g_get_tmp_dir(), (int)getpid());
	if (!memcmp(data, "PK", 2))
		g_file_set_contents(f, (const char *)data, size, NULL);
	else
		wrap(f, data, size);
	EBook *q = epub_open(f, FALSE, NULL);
	epub_free(q);
	GdkPixbuf *pb = epub_cover(f, 200);
	g_clear_object(&pb);
	EBook *b = epub_open(f, TRUE, NULL);
	if (b) {
		for (guint i = 0; i < b->toc->len && i < 50; i++)
			g_free(epub_resolve("a/b", ((TocEntry *)b->toc->pdata[i])->href));
		Layouter *l = lay_new(b, ctx);
		Look look = {.font = (char *)"Sans", .size = 16, .justify = TRUE};
		lay_set_look(l, &look);
		lay_set_page(l, 400, 500);
		for (int i = 0; i < 40 && lay_step(l); i++)
			;
		cairo_t *cr = cairo_create(surf);
		for (int c = 0; c < (int)b->spine->len && c < 3; c++)
			for (int p = 0; p < 3 && lay_has_page(l, c, p); p++) {
				lay_draw_page(l, cr, c, p, 0, 0);
				lay_section_title(l, lay_page_place(l, c, p));
				lay_progress(l, lay_page_place(l, c, p));
			}
		for (guint i = 0; i < b->toc->len && i < 20; i++) {
			int block;
			lay_chapter_of(l, ((TocEntry *)b->toc->pdata[i])->href, &block);
		}
		cairo_destroy(cr);
		lay_free(l);
		epub_free(b);
	}
	unlink(f);
	return 0;
}
