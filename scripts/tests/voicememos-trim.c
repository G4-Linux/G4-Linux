/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The last step of trimming in Voice Memos (apps/voicememos/audio.c): the whole recording to the Trash, the trimmed one in its
 * place. voicememos-trim.sh runs it.
 *   voicememos-trim RECORDING TRIMMED */
#include "audio.c"
#include <stdio.h>

static gboolean trimmed;
static void done(gboolean ok, GByteArray *peaks, gint64 samples, gpointer u) { (void)peaks; (void)samples; (void)u; trimmed = ok; }

int main(int argc, char **argv)
{
	if (argc != 3)
		return 2;
	gst_init(NULL, NULL);
	Decode *d = g_new0(Decode, 1);
	d->pipe = gst_pipeline_new(NULL);
	d->peaks.peaks = g_byte_array_new();
	d->out = g_strdup(argv[1]);
	d->tmp = g_strdup(argv[2]);
	d->done = done;
	on_trim_written(d, TRUE, NULL);
	puts(trimmed ? "trimmed" : "not trimmed");
	return 0;
}
