/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Podcasts: show notes, OPML, chapters, a web page, dates and addresses. The first letter says which. */
#include "feed.c"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	if (!size)
		return 0;
	g_autofree char *s = g_strndup((const char *)data + 1, size - 1);
	gsize n = strlen(s);
	switch (data[0]) {
	case 'n': {
		Notes *r = notes_read(s, "https://example.org/a/");
		gsize len = strlen(r->text);
		g_assert(g_utf8_validate(r->text, -1, NULL) && len <= 4 * FEED_MAX_NOTES);
		for (guint i = 0; i < r->marks->len; i++) {
			Mark *m = &g_array_index(r->marks, Mark, i);
			g_assert(m->start >= 0 && m->start <= m->end && (gsize)m->end <= len && m->seconds >= 0);
			g_assert(g_utf8_validate(r->text + m->start, m->end - m->start, NULL));
			g_assert(!m->href || g_str_has_prefix(m->href, "http://") || g_str_has_prefix(m->href, "https://") ||
				 !g_ascii_strncasecmp(m->href, "mailto:", 7));
		}
		notes_free(r);
		g_autofree char *l = clean_line(s, FEED_MAX_TITLE);
		g_assert(!l || (g_utf8_validate(l, -1, NULL) && strlen(l) <= FEED_MAX_TITLE && !strpbrk(l, "\t\n\r")));
		break;
	}
	case 'o': {
		GPtrArray *a = opml_read((const char *)data + 1, size - 1);
		if (a) {
			g_assert(a->len <= OPML_MAX_SHOWS);
			g_autofree char *w = opml_write(a, "Shows");
			GPtrArray *b = opml_read(w, strlen(w));
			g_assert(b && b->len == a->len);
			for (guint i = 0; i < a->len; i++)
				g_assert(!strcmp(((OpmlShow *)a->pdata[i])->url, ((OpmlShow *)b->pdata[i])->url));
			g_ptr_array_unref(a);
			g_ptr_array_unref(b);
		}
		break;
	}
	case 'c': {
		g_autofree char *c = chapters_from_json((const char *)data + 1, size - 1);
		g_ptr_array_unref(chapters_from_text(c ? c : s));
		break;
	}
	case 'p': {
		g_autofree char *u = feed_in_page(s, n, "https://example.org/a/b");
		g_assert(!u || g_str_has_prefix(u, "http"));
		break;
	}
	default: {
		g_assert(feed_date(s) >= 0 && feed_duration(s) >= 0);
		g_autofree char *u = clean_url(s, NULL), *v = clean_url(s, "https://example.org/a/b"), *w = u ? clean_url(u, NULL) : NULL;
		g_assert(!u || (w && !strcmp(u, w)));
		g_assert(!v || g_str_has_prefix(v, "http"));
	}
	}
	return 0;
}
