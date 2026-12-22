/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Camera's parts without a window: every format to pixels and back, damaged pictures, the
 * effects, EXIF's bytes, the choice of a picture's size. On a G4's byte order too. */
#define _GNU_SOURCE             /* (memmem) */
#include "../camera.h"

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <unistd.h>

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

static int off(guint32 a, guint32 b)
{
	int m = 0;
	for (int s = 0; s < 24; s += 8)
		m = MAX(m, abs((int)(a >> s & 255) - (int)(b >> s & 255)));
	return m;
}

static void formats(void)
{
	static const char *kinds[] = {"yuyv", "uyvy", "yuv420", "yuv411", "bggr", "jpeg"};
	for (gsize i = 0; i < G_N_ELEMENTS(kinds); i++) {
		g_autofree char *id = g_strdup_printf("pattern:%s:640x480@60", kinds[i]);
		GError *e = NULL;
		Source *s = source_open(id, 640, 480, -1, &e);
		OK(s, "%s opens", kinds[i]);
		if (!s)
			continue;
		const guint8 *d;
		gsize n;
		int r = 0;
		for (int t = 0; t < 200 && !(r = s->frame(s, &d, &n)); t++)
			g_usleep(5000);
		Pic p = {0};
		OK(r == 1 && pix_to_pic(s->shape.pix, d, n, s->shape.w, s->shape.h, s->shape.stride, &p), "%s reads", kinds[i]);
		/* The middle of each of the seven bars. */
		static const guint32 bars[] = {0xc8c8c8, 0xc8c800, 0x00c8c8, 0x00c800, 0xc800c8, 0xc80000, 0x0000c8};
		for (int b = 0; b < 7 && p.px; b++) {
			guint32 v = p.px[100 * 640 + 640 * (2 * b + 1) / 14];
			OK(off(v, bars[b]) <= 8, "%s bar %d is %06x, not %06x", kinds[i], b, v, bars[b]);
		}
		if (n) {                /* Cut short: refused, or (JPEG) what there is; never read past its end. */
			guint8 *cut = g_memdup2(d, n / 2);
			gboolean got = pix_to_pic(s->shape.pix, cut, n / 2, s->shape.w, s->shape.h, s->shape.stride, &p);
			OK(!got || s->shape.pix == PIX_JPEG, "%s cut short is refused", kinds[i]);
			g_free(cut);
		}
		pic_free(&p);
		s->close(s);
	}
	/* The four Bayer orders, and packed RGB, by hand: one red, green, blue, green square. */
	static const struct { Pix f; int r, g1, g2, b; } o[] = {{PIX_RGGB, 0, 1, 2, 3}, {PIX_GRBG, 1, 0, 3, 2}, {PIX_GBRG, 2, 0, 3, 1}, {PIX_BGGR, 3, 1, 2, 0}};
	for (gsize i = 0; i < G_N_ELEMENTS(o); i++) {
		guint8 s[36];
		for (int y = 0; y < 6; y++)
			for (int x = 0; x < 6; x++) {
				int at = (y & 1) * 2 + (x & 1);
				s[y * 6 + x] = at == o[i].r ? 200 : at == o[i].b ? 50 : 100;
			}
		Pic p = {0};
		OK(pix_to_pic(o[i].f, s, 36, 6, 6, 6, &p), "bayer");
		for (int k = 0; k < 36 && p.px; k++)
			OK(p.px[k] == 0xc86432, "bayer %d at %d is %06x", (int)i, k, p.px[k]);
		pic_free(&p);
	}
	guint8 rgb[12] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
	Pic p = {0};
	OK(pix_to_pic(PIX_RGB24, rgb, 12, 2, 2, 6, &p) && p.px[0] == 0x010203 && p.px[3] == 0x0a0b0c, "rgb");
	OK(pix_to_pic(PIX_BGR24, rgb, 12, 2, 2, 6, &p) && p.px[0] == 0x030201, "bgr");
	OK(!pix_to_pic(PIX_YUYV, rgb, 12, 640, 480, 1280, &p), "too short");
	OK(!pix_to_pic(PIX_YUYV, rgb, 12, 2, 2, 1, &p), "a wrong stride");
	pic_free(&p);
}

static void jpegs(void)
{
	Pic p = {0}, q = {0};
	pic_size(&p, 320, 200);
	for (int i = 0; i < 320 * 200; i++)
		p.px[i] = (guint32)(i % 320 * 255 / 320) << 16 | (guint32)(i / 320) << 8 | 64;
	gsize n;
	guint8 *j = pic_to_jpeg(&p, 92, &n);
	OK(j && pix_to_pic(PIX_JPEG, j, n, 0, 0, 0, &q) && q.w == 320 && q.h == 200, "there and back");
	int worst = 0;
	for (int i = 0; i < 320 * 200; i++)
		worst = MAX(worst, off(p.px[i], q.px[i]));
	OK(worst <= 14, "JPEG's worst difference %d", worst);
	/* Without its Huffman tables, as webcams send: they're put back. */
	guint8 *bare = g_malloc(n);
	gsize bn = 2, i = 2;
	memcpy(bare, j, 2);
	while (i + 4 < n && j[i + 1] != 0xda) {
		gsize len = 2 + ((gsize)j[i + 2] << 8 | j[i + 3]);
		if (j[i + 1] != 0xc4) {
			memcpy(bare + bn, j + i, len);
			bn += len;
		}
		i += len;
	}
	memcpy(bare + bn, j + i, n - i);
	bn += n - i;
	OK(bn < n - 300, "the tables came out");
	GBytes *b = jpeg_with_tables(bare, bn);
	OK(b && g_bytes_get_size(b) == n, "the tables are back");
	OK(b && pix_to_pic(PIX_JPEG, g_bytes_get_data(b, NULL), g_bytes_get_size(b), 0, 0, 0, &q), "and it reads");
	if (b)
		g_bytes_unref(b);
	/* Damage: nothing may be read or written out of place (the sanitizers watch). */
	GRand *r = g_rand_new_with_seed(4);
	for (int k = 0; k < 400; k++) {
		guint8 *d = g_memdup2(j, n);
		for (int m = 0; m < 12; m++)
			d[g_rand_int_range(r, 0, k % 2 ? 700 : (int)n)] = (guint8)g_rand_int(r);
		gsize cut = (gsize)g_rand_int_range(r, 1, (int)n);
		guint8 *c = g_memdup2(d, cut);
		pix_to_pic(PIX_JPEG, c, cut, 0, 0, 0, &q);
		b = jpeg_with_tables(c, cut);
		if (b)
			g_bytes_unref(b);
		g_free(c);
		g_free(d);
	}
	g_rand_free(r);
	g_free(bare);
	free(j);
	pic_free(&p);
	pic_free(&q);
}

/* No memory left, at whatever moment of a photo being made: there's none then, and nothing is freed twice */
static void no_memory(void)
{
	Pic p = {0};
	gsize n;
	int none = 0;
	OK(pic_size(&p, 1280, 960), "a large one");
	GRand *rr = g_rand_new_with_seed(3);
	for (int i = 0; i < 1280 * 960; i++)
		p.px[i] = g_rand_int(rr) & 0xffffff;
	g_rand_free(rr);
	for (gsize m = 4096; m < 64 << 20; m *= 2) {
		most = m;
		guint8 *j = pic_to_jpeg(&p, 92, &n);
		most = 0;
		OK(j ? n > 100000 && j[0] == 0xff && j[n - 1] == 0xd9 : n == 0, "%d bytes", (int)n);
		none += !j;
		free(j);
	}
	OK(none > 5 && none < 14, "made %d times of 14", 14 - none);
	pic_free(&p);
}

static void effects(void)
{
	for (int w = 2; w < 70; w += 33)
		for (int f = 0; f < FX_COUNT; f++) {
			Pic p = {0};
			pic_size(&p, w, 35);
			for (int i = 0; i < w * 35; i++)
				p.px[i] = 0x4080c0;
			fx_apply(&p, (Fx)f);
			OK(!(p.px[w * 35 - 1] >> 24), "%s keeps the top byte empty", fx_name((Fx)f));
			if (f == FX_MONO)
				OK((p.px[0] & 255) == (p.px[0] >> 16), "mono is grey");
			pic_free(&p);
		}
	Pic p = {0}, o = {0};
	pic_size(&p, 3, 1);
	p.px[0] = 1; p.px[1] = 2; p.px[2] = 3;
	pic_mirror(&p);
	OK(p.px[0] == 3 && p.px[1] == 2 && p.px[2] == 1, "mirror");
	pic_size(&p, 40, 30);
	for (int i = 0; i < 1200; i++)
		p.px[i] = 0x123456;
	for (int w = 1; w < 200; w += 13) {
		pic_size(&o, w, w);
		memset(o.px, 0, (gsize)w * w * 4);
		pic_scale(&p, &o, 0, 0, w, w);
		gboolean same = TRUE;
		for (int i = 0; i < w * w; i++)
			same &= o.px[i] == 0x123456;
		OK(same, "one colour stays itself at %d", w);
	}
	pic_free(&p);
	pic_free(&o);
}

static void saving(void)
{
	gsize n;
	g_autofree guint8 *x = exif_make(640, 480, 1766360000, &n);
	OK(n > 100 && x[0] == 0xff && x[1] == 0xe1 && ((gsize)x[2] << 8 | x[3]) == n - 2, "EXIF's length");
	OK(!memcmp(x + 4, "Exif\0\0MM\0*\0\0\0\10", 14), "EXIF's head");
}

static void shapes(void)
{
	Shape raw = {PIX_YUYV, 640, 480, 0, 30}, jpg = {PIX_JPEG, 640, 480, 0, 30}, slow = {PIX_YUYV, 640, 480, 0, 5},
	      big = {PIX_JPEG, 1280, 720, 0, 30}, small = {PIX_YUYV, 160, 120, 0, 30};
	OK(shape_score(&raw, 640, 480) > shape_score(&jpg, 640, 480), "plain before JPEG at the same rate");
	OK(shape_score(&jpg, 640, 480) > shape_score(&slow, 640, 480), "JPEG before a slow plain one (USB 1.1)");
	OK(shape_score(&jpg, 640, 480) > shape_score(&big, 640, 480), "the size asked for before a bigger one");
	OK(shape_score(&jpg, 640, 480) > shape_score(&small, 640, 480), "...and before a tiny one");
}

/* With tests/fakecam.so preloaded: the two kinds of real camera, as far as the kernel's side goes. */
static void fake(const char *id, int want_w, int want_h, gboolean lossy)
{
	GError *e = NULL;
	Source *s = source_open(id, 640, 480, -1, &e);
	OK(s, "%s opens: %s", id, e ? e->message : "");
	g_clear_error(&e);
	if (!s)
		return;
	OK(s->shape.w == want_w && s->shape.h == want_h, "%s is %d by %d", id, s->shape.w, s->shape.h);
	int pics = 0, gone = 0;
	Pic p = {0};
	/* (a second and a half; longer where a dozen take longer, as on an emulated Mac) */
	const char *g = g_getenv("FAKECAM_GONE"), *wrong = g_getenv("FAKECAM_WRONG");
	gint64 from = g_get_monotonic_time(), t = 0;
	for (; !gone && (t < 1500000 || (t < 30000000 && ((g && !lossy) || pics < 12))); t = g_get_monotonic_time() - from) {
		struct pollfd q = {s->fd, POLLIN, 0};
		const guint8 *d;
		gsize n;
		if (poll(&q, 1, 200) <= 0)
			continue;
		int r = s->frame(s, &d, &n);
		gone = r < 0;
		if (r <= 0)
			continue;
		pics++;
		OK(pix_to_pic(s->shape.pix, d, n, s->shape.w, s->shape.h, s->shape.stride, &p), "%s reads", id);
		s->done(s);
		for (int y = 0; y < p.h; y += 7) {
			gboolean top = y < p.h / 10;
			guint32 l = p.px[y * p.w + p.w / 4], b = p.px[y * p.w + p.w * 3 / 4];
			OK(off(l, top ? 0x00ff00 : 0xff0000) < 8 && off(b, top ? 0x00ff00 : 0x0000ff) < 8,
			   "%s row %d is %06x and %06x", id, y, l, b);
		}
		g_usleep(20000);        /* (a slow Mac: some are missed) */
	}
	s->close(s);
	pic_free(&p);
	OK(g && !lossy ? gone : !gone, "%s unplugged is noticed", id);
	OK((g && !lossy) || pics >= 12, "%s gave %d pictures", id, pics);      /* (pulled out, a slow Mac may have seen none) */
	OK(!wrong, "%s: the kernel would have refused: %s", id, wrong);
	g_print("%s: %d pictures, %d by %d\n", id, pics, want_w, want_h);
}

/* A camera that takes seconds over everything (FAKECAM_STUCK): the window isn't held up by it, and
 * another one can be used meanwhile. */
static int said[4];
static void on_picture(cairo_surface_t *s, gpointer u) { (void)s; (void)u; said[0]++; }
static void on_photo(Pic *p, gpointer u) { (void)u; said[1]++; pic_free(p); g_free(p); }
static void on_stopped(const char *why, gpointer u) { (void)why; (void)u; said[2]++; }
static void on_started(const Shape *s, gpointer u) { (void)s; (void)u; said[3]++; }

static void loop(int ms)
{
	gint64 until = g_get_monotonic_time() + ms * 1000;
	while (g_get_monotonic_time() < until)
		if (!g_main_context_iteration(NULL, FALSE))
			g_usleep(2000);
}

static double since(gint64 t) { return (g_get_monotonic_time() - t) / 1e6; }

static void stuck(void)
{
	static const EngineCalls calls = {on_picture, on_photo, on_stopped, on_started, NULL};
	engine_view(320, 240);
	engine_start("v4l2:/dev/video77", &calls);
	loop(300);
	gint64 t = g_get_monotonic_time();
	engine_stop();
	OK(since(t) < 2.5, "a stuck camera held up the window for %.1f s", since(t));
	engine_start("pattern:yuyv:320x240@30", &calls);
	loop(700);
	engine_photo();
	loop(6000);                     /* (the stuck one comes back meanwhile: nothing is heard of it) */
	OK(said[0] > 10 && said[1] == 1 && said[2] == 0 && said[3] == 1, "another camera meanwhile: %d pictures, %d photos, %d stops, %d starts",
	   said[0], said[1], said[2], said[3]);
	t = g_get_monotonic_time();
	engine_stop();
	OK(since(t) < .5, "a camera that works is let go at once: %.1f s", since(t));
	/* Told to stop, or after eight seconds, it gives up between one try and the next. */
	int now[2];
	OK(pipe(now) == 0 && write(now[1], "x", 1) == 1, "a pipe");
	GError *e = NULL;
	t = g_get_monotonic_time();
	OK(!source_open("v4l2:/dev/video77", 640, 480, now[0], &e) && since(t) < 5.5, "told to stop: %.1f s", since(t));
	g_clear_error(&e);
	t = g_get_monotonic_time();
	OK(!source_open("v4l2:/dev/video77", 640, 480, -1, &e) && since(t) < 13.5 && !strcmp(e->message, cam_silent()),
	   "gives up: %.1f s, %s", since(t), e ? e->message : "");
	g_clear_error(&e);
	close(now[0]);
	close(now[1]);
}

/* ---- Films (check film [WORDS]: only those with WORDS in their name): whatever one is waiting for when it's stopped, the
 * window isn't held, and it ends ---- */

static volatile enum { WELL, STUCK, FULL } disk;         /* what writing to a file does; STUCK: nothing, for eight seconds, once */

static gboolean no_room(int fd)
{
	struct stat s;
	if (!disk || fstat(fd, &s) || !S_ISREG(s.st_mode))
		return FALSE;
	if (disk == STUCK) {
		disk = WELL;
		g_usleep(8 * G_USEC_PER_SEC);
		return FALSE;
	}
	errno = ENOSPC;
	return TRUE;
}

ssize_t write(int fd, const void *b, size_t n) { return no_room(fd) ? -1 : syscall(SYS_write, fd, b, n); }
ssize_t writev(int fd, const struct iovec *v, int n) { return no_room(fd) ? -1 : syscall(SYS_writev, fd, v, n); }

static const char *filming;                     /* which film it is */
static int ended;
static char *why;

static void on_end(const char *error, gpointer u)
{
	(void)u;
	ended++;
	g_free(why);
	why = g_strdup(error);
}

static void hangs(int s)
{
	(void)s;
	static const char t[] = "FAIL: the window is held for good: ";
	if (syscall(SYS_write, 1, t, sizeof t - 1) < 0 || syscall(SYS_write, 1, filming, strlen(filming)) < 0 || syscall(SYS_write, 1, "\n", 1) < 0)
		_exit(2);
	_exit(1);
}

/* The main loop, as the window has it, for so long or until the film has ended; r: with thirty pictures a second */
static void go_on(Recorder *r, GBytes *jpeg, int ms)
{
	gint64 from = g_get_monotonic_time(), next = from;
	while (!ended && g_get_monotonic_time() - from < ms * (gint64)1000) {
		if (r && g_get_monotonic_time() >= next) {
			recorder_frame(r, jpeg);
			next += G_USEC_PER_SEC / 30;
		}
		if (!g_main_context_iteration(NULL, FALSE))
			g_usleep(2000);
	}
}

typedef struct {
	const char *name, *sound;       /* sound NULL: without */
	int first, silent;              /* ms: with pictures; then without any */
	int disk, more;                 /* what the disk does then, and ms with pictures again */
	gboolean stop;                  /* stopped, or only let go, as when the window goes */
	const char *says;
} Film;

static void film(const Film *f, const char *dir, GBytes *jpeg)
{
	g_autofree char *path = g_build_filename(dir, "film.mov", NULL);
	GError *e = NULL;
	filming = f->name;
	ended = 0;
	g_clear_pointer(&why, g_free);
	Recorder *r = recorder_new(path, 320, 240, 30, f->sound, on_end, NULL, &e);
	gboolean on = r && recorder_play(r, &e);
	OK(on, "%s: begins (%s)", f->name, e ? e->message : "?");
	g_clear_error(&e);
	if (!on) {
		recorder_free(r);
		return;
	}
	go_on(f->first ? r : NULL, jpeg, f->first);
	go_on(NULL, NULL, f->silent);
	disk = f->disk;
	go_on(f->more ? r : NULL, jpeg, f->more);
	alarm(60);
	gint64 t = g_get_monotonic_time();
	if (f->stop && !ended)
		recorder_stop(r);
	gint64 held = g_get_monotonic_time() - t;
	OK(held < 2 * G_USEC_PER_SEC, "%s: the window was held for %d ms", f->name, (int)(held / 1000));
	if (f->stop) {
		go_on(NULL, NULL, 30000);
		OK(ended == 1 && !g_strcmp0(why, f->says), "%s: ended %d times: %s", f->name, ended, why ? why : "(well)");
	}
	disk = WELL;
	recorder_free(r);
	alarm(0);
	char *d = NULL;
	gsize n = 0;
	if (f->stop && !f->says) {
		OK(g_file_get_contents(path, &d, &n, NULL) && memmem(d, n, "moov", 4) && memmem(d, n, "mhlrvide", 8) &&
		   !memmem(d, n, "mhlrsoun", 8) == !f->sound, "%s: a film of %d bytes, not all of it", f->name, (int)n);
		g_free(d);
	}
	unlink(path);
}

static void films(const char *only)
{
	static const char tone[] = "audiotestsrc is-live=true",
		mute[] = "appsrc is-live=true format=time caps=audio/x-raw,format=S16LE,rate=48000,channels=1,layout=interleaved";
	static const Film all_of[] = {
		{"to the end", tone, 1000, 0, WELL, 0, TRUE, NULL},
		{"without sound", NULL, 1000, 0, WELL, 0, TRUE, NULL},
		{"a camera that falls silent", tone, 500, 4500, WELL, 0, TRUE, NULL},
		{"silent for longer than there's room for sound", tone, 500, 12000, WELL, 0, TRUE, NULL},
		{"silent, then it goes on", tone, 500, 4500, WELL, 500, TRUE, NULL},
		{"silent, without sound", NULL, 500, 4500, WELL, 0, TRUE, NULL},
		{"no picture at all", tone, 0, 4500, WELL, 0, TRUE, "The camera sent no pictures."},
		{"a microphone that hears nothing", mute, 5000, 0, WELL, 0, TRUE, NULL},
		{"a disk that takes its time", tone, 500, 0, STUCK, 4000, TRUE, NULL},
		{"a disk that takes its time, without sound", NULL, 500, 0, STUCK, 4000, TRUE, NULL},
		{"a full disk", tone, 500, 0, FULL, 3000, TRUE, "The disk is full."},
		{"silent, and the window goes", tone, 500, 12000, WELL, 0, FALSE, NULL},
	};
	g_autofree char *dir = g_dir_make_tmp("g4-camera-XXXXXX", NULL);
	Pic p = {0};
	OK(dir && pic_size(&p, 320, 240), "a folder and a picture");
	for (int i = 0; i < 320 * 240; i++)
		p.px[i] = (guint32)i * 2654435761u;     /* (noise: some 60 KB) */
	gsize n = 0;
	guint8 *j = pic_to_jpeg(&p, 80, &n);
	g_autoptr(GBytes) jpeg = g_bytes_new_with_free_func(j, n, free, j);
	pic_free(&p);
	signal(SIGALRM, hangs);
	for (gsize i = 0; i < G_N_ELEMENTS(all_of); i++)
		if (!only || strstr(all_of[i].name, only))
			film(&all_of[i], dir, jpeg);
	/* Stopped, and let go before it could end */
	filming = "stopped, and the window goes at once";
	ended = 0;
	g_autofree char *path = g_build_filename(dir, "film.mov", NULL);
	Recorder *r = !only || strstr(filming, only) ? recorder_new(path, 320, 240, 30, tone, on_end, NULL, NULL) : NULL;
	if (r && recorder_play(r, NULL)) {
		go_on(r, jpeg, 500);
		go_on(NULL, NULL, 12000);
		alarm(60);
		recorder_stop(r);
	}
	recorder_free(r);
	alarm(0);
	OK(!ended, "%s: nothing more is said of it", filming);
	unlink(path);
	rmdir(dir);
	g_clear_pointer(&why, g_free);
}

int main(int argc, char **argv)
{
	if (argc > 1 && !strcmp(argv[1], "film")) {
		films(argc > 2 ? argv[2] : NULL);
		g_print("%d checks, %d failed (films)\n", all, bad);
		return bad != 0;
	}
	if (argc > 1 && !strcmp(argv[1], "stuck")) {
		stuck();
		g_print("%d checks, %d failed (a stuck camera)\n", all, bad);
		return bad != 0;
	}
	if (argc > 1 && !strcmp(argv[1], "fake")) {
		gboolean tight = g_getenv("FAKECAM_TIGHT") != NULL;
		fake("v4l2:/dev/video77", tight ? 320 : 640, tight ? 240 : 480, FALSE);
		fake("iidc:/dev/fw77", 640, 480, TRUE);
		g_print("%d checks, %d failed\n", all, bad);
		return bad != 0;
	}
	formats();
	jpegs();
	no_memory();
	effects();
	saving();
	shapes();
	g_print("%d checks, %d failed (%s-endian)\n", all, bad, G_BYTE_ORDER == G_BIG_ENDIAN ? "big" : "little");
	return bad != 0;
}
