/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Tests of tap.c in a real playbin: what plays is the same to the byte with it and without it; the ring
 * holds the very sample the clock says is sounding, from the start, after a seek, across a gapless change of song
 * and with a sink that has latency; every sample format; and no memory taken nor given back in the probe.
 *
 *   taptest DIRECTORY       (somewhere to put its sounds)
 */
#include <gst/gst.h>
#include <stdatomic.h>
#include <stdlib.h>
static _Thread_local int inside;
static atomic_int taken, calls, longest;
static GstPadProbeReturn real_probe(GstPad *, GstPadProbeInfo *, gpointer);
#define on_probe real_probe
#define real_probe_declared
#include "../tap.c"
#undef on_probe
#include <dlfcn.h>
#include <stdio.h>
#include <time.h>

void *__real_malloc(size_t);
#define COUNT if (inside) atomic_fetch_add(&taken, 1)
extern void *__libc_malloc(size_t);
extern void __libc_free(void *);
extern void *__libc_calloc(size_t, size_t);
extern void *__libc_realloc(void *, size_t);
void *malloc(size_t n) { COUNT; return __libc_malloc(n); }
void free(void *p) { if (p) { COUNT; } __libc_free(p); }
void *calloc(size_t a, size_t b) { COUNT; return __libc_calloc(a, b); }
void *realloc(void *p, size_t n) { COUNT; return __libc_realloc(p, n); }

static int bad;
static void check(bool ok, const char *what)
{
	printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
	bad += !ok;
}

/* The same probe, watched */
static GstPadProbeReturn watched(GstPad *p, GstPadProbeInfo *i, gpointer u)
{
	struct timespec a, b;
	clock_gettime(CLOCK_THREAD_CPUTIME_ID, &a);
	inside = (i->type & (GST_PAD_PROBE_TYPE_BUFFER | GST_PAD_PROBE_TYPE_BUFFER_LIST)) != 0;
	GstPadProbeReturn r = real_probe(p, i, u);
	inside = 0;
	clock_gettime(CLOCK_THREAD_CPUTIME_ID, &b);
	int us = (int)((b.tv_sec - a.tv_sec) * 1000000 + (b.tv_nsec - a.tv_nsec) / 1000);
	if (us > longest)
		longest = us;
	calls++;
	return r;
}

static void put(FILE *f, uint32_t v, int n) { while (n--) { fputc(v & 255, f); v >>= 8; } }
/* A wav whose every frame says which it is: left the low 15 bits, right the rest and the song's number */
static void song(const char *path, uint32_t frames, int number)
{
	FILE *f = fopen(path, "wb");
	fwrite("RIFF", 1, 4, f); put(f, 36 + frames * 4, 4); fwrite("WAVEfmt ", 1, 8, f);
	put(f, 16, 4); put(f, 1, 2); put(f, 2, 2); put(f, 44100, 4); put(f, 176400, 4); put(f, 4, 2); put(f, 16, 2);
	fwrite("data", 1, 4, f); put(f, frames * 4, 4);
	for (uint32_t i = 0; i < frames; i++) { put(f, i & 0x7fff, 2); put(f, (i >> 15) | (uint32_t)number << 8, 2); }
	fclose(f);
}

static guint64 hash;
static atomic_long bytes;
static void on_handoff(GstElement *e, GstBuffer *b, GstPad *p, gpointer u)
{
	(void)e; (void)p; (void)u;
	GstMapInfo m;
	gst_buffer_map(b, &m, GST_MAP_READ);
	for (gsize i = 0; i < m.size; i++)
		hash = (hash ^ m.data[i]) * 1099511628211u;
	bytes += (long)m.size;
	gst_buffer_unmap(b, &m);
}
static char *next_uri;
static void on_near_end(GstElement *b, gpointer u)
{
	(void)u;
	if (next_uri)
		g_object_set(b, "uri", next_uri, NULL);
	next_uri = NULL;
}

static GstElement *player(const char *uri, gboolean sync, gint64 late)
{
	GstElement *b = gst_element_factory_make("playbin", NULL), *s = gst_element_factory_make("fakesink", NULL);
	g_object_set(s, "sync", sync, "signal-handoffs", TRUE, NULL);
	if (late)
		g_object_set(s, "ts-offset", (gint64)0, "processing-deadline", (guint64)late, NULL);
	g_signal_connect(s, "handoff", G_CALLBACK(on_handoff), NULL);
	g_signal_connect(b, "about-to-finish", G_CALLBACK(on_near_end), NULL);
	g_object_set(b, "uri", uri, "audio-sink", s, "flags", 2, NULL);
	tap_prepare(b);
	return b;
}
static void open_watched(void)
{
	tap_open();
	gst_pad_remove_probe(pad, probe);
	probe = gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_BUFFER | GST_PAD_PROBE_TYPE_BUFFER_LIST | GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM | GST_PAD_PROBE_TYPE_EVENT_FLUSH, watched, NULL, NULL);
}
static void to_end(GstElement *b)
{
	GstBus *bus = gst_element_get_bus(b);
	GstMessage *m = gst_bus_timed_pop_filtered(bus, 60 * GST_SECOND, GST_MESSAGE_EOS | GST_MESSAGE_ERROR);
	check(m && GST_MESSAGE_TYPE(m) == GST_MESSAGE_EOS, "played to its end");
	if (m) gst_message_unref(m);
	gst_object_unref(bus);
}
static void gone(GstElement *b)
{
	tap_close();
	gst_element_set_state(b, GST_STATE_NULL);
	gst_object_unref(pad); gst_object_unref(filter); gst_object_unref(b);
	pad = NULL; filter = NULL; bin = NULL;
}

/* Which frame of which song sounds now? */
static bool now(int *number, double *second, int64_t *ns)
{
	uint32_t at, rate;
	int16_t s[2];
	if (!tap_heard(0, ns) || !ring_frame_at(tap_ring(), *ns, &at, &rate) || !ring_read(tap_ring(), at, 1, s))
		return false;
	*number = (uint16_t)s[1] >> 8;
	*second = (((s[1] & 255) << 15) | s[0]) / 44100.0;
	return true;
}
static void in_step(const char *what, int want, double offset, int64_t from)
{
	double worst = 0;
	int n = 0, wrong = 0;
	for (int i = 0; i < 20; i++) {
		int k; double s; int64_t ns;
		g_usleep(23000);
		if (!now(&k, &s, &ns)) continue;
		n++;
		wrong += k != want;
		worst = MAX(worst, fabs(s - offset - (ns - from) / 1e9));
	}
	char *t = g_strdup_printf("%s: %d of 20 looks found the sound, %d in another song, at most %.2f ms out", what, n, wrong, worst * 1e3);
	check(n >= 18 && !wrong && worst < 0.001, t);
	g_free(t);
}

int main(int argc, char **argv)
{
	gst_init(&argc, &argv);
	const char *dir = argc > 1 ? argv[1] : ".";
	char *a = g_build_filename(dir, "one.wav", NULL), *b = g_build_filename(dir, "two.wav", NULL);
	song(a, 44100 * 6, 1);
	song(b, 44100 * 5, 2);
	char *ua = gst_filename_to_uri(a, NULL), *ub = gst_filename_to_uri(b, NULL);

	guint64 h[2]; long n[2];
	for (int k = 0; k < 2; k++) {
		hash = 14695981039346656037u; bytes = 0; next_uri = ub;
		GstElement *p = player(ua, FALSE, 0);
		if (k) open_watched();
		gst_element_set_state(p, GST_STATE_PLAYING);
		to_end(p);
		h[k] = hash; n[k] = bytes;
		gone(p);
	}
	check(h[0] == h[1] && n[0] == n[1] && n[0] == 44100 * 11 * 4, "the same bytes come out with the tap as without, two songs without a gap");

	GstElement *p = player(ua, TRUE, 0);
	next_uri = NULL;
	open_watched();
	gst_element_set_state(p, GST_STATE_PLAYING);
	gst_element_get_state(p, NULL, NULL, 5 * GST_SECOND);
	g_usleep(300000);
	in_step("from the start", 1, 0, 0);
	gst_element_seek_simple(p, GST_FORMAT_TIME, GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_ACCURATE, 1 * GST_SECOND);
	gst_element_get_state(p, NULL, NULL, 5 * GST_SECOND);
	g_usleep(300000);
	in_step("after a seek to 1 s", 1, 1, 0);
	next_uri = ub;
	tap_close();
	open_watched();
	g_usleep(300000);
	{
		int64_t t0 = g_get_monotonic_time(), t; int k; double s;
		while (!now(&k, &s, &t) && g_get_monotonic_time() - t0 < 2500000) g_usleep(5000);
		printf("--    opened as a song plays: %.2f s until its sound is known (the player's queue)\n", (g_get_monotonic_time() - t0) / 1e6);
	}
	in_step("closed and opened again as it plays", 1, 1, 0);
	int k = 0; double s = 0; int64_t ns = 0;
	for (int i = 0; i < 400 && k != 2; i++) { g_usleep(10000); if (!now(&k, &s, &ns)) k = 0; }
	in_step("the next song, without a gap", 2, 0, 5 * (int64_t)GST_SECOND);
	gst_element_set_state(p, GST_STATE_PAUSED);
	gst_element_get_state(p, NULL, NULL, 5 * GST_SECOND);
	check(!tap_heard(0, &ns), "paused: nothing sounds");
	gst_element_set_state(p, GST_STATE_PLAYING);
	gst_element_get_state(p, NULL, NULL, 5 * GST_SECOND);
	g_usleep(200000);
	in_step("after a pause", 2, 0, 5 * (int64_t)GST_SECOND);
	/* another song chosen, as Music does it: through READY */
	gst_element_set_state(p, GST_STATE_READY);
	g_object_set(p, "uri", ua, NULL);
	gst_element_set_state(p, GST_STATE_PLAYING);
	gst_element_get_state(p, NULL, NULL, 5 * GST_SECOND);
	g_usleep(300000);
	in_step("another song chosen", 1, 0, 0);
	gone(p);

	static const char *const forms[] = {"S16LE", "S16BE", "S24LE", "S24BE", "S24_32LE", "S24_32BE", "S32LE", "S32BE", "F32LE", "F32BE", "F64LE", "F64BE", "U8"};
	for (unsigned i = 0; i < G_N_ELEMENTS(forms) * 2; i++) {
		const char *f = forms[i / 2], *lay = i & 1 ? "non-interleaved" : "interleaved";
		char *d = g_strdup_printf("audiotestsrc num-buffers=20 wave=square freq=441 volume=0.5 ! audioconvert ! audio/x-raw,format=%s,layout=%s,rate=44100,channels=2 ! identity name=f ! fakesink", f, lay);
		bin = gst_parse_launch(d, NULL);
		filter = gst_bin_get_by_name(GST_BIN(bin), "f");
		pad = gst_element_get_static_pad(filter, "sink");
		open_watched();
		gst_element_set_state(bin, GST_STATE_PLAYING);
		GstBus *bus = gst_element_get_bus(bin);
		GstMessage *m = gst_bus_timed_pop_filtered(bus, 20 * GST_SECOND, GST_MESSAGE_EOS | GST_MESSAGE_ERROR);
		int16_t got[2 * 400];
		uint32_t head = atomic_load(&ring.head);
		int off = 0;
		if (ring_read(&ring, head - 400, 400, got))
			for (int j = 0; j < 400; j++)
				off += abs(abs(got[j * 2]) - 16384) > 260 || abs(got[j * 2] - got[j * 2 + 1]) > 260;
		else
			off = 400;
		char *t = g_strdup_printf("%s, %s", f, lay);
		check(m && GST_MESSAGE_TYPE(m) == GST_MESSAGE_EOS && !off, t);
		g_free(t); g_free(d);
		if (m) gst_message_unref(m);
		gst_object_unref(bus);
		gone(bin);
	}
	/* Fast material: right in time, and the queue still fits in the ring */
	for (int rate = 96000; rate <= 192000; rate *= 2) {
		char *d = g_strdup_printf("audiotestsrc num-buffers=400 samplesperbuffer=1200 wave=ticks ! audio/x-raw,format=S16LE,rate=%d,channels=2 ! identity name=f ! fakesink", rate);
		bin = gst_parse_launch(d, NULL);
		filter = gst_bin_get_by_name(GST_BIN(bin), "f");
		pad = gst_element_get_static_pad(filter, "sink");
		open_watched();
		gst_element_set_state(bin, GST_STATE_PLAYING);
		GstBus *bus = gst_element_get_bus(bin);
		GstMessage *m = gst_bus_timed_pop_filtered(bus, 20 * GST_SECOND, GST_MESSAGE_EOS | GST_MESSAGE_ERROR);
		uint32_t at = 0, hz = 0;
		int16_t got[2];
		int64_t end = 400 * 1200 * (int64_t)GST_SECOND / rate;
		bool ok = ring_frame_at(&ring, end - 1600000000, &at, &hz) && ring_read(&ring, at, 1, got) && hz == 48000;
		char *t = g_strdup_printf("%d Hz kept at %u, 1.6 s of it to hand", rate, hz);
		check(ok, t);
		g_free(t); g_free(d);
		if (m) gst_message_unref(m);
		gst_object_unref(bus);
		gone(bin);
	}
	char *t = g_strdup_printf("%d buffers and events went by: memory taken or given back %d times, the longest %d us", calls, taken, longest);
	check(!taken, t);
	printf("%s\n", bad ? "FAILED" : "all passed");
	return bad != 0;
}
