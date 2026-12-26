// SPDX-License-Identifier: GPL-2.0-or-later
/* g4-shell's own icon_named, asked for pictures by path (launcher-pictures.sh).
 *   launcher-pictures THEMES NAME...   one line each: NAME, then the colour in its middle, or "none" */
#define main shell_main
#include "g4-shell.c"
#undef main

int main(int argc, char **argv)
{
	gtk_init(&argc, &argv);
	GtkIconTheme *t = gtk_icon_theme_get_default();
	const char *dirs[] = {argv[1]};
	gtk_icon_theme_set_search_path(t, dirs, 1);
	for (int i = 2; i < argc; i++) {
		cairo_surface_t *s = icon_named(argv[i]);
		g_autofree char *base = g_path_get_basename(argv[i]);
		if (!s) {
			printf("%s none\n", base);
			continue;
		}
		cairo_surface_flush(s);
		guint32 c = *(guint32 *)(cairo_image_surface_get_data(s) + cairo_image_surface_get_height(s) / 2 * cairo_image_surface_get_stride(s) +
					  cairo_image_surface_get_width(s) / 2 * 4);
		printf("%s %06x\n", base, c & 0xffffff);
		cairo_surface_destroy(s);
	}
	return 0;
}
