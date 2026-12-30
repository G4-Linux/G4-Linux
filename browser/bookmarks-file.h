/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Reads the file that Firefox, Chrome, Brave and Safari write when somebody exports their bookmarks ("NETSCAPE-Bookmark-file-1"):
 *
 *   <DT><H3 PERSONAL_TOOLBAR_FOLDER="true">Bookmarks bar</H3>
 *   <DL><p>
 *       <DT><A HREF="https://example.co.nz/" ICON="data:...">Title</A>
 *   </DL><p>
 *
 * It looks like a web page and is read as plain data: no engine, no script, nothing fetched. Folders are left out, their
 * bookmarks aren't, in the file's order; what's in the bookmarks bar's folder comes first. Icons are thrown away. A file
 * may be broken in any way: each byte is looked at a fixed number of times. (scripts/tests/browser-import.c) */
#ifndef BOOKMARKS_FILE_H
#define BOOKMARKS_FILE_H
#include <glib.h>
#include <string.h>

#define MARKS_FILE_MOST (8 << 20)     /* bytes */
#define MARKS_ADDRESS_MOST 4096       /* bytes: a longer address is no bookmark but a program, or a mistake */
#define MARKS_TITLE_MOST 300          /* letters */

typedef struct { const char *at, *end; gboolean no_quote[2], no_comment_end; } MarksText;

/* &amp; and its like, and numbers; what's no entity stays as it is. */
static char *marks_words(const char *s, gsize len)
{
	static const struct { const char *name; gunichar c; } NAMES[] = {{"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''}, {"nbsp", ' '}};
	GString *o = g_string_sized_new(len);
	for (gsize i = 0; i < len; i++) {
		gsize n = 1;
		if (s[i] == '&')
			while (i + n < len && n < 12 && (g_ascii_isalnum(s[i + n]) || (n == 1 && s[i + n] == '#')))
				n++;
		gunichar c = 0;
		if (n > 1 && i + n < len && s[i + n] == ';') {
			char name[12] = {0};
			memcpy(name, s + i + 1, n - 1);
			if (name[0] == '#') {
				gboolean hex = name[1] == 'x' || name[1] == 'X';
				char *end;
				guint64 v = g_ascii_strtoull(name + 1 + hex, &end, hex ? 16 : 10);
				if (!*end && end > name + 1 + hex)
					c = v && v <= 0x10ffff && g_unichar_validate(v) ? v : 0xfffd;
			}
			for (gsize k = 0; !c && k < G_N_ELEMENTS(NAMES); k++)
				if (!strcmp(name, NAMES[k].name))
					c = NAMES[k].c;
		}
		if (c) {
			g_string_append_unichar(o, c);
			i += n;
		} else {
			g_string_append_c(o, s[i]);
		}
	}
	return g_string_free(o, FALSE);
}

/* On one line, with single spaces and no control characters; at most MARKS_TITLE_MOST letters. */
static char *marks_title(const char *s)
{
	GString *o = g_string_new(NULL);
	int n = 0;
	gboolean gap = FALSE;
	for (; *s && n < MARKS_TITLE_MOST; s = g_utf8_next_char(s)) {
		gunichar c = g_utf8_get_char(s);
		if (g_unichar_isspace(c) || g_unichar_iscntrl(c)) {
			gap = o->len > 0;
			continue;
		}
		if (gap)
			g_string_append_c(o, ' ');
		gap = FALSE;
		g_string_append_unichar(o, c);
		n++;
	}
	return g_string_free(o, FALSE);
}

/* An address of a website, or NULL. */
static char *marks_address(const char *s)
{
	GString *o = g_string_new(NULL);
	for (; *s; s++) {
		if ((guchar)*s < ' ' || *s == 127)      /* (tabs and line ends aren't part of an address) */
			continue;
		if (*s == ' ')
			g_string_append(o, o->len ? "%20" : "");
		else
			g_string_append_c(o, *s);
	}
	while (g_str_has_suffix(o->str, "%20"))
		g_string_truncate(o, o->len - 3);
	gsize scheme = !g_ascii_strncasecmp(o->str, "http://", 7) ? 7 : !g_ascii_strncasecmp(o->str, "https://", 8) ? 8 : 0;
	for (gsize i = 0; i < scheme; i++)
		o->str[i] = g_ascii_tolower(o->str[i]);
	gboolean good = scheme && o->len <= MARKS_ADDRESS_MOST && o->str[scheme] && !strchr("/?#.:@", o->str[scheme]);
	return g_string_free(o, !good);
}

/* Is it this tag's name, here? */
static gboolean marks_tag(const char *p, const char *end, const char *name)
{
	gsize n = strlen(name);
	return (gsize)(end - p) > n && !g_ascii_strncasecmp(p, name, n) && !g_ascii_isalnum(p[n]);
}

/* From behind a tag's name to behind its ">". value: what "wanted" is set to, if it is there. */
static void marks_tag_rest(MarksText *t, const char *wanted, const char **value, gsize *len)
{
	const char *p = t->at, *end = t->end;
	gsize wanted_len = strlen(wanted);
	*value = NULL;
	*len = 0;
	while (p < end && *p != '>') {
		if (g_ascii_isspace(*p) || *p == '/' || *p == '=') {
			p++;
			continue;
		}
		const char *name = p, *from, *to;
		while (p < end && *p != '=' && *p != '>' && !g_ascii_isspace(*p))
			p++;
		gsize name_len = p - name;
		while (p < end && g_ascii_isspace(*p))
			p++;
		if (p >= end || *p != '=') {
			from = to = p;
		} else {
			for (p++; p < end && g_ascii_isspace(*p); p++)
				;
			gboolean quoted = p < end && (*p == '"' || *p == '\'');
			gboolean *none = quoted ? &t->no_quote[*p == '"'] : NULL;
			const char *close = quoted && !*none ? memchr(p + 1, *p, end - p - 1) : NULL;
			if (quoted && !close)
				*none = TRUE;      /* (nor is there one further on) */
			from = p + quoted;
			if (close) {
				to = close;
				p = close + 1;
			} else {
				while (p < end && *p != '>' && !g_ascii_isspace(*p))
					p++;
				to = MAX(from, p);
			}
		}
		if (!*value && name_len == wanted_len && !g_ascii_strncasecmp(name, wanted, name_len)) {
			*value = from;
			*len = to - from;
		}
	}
	t->at = p < end ? p + 1 : end;
}

/* The text up to the next tag that ends a title (they all do, but for the likes of <b>). */
static char *marks_title_here(MarksText *t)
{
	static const char *const ENDS[] = {"/a", "a", "dt", "/dt", "dl", "/dl", "h3", "/h3", "dd", "p", "!--"};
	GString *o = g_string_new(NULL);
	while (t->at < t->end) {
		const char *lt = memchr(t->at, '<', t->end - t->at), *stop = lt ? lt : t->end;
		if (o->len < MARKS_TITLE_MOST * 8)
			g_string_append_len(o, t->at, MIN(stop - t->at, MARKS_TITLE_MOST * 8));
		t->at = stop;
		if (!lt)
			break;
		gboolean ends = FALSE;
		for (gsize i = 0; i < G_N_ELEMENTS(ENDS) && !ends; i++)
			ends = marks_tag(lt + 1, t->end, ENDS[i]) || (ENDS[i][0] == '!' && t->end - lt > 4 && !strncmp(lt + 1, "!--", 3));
		if (ends)
			break;
		if (lt + 1 < t->end && (g_ascii_isalpha(lt[1]) || lt[1] == '/')) {
			const char *none;
			gsize n;
			t->at = lt + 1;
			marks_tag_rest(t, "", &none, &n);
		} else {
			g_string_append_c(o, '<');
			t->at = lt + 1;
		}
	}
	g_autofree char *raw = g_string_free(o, FALSE), *plain = marks_words(raw, strlen(raw)), *valid = g_utf8_make_valid(plain, -1);
	return marks_title(valid);
}

/* The bookmarks in a file, "address<TAB>title"; NULL: that's no such file. */
static GPtrArray *marks_read(const char *data, gsize size)
{
	g_autofree char *text = NULL, *head = g_ascii_strdown(data, MIN(size, 1024));
	if (!strstr(head, "netscape-bookmark-file-1"))
		return NULL;
	if (!g_utf8_validate_len(data, size, NULL) && strstr(head, "charset=utf-8")) {       /* (damaged here and there) */
		text = g_utf8_make_valid(data, size);
		data = text;
		size = strlen(text);
	} else if (!g_utf8_validate_len(data, size, NULL)) {       /* (an old one, in the letters of Western Europe) */
		gsize n = 0;
		text = g_convert(data, size, "UTF-8", "WINDOWS-1252", NULL, &n, NULL);
		if (!text) {
			GString *o = g_string_sized_new(size);
			for (gsize i = 0; i < size; i++)
				g_string_append_unichar(o, data[i] ? (guchar)data[i] : ' ');
			n = o->len;
			text = g_string_free(o, FALSE);
		}
		data = text;
		size = n;
	}
	GPtrArray *bar = g_ptr_array_new_with_free_func(g_free), *rest = g_ptr_array_new_with_free_func(g_free);
	MarksText t = {.at = data, .end = data + size};
	int depth = 0, bar_depth = 0;           /* in how many lists this is; the bookmarks bar's own (0: not in it) */
	gboolean bar_next = FALSE;              /* the next list is the bar's */
	const char *v;
	gsize n;
	while (t.at < t.end && (t.at = memchr(t.at, '<', t.end - t.at))) {
		const char *p = ++t.at;
		if (t.end - p > 3 && !strncmp(p, "!--", 3)) {
			const char *close = t.no_comment_end ? NULL : g_strstr_len(p + 3, t.end - p - 3, "-->");
			t.no_comment_end = !close;
			t.at = close ? close + 3 : p + 3;
		} else if (marks_tag(p, t.end, "a")) {
			t.at = p + 1;
			marks_tag_rest(&t, "href", &v, &n);
			if (!v || n > MARKS_ADDRESS_MOST * 2)
				continue;
			g_autofree char *raw = marks_words(v, n), *uri = marks_address(raw), *title = marks_title_here(&t);
			if (uri)
				g_ptr_array_add(bar_depth ? bar : rest, g_strdup_printf("%s\t%s", uri, *title ? title : uri));
		} else if (marks_tag(p, t.end, "h3")) {
			t.at = p + 2;
			marks_tag_rest(&t, "personal_toolbar_folder", &v, &n);
			bar_next = v && n == 4 && !g_ascii_strncasecmp(v, "true", 4);
		} else if (marks_tag(p, t.end, "dl")) {
			t.at = p + 2;
			depth++;
			if (bar_next && !bar_depth)
				bar_depth = depth;
			bar_next = FALSE;
		} else if (marks_tag(p, t.end, "/dl")) {
			t.at = p + 3;
			if (depth == bar_depth)
				bar_depth = 0;
			depth = MAX(depth - 1, 0);
		}
	}
	for (guint i = 0; i < rest->len; i++)
		g_ptr_array_add(bar, g_steal_pointer(&rest->pdata[i]));
	g_ptr_array_unref(rest);
	return bar;
}
#endif
