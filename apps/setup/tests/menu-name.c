// SPDX-License-Identifier: GPL-2.0-or-later
/* g4-shell as it is, telling menu-name.sh which program its menu bar names: "bar: NAME" each time that changes.
 * With --programs it's no shell: the programs in Applications (with Utilities), and those Search and Launchpad have. */
#define main shell_main
#include "g4-shell.c"
#undef main

static gboolean say(gpointer u)
{
	static char *last;
	(void)u;
	const char *now = app_label && gtk_widget_get_visible(app_item) ? gtk_label_get_text(GTK_LABEL(app_label)) : "";
	if (g_strcmp0(now, last)) {
		g_free(last);
		last = g_strdup(now);
		printf("bar: %s\n", now);
		fflush(stdout);
	}
	return G_SOURCE_CONTINUE;
}

int main(int argc, char **argv)
{
	if (argc > 1 && !strcmp(argv[1], "--programs")) {
		gtk_init(&argc, &argv);
		for (int utilities = 0; utilities < 2; utilities++) {
			GPtrArray *a = app_folder(utilities);
			for (guint i = 0; i < a->len; i++)
				printf("applications: %s\n", ((AppLauncher *)a->pdata[i])->name);
		}
		sr_load_programs();
		for (guint i = 0; i < sr_programs->len; i++)
			printf("search: %s\n", ((Hit *)sr_programs->pdata[i])->name);
		return 0;
	}
	g_timeout_add(100, say, NULL);
	return shell_main(argc, argv);
}
