/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Photos: a picture's head. As a file, and its EXIF block alone in memory of just its size. */
#include "exif.c"

static void words(const Exif *x)
{
	g_assert(memchr(x->make, 0, sizeof x->make) && memchr(x->model, 0, sizeof x->model) && memchr(x->lens, 0, sizeof x->lens));
	g_assert(g_utf8_validate(x->make, -1, NULL) && g_utf8_validate(x->model, -1, NULL) && g_utf8_validate(x->lens, -1, NULL));
	g_free(exif_exposure_words(x->exposure));
	if (x->has_gps)
		g_free(exif_place_words(x->lat, x->lon));
	orient_turned_left(x->orient);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	Exif x;
	memset(&x, 0, sizeof x);
	guint8 *t = g_memdup2(data, size);
	if (exif_parse_tiff(t, size, &x, 0))
		words(&x);
	g_free(t);
	if (size > 3 && data[0] == 0xff) {
		g_autofree char *f = g_strdup_printf("%s/fuzz-%d.jpg", g_get_tmp_dir(), (int)getpid());
		g_file_set_contents(f, (const char *)data, size, NULL);
		if (exif_read(f, &x))
			g_assert(x.w > 0 && x.h > 0);
		words(&x);
		unlink(f);
	}
	return 0;
}
