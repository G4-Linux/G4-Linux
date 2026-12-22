/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Files: a song's or film's length, a JPEG's way up, as the preview pane reads them. */
#include "media.c"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	g_setenv("PATH", "/nowhere", TRUE);             /* (no ffprobe) */
	g_autofree char *f = g_strdup_printf("%s/fuzz-%d.bin", g_get_tmp_dir(), (int)getpid());
	g_file_set_contents(f, (const char *)data, size, NULL);
	media_duration_ms(f, size && data[size - 1] & 1 ? "audio/flac" : "audio/mpeg");
	goffset at = 0;
	if (media_jpeg_orientation(f, &at, NULL))
		g_assert(at > 0 && (gsize)at + 1 < size);
	unlink(f);
	return 0;
}
