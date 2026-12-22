/* SPDX-License-Identifier: GPL-2.0-or-later */
/* What a picture costs, by steps: is a G4 quick enough to show, and to film? No window, no
 * camera. tests/bench [SECONDS-A-STEP]; with a folder too, videos are made in it (and
 * removed) from a drawn picture and a tone. A third word does only one part of it: steps,
 * live or film. */
#include "../camera.h"

#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>

static double secs = 1;
static double cpu(void)
{
	struct rusage r;
	getrusage(RUSAGE_SELF, &r);
	return (double)r.ru_utime.tv_sec + (double)r.ru_stime.tv_sec + (double)(r.ru_utime.tv_usec + r.ru_stime.tv_usec) / 1e6;
}

#define TIME(what, code) do { \
	int times_ = 0; double from_ = cpu(), t_; \
	do { code; times_++; } while ((t_ = cpu() - from_) < secs); \
	g_print("%-44s %7.2f ms   %6.1f a second\n", what, t_ * 1000 / times_, times_ / t_); } while (0)
#define MUST(x) do { if (!(x)) g_error("didn't work: %s", #x); } while (0)

/* A video as the app makes one: camera's thread, window's size, file. */
static GMainLoop *loop;
static Recorder *rec;
static void on_picture(cairo_surface_t *s, gpointer u) { (void)s; (void)u; }
static void on_photo(Pic *p, gpointer u) { (void)u; pic_free(p); g_free(p); }
static void on_stopped(const char *why, gpointer u) { (void)u; g_error("stopped: %s", why); }
static void on_started(const Shape *s, gpointer u) { (void)s; (void)u; }
static void on_done(const char *error, gpointer u)
{
	(void)u;
	if (error)
		g_print("  the video failed: %s\n", error);
	g_main_loop_quit(loop);
}
static gboolean on_time(gpointer u) { (void)u; g_main_loop_quit(loop); return G_SOURCE_REMOVE; }

static void film(const char *what, const char *cam, gboolean mirror, Fx fx, const char *dir)
{
	EngineCalls calls = {on_picture, on_photo, on_stopped, on_started, NULL};
	g_autofree char *path = dir ? g_build_filename(dir, "bench.mov", NULL) : NULL;
	GError *e = NULL;
	engine_view(640, 480);
	engine_look(fx, mirror, FALSE);
	gint64 from = g_get_monotonic_time();
	if (path) {
		rec = recorder_new(path, 640, 480, 30, "audiotestsrc is-live=true", on_done, NULL, &e);
		if (rec && !recorder_play(rec, &e))
			g_clear_pointer(&rec, recorder_free);
		if (!rec)
			g_error("no video: %s", e->message);
		g_print("(starting a video: %.1f s) ", (double)(g_get_monotonic_time() - from) / 1e6);
	}
	double a = cpu();
	from = g_get_monotonic_time();
	engine_start(cam, &calls);
	engine_record(rec);
	g_timeout_add((guint)(secs * 8000), on_time, NULL);
	g_main_loop_run(loop);
	double t = (double)(g_get_monotonic_time() - from) / 1e6, c = cpu() - a;
	int shown, got;
	double ms;
	engine_figures(&shown, &got, &ms);
	engine_record(NULL);
	engine_stop();
	g_print("%-44s %5.1f taken, %5.1f shown a second, %3.0f%% of the processor", what, got / t, shown / t, c * 100 / t);
	if (rec) {
		recorder_stop(rec);
		g_main_loop_run(loop);
		recorder_free(rec);
		rec = NULL;
		g_autofree char *d = NULL;
		gsize n = 0;
		g_file_get_contents(path, &d, &n, NULL);
		g_print(", %.1f MB a second", (double)n / 1e6 / t);
		if (!g_getenv("BENCH_KEEP"))
			remove(path);
	}
	g_print("\n");
}

int main(int argc, char **argv)
{
	const char *part = argc > 3 ? argv[3] : "";
	gboolean steps = !*part || !strcmp(part, "steps"), live = !*part || !strcmp(part, "live");
	if (argc > 1)
		secs = CLAMP(atof(argv[1]), .05, 10);
	Pic p = {0}, q = {0}, o = {0};
	pic_size(&p, 640, 480);
	GRand *r = g_rand_new_with_seed(1);
	for (int y = 0; y < 480; y++)           /* (a picture as busy as a room: soft shapes and a little noise) */
		for (int x = 0; x < 640; x++) {
			int v = (x * y / 900 + (x ^ y) / 4) % 200 + g_rand_int_range(r, 0, 12);
			p.px[y * 640 + x] = (guint32)v << 16 | (guint32)(255 - v) << 8 | (guint32)((x + y) & 255);
		}
	g_rand_free(r);
	if (!steps)
		goto films;
	gsize n;
	guint8 *j = pic_to_jpeg(&p, 80, &n), *y = g_malloc(640 * 480 * 2);
	for (int i = 0; i < 640 * 480 * 2; i++)
		y[i] = (guint8)(i * 7);
	MUST(j);
	g_print("640 by 480; JPEG of %d KB\n", (int)(n / 1024));
	TIME("YUYV to pixels", MUST(pix_to_pic(PIX_YUYV, y, 640 * 480 * 2, 640, 480, 1280, &q)));
	TIME("YUV 4:1:1 to pixels (FireWire)", MUST(pix_to_pic(PIX_YUV411, y, 640 * 480 * 2, 640, 480, 960, &q)));
	TIME("Bayer to pixels", MUST(pix_to_pic(PIX_BGGR, y, 640 * 480 * 2, 640, 480, 640, &q)));
	TIME("JPEG to pixels", MUST(pix_to_pic(PIX_JPEG, j, n, 0, 0, 0, &q)));
	TIME("pixels to JPEG, quality 80 (filming)", { gsize m; free(pic_to_jpeg(&p, 80, &m)); });
	TIME("pixels to JPEG, quality 92 (a photo)", { gsize m; free(pic_to_jpeg(&p, 92, &m)); });
	TIME("mirror", pic_mirror(&q));
	for (int f = 1; f < FX_COUNT; f++) {
		g_autofree char *s = g_strdup_printf("effect: %s", fx_name((Fx)f));
		TIME(s, fx_apply(&q, (Fx)f));
	}
	pic_size(&o, 1024, 640);
	TIME("to the window, the same size", pic_scale(&p, &o, 0, 0, 640, 480));
	TIME("to the window, 853 by 640", pic_scale(&p, &o, 0, 0, 853, 640));
	pic_size(&o, 640, 480);
	TIME("the effects' nine tiles", for (int i = 0; i < 9; i++) { Pic t = {0}; pic_size(&t, 205, 154); pic_scale(&p, &t, 0, 0, 205, 154); fx_apply(&t, (Fx)i); pic_scale(&t, &o, 0, 0, 205, 154); pic_free(&t); });
films:
	loop = g_main_loop_new(NULL, FALSE);
	if (live) {
		film("live, plain camera, mirrored", "pattern:yuyv:640x480@30", TRUE, FX_NONE, NULL);
		film("live, JPEG camera, mirrored", "pattern:jpeg:640x480@30", TRUE, FX_NONE, NULL);
		film("live, JPEG camera, mirrored, Vivid", "pattern:jpeg:640x480@30", TRUE, FX_VIVID, NULL);
	}
	if (argc > 2 && (!*part || !strcmp(part, "film"))) {
		film("filming, plain camera, mirrored", "pattern:yuyv:640x480@30", TRUE, FX_NONE, argv[2]);
		film("filming, JPEG camera, as it comes", "pattern:jpeg:640x480@30", FALSE, FX_NONE, argv[2]);
		film("filming, JPEG camera, mirrored", "pattern:jpeg:640x480@30", TRUE, FX_NONE, argv[2]);
	}
	return 0;
}
