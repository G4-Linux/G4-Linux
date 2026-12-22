/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A file's text, its undo history, and finding in it (buf.h). */
#include "buf.h"
#include "syntax.h"

#include <string.h>

#define UNDO_BYTES (16u * 1024 * 1024)

typedef struct { BufChanged f; gpointer data; } Listener;

static void change_clear(gpointer p)
{
	Change *c = p;
	g_free(c->was);
	g_free(c->now);
	g_free(c->ends);
}

Buf *buf_new(void)
{
	Buf *b = g_new0(Buf, 1);
	b->changes = g_array_new(FALSE, FALSE, sizeof(Change));
	g_array_set_clear_func(b->changes, change_clear);
	buf_set_text(b, g_strdup(""), 0);
	return b;
}

static void drop_lines(Buf *b)
{
	for (int i = 0; i < b->n; i++)
		if (buf_line(b, i)->cap)
			g_free(buf_line(b, i)->s);
	g_free(b->v);
	g_free(b->block);
	b->v = NULL;
	b->block = NULL;
	b->n = 0;
}

void buf_free(Buf *b)
{
	if (!b)
		return;
	drop_lines(b);
	g_array_free(b->changes, TRUE);
	g_slist_free_full(b->listeners, g_free);
	g_free(b);
}

void buf_set_text(Buf *b, char *text, gsize len)
{
	drop_lines(b);
	b->block = text;
	int n = 1;
	for (const char *p = text; (p = memchr(p, '\n', len - (gsize)(p - text))); p++)
		n++;
	b->size = n + 64;
	b->v = g_new0(Line, b->size);
	char *p = text, *end = text + len;
	b->longest = 0;
	for (int i = 0; i < n; i++) {
		char *q = memchr(p, '\n', (gsize)(end - p));
		if (!q)
			q = end;
		b->v[i].s = p;
		b->v[i].len = (int)(q - p);
		b->longest = MAX(b->longest, b->v[i].len);
		p = q + 1;
	}
	b->n = b->gap = n;
	b->mixed = FALSE;
	g_array_set_size(b->changes, 0);
	b->at = 0;
	b->saved_at = 0;
	b->undo_bytes = 0;
	b->hl_ok = b->hl_old = b->hl_need = 0;
	b->sealed = TRUE;
	b->serial++;
}

char *buf_range(Buf *b, Pos a, Pos z, int *len)
{
	gsize n = 0;
	for (int i = a.line; i <= z.line; i++)
		n += (gsize)((i == z.line ? z.col : buf_line(b, i)->len) - (i == a.line ? a.col : 0)) + (i < z.line);
	char *out = g_malloc(n + 1), *w = out;
	for (int i = a.line; i <= z.line; i++) {
		Line *l = buf_line(b, i);
		int from = i == a.line ? a.col : 0, to = i == z.line ? z.col : l->len;
		if (to > from)
			memcpy(w, l->s + from, (gsize)(to - from));
		w += to - from;
		if (i < z.line)
			*w++ = '\n';
	}
	*w = 0;
	if (len)
		*len = (int)n;
	return out;
}

char *buf_text(Buf *b, gsize *len)
{
	int n;
	char *s = buf_range(b, (Pos){0, 0}, buf_end_pos(b), &n);
	if (len)
		*len = (gsize)n;
	return s;
}

void buf_set_ends(Buf *b, const guint8 *ends, int n)
{
	b->mixed = ends != NULL;
	for (int i = 0; i < b->n; i++)
		buf_line(b, i)->end = ends && i < n ? ends[i] : 0;
}

GByteArray *buf_ends(const Buf *b)
{
	if (!b->mixed)
		return NULL;
	GByteArray *a = g_byte_array_sized_new((guint)b->n);
	for (int i = 0; i < b->n - 1; i++)
		g_byte_array_append(a, &buf_line(b, i)->end, 1);
	return a;
}

/* The ends of n lines from line i, to keep */
static guint8 *ends_of(const Buf *b, int i, int n)
{
	if (!b->mixed || n <= 0)
		return NULL;
	guint8 *e = g_malloc((gsize)n);
	for (int k = 0; k < n; k++)
		e[k] = buf_line(b, i + k)->end;
	return e;
}

Pos buf_end_pos(const Buf *b) { return (Pos){b->n - 1, buf_line(b, b->n - 1)->len}; }

Pos buf_clamp(const Buf *b, Pos p)
{
	if (p.line < 0)
		return (Pos){0, 0};
	if (p.line >= b->n)
		return buf_end_pos(b);
	Line *l = buf_line(b, p.line);
	p.col = CLAMP(p.col, 0, l->len);
	while (p.col > 0 && p.col < l->len && ((guchar)l->s[p.col] & 0xC0) == 0x80)
		p.col--;        /* (not inside a character) */
	return p;
}

/* ---- Changing it ---- */

static void gap_to(Buf *b, int at)
{
	int room = b->size - b->n;
	if (at < b->gap)
		memmove(b->v + at + room, b->v + at, sizeof(Line) * (gsize)(b->gap - at));
	else if (at > b->gap)
		memmove(b->v + b->gap, b->v + b->gap + room, sizeof(Line) * (gsize)(at - b->gap));
	b->gap = at;
}

static void insert_lines(Buf *b, int at, int k)
{
	if (b->size - b->n < k) {
		gap_to(b, b->n);
		b->size = b->n + k + b->n / 8 + 64;
		b->v = g_renew(Line, b->v, b->size);
	}
	gap_to(b, at);
	memset(b->v + at, 0, sizeof(Line) * (gsize)k);
	b->gap += k;
	b->n += k;
}

static void delete_lines(Buf *b, int at, int k)
{
	gap_to(b, at + k);
	for (int i = at; i < at + k; i++)
		if (b->v[i].cap)
			g_free(b->v[i].s);
	b->gap -= k;
	b->n -= k;
}

/* Within a line: the bytes from..to become t. */
static void line_edit(Buf *b, int i, int from, int to, const char *t, int len)
{
	Line *l = buf_line(b, i);
	int n = l->len - (to - from) + len;
	if (n > l->cap || !l->cap) {
		int cap = n + n / 4 + 16;
		char *s = g_malloc((gsize)cap);
		if (l->len) {
			memcpy(s, l->s, (gsize)from);
			memcpy(s + from + len, l->s + to, (gsize)(l->len - to));
		}
		if (l->cap)
			g_free(l->s);
		l->s = s;
		l->cap = cap;
	} else {
		memmove(l->s + from + len, l->s + to, (gsize)(l->len - to));
	}
	if (len)
		memcpy(l->s + from, t, (gsize)len);
	l->len = n;
	b->longest = MAX(b->longest, n);
}

Pos pos_shift(Pos p, Pos a, Pos old_end, Pos new_end, gboolean stay)
{
	int c = pos_cmp(p, a);
	if (c < 0 || (c == 0 && stay))
		return p;
	if (pos_cmp(p, old_end) < 0)
		return pos_cmp(p, new_end) < 0 ? p : new_end;
	if (p.line == old_end.line)
		return (Pos){new_end.line, new_end.col + p.col - old_end.col};
	return (Pos){p.line + new_end.line - old_end.line, p.col};
}

static void hl_changed(Buf *b, int a, int old_end, int new_end)
{
	int d = new_end - old_end;
	int was = MAX(b->hl_old, b->hl_ok);
	if (b->hl_old > b->hl_ok)       /* (part way: the lines up to hl_ok have new states already) */
		b->hl_need = MAX(b->hl_need, b->hl_ok);
	b->hl_old = was > old_end ? was + d : 0;
	b->hl_need = MAX(b->hl_need > old_end ? b->hl_need + d : 0, new_end);
	b->hl_ok = MIN(b->hl_ok, a);
	if (b->hl_old <= b->hl_ok)
		b->hl_old = b->hl_need = 0;
}

/* ends: how the new lines end (undo); NULL: worked out */
static Pos apply(Buf *b, Pos a, Pos z, const char *text, int len, const guint8 *ends)
{
	const char *nl = len ? memchr(text, '\n', (gsize)len) : NULL;
	Pos end;
	if (!nl && a.line == z.line) {
		line_edit(b, a.line, a.col, z.col, text, len);
		end = (Pos){a.line, a.col + len};
	} else {
		/* the last line's tail, kept; then the lines between go, and the new ones come */
		int gone = z.line - a.line;
		g_autofree guint8 *had = ends_of(b, a.line, gone + 1);
		Line *last = buf_line(b, z.line);
		int tail = last->len - z.col;
		char *keep = g_memdup2(last->s + z.col, (gsize)tail);
		if (z.line > a.line)
			delete_lines(b, a.line + 1, z.line - a.line);
		if (!nl) {
			line_edit(b, a.line, a.col, buf_line(b, a.line)->len, text, len);
			end = (Pos){a.line, a.col + len};
		} else {
			line_edit(b, a.line, a.col, buf_line(b, a.line)->len, text, (int)(nl - text));
			int k = 0;
			for (const char *p = nl; p; p = memchr(p + 1, '\n', (gsize)(text + len - p - 1)))
				k++;
			insert_lines(b, a.line + 1, k);
			const char *p = nl + 1;
			for (int i = 1; i <= k; i++) {
				const char *q = memchr(p, '\n', (gsize)(text + len - p));
				if (!q)
					q = text + len;
				line_edit(b, a.line + i, 0, 0, p, (int)(q - p));
				p = q + 1;
			}
			end = (Pos){a.line + k, buf_line(b, a.line + k)->len};
		}
		if (tail)
			line_edit(b, end.line, end.col, end.col, keep, tail);
		g_free(keep);
		for (int i = 0; had && i <= end.line - a.line; i++)
			buf_line(b, a.line + i)->end = i == end.line - a.line ? had[gone] : ends ? ends[i] : had[MIN(i, MAX(0, gone - 1))];
	}
	gboolean known = b->lang && b->hl_ok >= a.line && end.line + 1 < b->n;
	hl_changed(b, a.line, z.line, end.line);
	b->below = FALSE;
	if (known) {    /* (a quote or a comment opened or closed: what follows looks different) */
		guint16 was = buf_line(b, end.line + 1)->state;
		b->below = !buf_states(b, end.line + 1, end.line - a.line + 2) || buf_line(b, end.line + 1)->state != was;
	}
	b->serial++;
	/* (the list may change while it's told) */
	for (GSList *l = b->listeners, *next; l; l = next) {
		Listener *li = l->data;
		next = l->next;
		li->f(b, a, z, end, text, len, li->data);
	}
	return end;
}

static void drop_from(Buf *b, guint at)
{
	for (guint i = at; i < b->changes->len; i++) {
		Change *c = &g_array_index(b->changes, Change, i);
		b->undo_bytes -= (guint)(c->was_len + c->now_len);
	}
	g_array_set_size(b->changes, at);
	if (b->saved_at > (int)at)
		b->saved_at = -1;
}

Pos buf_replace(Buf *b, Pos a, Pos z, const char *text, int len)
{
	if (b->readonly)
		return a;
	if (len < 0)
		len = (int)strlen(text);
	a = buf_clamp(b, a);
	z = buf_clamp(b, z);
	if (pos_cmp(a, z) > 0) {
		Pos t = a;
		a = z;
		z = t;
	}
	if (!len && !pos_cmp(a, z))
		return a;
	drop_from(b, b->at);
	Change c = {.a = a, .old_end = z, .was_len = 0};
	c.was = buf_range(b, a, z, &c.was_len);
	c.now = g_strndup(len ? text : "", (gsize)len);
	c.now_len = len;
	if (!b->depth)
		b->group++;
	c.group = b->group;
	/* (the text may be the buffer's own: the copy is used) */
	b->gone = c.was;
	b->gone_len = c.was_len;
	c.ends = ends_of(b, a.line, z.line - a.line);
	c.new_end = apply(b, a, z, c.now, len, NULL);
	b->gone = NULL;
	b->gone_len = 0;
	g_array_append_val(b->changes, c);
	b->at = b->changes->len;
	b->undo_bytes += (guint)(c.was_len + c.now_len);
	b->sealed = FALSE;
	/* a long day's history: the oldest steps go */
	if (b->undo_bytes > UNDO_BYTES && b->changes->len > 200 && !b->depth) {
		guint k = 0, bytes = 0;
		guint last = g_array_index(b->changes, Change, b->changes->len - 1).group;
		while (k < b->changes->len && b->undo_bytes - bytes > UNDO_BYTES / 2) {
			guint g = g_array_index(b->changes, Change, k).group;
			if (g == last)
				break;
			for (; k < b->changes->len && g_array_index(b->changes, Change, k).group == g; k++)
				bytes += (guint)(g_array_index(b->changes, Change, k).was_len + g_array_index(b->changes, Change, k).now_len);
		}
		if (k) {
			g_array_remove_range(b->changes, 0, k);
			b->undo_bytes -= bytes;
			b->at -= k;
			b->saved_at = b->saved_at >= (int)k ? b->saved_at - (int)k : -1;
		}
	}
	return c.new_end;
}

void buf_begin(Buf *b)
{
	if (!b->depth++)
		b->group++;
}

void buf_end(Buf *b) { b->depth--; }
void buf_seal(Buf *b) { b->sealed = TRUE; }

/* Typing: one undo step for a run of letters. Called in place of buf_begin's new group. */
void buf_join(Buf *b)
{
	if (!b->depth++ && (b->sealed || !b->at))
		b->group++;
}

gboolean buf_can_undo(const Buf *b) { return b->at > 0; }
gboolean buf_can_redo(const Buf *b) { return b->at < b->changes->len; }

gboolean buf_undo(Buf *b, Pos *where)
{
	if (!b->at || b->readonly)
		return FALSE;
	guint g = g_array_index(b->changes, Change, b->at - 1).group;
	b->replaying = TRUE;
	while (b->at && g_array_index(b->changes, Change, b->at - 1).group == g) {
		Change *c = &g_array_index(b->changes, Change, --b->at);
		b->gone = c->now;
		b->gone_len = c->now_len;
		*where = apply(b, c->a, c->new_end, c->was, c->was_len, c->ends);
	}
	b->replaying = FALSE;
	b->gone = NULL;
	b->gone_len = 0;
	b->sealed = TRUE;
	return TRUE;
}

gboolean buf_redo(Buf *b, Pos *where)
{
	if (b->at >= b->changes->len || b->readonly)
		return FALSE;
	guint g = g_array_index(b->changes, Change, b->at).group;
	b->replaying = TRUE;
	while (b->at < b->changes->len && g_array_index(b->changes, Change, b->at).group == g) {
		Change *c = &g_array_index(b->changes, Change, b->at++);
		b->gone = c->was;
		b->gone_len = c->was_len;
		*where = apply(b, c->a, c->old_end, c->now, c->now_len, NULL);
	}
	b->replaying = FALSE;
	b->gone = NULL;
	b->gone_len = 0;
	b->sealed = TRUE;
	return TRUE;
}

gboolean buf_modified(const Buf *b) { return b->saved_at != (int)b->at; }
void buf_saved(Buf *b) { b->saved_at = (int)b->at; b->sealed = TRUE; }
void buf_unsaved(Buf *b) { b->saved_at = -1; }

void buf_listen(Buf *b, BufChanged f, gpointer data)
{
	Listener *l = g_new(Listener, 1);
	l->f = f;
	l->data = data;
	b->listeners = g_slist_append(b->listeners, l);
}

void buf_unlisten(Buf *b, BufChanged f, gpointer data)
{
	for (GSList *l = b->listeners; l; l = l->next) {
		Listener *li = l->data;
		if (li->f == f && li->data == data) {
			b->listeners = g_slist_delete_link(b->listeners, l);
			g_free(li);
			return;
		}
	}
}

/* ---- Finding ---- */

Find *find_new(const char *text, gboolean regex, gboolean match_case, gboolean word)
{
	Find *f = g_new0(Find, 1);
	f->text = g_strdup(text);
	f->len = (int)strlen(text);
	f->regex = regex;
	f->match_case = match_case;
	f->word = word;
	gboolean ascii = g_str_is_ascii(text);
	if (f->len && (regex || (!match_case && !ascii))) {
		g_autofree char *esc = regex ? NULL : g_regex_escape_string(text, -1);
		g_autofree char *pat = word ? g_strdup_printf("\\b(?:%s)\\b", regex ? text : esc) : NULL;
		g_autoptr(GError) e = NULL;
		f->re = g_regex_new(pat ? pat : regex ? text : esc, (match_case ? 0 : G_REGEX_CASELESS) | G_REGEX_OPTIMIZE, 0, &e);
		if (!f->re) {
			f->bad = TRUE;
			f->why = g_strdup(e->message);
		}
	}
	return f;
}

void find_free(Find *f)
{
	if (!f)
		return;
	if (f->re)
		g_regex_unref(f->re);
	g_free(f->text);
	g_free(f->why);
	g_free(f);
}

static gboolean word_char(guchar c) { return g_ascii_isalnum(c) || c == '_' || c >= 0x80; }

gboolean find_in(const Find *f, const char *s, int len, int from, int *a, int *z)
{
	if (!f || !f->len || f->bad || from > len)
		return FALSE;
	if (f->re) {
		GMatchInfo *m = NULL;
		gboolean ok = g_regex_match_full(f->re, s, len, from, 0, &m, NULL);
		if (ok)
			g_match_info_fetch_pos(m, 0, a, z);
		g_match_info_free(m);
		return ok;
	}
	guchar c0 = (guchar)f->text[0], lo = (guchar)g_ascii_tolower(c0), up = (guchar)g_ascii_toupper(c0);
	for (int i = from; i + f->len <= len; i++) {
		if (f->match_case) {
			const char *p = memchr(s + i, c0, (gsize)(len - f->len - i + 1));
			if (!p)
				return FALSE;
			i = (int)(p - s);
			if (memcmp(p, f->text, (gsize)f->len))
				continue;
		} else {
			guchar c = (guchar)s[i];
			if ((c != lo && c != up) || g_ascii_strncasecmp(s + i, f->text, (gsize)f->len))
				continue;
		}
		if (f->word && ((i > 0 && word_char((guchar)s[i - 1])) || (i + f->len < len && word_char((guchar)s[i + f->len]))))
			continue;
		*a = i;
		*z = i + f->len;
		return TRUE;
	}
	return FALSE;
}

/* Where to look on from after a match: past it, or a character on from an empty one. */
static int step_on(const Line *l, int a, int z)
{
	if (z > a)
		return z;
	z++;
	while (z < l->len && ((guchar)l->s[z] & 0xC0) == 0x80)
		z++;
	return z;
}

gboolean buf_find(Buf *b, const Find *f, Pos from, gboolean back, Pos *a, Pos *z)
{
	from = buf_clamp(b, from);
	for (int k = 0; k <= b->n; k++) {       /* (round to where it began, and that line again) */
		int i = back ? from.line - k : from.line + k;
		i = ((i % b->n) + b->n) % b->n;
		Line *l = buf_line(b, i);
		int s, e;
		if (!back) {
			if (find_in(f, l->s, l->len, k ? 0 : from.col, &s, &e)) {
				*a = (Pos){i, s};
				*z = (Pos){i, e};
				return TRUE;
			}
			continue;
		}
		gboolean any = FALSE;
		for (int at = 0; find_in(f, l->s, l->len, at, &s, &e); at = step_on(l, s, e)) {
			if (!k && s >= from.col)
				break;
			*a = (Pos){i, s};
			*z = (Pos){i, e};
			any = TRUE;
		}
		if (any)
			return TRUE;
	}
	return FALSE;
}

char *find_expand(const Find *f, const char *s, int len, int a, const char *with)
{
	if (!f->regex || !f->re)
		return g_strdup(with);
	GMatchInfo *m = NULL;
	char *out = NULL;
	if (g_regex_match_full(f->re, s, len, a, 0, &m, NULL))
		out = g_match_info_expand_references(m, with, NULL);
	g_match_info_free(m);
	return out ? out : g_strdup(with);
}

int buf_replace_all(Buf *b, const Find *f, const char *with, Pos a, Pos z)
{
	int n = 0;
	buf_begin(b);
	for (int i = z.line; i >= a.line; i--) {        /* (from the end: a new line in `with` moves nothing yet to do) */
		Line *l = buf_line(b, i);
		int stop = i == z.line ? z.col : l->len, s, e, at = i == a.line ? a.col : 0, from = -1, to = 0, done = 0;
		GString *out = NULL;
		/* the whole of a line's changes at once */
		while (at <= stop && find_in(f, l->s, l->len, at, &s, &e) && e <= stop) {
			if (!out) {
				out = g_string_new(NULL);
				from = done = s;
			}
			g_string_append_len(out, l->s + done, s - done);
			g_autofree char *r = find_expand(f, l->s, l->len, s, with);
			g_string_append(out, r);
			done = to = e;
			n++;
			at = step_on(l, s, e);
		}
		if (out) {
			buf_replace(b, (Pos){i, from}, (Pos){i, to}, out->str, (int)out->len);
			g_string_free(out, TRUE);
		}
	}
	buf_end(b);
	return n;
}

int buf_indent(const Buf *b, int dflt)
{
	int tabs = 0, by[9] = {0}, prev = 0;
	for (int i = 0; i < MIN(b->n, 2000); i++) {
		Line *l = buf_line(b, i);
		if (!l->len)
			continue;
		if (l->s[0] == '\t') {
			tabs++;
			continue;
		}
		int k = 0;
		while (k < l->len && l->s[k] == ' ')
			k++;
		if (k == l->len || l->s[k] == '*')      /* (a block comment's stars) */
			continue;
		if (k > prev && k - prev <= 8)
			by[k - prev]++;
		prev = k;
	}
	int best = 0, sum = 0;
	for (int k = 2; k <= 8; k++) {
		sum += by[k];
		if (by[k] > by[best])
			best = k;
	}
	if (tabs > sum)
		return 0;
	return best && by[best] ? best : dflt;
}
