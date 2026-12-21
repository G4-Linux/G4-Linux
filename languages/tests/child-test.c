/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A German session: our program writes 1.5 for programs, also once GTK has started and the locale is set again, and
 * the programs it starts (AbiWord, Gnumeric) get the person's own numbers, 1,5. run.sh runs it; "child" is the other
 * program, which knows nothing of g4tr.h. */
#include <gtk/gtk.h>
#include <locale.h>
#include <unistd.h>

static int child(void)
{
	setlocale(LC_ALL, "");
	printf("%.1f", 1.5);
	return 0;
}

#include "../g4tr.h"

static int bad;
static void same(const char *what, const char *got, const char *want)
{
	if (g_strcmp0(got, want))
		bad++, printf("FAIL %s: \"%s\", not \"%s\"\n", what, got, want);
}
static void ours(const char *when)
{
	g_autofree char *s = g_strdup_printf("%.1f", 1.5);
	same(when, s, "1.5");
}

int main(int argc, char **argv)
{
	if (argc > 1 && !strcmp(argv[1], "child"))
		return child();
	gboolean again = argc > 1 && !strcmp(argv[1], "again"), late = argc > 1 && !strcmp(argv[1], "late");
	const char *kid[] = {"/proc/self/exe", "child", NULL};
	g_autofree char *self = g_file_read_link("/proc/self/exe", NULL), *out = NULL, *out2 = NULL;
	kid[0] = self;
	if (late)                       /* (a program that only has menus: g4_menus_set calls g4_tr_init after GTK has started) */
		gtk_init_check(&argc, &argv);
	g4_tr_init();
	ours("after g4_tr_init");
	gtk_init_check(&argc, &argv);
	ours("after gtk_init");
	setlocale(LC_ALL, "");          /* (some programs do) */
	ours("after the program's own setlocale");
	same("words", setlocale(LC_MESSAGES, NULL), "de_DE.UTF-8");

	g_spawn_sync(NULL, (char **)kid, NULL, 0, NULL, NULL, &out, NULL, NULL, NULL);
	same("a program started with g_spawn", out, "1,5");
	g_autoptr(GSubprocess) p = g_subprocess_newv(kid, G_SUBPROCESS_FLAGS_STDOUT_PIPE, NULL);
	if (p)
		g_subprocess_communicate_utf8(p, NULL, NULL, &out2, NULL, NULL);
	same("a program started with GSubprocess", out2, "1,5");
	ours("after starting them");
	if (!again && !late) {          /* the shell starts itself again: the person's choice is still theirs */
		fflush(stdout);
		if (bad)
			return 1;
		execl(self, self, "again", NULL);
	}
	printf("children, %s: %d failed\n", late ? "GTK started first" : "and after starting itself again", bad);
	return bad != 0;
}
