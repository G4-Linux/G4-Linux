/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Playing an episode, from its download or straight from its server: GStreamer's playbin made as Music makes it
 * (g4audio.h), with scaletempo in the way of the sound, which plays it faster or slower at the same pitch (and
 * does nothing at 1x). The place is written down every quarter of a minute while it plays, and whenever it
 * stops, so it goes on from there next time, a few seconds back.
 *
 * Timers run only while something plays: one a second for the time shown, while the window can be seen; one
 * each 15 seconds for the place. The sleep timer is one timer, for when it ends.
 */
#include "podcasts.h"
#include "g4audio.h"
#include "g4mpris.h"
#include "g4tr.h"

Episode *playing;
gboolean player_on, player_paused, player_waiting;

static GstElement *bin;
static double volume_ = 0.6, rate_ = 1.0;
static double go_to;                     /* where to begin, once it can */
static double last_pos, last_len;        /* as last known (a query fails while it starts) */
static gboolean ready;                   /* it has begun: seeks can be made */
static gboolean local;
static guint keep_timer, tick_timer, sleep_timer;
static gint64 sleep_at;                  /* monotonic; SLEEP_END */
static GPtrArray *chapters;
static int tried;                        /* a file that couldn't be played, then the address */

static void announce(void)
{
	window_playing_changed();
	g4_mpris_changed();
}

static void show_free_playing(void)
{
	g_clear_pointer(&playing, episode_free_);
	g_clear_pointer(&chapters, g_ptr_array_unref);
}

/* ---- Where it is ---- */

gboolean player_position(double *pos, double *len)
{
	*pos = last_pos;
	*len = last_len;
	if (!playing)
		return FALSE;
	double p, l;
	if (ready && player_on && g4_audio_position(bin, &p, &l)) {
		last_pos = p;
		if (l > 0)
			last_len = l;
	}
	*pos = last_pos;
	*len = last_len;
	return TRUE;
}

static void keep_place(void)
{
	double p, l;
	if (!playing || !ready || !player_position(&p, &l))
		return;
	/* (all but the last few seconds is played: the end is often only music) */
	if (l > 60 && l - p < 15) {
		store_set_played(db, playing->id, TRUE);
	} else if (p > 5) {
		store_set_place(db, playing->id, p, l > 0 ? (int)(l + 0.5) : 0);
	}
}

static gboolean on_keep(gpointer u)
{
	(void)u;
	keep_place();
	return G_SOURCE_CONTINUE;
}

static gboolean on_tick(gpointer u)
{
	(void)u;
	if (!window_seen()) {
		tick_timer = 0;
		return G_SOURCE_REMOVE;
	}
	window_tick();
	return G_SOURCE_CONTINUE;
}

/* The timers that should run now, and no others (also called when the window comes into sight) */
static void timers(void)
{
	gboolean run = player_on && !player_paused && playing;
	if (run && !keep_timer)
		keep_timer = g_timeout_add_seconds(15, on_keep, NULL);
	else if (!run && keep_timer)
		g_source_remove(keep_timer), keep_timer = 0;
	gboolean show = run && window_seen();
	if (show && !tick_timer)
		tick_timer = g_timeout_add_seconds(1, on_tick, NULL);
	else if (!show && tick_timer)
		g_source_remove(tick_timer), tick_timer = 0;
}

void player_library_changed(void)
{
	timers();
	if (!playing)
		return;
	Episode *e = store_episode(db, playing->id);
	if (!e) {
		player_stop();                   /* (its show was removed) */
		return;
	}
	episode_free_(playing);
	playing = e;
}

/* ---- Chapters ---- */

GPtrArray *player_chapters(void)
{
	return chapters && chapters->len ? chapters : NULL;
}

int player_chapter(void)
{
	double p, l;
	if (!player_chapters() || !player_position(&p, &l))
		return -1;
	int now = -1;
	for (guint i = 0; i < chapters->len; i++)
		if (((Chapter *)chapters->pdata[i])->at <= p + 0.5)
			now = (int)i;
	return now;
}

void player_chapter_step(int by)
{
	int c = player_chapter();
	double p, l;
	if (!player_chapters() || !player_position(&p, &l))
		return;
	/* (back: to this one's beginning first, if it's well under way) */
	if (by < 0 && c >= 0 && p - ((Chapter *)chapters->pdata[c])->at > 4)
		by = 0;
	c = CLAMP(c + by, 0, (int)chapters->len - 1);
	player_seek(((Chapter *)chapters->pdata[c])->at);
}

static void set_chapters(const char *text)
{
	g_clear_pointer(&chapters, g_ptr_array_unref);
	chapters = chapters_from_text(text);
	announce();
}

static void on_chapters(GBytes *b, gpointer u)
{
	gint64 id = *(gint64 *)u;
	g_free(u);
	gsize n = 0;
	const char *d = b ? g_bytes_get_data(b, &n) : NULL;
	g_autofree char *t = d ? chapters_from_json(d, n) : NULL;
	if (!t)
		return;
	store_set_chapters(db, id, t);
	if (playing && playing->id == id)
		set_chapters(t);
	list_changed(id);
}

/* The file's own (an MP3's or an MP4's), if the feed gave none */
static void toc_add(GString *s, GList *entries, int depth, int *n)
{
	for (GList *l = entries; l && *n < FEED_MAX_CHAPTERS; l = l->next) {
		GstTocEntry *e = l->data;
		gint64 start = 0, stop = 0;
		if (gst_toc_entry_get_entry_type(e) == GST_TOC_ENTRY_TYPE_CHAPTER && gst_toc_entry_get_start_stop_times(e, &start, &stop) &&
		    start >= 0) {
			GstTagList *t = gst_toc_entry_get_tags(e);
			g_autofree char *raw = NULL;
			if (t)
				gst_tag_list_get_string(t, GST_TAG_TITLE, &raw);
			g_autofree char *c = clean_line(raw, FEED_MAX_TITLE);
			if (c) {
				chapter_add(s, start / (double)GST_SECOND, c);
				(*n)++;
			}
		}
		if (depth < 3)
			toc_add(s, gst_toc_entry_get_sub_entries(e), depth + 1, n);
	}
}

/* ---- Beginning, stopping ---- */

static void on_source(GstElement *b, GstElement *src, gpointer u);
static gboolean on_bus(GstBus *b, GstMessage *m, gpointer u);

/* GStreamer starts when something is first played: with its list of plugins it takes a good part of a second, and
 * several MB, that looking through one's shows doesn't need */
static gboolean need(void)
{
	if (bin)
		return TRUE;
	gst_init(NULL, NULL);
	bin = g4_audio_new("podcasts", "scaletempo");
	if (!bin) {
		g_printerr("g4-podcasts: GStreamer's playbin is missing\n");
		return FALSE;
	}
	const char *sink = g_getenv("G4_PODCASTS_SINK");         /* (for the tests: no sound card there) */
	if (sink) {
		GstElement *s = gst_parse_bin_from_description(sink, TRUE, NULL);
		if (s)
			g_object_set(bin, "audio-sink", s, NULL);
	}
	g_signal_connect(bin, "source-setup", G_CALLBACK(on_source), NULL);
	GstBus *b = gst_element_get_bus(bin);
	gst_bus_add_watch(b, on_bus, NULL);
	gst_object_unref(b);
	g4_audio_volume(bin, volume_);
	return TRUE;
}

static void stop(gboolean forget);
static guint wait_timer;

/* Playing or held, as it should be now. Asked again each time GStreamer has settled (on_bus): a seek, as a change of
 * speed is, goes on by itself for a while, and what it was doing before could win over a Pause asked for meanwhile. */
static void as_wanted(void)
{
	if (bin && ready && player_on)
		gst_element_set_state(bin, player_paused || player_waiting ? GST_STATE_PAUSED : GST_STATE_PLAYING);
}

static void begin(void)
{
	if (wait_timer)
		g_source_remove(wait_timer);
	wait_timer = 0;
	if (!need()) {
		stop(FALSE);
		window_message(_("This episode couldn't be played."));
		return;
	}
	g_autofree char *path = playing->file && !tried ? g_build_filename(data_dir(), "downloads", playing->file, NULL) : NULL;
	local = path && g_file_test(path, G_FILE_TEST_IS_REGULAR);
	g_autofree char *uri = local ? g_filename_to_uri(path, NULL, NULL) : g_strdup(playing->url);
	ready = FALSE;
	player_waiting = !local;
	gst_element_set_state(bin, GST_STATE_READY);
	g_object_set(bin, "uri", uri, NULL);
	gst_element_set_state(bin, GST_STATE_PAUSED);    /* (on from there, once it can say how long it is: on_ready) */
}

void player_play(gint64 id, double from)
{
	if (playing && playing->id == id && player_on) {
		if (from >= 0)
			player_seek(from);
		if (player_paused)
			player_toggle();
		return;
	}
	Episode *e = store_episode(db, id);
	if (!e)
		return;
	gint64 was = playing ? playing->id : 0;
	keep_place();
	show_free_playing();
	playing = e;
	store_queue_remove(db, id);
	/* A little before where it was left, to pick up the thread */
	go_to = from >= 0 ? from : e->pos > 10 ? e->pos - 3 : 0;
	last_pos = go_to;
	last_len = e->duration;
	tried = 0;
	player_on = TRUE;
	player_paused = FALSE;
	begin();
	g_autofree char *text = NULL, *url = NULL;
	store_chapters(db, id, &text, &url);
	chapters = chapters_from_text(text);
	if (url && !text)
		net_get(url, 1024 * 1024, on_chapters, g_memdup2(&id, sizeof id));
	timers();
	announce();
	if (was)
		list_changed(was);
	list_changed(id);
}

static void stop(gboolean forget)
{
	if (wait_timer)
		g_source_remove(wait_timer);
	wait_timer = 0;
	if (bin)
		gst_element_set_state(bin, GST_STATE_NULL);
	gint64 id = playing ? playing->id : 0;
	player_on = player_paused = player_waiting = ready = FALSE;
	if (forget)
		show_free_playing();
	timers();
	announce();
	if (id)
		list_changed(id);
}

void player_stop(void)
{
	keep_place();
	stop(TRUE);
}

void player_toggle(void)
{
	if (!playing) {
		gint64 next = store_queue_first(db);
		if (next)
			player_play(next, -1);
		return;
	}
	if (!player_on) {
		gint64 id = playing->id;
		player_play(id, last_pos > 0 ? last_pos : -1);
		return;
	}
	player_paused = !player_paused;
	if (player_paused)
		keep_place();
	as_wanted();
	timers();
	announce();
	list_changed(playing->id);
}

void player_next(void)
{
	gint64 next = store_queue_first(db);
	if (next)
		player_play(next, -1);
}

void player_seek(double t)
{
	if (!playing)
		return;
	t = MAX(0, last_len > 0 ? MIN(t, last_len - 1) : t);
	last_pos = t;
	if (ready && player_on) {
		if (!g4_audio_seek(bin, t, rate_))
			window_message(_("This server can't start part of the way through. Download the episode first."));
	} else {
		go_to = t;
	}
	g4_mpris_seeked(t);
	window_tick();
}

void player_skip(double by)
{
	double p, l;
	if (player_position(&p, &l))
		player_seek(p + by);
}

void player_set_volume(double v)
{
	volume_ = CLAMP(v, 0, 1);
	if (bin)
		g4_audio_volume(bin, volume_);
	g4_mpris_changed();
}

double player_volume(void)
{
	return volume_;
}

void player_set_rate(double r)
{
	double p, l;
	rate_ = CLAMP(r, 0.8, 2.0);
	set_setting("rate", (int)(rate_ * 100 + 0.5));
	if (ready && player_on && player_position(&p, &l))
		g4_audio_seek(bin, p, rate_);
	announce();
}

double player_rate(void)
{
	return rate_;
}

/* ---- The sleep timer ---- */

static gboolean on_sleep(gpointer u)
{
	(void)u;
	sleep_timer = 0;
	sleep_at = 0;
	if (player_on && !player_paused)
		player_toggle();
	announce();
	return G_SOURCE_REMOVE;
}

void player_sleep(int minutes)
{
	if (sleep_timer)
		g_source_remove(sleep_timer);
	sleep_timer = 0;
	sleep_at = 0;
	if (minutes == SLEEP_END) {
		sleep_at = SLEEP_END;
	} else if (minutes > 0) {
		sleep_at = g_get_monotonic_time() + (gint64)minutes * 60 * G_USEC_PER_SEC;
		sleep_timer = g_timeout_add_seconds((guint)minutes * 60, on_sleep, NULL);
	}
	announce();
}

int player_sleep_left(void)
{
	return sleep_at <= 0 ? (int)sleep_at : (int)MAX(1, (sleep_at - g_get_monotonic_time()) / G_USEC_PER_SEC);
}

/* ---- GStreamer's news ---- */

/* It can play now (paused at its beginning): on to where it was left, at the speed chosen, and off. */
static void on_ready(void)
{
	ready = TRUE;
	double p, l;
	if (g4_audio_position(bin, &p, &l) && l > 0)
		last_len = l;
	if (go_to > 0 || rate_ != 1.0) {
		if (last_len > 0 && go_to > last_len - 5)
			go_to = 0;
		if (!g4_audio_seek(bin, go_to, rate_) && go_to > 0) {
			last_pos = 0;
			window_message(_("This server can't start part of the way through: from the beginning."));
		}
		go_to = 0;
	}
	as_wanted();
	announce();
}

static void finished(void)
{
	gint64 id = playing->id;
	store_set_played(db, id, TRUE);
	gboolean sleep = sleep_at == SLEEP_END;
	if (sleep)
		sleep_at = 0;
	ready = FALSE;                   /* (its place isn't to be kept: it's at the end) */
	stop(TRUE);
	store_clean(db, (gint64)setting("limit-mb", 2000) * 1000000, setting("clean-days", 1), 0, 0);
	if (!sleep && setting("continue", 1))
		player_next();
	window_shows_changed();
	list_changed(id);
}

static gboolean on_empty(gpointer u)
{
	(void)u;
	wait_timer = 0;
	if (player_on && ready && !player_waiting) {
		player_waiting = TRUE;
		as_wanted();
		announce();
	}
	return G_SOURCE_REMOVE;
}

static gboolean on_bus(GstBus *b, GstMessage *m, gpointer u)
{
	(void)b; (void)u;
	if (!playing || !player_on)
		return G_SOURCE_CONTINUE;
	switch (GST_MESSAGE_TYPE(m)) {
	case GST_MESSAGE_ASYNC_DONE:
		if (!ready) {
			player_waiting = FALSE;
			on_ready();
		} else {
			as_wanted();
		}
		break;
	case GST_MESSAGE_STATE_CHANGED:
		if (GST_MESSAGE_SRC(m) == GST_OBJECT(bin)) {
			GstState now, next;
			gst_message_parse_state_changed(m, NULL, &now, &next);
			if (next == GST_STATE_VOID_PENDING && now >= GST_STATE_PAUSED &&
			    now != (player_paused || player_waiting ? GST_STATE_PAUSED : GST_STATE_PLAYING))
				as_wanted();
		}
		break;
	case GST_MESSAGE_EOS:
		finished();
		break;
	case GST_MESSAGE_BUFFERING:
		if (!local && ready) {
			int pct;
			gst_message_parse_buffering(m, &pct);
			/* (after each seek it's empty for a moment, which isn't worth stopping for) */
			if (pct < 100 && !player_waiting && !wait_timer) {
				wait_timer = g_timeout_add(250, on_empty, NULL);
			} else if (pct >= 100) {
				if (wait_timer)
					g_source_remove(wait_timer);
				wait_timer = 0;
				if (player_waiting) {
					player_waiting = FALSE;
					as_wanted();
					announce();
				}
			}
		}
		break;
	case GST_MESSAGE_TOC:
		if (!player_chapters()) {
			GstToc *toc = NULL;
			gboolean updated;
			gst_message_parse_toc(m, &toc, &updated);
			GString *s = g_string_new(NULL);
			int n = 0;
			toc_add(s, gst_toc_get_entries(toc), 0, &n);
			gst_toc_unref(toc);
			if (n > 1) {
				store_set_chapters(db, playing->id, s->str);
				set_chapters(s->str);
				list_changed(playing->id);
			}
			g_string_free(s, TRUE);
		}
		break;
	case GST_MESSAGE_CLOCK_LOST:
		if (!player_paused && ready) {
			gst_element_set_state(bin, GST_STATE_PAUSED);
			gst_element_set_state(bin, GST_STATE_PLAYING);
		}
		break;
	case GST_MESSAGE_ERROR: {
		g_autoptr(GError) e = NULL;
		g_autofree char *dbg = NULL;
		gst_message_parse_error(m, &e, &dbg);
		g_printerr("g4-podcasts: %s (%s)\n", e->message, dbg ? dbg : "");
		double at = last_pos;
		keep_place();
		if (local && !tried) {           /* (a damaged download: from its server, then) */
			tried = 1;
			go_to = at;
			begin();
			break;
		}
		stop(FALSE);
		last_pos = at;
		window_message(e->domain == GST_RESOURCE_ERROR ? _("The episode's server isn't answering just now.")
							       : _("This episode couldn't be played."));
		break;
	}
	default:
		break;
	}
	return G_SOURCE_CONTINUE;
}

static void on_source(GstElement *b, GstElement *src, gpointer u)
{
	(void)b; (void)u;
	g4_audio_source(src, USER_AGENT);
}

/* ---- The media keys, and whoever asks what plays ---- */

static const char *mpris_status(void)
{
	return !playing || !player_on ? "Stopped" : player_paused ? "Paused" : "Playing";
}

static void mpris_metadata(GVariantBuilder *b)
{
	if (!playing) {
		g_variant_builder_add(b, "{sv}", "mpris:trackid", g_variant_new_object_path("/org/mpris/MediaPlayer2/TrackList/NoTrack"));
		return;
	}
	g_autofree char *id = g_strdup_printf("/org/g4linux/Podcasts/Episode/%" G_GINT64_FORMAT, playing->id);
	g_variant_builder_add(b, "{sv}", "mpris:trackid", g_variant_new_object_path(id));
	g_variant_builder_add(b, "{sv}", "xesam:title", g_variant_new_string(playing->title));
	g_variant_builder_add(b, "{sv}", "xesam:artist", g4_mpris_strv1(playing->show_title));
	g_variant_builder_add(b, "{sv}", "xesam:album", g_variant_new_string(playing->show_title));
	if (last_len > 0)
		g_variant_builder_add(b, "{sv}", "mpris:length", g_variant_new_int64((gint64)(last_len * G_USEC_PER_SEC)));
	g_autofree char *key = art_key(playing->show), *f = g_strdup_printf("%s/art/%d/%s.jpg", cache_dir(), ART_GRID, key);
	if (g_file_test(f, G_FILE_TEST_EXISTS)) {
		g_autofree char *uri = g_filename_to_uri(f, NULL, NULL);
		g_variant_builder_add(b, "{sv}", "mpris:artUrl", g_variant_new_string(uri));
	}
}

static double mpris_position(void)
{
	double p, l;
	return player_position(&p, &l) ? p : 0;
}

static gboolean mpris_playing(void) { return playing != NULL; }
static gboolean mpris_can_next(void) { return store_queue_first(db) != 0; }
static void mpris_raise(void) { if (app_window) gtk_window_present(GTK_WINDOW(app_window)); }
static void mpris_quit(void) { if (app_window) gtk_window_close(GTK_WINDOW(app_window)); }
static void mpris_back(void) { player_skip(-setting("back", 15)); }

static const G4Mpris mpris = {
	.name = "g4podcasts", .identity = APP_NAME, .desktop = "g4-podcasts",
	.status = mpris_status, .metadata = mpris_metadata, .position = mpris_position, .volume = player_volume,
	.can_next = mpris_can_next, .can_previous = mpris_playing, .can_pause = mpris_playing, .can_seek = mpris_playing,
	.rate = player_rate, .min_rate = 0.8, .max_rate = 2.0,
	.raise = mpris_raise, .quit = mpris_quit, .next = player_next, .previous = mpris_back, .toggle = player_toggle,
	.stop = player_stop, .seek = player_seek, .set_volume = player_set_volume, .set_rate = player_set_rate,
};

void player_init(void)
{
	volume_ = setting("volume", 60) / 100.0;
	rate_ = CLAMP(setting("rate", 100) / 100.0, 0.8, 2.0);
	/* What was playing last time is there again, paused */
	Episode *e = store_episode(db, setting("last", 0));
	if (e && e->state == EP_PARTLY) {
		playing = e;
		last_pos = e->pos;
		last_len = e->duration;
	} else {
		episode_free_(e);
	}
	g4_mpris_start(&mpris);
}

void player_shutdown(void)
{
	keep_place();
	set_setting("last", playing ? (int)playing->id : 0);
	set_setting("volume", (int)(volume_ * 100 + 0.5));
	player_on = FALSE;
	timers();
	if (wait_timer)
		g_source_remove(wait_timer);
	wait_timer = 0;
	if (sleep_timer)
		g_source_remove(sleep_timer);
	sleep_timer = 0;
	g4_mpris_stop();
	if (bin) {
		gst_element_set_state(bin, GST_STATE_NULL);
		GstBus *b = gst_element_get_bus(bin);
		gst_bus_remove_watch(b);
		gst_object_unref(b);
		gst_object_unref(bin);
		bin = NULL;
	}
	show_free_playing();
}
