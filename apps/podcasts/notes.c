/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Show notes: a feed's HTML made into plain words with marks (bold, headings, links, times), which a text view
 * shows. Only what is listed here gets through: scripts, styles, frames, forms and drawings are left out with all
 * that's in them; a link leads only to http, https or mailto; a picture is only counted, and its address kept,
 * for the program to ask about. Notes that are plain words keep their lines, and addresses in them become links.
 */
#include "feed.h"
#include "g4tr.h"
#include <libxml/HTMLparser.h>
#include <string.h>

#define MAX_DEPTH 200
#define MAX_MARKS 4000
#define MAX_PICTURES 40
#define MAX_LISTS 8

typedef struct {
	Notes *n;
	GString *t;
	const char *base;
	int depth, skip;                 /* skip: the depth something left out began at */
	int pre;
	struct {
		int kind, start;
		char *href;
	} open[MAX_DEPTH + 1];           /* by depth: the mark an element makes, once it ends (-1: none) */
	int list[MAX_LISTS], lists;      /* each list's next number; 0: bullets */
} Reader;

static void mark(Reader *r, MarkKind kind, int start, int end, char *href, int seconds)
{
	if (end <= start || r->n->marks->len >= MAX_MARKS) {
		g_free(href);
		return;
	}
	Mark m = {kind, start, end, href, seconds};
	g_array_append_val(r->n->marks, m);
}

static gboolean one_of(const char *l, const char *list)
{
	/* " p div ... " */
	char k[24];
	if (strlen(l) > 20)
		return FALSE;
	g_snprintf(k, sizeof k, " %s ", l);
	return strstr(list, k) != NULL;
}

/* A new line (n 1), or a blank one between paragraphs (2), unless there is one */
static void lines(Reader *r, int n)
{
	GString *t = r->t;
	while (t->len && t->str[t->len - 1] == ' ')
		g_string_truncate(t, t->len - 1);
	if (!t->len)
		return;
	int have = 0;
	while (have < 2 && (gsize)have < t->len && t->str[t->len - 1 - have] == '\n')
		have++;
	for (; have < n; have++)
		g_string_append_c(t, '\n');
}

static const char *get(const xmlChar **a, const char *name)
{
	for (; a && a[0]; a += 2)
		if (!g_ascii_strcasecmp((const char *)a[0], name))
			return (const char *)a[1];
	return NULL;
}

static void on_start(void *ctx, const xmlChar *name, const xmlChar **a)
{
	Reader *r = ctx;
	g_autofree char *l = g_ascii_strdown((const char *)name, MIN(strlen((const char *)name), 24));
	int d = ++r->depth;
	if (d <= MAX_DEPTH)
		r->open[d].kind = -1;
	if (r->skip)
		return;
	if (d >= MAX_DEPTH || r->t->len >= FEED_MAX_NOTES || one_of(l, " script style iframe object embed applet svg math form button select textarea noscript"
				   " template head title audio video canvas ")) {
		r->skip = d;
		return;
	}
	int kind = -1;
	char *href = NULL;
	if (one_of(l, " p blockquote h1 h2 h3 h4 h5 h6 table pre "))
		lines(r, 2);
	else if (one_of(l, " div section article header footer tr dt dd figure figcaption "))
		lines(r, 1);
	else if (one_of(l, " ul ol "))
		lines(r, r->lists ? 1 : 2);
	if (one_of(l, " b strong "))
		kind = MARK_BOLD;
	else if (one_of(l, " i em cite "))
		kind = MARK_ITALIC;
	else if (one_of(l, " h1 h2 h3 h4 h5 h6 "))
		kind = MARK_HEADING;
	else if (one_of(l, " blockquote "))
		kind = MARK_QUOTE;
	else if (one_of(l, " code pre tt "))
		kind = MARK_CODE;
	if (one_of(l, " pre "))
		r->pre++;
	if (one_of(l, " ul ol ")) {
		if (r->lists < MAX_LISTS)
			r->list[r->lists] = l[0] == 'o' ? 1 : 0;
		r->lists++;
	} else if (one_of(l, " li ")) {
		lines(r, 1);
		int at = CLAMP(r->lists, 1, MAX_LISTS) - 1;
		for (int i = 0; i < at; i++)
			g_string_append(r->t, "    ");
		if (r->lists && r->list[at] > 0)
			g_string_append_printf(r->t, "%d. ", r->list[at]++);
		else
			g_string_append(r->t, "• ");
	} else if (one_of(l, " br ")) {
		while (r->t->len && r->t->str[r->t->len - 1] == ' ')
			g_string_truncate(r->t, r->t->len - 1);
		if (!g_str_has_suffix(r->t->str, "\n\n"))
			g_string_append_c(r->t, '\n');
	} else if (one_of(l, " hr ")) {
		lines(r, 2);
	} else if (one_of(l, " td th ")) {
		if (r->t->len && r->t->str[r->t->len - 1] != '\n')
			g_string_append(r->t, "  ");
	} else if (one_of(l, " a ")) {
		const char *h = get(a, "href");
		if (h && !g_ascii_strncasecmp(h, "mailto:", 7) && strlen(h) < 300 && g_utf8_validate(h, -1, NULL) && !strpbrk(h, "\r\n"))
			href = g_strdup(h);
		else
			href = clean_url(h, r->base);
		if (href)
			kind = MARK_LINK;
	} else if (one_of(l, " img ")) {
		const char *w = get(a, "width"), *h = get(a, "height");
		char *src = clean_url(get(a, "src"), r->base);
		/* (one or two pixels wide: there to count readers, not to be seen) */
		gboolean spy = (w && atoi(w) > 0 && atoi(w) < 4) || (h && atoi(h) > 0 && atoi(h) < 4);
		if (src && !spy && r->n->pictures < MAX_PICTURES) {
			g_autofree char *alt = clean_line(get(a, "alt"), 200);
			int start = (int)r->t->len;
			g_string_append_printf(r->t, "[%s]", alt ? alt : _("Picture"));
			mark(r, MARK_PICTURE, start, (int)r->t->len, src, 0);
			r->n->pictures++;
		} else {
			g_free(src);
		}
	}
	r->open[d].kind = kind;
	r->open[d].href = href;
	r->open[d].start = (int)r->t->len;
}

static void on_end(void *ctx, const xmlChar *name)
{
	Reader *r = ctx;
	g_autofree char *l = g_ascii_strdown((const char *)name, MIN(strlen((const char *)name), 24));
	int d = r->depth;
	if (d <= 0)
		return;
	r->depth--;
	if (r->skip) {
		if (d == r->skip)
			r->skip = 0;
		return;
	}
	if (d <= MAX_DEPTH && r->open[d].kind >= 0) {
		mark(r, (MarkKind)r->open[d].kind, r->open[d].start, (int)r->t->len, r->open[d].href, 0);
		r->open[d].kind = -1;
		r->open[d].href = NULL;
	}
	if (one_of(l, " pre ") && r->pre)
		r->pre--;
	if (one_of(l, " ul ol ") && r->lists)
		r->lists--;
	if (one_of(l, " p blockquote h1 h2 h3 h4 h5 h6 table pre "))
		lines(r, 2);
	else if (one_of(l, " ul ol "))
		lines(r, r->lists ? 1 : 2);
	else if (one_of(l, " div section article header footer li tr dt dd figure figcaption "))
		lines(r, 1);
}

static void put(Reader *r, const char *s, gsize len, gboolean keep_lines)
{
	GString *t = r->t;
	for (const char *p = s, *end = s + len; p < end && t->len < FEED_MAX_NOTES;) {
		gunichar c = g_utf8_get_char_validated(p, end - p);
		if (c == (gunichar)-1 || c == (gunichar)-2) {
			p++;
			continue;
		}
		p = g_utf8_next_char(p);
		if (c == '\r')
			continue;
		if (c == '\n' && keep_lines) {
			if (!g_str_has_suffix(t->str, "\n\n"))
				g_string_append_c(t, '\n');
		} else if (c == ' ' || c == '\t' || c == '\n' || (c == 0xa0 && !r->pre)) {
			if (r->pre || (t->len && t->str[t->len - 1] != ' ' && t->str[t->len - 1] != '\n'))
				g_string_append_c(t, ' ');
		} else if (c >= 32 && !(c >= 0x7f && c < 0xa0) && !(c >= 0x202a && c <= 0x202e) && !(c >= 0x2066 && c <= 0x2069) &&
			   c != 0xfeff && c != 0xfffc) {
			g_string_append_unichar(t, c);
		}
	}
}

static void on_words(void *ctx, const xmlChar *s, int len)
{
	Reader *r = ctx;
	if (!r->skip && len > 0)
		put(r, (const char *)s, (gsize)len, r->pre > 0);
}

/* Is there HTML in it, or only words? */
static gboolean is_html(const char *s)
{
	for (const char *p = strchr(s, '<'); p; p = strchr(p + 1, '<'))
		if (g_ascii_isalpha(p[1]) || p[1] == '/' || p[1] == '!')
			return TRUE;
	return FALSE;
}

/* Times in the episode ("12:34", "1:02:03") and addresses written out, in what isn't a link already */
static void find_links(Reader *r)
{
	const char *t = r->t->str;
	guint had = r->n->marks->len;
	for (const char *p = t; *p; p++) {
		if (p > t && (g_ascii_isalnum(p[-1]) || strchr(":./@", p[-1])))
			continue;
		int start = (int)(p - t), end = 0, secs = 0;
		char *href = NULL;
		if (g_ascii_isdigit(*p)) {
			int parts[3] = {0}, n = 0;
			const char *q = p;
			while (n < 3 && g_ascii_isdigit(*q)) {
				int digits = 0, v = 0;
				while (g_ascii_isdigit(*q) && digits < 4)
					v = v * 10 + (*q++ - '0'), digits++;
				if (digits > 3 || (n && digits != 2) || (n && v > 59))
					break;
				parts[n++] = v;
				if (n < 3 && *q == ':' && g_ascii_isdigit(q[1]))
					q++;
				else
					break;
			}
			if (n < 2 || g_ascii_isalnum(*q) || *q == ':' || (n == 3 && parts[0] > 99))
				continue;
			secs = n == 3 ? parts[0] * 3600 + parts[1] * 60 + parts[2] : parts[0] * 60 + parts[1];
			end = (int)(q - t);
		} else if (g_str_has_prefix(p, "https://") || g_str_has_prefix(p, "http://")) {
			/* (no further than an address can be: the whole text again for each would take a G4 seconds) */
			gsize n = 0;
			while (n <= FEED_MAX_URL && p[n] && !strchr(" \n\t<>\"'", p[n]))
				n++;
			if (n > FEED_MAX_URL) {
				p += n - 1;              /* (on from there, not from its second letter) */
				continue;
			}
			while (n && strchr(".,;:!?)]", p[n - 1]))
				n--;
			g_autofree char *u = g_strndup(p, n);
			href = clean_url(u, NULL);
			if (!href)
				continue;
			end = start + (int)n;
		} else {
			continue;
		}
		gboolean taken = FALSE;
		for (guint i = 0; i < had && !taken; i++) {
			Mark *m = &g_array_index(r->n->marks, Mark, i);
			taken = (m->kind == MARK_LINK || m->kind == MARK_PICTURE) && m->start < end && m->end > start;
		}
		if (taken)
			g_free(href);
		else
			mark(r, href ? MARK_LINK : MARK_TIME, start, end, href, secs);
		p = t + end - 1;
	}
}

Notes *notes_read(const char *html, const char *base)
{
	Reader *r = g_new0(Reader, 1);
	r->n = g_new0(Notes, 1);
	r->n->marks = g_array_new(FALSE, FALSE, sizeof(Mark));
	r->t = g_string_new(NULL);
	r->base = base;
	g_autofree char *in = g_utf8_make_valid(html ? html : "", -1);
	gsize len = MIN(strlen(in), (gsize)FEED_MAX_NOTES * 2);
	gboolean tags = is_html(in);
	if (tags || strchr(in, '&')) {
		htmlSAXHandler sax;
		memset(&sax, 0, sizeof sax);
		sax.startElement = on_start;
		sax.endElement = on_end;
		sax.characters = on_words;
		sax.ignorableWhitespace = on_words;
		sax.cdataBlock = NULL;           /* (what's inside a script or a style) */
		if (!tags)
			r->pre = 1;              /* (words only, but for the entities: the lines are its own) */
		htmlParserCtxtPtr x = htmlCreatePushParserCtxt(&sax, r, NULL, 0, NULL, XML_CHAR_ENCODING_UTF8);
		if (x) {
			htmlCtxtUseOptions(x, HTML_PARSE_NONET | HTML_PARSE_NOERROR | HTML_PARSE_NOWARNING | HTML_PARSE_RECOVER);
			htmlParseChunk(x, in, (int)len, 1);
			if (x->myDoc)
				xmlFreeDoc(x->myDoc);
			x->myDoc = NULL;
			htmlFreeParserCtxt(x);
		}
		for (int i = 0; i <= MAX_DEPTH; i++)
			if (i <= r->depth)
				g_free(r->open[i].href);
	} else {
		put(r, in, len, TRUE);
	}
	while (r->t->len && g_ascii_isspace(r->t->str[r->t->len - 1]))
		g_string_truncate(r->t, r->t->len - 1);
	for (guint i = 0; i < r->n->marks->len; i++) {
		Mark *m = &g_array_index(r->n->marks, Mark, i);
		m->end = MIN(m->end, (int)r->t->len);
		m->start = MIN(m->start, m->end);
	}
	find_links(r);
	r->n->text = g_string_free(r->t, FALSE);
	Notes *n = r->n;
	g_free(r);
	return n;
}

void notes_free(Notes *n)
{
	if (!n)
		return;
	for (guint i = 0; i < n->marks->len; i++)
		g_free(g_array_index(n->marks, Mark, i).href);
	g_array_unref(n->marks);
	g_free(n->text);
	g_free(n);
}
