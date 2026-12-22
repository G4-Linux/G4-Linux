/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A video: the camera's pictures as they are (JPEG, one after another: "Motion JPEG") and the
 * microphone's sound, in a QuickTime film. Nothing is squeezed between one picture and the
 * next, which a G4 couldn't do in time: it costs disk instead. GStreamer is only started
 * when the first video is. */
#include "camera.h"

#include <gst/gst.h>
#include <math.h>
#include "g4tr.h"

#if G_BYTE_ORDER == G_BIG_ENDIAN
#define F32 "F32BE"
#else
#define F32 "F32LE"
#endif

struct Recorder {
	GstElement *pipe, *src, *mic;   /* (mic NULL: without sound) */
	guint watch, late;
	gint64 frames;
	gboolean sound, stopping, told;
	float gain, env;
	RecorderDone done;
	gpointer data;
};

static float soft_limit(float y)
{
	float a = fabsf(y);
	if (a <= .9f)
		return y;
	float l = .9f + .1f * tanhf((a - .9f) / .1f);
	return y < 0 ? -l : l;
}

/* A G4's own microphone records some 30 dB too quiet: brought up to a speaking level, as Voice
 * Memos does (its audio.c says how). */
static GstPadProbeReturn on_sound(GstPad *pad, GstPadProbeInfo *info, gpointer u)
{
	(void)pad;
	Recorder *r = u;
	GstBuffer *b = gst_buffer_make_writable(GST_PAD_PROBE_INFO_BUFFER(info));
	GST_PAD_PROBE_INFO_DATA(info) = b;
	GstMapInfo m;
	if (!gst_buffer_map(b, &m, GST_MAP_READWRITE))
		return GST_PAD_PROBE_OK;
	float *f = (float *)(void *)m.data;
	gsize n = m.size / sizeof(float);
	double sum = 0;
	for (gsize i = 0; i < n; i++)
		sum += (double)f[i] * f[i];
	if (n) {
		float rms = (float)sqrt(sum / (double)n);
		r->env += (rms - r->env) * (rms > r->env ? .3f : .02f);
		float want = r->env > .0006f ? CLAMP(.1f / r->env, 1.f, 31.6f) : r->gain;
		float to = r->gain + (want - r->gain) * (want < r->gain ? .3f : .04f);
		for (gsize i = 0; i < n; i++)
			f[i] = soft_limit(f[i] * (r->gain + (to - r->gain) * (float)i / (float)n));
		r->gain = to;
	}
	gst_buffer_unmap(b, &m);
	return GST_PAD_PROBE_OK;
}

static void finish(Recorder *r, const char *error)
{
	if (r->told)
		return;
	r->told = TRUE;
	if (r->late)
		g_source_remove(r->late);
	r->late = 0;
	gst_element_set_state(r->pipe, GST_STATE_NULL);
	r->done(error, r->data);
}

static gboolean on_bus(GstBus *bus, GstMessage *m, gpointer u)
{
	(void)bus;
	Recorder *r = u;
	if (GST_MESSAGE_TYPE(m) == GST_MESSAGE_EOS) {
		r->watch = 0;
		finish(r, r->frames ? NULL : _("The camera sent no pictures."));
		return G_SOURCE_REMOVE;
	}
	if (GST_MESSAGE_TYPE(m) == GST_MESSAGE_ERROR) {
		GError *e = NULL;
		g_autofree char *debug = NULL;
		gst_message_parse_error(m, &e, &debug);
		g_printerr("g4-camera: %s (%s)\n", e ? e->message : "?", debug ? debug : "");
		gboolean full = g_error_matches(e, GST_RESOURCE_ERROR, GST_RESOURCE_ERROR_NO_SPACE_LEFT);
		g_clear_error(&e);
		r->watch = 0;
		finish(r, full ? _("The disk is full.") : _("The video couldn’t be written."));
		return G_SOURCE_REMOVE;
	}
	return G_SOURCE_CONTINUE;
}

/* The microphone, if it opens: FACTORY and its device, or a test's own description. */
static gboolean can_hear(const char *sound)
{
	GstElement *e = gst_parse_bin_from_description(sound, FALSE, NULL);
	if (!e)
		return FALSE;
	gboolean ok = gst_element_set_state(e, GST_STATE_READY) != GST_STATE_CHANGE_FAILURE;
	gst_element_set_state(e, GST_STATE_NULL);
	gst_object_unref(e);
	return ok;
}

Recorder *recorder_new(const char *path, int w, int h, double fps, const char *sound, RecorderDone done, gpointer data,
		       GError **error)
{
	if (!gst_init_check(NULL, NULL, error))
		return NULL;
	gboolean hear = sound && *sound && can_hear(sound);
	g_autoptr(GString) d = g_string_new(NULL);
	g_string_printf(d,
			"appsrc name=src is-live=true format=time do-timestamp=true max-bytes=8000000 leaky-type=upstream "
			"caps=image/jpeg,width=%d,height=%d,framerate=%d/1 ! queue max-size-bytes=0 max-size-buffers=0 "
			"max-size-time=3000000000 ! mux.video_0 qtmux name=mux "
			/* (its index is kept up as it goes, in room left for eleven minutes: a crash loses two seconds) */
			"reserved-max-duration=660000000000 reserved-bytes-per-sec=1500 reserved-moov-update-period=2000000000 ! filesink name=out ", w, h, CLAMP((int)(fps + .5), 1, 60));
	if (hear)
		/* (sound can wait ten seconds for pictures: a camera without any is given up after six. What comes beyond that is
		 * let go, so that the microphone's thread never waits: recorder_stop() has to wait for that thread) */
		g_string_append_printf(d, "%s name=mic ! audioconvert ! audioresample ! audio/x-raw,format=" F32 ",rate=48000,channels=1"
				       " ! identity name=level ! audioconvert ! audio/x-raw,format=S16LE ! queue leaky=upstream "
				       "max-size-bytes=0 max-size-buffers=0 max-size-time=10000000000 ! mux.audio_0", sound);
	GstElement *pipe = gst_parse_launch(d->str, error);
	if (!pipe)
		return NULL;
	Recorder *r = g_new0(Recorder, 1);
	r->pipe = pipe;
	r->sound = hear;
	r->gain = 1;
	r->done = done;
	r->data = data;
	r->src = gst_bin_get_by_name(GST_BIN(pipe), "src");
	r->mic = gst_bin_get_by_name(GST_BIN(pipe), "mic");
	GstElement *out = gst_bin_get_by_name(GST_BIN(pipe), "out");
	g_object_set(out, "location", path, NULL);
	gst_object_unref(out);
	GstElement *level = gst_bin_get_by_name(GST_BIN(pipe), "level");
	if (level) {
		GstPad *p = gst_element_get_static_pad(level, "src");
		gst_pad_add_probe(p, GST_PAD_PROBE_TYPE_BUFFER, on_sound, r, NULL);
		gst_object_unref(p);
		gst_object_unref(level);
	}
	/* (paused, the microphone is open but nothing is heard or written yet) */
	if (gst_element_set_state(pipe, GST_STATE_PAUSED) == GST_STATE_CHANGE_FAILURE) {
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, _("The video couldn’t be started."));
		recorder_free(r);
		return NULL;
	}
	return r;
}

gboolean recorder_play(Recorder *r, GError **error)
{
	GstBus *bus = gst_element_get_bus(r->pipe);
	r->watch = gst_bus_add_watch(bus, on_bus, r);
	gst_object_unref(bus);
	if (gst_element_set_state(r->pipe, GST_STATE_PLAYING) != GST_STATE_CHANGE_FAILURE)
		return TRUE;
	g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, _("The video couldn’t be started."));
	return FALSE;
}

/* (The film's own clock times it: the microphone's, when there is one.) */
void recorder_frame(Recorder *r, GBytes *jpeg)
{
	if (r->stopping)
		return;
	GstBuffer *b = gst_buffer_new_wrapped_bytes(jpeg);
	GstFlowReturn f;
	g_signal_emit_by_name(r->src, "push-buffer", b, &f);
	gst_buffer_unref(b);
	r->frames++;
}

gboolean recorder_has_sound(Recorder *r) { return r->sound; }

static gboolean too_late(gpointer u)
{
	Recorder *r = u;
	r->late = 0;
	finish(r, _("The video couldn’t be finished."));
	return G_SOURCE_REMOVE;
}

/* This is the window's thread, so nothing here waits for the film, which may be waiting itself: for a slow disk, or for the next
 * picture of a camera that has fallen silent. The microphone's thread is never held up by it. It ends first: with the pictures at
 * their end the film goes on, and more sound, after a part that was let go, would be a gap, which the film can't have. The
 * pictures' thread may be held up: appsrc is only left word that no more come. */
void recorder_stop(Recorder *r)
{
	if (r->stopping)
		return;
	r->stopping = TRUE;
	r->late = g_timeout_add_seconds(20, too_late, r);
	if (r->mic)
		gst_element_send_event(r->mic, gst_event_new_eos());
	GstFlowReturn f;
	g_signal_emit_by_name(r->src, "end-of-stream", &f);
}

void recorder_free(Recorder *r)
{
	if (!r)
		return;
	if (r->watch)
		g_source_remove(r->watch);
	if (r->late)
		g_source_remove(r->late);
	gst_element_set_state(r->pipe, GST_STATE_NULL);
	gst_object_unref(r->src);
	gst_clear_object(&r->mic);
	gst_object_unref(r->pipe);
	g_free(r);
}
