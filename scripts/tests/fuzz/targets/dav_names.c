/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Calendar and Contacts: the names a server gives its items, made into files. Lines are
 * hrefs; nothing may land outside the calendar's folder. */
#include "sync.c"
#include "outside.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	if (!size || size > 8192)
		return 0;
	outside_begin("names");
	g_autofree char *s = g_strndup((const char *)data + 1, size - 1);
	SyncTarget t = {.kind = data[0] & 1 ? DAV_CARDDAV : DAV_CALDAV};
	Coll c = {.t = &t, .dir = inside, .coll = "https://dav.example/c/x/"};
	c.items = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)item_free);
	c.file_of = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	const char *d = t.kind == DAV_CALDAV ? "BEGIN:VCALENDAR\n" : "BEGIN:VCARD\n";
	g_auto(GStrv) l = g_strsplit(s, "\n", 40);
	for (int i = 0; l[i]; i++) {
		got_item(l[i], "e", d, strlen(d), &c);
		g_autofree char *n = vdir_item_name(l[i], ".ics");
		g_assert(!strchr(n, '/') && n[0] != '.' && strlen(n) < 250);
	}
	GHashTableIter it;
	gpointer k;
	g_hash_table_iter_init(&it, c.items);
	while (g_hash_table_iter_next(&it, &k, NULL))
		g_assert(!strchr(k, '/') && *(char *)k != '.');
	GKeyFile *kf = g_key_file_new();
	save_items(&c, kf);
	load_items(&c, kf);
	g_key_file_unref(kf);
	g_hash_table_unref(c.items);
	g_hash_table_unref(c.file_of);
	outside_check();
	return 0;
}
