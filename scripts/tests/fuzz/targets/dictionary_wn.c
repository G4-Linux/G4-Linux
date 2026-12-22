/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Dictionary: its data files (index, data, exceptions and pronunciations, split at lines of
 * "%%"), and the word looked up (the first line). */
#include "wn.c"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	g_autofree char *s = g_strndup((const char *)data, size);
	g_auto(GStrv) f = g_strsplit(s, "\n%%\n", 5);
	if (g_strv_length(f) < 3)
		return 0;
	File *to[] = {NULL, &idx[0], &dat[0], &exc[0], &pron};
	guint n = g_strv_length(f);
	for (guint i = 1; i < n; i++) {
		to[i]->n = strlen(f[i]);
		to[i]->p = to[i]->n ? g_memdup2(f[i], to[i]->n) : NULL;   /* (no NUL after it, as mapped) */
	}
	idx[2] = idx[0], dat[2] = dat[0];
	state = 1;
	if (g_utf8_validate(f[0], -1, NULL)) {
		wn_entry_free(wn_lookup(f[0]));
		int found;
		g_ptr_array_unref(wn_prefix(f[0], 50, &found));
		g_free(wn_base(f[0]));
		g_free(wn_pronounce(f[0]));
	}
	for (guint i = 1; i < 5; i++) {
		g_free((char *)to[i]->p);
		*to[i] = (File){0};
	}
	idx[2] = dat[2] = (File){0};
	return 0;
}
