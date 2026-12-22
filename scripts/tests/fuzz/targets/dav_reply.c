/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Calendar and Contacts: a CalDAV or CardDAV server's answers. Each is a line, "207 Location",
 * and a body, up to a line of "%%"; the first byte chooses what is asked. */
#include "fakesoup.h"
#include "http.c"

static void item(const char *href, const char *etag, const char *data, gsize len, gpointer u)
{
	g_assert(href && etag && data && strlen(data) == len);
	(*(int *)u)++;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	if (!size)
		return 0;
	answers_from((const char *)data + 1, size - 1);
	Account a = {.id = "a", .user = "me", .caldav = "https://dav.example/c/", .carddav = "https://dav.example/a/"};
	DavClient *c = dav_client_new(&a, "secret");
	GError *e = NULL;
	DavKind k = data[0] & 1 ? DAV_CARDDAV : DAV_CALDAV;
	int n = 0;
	switch (data[0] / 2 % 4) {
	case 0: {
		GPtrArray *f = dav_discover(c, k, &e);
		if (f)
			g_ptr_array_unref(f);
		break;
	}
	case 1: {
		DavCollection *d = dav_collection_info(c, "https://dav.example/c/x/", &e);
		dav_collection_free(d);
		break;
	}
	case 2: {
		GHashTable *l = dav_list(c, "https://dav.example/c/x/", &e);
		if (l)
			g_hash_table_unref(l);
		break;
	}
	case 3: {
		GPtrArray *h = g_ptr_array_new();
		g_ptr_array_add(h, (gpointer)"/c/x/1.ics");
		g_ptr_array_add(h, (gpointer)"/c/x/2.ics");
		dav_fetch(c, k, "https://dav.example/c/x/", h, item, &n, &e);
		g_ptr_array_unref(h);
		break;
	}
	}
	g_clear_error(&e);
	dav_client_free(c);
	return 0;
}
