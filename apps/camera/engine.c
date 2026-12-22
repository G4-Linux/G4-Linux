/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The camera's thread: waits for a picture, turns it into pixels, puts on the mirror and the
 * effect, and hands the window one its own size. The window gets a new picture only once it
 * has drawn the last, so a slow Mac shows fewer rather than later ones. Nothing runs while
 * the camera is off.
 *
 * A broken camera can hold its thread in the kernel for many seconds. The window doesn't wait
 * for that: each time the camera is put on is a Run of its own, which belongs to its thread as
 * much as to the window, and what one that was given up still says is dropped. */
#include "camera.h"

#include <errno.h>
#include <poll.h>
#include <stdlib.h>
#include <sys/eventfd.h>
#include <unistd.h>
#include "g4tr.h"

#define PATIENCE (2 * G_USEC_PER_SEC)   /* how long the window waits for a camera to be let go */

typedef struct {
	int refs;                       /* (atomic) */
	char *id;
	int wake;                       /* an eventfd: stop */
	/* Under the lock: */
	gboolean photo, waiting;
	gboolean over;                  /* the camera is let go */
	Recorder *rec;
	int shown, read;
	gint64 spent;
} Run;

static GMutex lock;
static GCond let_go;
static Run *now;                        /* the one whose pictures are shown (the main loop's) */
static EngineCalls calls;
static struct {
	int w, h;
	Fx fx;
	gboolean mirror, grid;
} want;                                 /* (under the lock) */
static int threads;                     /* how many have a camera, or are still stuck in one (atomic) */

typedef struct {
	Run *run;
	cairo_surface_t *surface;
	Pic *photo;
	char *why;
	Shape shape;
	int what;                       /* 0 a picture, 1 a photo, 2 stopped, 3 started */
} Word;

static Run *run_ref(Run *r)
{
	g_atomic_int_inc(&r->refs);
	return r;
}

static void run_unref(Run *r)
{
	if (!g_atomic_int_dec_and_test(&r->refs))
		return;
	if (r->wake >= 0)
		close(r->wake);
	g_free(r->id);
	g_free(r);
}

static gboolean say(gpointer u)
{
	Word *m = u;
	if (m->run == now) {
		switch (m->what) {
		case 0:
			calls.picture(m->surface, calls.data);
			g_mutex_lock(&lock);
			m->run->waiting = FALSE;
			m->run->shown++;
			g_mutex_unlock(&lock);
			break;
		case 1:
			calls.photo(m->photo, calls.data);
			m->photo = NULL;
			break;
		case 2: calls.stopped(m->why, calls.data); break;
		default: calls.started(&m->shape, calls.data);
		}
	}
	if (m->surface)
		cairo_surface_destroy(m->surface);
	if (m->photo) {
		pic_free(m->photo);
		g_free(m->photo);
	}
	g_free(m->why);
	run_unref(m->run);
	g_free(m);
	return G_SOURCE_REMOVE;
}

static void tell(Run *r, Word m)
{
	m.run = run_ref(r);
	Word *w = g_memdup2(&m, sizeof m);
	/* (after GTK has drawn: pictures never hold up the buttons) */
	g_idle_add_full(m.what ? G_PRIORITY_DEFAULT : G_PRIORITY_DEFAULT_IDLE, say, w, NULL);
}

/* The effects' tiles, three by three, in a w by h picture. */
void grid_tile(int i, int w, int h, GdkRectangle *r)
{
	int gap = 6, x0 = i % 3, y0 = i / 3;
	int tw = MAX(1, (w - 4 * gap) / 3), th = MAX(1, (h - 4 * gap) / 3);
	*r = (GdkRectangle){gap + x0 * (tw + gap), gap + y0 * (th + gap), tw, th};
}

/* The largest w by h of the picture's shape that fits. */
static void fit(const Pic *p, int w, int h, int *ow, int *oh)
{
	if ((gint64)w * p->h > (gint64)h * p->w) {
		*oh = h;
		*ow = MAX(1, (int)((gint64)h * p->w / p->h));
	} else {
		*ow = w;
		*oh = MAX(1, (int)((gint64)w * p->h / p->w));
	}
}

static cairo_surface_t *surface_for(Pic *view, int w, int h)
{
	cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, w, h);
	if (cairo_surface_status(s) != CAIRO_STATUS_SUCCESS || cairo_image_surface_get_stride(s) != w * 4) {
		cairo_surface_destroy(s);
		return NULL;
	}
	cairo_surface_flush(s);
	*view = (Pic){w, h, (guint32 *)(void *)cairo_image_surface_get_data(s), 0};
	return s;
}

static cairo_surface_t *draw_view(const Pic *p, int vw, int vh, gboolean grid)
{
	Pic view;
	cairo_surface_t *s;
	if (grid) {
		if (!(s = surface_for(&view, vw, vh)))
			return NULL;
		for (int i = 0; i < FX_COUNT; i++) {
			GdkRectangle r;
			Pic t = {0};
			int w, h;
			grid_tile(i, vw, vh, &r);
			fit(p, r.width, r.height, &w, &h);
			if (pic_size(&t, w, h)) {
				pic_scale(p, &t, 0, 0, w, h);
				fx_apply(&t, (Fx)i);
				pic_scale(&t, &view, r.x + (r.width - w) / 2, r.y + (r.height - h) / 2, w, h);
			}
			pic_free(&t);
		}
	} else {
		int w, h;
		fit(p, vw, vh, &w, &h);
		if (!(s = surface_for(&view, w, h)))
			return NULL;
		pic_scale(p, &view, 0, 0, w, h);
	}
	cairo_surface_mark_dirty(s);
	return s;
}

static void watch(Run *run)
{
	GError *e = NULL;
	Source *src = source_open(run->id, 640, 480, run->wake, &e);
	if (!src) {
		/* (busy: with our own last try, perhaps, still stuck in it) */
		gboolean ours = g_atomic_int_get(&threads) > 1 && g_error_matches(e, G_IO_ERROR, G_IO_ERROR_BUSY);
		tell(run, (Word){.what = 2, .why = g_strdup(ours ? cam_silent() : e->message)});
		g_error_free(e);
		return;
	}
	tell(run, (Word){.what = 3, .shape = src->shape});
	Pic pic = {0};
	gint64 last = g_get_monotonic_time();
	const char *why = NULL;
	for (;;) {
		struct pollfd p[2] = {{run->wake, POLLIN, 0}, {src->fd, POLLIN, 0}};
		int r = poll(p, 2, 1000);
		if (p[0].revents)
			break;
		const guint8 *data = NULL;
		gsize len = 0;
		int got = r > 0 ? src->frame(src, &data, &len) : 0;
		gint64 when = g_get_monotonic_time();
		if (got < 0 || (!got && r > 0 && (p[1].revents & (POLLHUP | POLLNVAL)))) {
			why = _("The camera was unplugged.");
			break;
		}
		if (!got) {
			if (when - last > 6 * G_USEC_PER_SEC) {
				why = _("The camera isn’t sending a picture. Unplug it, and plug it in again.");
				break;
			}
			if (r > 0 && (p[1].revents & POLLERR))
				g_usleep(20000);        /* (nothing to read, yet it won't wait) */
			continue;
		}
		g_mutex_lock(&lock);
		int vw = want.w, vh = want.h;
		Fx fx = want.fx;
		gboolean mirror = want.mirror, grid = want.grid, photo = run->photo, view = !run->waiting && vw > 0 && vh > 0;
		gboolean rec = run->rec != NULL;
		g_mutex_unlock(&lock);
		gboolean plain = !mirror && fx == FX_NONE;
		GBytes *jpeg = NULL;
		if (rec && plain && src->shape.pix == PIX_JPEG)
			jpeg = jpeg_with_tables(data, len);     /* the camera's own, not made again */
		gboolean ok = TRUE;
		if (view || photo || (rec && !jpeg))
			ok = pix_to_pic(src->shape.pix, data, len, src->shape.w, src->shape.h, src->shape.stride, &pic);
		else
			ok = FALSE;
		src->done(src);
		if (ok || jpeg)
			last = when;
		if (ok) {
			if (mirror)
				pic_mirror(&pic);
			if (!grid)
				fx_apply(&pic, fx);
			if (rec && !jpeg) {
				gsize n;
				guint8 *j = pic_to_jpeg(&pic, 80, &n);
				if (j)
					jpeg = g_bytes_new_with_free_func(j, n, free, j);
			}
			if (photo && !grid) {
				Pic *copy = g_new0(Pic, 1);
				pic_copy(copy, &pic);
				g_mutex_lock(&lock);
				run->photo = FALSE;
				g_mutex_unlock(&lock);
				tell(run, (Word){.what = 1, .photo = copy});
			}
			cairo_surface_t *s = view ? draw_view(&pic, vw, vh, grid) : NULL;
			if (s) {
				g_mutex_lock(&lock);
				run->waiting = TRUE;
				g_mutex_unlock(&lock);
				tell(run, (Word){.what = 0, .surface = s});
			}
		} else if (!view && !photo && !(rec && !jpeg)) {
			last = when;            /* (it's sending; the window is only busy) */
		}
		if (jpeg) {
			g_mutex_lock(&lock);
			if (run->rec)
				recorder_frame(run->rec, jpeg);
			g_mutex_unlock(&lock);
			g_bytes_unref(jpeg);
		}
		g_mutex_lock(&lock);
		run->read++;
		run->spent += g_get_monotonic_time() - when;
		g_mutex_unlock(&lock);
	}
	src->close(src);
	pic_free(&pic);
	if (why)
		tell(run, (Word){.what = 2, .why = g_strdup(why)});
}

static gpointer thread(gpointer u)
{
	Run *run = u;
	g_atomic_int_inc(&threads);
	watch(run);
	g_atomic_int_add(&threads, -1);
	g_mutex_lock(&lock);
	run->over = TRUE;
	g_cond_broadcast(&let_go);
	g_mutex_unlock(&lock);
	run_unref(run);
	return NULL;
}

void engine_start(const char *id, const EngineCalls *c)
{
	engine_stop();
	calls = *c;
	now = g_new0(Run, 1);
	now->refs = 1;
	now->id = g_strdup(id);
	now->wake = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
	if (now->wake < 0) {            /* (a camera that can't be told to stop isn't put on) */
		now->over = TRUE;
		tell(now, (Word){.what = 2, .why = g_strdup(g_strerror(errno))});
		return;
	}
	g_thread_unref(g_thread_new("camera", thread, run_ref(now)));
}

void engine_stop(void)
{
	if (!now)
		return;
	Run *r = g_steal_pointer(&now);
	guint64 one = 1;
	gint64 until = g_get_monotonic_time() + PATIENCE;
	g_mutex_lock(&lock);
	if (!r->over && write(r->wake, &one, sizeof one) < 0)
		g_warning("the camera's thread couldn't be told to stop");
	r->rec = NULL;
	while (!r->over && g_cond_wait_until(&let_go, &lock, until))
		;
	g_mutex_unlock(&lock);
	run_unref(r);
}

gboolean engine_running(void) { return now != NULL; }

#define LOCKED(x) do { g_mutex_lock(&lock); x; g_mutex_unlock(&lock); } while (0)

void engine_view(int w, int h) { LOCKED(want.w = MIN(w, MAX_SIDE); want.h = MIN(h, MAX_SIDE)); }
void engine_look(Fx fx, gboolean mirror, gboolean grid) { LOCKED(want.fx = fx; want.mirror = mirror; want.grid = grid); }
void engine_photo(void) { LOCKED(if (now) now->photo = TRUE); }
void engine_record(Recorder *r) { LOCKED(if (now) now->rec = r); }

void engine_figures(int *shown, int *read_, double *ms)
{
	*shown = *read_ = 0;
	*ms = 0;
	LOCKED(if (now) {
		*shown = now->shown;
		*read_ = now->read;
		*ms = now->read ? now->spent / 1000.0 / now->read : 0;
	});
}
