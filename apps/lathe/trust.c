/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Does the person trust this project? A folder from somewhere else can hold programs that run
 * by themselves: git's settings and hooks name them, and a language server loads plug-ins,
 * modules and settings it finds there. So neither is used until the person has said yes, once
 * for the project; and git's are asked about again when they change. */
#include "lathe.h"

#include <glib/gstdio.h>
#include <string.h>
#include "g4tr.h"

#define LINES 12        /* as many settings as the question lists */

static char *trust_file(void) { return g_build_filename(g_get_user_config_dir(), "g4linux", "lathe-trust.ini", NULL); }
static char *sum_of(const char *s) { return g_compute_checksum_for_string(G_CHECKSUM_SHA256, s, -1); }

gboolean trust_has(const char *group, const char *dir, const char *what)
{
	g_autofree char *f = trust_file(), *key = sum_of(dir), *sum = sum_of(what);
	g_autoptr(GKeyFile) k = g_key_file_new();
	g_key_file_load_from_file(k, f, G_KEY_FILE_NONE, NULL);
	g_autofree char *was = g_key_file_get_string(k, group, key, NULL);
	return !g_strcmp0(was, sum);
}

void trust_set(const char *group, const char *dir, const char *what)
{
	g_autofree char *f = trust_file(), *key = sum_of(dir), *sum = sum_of(what), *in = g_path_get_dirname(f);
	g_autoptr(GKeyFile) k = g_key_file_new();
	g_key_file_load_from_file(k, f, G_KEY_FILE_NONE, NULL);
	g_key_file_set_string(k, group, key, sum);
	g_mkdir_with_parents(in, 0700);
	g_autoptr(GError) e = NULL;
	if (!g_key_file_save_to_file(k, f, &e))
		g_printerr("g4-lathe: can't keep the answer: %s\n", e->message);
}

/* The folder itself, not only its name: another put in its place is asked about */
static char *folder_id(const char *dir)
{
	GStatBuf st;
	return g_stat(dir, &st) == 0 ? g_strdup_printf("%llu", (unsigned long long)st.st_ino) : NULL;
}

gboolean project_trusted(const char *dir)
{
	g_autofree char *id = folder_id(dir);
	return id && trust_has("Projects", dir, id);
}

/* A setting may be as long as it likes: the first lines, and how many more */
static char *shorter(const char *s)
{
	GString *o = g_string_new(NULL);
	g_auto(GStrv) l = g_strsplit(s, "\n", -1);
	int n = 0, all = 0;
	for (char **p = l; *p; p++)
		all += **p != 0;
	for (char **p = l; *p && n < LINES; p++)
		if (**p) {
			g_autofree char *cut = g_utf8_strlen(*p, -1) > 90 ? g_utf8_substring(*p, 0, 90) : NULL;
			g_string_append_printf(o, "%s%s\n", cut ? cut : *p, cut ? "…" : "");
			n++;
		}
	if (all > n)
		g_string_append_printf(o, P_("and %d more, in .git/config\n", "and %d more, in .git/config\n", all - n), all - n);
	return g_string_free(o, FALSE);
}

gboolean project_ask(Win *w, const char *dir)
{
	/* (what's asked about is what's allowed, though git may be looked at again meanwhile) */
	g_autofree char *risky = g_strdup(git_risky(w)), *list = risky ? shorter(risky) : NULL, *id = folder_id(dir);
	g_autofree char *in = path_in(NULL, dir), *what = g_strdup_printf(_("Do you trust the project in “%s”?"), in);
	g_autofree char *why = g_strconcat(_("If you do, its own git settings are used, and a language server may read it. Both can run programs that came with "
					     "the project. Trust it only if you know where it came from."),
					   list ? "\n\n" : NULL, list ? _("Its git settings that could run something:") : "", "\n", list, NULL);
	w->trust_asked = TRUE;
	ask_wary = TRUE;
	if (ask(w, what, why, _("Not Now"), GTK_RESPONSE_CANCEL, _("Trust"), GTK_RESPONSE_OK, NULL) != GTK_RESPONSE_OK)
		return FALSE;
	if (id)
		trust_set("Projects", dir, id);
	if (risky)
		git_allow(w, risky);
	lsp_trusted(w);
	return TRUE;
}
