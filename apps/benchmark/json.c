/* SPDX-License-Identifier: GPL-2.0-or-later */
/* As much JSON as a result file needs. The reader takes a file from anywhere: it trusts nothing about it. */
#include "bench.h"

#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

struct reader { const char *at, *end; const char *bad; int depth; };

void json_free(struct json *j)
{
	while (j) {
		struct json *n = j->next;
		json_free(j->child);
		free(j->str); free(j->key); free(j);
		j = n;
	}
}

static void space(struct reader *r) { while (r->at < r->end && strchr(" \t\r\n", *r->at) && *r->at) r->at++; }

static int hex4(struct reader *r, unsigned *u)
{
	*u = 0;
	if (r->end - r->at < 4) return 0;
	for (int i = 0; i < 4; i++) {
		char c = *r->at++;
		if (!isxdigit((unsigned char)c)) return 0;
		*u = *u * 16 + (unsigned)(isdigit((unsigned char)c) ? c - '0' : tolower((unsigned char)c) - 'a' + 10);
	}
	return 1;
}

static char *string(struct reader *r)
{
	size_t n = 0, room = 32;
	char *s = malloc(room);
	r->at++;
	while (r->at < r->end && *r->at != '"') {
		unsigned u = (unsigned char)*r->at++;
		if (n + 5 > room) s = realloc(s, room *= 2);
		if (u < 0x20) { r->bad = "a line break in a string"; break; }
		if (u != '\\') { s[n++] = (char)u; continue; }
		if (r->at >= r->end) break;
		char c = *r->at++;
		const char *from = "\"\\/bfnrt", *to = "\"\\/\b\f\n\r\t", *p = strchr(from, c);
		if (p && c) { s[n++] = to[p - from]; continue; }
		if (c != 'u' || !hex4(r, &u)) { r->bad = "a wrong escape in a string"; break; }
		if (u >= 0xd800 && u < 0xdc00) {
			unsigned v;
			if (r->end - r->at < 6 || r->at[0] != '\\' || r->at[1] != 'u') { r->bad = "half a character"; break; }
			r->at += 2;
			if (!hex4(r, &v) || v < 0xdc00 || v > 0xdfff) { r->bad = "half a character"; break; }
			u = 0x10000 + ((u - 0xd800) << 10) + (v - 0xdc00);
		}
		if (u < 0x80) s[n++] = (char)u;
		else if (u < 0x800) { s[n++] = (char)(0xc0 | u >> 6); s[n++] = (char)(0x80 | (u & 63)); }
		else if (u < 0x10000) { s[n++] = (char)(0xe0 | u >> 12); s[n++] = (char)(0x80 | (u >> 6 & 63)); s[n++] = (char)(0x80 | (u & 63)); }
		else { s[n++] = (char)(0xf0 | u >> 18); s[n++] = (char)(0x80 | (u >> 12 & 63)); s[n++] = (char)(0x80 | (u >> 6 & 63)); s[n++] = (char)(0x80 | (u & 63)); }
	}
	s[n] = 0;
	if (r->at >= r->end) r->bad = "a string without an end"; else r->at++;
	return s;
}

static int word(struct reader *r, const char *w)
{
	size_t n = strlen(w);
	if ((size_t)(r->end - r->at) < n || memcmp(r->at, w, n)) return 0;
	r->at += n;
	return 1;
}

static struct json *value(struct reader *r)
{
	struct json *j = calloc(1, sizeof *j);
	space(r);
	if (r->at >= r->end) { r->bad = "it stops in the middle"; return j; }
	char c = *r->at;
	if (c == '{' || c == '[') {
		struct json **last = &j->child;
		char shut = c == '{' ? '}' : ']';
		j->type = c == '{' ? JOBJ : JARR;
		r->at++;
		if (++r->depth > 40) { r->bad = "too deep"; return j; }
		space(r);
		if (r->at < r->end && *r->at == shut) { r->at++; r->depth--; return j; }
		while (!r->bad) {
			char *key = NULL;
			if (c == '{') {
				space(r);
				if (r->at >= r->end || *r->at != '"') { r->bad = "a name is missing"; break; }
				key = string(r);
				space(r);
				if (r->bad || r->at >= r->end || *r->at != ':') { if (!r->bad) r->bad = "a colon is missing"; free(key); break; }
				r->at++;
			}
			*last = value(r);
			(*last)->key = key;
			last = &(*last)->next;
			if (r->bad) break;
			space(r);
			if (r->at >= r->end) { r->bad = "it stops in the middle"; break; }
			if (*r->at == shut) { r->at++; break; }
			if (*r->at++ != ',') r->bad = "a comma is missing";
		}
		r->depth--;
	} else if (c == '"') {
		j->type = JSTR;
		j->str = string(r);
	} else if (word(r, "true")) { j->type = JBOOL; j->num = 1; }
	else if (word(r, "false")) j->type = JBOOL;
	else if (word(r, "null")) j->type = JNULL;
	else if (c == '-' || isdigit((unsigned char)c)) {
		char b[64], *e;
		size_t n = 0;
		while (r->at < r->end && n < sizeof b - 1 && *r->at && strchr("+-.eE0123456789", *r->at)) b[n++] = *r->at++;
		b[n] = 0;
		j->type = JNUM;
		j->num = strtod(b, &e);
		if (*e || !isfinite(j->num)) r->bad = "a wrong number";
	} else r->bad = "something that isn't JSON";
	return j;
}

struct json *json_read(const char *text, size_t n, char *why, size_t whyn)
{
	struct reader r = { text, text + n, NULL, 0 };
	struct json *j = value(&r);
	space(&r);
	if (!r.bad && r.at < r.end) r.bad = "more after its end";
	if (!r.bad) return j;
	if (why) snprintf(why, whyn, "%s, at byte %ld", r.bad, (long)(r.at - text));
	json_free(j);
	return NULL;
}

struct json *json_file(const char *path, char *why, size_t whyn)
{
	FILE *f = fopen(path, "rb");
	size_t n = 0, room = 1 << 16;
	if (!f) { snprintf(why, whyn, "can't be opened"); return NULL; }
	char *t = malloc(room);
	for (size_t got; (got = fread(t + n, 1, room - n, f)) > 0;) {
		n += got;
		if (n == room) {
			if (room >= 64 << 20) { snprintf(why, whyn, "it's too large to be a result"); fclose(f); free(t); return NULL; }
			t = realloc(t, room *= 2);
		}
	}
	fclose(f);
	struct json *j = json_read(t, n, why, whyn);
	free(t);
	return j;
}

const struct json *json_get(const struct json *j, const char *key)
{
	if (!j || j->type != JOBJ) return NULL;
	for (j = j->child; j; j = j->next) if (j->key && !strcmp(j->key, key)) return j;
	return NULL;
}

const char *json_str(const struct json *j, const char *key, const char *or)
{
	const struct json *v = json_get(j, key);
	return v && v->type == JSTR ? v->str : or;
}

double json_num(const struct json *j, const char *key, double or)
{
	const struct json *v = json_get(j, key);
	return v && v->type == JNUM ? v->num : or;
}

int json_len(const struct json *j)
{
	int n = 0;
	for (j = j ? j->child : NULL; j; j = j->next) n++;
	return n;
}

void json_puts(FILE *f, const char *s)
{
	putc('"', f);
	for (; *s; s++) {
		unsigned char c = (unsigned char)*s;
		if (c == '"' || c == '\\') fprintf(f, "\\%c", c);
		else if (c < 0x20 || c == 0x7f) fprintf(f, "\\u%04x", c);
		else putc(c, f);
	}
	putc('"', f);
}

void json_putn(FILE *f, double v)
{
	if (isfinite(v)) fprintf(f, "%.6g", v); else fputs("null", f);
}

/* Results made before 23 December 2026 don't say the top speed, and what they measured is too low by the measuring loop's own
 * count and branch: 128 additions took a G4 129.87 cycles (a PowerBook of 998.4 MHz measured itself as 984.065, in every run). */
double mac_clock_measured(const struct json *mac)
{
	double mhz = json_num(mac, "clock_measured_mhz", 0);
	return !(mhz > 0) ? 0 : !json_get(mac, "clock_top_mhz") && json_str(mac, "pvr", "")[0] ? mhz * 129.87 / 128 : mhz;
}

double mac_clock(const struct json *mac)
{
	double top = json_num(mac, "clock_top_mhz", 0);
	return top > 0 ? top : mac_clock_measured(mac);
}

const char *clock_unit(double mhz, double *value, int *digits)
{
	int hundredths = (int)(mhz / 10 + 0.5);
	*value = mhz < 995 ? mhz : mhz / 1000;
	*digits = mhz < 995 || hundredths % 100 == 0 ? 0 : hundredths % 10 == 0 ? 1 : 2;
	return mhz < 995 ? "MHz" : "GHz";
}
