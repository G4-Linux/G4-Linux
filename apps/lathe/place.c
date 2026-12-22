/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Places in a program's output: "src/main.c:12:5: error: ..." and other tools' ways of saying
 * it. No GTK here: tests/test-core.c checks it. */
#include "place.h"

#include <stdlib.h>
#include <string.h>

static const char *const patterns[] = {
	/* GCC, Clang, Go, shellcheck -f gcc, ld with a line, GNU make's own (Makefile:3: ***) */
	"^\\s*(?<p>[^\\s:()'\"][^:()'\"]*):(?<l>\\d+)(?::(?<c>\\d+))?:\\s*(?:(?<k>fatal error|error|warning|note|info)\\b[^:]*:)?\\s*(?<t>.*)$",
	/* Python's traces */
	"^\\s*File \"(?<p>[^\"]+)\", line (?<l>\\d+)(?<c>)(?<k>)(?<t>.*)$",
	/* Rust's, below its message */
	"^\\s*--> (?<p>[^:]+):(?<l>\\d+):(?<c>\\d+)(?<k>)(?<t>)$",
	/* a shell script's */
	"^(?<p>[^:\\s][^:]*): line (?<l>\\d+):(?<c>)(?<k>)\\s*(?<t>.*)$",
	/* TypeScript's */
	"^(?<p>[^\\s:()]+)\\((?<l>\\d+),(?<c>\\d+)\\):\\s*(?:(?<k>error|warning)\\b[^:]*:)?\\s*(?<t>.*)$",
};

static GRegex *re[G_N_ELEMENTS(patterns)];

static char *resolve(const char *p, const char *dir, const char *root)
{
	const char *const in[] = {dir, root};
	if (g_path_is_absolute(p))
		return g_file_test(p, G_FILE_TEST_IS_REGULAR) ? g_strdup(p) : NULL;
	for (int i = 0; i < 2; i++) {
		if (!in[i])
			continue;
		g_autofree char *j = g_build_filename(in[i], p, NULL), *full = g_canonicalize_filename(j, NULL);
		if (g_file_test(full, G_FILE_TEST_IS_REGULAR))
			return g_steal_pointer(&full);
	}
	return NULL;
}

gboolean place_find(const char *line, const char *dir, const char *root, char **path, int *l, int *c, int *severity, char **text)
{
	if (!strpbrk(line, "0123456789") || strlen(line) > 4000)
		return FALSE;
	for (guint i = 0; i < G_N_ELEMENTS(patterns); i++) {
		if (!re[i])
			re[i] = g_regex_new(patterns[i], G_REGEX_OPTIMIZE, 0, NULL);
		g_autoptr(GMatchInfo) m = NULL;
		if (!g_regex_match(re[i], line, 0, &m))
			continue;
		g_autofree char *p = g_match_info_fetch_named(m, "p"), *ln = g_match_info_fetch_named(m, "l"), *cn = g_match_info_fetch_named(m, "c"),
				*k = g_match_info_fetch_named(m, "k");
		char *full = resolve(p, dir, root);
		if (!full)
			continue;
		*path = full;
		*l = atoi(ln);
		*c = cn ? atoi(cn) : 0;
		*severity = !k || !*k ? 0 : strstr(k, "error") ? 1 : *k == 'w' ? 2 : 3;
		if (text)
			*text = g_match_info_fetch_named(m, "t");
		return TRUE;
	}
	return FALSE;
}

char *place_dir(const char *line, gboolean *leaves)
{
	const char *p = strstr(line, ": Entering directory "), *q = strstr(line, ": Leaving directory ");
	const char *s = p ? p + 21 : q ? q + 20 : NULL;
	if (!s || !g_strrstr_len(line, 16, "make") || !*s)
		return NULL;
	*leaves = !p;
	s++;                            /* (a quote on each side, ' or `) */
	return g_strndup(s, strcspn(s, "'"));
}
