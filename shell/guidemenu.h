/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * guidemenu.h: the guide (g4-guide, apps/guide) in the menu bar and in Search. Included by g4-shell.c
 * before search.h.
 *
 * Every program in front has a Help menu, last in the bar: NAME Help (Command-?), when the guide has a
 * page about it, then the guide itself and its keyboard shortcuts. It's the shell's, not each program's: so
 * Terminal, Browser and the App Store's programs, which offer no menus or none of ours, have it as well. A
 * program with a Help menu of its own keeps that one.
 *
 * Which pages there are, and which programs they're about, is in the guide's list,
 * /usr/share/g4linux/guide/topics: read once, when it's first needed. No guide installed: no Help menu.
 */
#include "g4tr.h"

static struct {
	gboolean read;
	GKeyFile *k;
	char **ids;
} gd;

static gboolean guide_there(void)
{
	if (gd.read)
		return gd.ids != NULL;
	gd.read = TRUE;
	const char *dir = g_getenv("G4_GUIDE_DIR");     /* (the tests) */
	g_autofree char *f = g_build_filename(dir ? dir : "/usr/share/g4linux/guide", "topics", NULL);
	gd.k = g_key_file_new();
	if (g_key_file_load_from_file(gd.k, f, G_KEY_FILE_KEEP_TRANSLATIONS, NULL))
		gd.ids = g_key_file_get_groups(gd.k, NULL);
	return gd.ids != NULL;
}

/* Does a page say it's about PROGRAM ("g4-files")? */
static gboolean guide_about(const char *program)
{
	gsize n = program ? strlen(program) : 0;
	for (int i = 0; n && guide_there() && gd.ids[i]; i++) {
		g_auto(GStrv) apps = g_key_file_get_string_list(gd.k, gd.ids[i], "Apps", NULL, NULL);
		for (char **a = apps; a && *a; a++)
			if (!strncmp(*a, program, n) && (!(*a)[n] || (*a)[n] == '#'))
				return TRUE;
	}
	return FALSE;
}

static void guide_open(const char *option, const char *what)
{
	g_autofree char *q = what ? g_shell_quote(what) : NULL, *cmd = g_strdup_printf("exec g4-guide %s%s", option, q ? q : "");
	run(cmd);
}

/* The program in front, as the guide knows it (NULL: none, or not about it). */
static char *guide_front(void)
{
	g_autofree char *name = NULL, *class = NULL;
	if (last_active)
		window_class(last_active, &name, &class);
	return guide_about(name) ? g_steal_pointer(&name) : NULL;
}

/* Help: the page about the program in front, or the guide's first. */
static void guide_help(void)
{
	g_autofree char *program = guide_front();
	guide_open(program ? "--for " : "", program);
}

static void guide_keys_grab(void) { grab_combo(XK_question, Mod4Mask | ShiftMask); }

/* Command-?, on whichever key the "?" is with Shift. */
static gboolean guide_key(const XKeyEvent *k, unsigned int mods)
{
	return mods == (Mod4Mask | ShiftMask) && XkbKeycodeToKeysym(dpy, k->keycode, 0, 1) == XK_question && guide_there();
}
