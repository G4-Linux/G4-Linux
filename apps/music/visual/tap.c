/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Hearing what Music plays. playbin lets an application put an element of its own among
 * the sound ("audio-filter"): ours is GStreamer's identity, told to do nothing, which hands
 * each buffer on untouched. Only while the visualiser shows is there a probe on it: a
 * function called with each buffer on its way past, in the thread that plays. That
 * function copies the samples into the ring (ring.c) as 16-bit stereo and returns:
 * it takes no lock of ours, allocates nothing and never waits, so it can't hold up the music.
 * It sits before the volume, so quiet listening dances as well as loud.
 *
 * In step with what is heard: every buffer has a running time, the moment on the pipeline's
 * clock when it is to come out. That clock is the sound card's own (it counts the samples that
 * have been played, less those still waiting in the card), so "now" on it is what is in
 * the air now, however much sound is queued: the picture asks for that moment, and the sound
 * queued beyond it lets the listener look a little ahead.
 */
#include "tap.h"
#include <gst/audio/audio.h>
#include <math.h>
#include <string.h>

static GstElement *bin, *filter;
static GstPad *pad;
static gulong probe;
static Ring ring;
static bool have_ring;

/* The playing thread's own */
static struct {
	GstAudioInfo info;
	bool known;
	GstSegment seg;
	int64_t next;                   /* the running time a buffer that follows on would have */
} T;

static inline int16_t cut(float v)
{
	v *= 32767;
	return (int16_t)(v > 32767 ? 32767 : v > -32768 ? v : -32768);  /* (not a number: -32768) */
}

/* A sample of whatever kind, as 16 bits; bytes put together by hand, so either order works on any processor. */
static inline int16_t one(const uint8_t *p, GstAudioFormat f)
{
	union { uint32_t u; float f; } w;
	union { uint64_t u; double d; } x;
	switch (f) {
	case GST_AUDIO_FORMAT_S16LE: return (int16_t)(p[0] | p[1] << 8);
	case GST_AUDIO_FORMAT_S16BE: return (int16_t)(p[1] | p[0] << 8);
	case GST_AUDIO_FORMAT_S24LE: return (int16_t)(p[1] | p[2] << 8);
	case GST_AUDIO_FORMAT_S24BE: return (int16_t)(p[1] | p[0] << 8);
	case GST_AUDIO_FORMAT_S24_32LE: return (int16_t)(p[1] | p[2] << 8);
	case GST_AUDIO_FORMAT_S24_32BE: return (int16_t)(p[2] | p[1] << 8);
	case GST_AUDIO_FORMAT_S32LE: return (int16_t)(p[2] | p[3] << 8);
	case GST_AUDIO_FORMAT_S32BE: return (int16_t)(p[1] | p[0] << 8);
	case GST_AUDIO_FORMAT_F32LE:
		w.u = (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
		return cut(w.f);
	case GST_AUDIO_FORMAT_F32BE:
		w.u = (uint32_t)p[3] | (uint32_t)p[2] << 8 | (uint32_t)p[1] << 16 | (uint32_t)p[0] << 24;
		return cut(w.f);
	case GST_AUDIO_FORMAT_F64LE:
		x.u = 0;
		for (int i = 7; i >= 0; i--)
			x.u = x.u << 8 | p[i];
		return cut((float)x.d);
	case GST_AUDIO_FORMAT_F64BE:
		x.u = 0;
		for (int i = 0; i < 8; i++)
			x.u = x.u << 8 | p[i];
		return cut((float)x.d);
	case GST_AUDIO_FORMAT_U8: return (int16_t)((p[0] - 128) * 256);
	default: return 0;
	}
}

/* Of sound at 88.2 kHz and more, every two or four frames become one: the ring must hold more than the
 * player's own queue beyond us (about a second and a half), and nothing up there is drawn. (The frame or
 * three over at the end of a buffer go; the next buffer's mark puts the time right.) */
static void copy(const uint8_t *p, uint32_t frames, size_t step, size_t right, GstAudioFormat f, uint32_t of)
{
	int16_t some[512];
	frames /= of;
	if (of > 1) {
		while (frames) {
			uint32_t n = MIN(frames, 256);
			for (uint32_t i = 0; i < n; i++) {
				int l = 0, r = 0;
				for (uint32_t k = 0; k < of; k++, p += step) {
					l += one(p, f);
					r += one(p + right, f);
				}
				some[i * 2] = (int16_t)(l / (int)of);
				some[i * 2 + 1] = (int16_t)(r / (int)of);
			}
			ring_write(&ring, some, n);
			frames -= n;
		}
		return;
	}
	while (frames) {
		uint32_t n = MIN(frames, 256);
		for (uint32_t i = 0; i < n; i++, p += step) {
			some[i * 2] = one(p, f);
			some[i * 2 + 1] = one(p + right, f);
		}
		ring_write(&ring, some, n);
		frames -= n;
	}
}

static void take(GstBuffer *b)
{
	if (!T.known || !GST_AUDIO_INFO_RATE(&T.info))
		return;
	const GstAudioFormat f = GST_AUDIO_INFO_FORMAT(&T.info);
	const uint32_t ch = (uint32_t)GST_AUDIO_INFO_CHANNELS(&T.info), size = (uint32_t)GST_AUDIO_INFO_WIDTH(&T.info) / 8;
	const uint32_t rate = (uint32_t)GST_AUDIO_INFO_RATE(&T.info), all = (uint32_t)(gst_buffer_get_size(b) / (size * ch));
	const bool planar = GST_AUDIO_INFO_LAYOUT(&T.info) == GST_AUDIO_LAYOUT_NON_INTERLEAVED;
	int64_t at = T.next;
	if (GST_BUFFER_PTS_IS_VALID(b)) {
		guint64 rt = gst_segment_to_running_time(&T.seg, GST_FORMAT_TIME, GST_BUFFER_PTS(b));
		if (GST_CLOCK_TIME_IS_VALID(rt))
			at = (int64_t)rt;
	}
	if (at < T.next - 20000000)
		ring_jump(&ring);       /* the clock began again: another song chosen */
	const uint32_t of = rate >= 176400 ? 4 : rate >= 88200 ? 2 : 1;
	ring_mark(&ring, at, rate / of);
	T.next = at + (int64_t)all * 1000000000 / rate;
	/* Each piece of memory by itself: mapping a buffer of several would allocate one to join them in */
	const guint pieces = gst_buffer_n_memory(b);
	if (planar && pieces != 1)
		return;
	for (guint i = 0; i < pieces; i++) {
		GstMemory *mem = gst_buffer_peek_memory(b, i);
		GstMapInfo m;
		if (!gst_memory_map(mem, &m, GST_MAP_READ))
			return;
		if (!planar) {
			copy(m.data, (uint32_t)(m.size / (size * ch)), size * ch, ch > 1 ? size : 0, f, of);
		} else {
			const GstAudioMeta *am = gst_buffer_get_audio_meta(b);
			size_t frames = all, right = ch > 1 ? (size_t)size * all : 0;
			if (am && ch > 1 && am->offsets) {
				frames = am->samples;
				right = am->offsets[1] - am->offsets[0];
			}
			if (right + frames * size <= m.size)
				copy(m.data, (uint32_t)frames, size, right, f, of);
		}
		gst_memory_unmap(mem, &m);
	}
}

static void caps_are(GstCaps *c)
{
	T.known = c && gst_audio_info_from_caps(&T.info, c);
}

static GstPadProbeReturn on_probe(GstPad *p, GstPadProbeInfo *i, gpointer u)
{
	(void)p; (void)u;
	if (i->type & GST_PAD_PROBE_TYPE_BUFFER) {
		take(GST_PAD_PROBE_INFO_BUFFER(i));
	} else if (i->type & GST_PAD_PROBE_TYPE_BUFFER_LIST) {
		GstBufferList *l = GST_PAD_PROBE_INFO_BUFFER_LIST(i);
		for (guint k = 0; k < gst_buffer_list_length(l); k++)
			take(gst_buffer_list_get(l, k));
	} else {
		GstEvent *e = GST_PAD_PROBE_INFO_EVENT(i);
		switch (GST_EVENT_TYPE(e)) {
		case GST_EVENT_CAPS: {
			GstCaps *c;
			gst_event_parse_caps(e, &c);
			caps_are(c);
			break;
		}
		case GST_EVENT_SEGMENT:
			gst_event_copy_segment(e, &T.seg);
			break;
		case GST_EVENT_FLUSH_STOP:
			ring_jump(&ring);
			break;
		default:
			break;
		}
	}
	return GST_PAD_PROBE_OK;
}

void tap_prepare(GstElement *playbin)
{
	bin = playbin;
	filter = gst_element_factory_make("identity", "visualiser-tap");
	if (!filter)
		return;
	g_object_set(filter, "silent", TRUE, "signal-handoffs", FALSE, NULL);
	gst_object_ref_sink(filter);
	g_object_set(bin, "audio-filter", filter, NULL);
	pad = gst_element_get_static_pad(filter, "sink");
}

/* The caps and segment that went past before we listened. Called from the probe's own thread: the first call. */
static GstPadProbeReturn on_first(GstPad *p, GstPadProbeInfo *i, gpointer u)
{
	(void)i; (void)u;
	GstCaps *c = gst_pad_get_current_caps(p);
	if (c) {
		caps_are(c);
		gst_caps_unref(c);
	}
	GstEvent *s = gst_pad_get_sticky_event(p, GST_EVENT_SEGMENT, 0);
	if (s) {
		gst_event_copy_segment(s, &T.seg);
		gst_event_unref(s);
	}
	return GST_PAD_PROBE_REMOVE;
}

bool tap_open(void)
{
	if (!pad)
		return false;
	if (probe)
		return true;
	if (!have_ring && !(have_ring = ring_init(&ring)))
		return false;
	ring_jump(&ring);
	gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_BUFFER | GST_PAD_PROBE_TYPE_BUFFER_LIST, on_first, NULL, NULL);
	probe = gst_pad_add_probe(pad, GST_PAD_PROBE_TYPE_BUFFER | GST_PAD_PROBE_TYPE_BUFFER_LIST |
				  GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM | GST_PAD_PROBE_TYPE_EVENT_FLUSH, on_probe, NULL, NULL);
	return probe != 0;
}

void tap_close(void)
{
	/* (the ring stays: the probe may be in the middle of a buffer, and it's needed again soon enough) */
	if (probe)
		gst_pad_remove_probe(pad, probe);
	probe = 0;
}

const Ring *tap_ring(void)
{
	return have_ring ? &ring : NULL;
}

bool tap_heard(int64_t ahead, int64_t *ns)
{
	if (!bin || GST_STATE(bin) != GST_STATE_PLAYING)
		return false;
	GstClockTime now = gst_element_get_current_running_time(bin);
	if (!GST_CLOCK_TIME_IS_VALID(now))
		return false;
	GstClockTime late = gst_pipeline_get_configured_latency(GST_PIPELINE(bin));
	*ns = (int64_t)now + ahead - (GST_CLOCK_TIME_IS_VALID(late) ? (int64_t)late : 0);
	return true;
}

int64_t tap_ready(void)
{
	int64_t now, last;
	return have_ring && tap_heard(0, &now) && ring_last(&ring, &last) ? last - now : -1;
}
