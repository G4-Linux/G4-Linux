/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Scan's parts without a window: scanners' XML (good, odd and damaged), addresses, JPEG, PDF.
 *   tests/check [PDF]             writes a PDF of two pages there too, for another program to read
 *   tests/check net BASE [feeder] what the scanner at that address says and sends, a line each
 *                                 (scripts/tests/scan.sh, with tests/scanner.py) */
#include "../scan.h"

#include <locale.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <jpeglib.h>

static int bad, all;
#define OK(c, ...) do { all++; if (!(c)) { bad++; g_print("FAIL %s:%d ", __FILE__, __LINE__); g_print(__VA_ARGS__); g_print("\n"); } } while (0)

/* malloc() that says no to more than this at once, for one test (0: the real one) */
static gsize most;
#ifdef __SANITIZE_ADDRESS__
#define REAL(f) __interceptor_##f
#else
#define REAL(f) __libc_##f
#endif
void *REAL(malloc)(size_t n), *REAL(calloc)(size_t k, size_t n), *REAL(realloc)(void *p, size_t n);
void *malloc(size_t n) { return most && n > most ? NULL : REAL(malloc)(n); }
void *calloc(size_t k, size_t n) { return most && k * n > most ? NULL : REAL(calloc)(k, n); }
void *realloc(void *p, size_t n) { return most && n > most ? NULL : REAL(realloc)(p, n); }

static const char caps_xml[] =
	"<?xml version='1.0'?><scan:ScannerCapabilities xmlns:scan='http://schemas.hp.com/imaging/escl/2011/05/03' xmlns:pwg='x'>"
	"<pwg:Version>2.63</pwg:Version><pwg:MakeAndModel> Example 100 </pwg:MakeAndModel>"
	"<scan:Platen><scan:PlatenInputCaps><scan:MinWidth>118</scan:MinWidth><scan:MaxWidth>2550</scan:MaxWidth>"
	"<scan:MinHeight>118</scan:MinHeight><scan:MaxHeight>3508</scan:MaxHeight><scan:SettingProfiles><scan:SettingProfile>"
	"<scan:ColorModes><scan:ColorMode>RGB24</scan:ColorMode><scan:ColorMode>Grayscale8</scan:ColorMode></scan:ColorModes>"
	"<scan:DocumentFormats><pwg:DocumentFormat>image/jpeg</pwg:DocumentFormat>"
	"<scan:DocumentFormatExt>image/jpeg</scan:DocumentFormatExt></scan:DocumentFormats>"
	"<scan:SupportedResolutions><scan:DiscreteResolutions>"
	"<scan:DiscreteResolution><scan:XResolution>600</scan:XResolution><scan:YResolution>600</scan:YResolution></scan:DiscreteResolution>"
	"<scan:DiscreteResolution><scan:XResolution>100</scan:XResolution><scan:YResolution>100</scan:YResolution></scan:DiscreteResolution>"
	"<scan:DiscreteResolution><scan:XResolution>300</scan:XResolution><scan:YResolution>300</scan:YResolution></scan:DiscreteResolution>"
	"</scan:DiscreteResolutions></scan:SupportedResolutions></scan:SettingProfile></scan:SettingProfiles></scan:PlatenInputCaps></scan:Platen>"
	"<scan:Adf><scan:AdfSimplexInputCaps><scan:MaxWidth>2550</scan:MaxWidth><scan:MaxHeight>4200</scan:MaxHeight>"
	"<scan:SettingProfiles><scan:SettingProfile><scan:ColorModes><scan:ColorMode>Grayscale8</scan:ColorMode></scan:ColorModes>"
	"<scan:SupportedResolutions><scan:ResolutionRange><scan:XResolutionRange><scan:Min>75</scan:Min><scan:Max>300</scan:Max>"
	"<scan:Normal>200</scan:Normal><scan:Step>1</scan:Step></scan:XResolutionRange></scan:ResolutionRange></scan:SupportedResolutions>"
	"</scan:SettingProfile></scan:SettingProfiles></scan:AdfSimplexInputCaps></scan:Adf></scan:ScannerCapabilities>";

static void xml(void)
{
	Caps c;
	OK(caps_parse(caps_xml, strlen(caps_xml), &c), "capabilities");
	OK(!g_strcmp0(c.name, "Example 100"), "name %s", c.name);
	const Input *g = &c.in[IN_GLASS], *f = &c.in[IN_FEEDER];
	OK(g->there && g->max_w == 2550 && g->max_h == 3508 && g->min_w == 118, "the glass");
	OK(g->res->len == 3 && g_array_index(g->res, int, 0) == 100 && g_array_index(g->res, int, 2) == 600, "resolutions in order");
	OK(g->ink[INK_COLOUR] && g->ink[INK_GREY] && !g->ink[INK_BW] && g->ext, "kinds");
	OK(f->there && f->res->len == 5 && !f->ink[INK_COLOUR] && !f->ext, "the feeder: %d", f->res ? (int)f->res->len : -1);
	OK(!c.in[IN_FEEDER_BOTH].there, "no duplex");
	OK(caps_res(g, 75) == 100 && caps_res(g, 300) == 300 && caps_res(g, 9999) == 600, "nearest resolution");
	Ask a = {IN_GLASS, INK_COLOUR, 300, 2500, -5, 9000, 10};
	g_autofree char *x = ask_xml(g, &a);
	OK(strstr(x, "<pwg:XOffset>2432<") && strstr(x, "<pwg:YOffset>0<") && strstr(x, "<pwg:Width>118<") && strstr(x, "<pwg:Height>118<"),
	   "kept on the glass: %s", x);
	OK(strstr(x, "DocumentFormatExt") && strstr(x, "Platen") && !strstr(x, "Duplex"), "what the glass needs");
	a.in = IN_FEEDER;
	g_autofree char *y = ask_xml(f, &a);
	OK(strstr(y, "Feeder") && strstr(y, "<scan:Duplex>false<") && !strstr(y, "DocumentFormatExt"), "what the feeder needs");
	caps_clear(&c);
	char *state;
	static const char st[] = "<s:ScannerStatus xmlns:s='a' xmlns:p='b'><p:State>Idle</p:State><s:AdfState>ScannerAdfEmpty</s:AdfState></s:ScannerStatus>";
	g_autofree char *adf = status_parse(st, strlen(st), &state);
	OK(!g_strcmp0(state, "Idle") && !g_strcmp0(adf, "ScannerAdfEmpty"), "status");
	g_free(state);
	GRand *r = g_rand_new_with_seed(9);
	for (int i = 0; i < 3000; i++) {        /* damaged: refused or read, never past its end */
		gsize n = strlen(caps_xml), cut = (gsize)g_rand_int_range(r, 1, (int)n);
		char *d = g_memdup2(caps_xml, cut);
		for (int k = 0; k < 3; k++)
			d[g_rand_int_range(r, 0, (int)cut)] = (char)g_rand_int(r);
		if (caps_parse(d, cut, &c))
			caps_clear(&c);
		g_free(status_parse(d, cut, &state));
		g_free(state);
		g_free(d);
	}
	g_rand_free(r);
}

/* What only something hostile, or broken, says of itself */
static void odd(void)
{
	Caps c;
	static const char dtd[] = "<!DOCTYPE a [<!ENTITY b 'cccccccccc'><!ENTITY d '&b;&b;&b;&b;'>]>";
	g_autofree char *with = g_strconcat(dtd, strstr(caps_xml, "<scan:"), NULL);
	OK(!caps_parse(with, strlen(with), &c), "one that defines words of its own isn't read");
	g_autofree char *deep = g_strnfill(200000, ' ');
	for (gsize i = 0; i + 3 <= 200000; i += 3)
		memcpy(deep + i, "<a>", 3);
	OK(!caps_parse(deep, 199998, &c), "66000 deep");
	static const char most[] = "<ScannerCapabilities><MakeAndModel>%s</MakeAndModel><PlatenInputCaps><MinWidth>%s</MinWidth><MaxWidth>%s</MaxWidth>"
		"<MinHeight>16</MinHeight><MaxHeight>%s</MaxHeight><ColorMode>RGB24</ColorMode>"
		"<DiscreteResolution><XResolution>%s</XResolution><YResolution>%s</YResolution></DiscreteResolution></PlatenInputCaps></ScannerCapabilities>";
	g_autofree char *big = g_strdup_printf(most, "X", "99999999999999999999", "2550", "99999999999999999999", "300", "300");
	OK(caps_parse(big, strlen(big), &c), "sizes past any sheet");
	const Input *g = &c.in[IN_GLASS];
	OK(g->min_w == 2550 && g->max_w == 2550 && g->max_h == 200 * PER_INCH && g->min_h == 16, "kept to a sheet's: %d %d %d", g->min_w, g->max_w, g->max_h);
	Ask a = {IN_GLASS, INK_COLOUR, 300, G_MAXINT, G_MININT, G_MAXINT, G_MININT};
	g_autofree char *x = ask_xml(g, &a);
	OK(strstr(x, "<pwg:XOffset>0<") && strstr(x, "<pwg:YOffset>0<") && strstr(x, "<pwg:Width>2550<") && strstr(x, "<pwg:Height>16<"), "asked for on the glass: %s", x);
	caps_clear(&c);
	static const char *const none[][2] = {{"0", "300"}, {"-5", "300"}, {"2550", "0"}, {"2550", "999999"}, {"", ""}, {"2550", "3e2"}};
	for (gsize i = 0; i < G_N_ELEMENTS(none); i++) {
		g_autofree char *n = g_strdup_printf(most, "X", "16", none[i][0], "3508", none[i][1], none[i][1]);
		gboolean r = caps_parse(n, strlen(n), &c);
		OK(!r, "%s wide at %s dots an inch isn't a scanner", none[i][0], none[i][1]);
		if (r)
			caps_clear(&c);
	}
	static const char *const names[][2] = {
		{"  Example\n100\t ", "Example 100"}, {"a\xff\xfe" "b", "a\xef\xbf\xbd\xef\xbf\xbd" "b"}, {"\xe2\x80\xaegnp.exe", "gnp.exe"}, {NULL, ""}, {"\x1b[31m", "[31m"},
	};
	for (gsize i = 0; i < G_N_ELEMENTS(names); i++) {
		g_autofree char *n = name_tidy(names[i][0]);
		OK(!strcmp(n, names[i][1]), "name %d: %s", (int)i, n);
	}
	g_autofree char *longest = g_strnfill(5000, 'W'), *cut = name_tidy(longest);
	OK(strlen(cut) == 80, "a name of 5000 letters");
}

static void uris(void)
{
	static const char *const job[][3] = {
		{"http://10.0.0.2:80/eSCL", "http://10.0.0.2/eSCL/ScanJobs/1", "http://10.0.0.2/eSCL/ScanJobs/1"},
		{"http://10.0.0.2:8080/eSCL", "/eSCL/ScanJobs/1", "http://10.0.0.2:8080/eSCL/ScanJobs/1"},
		{"http://10.0.0.2:8080/eSCL", "http://localhost/eSCL/ScanJobs/2/", "http://10.0.0.2:8080/eSCL/ScanJobs/2"},
		{"https://[fe80::1]:443/eSCL", "http://printer.local:80/x", "https://[fe80::1]/x"},
		{"http://10.0.0.2:80/eSCL", "", NULL}, {"http://10.0.0.2:80/eSCL", NULL, NULL},
	};
	for (gsize i = 0; i < G_N_ELEMENTS(job); i++) {
		g_autofree char *u = job_uri(job[i][0], job[i][1]);
		OK(!g_strcmp0(u, job[i][2]), "job %d: %s", (int)i, u);
	}
	static const char *const typed[][2] = {
		{" 192.168.1.20 ", "http://192.168.1.20:80/eSCL"}, {"printer.local:8080", "http://printer.local:8080/eSCL"},
		{"https://p/scan/", "https://p:443/scan"}, {"[fe80::1]", "http://[fe80::1]:80/eSCL"},
		{"", NULL}, {"a b", NULL}, {"ftp://x", NULL}, {"http://", NULL},
	};
	for (gsize i = 0; i < G_N_ELEMENTS(typed); i++) {
		g_autofree char *u = base_from_text(typed[i][0]);
		OK(!g_strcmp0(u, typed[i][1]), "typed %s: %s", typed[i][0], u);
	}
}

/* (rr: noise instead, which stays large; passes: as one that comes in passes) */
static GBytes *drawn(int w, int h, int parts, GRand *rr, gboolean passes)
{
	struct jpeg_compress_struct c;
	struct jpeg_error_mgr e;
	unsigned char *out = NULL;
	unsigned long n = 0;
	c.err = jpeg_std_error(&e);
	jpeg_create_compress(&c);
	jpeg_mem_dest(&c, &out, &n);
	c.image_width = (guint)w;
	c.image_height = (guint)h;
	c.input_components = parts;
	c.in_color_space = parts == 1 ? JCS_GRAYSCALE : JCS_RGB;
	jpeg_set_defaults(&c);
	if (passes)
		jpeg_simple_progression(&c);
	jpeg_start_compress(&c, TRUE);
	g_autofree guint8 *row = g_malloc((gsize)w * (gsize)parts);
	for (int y = 0; y < h; y++) {   /* left half red (or dark), right half white */
		for (int x = 0; x < w * parts; x++)
			row[x] = rr ? (guint8)g_rand_int(rr) : x / parts >= w / 2 ? 255 : parts == 1 ? 40 : x % 3 ? 0 : 255;
		JSAMPROW r = row;
		jpeg_write_scanlines(&c, &r, 1);
	}
	jpeg_finish_compress(&c);
	jpeg_destroy_compress(&c);
	return g_bytes_new_with_free_func(out, n, free, out);
}

static guint32 pixel(const Page *p, int x, int y)
{
	cairo_surface_t *s = page_surface(p, 10000, 10000);
	if (!s)
		return 1;
	guint32 v = ((guint32 *)(void *)(cairo_image_surface_get_data(s) + y * cairo_image_surface_get_stride(s)))[x] & 0xffffff;
	cairo_surface_destroy(s);
	return v;
}

static void docs(const char *pdf)
{
	g_autoptr(GBytes) a = drawn(800, 600, 3, NULL, FALSE), b = drawn(301, 199, 1, NULL, FALSE);
	g_autoptr(GPtrArray) pages = g_ptr_array_new_with_free_func((GDestroyNotify)page_free);
	Page *p = page_new(a, 100), *q = page_new(b, 100);
	OK(p && p->w == 800 && p->h == 600 && p->parts == 3 && q && q->parts == 1, "pages");
	g_autoptr(GBytes) no = g_bytes_new_static("%PDF-1.4 no", 11);
	OK(!page_new(no, 100), "a PDF isn't a JPEG");
	OK(page_cut(p, 300, 50, 200, 100) && p->w == 200 && p->h == 100, "cut");
	int w, h, parts;
	gsize n;
	const guint8 *d = g_bytes_get_data(p->jpeg, &n);
	OK(jpeg_look(d, n, &w, &h, &parts) && w == 200 && h == 100, "the cut one's size");
	guint32 l = pixel(p, 20, 50), r = pixel(p, 180, 50);
	OK((l >> 16) > 240 && (l & 255) < 15 && (r & 255) > 240, "cut in the right place: %06x %06x", l, r);
	g_autoptr(GBytes) dated = page_dated(p, 1700000000);
	g_autoptr(GBytes) nothing = NULL;
	const guint8 *x = g_bytes_get_data(dated, &n);
	Page *pd = page_new(dated, 100);
	OK(pd && pd->w == 200 && n == g_bytes_get_size(p->jpeg) + 90 && x[20] == 0xff && x[21] == 0xe1, "the date goes after JFIF's mark");
	nothing = pd ? page_dated(pd, 1) : NULL;
	OK(nothing && g_bytes_equal(nothing, dated), "only one date");
	if (pd)
		page_free(pd);
	if (pdf) {
		g_autofree char *jpg = g_strconcat(pdf, ".jpg", NULL);
		OK(g_file_set_contents(jpg, (const char *)x, (gssize)n, NULL), "the dated page");
	}
	OK(!page_cut(q, 200, 0, 200, 50), "not past its edge");
	/* one that says it's 65500 x 65500 */
	guint8 *vast = g_memdup2(g_bytes_get_data(a, &n), g_bytes_get_size(a));
	for (gsize i = 2; i + 9 < n; i += 2 + ((gsize)vast[i + 2] << 8 | vast[i + 3]))
		if (vast[i + 1] == 0xc0) {
			vast[i + 5] = vast[i + 7] = 0xff;
			vast[i + 6] = vast[i + 8] = 0xdc;
			break;
		}
	g_autoptr(GBytes) vb = g_bytes_new_take(vast, n);
	Page *v = page_new(vb, 100);
	OK(!v || (v->w == 65500 && !page_surface(v, 100, 100)), "a page of 4 gigapixels isn't drawn");
	if (v)
		page_free(v);
	/* a page put on the disk is the same page, and leaves no file behind */
	g_autoptr(GBytes) large = drawn(2400, 3300, 3, NULL, FALSE);
	Page *on_disk = page_new(large, 300);
	const void *was = g_bytes_get_data(on_disk->jpeg, NULL);
	page_shelve(on_disk);
	OK(g_bytes_equal(on_disk->jpeg, large), "the same from the disk");
	OK(g_bytes_get_size(large) < 65536 || g_bytes_get_data(on_disk->jpeg, NULL) != was, "it's on the disk (%d KB)", (int)(g_bytes_get_size(large) >> 10));
	OK(page_cut(on_disk, 100, 100, 600, 500) && on_disk->w == 600, "and can be cut");
	page_free(on_disk);
	g_autofree char *shelf = g_build_filename(g_get_user_cache_dir(), "g4linux", NULL);
	g_autoptr(GDir) left = g_dir_open(shelf, 0, NULL);
	for (const char *f; left && (f = g_dir_read_name(left));)
		OK(!g_str_has_prefix(f, "scan-"), "%s is left in %s", f, shelf);
	cairo_surface_t *s = page_surface(q, 80, 80);
	OK(s && cairo_image_surface_get_width(s) == 151, "a smaller look");
	if (s)
		cairo_surface_destroy(s);
	g_ptr_array_add(pages, p);
	g_ptr_array_add(pages, q);
	GError *e = NULL;
	if (pdf)
		OK(pdf_write(pages, pdf, &e), "PDF: %s", e ? e->message : "");
	OK(!pdf_write(pages, "/nowhere/at/all.pdf", &e) && e, "a folder that isn't there");
	g_clear_error(&e);
	GRand *rr = g_rand_new_with_seed(2);
	d = g_bytes_get_data(a, &n);
	for (int i = 0; i < 300; i++) {
		gsize cut = (gsize)g_rand_int_range(rr, 4, (int)n);
		guint8 *c = g_memdup2(d, cut);
		for (int k = 0; k < 4; k++)
			c[g_rand_int_range(rr, 2, (int)MIN(cut, 700))] = (guint8)g_rand_int(rr);
		g_autoptr(GBytes) cb = g_bytes_new_take(c, cut);
		Page *x = page_new(cb, 100);
		if (x) {
			s = page_surface(x, 100, 100);
			if (s)
				cairo_surface_destroy(s);
			page_cut(x, 5, 5, 30, 30);
			page_free(x);
		}
	}
	g_rand_free(rr);
}

/* No memory left, at whatever moment of a page being cut or drawn: it stays whole, and nothing is freed twice */
static void no_memory(void)
{
	GRand *rr = g_rand_new_with_seed(3);
	g_autoptr(GBytes) b = drawn(1000, 1200, 3, rr, FALSE);
	g_rand_free(rr);
	Page *p = page_new(b, 100);
	int not = 0, blank = 0;
	for (gsize m = 4096; m < 64 << 20 && p->w == 1000; m *= 2) {
		most = m;
		gboolean cut = page_cut(p, 10, 10, 900, 1100);
		most = 0;
		OK(cut ? p->w == 900 : p->w == 1000 && p->jpeg == b, "cut or whole");
		not += !cut;
	}
	OK(not > 5 && p->w == 900, "a page cut at the %dth try", not + 1);
	for (gsize m = 4096; m < 64 << 20; m *= 2) {
		most = m;
		cairo_surface_t *s = page_surface(p, 10000, 10000);
		most = 0;
		if (s)
			cairo_surface_destroy(s);
		blank += !s;
	}
	OK(blank > 5 && blank < 14, "drawn %d times of 14", 14 - blank);
	page_free(p);
}

/* A page that comes in passes is one like any other, unless its last pass comes ten thousand times */
static void passes(void)
{
	g_autoptr(GBytes) b = drawn(800, 600, 3, NULL, TRUE);
	gsize n, at;
	const guint8 *d = g_bytes_get_data(b, &n);
	for (at = n - 2; at > 2 && !(d[at] == 0xff && d[at + 1] == 0xda);)
		at--;
	GByteArray *many = g_byte_array_new();
	g_byte_array_append(many, d, (guint)at);
	for (int i = 0; i < 10000; i++)
		g_byte_array_append(many, d + at, (guint)(n - 2 - at));
	g_byte_array_append(many, d + n - 2, 2);
	g_autoptr(GBytes) mb = g_byte_array_free_to_bytes(many);
	Page *p = page_new(b, 100), *q = page_new(mb, 100);
	OK(p && (pixel(p, 700, 300) & 255) > 240, "a page in passes");
	OK(p && page_cut(p, 300, 50, 200, 100), "a part of it");
	cairo_surface_t *s = page_surface(q, 10000, 10000);
	OK(!s && !page_cut(q, 300, 50, 200, 100), "ten thousand passes");
	if (s)
		cairo_surface_destroy(s);
	page_free(p);
	page_free(q);
}

/* ---- net ---- */

static GMainLoop *loop;
static GCancellable *stop;
static const char *base;
static gboolean feeder;

static void net_page(GBytes *b, gpointer u)
{
	(void)u;
	Page *p = page_new(b, 100);
	cairo_surface_t *s = p ? page_surface(p, 400, 400) : NULL;
	if (p)
		g_print("page %dx%d %s\n", p->w, p->h, s ? "drawn" : "can't be drawn");
	else
		g_print("not a page\n");
	if (s)
		cairo_surface_destroy(s);
	if (p)
		page_free(p);
}

static void net_done(const char *error, gpointer u)
{
	(void)u;
	g_print("%s\n", error ? error : "all sent");
	g_main_loop_quit(loop);
}

static void net_caps(Caps *c, const char *error, gpointer u)
{
	(void)u;
	if (!c) {
		net_done(error, NULL);
		return;
	}
	g_print("scanner %s\n", c->name);
	Ask a = {feeder ? IN_FEEDER : IN_GLASS, INK_COLOUR, 100, 0, 0, 2550, 3508};
	ScanCalls calls = {net_page, net_done, NULL};
	escl_scan(base, c, &a, stop, &calls);
	caps_clear(c);
}

static int net(void)
{
	loop = g_main_loop_new(NULL, FALSE);
	stop = g_cancellable_new();
	escl_caps(base, stop, net_caps, NULL);
	g_main_loop_run(loop);
	return 0;
}

int main(int argc, char **argv)
{
	setlocale(LC_ALL, "");          /* (or g_print writes ? for ’) */
	if (argc > 2 && !strcmp(argv[1], "net")) {
		base = argv[2];
		feeder = argc > 3;
		return net();
	}
	xml();
	odd();
	uris();
	docs(argc > 1 ? argv[1] : NULL);
	no_memory();
	passes();
	g_print("%d checks, %d failed (%s-endian)\n", all, bad, G_BYTE_ORDER == G_BIG_ENDIAN ? "big" : "little");
	return bad != 0;
}
