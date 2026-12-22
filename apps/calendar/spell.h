/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Spell checking for a GtkTextView: a word that isn't known gets a red line under it once it's finished, and the menu
 * offers what it might have been. Nothing is ever changed without being asked.
 *
 *   spell_attach(view)          check what's typed and pasted into it from now on (not what's in it already)
 *   spell_check_all(view)       what's in it already too, a little at a time
 *   spell_next(view)            go to the next word with a line under it. FALSE: there's none
 *   spell_quiet(view, TRUE)     what's put in now isn't typed or pasted, but opened: left alone, until FALSE
 *   spell_available(), spell_on(), spell_set_on(on)     is there a word list for this language; the person's choice
 *
 * The view may be given another buffer: what's in that is left alone too. Command-; is spell_next, and the menu can turn
 * it all off and on.
 *
 * It costs nothing until a word is finished: then that one word is looked up, in a file that's mapped, not loaded
 * (/usr/share/g4linux/words, made by mkwords.c, which says how it's laid out). Words somebody has taught it are in
 * ~/.config/g4linux/words, one a line, for every program.
 * Shared by the apps that have such a view (a copy in each, like g4menu.h; this one, in apps/words, is the first). */
#ifndef SPELL_H
#define SPELL_H
#include <gtk/gtk.h>
#include <locale.h>
#include <string.h>
#include "g4tr.h"

/* ---- The list ---- */

enum { SPELL_GB = 1, SPELL_AU = 2, SPELL_US = 4, SPELL_CA = 8, SPELL_ZA = 16, SPELL_NZ = 32, SPELL_NOT_OFFERED = 128 };

static struct {
	GMappedFile *map;
	const guint8 *p;
	gsize n;
	guint32 blocks;
	int state;                      /* 0 not tried, 1 there, -1 none (or not a language we have) */
	guint8 langs;
	GHashTable *own, *ignored;      /* taught, for good; and passed over until the program ends */
} spell_list;

static guint32 spell_num(gsize at)
{
	const guint8 *b = spell_list.p + at;
	return (guint32)b[0] << 24 | (guint32)b[1] << 16 | (guint32)b[2] << 8 | b[3];
}

static char *spell_own_path(void)
{
	return g_build_filename(g_get_user_config_dir(), "g4linux", "words", NULL);
}

/* Which words are right where somebody lives. New Zealand has Britain's and Australia's, and its own. */
static guint8 spell_langs(void)
{
	const char *l = g_getenv("G4_SPELL_LANG");
	if (!l) {
		/* (what was chosen, not setlocale's word for it: for a language with no locale installed that's "C") */
		l = g_get_language_names()[0];
		const char *here = setlocale(LC_MESSAGES, NULL);
		if (!strcmp(l, "en") && here && g_str_has_prefix(here, "en_"))
			l = here;
	}
	if (!l || !strcmp(l, "C") || !strcmp(l, "POSIX") || g_str_has_prefix(l, "C."))
		return SPELL_US;
	if (strncmp(l, "en", 2))
		return 0;
	static const struct { const char *place; guint8 langs; } where[] = {
		{"en_NZ", SPELL_NZ | SPELL_GB | SPELL_AU}, {"en_AU", SPELL_AU}, {"en_US", SPELL_US}, {"en_CA", SPELL_CA},
		{"en_ZA", SPELL_ZA}, {"en_PH", SPELL_US},
	};
	for (guint i = 0; i < G_N_ELEMENTS(where); i++)
		if (g_str_has_prefix(l, where[i].place))
			return where[i].langs;
	return SPELL_GB;
}

static gboolean spell_available(void)
{
	if (spell_list.state)
		return spell_list.state > 0;
	spell_list.state = -1;
	spell_list.langs = spell_langs();
	if (!spell_list.langs)
		return FALSE;
	const char *f = g_getenv("G4_WORDS");
	spell_list.map = g_mapped_file_new(f ? f : "/usr/share/g4linux/words", FALSE, NULL);
	if (!spell_list.map)
		return FALSE;
	spell_list.p = (const guint8 *)g_mapped_file_get_contents(spell_list.map);
	spell_list.n = g_mapped_file_get_length(spell_list.map);
	if (spell_list.n < 20 || memcmp(spell_list.p, "G4WORDS1", 8))
		return FALSE;
	spell_list.blocks = spell_num(8);
	if (!spell_list.blocks || spell_list.blocks > (spell_list.n - 16) / 4 || spell_num(12 + 4 * (gsize)spell_list.blocks) != spell_list.n)
		return FALSE;
	spell_list.own = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	spell_list.ignored = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	g_autofree char *path = spell_own_path(), *t = NULL;
	if (g_file_get_contents(path, &t, NULL, NULL) && g_utf8_validate(t, -1, NULL)) {
		g_auto(GStrv) v = g_strsplit(t, "\n", -1);
		for (int i = 0; v[i]; i++)
			if (*g_strstrip(v[i]))
				g_hash_table_add(spell_list.own, g_strdup(v[i]));
	}
	spell_list.state = 1;
	return TRUE;
}

/* The languages that have this very word, or 0. */
static guint8 spell_find(const char *w)
{
	gsize len = strlen(w);
	if (!len || len > 60)
		return 0;
	guint32 lo = 0, hi = spell_list.blocks;         /* the last block whose first word isn't after w */
	while (hi - lo > 1) {
		guint32 mid = lo + (hi - lo) / 2;
		gsize at = spell_num(12 + 4 * (gsize)mid);
		if (at + 2 > spell_list.n || at + 2 + spell_list.p[at + 1] > spell_list.n)
			return 0;
		guint n = spell_list.p[at + 1];
		int c = memcmp(spell_list.p + at + 2, w, MIN(n, len));
		if (c > 0 || (!c && n > len))
			hi = mid;
		else
			lo = mid;
	}
	gsize at = spell_num(12 + 4 * (gsize)lo), end = spell_num(16 + 4 * (gsize)lo);
	guint8 cur[256];
	gsize n = 0;
	while (at + 2 <= end && end <= spell_list.n) {
		guint same = spell_list.p[at], more = spell_list.p[at + 1];
		if (same > n || same + more > sizeof cur || at + 3 + more > end)
			return 0;
		memcpy(cur + same, spell_list.p + at + 2, more);
		n = same + more;
		if (n == len && !memcmp(cur, w, n))
			return spell_list.p[at + 2 + more];
		at += 3 + more;
	}
	return 0;
}

/* w as it's in the list: with a plain apostrophe, and letters and their marks in one. */
static char *spell_plain(const char *w)
{
	g_autofree char *one = g_utf8_normalize(w, -1, G_NORMALIZE_NFC);
	if (!one)
		return g_strdup(w);
	g_auto(GStrv) v = g_strsplit(one, "\xe2\x80\x99", -1);
	return g_strjoinv("'", v);
}

static char *spell_title(const char *w)
{
	char first[8] = "";
	g_unichar_to_utf8(g_unichar_toupper(g_utf8_get_char(w)), first);
	return g_strconcat(first, g_utf8_next_char(w), NULL);
}

enum { SPELL_SMALL, SPELL_CAPITAL, SPELL_ALL_CAPITALS, SPELL_MIXED };
static int spell_case(const char *w)
{
	gboolean small = FALSE, big = FALSE, first = g_unichar_isupper(g_utf8_get_char(w));
	for (const char *c = g_utf8_next_char(w); *c; c = g_utf8_next_char(c)) {
		small |= g_unichar_islower(g_utf8_get_char(c));
		big |= g_unichar_isupper(g_utf8_get_char(c));
	}
	return first && big && !small ? SPELL_ALL_CAPITALS : big ? SPELL_MIXED : first ? SPELL_CAPITAL : SPELL_SMALL;
}

static gboolean spell_has(const char *w)
{
	return (spell_find(w) & spell_list.langs) || g_hash_table_contains(spell_list.own, w) || g_hash_table_contains(spell_list.ignored, w);
}

/* Is it a word? (What isn't one at all, "3pm" or "g4linux.com", isn't a mistake either.) */
static gboolean spell_right(const char *word)
{
	if (!spell_available())
		return TRUE;
	g_autofree char *w = spell_plain(word);
	if (g_utf8_strlen(w, -1) < 2 || strlen(w) > 60)
		return TRUE;
	for (const char *c = w; *c; c = g_utf8_next_char(c)) {
		gunichar u = g_utf8_get_char(c);
		if (*c == '\'' || *c == '-')
			continue;
		if (!g_unichar_isalpha(u) || (u > 0x24f && (u < 0x1e00 || u > 0x1eff)))         /* a number in it, or another alphabet */
			return TRUE;
	}
	if (spell_has(w))
		return TRUE;
	int k = spell_case(w);
	if (k == SPELL_ALL_CAPITALS)
		return TRUE;            /* (NZQA, or somebody shouting) */
	if (k == SPELL_CAPITAL) {
		g_autofree char *low = g_utf8_strdown(w, -1);
		if (spell_has(low))
			return TRUE;
	}
	gsize n = strlen(w);
	/* Kiwi's, the kids' */
	if (n > 2 && (g_str_has_suffix(w, "'s") || g_str_has_suffix(w, "s'"))) {
		g_autofree char *stem = g_strndup(w, n - (w[n - 1] == 's' ? 2 : 1));
		return spell_right(stem);
	}
	/* half-finished: each part */
	if (strchr(w, '-')) {
		g_auto(GStrv) v = g_strsplit(w, "-", -1);
		for (int i = 0; v[i]; i++)
			if (*v[i] && !spell_right(v[i]))
				return FALSE;
		return TRUE;
	}
	return FALSE;
}

/* ---- What it might have been ---- */

typedef struct {
	char *word;
	int far;
} SpellGuess;

static void spell_guess_free(gpointer p)
{
	g_free(((SpellGuess *)p)->word);
	g_free(p);
}

static int spell_nearer(gconstpointer a, gconstpointer b)
{
	return (*(SpellGuess *const *)a)->far - (*(SpellGuess *const *)b)->far;
}

/* How far x is from what was typed: letters missing, extra, wrong or swapped (8 each); less for the usual slips. */
static int spell_far(const gunichar *a, int n, const gunichar *b, int m)
{
	int d[34][34];
	if (n > 32 || m > 32)
		return 99;
	for (int i = 0; i <= n; i++)
		for (int j = 0; j <= m; j++) {
			if (!i || !j) {
				d[i][j] = 8 * (i + j);
				continue;
			}
			gunichar x = a[i - 1], y = b[j - 1];
			gboolean vowels = x < 128 && y < 128 && strchr("aeiouy", (int)x) && strchr("aeiouy", (int)y);
			int best = d[i - 1][j - 1] + (x == y ? 0 : vowels ? 6 : 8);
			/* a letter doubled, or not: "occured", "untill" */
			gboolean twice = i > 1 && a[i - 2] == x, once = j > 1 && b[j - 2] == y;
			best = MIN(best, d[i - 1][j] + (twice ? 4 : 8));
			best = MIN(best, d[i][j - 1] + (y == '\'' ? 2 : once ? 4 : 8));        /* ("dont") */
			if (i > 1 && j > 1 && a[i - 2] == y && x == b[j - 2])
				best = MIN(best, d[i - 2][j - 2] + 5);
			d[i][j] = best;
		}
	return d[n][m] + (n && m && a[0] != b[0] ? 4 : 0);      /* (few people get the first letter wrong) */
}

/* Up to five words near this one, the likeliest first (char*). It looks at the whole list once, which takes a moment:
 * for the menu, not while typing. */
static GPtrArray *spell_guesses(const char *word)
{
	GPtrArray *out = g_ptr_array_new_with_free_func(g_free);
	if (!spell_available())
		return out;
	g_autofree char *w = spell_plain(word), *low = g_utf8_strdown(w, -1);
	glong n = 0;
	g_autofree gunichar *want = g_utf8_to_ucs4_fast(low, -1, &n);
	if (n > 32)
		return out;
	guint32 letters = 0;
	for (glong i = 0; i < n; i++)
		letters |= want[i] < 128 && g_ascii_isalpha((char)want[i]) ? 1u << (want[i] - 'a') : 0;
	int most = n < 4 ? 9 : n < 8 ? 16 : 20, k = spell_case(w);
	g_autoptr(GPtrArray) near = g_ptr_array_new_with_free_func(spell_guess_free);
	guint8 cur[256];
	guint32 upto[256];              /* the letters in the first i bytes of cur */
	upto[0] = 0;
	gsize at = spell_num(12), have = 0;
	while (at + 3 <= spell_list.n) {
		guint same = spell_list.p[at], more = spell_list.p[at + 1];
		if (same > have || same + more >= sizeof cur || at + 3 + more > spell_list.n)
			break;
		memcpy(cur + same, spell_list.p + at + 2, more);
		have = same + more;
		for (gsize i = same; i < have; i++) {
			guint8 c = cur[i] | 0x20;
			upto[i + 1] = upto[i] | (c >= 'a' && c <= 'z' ? 1u << (c - 'a') : 0);
		}
		guint8 langs = spell_list.p[at + 2 + more];
		at += 3 + more;
		if (!(langs & spell_list.langs) || (langs & SPELL_NOT_OFFERED) || (glong)have < n - 2 || (glong)have > n + 6)
			continue;
		/* (three letters that only one of them has: too far, without working it out) */
		if (__builtin_popcount(upto[have] & ~letters) > 2 || __builtin_popcount(letters & ~upto[have]) > 2)
			continue;
		cur[have] = 0;
		gunichar b[256];
		int m = 0;
		for (const char *c = (const char *)cur; *c; c = g_utf8_next_char(c))
			b[m++] = g_unichar_tolower(g_utf8_get_char(c));
		if (m > n + 2 || m < n - 2)
			continue;
		int far = spell_far(want, (int)n, b, m);
		if (far > most)
			continue;
		SpellGuess *g = g_new(SpellGuess, 1);
		g->word = g_strdup((const char *)cur);
		/* (a name is less likely than a word, unless it was typed as one) */
		g->far = far * 4 + (k == SPELL_SMALL && spell_case(g->word) != SPELL_SMALL ? far ? 8 : 0 : 0) + (m == n ? 0 : 1);
		g_ptr_array_add(near, g);
	}
	g_ptr_array_sort(near, spell_nearer);
	g_autoptr(GHashTable) seen = g_hash_table_new(g_str_hash, g_str_equal);
	/* two words run together: "alot" */
	for (const char *c = g_utf8_next_char(low); *c && n > 3; c = g_utf8_next_char(c)) {
		g_autofree char *a = g_strndup(low, c - low);
		if ((c - low > 1 || *a == 'a' || *a == 'i') && strlen(c) > 1 && spell_find(a) & spell_list.langs && spell_find(c) & spell_list.langs &&
		    (!near->len || ((SpellGuess *)near->pdata[0])->far > 15)) {
			SpellGuess *g = g_new(SpellGuess, 1);
			g->word = g_strconcat(a, " ", c, NULL);
			g->far = c - low > 1 && strlen(c) > 1 ? 24 : 15;        /* ("a lot" first; "inthe" among the others) */
			g_ptr_array_add(near, g);
		}
	}
	g_ptr_array_sort(near, spell_nearer);
	for (guint i = 0; i < near->len && out->len < 5; i++) {
		const char *x = ((SpellGuess *)near->pdata[i])->word;
		char *as = k == SPELL_CAPITAL ? spell_title(x) : k == SPELL_ALL_CAPITALS ? g_utf8_strup(x, -1) : g_strdup(x);
		if (g_hash_table_contains(seen, as)) {
			g_free(as);
			continue;
		}
		g_ptr_array_add(out, as);
		g_hash_table_add(seen, as);
	}
	return out;
}

static void spell_learn(const char *word)
{
	if (!spell_available())
		return;
	g_autofree char *w = spell_plain(word), *path = spell_own_path(), *dir = g_path_get_dirname(path), *t = NULL;
	if (!g_hash_table_add(spell_list.own, g_strdup(w)))
		return;
	g_mkdir_with_parents(dir, 0700);
	gsize n = 0;                    /* (another program may have added some since) */
	g_autoptr(GError) e = NULL;
	if (!g_file_get_contents(path, &t, &n, &e) && !g_error_matches(e, G_FILE_ERROR, G_FILE_ERROR_NOENT))
		return;                 /* (they're there but can't be read: they aren't written over) */
	g_autofree char *now = g_strconcat(t ? t : "", n && t[n - 1] != '\n' ? "\n" : "", w, "\n", NULL);
	g_file_set_contents(path, now, -1, NULL);
}

/* ---- In a text view ---- */

typedef struct {
	GtkTextView *view;
	GtkTextBuffer *buf;
	GtkTextTag *tag;
	gulong sig[3];
	GtkTextMark *at;                /* where somebody was typing */
	GtkTextMark *from, *to;         /* what's still to be looked at, when there's time */
	guint idle;
	gboolean quiet;
	gboolean typed;                 /* a word is being typed at "at" */
} Spell;

static char *spell_ini(void)
{
	return g_build_filename(g_get_user_config_dir(), "g4linux", "spelling.ini", NULL);
}

static int spell_choice = -1;
static gboolean spell_on(void)
{
	if (spell_choice < 0) {
		g_autofree char *p = spell_ini();
		g_autoptr(GKeyFile) k = g_key_file_new();
		spell_choice = !g_key_file_load_from_file(k, p, G_KEY_FILE_NONE, NULL) || !g_key_file_has_key(k, "Spelling", "while-typing", NULL) ||
			       g_key_file_get_boolean(k, "Spelling", "while-typing", NULL);
	}
	return spell_choice && spell_available();
}

static gboolean spell_inside(gunichar c)
{
	return g_unichar_isalnum(c) || c == '\'' || c == 0x2019 || g_unichar_ismark(c);
}

/* The word round a place (also just after it). FALSE: none. */
static gboolean spell_word_at(const GtkTextIter *it, GtkTextIter *a, GtkTextIter *b)
{
	*a = *b = *it;
	GtkTextIter p = *a;
	while (gtk_text_iter_backward_char(&p) && spell_inside(gtk_text_iter_get_char(&p)))
		*a = p;
	while (!gtk_text_iter_is_end(b) && spell_inside(gtk_text_iter_get_char(b)))
		gtk_text_iter_forward_char(b);
	/* 'quoted' */
	while (!gtk_text_iter_equal(a, b) && !g_unichar_isalnum(gtk_text_iter_get_char(a)))
		gtk_text_iter_forward_char(a);
	for (p = *b; gtk_text_iter_compare(&p, a) > 0 && gtk_text_iter_backward_char(&p) && gtk_text_iter_get_char(&p) == '\'';)
		*b = p;
	return !gtk_text_iter_equal(a, b);
}

/* Part of an address, a file's name or a tag: not for checking. */
static gboolean spell_in_address(const GtkTextIter *a, const GtkTextIter *b)
{
	GtkTextIter p = *a, q = *b;
	for (int i = 0; i < 200 && gtk_text_iter_backward_char(&p); i++) {
		gunichar c = gtk_text_iter_get_char(&p);
		if (g_unichar_isspace(c))
			break;
		if (c == '@' || c == '/' || c == '\\' || c == '#' || c == '_' || c == '~' || (c == '.' && !i))
			return TRUE;
	}
	for (int i = 0; i < 200 && !gtk_text_iter_is_end(&q); i++) {
		gunichar c = gtk_text_iter_get_char(&q);
		if (g_unichar_isspace(c))
			break;
		if (c == '@' || c == '_' || c == '\\')
			return TRUE;
		gtk_text_iter_forward_char(&q);
		gunichar next = gtk_text_iter_is_end(&q) ? ' ' : gtk_text_iter_get_char(&q);
		if ((c == '.' && g_unichar_isalnum(next)) || (c == ':' && next == '/'))
			return TRUE;
	}
	return FALSE;
}

static void spell_look(Spell *s, GtkTextIter *a, GtkTextIter *b)
{
	g_autofree char *w = gtk_text_iter_get_slice(a, b);
	gboolean bad = strlen(w) < 200 && !spell_right(w) && !spell_in_address(a, b);
	gboolean was = gtk_text_iter_starts_tag(a, s->tag);
	if (was || gtk_text_iter_has_tag(a, s->tag) || gtk_text_iter_ends_tag(b, s->tag))
		gtk_text_buffer_remove_tag(s->buf, s->tag, a, b);
	if (bad)
		gtk_text_buffer_apply_tag(s->buf, s->tag, a, b);
}

/* A few words at a time, when there's nothing else to do. */
static gboolean spell_idle(gpointer data)
{
	Spell *s = data;
	GtkTextIter it, end, a, b, cur;
	gtk_text_buffer_get_iter_at_mark(s->buf, &it, s->from);
	gtk_text_buffer_get_iter_at_mark(s->buf, &end, s->to);
	gtk_text_buffer_get_iter_at_mark(s->buf, &cur, gtk_text_buffer_get_insert(s->buf));
	gint64 enough = g_get_monotonic_time() + 5000;
	for (int i = 0; gtk_text_iter_compare(&it, &end) < 0 && (i % 8 || !i || g_get_monotonic_time() < enough); i++) {
		while (gtk_text_iter_compare(&it, &end) < 0 && !spell_inside(gtk_text_iter_get_char(&it)))
			gtk_text_iter_forward_char(&it);
		if (gtk_text_iter_compare(&it, &end) >= 0)
			break;
		if (spell_word_at(&it, &a, &b)) {
			/* (the one somebody's in the middle of waits until they leave it) */
			if (s->typed && gtk_text_iter_compare(&cur, &a) >= 0 && gtk_text_iter_compare(&cur, &b) <= 0)
				;
			else
				spell_look(s, &a, &b);
			if (gtk_text_iter_compare(&b, &it) > 0)
				it = b;
		}
		while (gtk_text_iter_compare(&it, &end) < 0 && spell_inside(gtk_text_iter_get_char(&it)))
			gtk_text_iter_forward_char(&it);
	}
	gtk_text_buffer_move_mark(s->buf, s->from, &it);
	if (gtk_text_iter_compare(&it, &end) < 0)
		return G_SOURCE_CONTINUE;
	s->idle = 0;
	return G_SOURCE_REMOVE;
}

static void spell_later(Spell *s, const GtkTextIter *a, const GtkTextIter *b)
{
	GtkTextIter x = *a, y = *b, f, t;
	if (s->idle) {                  /* (some are waiting already: those too) */
		gtk_text_buffer_get_iter_at_mark(s->buf, &f, s->from);
		gtk_text_buffer_get_iter_at_mark(s->buf, &t, s->to);
		if (gtk_text_iter_compare(&f, &x) < 0)
			x = f;
		if (gtk_text_iter_compare(&t, &y) > 0)
			y = t;
	}
	gtk_text_buffer_move_mark(s->buf, s->from, &x);
	gtk_text_buffer_move_mark(s->buf, s->to, &y);
	if (!s->idle)
		s->idle = g_idle_add_full(G_PRIORITY_LOW, spell_idle, s, NULL);
}

/* The word that was being typed is finished: somebody has gone on from it. */
static void spell_finished(Spell *s)
{
	GtkTextIter it, a, b;
	s->typed = FALSE;
	gtk_text_buffer_get_iter_at_mark(s->buf, &it, s->at);
	if (spell_word_at(&it, &a, &b))
		spell_look(s, &a, &b);
}

static void spell_inserted(GtkTextBuffer *buf, GtkTextIter *at, const char *text, int len, gpointer data)
{
	Spell *s = data;
	if (s->quiet || len <= 0 || !spell_on())
		return;
	gboolean one = len <= 6 && g_utf8_strlen(text, len) == 1;
	if (!one) {                     /* pasted, dropped, undone */
		GtkTextIter from = *at;
		gtk_text_iter_backward_chars(&from, (int)g_utf8_strlen(text, len));
		spell_later(s, &from, at);
		return;
	}
	if (spell_inside(g_utf8_get_char(text))) {
		if (s->typed) {
			GtkTextIter was;
			gtk_text_buffer_get_iter_at_mark(buf, &was, s->at);
			if (gtk_text_iter_get_offset(&was) != gtk_text_iter_get_offset(at) - 1 && !gtk_text_iter_equal(&was, at))
				spell_finished(s);
		}
		/* in a word that had a line under it: not until it's finished again */
		GtkTextIter a, b;
		if (gtk_text_iter_has_tag(at, s->tag) || gtk_text_iter_ends_tag(at, s->tag) || !s->typed)
			if (spell_word_at(at, &a, &b))
				gtk_text_buffer_remove_tag(buf, s->tag, &a, &b);
		gtk_text_buffer_move_mark(buf, s->at, at);
		s->typed = TRUE;
		return;
	}
	/* a space, a full stop: the word before it's finished (and one it cut in two) */
	GtkTextIter p = *at, a, b;
	s->typed = FALSE;
	gtk_text_iter_backward_char(&p);
	if (spell_word_at(&p, &a, &b))
		spell_look(s, &a, &b);
	if (!gtk_text_iter_is_end(at) && spell_inside(gtk_text_iter_get_char(at)) && spell_word_at(at, &a, &b))
		spell_look(s, &a, &b);
}

static void spell_deleted(GtkTextBuffer *buf, GtkTextIter *from, GtkTextIter *to, gpointer data)
{
	(void)to;
	Spell *s = data;
	GtkTextIter a, b;
	if (s->quiet || !spell_on() || !spell_word_at(from, &a, &b))
		return;
	gtk_text_buffer_remove_tag(buf, s->tag, &a, &b);
	gtk_text_buffer_move_mark(buf, s->at, from);
	s->typed = TRUE;
}

static void spell_moved(GObject *o, GParamSpec *ps, gpointer data)
{
	(void)o; (void)ps;
	Spell *s = data;
	if (!s->typed)
		return;
	GtkTextIter cur, at, a, b;
	gtk_text_buffer_get_iter_at_mark(s->buf, &cur, gtk_text_buffer_get_insert(s->buf));
	gtk_text_buffer_get_iter_at_mark(s->buf, &at, s->at);
	if (!spell_word_at(&at, &a, &b))
		s->typed = FALSE;
	else if (gtk_text_iter_compare(&cur, &a) < 0 || gtk_text_iter_compare(&cur, &b) > 0)
		spell_finished(s);
}

static gboolean spell_left(GtkWidget *w, GdkEvent *e, gpointer data)
{
	(void)w; (void)e;
	if (((Spell *)data)->typed && spell_on())
		spell_finished(data);
	return FALSE;
}

static Spell *spell_of(GtkTextView *view)
{
	return g_object_get_data(G_OBJECT(view), "g4-spell");
}

static G_GNUC_UNUSED void spell_check_all(GtkTextView *view)
{
	Spell *s = spell_of(view);
	GtkTextIter a, b;
	if (!s || !spell_on())
		return;
	gtk_text_buffer_get_bounds(s->buf, &a, &b);
	spell_later(s, &a, &b);
}

static void spell_clear(GtkTextView *view)
{
	Spell *s = spell_of(view);
	GtkTextIter a, b;
	if (!s)
		return;
	if (s->idle)
		g_source_remove(s->idle);
	s->idle = 0;
	s->typed = FALSE;
	gtk_text_buffer_get_bounds(s->buf, &a, &b);
	gtk_text_buffer_remove_tag(s->buf, s->tag, &a, &b);
}

static GList *spell_views;              /* every view that has it */

static G_GNUC_UNUSED void spell_set_on(gboolean on)
{
	g_autofree char *p = spell_ini(), *dir = g_path_get_dirname(p);
	g_autoptr(GKeyFile) k = g_key_file_new();
	g_key_file_load_from_file(k, p, G_KEY_FILE_KEEP_COMMENTS, NULL);
	g_key_file_set_boolean(k, "Spelling", "while-typing", on);
	g_mkdir_with_parents(dir, 0700);
	g_key_file_save_to_file(k, p, NULL);
	spell_choice = on;
	for (GList *l = spell_views; l; l = l->next) {
		if (on)
			spell_check_all(l->data);
		else
			spell_clear(l->data);
	}
}

/* From the cursor on, and round to the beginning: choose the next word with a line under it. */
static G_GNUC_UNUSED gboolean spell_next(GtkTextView *view)
{
	Spell *s = spell_of(view);
	if (!s || !spell_available())
		return FALSE;
	GtkTextIter a, b, end;
	gtk_text_buffer_get_bounds(s->buf, &a, &end);
	gtk_text_buffer_move_mark(s->buf, s->from, &a);         /* all of it, now */
	gtk_text_buffer_move_mark(s->buf, s->to, &end);
	s->typed = FALSE;
	guint was = s->idle;
	while (spell_idle(s))
		;
	if (was)
		g_source_remove(was);
	gtk_text_buffer_get_selection_bounds(s->buf, NULL, &a);
	for (int round = 0; round < 2; round++) {
		if (gtk_text_iter_starts_tag(&a, s->tag) || (gtk_text_iter_forward_to_tag_toggle(&a, s->tag) &&
		    (gtk_text_iter_starts_tag(&a, s->tag) || gtk_text_iter_forward_to_tag_toggle(&a, s->tag)))) {
			b = a;
			gtk_text_iter_forward_to_tag_toggle(&b, s->tag);
			gtk_text_buffer_select_range(s->buf, &a, &b);
			gtk_text_view_scroll_to_iter(view, &a, 0.1, FALSE, 0, 0);
			return TRUE;
		}
		gtk_text_buffer_get_start_iter(s->buf, &a);
	}
	return FALSE;
}

/* ---- The menu ---- */

static void spell_replace(GtkWidget *item, gpointer view)
{
	Spell *s = spell_of(view);
	GtkTextIter a, b;
	gtk_text_buffer_get_iter_at_mark(s->buf, &a, gtk_text_buffer_get_mark(s->buf, "g4-spell-menu"));
	if (!spell_word_at(&a, &a, &b))
		return;
	const char *w = g_object_get_data(G_OBJECT(item), "word");
	gtk_text_buffer_begin_user_action(s->buf);
	gtk_text_buffer_remove_tag(s->buf, s->tag, &a, &b);
	gtk_text_buffer_delete(s->buf, &a, &b);
	gtk_text_buffer_insert(s->buf, &a, w, -1);
	gtk_text_buffer_end_user_action(s->buf);
	s->typed = FALSE;
}

static void spell_accept(GtkWidget *item, gpointer view)
{
	(void)view;
	const char *w = g_object_get_data(G_OBJECT(item), "word");
	if (g_object_get_data(G_OBJECT(item), "learn")) {
		spell_learn(w);
	} else {
		g_hash_table_add(spell_list.ignored, spell_plain(w));
	}
	for (GList *l = spell_views; l; l = l->next)
		spell_check_all(l->data);
}

static GtkWidget *spell_item(GtkTextView *view, const char *label, const char *word, GCallback fn, gboolean bold)
{
	GtkWidget *i = gtk_menu_item_new_with_label(label);
	if (bold) {
		g_autoptr(PangoAttrList) l = pango_attr_list_new();
		pango_attr_list_insert(l, pango_attr_weight_new(PANGO_WEIGHT_SEMIBOLD));
		gtk_label_set_attributes(GTK_LABEL(gtk_bin_get_child(GTK_BIN(i))), l);
	}
	if (word)
		g_object_set_data_full(G_OBJECT(i), "word", g_strdup(word), g_free);
	if (fn)
		g_signal_connect(i, "activate", fn, view);
	else
		gtk_widget_set_sensitive(i, FALSE);
	gtk_widget_show(i);
	return i;
}

static gboolean spell_pressed(GtkWidget *w, GdkEventButton *e, gpointer data)
{
	Spell *s = data;
	if (e->type != GDK_BUTTON_PRESS || e->button != 3 || e->window != gtk_text_view_get_window(s->view, GTK_TEXT_WINDOW_TEXT))
		return FALSE;
	(void)w;
	int x, y;
	GtkTextIter it;
	gtk_text_view_window_to_buffer_coords(s->view, GTK_TEXT_WINDOW_TEXT, (int)e->x, (int)e->y, &x, &y);
	gtk_text_view_get_iter_at_location(s->view, &it, x, y);
	gtk_text_buffer_move_mark_by_name(s->buf, "g4-spell-menu", &it);
	g_object_set_data(G_OBJECT(s->view), "g4-spell-mouse", s);
	return FALSE;
}

static void spell_toggled(GtkCheckMenuItem *i, gpointer data)
{
	(void)data;
	spell_set_on(gtk_check_menu_item_get_active(i));
}

/* First in the view's own menu, for a word with a line under it. */
static void spell_menu(GtkTextView *view, GtkWidget *menu, gpointer data)
{
	Spell *s = data;
	if (!GTK_IS_MENU(menu) || !spell_available() || !gtk_text_view_get_editable(view))
		return;
	GtkWidget *line = gtk_separator_menu_item_new(), *on = gtk_check_menu_item_new_with_label(_("Check Spelling While Typing"));
	gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(on), spell_on());
	g_signal_connect(on, "toggled", G_CALLBACK(spell_toggled), NULL);
	gtk_widget_show(line);
	gtk_widget_show(on);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), line);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), on);
	if (!spell_on())
		return;
	GtkTextIter it, a, b;
	GtkTextMark *m = gtk_text_buffer_get_mark(s->buf, "g4-spell-menu");
	if (g_object_steal_data(G_OBJECT(view), "g4-spell-mouse")) {
		gtk_text_buffer_get_iter_at_mark(s->buf, &it, m);
	} else {                        /* (from the keyboard: at the cursor) */
		gtk_text_buffer_get_selection_bounds(s->buf, &it, NULL);
		gtk_text_buffer_move_mark(s->buf, m, &it);
	}
	if (s->typed)
		spell_finished(s);
	if (!spell_word_at(&it, &a, &b) || !gtk_text_iter_has_tag(&a, s->tag))
		return;
	g_autofree char *w = gtk_text_iter_get_slice(&a, &b);
	g_autoptr(GPtrArray) near = spell_guesses(w);
	int at = 0;
	for (guint i = 0; i < near->len; i++)
		gtk_menu_shell_insert(GTK_MENU_SHELL(menu), spell_item(view, near->pdata[i], near->pdata[i], G_CALLBACK(spell_replace), TRUE), at++);
	if (!near->len)
		gtk_menu_shell_insert(GTK_MENU_SHELL(menu), spell_item(view, _("No Guesses Found"), NULL, NULL, FALSE), at++);
	GtkWidget *sep = gtk_separator_menu_item_new();
	gtk_widget_show(sep);
	gtk_menu_shell_insert(GTK_MENU_SHELL(menu), sep, at++);
	gtk_menu_shell_insert(GTK_MENU_SHELL(menu), spell_item(view, _("Ignore Spelling"), w, G_CALLBACK(spell_accept), FALSE), at++);
	GtkWidget *learn = spell_item(view, _("Learn Spelling"), w, G_CALLBACK(spell_accept), FALSE);
	g_object_set_data(G_OBJECT(learn), "learn", learn);
	gtk_menu_shell_insert(GTK_MENU_SHELL(menu), learn, at++);
	sep = gtk_separator_menu_item_new();
	gtk_widget_show(sep);
	gtk_menu_shell_insert(GTK_MENU_SHELL(menu), sep, at++);
}

static G_GNUC_UNUSED void spell_quiet(GtkTextView *view, gboolean quiet)
{
	Spell *s = spell_of(view);
	if (s)
		s->quiet = quiet;
	if (s && quiet)
		spell_clear(view);
}

static gboolean spell_key(GtkWidget *w, GdkEventKey *e, gpointer data)
{
	(void)data;
	if (e->keyval != GDK_KEY_semicolon || (e->state & gtk_accelerator_get_default_mod_mask()) != gtk_widget_get_modifier_mask(w, GDK_MODIFIER_INTENT_PRIMARY_ACCELERATOR))
		return FALSE;
	if (!spell_next(GTK_TEXT_VIEW(w)))
		gtk_widget_error_bell(w);
	return TRUE;
}

static void spell_leave_buffer(Spell *s)
{
	if (s->idle)
		g_source_remove(s->idle);
	s->idle = 0;
	s->typed = FALSE;
	for (int i = 0; i < 3; i++)
		g_signal_handler_disconnect(s->buf, s->sig[i]);
	gtk_text_buffer_delete_mark(s->buf, s->at);
	gtk_text_buffer_delete_mark(s->buf, s->from);
	gtk_text_buffer_delete_mark(s->buf, s->to);
	gtk_text_buffer_delete_mark_by_name(s->buf, "g4-spell-menu");
	gtk_text_tag_table_remove(gtk_text_buffer_get_tag_table(s->buf), s->tag);
	g_clear_object(&s->buf);
}

static void spell_take_buffer(Spell *s)
{
	GtkTextIter it;
	s->buf = g_object_ref(gtk_text_view_get_buffer(s->view));
	gtk_text_buffer_get_start_iter(s->buf, &it);
	s->tag = gtk_text_buffer_create_tag(s->buf, NULL, "underline", PANGO_UNDERLINE_ERROR, NULL);
	s->at = gtk_text_buffer_create_mark(s->buf, NULL, &it, TRUE);
	s->from = gtk_text_buffer_create_mark(s->buf, NULL, &it, TRUE);
	s->to = gtk_text_buffer_create_mark(s->buf, NULL, &it, FALSE);
	gtk_text_buffer_create_mark(s->buf, "g4-spell-menu", &it, TRUE);
	s->sig[0] = g_signal_connect_after(s->buf, "insert-text", G_CALLBACK(spell_inserted), s);
	s->sig[1] = g_signal_connect_after(s->buf, "delete-range", G_CALLBACK(spell_deleted), s);
	s->sig[2] = g_signal_connect(s->buf, "notify::cursor-position", G_CALLBACK(spell_moved), s);
}

static void spell_buffer(GObject *view, GParamSpec *ps, gpointer data)
{
	(void)ps;
	Spell *s = data;
	if (gtk_text_view_get_buffer(GTK_TEXT_VIEW(view)) == s->buf)
		return;
	spell_leave_buffer(s);
	spell_take_buffer(s);
}

/* (while the view goes, its buffer is changed for none: before that) */
static void spell_gone(GtkWidget *view, gpointer data)
{
	Spell *s = data;
	if (!g_object_steal_data(G_OBJECT(view), "g4-spell"))
		return;
	spell_views = g_list_remove(spell_views, view);
	spell_leave_buffer(s);
	g_signal_handlers_disconnect_by_data(view, s);
	g_free(s);
}

static G_GNUC_UNUSED void spell_attach(GtkTextView *view)
{
	if (spell_of(view))
		return;
	Spell *s = g_new0(Spell, 1);
	s->view = view;
	spell_take_buffer(s);
	g_object_set_data(G_OBJECT(view), "g4-spell", s);
	spell_views = g_list_prepend(spell_views, view);
	g_signal_connect(view, "destroy", G_CALLBACK(spell_gone), s);
	g_signal_connect(view, "notify::buffer", G_CALLBACK(spell_buffer), s);
	g_signal_connect(view, "focus-out-event", G_CALLBACK(spell_left), s);
	g_signal_connect(view, "button-press-event", G_CALLBACK(spell_pressed), s);
	g_signal_connect(view, "key-press-event", G_CALLBACK(spell_key), s);
	g_signal_connect(view, "populate-popup", G_CALLBACK(spell_menu), s);
}
#endif
