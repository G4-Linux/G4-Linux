/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Any town, for the weather: 160,000 of them, in a list on the Mac (towns.py makes it from GeoNames'). Nothing is
 * asked of anybody while somebody types; only the forecast for the town chosen is, from MET Norway. */
#include "today.h"

#include <stdlib.h>
#include <string.h>

#define FILE_OF_TOWNS "/usr/share/g4linux/towns"

/* The text with the accents off and in small letters: as people type a name, and as it's looked for. */
static char *plain(const char *s)
{
	g_autofree char *a = g_str_to_ascii(s, "C");
	return g_ascii_strdown(a, -1);
}

static gboolean begins(const char *at, const char *end, const char *q, size_t n)
{
	return (size_t)(end - at) >= n && !g_ascii_strncasecmp(at, q, n);
}

/* What fits the words typed, at most `most` of them: "wellin", "new ply", "nelson, new zealand". Those whose name begins
 * so come first, then those with a later word that does ("plymouth": New Plymouth); each kind as in the list, the
 * largest first. Free with towns_free. */
GPtrArray *towns_like(const char *words, guint most)
{
	GPtrArray *found = g_ptr_array_new_with_free_func((GDestroyNotify)town_free);
	g_auto(GStrv) parts = g_strsplit(words ? words : "", ",", 2);
	g_autofree char *q = parts[0] ? plain(g_strstrip(parts[0])) : g_strdup("");
	g_autofree char *in = parts[0] && parts[1] ? plain(g_strstrip(parts[1])) : NULL;
	size_t n = strlen(q);
	const char *file = g_getenv("G4_TOWNS");
	g_autoptr(GMappedFile) map = n ? g_mapped_file_new(file ? file : FILE_OF_TOWNS, FALSE, NULL) : NULL;
	if (!map)
		return found;
	g_autoptr(GPtrArray) zones = g_ptr_array_new_with_free_func(g_free), regions = g_ptr_array_new_with_free_func(g_free);
	g_autoptr(GPtrArray) later = g_ptr_array_new_with_free_func((GDestroyNotify)town_free);
	const char *p = g_mapped_file_get_contents(map), *end = p + g_mapped_file_get_length(map);
	while (p < end && found->len < most) {
		const char *nl = memchr(p, '\n', end - p), *line = p;
		if (!nl)
			break;
		p = nl + 1;
		if (line[0] == '#')
			continue;
		if ((line[0] == 'Z' || line[0] == 'R') && line[1] == '\t') {
			g_ptr_array_add(line[0] == 'Z' ? zones : regions, g_strndup(line + 2, nl - line - 2));
			continue;
		}
		const char *t1 = memchr(line, '\t', nl - line), *t2 = t1 ? memchr(t1 + 1, '\t', nl - t1 - 1) : NULL;
		if (!t2)
			continue;
		/* (what to look for: the name, or how it's written without its accents) */
		const char *key = t2 > t1 + 1 ? t1 + 1 : line, *kend = t2 > t1 + 1 ? t2 : t1;
		gboolean first = begins(key, kend, q, n), word = FALSE;
		if (!first && later->len < most)
			for (const char *c = key + 1; c < kend && !word; c++)
				word = (c[-1] == ' ' || c[-1] == '-' || c[-1] == '\'') && begins(c, kend, q, n);
		if (!first && !word)
			continue;
		char *e;
		guint r = strtoul(t2 + 1, &e, 10), z = strtoul(e, &e, 10);
		if (r >= regions->len || z >= zones->len)
			continue;
		if (in && *in) {
			g_autofree char *where = plain(regions->pdata[r]);
			g_autofree char *mid = g_strconcat(" ", in, NULL);
			if (!g_str_has_prefix(where, in) && !strstr(where, mid))
				continue;
		}
		Town *t = g_new0(Town, 1);
		t->name = g_strndup(line, t1 - line);
		t->region = g_strdup(regions->pdata[r]);
		t->tzid = g_strdup(zones->pdata[z]);
		t->lat = g_ascii_strtod(e, &e);
		t->lon = g_ascii_strtod(e, &e);
		g_ptr_array_add(first ? found : later, t);
	}
	while (found->len < most && later->len)
		g_ptr_array_add(found, g_ptr_array_steal_index(later, 0));
	return found;
}

void town_free(Town *t)
{
	if (!t)
		return;
	g_free(t->name);
	g_free(t->region);
	g_free(t->tzid);
	g_free(t);
}
