/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Pictures: a JPEG's camera details put in another made from it. */
#include "jpegmeta.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	static const guint8 to[] = {0xff, 0xd8, 0xff, 0xe0, 0, 4, 1, 2, 0xff, 0xd9};
	guint8 *in = g_memdup2(data, size);
	GByteArray *a = jpeg_with_meta(in, size, to, sizeof to), *b = jpeg_with_meta(in, size, in, size);
	if (a)
		g_byte_array_unref(a);
	if (b)
		g_byte_array_unref(b);
	jm_tidy(in, size);
	g_free(in);
	return 0;
}
