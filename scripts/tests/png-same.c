/* SPDX-License-Identifier: GPL-2.0-or-later */
/* png-same OLD.so NEW.so: are pictures read alike by libpng without our patch and with it? First good ones: every width from 1 to 89, six
 * kinds of pixel, each filter, interlaced and not. Then damaged ones: cut off anywhere, with rows that are too short or too long, too little
 * or too much image data, filter bytes that don't exist, damaged compressed data; interlaced and not. Both must give the same rows, the
 * same error and the same warnings. Every block that libpng asks for ends right before an inaccessible page, so that reading or writing a
 * byte beyond it stops the program.
 * On the Mac, or with the disc's compiler and QEMU_CPU=7447a: gcc -O2 -o png-same scripts/tests/png-same.c -ldl -lz */
#include <dlfcn.h>
#include <png.h>
#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <zlib.h>
#define F(r, n, a) r (*n) a
static struct lib { F(png_structp, cw, (png_const_charp, png_voidp, png_error_ptr, png_error_ptr)); F(png_structp, cr2, (png_const_charp, png_voidp, png_error_ptr, png_error_ptr, png_voidp, png_malloc_ptr, png_free_ptr)); F(png_infop, ci, (png_const_structrp)); F(void, wfn, (png_structrp, png_voidp, png_rw_ptr, png_flush_ptr)); F(void, rfn, (png_structrp, png_voidp, png_rw_ptr));
	F(void, ihdr, (png_const_structrp, png_inforp, png_uint_32, png_uint_32, int, int, int, int, int)); F(void, filter, (png_structrp, int, int)); F(void, winfo, (png_structrp, png_const_inforp)); F(void, wimage, (png_structrp, png_bytepp)); F(void, wend, (png_structrp, png_inforp)); F(void, rinfo, (png_structrp, png_inforp)); F(void, rimage, (png_structrp, png_bytepp)); F(void, rend, (png_structrp, png_inforp));
	F(void, dw, (png_structpp, png_infopp)); F(void, dr, (png_structpp, png_infopp, png_infopp)); F(void, level, (png_structrp, int)); F(png_const_charp, ver, (png_const_structrp)); F(void, error, (png_const_structrp, png_const_charp)); F(void, plte, (png_const_structrp, png_inforp, png_const_colorp, int)); } L[2];
static void load(struct lib *l, const char *f)
{
	void *h = dlopen(f, RTLD_NOW | RTLD_LOCAL); if (!h) { puts(dlerror()); exit(2); }
	const char *n[] = {"png_create_write_struct", "png_create_read_struct_2", "png_create_info_struct", "png_set_write_fn", "png_set_read_fn", "png_set_IHDR", "png_set_filter", "png_write_info", "png_write_image", "png_write_end", "png_read_info", "png_read_image", "png_read_end", "png_destroy_write_struct", "png_destroy_read_struct", "png_set_compression_level", "png_get_libpng_ver", "png_error", "png_set_PLTE"};
	void **p = (void **)l; for (unsigned i = 0; i < sizeof n / sizeof *n; i++) if (!(p[i] = dlsym(h, n[i]))) { printf("no %s\n", n[i]); exit(2); }
}

/* libpng's memory: each block ends where an inaccessible page begins */
#define PG 4096
static struct { uint8_t *p, *m; size_t n; } blk[512];
static png_voidp gmalloc(png_structp g, png_alloc_size_t n)
{
	(void)g; size_t pages = (n + PG - 1) / PG + 1; uint8_t *m = mmap(NULL, pages * PG, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (m == MAP_FAILED || mprotect(m + (pages - 1) * PG, PG, PROT_NONE)) { perror("mmap"); exit(2); }
	for (int i = 0; i < 512; i++) if (!blk[i].p) { blk[i].p = m + (pages - 1) * PG - n; blk[i].m = m; blk[i].n = pages * PG; memset(blk[i].p, 0xa5, n); return blk[i].p; }
	puts("too many blocks"); exit(2);
}
static void gfree(png_structp g, png_voidp p)
{
	(void)g; if (!p) return;
	for (int i = 0; i < 512; i++) if (blk[i].p == p) { munmap(blk[i].m, blk[i].n); blk[i].p = NULL; return; }
	puts("a block that isn't ours"); exit(2);
}
static const char *now = "";
static void stop(int sig) { char b[300]; int n = snprintf(b, sizeof b, "STOPPED by signal %d in %s: beyond a block of libpng's\n", sig, now); if (write(1, b, n)) {} _exit(3); }

static uint8_t file[4 << 20]; static size_t len, at;
static int lib_now; static jmp_buf jb; static char msg[200]; static int warnings; static char warned[200];
static void put(png_structp g, png_bytep b, size_t n) { (void)g; if (len + n > sizeof file) exit(3); memcpy(file + len, b, n); len += n; }
static void flush(png_structp g) { (void)g; }
static void get(png_structp g, png_bytep b, size_t n) { if (at + n > len) L[lib_now].error(g, "the file ends"); memcpy(b, file + at, n); at += n; }
static void err(png_structp g, png_const_charp m) { (void)g; snprintf(msg, sizeof msg, "%s", m); longjmp(jb, 1); }
static void warn(png_structp g, png_const_charp m) { (void)g; warnings++; snprintf(warned, sizeof warned, "%s", m); }
static uint32_t s = 7; static uint32_t rnd(void) { s ^= s << 13; s ^= s >> 17; return s ^= s << 5; }

/* reads file[0..len) with library l into out (rows of row bytes, h of them, filled with 0x5a before); what happened into res */
struct res { char msg[200], warned[200]; int warnings, failed; };
static void decode(int l, uint8_t *out, size_t row, int h, struct res *r)
{
	png_structp g; png_infop p; png_bytep rows[300]; for (int i = 0; i < h; i++) rows[i] = out + i * row;
	memset(out, 0x5a, row * h); at = 0; lib_now = l; msg[0] = warned[0] = 0; warnings = 0;
	g = L[l].cr2(PNG_LIBPNG_VER_STRING, NULL, err, warn, NULL, gmalloc, gfree); p = L[l].ci(g);
	if (!setjmp(jb)) { L[l].rfn(g, NULL, get); L[l].rinfo(g, p); L[l].rimage(g, rows); L[l].rend(g, NULL); r->failed = 0; } else r->failed = 1;
	L[l].dr(&g, &p, NULL); snprintf(r->msg, sizeof r->msg, "%s", msg); snprintf(r->warned, sizeof r->warned, "%s", warned); r->warnings = warnings;
}
static long n, bad, failed;
static void both(const char *what, uint8_t *out[2], size_t row, int h, const uint8_t *pic)
{
	struct res r[2]; now = what;
	for (int l = 0; l < 2; l++) decode(l, out[l], row, h, &r[l]);
	n++; failed += r[0].failed;
	int same = !memcmp(out[0], out[1], row * h) && r[0].failed == r[1].failed && !strcmp(r[0].msg, r[1].msg) && r[0].warnings == r[1].warnings && !strcmp(r[0].warned, r[1].warned);
	if (pic && (r[0].failed || memcmp(pic, out[0], row * h))) same = 0;
	if (!same && bad++ < 12) printf("differs: %s: old %s%s (%d warnings), new %s%s (%d warnings)\n", what, r[0].failed ? "fails: " : "reads it", r[0].msg, r[0].warnings, r[1].failed ? "fails: " : "reads it", r[1].msg, r[1].warnings);
}
static void be32(uint8_t *p, uint32_t x) { p[0] = x >> 24; p[1] = x >> 16; p[2] = x >> 8; p[3] = x; }
static void chunk(const char *type, const uint8_t *d, size_t n)
{
	uint8_t h[8]; be32(h, n); memcpy(h + 4, type, 4); memcpy(file + len, h, 8); memcpy(file + len + 8, d, n);
	be32(file + len + 8 + n, crc32(crc32(0, (const uint8_t *)type, 4), d, n)); len += 12 + n;
}

int main(int c, char **v)
{
	if (c < 3) { fprintf(stderr, "png-same OLD.so NEW.so\n"); return 2; }
	load(&L[0], v[1]); load(&L[1], v[2]); signal(SIGSEGV, stop); signal(SIGBUS, stop);
	static const struct { int type, depth, bpp; } K[] = {{2, 8, 3}, {6, 8, 4}, {0, 8, 1}, {4, 8, 2}, {2, 16, 6}, {6, 16, 8}, {3, 8, 1}};
	static const int filters[] = {PNG_FILTER_SUB, PNG_FILTER_UP, PNG_FILTER_AVG, PNG_FILTER_PAETH, PNG_ALL_FILTERS}; enum { H = 9 }; char what[300];
	long good = 0;
	for (int k = 0; k < 6; k++) for (int w = 1; w < 90; w++) for (int f = 0; f < 5; f++) for (int lace = 0; lace < 2; lace++) for (int kind = 0; kind < 3; kind++) {
		size_t row = (size_t)w * K[k].bpp; uint8_t *pic = malloc(row * H), *out[2] = {malloc(row * H), malloc(row * H)}, *r[H]; uint8_t q = rnd();
		for (size_t i = 0; i < row * H; i++) pic[i] = kind == 0 ? rnd() >> 9 : kind == 1 ? (q += (rnd() >> 7) % 7 - 3) : (rnd() >> 5 & 1 ? 255 : rnd() >> 5 & 1 ? 0 : 128);
		for (int i = 0; i < H; i++) r[i] = pic + i * row;
		len = 0; png_structp g = L[0].cw(PNG_LIBPNG_VER_STRING, 0, 0, 0); png_infop p = L[0].ci(g); L[0].wfn(g, 0, put, flush); L[0].ihdr(g, p, w, H, K[k].depth, K[k].type, lace, 0, 0); L[0].level(g, 1); L[0].filter(g, 0, filters[f]); L[0].winfo(g, p); L[0].wimage(g, r); L[0].wend(g, p); L[0].dw(&g, &p);
		snprintf(what, sizeof what, "%d wide, %d bytes a pixel, filter %d, interlaced %d, kind %d", w, K[k].bpp, filters[f], lace, kind); both(what, out, row, H, pic); good++;
		/* the same file cut off: at a few places in its compressed data for each, at every place for some */
		size_t whole = len;
		for (size_t cut = 33; cut < whole; cut += ((w == 11 || w == 33 || w == 66) && kind == 0 && f == 4) ? 1 : 1 + whole / 7) { len = cut; snprintf(what, sizeof what, "%d wide, %d bytes a pixel, filter %d, interlaced %d, kind %d, cut off after %zu of %zu bytes", w, K[k].bpp, filters[f], lace, kind, cut, whole); both(what, out, row, H, NULL); }
		free(pic); free(out[0]); free(out[1]);
	}
	printf("%ld good pictures and %ld cut off, %ld differ\n", good, n - good, bad); fflush(stdout);
	/* our own image data: the right amount, less or more; rows whose filter byte doesn't exist; compressed data with damage; interlaced and not */
	static const int xs[] = {0, 4, 0, 2, 0, 1, 0}, xi[] = {8, 8, 4, 4, 2, 2, 1}, ys[] = {0, 0, 4, 0, 2, 0, 1}, yi[] = {8, 8, 8, 4, 4, 2, 2};
	long before = n;
	for (long t = 0; t < 30000; t++) {
		int k = rnd() % 7, w = 1 + rnd() % 70, h = 1 + rnd() % 20, lace = rnd() & 1, how = rnd() % 6; size_t row = (size_t)w * K[k].bpp, starts[400], ns = 0, want = 0;
		if (lace) { for (int pass = 0; pass < 7; pass++) { int pw = w > xs[pass] ? (w - xs[pass] + xi[pass] - 1) / xi[pass] : 0, ph = h > ys[pass] ? (h - ys[pass] + yi[pass] - 1) / yi[pass] : 0; if (!pw || !ph) continue; for (int y = 0; y < ph; y++) { starts[ns++] = want; want += 1 + (size_t)pw * K[k].bpp; } } }
		else for (int y = 0; y < h; y++) { starts[ns++] = want; want += 1 + row; }
		/* how: 0 right, 1 too little (by one byte to a few rows), 2 too much, 3 a filter byte that doesn't exist, 4 a row too short (a byte left out), 5 compressed data damaged */
		size_t have = how == 1 ? want - 1 - rnd() % (want < 3 ? 1 : want / 2) : how == 2 ? want + 1 + rnd() % 200 : how == 4 ? want - 1 : want;
		uint8_t *raw = malloc(want + 300), *z = malloc(2 * want + 1000), *out[2] = {malloc(row * h), malloc(row * h)};
		for (size_t i = 0; i < want + 300; i++) raw[i] = rnd() >> 9;
		for (size_t i = 0; i < ns; i++) raw[starts[i]] = rnd() % 5;
		if (how == 3) raw[starts[rnd() % ns]] = 5 + rnd() % 251;
		if (how == 4) { size_t y = rnd() % ns, at_ = starts[y] + 1 + rnd() % (want - starts[y] - 1 ? want - starts[y] - 1 : 1); memmove(raw + at_, raw + at_ + 1, want - at_); }
		uLongf zl = 2 * want + 1000; compress2(z, &zl, raw, have, 1 + rnd() % 9);
		if (how == 5) { for (int d = 0; d < 1 + (int)(rnd() % 3); d++) z[rnd() % zl] ^= 1 << rnd() % 8; }
		len = 0; memcpy(file, "\211PNG\r\n\032\n", 8); len = 8;
		uint8_t ihdr[13]; be32(ihdr, w); be32(ihdr + 4, h); ihdr[8] = K[k].depth; ihdr[9] = K[k].type; ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = lace; chunk("IHDR", ihdr, 13);
		if (K[k].type == 3) { uint8_t pal[768]; for (int i = 0; i < 768; i++) pal[i] = i * 7; chunk("PLTE", pal, 768); }
		size_t split = zl > 2 ? rnd() % zl : zl; chunk("IDAT", z, split); chunk("IDAT", z + split, zl - split); chunk("IEND", NULL, 0);
		snprintf(what, sizeof what, "own data: %d wide, %d high, %d bytes a pixel, interlaced %d, %s", w, h, K[k].bpp, lace, (const char *[]){"right", "too little", "too much", "a filter that doesn't exist", "a row a byte short", "damaged"}[how]);
		both(what, out, row, h, NULL);
		free(raw); free(z); free(out[0]); free(out[1]);
	}
	printf("%ld damaged ones of our own, %ld of all %ld failed with an error (the same in both); %ld differ\n", n - before, failed, n, bad);
	return bad != 0;
}
