/* SPDX-License-Identifier: GPL-2.0-or-later */
/* browser-import.sh's: browser/bookmarks-file.h with made-up files, as four browsers write them, broken ones, 60,000 damaged at random,
 * and 8 MB of what would take longest; and browser/iconpng.h with the pictures in them, of all kinds, too large, packed to do harm, cut
 * off at each byte and damaged at random, their checksums put right again so that the damage is read. */
#include "bookmarks-file.h"
#include "iconpng.h"
#include <gio/gio.h>
#include <time.h>
#include <stdio.h>
static int bad, looked;
#define HEAD "<!DOCTYPE NETSCAPE-Bookmark-file-1>\n<META HTTP-EQUIV=\"Content-Type\" CONTENT=\"text/html; charset=UTF-8\">\n<TITLE>Bookmarks</TITLE>\n<H1>Bookmarks</H1>\n"
static void ok(gboolean good, const char *what, const char *got) { printf("   %s: %s%s%s\n", good ? "ok" : "BAD", what, good ? "" : ", got ", good ? "" : got); bad += !good; looked++; }

static char *read_all(const char *data, gsize size)      /* in memory of exactly its size: a byte read too far is an error */
{
	char *own = g_malloc(size + !size);
	memcpy(own, data, size);
	g_autoptr(GHashTable) icons = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	GPtrArray *a = marks_read(own, size, icons), *without = marks_read(own, size, NULL);
	g_free(own);
	if ((a ? a->len : 0) != (without ? without->len : 0)) ok(FALSE, "the same bookmarks, whether icons are wanted or not", "others");
	if (without) g_ptr_array_unref(without);
	GString *o = g_string_new(a ? "" : "no such file");
	for (guint i = 0; a && i < a->len; i++) {
		const char *l = a->pdata[i], *tab = strchr(l, '\t');
		if (!tab || strchr(tab + 1, '\t') || strpbrk(l, "\r\n") || !tab[1] || !g_utf8_validate(l, -1, NULL) || (strncmp(l, "http://", 7) && strncmp(l, "https://", 8))) { ok(FALSE, "a line as bookmarks.tsv has them", l); break; }
		g_string_append_printf(o, "%s%.*s=%s", i ? "|" : "", (int)(tab - l), l, tab + 1);
	}
	if (a)
		g_ptr_array_unref(a);
	return g_string_free(o, FALSE);
}
static void look(const char *what, const char *file, const char *want) { char *got = read_all(file, strlen(file)); ok(!strcmp(got, want), what, got); g_free(got); }
static double worked(void) { return clock() * 1e3 / CLOCKS_PER_SEC; }     /* ms of this program's own work: another one on the machine doesn't count */
static void quick(const char *what, const char *piece)
{
	GString *s = g_string_new(HEAD);
	while (s->len + strlen(piece) < MARKS_FILE_MOST)
		g_string_append(s, piece);
	double t = worked();
	GPtrArray *a = marks_read(s->str, s->len, NULL);
	double ms = worked() - t;
	printf("      %s: %.0f ms, %u bookmarks\n", what, ms, a->len);
	ok(ms < 4000, "8 MB in a moment", what);
	g_ptr_array_unref(a);
	g_string_free(s, TRUE);
}

/* ---- Icons ---- */

static const char PALETTE[] = "iVBORw0KGgoAAAANSUhEUgAAABQAAAAKAQMAAACOm+ylAAAABlBMVEX/AAAAAP9sof2OAAAAD0lEQVQI12NgsP/AQAQGAOOAC9d4hWneAAAAAElFTkSuQmCC";
static const char INTERLACED[] = "iVBORw0KGgoAAAANSUhEUgAAACAAAAAgCAIAAAGLH901AAAARUlEQVRIx2Nk+M8AB0wMDMRwGCnVg1MVZRL0sIMeEjj9QbJJoxoo0TAaD6MaRjUgAMn5geYuGrVg1IJRC0YtGLVgICwAAJzKB2uIdAhNAAAAAElFTkSuQmCC";
static const char SIXTEEN[] = "iVBORw0KGgoAAAANSUhEUgAAABAAAAAQEAIAAADAAbR1AAAAIUlEQVQ4y2P8/7+hgYGGgImWho9aMGrBqAWjFoxaQC0AAIWBAx4Pd8fVAAAAAElFTkSuQmCC";
static const char GREY[] = "iVBORw0KGgoAAAANSUhEUgAAABAAAAAQCAAAAAA6mKC9AAAAEUlEQVQY02NsYEAFTAwjWgAAmZAAoP5WG2AAAAAASUVORK5CYII=";
static guint32 point(cairo_surface_t *s, int x, int y) { return s ? ((guint32 *)(void *)cairo_image_surface_get_data(s))[y * ICON_SIDE + x] : 0; }

static cairo_surface_t *icon_exactly(const guchar *d, gsize len)      /* in memory of exactly its size */
{
	guchar *own = g_malloc(len + !len);
	memcpy(own, d, len);
	cairo_surface_t *s = icon_from_png(own, len);
	g_free(own);
	if (s && (cairo_surface_status(s) || cairo_image_surface_get_width(s) != ICON_SIDE || cairo_image_surface_get_height(s) != ICON_SIDE || cairo_image_surface_get_stride(s) != ICON_SIDE * 4)) ok(FALSE, "a square of 16", "another");
	return s;
}

static void icon_is(const char *what, cairo_surface_t *s, int x, int y, guint32 want)
{
	char got[40];
	g_snprintf(got, sizeof got, s ? "%08x" : "none", point(s, x, y));
	ok(want ? s && point(s, x, y) == want : !s, what, got);
	if (s) cairo_surface_destroy(s);
}
static void icon_words_are(const char *what, const char *b64, int x, int y, guint32 want) { char *w = g_strconcat("data:image/png;base64,", b64, NULL); icon_is(what, icon_from_words(w), x, y, want); g_free(w); }

static cairo_status_t adds(void *to, const unsigned char *d, unsigned int n) { g_byte_array_append(to, d, n); return CAIRO_STATUS_SUCCESS; }
static GByteArray *made(int w, int h)
{
	cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
	cairo_t *cr = cairo_create(s);
	cairo_set_source_rgb(cr, 0, 0, 1);
	cairo_paint(cr);
	GByteArray *o = g_byte_array_new();
	cairo_surface_write_to_png_stream(s, adds, o);
	cairo_destroy(cr);
	cairo_surface_destroy(s);
	return o;
}

static guint32 crc(const guchar *d, gsize n) { guint32 c = ~0u; for (gsize i = 0; i < n; i++) { c ^= d[i]; for (int k = 0; k < 8; k++) c = c & 1 ? c >> 1 ^ 0xedb88320u : c >> 1; } return ~c; }
static void put(guchar *p, guint32 v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static void right_again(GByteArray *a)      /* every part's checksum */
{
	for (gsize at = 8; a->len >= at + 12;) { gsize n = icon_number(a->data + at); if (n > a->len - at - 12) break; put(a->data + at + 8 + n, crc(a->data + at + 4, n + 4)); at += n + 12; }
}
static void part(GByteArray *a, gsize at, const char *name, const guchar *d, gsize n)
{
	GByteArray *o = g_byte_array_new();
	guchar four[4];
	g_byte_array_append(o, a->data, at); put(four, n); g_byte_array_append(o, four, 4); g_byte_array_append(o, (const guchar *)name, 4); g_byte_array_append(o, d, n); g_byte_array_append(o, four, 4); g_byte_array_append(o, a->data + at, a->len - at);
	g_byte_array_set_size(a, 0); g_byte_array_append(a, o->data, o->len); g_byte_array_unref(o); right_again(a);
}

static GByteArray *packed(gsize size)      /* so many zeros, in some thousandth of it */
{
	g_autoptr(GZlibCompressor) z = g_zlib_compressor_new(G_ZLIB_COMPRESSOR_FORMAT_ZLIB, 9);
	guchar *in = g_malloc0(size), *out = g_malloc(size / 500 + 1000);
	gsize read, wrote;
	g_converter_convert(G_CONVERTER(z), in, size, out, size / 500 + 1000, G_CONVERTER_INPUT_AT_END, &read, &wrote, NULL);
	GByteArray *o = g_byte_array_new();
	g_byte_array_append(o, out, wrote);
	g_free(in); g_free(out);
	return o;
}

static void icons(void)
{
	printf("-- icons\n");
	icon_words_are("a palette, wider than high: in the middle, left", PALETTE, 3, 8, 0xffff0000); icon_words_are("and right", PALETTE, 12, 8, 0xff0000ff);
	{ char *w = g_strconcat("data:image/png;base64,", PALETTE, NULL); cairo_surface_t *s = icon_from_words(w); ok(s && !point(s, 3, 1) && !point(s, 3, 14), "above and below it nothing", "something"); cairo_surface_destroy(s); g_free(w); }
	icon_words_are("interlaced, 32 points wide", INTERLACED, 8, 8, 0xff00ff00); icon_words_are("sixteen bits", SIXTEEN, 8, 8, 0xffff8000);
	icon_is("grey", ({ char *w = g_strconcat("DATA:image/PNG;base64,", GREY, NULL); cairo_surface_t *s = icon_from_words(w); g_free(w); s; }), 8, 8, 0xff808080);
	icon_is("another kind of picture", icon_from_words("data:image/x-icon;base64,AAABAAEAEBA="), 0, 0, 0); icon_is("an SVG", icon_from_words("data:image/svg+xml;base64,PHN2Zz4="), 0, 0, 0);
	icon_is("no data", icon_from_words("data:image/png;base64,"), 0, 0, 0); icon_is("an address", icon_from_words("https://a.example/i.png"), 0, 0, 0); icon_is("not base64", icon_from_words("data:image/png;base64,%%%%????"), 0, 0, 0);
	GByteArray *a = made(256, 256); icon_is("256 points wide: the widest", icon_exactly(a->data, a->len), 8, 8, 0xff0000ff);
	put(a->data + 16, 257); right_again(a); icon_is("257 points", icon_exactly(a->data, a->len), 0, 0, 0);
	put(a->data + 16, 60000); put(a->data + 20, 60000); right_again(a); icon_is("60,000 by 60,000 points", icon_exactly(a->data, a->len), 0, 0, 0);
	put(a->data + 16, 0x7fffffff); right_again(a); icon_is("two thousand million", icon_exactly(a->data, a->len), 0, 0, 0); put(a->data + 16, 0); right_again(a); icon_is("none", icon_exactly(a->data, a->len), 0, 0, 0); g_byte_array_unref(a);
	{ cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 16, 16); a = g_byte_array_new(); cairo_surface_write_to_png_stream(s, adds, a); cairo_surface_destroy(s); icon_is("nothing to be seen in it", icon_exactly(a->data, a->len), 0, 0, 0); g_byte_array_unref(a); }

	GByteArray *bomb = packed(40 << 20); double t = worked(); char got[60]; guint32 w, h;
	a = made(16, 16); { GByteArray *z = g_byte_array_new(); g_byte_array_append(z, (const guchar *)"Comment\0", 9); g_byte_array_append(z, bomb->data, bomb->len); part(a, 33, "zTXt", z->data, z->len); part(a, 33, "iCCP", z->data, z->len); g_byte_array_unref(z); }
	ok(a->len < ICON_PNG_MOST * 2, "two parts of 40 MB each, packed", "larger"); if (a->len > ICON_PNG_MOST) { icon_is("larger than 48 KB", icon_exactly(a->data, a->len), 0, 0, 0); }
	g_byte_array_unref(a); a = made(16, 16); { GByteArray *z = g_byte_array_new(), *small = packed(16 << 20); g_byte_array_append(z, (const guchar *)"Comment\0", 9); g_byte_array_append(z, small->data, small->len); part(a, 33, "zTXt", z->data, z->len); part(a, 33, "iCCP", z->data, z->len); g_byte_array_unref(z); g_byte_array_unref(small); }
	g_snprintf(got, sizeof got, "%u bytes", a->len); ok(a->len <= ICON_PNG_MOST, "a text and a colour profile of 16 MB each fit in it", got); { GByteArray *kept = icon_parts(a->data, a->len, &w, &h); g_snprintf(got, sizeof got, "%u bytes", kept->len); ok(kept->len < 200, "libpng gets neither", got); g_byte_array_unref(kept); } icon_is("the picture is there", icon_exactly(a->data, a->len), 8, 8, 0xff0000ff); g_byte_array_unref(a);
	a = made(16, 16); { GByteArray *z = g_byte_array_new(); g_byte_array_append(z, a->data, 33); part(z, 33, "IEND", (const guchar *)"", 0); part(z, 33, "IDAT", bomb->data, bomb->len); cairo_surface_t *s = icon_exactly(z->data, z->len); if (s) cairo_surface_destroy(s); g_byte_array_unref(z); } g_byte_array_unref(a); g_byte_array_unref(bomb);
	g_snprintf(got, sizeof got, "%.0f ms", worked() - t); ok(worked() - t < 3000, "a picture's own part of 40 MB, packed, is over in a moment too", got);

	int was = bad, seen = 0; a = made(16, 16); for (gsize n = 0; n < a->len; n++) { cairo_surface_t *s = icon_exactly(a->data, n); if (s) { seen++; cairo_surface_destroy(s); } } ok(bad == was && !seen, "cut off after each byte: no picture", "a picture");
	GRand *r = g_rand_new_with_seed(7); const char *const KINDS[] = {PALETTE, INTERLACED, SIXTEEN, GREY}; seen = 0;
	for (int i = 0; i < 40000 && bad == was; i++) {
		g_byte_array_set_size(a, 0); gsize n; guchar *d = g_base64_decode(KINDS[i % 4], &n); g_byte_array_append(a, d, n); g_free(d);
		for (int k = g_rand_int_range(r, 1, 6); k > 0; k--) a->data[g_rand_int_range(r, 8, a->len)] = g_rand_int_range(r, 0, 256);
		if (i % 5) right_again(a);
		cairo_surface_t *s = icon_exactly(a->data, a->len); if (s) { seen++; cairo_surface_destroy(s); }
	}
	g_snprintf(got, sizeof got, "%d", seen); ok(bad == was && seen > 1000 && seen < 39000, "40,000 damaged at random, most with their checksums right", got); printf("      %d of them are still pictures\n", seen); g_rand_free(r); g_byte_array_unref(a);
	a = made(32, 32); t = worked(); for (int i = 0; i < 300; i++) cairo_surface_destroy(icon_from_png(a->data, a->len)); printf("      300 of them: %.0f ms\n", worked() - t); g_byte_array_unref(a);
}

static void icon_of_file(const char *what, const char *file, const char *uri, const char *want)
{
	g_autoptr(GHashTable) h = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	g_ptr_array_unref(marks_read(file, strlen(file), h)); const char *got = g_hash_table_lookup(h, uri); ok(!g_strcmp0(got, want), what, got ? got : "none");
}

int main(void)
{
	const char *firefox = HEAD "<DL><p>\n    <DT><A HREF=\"https://a.example/\" ADD_DATE=\"1700000000\" ICON_URI=\"https://a.example/i.ico\" ICON=\"data:image/png;base64,AAAA>BBBB\">First &amp; best</A>\n"
		"    <DT><H3 ADD_DATE=\"1\">Folder</H3>\n    <DL><p>\n        <DT><A HREF=\"https://b.example/?x=1&amp;y=2\">In a folder</A>\n        <DD>What it is\n    </DL><p>\n"
		"    <DT><H3 ADD_DATE=\"1\" PERSONAL_TOOLBAR_FOLDER=\"true\">Bookmarks Toolbar</H3>\n    <DL><p>\n        <DT><A HREF=\"https://bar.example/\">Bar</A>\n        <DT><H3>Inside</H3>\n        <DL><p>\n            <DT><A HREF=\"https://bar2.example/\">Bar, inside</A>\n        </DL><p>\n        <DT><A HREF=\"https://bar3.example/\">Bar 3</A>\n    </DL><p>\n"
		"    <DT><A HREF=\"place:sort=8\">Most visited</A>\n    <DT><A HREF=\"https://z.example/\">Last</A>\n</DL>\n";
	look("Firefox: the bar's folder first, the others in their order", firefox, "https://bar.example/=Bar|https://bar2.example/=Bar, inside|https://bar3.example/=Bar 3|https://a.example/=First & best|https://b.example/?x=1&y=2=In a folder|https://z.example/=Last");
	look("Safari: small differences", "<!DOCTYPE NETSCAPE-Bookmark-file-1>\n\t<HTML>\n\t<META HTTP-EQUIV=\"Content-Type\" CONTENT=\"text/html; charset=UTF-8\">\n\t<Title>Bookmarks</Title>\n\t<H1>Bookmarks</H1>\n\t<DT><H3 FOLDED>Favourites</H3>\n\t<DL><p>\n\t\t<DT><A HREF=\"https://s.example/\">Safari</A>\n\t</DL><p>\n\t<DT><H3 FOLDED id=\"com.apple.ReadingList\">Reading List</H3>\n\t<DL><p>\n\t</DL><p>\n</HTML>\n", "https://s.example/=Safari");
	look("small letters, single quotes, none, spaces", HEAD "<dl><dt><a add_date=1 href = 'http://q.example/a b' >One</a><dt><a href=HTTP://N.example/x>Two</a>", "http://q.example/a%20b=One|http://N.example/x=Two");
	look("other alphabets and entities", HEAD "<A HREF=\"https://e.example/\">M\u0101ori &#26085;&#x672c; &quot;x&quot; &#39;y&#39; &lt;b&gt; &unknown; &#0; &#x110000; &amp</A>", "https://e.example/=M\u0101ori \u65e5\u672c \"x\" 'y' <b> &unknown; \ufffd \ufffd &amp");
	look("entities are read once", HEAD "<A HREF=\"https://e.example/?a=&amp;amp;b\">&amp;lt;</A>", "https://e.example/?a=&amp;b=&lt;");
	look("only websites", HEAD "<A HREF=\"javascript:alert(1)\">a</A><A HREF=\"file:///etc/passwd\">b</A><A HREF=\"chrome://settings\">c</A><A HREF=\"java&#115;cript:x\">d</A><A HREF=\"about:blank\">e</A><A HREF=\"\">f</A><A>g</A><A HREF=\"https://\">h</A><A HREF=\"https:///x\">i</A><A HREF=\"data:text/html,x\">j</A><A HREF=\" https://k.example/ \">k</A>", "https://k.example/=k");
	look("no title: the address", HEAD "<A HREF=\"https://n.example/\"></A><A HREF=\"https://m.example/\"> \n\t </A>", "https://n.example/=https://n.example/|https://m.example/=https://m.example/");
	look("a title in pieces", HEAD "<A HREF=\"https://t.example/\">One\n   <b>two</b>\t&#9;three &#10; a < b</A>", "https://t.example/=One two three a < b");
	look("a line end in an address", HEAD "<A HREF=\"https://l.example/a&#10;b\tc&#9;d\">x</A>", "https://l.example/abcd=x");
	look("ends that are missing", HEAD "<DL><DT><A HREF=\"https://1.example/\">One<DT><A HREF=\"https://2.example/\">Two</DL><DT><A HREF=\"https://3.example/\">Three", "https://1.example/=One|https://2.example/=Two|https://3.example/=Three");
	look("a quote that never ends", HEAD "<A HREF=\"https://1.example/\">One</A><A HREF=\"https://2.example/>Two</A>", "https://1.example/=One|https://2.example/=Two");
	look("lists that end more often than they begin", HEAD "</DL></DL><H3 PERSONAL_TOOLBAR_FOLDER=\"true\">x</H3><DL><A HREF=\"https://1.example/\">One</A></DL></DL><A HREF=\"https://2.example/\">Two</A>", "https://1.example/=One|https://2.example/=Two");
	look("a comment", HEAD "<!-- <A HREF=\"https://no.example/\">no</A> --><A HREF=\"https://1.example/\">One</A><!-- <A HREF=\"https://2.example/\">Two</A>", "https://1.example/=One|https://2.example/=Two");
	look("cut off in a tag", HEAD "<A HREF=\"https://1.example/\">One</A><A HREF", "https://1.example/=One");
	look("a script in it is only words", HEAD "<script>alert(1)</script><A HREF=\"https://1.example/\"><script>alert(2)</script></A>", "https://1.example/=alert(2)");
	look("an ordinary page", "<!DOCTYPE html><title>x</title><a href=\"https://1.example/\">One</a>", "no such file");
	look("nothing at all", "", "no such file");
	look("no bookmarks", HEAD "<DL><p>\n</DL>\n", "");
	const char *f = HEAD "<A HREF=\"https://1.example/\">M\u0101ori caf\xe9</A>";
	char *got = read_all(f, strlen(f));
	ok(!strcmp(got, "https://1.example/=M\u0101ori caf\ufffd"), "UTF-8 with a damaged letter", got); g_free(got);
	f = "<!DOCTYPE NETSCAPE-Bookmark-file-1><A HREF=\"https://1.example/\">caf\xe9</A>";
	got = read_all(f, strlen(f));
	ok(!strcmp(got, "https://1.example/=caf\u00e9"), "an old file, Western Europe's letters", got); g_free(got);
	GString *longer = g_string_new(HEAD "<A HREF=\"https://1.example/\">");
	for (int i = 0; i < 100000; i++) g_string_append(longer, "\u0101");
	g_string_append(longer, "</A><A HREF=\"https://2.example/");
	for (int i = 0; i < 100000; i++) g_string_append_c(longer, 'x');
	g_string_append(longer, "\">Two</A><A HREF=\"https://3.example/\">Three</A>");
	got = read_all(longer->str, longer->len);
	ok(g_utf8_strlen(got, -1) == 19 + MARKS_TITLE_MOST + 25 && g_str_has_suffix(got, "|https://3.example/=Three"), "a title of 100,000 letters is cut, an address of 100,000 left out", got); g_free(got); g_string_free(longer, TRUE);

	icon_of_file("an icon is handed on as it's written", firefox, "https://a.example/", "data:image/png;base64,AAAA>BBBB"); icon_of_file("a bookmark without one", firefox, "https://bar.example/", NULL);
	icon_of_file("the first counts", HEAD "<A HREF=\"https://1.example/\" ICON=one>1</A><A ICON='two' HREF=\"https://1.example/\">1</A>", "https://1.example/", "one"); icon_of_file("before the address, small letters", HEAD "<a icon='two' href=https://1.example/>1</a>", "https://1.example/", "two");
	icon_of_file("no website: no icon either", HEAD "<A HREF=\"file:///x\" ICON=one>1</A>", "file:///x", NULL);
	{ GString *l = g_string_new(HEAD "<A HREF=\"https://1.example/\" ICON=\""); for (int i = 0; i <= MARKS_ICON_MOST; i++) g_string_append_c(l, 'A'); g_string_append(l, "\">1</A>"); icon_of_file("more than 64 KB: left out", l->str, "https://1.example/", NULL); g_string_free(l, TRUE); }
	int before = bad;
	GRand *r = g_rand_new_with_seed(4);
	static const char *const BITS[] = {"<", ">", "\"", "'", "&", ";", "=", "<A HREF=", "</A>", "<!--", "-->", "<DL>", "</DL>", "&#", "\t", "\n", "https://", "<H3", "PERSONAL_TOOLBAR_FOLDER=\"true\"", "\xff", "\xc4"};
	for (int i = 0; i < 60000 && bad == before; i++) {
		GString *s = g_string_new(firefox);
		for (int k = g_rand_int_range(r, 1, 12); k > 0; k--) {
			gsize at = g_rand_int_range(r, 40, s->len), some = g_rand_int_range(r, 0, 30), n = MIN(s->len - at, some);
			if (g_rand_boolean(r)) g_string_erase(s, at, n);
			else g_string_insert(s, at, BITS[g_rand_int_range(r, 0, G_N_ELEMENTS(BITS))]);
			if (g_rand_int_range(r, 0, 9) == 0) s->str[g_rand_int_range(r, 40, s->len)] = g_rand_int_range(r, 0, 256);
		}
		if (g_rand_int_range(r, 0, 5) == 0) g_string_truncate(s, g_rand_int_range(r, 0, s->len));
		g_free(read_all(s->str, s->len));
		g_string_free(s, TRUE);
	}
	g_rand_free(r);
	ok(bad == before, "60,000 files damaged at random", "one that isn't right");
	quick("bookmarks", "<DT><A HREF=\"https://example.co.nz/a/page\" ADD_DATE=\"1700000000\" ICON=\"data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAABAAAAAQCAYAAAAf8\">A page of theirs</A>\n");
	quick("comments that never end", "<!--"); quick("quotes that never end", "<A HREF='"); quick("both quotes", "<A HREF='\" "); quick("tags that never end", "<A "); quick("smaller-than signs", "<"); quick("a title that never ends", "<A HREF=\"https://x.example\"><b>&"); quick("lists", "<DL>");
	icons();
	printf("%d looked at, %d bad\n", looked, bad);
	return bad != 0;
}
