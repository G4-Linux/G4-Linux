/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A card or event changed both here and on another device since the last sync: both changes in one, where they're
 * to different things (a phone added here, a job title there). Where they aren't, dav_merge says so, and
 * dav_second_copy makes ours a card or event of its own, marked, so that nobody's words are lost.
 *
 * It works on the text's lines (names, parameters, values), knowing only which belong together: the lines of an
 * "item1." group; an event's start, end and repeats; a name's parts. What it doesn't know is kept as it is.
 * GLib only; nothing here touches files or the network (sync.c does). */
#include <stdlib.h>
#include <string.h>
#include "dav.h"
#include "g4tr.h"

typedef struct {
	char *name;             /* "VCARD", "VEVENT"... */
	GPtrArray *props;       /* char*: lines, unfolded */
	GPtrArray *kids;        /* Node* */
	GHashTable *by_id;      /* the kids by kid_id, once one's looked for */
} Node;

#define DEEPEST 16              /* parts within parts: a calendar's events' alarms are 3 */

/* One thing somebody can change: a line, or the lines of a group (item1.TEL, item1.X-ABLabel). */
typedef struct {
	char *key;              /* what it is: "TEL", "TIME" */
	char *id;               /* which one, where there can be several: its value */
	char *norm;             /* all of it, however it's written */
	GPtrArray *lines;       /* char*, without the group's name */
	gboolean grouped;
} Unit;

static void node_free(Node *n)
{
	if (!n)
		return;
	g_free(n->name);
	g_ptr_array_unref(n->props);
	g_ptr_array_unref(n->kids);
	if (n->by_id)
		g_hash_table_unref(n->by_id);
	g_free(n);
}

static Node *node_new(const char *name)
{
	Node *n = g_new0(Node, 1);
	n->name = g_ascii_strup(name, -1);
	n->props = g_ptr_array_new_with_free_func(g_free);
	n->kids = g_ptr_array_new_with_free_func((GDestroyNotify)node_free);
	return n;
}

static void unit_free(gpointer p)
{
	Unit *u = p;
	g_free(u->key);
	g_free(u->id);
	g_free(u->norm);
	g_ptr_array_unref(u->lines);
	g_free(u);
}

/* ---- Lines ---- */

/* Where the value starts (after the ':' that isn't in quotes), or NULL. */
static const char *value_of(const char *line)
{
	gboolean q = FALSE;
	for (const char *p = line; *p; p++) {
		if (*p == '"')
			q = !q;
		else if (*p == ':' && !q)
			return p + 1;
	}
	return NULL;
}

/* "item1.TEL;TYPE=CELL:..." -> group "item1" (or NULL), name "TEL" */
static char *name_of(const char *line, char **group)
{
	gsize n = strcspn(line, ";:\"");
	g_autofree char *head = g_strndup(line, n);
	char *dot = strchr(head, '.');
	if (group)
		*group = dot ? g_strndup(head, dot - head) : NULL;
	return g_ascii_strup(dot ? dot + 1 : head, -1);
}

static gint by_text(gconstpointer a, gconstpointer b)
{
	return strcmp(*(char *const *)a, *(char *const *)b);
}

/* The same line however it's written: the parameters in order, in capitals; what says nothing left out. */
static char *norm_line(const char *line)
{
	g_autofree char *name = name_of(line, NULL);
	const char *v = value_of(line), *p = line + strcspn(line, ";:");
	g_autoptr(GPtrArray) ps = g_ptr_array_new_with_free_func(g_free);
	if (v && *p == ';') {
		g_autofree char *params = g_ascii_strup(p + 1, v - p - 2);
		gboolean q = FALSE;
		for (char *c = params; *c; c++) {       /* (a ';' in quotes isn't between two) */
			q ^= *c == '"';
			if (*c == ';' && !q)
				*c = '\n';
		}
		g_auto(GStrv) each = g_strsplit(params, "\n", -1);
		for (int i = 0; each[i]; i++) {
			const char *types = g_str_has_prefix(each[i], "TYPE=") ? each[i] + 5 : strchr(each[i], '=') ? NULL : each[i];
			if (!types || strpbrk(types, ":;")) {
				g_ptr_array_add(ps, g_strdup(each[i]));
				continue;
			}
			g_autofree char *plain = g_strdup(types);
			g_strdelimit(plain, "\"", ' ');
			g_auto(GStrv) t = g_strsplit(plain, ",", -1);
			for (int k = 0; t[k]; k++) {
				g_strstrip(t[k]);
				if (*t[k] && strcmp(t[k], "VOICE") && strcmp(t[k], "INTERNET"))
					g_ptr_array_add(ps, g_strconcat("TYPE=", t[k], NULL));
			}
		}
	}
	g_ptr_array_sort(ps, by_text);
	GString *s = g_string_new(name);
	for (guint i = 0; i < ps->len; i++)
		if (!i || strcmp(ps->pdata[i], ps->pdata[i - 1]))
			g_string_append_printf(s, ";%s", (char *)ps->pdata[i]);
	g_string_append_c(s, ':');
	if (v) {
		g_autofree char *val = g_strstrip(g_strdup(v));
		gsize n = strlen(val);
		while (n && val[n - 1] == ';' && (n < 2 || val[n - 2] != '\\'))
			val[--n] = 0;
		g_string_append(s, val);
	}
	return g_string_free(s, FALSE);
}

/* ---- Reading and writing ---- */

static Node *parse(const char *text)
{
	GString *u = g_string_new("");
	if (g_str_has_prefix(text, "\xef\xbb\xbf"))
		text += 3;
	for (const char *p = text; *p; p++) {
		if (*p == '\r')
			continue;
		if (*p == '\n' && (p[1] == ' ' || p[1] == '\t')) {
			p++;
			continue;
		}
		g_string_append_c(u, *p);
	}
	g_auto(GStrv) lines = g_strsplit(u->str, "\n", -1);
	g_string_free(u, TRUE);
	Node *root = NULL;
	g_autoptr(GPtrArray) open = g_ptr_array_new();
	gboolean ok = TRUE;
	for (int i = 0; ok && lines[i]; i++) {
		const char *l = lines[i];
		if (!*l)
			continue;
		if (!g_ascii_strncasecmp(l, "BEGIN:", 6)) {
			if (open->len >= DEEPEST) {
				ok = FALSE;
				continue;
			}
			Node *n = node_new(l + 6);
			if (open->len)
				g_ptr_array_add(((Node *)open->pdata[open->len - 1])->kids, n);
			else if (!root)
				root = n;
			else
				node_free(n), ok = FALSE;       /* (two in one file: not ours to merge) */
			g_ptr_array_add(open, n);
		} else if (!g_ascii_strncasecmp(l, "END:", 4)) {
			ok = open->len && !g_ascii_strcasecmp(((Node *)open->pdata[open->len - 1])->name, l + 4);
			if (ok)
				g_ptr_array_set_size(open, (int)open->len - 1);
		} else {
			/* (a name has no quotes in it: what's in them may hold a '.' or a ':') */
			ok = open->len && value_of(l) && l[strcspn(l, ";:\"")] != '"';
			if (ok)
				g_ptr_array_add(((Node *)open->pdata[open->len - 1])->props, g_strdup(l));
		}
	}
	if (!ok || open->len || !root) {
		node_free(root);
		return NULL;
	}
	return root;
}

static void put_line(GString *s, const char *l)
{
	gsize n = strlen(l);
	gboolean first = TRUE;
	while (n) {
		gsize k = MIN(n, first ? 75 : 74);
		while (k > 1 && k < n && ((guchar)l[k] & 0xc0) == 0x80)
			k--;                            /* (not in the middle of a letter) */
		if (!first)
			g_string_append_c(s, ' ');
		g_string_append_len(s, l, (gssize)k);
		g_string_append(s, "\r\n");
		l += k;
		n -= k;
		first = FALSE;
	}
}

static void write_node(GString *s, Node *n)
{
	g_string_append_printf(s, "BEGIN:%s\r\n", n->name);
	for (guint i = 0; i < n->props->len; i++)
		put_line(s, n->props->pdata[i]);
	for (guint i = 0; i < n->kids->len; i++)
		write_node(s, n->kids->pdata[i]);
	g_string_append_printf(s, "END:%s\r\n", n->name);
}

static char *node_text(Node *n)
{
	GString *s = g_string_new("");
	write_node(s, n);
	return g_string_free(s, FALSE);
}

/* All of it, however it's written, but for when it was. */
static char *node_norm(Node *n);

/* ---- What's what ---- */

static gboolean one_of(const char *s, const char *const *list)
{
	return g_strv_contains(list, s);
}

/* Written by programs, not people: the server's is as good. */
static gboolean is_stamp(const char *name)
{
	static const char *const l[] = {"REV", "PRODID", "CALSCALE", "DTSTAMP", "LAST-MODIFIED", "CREATED", "SEQUENCE",
					"X-MOZ-GENERATION", "X-LIC-ERROR", NULL};
	return one_of(name, l);
}

/* There can be several, each a thing of its own. */
static gboolean is_many(const char *key)
{
	static const char *const l[] = {"TEL", "EMAIL", "ADR", "URL", "IMPP", "X-SOCIALPROFILE", "RELATED", "X-ABRELATEDNAMES",
					"X-ABDATE", "MEMBER", "X-ADDRESSBOOKSERVER-MEMBER", "CATEGORIES", "EXDATE", "ATTENDEE",
					"ATTACH", "COMMENT", "CONTACT", "LANG", "KEY", NULL};
	return one_of(key, l);
}

/* Lines that mean something only together. */
static const char *key_for(const char *name, const char *in)
{
	static const char *const times[] = {"DTSTART", "DTEND", "DURATION", "DUE", "RRULE", "RDATE", "RECURRENCE-ID", NULL};
	static const char *const place[] = {"LOCATION", "GEO", "X-APPLE-STRUCTURED-LOCATION", NULL};
	static const char *const done[] = {"STATUS", "COMPLETED", "PERCENT-COMPLETE", NULL};
	if (!strcmp(in, "VCARD"))
		return name;
	return one_of(name, times) ? "TIME" : one_of(name, place) ? "PLACE" : one_of(name, done) ? "DONE" : name;
}

static GPtrArray *units_of(Node *n)
{
	GPtrArray *out = g_ptr_array_new_with_free_func(unit_free);
	g_autoptr(GHashTable) groups = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	for (guint i = 0; n && i < n->props->len; i++) {
		const char *l = n->props->pdata[i];
		g_autofree char *group = NULL, *name = name_of(l, &group);
		if (is_stamp(name))
			continue;
		Unit *u = group ? g_hash_table_lookup(groups, group) : NULL;
		if (!u) {
			u = g_new0(Unit, 1);
			u->lines = g_ptr_array_new_with_free_func(g_free);
			u->grouped = group != NULL;
			g_ptr_array_add(out, u);
			if (group)
				g_hash_table_insert(groups, g_strdup(group), u);
		}
		const char *bare = group ? l + strlen(group) + 1 : l;
		/* (a group is about what isn't its label) */
		gboolean main = !u->key || (g_str_has_prefix(u->key, "X-ABLABEL") || g_str_has_prefix(u->key, "X-ABADR"));
		if (main && value_of(bare)) {
			g_free(u->key);
			g_free(u->id);
			u->key = g_strdup(key_for(name, n->name));
			g_autofree char *nl = norm_line(bare);
			u->id = g_utf8_casefold(value_of(nl), -1);
		}
		g_ptr_array_add(u->lines, g_strdup(bare));
	}
	for (guint i = 0; i < out->len; i++) {
		Unit *u = out->pdata[i];
		g_autoptr(GPtrArray) ls = g_ptr_array_new_with_free_func(g_free);
		for (guint k = 0; k < u->lines->len; k++)
			g_ptr_array_add(ls, norm_line(u->lines->pdata[k]));
		g_ptr_array_sort(ls, by_text);
		g_ptr_array_add(ls, NULL);
		u->norm = g_strjoinv("\n", (char **)ls->pdata);
	}
	return out;
}

/* Everything of one kind, as one text to compare. */
static char *all_of(GPtrArray *units, const char *key)
{
	g_autoptr(GPtrArray) ls = g_ptr_array_new();
	for (guint i = 0; i < units->len; i++)
		if (!strcmp(((Unit *)units->pdata[i])->key, key))
			g_ptr_array_add(ls, ((Unit *)units->pdata[i])->norm);
	g_ptr_array_sort(ls, by_text);
	g_ptr_array_add(ls, NULL);
	return g_strjoinv("\n", (char **)ls->pdata);
}

static Unit *find_unit(GPtrArray *units, const char *key, const char *id)
{
	for (guint i = 0; i < units->len; i++) {
		Unit *u = units->pdata[i];
		if (!strcmp(u->key, key) && !g_strcmp0(u->id, id))
			return u;
	}
	return NULL;
}

static char *node_norm(Node *n)
{
	g_autoptr(GPtrArray) us = units_of(n), ls = g_ptr_array_new_with_free_func(g_free);
	for (guint i = 0; i < us->len; i++)
		g_ptr_array_add(ls, g_strdup(((Unit *)us->pdata[i])->norm));
	for (guint i = 0; i < n->kids->len; i++)
		g_ptr_array_add(ls, node_norm(n->kids->pdata[i]));
	g_ptr_array_sort(ls, by_text);
	g_ptr_array_insert(ls, 0, g_strdup(n->name));
	g_ptr_array_add(ls, NULL);
	return g_strjoinv("\n", (char **)ls->pdata);
}

/* ---- Names ---- */

/* The parts of an N, five of them (a ';' written "\;" isn't between parts). */
static char **name_parts(GPtrArray *units)
{
	Unit *u = NULL;
	for (guint i = 0; i < units->len && !u; i++)
		if (!strcmp(((Unit *)units->pdata[i])->key, "N"))
			u = units->pdata[i];
	char **out = g_new0(char *, 6);
	const char *p = u ? value_of(u->lines->pdata[0]) : "";
	for (int i = 0; i < 5; i++) {
		const char *e = p;
		while (*e && (*e != ';' || i == 4))
			e += *e == '\\' && e[1] ? 2 : 1;
		out[i] = g_strstrip(g_strndup(p, e - p));
		p = *e ? e + 1 : e;
	}
	return out;
}

/* As it's read: with every part, or with the first and last names (and what's before) only. */
static char *name_words(char **n, gboolean all)
{
	const char *order[] = {n[3], n[1], all ? n[2] : "", n[0], all ? n[4] : ""};
	GString *s = g_string_new("");
	for (int i = 0; i < 5; i++)
		if (*order[i])
			g_string_append_printf(s, "%s%s", s->len ? " " : "", order[i]);
	return g_string_free(s, FALSE);
}

static const char *plain_value(GPtrArray *units, const char *key)
{
	for (guint i = 0; i < units->len; i++)
		if (!strcmp(((Unit *)units->pdata[i])->key, key))
			return value_of(((Unit *)units->pdata[i])->lines->pdata[0]);
	return NULL;
}

/* ---- Merging ---- */

static void take(GPtrArray *out, Unit *u, int *group)
{
	if (u->grouped)
		(*group)++;
	for (guint i = 0; i < u->lines->len; i++)
		g_ptr_array_add(out, u->grouped ? g_strdup_printf("item%d.%s", *group, (char *)u->lines->pdata[i])
						: g_strdup(u->lines->pdata[i]));
}

static void take_all(GPtrArray *out, GPtrArray *units, const char *key, int *group)
{
	for (guint i = 0; i < units->len; i++)
		if (!strcmp(((Unit *)units->pdata[i])->key, key))
			take(out, units->pdata[i], group);
}

static gboolean differs(GPtrArray *a, GPtrArray *b, const char *key)
{
	g_autofree char *x = all_of(a, key), *y = all_of(b, key);
	return strcmp(x, y) != 0;
}

/* The lines of a card or event: FALSE if both changed the same thing, differently. */
static gboolean merge_props(Node *out, Node *base, Node *ours, Node *theirs)
{
	g_autoptr(GPtrArray) B = units_of(base), O = units_of(ours), T = units_of(theirs);
	g_autoptr(GPtrArray) keys = g_ptr_array_new();
	GPtrArray *from[] = {T, O};
	for (int f = 0; f < 2; f++)
		for (guint i = 0; i < from[f]->len; i++) {
			char *k = ((Unit *)from[f]->pdata[i])->key;
			if (!g_ptr_array_find_with_equal_func(keys, k, g_str_equal, NULL))
				g_ptr_array_add(keys, k);
		}
	/* The stamps are theirs, but an event's number goes up. */
	int seq = -1;
	for (guint i = 0; i < ours->props->len; i++)
		if (!g_ascii_strncasecmp(ours->props->pdata[i], "SEQUENCE:", 9))
			seq = atoi((char *)ours->props->pdata[i] + 9);
	for (guint i = 0; i < theirs->props->len; i++) {
		const char *l = theirs->props->pdata[i];
		g_autofree char *name = name_of(l, NULL);
		if (!strcmp(name, "SEQUENCE"))
			seq = MAX(seq, atoi(value_of(l)));
		else if (is_stamp(name))
			g_ptr_array_add(out->props, g_strdup(l));
	}
	if (seq >= 0)
		g_ptr_array_add(out->props, g_strdup_printf("SEQUENCE:%d", seq));

	/* A repeating event moved on one side, a day taken out of it on the other: those days aren't its days now. */
	if (differs(O, T, "TIME") && differs(O, T, "EXDATE") &&
	    ((differs(O, B, "TIME") && differs(T, B, "EXDATE")) || (differs(T, B, "TIME") && differs(O, B, "EXDATE"))))
		return FALSE;

	int group = 0;
	g_auto(GStrv) names = NULL;     /* the N made of both */
	for (guint i = 0; i < keys->len; i++) {
		const char *key = keys->pdata[i];
		if (is_many(key)) {
			for (guint k = 0; k < T->len; k++) {
				Unit *t = T->pdata[k];
				if (strcmp(t->key, key))
					continue;
				Unit *o = find_unit(O, key, t->id), *b = find_unit(B, key, t->id);
				if (!o) {
					if (!b || strcmp(t->norm, b->norm))     /* (taken away here, unless changed there) */
						take(out->props, t, &group);
				} else if (!strcmp(o->norm, t->norm) || !b || !strcmp(o->norm, b->norm)) {
					take(out->props, t, &group);
				} else if (!strcmp(t->norm, b->norm)) {
					take(out->props, o, &group);
				} else {
					return FALSE;
				}
			}
			for (guint k = 0; k < O->len; k++) {
				Unit *o = O->pdata[k];
				if (strcmp(o->key, key) || find_unit(T, key, o->id))
					continue;
				Unit *b = find_unit(B, key, o->id);
				if (!b || strcmp(o->norm, b->norm))
					take(out->props, o, &group);
			}
			continue;
		}
		if (!differs(O, B, key) || !differs(O, T, key)) {
			take_all(out->props, T, key, &group);
		} else if (!differs(T, B, key)) {
			take_all(out->props, O, key, &group);
		} else if (!strcmp(key, "N") && !strcmp(theirs->name, "VCARD")) {
			g_auto(GStrv) b = name_parts(B), o = name_parts(O), t = name_parts(T);
			names = g_new0(char *, 6);
			for (int k = 0; k < 5; k++) {
				if (strcmp(o[k], b[k]) && strcmp(t[k], b[k]) && strcmp(o[k], t[k]))
					return FALSE;
				names[k] = g_strdup(strcmp(o[k], b[k]) ? o[k] : t[k]);
			}
			g_ptr_array_add(out->props, g_strdup_printf("N:%s;%s;%s;%s;%s", names[0], names[1], names[2], names[3], names[4]));
		} else if (!strcmp(key, "FN") && !strcmp(theirs->name, "VCARD")) {
			;       /* below: N may come after it */
		} else {
			return FALSE;
		}
	}
	if (!strcmp(theirs->name, "VCARD") && differs(O, B, "FN") && differs(T, B, "FN") && differs(O, T, "FN")) {
		/* The name in full, made again of its parts, if that's all that both of them were. */
		g_auto(GStrv) o = name_parts(O), t = name_parts(T);
		const char *of = plain_value(O, "FN"), *tf = plain_value(T, "FN");
		g_autofree char *o1 = name_words(o, TRUE), *o2 = name_words(o, FALSE), *t1 = name_words(t, TRUE), *t2 = name_words(t, FALSE);
		if (!names || (g_strcmp0(of, o1) && g_strcmp0(of, o2)) || (g_strcmp0(tf, t1) && g_strcmp0(tf, t2)))
			return FALSE;
		g_autofree char *fn = name_words(names, TRUE);
		g_ptr_array_add(out->props, g_strconcat("FN:", fn, NULL));
	}
	return TRUE;
}

/* Which one a part of a calendar file is: the event, one changed day of it, a time zone. */
static char *kid_id(Node *n)
{
	static const char *const by[] = {"RECURRENCE-ID", "TZID", NULL};
	if (!strcmp(n->name, "VALARM"))
		return node_norm(n);            /* (an alarm is what it says) */
	for (guint i = 0; i < n->props->len; i++) {
		g_autofree char *name = name_of(n->props->pdata[i], NULL);
		if (one_of(name, by)) {
			g_autofree char *l = norm_line(n->props->pdata[i]);
			return g_strconcat(n->name, " ", l, NULL);
		}
	}
	return g_strdup(n->name);
}

static Node *find_kid(Node *n, const char *id)
{
	if (!n)
		return NULL;
	if (!n->by_id) {                        /* (an event can have hundreds of changed days) */
		n->by_id = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
		for (guint i = 0; i < n->kids->len; i++) {
			char *k = kid_id(n->kids->pdata[i]);
			if (g_hash_table_contains(n->by_id, k))
				g_free(k);      /* (the first is the one) */
			else
				g_hash_table_insert(n->by_id, k, n->kids->pdata[i]);
		}
	}
	return g_hash_table_lookup(n->by_id, id);
}

static gboolean same_node(Node *a, Node *b)
{
	g_autofree char *x = node_norm(a), *y = node_norm(b);
	return !strcmp(x, y);
}

static gboolean is_master(Node *n)
{
	for (guint i = 0; i < n->props->len; i++) {
		g_autofree char *name = name_of(n->props->pdata[i], NULL);
		if (!strcmp(name, "RECURRENCE-ID"))
			return FALSE;
	}
	return !strcmp(n->name, "VEVENT") || !strcmp(n->name, "VTODO");
}

static gboolean same_kid(Node *a, Node *b)
{
	return a && b ? same_node(a, b) : a == b;
}

/* Did side change when the event is (moved), or one day of it (days), other than as the other side did? */
static void what_changed(Node *base, Node *side, Node *other, gboolean *moved, gboolean *days)
{
	Node *in[] = {base, side};
	*moved = *days = FALSE;
	for (int n = 0; n < 2; n++)
		for (guint i = 0; in[n] && i < in[n]->kids->len; i++) {
			Node *k = in[n]->kids->pdata[i];
			if (strcmp(k->name, "VEVENT") && strcmp(k->name, "VTODO"))
				continue;
			g_autofree char *id = kid_id(k);
			Node *b = find_kid(base, id), *s = find_kid(side, id), *o = find_kid(other, id);
			if (is_master(k)) {
				g_autoptr(GPtrArray) x = units_of(b), y = units_of(s), z = units_of(o);
				*moved |= differs(x, y, "TIME") && differs(y, z, "TIME");
			} else {
				*days |= !same_kid(b, s) && !same_kid(s, o);
			}
		}
}

static Node *copy_node(Node *n)
{
	g_autofree char *t = node_text(n);
	return parse(t);
}

static Node *merge_nodes(Node *base, Node *ours, Node *theirs)
{
	Node *out = node_new(theirs->name);
	gboolean om, od, tm, td;
	what_changed(base, ours, theirs, &om, &od);
	what_changed(base, theirs, ours, &tm, &td);
	if (!merge_props(out, base, ours, theirs) || (om && td) || (tm && od)) {
		node_free(out);
		return NULL;
	}
	for (guint i = 0; i < theirs->kids->len; i++) {
		Node *t = theirs->kids->pdata[i];
		g_autofree char *id = kid_id(t);
		Node *o = find_kid(ours, id), *b = find_kid(base, id), *k = NULL;
		if (!o && b && same_node(t, b))
			continue;                       /* taken away here */
		if (!o || !strcmp(t->name, "VTIMEZONE") || same_node(o, t))
			k = copy_node(t);
		else if (!(k = merge_nodes(b, o, t))) {
			node_free(out);
			return NULL;
		}
		g_ptr_array_add(out->kids, k);
	}
	for (guint i = 0; i < ours->kids->len; i++) {
		Node *o = ours->kids->pdata[i];
		g_autofree char *id = kid_id(o);
		if (find_kid(theirs, id))
			continue;
		Node *b = find_kid(base, id);
		if (!b || !same_node(o, b) || !strcmp(o->name, "VTIMEZONE"))
			g_ptr_array_add(out->kids, copy_node(o));
	}
	return out;
}

char *dav_merge(const char *base, const char *ours, const char *theirs)
{
	Node *b = base ? parse(base) : NULL, *o = parse(ours), *t = parse(theirs), *m = NULL;
	char *out = NULL;
	if (o && t && !strcmp(o->name, t->name)) {
		if (!b || strcmp(b->name, t->name)) {
			node_free(b);
			b = node_new(t->name);          /* nothing known of before: what only one of them has is kept */
		}
		m = same_node(o, t) ? copy_node(t) : merge_nodes(b, o, t);
		/* (nothing of ours in it: theirs, letter for letter) */
		if (m)
			out = same_node(m, t) ? g_strdup(theirs) : node_text(m);
	}
	node_free(b);
	node_free(o);
	node_free(t);
	node_free(m);
	return out;
}

gboolean dav_same(const char *a, const char *b)
{
	Node *x = parse(a), *y = parse(b);
	gboolean same = x && y ? same_node(x, y) : !strcmp(a, b);
	node_free(x);
	node_free(y);
	return same;
}

/* ---- A second copy ---- */

#define MARK " (other version)"

/* The mark, on the end of a value's part-th part (0: the first). */
static char *marked(const char *line, int part)
{
	const char *v = value_of(line), *e = v;
	for (int i = 0; ; i++) {
		while (*e && *e != ';')
			e += *e == '\\' && e[1] ? 2 : 1;
		if (i == part || !*e)
			break;
		e++;
	}
	g_autofree char *head = g_strndup(line, e - line);
	return g_strconcat(head, MARK, e, NULL);
}

static void make_other(Node *n, const char *uid)
{
	/* (invitations aren't sent again, or answered, for a copy) */
	static const char *const drop[] = {"ATTENDEE", "ORGANIZER", "METHOD", "REQUEST-STATUS", NULL};
	gboolean card = !strcmp(n->name, "VCARD"), event = !strcmp(n->name, "VEVENT") || !strcmp(n->name, "VTODO"), named = FALSE;
	for (guint i = 0; i < n->props->len; i++) {
		char *l = n->props->pdata[i], *to = NULL;
		g_autofree char *name = name_of(l, NULL);
		if (one_of(name, drop)) {
			g_ptr_array_remove_index(n->props, i--);
			continue;
		}
		if (!strcmp(name, "UID")) {
			to = g_strconcat("UID:", uid, NULL);
		} else if (card && !strcmp(name, "FN")) {
			g_autofree char *esc = g_strdup(value_of(l));
			to = g_strconcat("FN:", esc, MARK, NULL);
		} else if (card && !strcmp(name, "N")) {
			const char *v = value_of(l);
			to = marked(l, *v == ';' ? 1 : 0);      /* (no last name: the first) */
		} else if (card && !strcmp(name, "ORG")) {
			gboolean company = FALSE;
			for (guint k = 0; k < n->props->len; k++)
				company |= !g_ascii_strncasecmp(n->props->pdata[k], "X-ABShowAs", 10);
			if (company)
				to = marked(l, 0);
		} else if (event && !strcmp(name, "SUMMARY")) {
			to = g_strconcat(l, MARK, NULL);
			named = TRUE;
		}
		if (to) {
			g_free(l);
			n->props->pdata[i] = to;
		}
	}
	if (event && !named)
		g_ptr_array_add(n->props, g_strdup("SUMMARY:Event" MARK));
	for (guint i = 0; i < n->kids->len; i++)
		make_other(n->kids->pdata[i], uid);
}

char *dav_second_copy(const char *ours, const char *uid)
{
	Node *n = parse(ours);
	if (!n)
		return NULL;
	make_other(n, uid);
	char *s = node_text(n);
	node_free(n);
	return s;
}

char *dav_item_title(const char *text)
{
	Node *n = parse(text), *k = n;
	for (guint i = 0; n && strcmp(n->name, "VCARD") && i < n->kids->len; i++)
		if (is_master(n->kids->pdata[i])) {
			k = n->kids->pdata[i];
			break;
		}
	char *out = NULL;
	for (guint i = 0; k && !out && i < k->props->len; i++) {
		g_autofree char *name = name_of(k->props->pdata[i], NULL);
		if (!strcmp(name, "FN") || !strcmp(name, "SUMMARY")) {
			out = g_strdup(value_of(k->props->pdata[i]));
			/* "\," is a comma */
			char *w = out;
			for (char *p = out; *p; p++) {
				if (*p == '\\' && p[1])
					p++, *w++ = *p == 'n' || *p == 'N' ? ' ' : *p;
				else
					*w++ = *p;
			}
			*w = 0;
		}
	}
	node_free(n);
	return out && *out ? out : (g_free(out), g_strdup(_("Untitled")));
}
