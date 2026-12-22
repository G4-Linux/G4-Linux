/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The shell: a program's notification: its body's markup, and its picture's sizes (six
 * 32-bit numbers, then the bytes). build.sh takes the two functions out of notify.h. */
#include <gtk/gtk.h>
#include <string.h>
#include "shell_notes.part.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	if (size < 25)
		return 0;
	gint32 v[6];
	memcpy(v, data, 24);
	GVariant *g = g_variant_ref_sink(g_variant_new("(iiibii@ay)", v[0], v[1], v[2], v[3] & 1, v[4], v[5],
						       g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, data + 24, size - 24, 1)));
	GdkPixbuf *p = note_image_data(g);
	if (p) {
		GdkPixbuf *s = gdk_pixbuf_scale_simple(p, 32, 32, GDK_INTERP_BILINEAR);
		g_clear_object(&s);
		g_object_unref(p);
	}
	g_variant_unref(g);
	g_autofree char *raw = g_strndup((const char *)data + 24, size - 24), *t = g_utf8_make_valid(raw, -1), *m = note_markup(t);
	g_assert(pango_parse_markup(m, -1, 0, NULL, NULL, NULL, NULL));
	return 0;
}
