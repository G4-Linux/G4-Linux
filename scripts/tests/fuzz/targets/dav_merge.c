/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Calendar and Contacts: a card or event changed both here and on the server, put together.
 * Three texts, split at lines of "%%": as last synced, ours, theirs. */
#include "merge.c"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	g_autofree char *s = g_strndup((const char *)data, size);
	g_auto(GStrv) f = g_strsplit(s, "\n%%\n", 3);
	if (g_strv_length(f) < 3)
		return 0;
	for (int way = 0; way < 2; way++) {
		g_autofree char *m = dav_merge(*f[0] ? f[0] : NULL, f[1 + way], f[2 - way]);
		if (!m)
			continue;
		g_assert(strlen(m) <= 4 * size + 1000);
		g_autofree char *again = dav_merge(m, m, m);
		g_assert(!g_strcmp0(again, m) && dav_same(m, m));
	}
	for (int i = 0; i < 3; i++) {
		g_autofree char *c = dav_second_copy(f[i], "new"), *t = dav_item_title(c ? c : f[i]);
		g_assert(t && *t);
		Node *n = c ? parse(c) : NULL;
		g_assert(!c || n);
		node_free(n);
	}
	return 0;
}
