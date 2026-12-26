/* SPDX-License-Identifier: GPL-2.0-or-later */
/* g4audio.h: playing sound with GStreamer's playbin, as Music does: audio only, its own volume. The same file in
 * each program that has it (the first copy is shell/g4audio.h). What to play next, and the news on the bus, are
 * the program's.
 *
 *   GstElement *bin = g4_audio_new("podcasts", "scaletempo")   NULL if playbin is missing; the filter is one
 *                                      the sound passes through (NULL: none; one not installed is left out)
 *   g4_audio_volume(bin, 0..1)         a gentler curve than straight, as the ear hears it
 *   g4_audio_position(bin, &pos, &len) seconds; FALSE if it isn't known yet (len 0: not known)
 *   g4_audio_seek(bin, pos, rate)      go there, at that speed; FALSE if it can't be done
 *   g4_audio_source(src, agent)        from "source-setup": who asks, and how long to wait for an answer
 *
 * No timers here: a program that shows the time asks for it while something plays and can be seen. */
#ifndef G4AUDIO_H
#define G4AUDIO_H
#include <gst/gst.h>

#define G4_AUDIO_FLAGS (0x02 | 0x10)     /* the sound, and a volume of its own (playbin's GstPlayFlags) */

G_GNUC_UNUSED static GstElement *g4_audio_new(const char *name, const char *filter)
{
	GstElement *bin = gst_element_factory_make("playbin", name);
	if (!bin)
		return NULL;
	g_object_set(bin, "flags", G4_AUDIO_FLAGS, NULL);
	GstElement *f = filter ? gst_element_factory_make(filter, NULL) : NULL;
	if (f)
		g_object_set(bin, "audio-filter", f, NULL);
	return bin;
}

G_GNUC_UNUSED static void g4_audio_volume(GstElement *bin, double v)
{
	v = CLAMP(v, 0, 1);
	g_object_set(bin, "volume", v * v, NULL);
}

G_GNUC_UNUSED static gboolean g4_audio_position(GstElement *bin, double *pos, double *len)
{
	gint64 a = 0, b = 0;
	*pos = *len = 0;
	if (!gst_element_query_position(bin, GST_FORMAT_TIME, &a))
		return FALSE;
	if (gst_element_query_duration(bin, GST_FORMAT_TIME, &b) && b > 0)
		*len = b / (double)GST_SECOND;
	*pos = a / (double)GST_SECOND;
	return TRUE;
}

G_GNUC_UNUSED static gboolean g4_audio_seek(GstElement *bin, double pos, double rate)
{
	return gst_element_seek(bin, rate, GST_FORMAT_TIME, GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_KEY_UNIT, GST_SEEK_TYPE_SET,
				(gint64)(MAX(0, pos) * GST_SECOND), GST_SEEK_TYPE_NONE, 0);
}

G_GNUC_UNUSED static void g4_audio_source(GstElement *src, const char *agent)
{
	GObjectClass *k = G_OBJECT_GET_CLASS(src);
	if (g_object_class_find_property(k, "user-agent"))
		g_object_set(src, "user-agent", agent, NULL);
	/* (seconds, as HTTP takes them. RTSP's and UDP's own is a 64-bit number of something else: this one, on a G4,
	 * would take the end mark for its other half) */
	GParamSpec *wait = g_object_class_find_property(k, "timeout");
	if (wait && wait->value_type == G_TYPE_UINT)
		g_object_set(src, "timeout", 20, NULL);
}
#endif
