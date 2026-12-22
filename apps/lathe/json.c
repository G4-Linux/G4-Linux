/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "json.h"

#include <string.h>

typedef struct { const char *p, *end; int depth; } In;

static Json *value(In *in);

static void space(In *in) { while (in->p < in->end && strchr(" \t\r\n", *in->p) && *in->p) in->p++; }

void json_free(Json *j)
{
	if (!j)
		return;
	g_free(j->str);
	g_free(j->key);
	if (j->in)
		g_ptr_array_free(j->in, TRUE);
	g_free(j);
}

static int hex4(In *in)
{
	int v = 0;
	if (in->end - in->p < 4)
		return -1;
	for (int i = 0; i < 4; i++) {
		int d = g_ascii_xdigit_value(*in->p++);
		if (d < 0)
			return -1;
		v = v * 16 + d;
	}
	return v;
}

/* After the opening quote */
static char *string(In *in)
{
	GString *s = g_string_new(NULL);
	while (in->p < in->end && *in->p != '"') {
		const char *from = in->p;
		while (in->p < in->end && *in->p != '"' && *in->p != '\\')
			in->p++;
		g_string_append_len(s, from, in->p - from);
		if (in->p >= in->end || *in->p == '"')
			break;
		if (++in->p >= in->end)
			break;
		char c = *in->p++;
		switch (c) {
		case 'n': g_string_append_c(s, '\n'); break;
		case 't': g_string_append_c(s, '\t'); break;
		case 'r': g_string_append_c(s, '\r'); break;
		case 'b': g_string_append_c(s, '\b'); break;
		case 'f': g_string_append_c(s, '\f'); break;
		case 'u': {
			int u = hex4(in);
			if (u >= 0xd800 && u < 0xdc00 && in->end - in->p > 5 && in->p[0] == '\\' && in->p[1] == 'u') {
				in->p += 2;
				int lo = hex4(in);
				u = lo >= 0xdc00 && lo < 0xe000 ? 0x10000 + ((u - 0xd800) << 10) + (lo - 0xdc00) : 0xfffd;
			}
			/* (a zero would end the C string early) */
			g_string_append_unichar(s, u <= 0 || (u >= 0xd800 && u < 0xe000) ? 0xfffd : (gunichar)u);
			break;
		}
		default: g_string_append_c(s, c);
		}
	}
	if (in->p >= in->end) {
		g_string_free(s, TRUE);
		return NULL;
	}
	in->p++;
	if (!g_utf8_validate(s->str, (gssize)s->len, NULL)) {
		char *v = g_utf8_make_valid(s->str, (gssize)s->len);
		g_string_free(s, TRUE);
		return v;
	}
	return g_string_free(s, FALSE);
}

static gboolean word(In *in, const char *w)
{
	gsize n = strlen(w);
	if ((gsize)(in->end - in->p) < n || memcmp(in->p, w, n))
		return FALSE;
	in->p += n;
	return TRUE;
}

static Json *value(In *in)
{
	space(in);
	if (in->p >= in->end || in->depth > 200)
		return NULL;
	Json *j = g_new0(Json, 1);
	char c = *in->p;
	if (c == '"') {
		in->p++;
		j->type = J_STRING;
		j->str = string(in);
		if (j->str)
			return j;
	} else if (c == '{' || c == '[') {
		char close = c == '{' ? '}' : ']';
		in->p++;
		in->depth++;
		j->type = c == '{' ? J_OBJECT : J_ARRAY;
		j->in = g_ptr_array_new_with_free_func((GDestroyNotify)json_free);
		space(in);
		if (in->p < in->end && *in->p == close) {
			in->p++;
			in->depth--;
			return j;
		}
		for (;;) {
			char *key = NULL;
			if (c == '{') {
				space(in);
				if (in->p >= in->end || *in->p++ != '"' || !(key = string(in)))
					break;
				space(in);
				if (in->p >= in->end || *in->p++ != ':') {
					g_free(key);
					break;
				}
			}
			Json *v = value(in);
			if (!v) {
				g_free(key);
				break;
			}
			v->key = key;
			g_ptr_array_add(j->in, v);
			space(in);
			if (in->p >= in->end)
				break;
			char d = *in->p++;
			if (d == close) {
				in->depth--;
				return j;
			}
			if (d != ',')
				break;
		}
	} else if (word(in, "true") || word(in, "false")) {
		j->type = J_BOOL;
		j->num = c == 't';
		return j;
	} else if (word(in, "null")) {
		return j;
	} else if (c == '-' || g_ascii_isdigit(c)) {
		char n[64];
		gsize k = 0;
		while (in->p < in->end && k < sizeof n - 1 && *in->p && strchr("+-.eE0123456789", *in->p))
			n[k++] = *in->p++;
		n[k] = 0;
		j->type = J_NUMBER;
		j->num = g_ascii_strtod(n, NULL);
		return j;
	}
	json_free(j);
	return NULL;
}

Json *json_parse(const char *s, gsize len)
{
	In in = {s, s + len, 0};
	Json *j = value(&in);
	space(&in);
	if (j && in.p != in.end) {
		json_free(j);
		return NULL;
	}
	return j;
}

const Json *json_get(const Json *j, const char *key)
{
	for (guint i = 0; j && j->type == J_OBJECT && i < j->in->len; i++)
		if (!strcmp(((Json *)j->in->pdata[i])->key, key))
			return j->in->pdata[i];
	return NULL;
}

const char *json_str(const Json *j, const char *key)
{
	const Json *v = key ? json_get(j, key) : j;
	return v && v->type == J_STRING ? v->str : NULL;
}

int json_int(const Json *j, const char *key, int dflt)
{
	const Json *v = key ? json_get(j, key) : j;
	return v && v->type == J_NUMBER && v->num > -2147483648.0 && v->num < 2147483647.0 ? (int)v->num : dflt;
}

int json_len(const Json *j) { return j && j->type == J_ARRAY ? (int)j->in->len : 0; }
const Json *json_at(const Json *j, int i) { return i >= 0 && i < json_len(j) ? j->in->pdata[i] : NULL; }

void json_quote(GString *out, const char *s, gssize len)
{
	const char *end = s + (len < 0 ? (gssize)strlen(s) : len);
	g_string_append_c(out, '"');
	while (s < end) {
		const char *from = s;
		while (s < end && (guchar)*s >= 0x20 && *s != '"' && *s != '\\')
			s++;
		g_string_append_len(out, from, s - from);
		if (s >= end)
			break;
		if (*s == '\n')
			g_string_append(out, "\\n");
		else if (*s == '\t')
			g_string_append(out, "\\t");
		else if (*s == '"' || *s == '\\')
			g_string_append_printf(out, "\\%c", *s);
		else
			g_string_append_printf(out, "\\u%04x", (guchar)*s);
		s++;
	}
	g_string_append_c(out, '"');
}
