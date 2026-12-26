/* SPDX-License-Identifier: GPL-2.0-or-later */
/* theme-ready NAME [VARIANT]: every rule of a GTK theme as GTK prints it, with what each sets. For theme-ready.sh. */
#include <gtk/gtk.h>
int main(int argc, char **argv)
{
	if (argc < 2 || !gtk_init_check(&argc, &argv))
		return 2;
	char *s = gtk_css_provider_to_string(gtk_css_provider_get_named(argv[1], argc > 2 ? argv[2] : NULL));
	puts(s);
	g_free(s);
	return 0;
}
