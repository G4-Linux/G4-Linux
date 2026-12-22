/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * What the App Store's Open button may run. Its list of apps comes from the website, over
 * HTTPS but unsigned, so that new ones show at once. What it says to run is trusted only as
 * far as the system itself vouches for it:
 *   - as the list that came with the system has it, for the same package; or, for an app
 *     that list doesn't have yet,
 *   - one program's name and nothing more, which that installed (signed) package put in
 *     /usr/bin or /usr/games.
 * Anything else has no Open button: the app is opened from Launchpad.
 */
#pragma once
#include <glib.h>
#include <glob.h>
#include <string.h>

static gboolean open_vouched(GKeyFile *shipped, const char *package, const char *open, const char *pkgdb)
{
	if (!open || !*open || !package)
		return FALSE;
	g_auto(GStrv) groups = g_key_file_get_groups(shipped, NULL);
	for (char **g = groups; *g; g++) {
		g_autofree char *p = g_key_file_get_string(shipped, *g, "package", NULL), *o = g_key_file_get_string(shipped, *g, "open", NULL);
		if (p && o && !strcmp(p, package) && !strcmp(o, open))
			return TRUE;
	}
	if (!g_regex_match_simple("^[A-Za-z0-9][A-Za-z0-9._+-]*$", open, G_REGEX_DOLLAR_ENDONLY, 0) ||
	    !g_regex_match_simple("^[a-z0-9-]+/[A-Za-z0-9][A-Za-z0-9_+-]*$", package, G_REGEX_DOLLAR_ENDONLY, 0))
		return FALSE;
	/* Portage's record of the files it installed: "obj /usr/bin/NAME MD5 TIME", "sym /usr/bin/NAME -> ...". */
	g_autofree char *pattern = g_strdup_printf("%s/%s-[0-9]*/CONTENTS", pkgdb, package);
	gboolean yes = FALSE;
	glob_t found;
	if (!glob(pattern, 0, NULL, &found))
		for (size_t i = 0; !yes && i < found.gl_pathc; i++) {
			g_autofree char *text = NULL;
			if (!g_file_get_contents(found.gl_pathv[i], &text, NULL, NULL))
				continue;
			static const char *const in[] = {"obj /usr/bin/", "sym /usr/bin/", "obj /usr/games/", "obj /usr/games/bin/"};
			for (guint k = 0; !yes && k < G_N_ELEMENTS(in); k++) {
				g_autofree char *line = g_strconcat("\n", in[k], open, " ", NULL);
				yes = strstr(text, line) || g_str_has_prefix(text, line + 1);
			}
		}
	globfree(&found);
	return yes;
}
