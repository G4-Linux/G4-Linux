/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Thumbnails of videos, in the freedesktop.org cache that Files and Photos use
 * (~/.cache/thumbnails/normal and large, named by the MD5 of the file's URI, saying its
 * URI and time), so anything that shows thumbnails finds these too.
 *
 * Made one at a time by a helper, "g4-videos --thumbnail IN OUT SIZE" at the lowest
 * priority, so a file that makes a decoder fall over can't take the library with it:
 * a frame a tenth of the way in, by ffmpegthumbnailer where it's installed, else by mpv
 * itself (its software renderer, at the thumbnail's size). The helper also says how
 * long the video is and how big, for the library's cards. One that can't be made (sound
 * only, say) is noted in fail/g4-videos-2 and not tried again; one there wasn't time or room
 * for is left to the next time Videos opens. (fail/g4-videos-1 noted those too, for good.)
 */
#include "videos.h"

#include <glib/gstdio.h>
#include <mpv/client.h>
#include <mpv/render.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* The helper's exit: sound only, or not this time (a busy Mac, a full disk). */
enum { NO_PICTURE = 2, NOT_NOW = 3 };

void (*thumbs_ready)(const char *path);

static char *cache_root;
static GHashTable *mem;        /* "px:mtime:path" -> GdkPixbuf (a few, for the cards in view) */
static GQueue mem_order = G_QUEUE_INIT;
static GQueue todo = G_QUEUE_INIT;   /* paths to make */
static GHashTable *asked;      /* paths made or being made this run */
static gboolean making;

static const char *root(void)
{
	if (!cache_root)
		cache_root = g_build_filename(g_get_user_cache_dir(), "thumbnails", NULL);
	return cache_root;
}

char *thumbs_cache_file(const char *path, gboolean large)
{
	g_autofree char *uri = g_filename_to_uri(path, NULL, NULL);
	if (!uri)
		return NULL;
	g_autofree char *md5 = g_compute_checksum_for_string(G_CHECKSUM_MD5, uri, -1);
	g_autofree char *name = g_strconcat(md5, ".png", NULL);
	return g_build_filename(root(), large ? "large" : "normal", name, NULL);
}

static char *fail_file(const char *path)
{
	g_autofree char *uri = g_filename_to_uri(path, NULL, NULL);
	g_autofree char *md5 = g_compute_checksum_for_string(G_CHECKSUM_MD5, uri ? uri : path, -1);
	g_autofree char *name = g_strconcat(md5, ".png", NULL);
	return g_build_filename(root(), "fail", "g4-videos-2", name, NULL);
}

static GdkPixbuf *cached(const char *file, gint64 mtime)
{
	GdkPixbuf *pb = file ? gdk_pixbuf_new_from_file(file, NULL) : NULL;
	char mt[32];
	snprintf(mt, sizeof mt, "%" G_GINT64_FORMAT, mtime);
	if (pb && g_strcmp0(gdk_pixbuf_get_option(pb, "tEXt::Thumb::MTime"), mt))
		g_clear_object(&pb);
	return pb;
}

gboolean thumbs_save(GdkPixbuf *pb, const char *file, const char *uri, gint64 mtime)
{
	g_autofree char *dir = g_path_get_dirname(file);
	if (g_mkdir_with_parents(dir, 0700) < 0)
		return FALSE;
	char mt[32];
	snprintf(mt, sizeof mt, "%" G_GINT64_FORMAT, mtime);
	g_autofree char *tmp = g_strdup_printf("%s.g4v%u.tmp", file, (unsigned)getpid());
	gboolean ok = gdk_pixbuf_save(pb, tmp, "png", NULL, "tEXt::Thumb::URI", uri, "tEXt::Thumb::MTime", mt,
				      "tEXt::Software", "G4 Linux Videos", "compression", "1", NULL);
	if (ok) {
		g_chmod(tmp, 0600);
		ok = g_rename(tmp, file) == 0;
	}
	if (!ok)
		g_remove(tmp);
	return ok;
}

/* ---- Making them: the helper ---- */

static void next(void);

typedef struct {
	char *path;
	gint64 mtime;
} Make;

static void made(GObject *o, GAsyncResult *r, gpointer u)
{
	Make *m = u;
	g_autofree char *out = NULL;
	GError *err = NULL;
	gboolean ok = g_subprocess_communicate_utf8_finish(G_SUBPROCESS(o), r, &out, NULL, &err) &&
		      g_subprocess_get_if_exited(G_SUBPROCESS(o));
	int status = ok ? g_subprocess_get_exit_status(G_SUBPROCESS(o)) : -1;
	if (!ok && g_subprocess_get_if_signaled(G_SUBPROCESS(o))) {
		int sig = g_subprocess_get_term_sig(G_SUBPROCESS(o));
		if (sig == SIGTERM || sig == SIGKILL || sig == SIGHUP || sig == SIGINT)
			status = NOT_NOW;   /* (stopped from outside: the video isn't to blame) */
	}
	double dur = 0;
	int w = 0, h = 0, audio = 0;
	if (out) {
		char d[64] = "";
		if (sscanf(out, "%63s %d %d %d", d, &w, &h, &audio) == 4) {
			dur = g_ascii_strtod(d, NULL);
			store_set_info(m->path, dur, w, h, audio);
		}
	}
	if (status != 0 && status != NOT_NOW) {
		/* None to be had: noted, so it isn't tried again until the file changes. */
		g_autofree char *ff = fail_file(m->path);
		g_autofree char *uri = g_filename_to_uri(m->path, NULL, NULL);
		GdkPixbuf *one = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, 1, 1);
		gdk_pixbuf_fill(one, 0);
		thumbs_save(one, ff, uri ? uri : m->path, m->mtime);
		g_object_unref(one);
	}
	g_clear_error(&err);
	if (thumbs_ready)
		thumbs_ready(m->path);
	g_free(m->path);
	g_free(m);
	making = FALSE;
	next();
}

static void next(void)
{
	if (making)
		return;
	Make *m = g_queue_pop_head(&todo);
	if (!m) {
		store_save();
		if (g_getenv("G4_VIDEOS_TEST"))
			g_printerr("g4-videos: thumbnails done\n");
		return;
	}
	g_autofree char *large = thumbs_cache_file(m->path, TRUE);
	g_autofree char *self = g_file_read_link("/proc/self/exe", NULL);
	const char *argv[] = {"nice", "-n", "19", self ? self : "g4-videos", "--thumbnail", m->path, large, "256", NULL};
	GError *err = NULL;
	GSubprocess *p = g_subprocess_newv(argv, G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE, &err);
	if (!p) {
		g_clear_error(&err);
		g_free(m->path);
		g_free(m);
		next();
		return;
	}
	making = TRUE;
	g_subprocess_communicate_utf8_async(p, NULL, NULL, made, m);
	g_object_unref(p);
}

static void ask(const char *path, gint64 mtime)
{
	if (g_hash_table_contains(asked, path))
		return;
	g_hash_table_add(asked, g_strdup(path));
	Make *m = g_new0(Make, 1);
	m->path = g_strdup(path);
	m->mtime = mtime;
	g_queue_push_tail(&todo, m);
	next();
}

/* ---- The library's side ---- */

GdkPixbuf *thumbs_get(const char *path, gint64 mtime, int px)
{
	g_autofree char *key = g_strdup_printf("%d:%" G_GINT64_FORMAT ":%s", px, mtime, path);
	GdkPixbuf *pb = g_hash_table_lookup(mem, key);
	if (pb)
		return pb;
	g_autofree char *file = thumbs_cache_file(path, px > 128);
	pb = cached(file, mtime);
	if (!pb && px > 128) {
		g_autofree char *small = thumbs_cache_file(path, FALSE);
		pb = cached(small, mtime);
	}
	if (!pb) {
		g_autofree char *ff = fail_file(path);
		GdkPixbuf *f = cached(ff, mtime);
		if (f) {
			g_object_unref(f);
			return NULL;   /* none to be had */
		}
		ask(path, mtime);
		return NULL;
	}
	int w = gdk_pixbuf_get_width(pb), h = gdk_pixbuf_get_height(pb);
	if (w > px) {
		GdkPixbuf *s = gdk_pixbuf_scale_simple(pb, px, MAX(1, h * px / w), GDK_INTERP_BILINEAR);
		g_object_unref(pb);
		pb = s;
	}
	g_hash_table_insert(mem, g_strdup(key), pb);
	g_queue_push_tail(&mem_order, g_strdup(key));
	while (mem_order.length > 80) {
		char *old = g_queue_pop_head(&mem_order);
		g_hash_table_remove(mem, old);
		g_free(old);
	}
	return pb;
}

/* Made, if it isn't yet (for a card not in view): one at a time, at the lowest priority. */
void thumbs_want(const char *path, gint64 mtime)
{
	g_autofree char *large = thumbs_cache_file(path, TRUE), *ff = fail_file(path);
	GStatBuf st;
	/* (there and no older than the video: taken as right without reading it) */
	if ((large && g_stat(large, &st) == 0 && (gint64)st.st_mtime >= mtime) || (ff && g_stat(ff, &st) == 0 && (gint64)st.st_mtime >= mtime))
		return;
	ask(path, mtime);
}

void thumbs_init(void)
{
	mem = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_object_unref);
	asked = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
}

/* ---- The helper itself: g4-videos --thumbnail IN OUT SIZE ---- */

static GdkPixbuf *by_ffmpegthumbnailer(const char *in, int size)
{
	g_autofree char *prog = g_find_program_in_path("ffmpegthumbnailer");
	if (!prog)
		return NULL;
	g_autofree char *tmpdir = g_dir_make_tmp("g4-videos-XXXXXX", NULL);
	if (!tmpdir)
		return NULL;
	g_autofree char *out = g_build_filename(tmpdir, "frame.png", NULL);
	g_autofree char *s = g_strdup_printf("%d", size);
	const char *argv[] = {prog, "-i", in, "-o", out, "-s", s, "-t", "10", "-c", "png", NULL};
	int status = -1;
	GdkPixbuf *pb = NULL;
	if (g_spawn_sync(NULL, (char **)argv, NULL, G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, NULL, NULL,
			 &status, NULL) && g_spawn_check_wait_status(status, NULL))
		pb = gdk_pixbuf_new_from_file(out, NULL);
	g_remove(out);   /* (its own scratch file) */
	g_rmdir(tmpdir);
	return pb;
}

/* Whether mpv has shown a picture: that one stays, and can be drawn from then on. (MPV_RENDER_UPDATE_FRAME is there for a fifth
 * of a second after a new one; this helper can wait longer than that for the processor, and it's the only one there'll be.) */
static gboolean has_picture(mpv_handle *m)
{
	int is = 0;
	return mpv_get_property(m, "vo-configured", MPV_FORMAT_FLAG, &is) >= 0 && is;
}

int thumbnail_main(const char *in, const char *out, int size)
{
	mpv_handle *m = mpv_create();
	if (!m)
		return 1;
	const char *opts[][2] = {
		{"config", "no"}, {"load-scripts", "no"}, {"ytdl", "no"}, {"terminal", "no"}, {"osd-level", "0"},
		{"vo", "libmpv"}, {"ao", "null"}, {"sid", "no"}, {"hwdec", "no"}, {"pause", "yes"},
		{"keep-open", "yes"}, {"hr-seek", "no"}, {"vd-lavc-threads", "1"}, {"sw-fast", "yes"},
		{"sws-scaler", "fast-bilinear"}, {"sws-allow-zimg", "no"}, {"audio-display", "no"}, {"start", "10%"},
		{"video-timing-offset", "0"},
		{"access-references", "no"},   /* (a list of addresses that's called a video: nobody has asked to go there) */
	};
	for (guint i = 0; i < G_N_ELEMENTS(opts); i++)
		mpv_set_option_string(m, opts[i][0], opts[i][1]);
	if (mpv_initialize(m) < 0)
		return 1;
	mpv_render_param cp[] = {{MPV_RENDER_PARAM_API_TYPE, (void *)MPV_RENDER_API_TYPE_SW}, {0, NULL}};
	mpv_render_context *rc = NULL;
	if (mpv_render_context_create(&rc, m, cp) < 0) {
		mpv_terminate_destroy(m);
		return 1;
	}
	const char *cmd[] = {"loadfile", in, NULL};
	mpv_command(m, cmd);
	/* 30 s of the processor's time, not the clock's: on a busy Mac, or from a slow disk, the
	 * first frame can be long in coming. */
	gint64 until = g_get_monotonic_time() + 180 * G_USEC_PER_SEC;
	double dur = 0;
	gint64 w = 0, h = 0;
	g_autofree char *ft = g_find_program_in_path("ffmpegthumbnailer");
	gboolean audio = FALSE, loaded = FALSE, restarted = FALSE, from_start = FALSE, ffmpegthumb = ft != NULL;
	GdkPixbuf *pb = NULL;
	int result = 1, waits = 0;
	while (clock() / CLOCKS_PER_SEC < 30) {
		if (g_get_monotonic_time() > until) {
			result = NOT_NOW;
			break;
		}
		mpv_event *ev = mpv_wait_event(m, 0.05);
		if (ev->event_id == MPV_EVENT_FILE_LOADED) {
			loaded = TRUE;
			mpv_get_property(m, "duration", MPV_FORMAT_DOUBLE, &dur);
			mpv_get_property(m, "dwidth", MPV_FORMAT_INT64, &w);
			mpv_get_property(m, "dheight", MPV_FORMAT_INT64, &h);
			char *vid = mpv_get_property_string(m, "vid");
			audio = !vid || !strcmp(vid, "no");
			mpv_free(vid);
			if (audio || ffmpegthumb)
				break;
		} else if (ev->event_id == MPV_EVENT_PLAYBACK_RESTART) {
			restarted = TRUE;
			waits = 0;
		} else if (ev->event_id == MPV_EVENT_NONE && restarted && ++waits > 60) {
			/* Playback is under way (or at the end of the file: mpv waits there, and says no more), and the
			 * picture it starts with is ready by then. There's none: the file is cut short, or damaged. Opened
			 * afresh, then, for its beginning (looking for that in the open file can end up past the one whole
			 * picture there is); and failing that, there's none to be had. */
			if (from_start || mpv_set_property_string(m, "start", "none") < 0 || mpv_command(m, cmd) < 0)
				break;
			from_start = TRUE;
			restarted = FALSE;
		} else if (ev->event_id == MPV_EVENT_END_FILE) {
			/* (stopped: that's the one opened afresh, above. Any other end is the end: nothing more comes.) */
			mpv_event_end_file *f = ev->data;
			if (f->reason != MPV_END_FILE_REASON_STOP)
				break;
		} else if (ev->event_id == MPV_EVENT_VIDEO_RECONFIG) {
			mpv_get_property(m, "dwidth", MPV_FORMAT_INT64, &w);
			mpv_get_property(m, "dheight", MPV_FORMAT_INT64, &h);
		}
		if (loaded && restarted && w > 0 && h > 0 && has_picture(m)) {
			/* The frame, at the thumbnail's size: "rgb0" is red first in memory whatever
			 * the processor, so it goes straight into a pixbuf's order. */
			int tw = w >= h ? size : (int)(size * w / h), th = w >= h ? (int)(size * h / w) : size;
			tw = MAX(2, tw & ~1);
			th = MAX(2, th & ~1);
			size_t stride = ((size_t)tw * 4 + 63) & ~(size_t)63;
			guint8 *buf = g_malloc(stride * th);
			int sz[2] = {tw, th};
			mpv_render_param rp[] = {{MPV_RENDER_PARAM_SW_SIZE, sz}, {MPV_RENDER_PARAM_SW_FORMAT, (void *)"rgb0"},
						 {MPV_RENDER_PARAM_SW_STRIDE, &stride}, {MPV_RENDER_PARAM_SW_POINTER, buf}, {0, NULL}};
			if (mpv_render_context_render(rc, rp) >= 0) {
				pb = gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, tw, th);
				guchar *px = gdk_pixbuf_get_pixels(pb);
				int rs = gdk_pixbuf_get_rowstride(pb);
				for (int y = 0; y < th; y++)
					for (int x = 0; x < tw; x++)
						memcpy(px + y * rs + x * 3, buf + y * stride + x * 4, 3);
			}
			g_free(buf);
			break;
		}
	}
	mpv_render_context_free(rc);
	mpv_terminate_destroy(m);
	if (loaded && !audio && !pb)
		pb = by_ffmpegthumbnailer(in, size);
	if (loaded)
		printf("%.3f %d %d %d\n", dur, (int)w, (int)h, audio);
	if (pb) {
		GStatBuf st;
		g_autofree char *uri = g_filename_to_uri(in, NULL, NULL);
		if (uri && g_stat(in, &st) == 0) {
			int pw = gdk_pixbuf_get_width(pb), ph = gdk_pixbuf_get_height(pb);
			gboolean ok = thumbs_save(pb, out, uri, (gint64)st.st_mtime);
			/* ...and the normal size, from it. */
			double k = 128.0 / MAX(pw, ph);
			GdkPixbuf *small = gdk_pixbuf_scale_simple(pb, MAX(1, (int)(pw * k)), MAX(1, (int)(ph * k)), GDK_INTERP_BILINEAR);
			g_autofree char *nf = thumbs_cache_file(in, FALSE);
			if (small && nf)
				thumbs_save(small, nf, uri, (gint64)st.st_mtime);
			g_clear_object(&small);
			result = ok ? 0 : NOT_NOW;
		}
		g_object_unref(pb);
	}
	return audio ? NO_PICTURE : result;
}
