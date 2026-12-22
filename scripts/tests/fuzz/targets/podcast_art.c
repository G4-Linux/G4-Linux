/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Podcasts: a show's artwork, made the sizes shown. */
#include "art.c"

const char *cache_dir(void) { return g_get_tmp_dir(); }

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	for (int square = 0; square < 2; square++) {
		cairo_surface_t *s = art_decode(data, size, ART_GRID, ART_GRID, square);
		if (!s)
			continue;
		int w = cairo_image_surface_get_width(s), h = cairo_image_surface_get_height(s);
		g_assert(w <= ART_GRID && h <= ART_GRID && (!square || (w == ART_GRID && h == ART_GRID)));
		cairo_surface_destroy(s);
	}
	return 0;
}
