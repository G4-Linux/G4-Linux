/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * RSS and Atom feeds, OPML and chapters. The XML is read with libxml2's SAX parser as it arrives: no tree is
 * made of it, so a long show's feed takes no more memory than one episode. Entities a feed defines for itself
 * are never put in (the "billion laughs"), nothing it names is fetched, and libxml2's own limits on depth and
 * size stay on. A feed with mistakes in it is read as far as it makes sense.
 */
#include "feed.h"
#include <json-glib/json-glib.h>
#include <libxml/HTMLparser.h>
#include <libxml/parser.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "g4tr.h"

/* ---- Words, addresses, dates ---- */

static gboolean unwanted(gunichar c)
{
	return (c < 32) || (c >= 0x7f && c < 0xa0) || c == 0x200e || c == 0x200f || (c >= 0x202a && c <= 0x202e) ||
	       (c >= 0x2066 && c <= 0x2069) || c == 0xfeff || c == 0x2028 || c == 0x2029;
}

/* Up to MAX bytes of S, at the end of a character */
static gsize cut_at(const char *s, gsize len, gsize max)
{
	if (len <= max)
		return len;
	while (max > 0 && ((guchar)s[max] & 0xc0) == 0x80)
		max--;
	return max;
}

char *clean_line(const char *s, gsize max)
{
	if (!s)
		return NULL;
	g_autofree char *ok = g_utf8_make_valid(s, (gssize)cut_at(s, strlen(s), max * 8));
	/* Some feeds write HTML in a title, or write it twice over (&amp;amp;). */
	Notes *n = strpbrk(ok, "<&") ? notes_read(ok, NULL) : NULL;
	const char *in = n ? n->text : ok;
	GString *o = g_string_new(NULL);
	gboolean space = FALSE;
	for (const char *p = in; *p && o->len < max; p = g_utf8_next_char(p)) {
		gunichar c = g_utf8_get_char(p);
		if (g_unichar_isspace(c) || c == '\n') {
			space = o->len > 0;
			continue;
		}
		if (unwanted(c))
			continue;
		if (space)
			g_string_append_c(o, ' ');
		space = FALSE;
		g_string_append_unichar(o, c);
	}
	g_string_truncate(o, cut_at(o->str, o->len, max));
	if (n)
		notes_free(n);
	if (!o->len) {
		g_string_free(o, TRUE);
		return NULL;
	}
	return g_string_free(o, FALSE);
}

char *clean_url(const char *s, const char *base)
{
	if (!s)
		return NULL;
	while (g_ascii_isspace(*s))
		s++;
	gsize len = strlen(s);
	while (len && g_ascii_isspace(s[len - 1]))
		len--;
	if (!len || len > FEED_MAX_URL)
		return NULL;
	g_autofree char *t = g_strndup(s, len);
	for (char *p = t; *p; p++)
		if ((guchar)*p < 32 || *p == 127)
			return NULL;
	const GUriFlags f = G_URI_FLAGS_ENCODED | G_URI_FLAGS_PARSE_RELAXED | G_URI_FLAGS_SCHEME_NORMALIZE;
	g_autoptr(GUri) b = base ? g_uri_parse(base, f, NULL) : NULL;
	g_autoptr(GUri) u = b ? g_uri_parse_relative(b, t, f, NULL) : g_uri_parse(t, f, NULL);
	if (!u || (strcmp(g_uri_get_scheme(u), "http") && strcmp(g_uri_get_scheme(u), "https")))
		return NULL;
	/* (a host with a path that doesn't begin with "/", as a broken address can have, isn't one GLib can write) */
	const char *h = g_uri_get_host(u), *path = g_uri_get_path(u);
	if (!h || !*h || (*path && *path != '/'))
		return NULL;
	char *whole = g_uri_to_string(u);
	if (whole && (strlen(whole) > FEED_MAX_URL || !g_utf8_validate(whole, -1, NULL)))
		g_clear_pointer(&whole, g_free);
	return whole;
}

/* "Tue, 22 Dec 2026 10:00:00 +1300" as RSS has it, loosely, or Atom's "2026-12-22T10:00:00Z" */
gint64 feed_date(const char *s)
{
	static const char months[] = "janfebmaraprmayjunjulaugsepoctnovdec";
	static const struct { const char *name; int mins; } zones[] = {
		{"EST", -300}, {"EDT", -240}, {"CST", -360}, {"CDT", -300}, {"MST", -420}, {"MDT", -360},
		{"PST", -480}, {"PDT", -420}, {"BST", 60}, {"CET", 60}, {"CEST", 120}, {"NZST", 720}, {"NZDT", 780},
	};
	if (!s)
		return 0;
	while (g_ascii_isspace(*s))
		s++;
	if (strlen(s) > 64)
		return 0;
	g_autoptr(GDateTime) d = NULL;
	g_autoptr(GTimeZone) utc = g_time_zone_new_utc();
	if (g_ascii_isdigit(s[0]) && g_ascii_isdigit(s[1]) && g_ascii_isdigit(s[2])) {
		g_autofree char *t = g_strchomp(g_strdup(s));
		char *sp = strchr(t, ' ');
		if (sp)
			*sp = 'T';
		if (strlen(t) == 10) {
			g_autofree char *day = g_strconcat(t, "T00:00:00Z", NULL);
			d = g_date_time_new_from_iso8601(day, utc);
		} else {
			d = g_date_time_new_from_iso8601(t, utc);
		}
	} else {
		const char *comma = strchr(s, ',');
		if (comma)
			s = comma + 1;
		int day = 0, year = 0, h = 0, m = 0, sec = 0, used = 0;
		char mon[4] = "";
		if (sscanf(s, " %2d%*1[- ]%3[A-Za-z]%*[A-Za-z.]%n", &day, mon, &used) < 2 || !used) {
			used = 0;
			if (sscanf(s, " %2d%*1[- ]%3[A-Za-z]%n", &day, mon, &used) < 2 || !used)
				return 0;
		}
		s += used;
		used = 0;
		if (sscanf(s, "%*1[- ]%4d%n", &year, &used) < 1 || !used)
			return 0;
		s += used;
		used = 0;
		if (sscanf(s, " %2d:%2d%n", &h, &m, &used) == 2) {
			s += used;
			used = 0;
			if (sscanf(s, ":%2d%n", &sec, &used) == 1)
				s += used;
		}
		g_autofree char *low = g_ascii_strdown(mon, -1);
		const char *at = strlen(low) == 3 ? strstr(months, low) : NULL;
		if (!at || (at - months) % 3)
			return 0;
		if (year < 100)
			year += year < 70 ? 2000 : 1900;
		while (g_ascii_isspace(*s))
			s++;
		int off = 0;
		if ((*s == '+' || *s == '-') && g_ascii_isdigit(s[1])) {
			int hh = 0, mm = 0;
			if (sscanf(s + 1, "%2d:%2d", &hh, &mm) == 2 || sscanf(s + 1, "%2d%2d", &hh, &mm) >= 1)
				off = (*s == '-' ? -1 : 1) * (CLAMP(hh, 0, 14) * 60 + CLAMP(mm, 0, 59));
		} else {
			for (guint i = 0; i < G_N_ELEMENTS(zones); i++)
				if (!g_ascii_strcasecmp(s, zones[i].name))
					off = zones[i].mins;
		}
		d = g_date_time_new_utc(year, (int)(at - months) / 3 + 1, day, h, m, CLAMP(sec, 0, 59));
		if (d)
			return MAX(1, g_date_time_to_unix(d) - off * 60);
	}
	return d ? MAX(1, g_date_time_to_unix(d)) : 0;
}

/* "3723", "62:03" or "1:02:03" */
int feed_duration(const char *s)
{
	double t = 0;
	int parts = 0;
	while (s && g_ascii_isspace(*s))
		s++;
	while (s && g_ascii_isdigit(*s) && parts < 3) {
		char *end;
		double v = g_ascii_strtod(s, &end);
		if (!isfinite(v) || v < 0 || v > 1e7)
			return 0;
		t = t * 60 + v;
		parts++;
		s = *end == ':' ? end + 1 : NULL;
	}
	return t > 0 && t < 360000 ? (int)t : 0;       /* (a hundred hours) */
}

/* ---- Feeds ---- */

typedef enum { NS_NONE, NS_ITUNES, NS_CONTENT, NS_ATOM, NS_PODCAST, NS_PSC, NS_MEDIA, NS_OTHER } Ns;

struct FeedParser {
	xmlParserCtxtPtr x;
	xmlSAXHandler sax;
	xmlEntity entity;                /* (what an HTML entity a feed uses undeclared stands for: &nbsp;) */
	char entity_text[8];
	FeedEpisodeFunc each;
	gpointer u;
	FeedShow *show;
	FeedEpisode *ep;                 /* the one being read */
	GString *chapters;
	int nchapters, notes_rank, depth;
	int ep_depth, image_depth;       /* the element they began at; 0: not inside one */
	GString *text;                   /* the words of the element being read */
	gsize max;                       /* ...kept so far as this; 0: not wanted */
	gboolean stop;
};

FeedEpisode *feed_episode_copy(const FeedEpisode *e)
{
	FeedEpisode *c = g_memdup2(e, sizeof *e);
	char **words[] = {&c->guid, &c->title, &c->notes, &c->link, &c->url, &c->type, &c->art, &c->chapters_url, &c->chapters};
	for (guint i = 0; i < G_N_ELEMENTS(words); i++)
		*words[i] = g_strdup(*words[i]);
	return c;
}

void feed_episode_free(FeedEpisode *e)
{
	if (!e)
		return;
	g_free(e->guid); g_free(e->title); g_free(e->notes); g_free(e->link); g_free(e->url); g_free(e->type);
	g_free(e->art); g_free(e->chapters_url); g_free(e->chapters);
	g_free(e);
}

void feed_show_free(FeedShow *s)
{
	if (!s)
		return;
	g_free(s->title); g_free(s->author); g_free(s->about); g_free(s->link); g_free(s->art);
	g_free(s);
}

static Ns ns_of(const xmlChar *uri, const xmlChar *prefix)
{
	const char *u = (const char *)uri, *p = (const char *)prefix;
	if (!u && !p)
		return NS_NONE;
	if (u) {
		g_autofree char *low = g_ascii_strdown(u, MIN(strlen(u), 200));
		if (strstr(low, "itunes.com/dtds")) return NS_ITUNES;
		if (strstr(low, "rss/1.0/modules/content")) return NS_CONTENT;
		if (strstr(low, "w3.org/2005/atom")) return NS_ATOM;
		if (strstr(low, "podcastindex.org/namespace") || strstr(low, "podcast-namespace")) return NS_PODCAST;
		if (strstr(low, "podlove.org/simple-chapters")) return NS_PSC;
		if (strstr(low, "search.yahoo.com/mrss")) return NS_MEDIA;
		if (!p) return NS_NONE;
	}
	/* (a prefix used without saying what it is: by its usual meaning) */
	static const struct { const char *p; Ns ns; } usual[] = {
		{"itunes", NS_ITUNES}, {"content", NS_CONTENT}, {"atom", NS_ATOM}, {"podcast", NS_PODCAST}, {"psc", NS_PSC},
		{"media", NS_MEDIA},
	};
	for (guint i = 0; i < G_N_ELEMENTS(usual); i++)
		if (!strcmp(p, usual[i].p))
			return usual[i].ns;
	return NS_OTHER;
}

/* An attribute's value, or NULL (SAX2 gives five pointers for each) */
static char *attr(const xmlChar **a, int n, const char *name)
{
	for (int i = 0; i < n; i++, a += 5)
		if (!strcmp((const char *)a[0], name) && a[4] >= a[3] && a[4] - a[3] <= 4096)
			return g_strndup((const char *)a[3], (gsize)(a[4] - a[3]));
	return NULL;
}

/* (an attribute isn't unescaped of &amp; by SAX2 in every version of libxml2) */
static char *attr_url(const xmlChar **a, int n, const char *name)
{
	g_autofree char *v = attr(a, n, name);
	if (!v)
		return NULL;
	if (strstr(v, "&amp;") || strstr(v, "&#38;")) {
		g_auto(GStrv) one = g_strsplit(v, "&amp;", -1);
		g_autofree char *j = g_strjoinv("&", one);
		g_auto(GStrv) two = g_strsplit(j, "&#38;", -1);
		g_autofree char *k = g_strjoinv("&", two);
		return clean_url(k, NULL);
	}
	return clean_url(v, NULL);
}

static void take(char **to, char *value)
{
	if (*to || !value)
		g_free(value);
	else
		*to = value;
}

static void enclosure(FeedParser *p, const xmlChar **a, int n, const char *url, const char *len)
{
	FeedEpisode *e = p->ep;
	g_autofree char *type = attr(a, n, "type"), *size = attr(a, n, len);
	char *u = attr_url(a, n, url);
	/* (the first that's sound, else the first) */
	gboolean sound = type && g_ascii_strncasecmp(type, "audio/", 6) == 0;
	if (!u || (e->url && !(sound && (!e->type || strncmp(e->type, "audio/", 6))))) {
		g_free(u);
		return;
	}
	g_free(e->url);
	e->url = u;
	g_free(e->type);
	e->type = type ? g_ascii_strdown(type, MIN(strlen(type), 60)) : NULL;
	if (e->type && !g_utf8_validate(e->type, -1, NULL))
		g_clear_pointer(&e->type, g_free);
	gint64 s = size ? g_ascii_strtoll(size, NULL, 10) : 0;
	e->size = s > 0 && s < ((gint64)1 << 40) ? s : 0;
}

/* What an element's words are kept up to: 0, not wanted */
static gsize wanted(FeedParser *p, Ns ns, const char *l)
{
	gboolean plain = ns == NS_NONE || ns == NS_ATOM;
	if (p->ep) {
		if (plain && (!strcmp(l, "title") || !strcmp(l, "guid") || !strcmp(l, "id")))
			return FEED_MAX_URL;
		if ((plain && !strcmp(l, "link")) || (ns == NS_ITUNES && !strcmp(l, "duration")))
			return FEED_MAX_URL;
		if (plain && (!strcmp(l, "pubDate") || !strcmp(l, "published") || !strcmp(l, "updated")))
			return 64;
		if ((ns == NS_CONTENT && !strcmp(l, "encoded")) || (plain && (!strcmp(l, "description") ||
		    !strcmp(l, "content") || !strcmp(l, "summary"))) || (ns == NS_ITUNES && !strcmp(l, "summary")))
			return FEED_MAX_NOTES;
		return 0;
	}
	if (p->image_depth)
		return ns == NS_NONE && !strcmp(l, "url") ? FEED_MAX_URL : 0;
	if ((plain && (!strcmp(l, "title") || !strcmp(l, "link") || !strcmp(l, "logo") || !strcmp(l, "name"))) ||
	    (ns == NS_ITUNES && !strcmp(l, "author")))
		return FEED_MAX_URL;
	if (plain && !strcmp(l, "ttl"))
		return 16;
	if ((plain && (!strcmp(l, "description") || !strcmp(l, "subtitle"))) || (ns == NS_ITUNES && !strcmp(l, "summary")))
		return FEED_MAX_NOTES;
	return 0;
}

static void on_start(void *ctx, const xmlChar *local, const xmlChar *prefix, const xmlChar *uri, int nb_ns,
		     const xmlChar **nss, int na, int nd, const xmlChar **a)
{
	(void)nb_ns; (void)nss; (void)nd;
	FeedParser *p = ctx;
	const char *l = (const char *)local;
	Ns ns = ns_of(uri, prefix);
	gboolean plain = ns == NS_NONE || ns == NS_ATOM;
	p->depth++;
	if (p->stop)
		return;
	if (p->depth == 1)
		p->show->feed = !strcmp(l, "rss") || !strcmp(l, "feed") || !strcmp(l, "RDF");
	if (!p->show->feed) {
		p->stop = TRUE;
		return;
	}
	if (!p->ep && plain && (!strcmp(l, "item") || !strcmp(l, "entry"))) {
		p->ep = g_new0(FeedEpisode, 1);
		p->ep_depth = p->depth;
		p->nchapters = 0;
		p->notes_rank = 0;
		g_string_truncate(p->chapters, 0);
		p->max = 0;
		return;
	}
	if (p->ep) {
		if (plain && !strcmp(l, "enclosure")) {
			enclosure(p, a, na, "url", "length");
		} else if (ns == NS_MEDIA && !strcmp(l, "content") && !p->ep->url) {
			g_autofree char *type = attr(a, na, "type");
			if (type && (g_str_has_prefix(type, "audio/") || g_str_has_prefix(type, "video/")))
				enclosure(p, a, na, "url", "fileSize");
		} else if (plain && !strcmp(l, "link")) {
			g_autofree char *rel = attr(a, na, "rel");
			if (rel && !strcmp(rel, "enclosure"))
				enclosure(p, a, na, "href", "length");
			else if (!rel || !strcmp(rel, "alternate"))
				take(&p->ep->link, attr_url(a, na, "href"));
		} else if (ns == NS_ITUNES && !strcmp(l, "image")) {
			take(&p->ep->art, attr_url(a, na, "href"));
		} else if (ns == NS_PODCAST && !strcmp(l, "chapters")) {
			take(&p->ep->chapters_url, attr_url(a, na, "url"));
		} else if (ns == NS_PSC && !strcmp(l, "chapter") && p->nchapters < FEED_MAX_CHAPTERS) {
			g_autofree char *start = attr(a, na, "start"), *title = attr(a, na, "title");
			g_autofree char *t = clean_line(title, FEED_MAX_TITLE);
			if (start && t && g_ascii_isdigit(*start)) {
				chapter_add(p->chapters, feed_duration(start), t);
				p->nchapters++;
			}
		}
	} else {
		if (ns == NS_ITUNES && !strcmp(l, "image")) {
			char *u = attr_url(a, na, "href");      /* (rather than <image>, which is often small) */
			if (u) {
				g_free(p->show->art);
				p->show->art = u;
			}
		} else if (ns == NS_NONE && !strcmp(l, "image")) {
			p->image_depth = p->depth;
		} else if (plain && !strcmp(l, "link")) {
			g_autofree char *rel = attr(a, na, "rel");
			if (!rel || !strcmp(rel, "alternate"))
				take(&p->show->link, attr_url(a, na, "href"));
		}
	}
	/* (HTML written straight into a feed's notes, unescaped: its words still belong to them) */
	gsize w = wanted(p, ns, l);
	if (w) {
		p->max = w;
		g_string_truncate(p->text, 0);
	}
}

static void on_words(void *ctx, const xmlChar *s, int len)
{
	FeedParser *p = ctx;
	if (p->stop || !p->max || len <= 0 || p->text->len >= p->max)
		return;
	gsize room = p->max - p->text->len;
	g_string_append_len(p->text, (const char *)s, (gssize)cut_at((const char *)s, (gsize)len, room));
	if ((gsize)len > room)
		p->max = MAX(1, p->text->len);           /* (full: nothing after the cut) */
}

static char *words(FeedParser *p)
{
	return g_utf8_make_valid(p->text->str, (gssize)p->text->len);
}

static void episode_done(FeedParser *p)
{
	FeedEpisode *e = p->ep;
	p->ep = NULL;
	p->ep_depth = 0;
	if (e->url) {                    /* (with nothing to play, it isn't an episode) */
		if (!e->title)
			e->title = g_strdup(_("Untitled Episode"));
		if (!e->guid)
			e->guid = g_strdup(e->url);
		if (p->chapters->len)
			e->chapters = g_strdup(p->chapters->str);
		p->each(e, p->u);
		if (++p->show->episodes >= FEED_MAX_EPISODES) {
			p->show->cut = TRUE;
			p->stop = TRUE;
		}
	}
	feed_episode_free(e);
}

static void on_end(void *ctx, const xmlChar *local, const xmlChar *prefix, const xmlChar *uri)
{
	FeedParser *p = ctx;
	const char *l = (const char *)local;
	Ns ns = ns_of(uri, prefix);
	gboolean plain = ns == NS_NONE || ns == NS_ATOM;
	int depth = p->depth--;
	if (p->stop)
		return;
	if (p->ep && depth == p->ep_depth) {
		episode_done(p);
		p->max = 0;
		return;
	}
	if (p->image_depth && depth == p->image_depth)
		p->image_depth = 0;
	if (!p->max || !wanted(p, ns, l))
		return;
	g_autofree char *w = words(p);
	p->max = 0;
	g_string_truncate(p->text, 0);
	if (p->ep) {
		FeedEpisode *e = p->ep;
		if (!strcmp(l, "title")) {
			take(&e->title, clean_line(w, FEED_MAX_TITLE));
		} else if (!strcmp(l, "guid") || !strcmp(l, "id")) {
			take(&e->guid, clean_line(w, FEED_MAX_URL));
		} else if (!strcmp(l, "link")) {
			take(&e->link, clean_url(w, NULL));
		} else if (!strcmp(l, "duration")) {
			e->duration = feed_duration(w);
		} else if (!strcmp(l, "pubDate") || !strcmp(l, "published")) {
			e->published = feed_date(w);
		} else if (!strcmp(l, "updated")) {
			if (!e->published)
				e->published = feed_date(w);
		} else {
			/* The fullest notes: content:encoded, then the description, then a summary */
			int rank = !strcmp(l, "encoded") || !strcmp(l, "content") ? 3 : !strcmp(l, "description") ? 2 : 1;
			if (rank > p->notes_rank && *w) {
				g_free(e->notes);
				e->notes = g_steal_pointer(&w);
				p->notes_rank = rank;
			}
		}
		return;
	}
	FeedShow *s = p->show;
	if (p->image_depth || !strcmp(l, "logo"))
		take(&s->art, clean_url(w, NULL));
	else if (!strcmp(l, "title"))
		take(&s->title, clean_line(w, FEED_MAX_TITLE));
	else if (!strcmp(l, "link"))
		take(&s->link, clean_url(w, NULL));
	else if (!strcmp(l, "author") || !strcmp(l, "name"))
		take(&s->author, clean_line(w, FEED_MAX_TITLE));
	else if (!strcmp(l, "ttl"))
		s->ttl = CLAMP(atoi(w), 0, 10080);
	else if (plain || ns == NS_ITUNES)
		take(&s->about, *w ? g_steal_pointer(&w) : NULL);
}

static xmlEntityPtr on_entity(void *ctx, const xmlChar *name)
{
	FeedParser *p = ctx;
	const htmlEntityDesc *d = htmlEntityLookup(name);
	if (!d)
		return NULL;
	int n = g_unichar_to_utf8(d->value, p->entity_text);
	p->entity_text[n] = 0;
	memset(&p->entity, 0, sizeof p->entity);
	p->entity.type = XML_ENTITY_DECL;
	p->entity.name = name;
	p->entity.etype = XML_INTERNAL_PREDEFINED_ENTITY;
	p->entity.content = p->entity.orig = (xmlChar *)p->entity_text;
	p->entity.length = n;
	return &p->entity;
}

FeedParser *feed_parser_new(FeedEpisodeFunc each, gpointer u)
{
	FeedParser *p = g_new0(FeedParser, 1);
	p->each = each;
	p->u = u;
	p->show = g_new0(FeedShow, 1);
	p->text = g_string_new(NULL);
	p->chapters = g_string_new(NULL);
	p->sax.initialized = XML_SAX2_MAGIC;
	p->sax.startElementNs = on_start;
	p->sax.endElementNs = on_end;
	p->sax.characters = on_words;
	p->sax.cdataBlock = on_words;
	p->sax.getEntity = on_entity;
	return p;
}

static const int XML_OPTIONS = XML_PARSE_NONET | XML_PARSE_RECOVER | XML_PARSE_NOERROR | XML_PARSE_NOWARNING;

gboolean feed_parser_push(FeedParser *p, const char *data, gsize len)
{
	if (p->stop)
		return FALSE;
	if (!p->x) {
		/* (blank lines before the <?xml ...?>, which some feeds have, aren't allowed there) */
		while (len && g_ascii_isspace(*data))
			data++, len--;
		if (!len)
			return TRUE;
		p->x = xmlCreatePushParserCtxt(&p->sax, p, NULL, 0, NULL);
		if (!p->x) {
			p->stop = TRUE;
			return FALSE;
		}
		xmlCtxtUseOptions(p->x, XML_OPTIONS);
	}
	while (len && !p->stop) {
		int n = (int)MIN(len, 65536);
		xmlParseChunk(p->x, data, n, 0);
		data += n;
		len -= (gsize)n;
		if (p->x->disableSAX)
			p->stop = TRUE;          /* (broken past mending) */
	}
	return !p->stop;
}

FeedShow *feed_parser_end(FeedParser *p)
{
	if (p->x) {
		if (!p->stop)
			xmlParseChunk(p->x, NULL, 0, 1);
		if (p->x->myDoc)
			xmlFreeDoc(p->x->myDoc);
		p->x->myDoc = NULL;
		xmlFreeParserCtxt(p->x);
	}
	/* (an episode cut off in the middle isn't kept) */
	feed_episode_free(p->ep);
	g_string_free(p->text, TRUE);
	g_string_free(p->chapters, TRUE);
	FeedShow *s = p->show;
	g_free(p);
	return s;
}

/* ---- A web page's feed ---- */

typedef struct {
	const char *base;
	char *found;
} Page;

static void on_page_tag(void *ctx, const xmlChar *name, const xmlChar **a)
{
	Page *p = ctx;
	if (p->found || !a || g_ascii_strcasecmp((const char *)name, "link"))
		return;
	const char *rel = NULL, *type = NULL, *href = NULL;
	for (; a[0]; a += 2) {
		const char *k = (const char *)a[0], *v = (const char *)a[1];
		if (!g_ascii_strcasecmp(k, "rel")) rel = v;
		else if (!g_ascii_strcasecmp(k, "type")) type = v;
		else if (!g_ascii_strcasecmp(k, "href")) href = v;
	}
	if (rel && type && href && !g_ascii_strcasecmp(rel, "alternate") &&
	    (!g_ascii_strcasecmp(type, "application/rss+xml") || !g_ascii_strcasecmp(type, "application/atom+xml")))
		p->found = clean_url(href, p->base);
}

char *feed_in_page(const char *html, gsize len, const char *base)
{
	Page p = {base, NULL};
	htmlSAXHandler sax;
	memset(&sax, 0, sizeof sax);
	sax.startElement = on_page_tag;
	htmlParserCtxtPtr x = htmlCreatePushParserCtxt(&sax, &p, NULL, 0, NULL, XML_CHAR_ENCODING_UTF8);
	if (!x)
		return NULL;
	htmlCtxtUseOptions(x, HTML_PARSE_NONET | HTML_PARSE_NOERROR | HTML_PARSE_NOWARNING | HTML_PARSE_RECOVER);
	htmlParseChunk(x, html, (int)MIN(len, 1024 * 1024), 1);
	if (x->myDoc)
		xmlFreeDoc(x->myDoc);
	x->myDoc = NULL;
	htmlFreeParserCtxt(x);
	return p.found;
}

/* ---- OPML ---- */

typedef struct {
	GPtrArray *shows;
	GHashTable *seen;
	gboolean opml;
	int depth;
} Opml;

void opml_show_free(OpmlShow *s)
{
	g_free(s->title);
	g_free(s->url);
	g_free(s);
}

static void on_outline(void *ctx, const xmlChar *local, const xmlChar *prefix, const xmlChar *uri, int nb_ns,
		       const xmlChar **nss, int na, int nd, const xmlChar **a)
{
	(void)prefix; (void)uri; (void)nb_ns; (void)nss; (void)nd;
	Opml *o = ctx;
	if (!o->depth++)
		o->opml = !g_ascii_strcasecmp((const char *)local, "opml");
	if (!o->opml || strcmp((const char *)local, "outline") || o->shows->len >= OPML_MAX_SHOWS)
		return;
	char *url = attr_url(a, na, "xmlUrl");
	if (!url)
		url = attr_url(a, na, "xmlurl");
	if (!url)
		url = attr_url(a, na, "xmlURL");
	if (!url || g_hash_table_contains(o->seen, url)) {
		g_free(url);
		return;
	}
	g_autofree char *t = attr(a, na, "title"), *x = attr(a, na, "text");
	OpmlShow *s = g_new0(OpmlShow, 1);
	s->url = url;
	s->title = clean_line(t && *t ? t : x, FEED_MAX_TITLE);
	g_ptr_array_add(o->shows, s);
	g_hash_table_add(o->seen, s->url);
}

GPtrArray *opml_read(const char *data, gsize len)
{
	Opml o = {g_ptr_array_new_with_free_func((GDestroyNotify)opml_show_free), g_hash_table_new(g_str_hash, g_str_equal), FALSE, 0};
	xmlSAXHandler sax;
	memset(&sax, 0, sizeof sax);
	sax.initialized = XML_SAX2_MAGIC;
	sax.startElementNs = on_outline;
	while (len && g_ascii_isspace(*data))
		data++, len--;
	len = MIN(len, OPML_MAX_BYTES);
	xmlParserCtxtPtr x = xmlCreatePushParserCtxt(&sax, &o, NULL, 0, NULL);
	if (x) {
		xmlCtxtUseOptions(x, XML_OPTIONS);
		xmlParseChunk(x, data, (int)len, 1);
		if (x->myDoc)
			xmlFreeDoc(x->myDoc);
		x->myDoc = NULL;
		xmlFreeParserCtxt(x);
	}
	g_hash_table_unref(o.seen);
	if (!o.opml) {
		g_ptr_array_unref(o.shows);
		return NULL;
	}
	return o.shows;
}

char *opml_write(GPtrArray *shows, const char *title)
{
	g_autofree char *t = g_markup_escape_text(title, -1);
	GString *s = g_string_new("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<opml version=\"2.0\">\n");
	g_string_append_printf(s, "  <head><title>%s</title></head>\n  <body>\n", t);
	for (guint i = 0; i < shows->len; i++) {
		OpmlShow *o = shows->pdata[i];
		g_autofree char *n = g_markup_escape_text(o->title ? o->title : o->url, -1), *u = g_markup_escape_text(o->url, -1);
		g_string_append_printf(s, "    <outline type=\"rss\" text=\"%s\" title=\"%s\" xmlUrl=\"%s\"/>\n", n, n, u);
	}
	g_string_append(s, "  </body>\n</opml>\n");
	return g_string_free(s, FALSE);
}

/* ---- Chapters: "seconds\ttitle\n" each ---- */

void chapter_add(GString *to, double at, const char *title)
{
	char n[G_ASCII_DTOSTR_BUF_SIZE];
	g_string_append_printf(to, "%s\t%s\n", g_ascii_formatd(n, sizeof n, "%.2f", at), title);
}

static void chapter_free(Chapter *c)
{
	g_free(c->title);
	g_free(c);
}

static int by_time(gconstpointer a, gconstpointer b)
{
	const Chapter *x = *(Chapter *const *)a, *y = *(Chapter *const *)b;
	return x->at < y->at ? -1 : x->at > y->at;
}

GPtrArray *chapters_from_text(const char *text)
{
	GPtrArray *out = g_ptr_array_new_with_free_func((GDestroyNotify)chapter_free);
	g_auto(GStrv) lines = g_strsplit(text ? text : "", "\n", FEED_MAX_CHAPTERS + 1);
	for (char **l = lines; *l && out->len < FEED_MAX_CHAPTERS; l++) {
		char *tab = strchr(*l, '\t');
		if (!tab || !tab[1])
			continue;
		Chapter *c = g_new0(Chapter, 1);
		c->at = g_ascii_strtod(*l, NULL);
		c->title = g_strdup(tab + 1);
		if (!isfinite(c->at) || c->at < 0)
			c->at = 0;
		g_ptr_array_add(out, c);
	}
	g_ptr_array_sort(out, by_time);
	return out;
}

char *chapters_from_json(const char *data, gsize len)
{
	g_autoptr(JsonParser) j = json_parser_new();
	if (len > 1024 * 1024 || !json_parser_load_from_data(j, data, (gssize)len, NULL))
		return NULL;
	JsonNode *root = json_parser_get_root(j);
	if (!root || !JSON_NODE_HOLDS_OBJECT(root))
		return NULL;
	JsonNode *cn = json_object_get_member(json_node_get_object(root), "chapters");
	if (!cn || !JSON_NODE_HOLDS_ARRAY(cn))
		return NULL;
	JsonArray *cs = json_node_get_array(cn);
	GString *s = g_string_new(NULL);
	for (guint i = 0; i < MIN(json_array_get_length(cs), FEED_MAX_CHAPTERS); i++) {
		JsonNode *n = json_array_get_element(cs, i);
		if (!n || !JSON_NODE_HOLDS_OBJECT(n))
			continue;
		JsonObject *o = json_node_get_object(n);
		JsonNode *at = json_object_get_member(o, "startTime"), *title = json_object_get_member(o, "title"),
			 *toc = json_object_get_member(o, "toc");
		if (!at || !JSON_NODE_HOLDS_VALUE(at) || !title || json_node_get_value_type(title) != G_TYPE_STRING)
			continue;
		if (toc && JSON_NODE_HOLDS_VALUE(toc) && json_node_get_value_type(toc) == G_TYPE_BOOLEAN && !json_node_get_boolean(toc))
			continue;                /* (says it isn't for the list) */
		double t = json_node_get_double(at);
		g_autofree char *c = clean_line(json_node_get_string(title), FEED_MAX_TITLE);
		if (c && isfinite(t) && t >= 0 && t < 360000)
			chapter_add(s, t, c);
	}
	if (!s->len) {
		g_string_free(s, TRUE);
		return NULL;
	}
	return g_string_free(s, FALSE);
}
