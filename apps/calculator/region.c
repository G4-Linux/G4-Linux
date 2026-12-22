/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Numbers as the person's region writes them: 1.234,5 in Germany, 1 234,5 in France. The
 * engine works with, and its tests expect, "1,234.5"; only what's shown, copied and pasted
 * passes through here, and in New Zealand it comes out as it went in. */
#include "calculator.h"

#include <locale.h>
#include <string.h>
#include "g4tr.h"

static char dec[8] = ".", group[8] = ",";

static void look(void)
{
	static char of[64];
	const char *l = setlocale(LC_TIME, NULL);
	if (!l || !strcmp(of, l))
		return;
	g_strlcpy(of, l, sizeof of);
	g_strlcpy(dec, g4_decimal(), sizeof dec);
	g_strlcpy(group, ",", sizeof group);
	locale_t n = newlocale(LC_NUMERIC_MASK, l, (locale_t)0);
	if (n) {
		locale_t before = uselocale(n);
		g_strlcpy(group, localeconv()->thousands_sep, sizeof group);
		uselocale(before);
		freelocale(n);
	}
	if (!strcmp(dec, ".") && !*group)
		g_strlcpy(group, ",", sizeof group);     /* (C) */
	else if (!strcmp(group, dec) || !*group)
		g_strlcpy(group, "\xe2\x80\xaf", sizeof group);   /* (a narrow space: Portugal's, which has none of its own) */
}

const char *calc_point_sign(void)
{
	look();
	return dec;
}

/* "1,234.5 + 2" -> "1.234,5 + 2": the points and commas beside a digit; words are left alone. */
char *calc_to_region(const char *s)
{
	look();
	GString *o = g_string_new("");
	for (const char *p = s; *p; p++) {
		gboolean digits = p > s && g_ascii_isxdigit(p[-1]);
		if (*p == '.' && digits)
			g_string_append(o, dec);
		else if (*p == ',' && digits && g_ascii_isxdigit(p[1]))
			g_string_append(o, group);
		else
			g_string_append_c(o, *p);
	}
	return g_string_free(o, FALSE);
}

/* A number copied from elsewhere, as the engine reads them. Where the decimal sign is a comma, "1.234,5" and
 * "0,5" are the region's; "1.234" is a thousand and more, but "3.14" can only be a point. */
char *calc_from_region(const char *s)
{
	look();
	if (!s)
		return NULL;
	if (strcmp(dec, ",")) {
		/* Switzerland's 1’234.5, and 1'234.5 as it's typed there: without its marks. (English commas: the engine's.) */
		if (!strcmp(group, ","))
			return g_strdup(s);
		GString *o = g_string_new("");
		for (const char *p = s; *p;) {
			gsize n = g_str_has_prefix(p, group) ? strlen(group) : *p == '\'' ? 1 : 0;
			if (n && p > s && g_ascii_isdigit(p[-1]) && g_ascii_isdigit(p[n]))
				p += n;
			else
				g_string_append_c(o, *p++);
		}
		return g_string_free(o, FALSE);
	}
	const char *comma = strchr(s, ','), *point = strchr(s, '.');
	if (comma && (strchr(comma + 1, ',') || (point && strrchr(s, '.') > comma)))
		return g_strdup(s);                     /* 1,234,567 or 1,234.5: English */
	gboolean groups = FALSE;
	if (!comma && point && point > s && g_ascii_isdigit(point[-1]) && !strcmp(group, ".")) {
		groups = !(point == s + 1 && *s == '0');  /* (0.125 isn't a hundred and twenty-five) */
		for (const char *p = point; p && groups; p = strchr(p + 1, '.'))
			groups = g_ascii_isdigit(p[1]) && g_ascii_isdigit(p[2]) && g_ascii_isdigit(p[3]) && !g_ascii_isdigit(p[4]);
	}
	GString *o = g_string_new("");
	for (const char *p = s; *p; p++) {
		if (*p == '.' && (comma || groups))
			continue;
		g_string_append_c(o, *p == ',' ? '.' : *p);
	}
	return g_string_free(o, FALSE);
}

int calc_region_test(void)
{
	static const struct { const char *in, *shown, *back; } de[] = {
		{"1,234.5", "1.234,5", "1234.5"}, {"0.3", "0,3", "0.3"}, {"-15", "-15", "-15"}, {"1.18e21", "1,18e21", "1.18e21"},
		{"18,446,744,073,709,551,616", "18.446.744.073.709.551.616", "18446744073709551616"},
		{"1,234.5 × 2", "1.234,5 × 2", "1234.5 × 2"}, {"5.", "5,", "5."},
	}, paste[] = {{"3.14", "", "3.14"}, {"1,234.5", "", "1,234.5"}, {"1.234", "", "1234"}, {"0.125", "", "0.125"}, {"0,125", "", "0.125"}};
	int bad = 0;
	for (guint i = 0; i < G_N_ELEMENTS(de); i++) {
		g_autofree char *a = calc_to_region(de[i].in), *b = calc_from_region(a);
		gboolean here = !strcmp(calc_point_sign(), ",") && !strcmp(group, ".");
		/* (New Zealand: as it was, both ways. Elsewhere at least the way back, where the point is a point.) */
		gboolean ok = here ? !strcmp(a, de[i].shown) && !strcmp(b, de[i].back) 
			      : strcmp(dec, ".") ? TRUE
			      : !strcmp(group, ",") ? !strcmp(a, de[i].in) && !strcmp(b, de[i].in)
						    : !strcmp(b, de[i].back);
		if (!ok)
			bad++, g_printerr("FAIL  region: %s -> %s -> %s\n", de[i].in, a, b);
	}
	for (guint i = 0; !strcmp(dec, ",") && !strcmp(group, ".") && i < G_N_ELEMENTS(paste); i++) {
		g_autofree char *b = calc_from_region(paste[i].in);
		if (strcmp(b, paste[i].back))
			bad++, g_printerr("FAIL  region: pasted %s -> %s\n", paste[i].in, b);
	}
	return bad;
}
