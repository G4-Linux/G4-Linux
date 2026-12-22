/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Makes the word list that spell checking looks words up in, from Hunspell's English dictionaries (app-dicts/myspell-en)
 * and our own list for New Zealand, when the package is built:
 *
 *   mkwords OUT nz.txt DIR/en_GB DIR/en_AU DIR/en_US DIR/en_CA DIR/en_ZA      (each with .aff and .dic)
 *
 * Every form of every word is written out (their rules say how "travel" makes "travelled"), sorted by its UTF-8 bytes, with
 * the languages that have it. Words that share a beginning with the one before say only how much, and it starts afresh
 * every 16 words, so that the file can be searched where it lies, with nothing loaded or unpacked (../words/spell.h):
 *
 *   "G4WORDS1", n: how many blocks, n + 1 times where each begins (the last: the end), then the blocks:
 *     16 times (the last block may have fewer): shared (1 byte), more (1 byte), "more" bytes, languages (1 byte)
 *
 * Numbers are four bytes, the biggest first, wherever it's made and read: the same file on every machine. */
#include <glib.h>
#include <stdio.h>
#include <string.h>

enum { NOT_OFFERED = 0x80, NZ = 0x20 };          /* 1, 2, 4...: the dictionaries, in the order given */

typedef struct {
	gboolean prefix, cross;
	char *strip, *add, *cond;
} Rule;

static GHashTable *words;                       /* word -> its languages */
static GHashTable *rules;                       /* flag -> GPtrArray of Rule */
static gunichar nosuggest, onlypart, forbidden;

static void add(const char *w, int bits)
{
	gsize n = strlen(w);
	/* ("Kiwi's": the reader takes the 's off) */
	if (!n || n > 60 || g_str_has_suffix(w, "'s") || strpbrk(w, " \t"))
		return;
	g_hash_table_replace(words, g_strdup(w), GINT_TO_POINTER(GPOINTER_TO_INT(g_hash_table_lookup(words, w)) | bits));
}

/* Does an end (or a beginning) of w fit "[^aeiou]y"? */
static gboolean fits(const char *w, const char *cond, gboolean prefix)
{
	if (!strcmp(cond, "."))
		return TRUE;
	glong need = 0;
	for (const char *c = cond; *c; need++) {
		if (*c == '[')
			c = strchr(c, ']') ? strchr(c, ']') : c + strlen(c) - 1;
		c = g_utf8_next_char(c);
	}
	glong len = g_utf8_strlen(w, -1);
	if (need > len)
		return FALSE;
	const char *p = prefix ? w : g_utf8_offset_to_pointer(w, len - need);
	for (const char *c = cond; *c; p = g_utf8_next_char(p)) {
		gunichar ch = g_utf8_get_char(p);
		if (*c != '[') {
			if (*c != '.' && g_utf8_get_char(c) != ch)
				return FALSE;
			c = g_utf8_next_char(c);
			continue;
		}
		gboolean not = *++c == '^', in = FALSE;
		if (not)
			c++;
		for (; *c && *c != ']'; c = g_utf8_next_char(c))
			in |= g_utf8_get_char(c) == ch;
		if (*c)
			c++;
		if (in == not)
			return FALSE;
	}
	return TRUE;
}

static char *apply(const char *w, const Rule *r)
{
	gsize n = strlen(w), s = strlen(r->strip);
	if (s > n || !fits(w, r->cond, r->prefix))
		return NULL;
	if (r->prefix)
		return strncmp(w, r->strip, s) ? NULL : g_strconcat(r->add, w + s, NULL);
	if (strcmp(w + n - s, r->strip))
		return NULL;
	g_autofree char *stem = g_strndup(w, n - s);
	return g_strconcat(stem, r->add, NULL);
}

static char *read_file(const char *base, const char *ext)
{
	g_autofree char *p = g_strconcat(base, ext, NULL);
	char *t = NULL;
	GError *e = NULL;
	if (!g_file_get_contents(p, &t, NULL, &e))
		g_error("%s", e->message);
	if (!g_utf8_validate(t, -1, NULL))
		g_error("%s isn't UTF-8", p);
	return t;
}

/* The words of a line, without empty ones. */
static GPtrArray *fields(const char *line)
{
	GPtrArray *a = g_ptr_array_new_with_free_func(g_free);
	g_auto(GStrv) v = g_strsplit_set(line, " \t\r", -1);
	for (int i = 0; v[i]; i++)
		if (*v[i])
			g_ptr_array_add(a, g_strdup(v[i]));
	return a;
}

static void rule_free(gpointer p)
{
	Rule *r = p;
	g_free(r->strip);
	g_free(r->add);
	g_free(r->cond);
	g_free(r);
}

static void read_rules(const char *base)
{
	g_autofree char *t = read_file(base, ".aff");
	g_auto(GStrv) lines = g_strsplit(g_str_has_prefix(t, "\xef\xbb\xbf") ? t + 3 : t, "\n", -1);
	nosuggest = onlypart = forbidden = 0;
	rules = g_hash_table_new_full(NULL, NULL, NULL, (GDestroyNotify)g_ptr_array_unref);
	g_autoptr(GHashTable) crosses = g_hash_table_new(NULL, NULL);
	for (int i = 0; lines[i]; i++) {
		g_autoptr(GPtrArray) f = fields(lines[i]);
		char **v = (char **)f->pdata;
		if (f->len >= 2 && !strcmp(v[0], "NOSUGGEST"))
			nosuggest = g_utf8_get_char(v[1]);
		else if (f->len >= 2 && !strcmp(v[0], "ONLYINCOMPOUND"))
			onlypart = g_utf8_get_char(v[1]);
		else if (f->len >= 2 && !strcmp(v[0], "FORBIDDENWORD"))
			forbidden = g_utf8_get_char(v[1]);
		else if (f->len >= 2 && !strcmp(v[0], "FLAG") && strcmp(v[1], "UTF-8"))
			g_error("%s.aff: flags of a kind this doesn't know (%s)", base, v[1]);
		if (f->len < 4 || (strcmp(v[0], "SFX") && strcmp(v[0], "PFX")))
			continue;
		gpointer flag = GUINT_TO_POINTER(g_utf8_get_char(v[1]));
		if (!g_hash_table_contains(rules, flag)) {                      /* its first line: "SFX S Y 4" */
			g_hash_table_insert(rules, flag, g_ptr_array_new_with_free_func(rule_free));
			g_hash_table_insert(crosses, flag, GINT_TO_POINTER(*v[2] == 'Y'));
			continue;
		}
		if (strchr(v[3], '/'))
			g_error("%s.aff: a rule on a rule, which this doesn't know (%s)", base, lines[i]);
		Rule *r = g_new0(Rule, 1);
		r->prefix = *v[0] == 'P';
		r->cross = GPOINTER_TO_INT(g_hash_table_lookup(crosses, flag));
		r->strip = g_strdup(strcmp(v[2], "0") ? v[2] : "");
		r->add = g_strdup(strcmp(v[3], "0") ? v[3] : "");
		r->cond = g_strdup(f->len > 4 ? v[4] : ".");
		g_ptr_array_add(g_hash_table_lookup(rules, flag), r);
	}
}

static void read_words(const char *base, int bit)
{
	read_rules(base);
	g_autofree char *t = read_file(base, ".dic");
	g_auto(GStrv) lines = g_strsplit(t, "\n", -1);
	for (int i = 1; lines[i]; i++) {                                        /* (the first: how many) */
		char *l = lines[i];
		l[strcspn(l, "\t\r")] = 0;
		if (!*l || *l == '/' || *l == '#')
			continue;
		char *flags = strchr(l, '/');
		if (flags)
			*flags++ = 0;
		else
			flags = l + strlen(l);
		flags[strcspn(flags, " ")] = 0;
		g_strchomp(l);
		if ((onlypart && g_utf8_strchr(flags, -1, onlypart)) || (forbidden && g_utf8_strchr(flags, -1, forbidden)))
			continue;
		int bits = bit | (nosuggest && g_utf8_strchr(flags, -1, nosuggest) ? NOT_OFFERED : 0);
		/* the word, its endings, and beginnings on each that may have both */
		g_autoptr(GPtrArray) both = g_ptr_array_new_with_free_func(g_free);
		g_ptr_array_add(both, g_strdup(l));
		add(l, bits);
		for (int pre = 0; pre < 2; pre++)
			for (const char *f = flags; *f; f = g_utf8_next_char(f)) {
				GPtrArray *rs = g_hash_table_lookup(rules, GUINT_TO_POINTER(g_utf8_get_char(f)));
				guint n = both->len;
				for (guint j = 0; rs && j < rs->len; j++) {
					Rule *r = rs->pdata[j];
					if (r->prefix != pre)
						continue;
					for (guint k = 0; k < (pre && r->cross ? n : 1); k++) {
						char *x = apply(both->pdata[k], r);
						if (!x)
							continue;
						add(x, bits);
						if (!pre && r->cross)
							g_ptr_array_add(both, x);
						else
							g_free(x);
					}
				}
			}
	}
	g_hash_table_unref(rules);
}

/* Words of New Zealand: one a line, "#" for a remark. One with macrons is right without them too. */
static void read_nz(const char *path)
{
	g_autofree char *t = read_file(path, "");
	g_auto(GStrv) lines = g_strsplit(t, "\n", -1);
	for (int i = 0; lines[i]; i++) {
		g_strstrip(lines[i]);
		if (!*lines[i] || *lines[i] == '#')
			continue;
		g_autofree char *w = g_utf8_normalize(lines[i], -1, G_NORMALIZE_NFC), *d = g_utf8_normalize(w, -1, G_NORMALIZE_NFD);
		g_auto(GStrv) parts = g_strsplit(d, "\xcc\x84", -1);
		g_autofree char *plain = g_strjoinv("", parts);
		add(w, NZ);
		add(plain, NZ);
	}
}

static void put4(GByteArray *a, guint32 n)
{
	guint8 b[4] = {n >> 24, n >> 16, n >> 8, n};
	g_byte_array_append(a, b, 4);
}

static int by_bytes(gconstpointer a, gconstpointer b)
{
	return strcmp(*(char *const *)a, *(char *const *)b);
}

int main(int argc, char **argv)
{
	if (argc < 4 || argc > 8) {
		fprintf(stderr, "mkwords OUT nz.txt DICTIONARY... (five at most)\n");
		return 2;
	}
	words = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	for (int i = 3; i < argc; i++)
		read_words(argv[i], 1 << (i - 3));
	read_nz(argv[2]);
	guint n = 0;
	g_autofree gpointer *all = g_hash_table_get_keys_as_array(words, &n);
	qsort(all, n, sizeof *all, by_bytes);
	guint blocks = (n + 15) / 16;
	g_autoptr(GByteArray) index = g_byte_array_new(), body = g_byte_array_new();
	g_byte_array_append(index, (const guint8 *)"G4WORDS1", 8);
	put4(index, blocks);
	const char *last = "";
	for (guint i = 0; i < n; i++) {
		const char *w = all[i];
		gsize same = 0, len = strlen(w);
		if (i % 16 == 0)
			put4(index, 12 + 4 * (blocks + 1) + body->len);
		else
			while (w[same] && w[same] == last[same])
				same++;
		guint8 h[2] = {same, len - same}, bits = GPOINTER_TO_INT(g_hash_table_lookup(words, w));
		g_byte_array_append(body, h, 2);
		g_byte_array_append(body, (const guint8 *)w + same, len - same);
		g_byte_array_append(body, &bits, 1);
		last = w;
	}
	put4(index, 12 + 4 * (blocks + 1) + body->len);
	g_byte_array_append(index, body->data, body->len);
	GError *e = NULL;
	if (!g_file_set_contents(argv[1], (const char *)index->data, index->len, &e))
		g_error("%s", e->message);
	printf("%u words, %u bytes\n", n, index->len);
	return n > 150000 ? 0 : 1;                      /* (fewer: the dictionaries aren't what they were) */
}
