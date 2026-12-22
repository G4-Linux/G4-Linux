/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Podcasts: a feed, whole and in pieces: what comes of it is the same, however it arrives.
 * The first byte chooses the pieces. */
#include "feed.c"

static void each(const FeedEpisode *e, gpointer u)
{
	const char *all[] = {e->guid, e->title, e->notes, e->link, e->url, e->type, e->art, e->chapters_url, e->chapters};
	static const gsize most[] = {FEED_MAX_URL, FEED_MAX_TITLE, 3 * FEED_MAX_NOTES, FEED_MAX_URL, FEED_MAX_URL, 60, FEED_MAX_URL, FEED_MAX_URL,
				     FEED_MAX_CHAPTERS * (FEED_MAX_TITLE + 20)};
	g_assert(e->url && e->guid && e->title && e->duration >= 0 && e->size >= 0 && e->published >= 0);
	for (guint i = 0; i < G_N_ELEMENTS(all); i++) {
		if (all[i])
			g_assert(g_utf8_validate(all[i], -1, NULL) && strlen(all[i]) <= most[i]);
		g_string_append_printf(u, "%s|", all[i] ? all[i] : "-");
	}
	g_string_append_printf(u, "%d %d %d\n", (int)e->published, (int)e->size, e->duration);
	if (e->chapters)
		g_ptr_array_unref(chapters_from_text(e->chapters));
}

static GString *through(const char *d, gsize n, guint pieces)
{
	GString *s = g_string_new(NULL);
	FeedParser *p = feed_parser_new(each, s);
	guint r = pieces;
	for (gsize at = 0; at < n;) {
		gsize k = pieces ? 1 + (r = r * 1103515245 + 12345) / 65536 % pieces : n;
		k = MIN(k, n - at);
		char *own = g_memdup2(d + at, k);       /* (exactly its size) */
		gboolean more = feed_parser_push(p, own, k);
		g_free(own);
		at += k;
		if (!more)
			break;
	}
	FeedShow *f = feed_parser_end(p);
	const char *all[] = {f->title, f->author, f->about, f->link, f->art};
	for (guint i = 0; i < G_N_ELEMENTS(all); i++)
		g_string_append_printf(s, "%s|", all[i] ? all[i] : "-");
	g_string_append_printf(s, "%d %d %d %d", f->ttl, f->episodes, f->feed, f->cut);
	feed_show_free(f);
	return s;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	if (!size)
		return 0;
	GString *a = through((const char *)data + 1, size - 1, 0), *b = through((const char *)data + 1, size - 1, 1 + data[0]);
	/* (one that breaks off may be read a little further one way than the other) */
	xmlDoc *whole = xmlReadMemory((const char *)data + 1, (int)size - 1, NULL, NULL, XML_PARSE_NONET | XML_PARSE_NOERROR | XML_PARSE_NOWARNING);
	if (whole && strcmp(a->str, b->str))
		g_error("in pieces it's another feed:\n%.600s\n--\n%.600s", a->str, b->str);
	xmlFreeDoc(whole);
	g_string_free(a, TRUE);
	g_string_free(b, TRUE);
	return 0;
}
