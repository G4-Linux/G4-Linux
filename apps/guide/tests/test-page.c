/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The page reader and the search (make check): what each sign means, pages made badly on purpose, thousands of pages
 * spoilt at random; then the guide's own pages, in the folder given: each one's place in topics, its links and keys. */
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <string.h>
#include "../page.h"

static int passed, failed;
#define OK(x, ...) do { if (x) passed++; else { failed++; g_printerr("FAIL line %d: ", __LINE__); g_printerr(__VA_ARGS__); g_printerr("\n"); } } while (0)

static Page *page(const char *s) { return page_parse(s, strlen(s), NULL); }
static Block *block(Page *p, guint i) { return i < p->blocks->len ? p->blocks->pdata[i] : NULL; }
static Span *span(Page *p, guint b, guint c, guint i)
{
	Block *x = block(p, b);
	GPtrArray *cell = x && c < x->cells->len ? x->cells->pdata[c] : NULL;
	return cell && i < cell->len ? cell->pdata[i] : NULL;
}

static void is(Page *p, guint b, guint c, guint i, const char *text, int style, const char *link)
{
	Span *s = span(p, b, c, i);
	OK(s && !strcmp(s->text, text) && s->style == style && !g_strcmp0(s->link, link), "%u.%u.%u is \"%s\" %d %s, not \"%s\"", b, c, i,
	   s ? s->text : "-", s ? s->style : 0, s && s->link ? s->link : "", text);
}

static void reading(void)
{
	Page *p = page("# The *title*\n\nOne\ntwo **bold *both* end** `co*de` {Command-Shift-G}.\n\n- a\n  more\n  - b\n1. c\n\n> n1\n> n2\n");
	OK(!strcmp(p->title, "The title"), "title %s", p->title);
	OK(p->blocks->len == 6, "%u blocks", p->blocks->len);
	is(p, 1, 0, 0, "One two ", 0, NULL);
	is(p, 1, 0, 1, "bold ", BOLD, NULL);
	is(p, 1, 0, 2, "both", BOLD | ITALIC, NULL);
	is(p, 1, 0, 5, "co*de", CODE, NULL);
	is(p, 1, 0, 7, "Command-Shift-G", KEYS, NULL);
	is(p, 2, 0, 0, "a more", 0, NULL);
	OK(block(p, 3)->level == 1 && block(p, 3)->kind == B_ITEM, "the list in a list");
	OK(block(p, 4)->kind == B_NUMBER && block(p, 4)->number == 1, "the number");
	is(p, 5, 0, 0, "n1 n2", 0, NULL);
	page_free(p);

	p = page("## Wi-Fi & more\n## Named {#it}\n|A|B|\n|---|:-:|\n|1|2 \\| 3|\n\n|C|\n![x](a.png)\n![x](../a.png)\n<!-- hidden -->\n");
	OK(!strcmp(block(p, 0)->name, "wi-fi-more"), "name %s", block(p, 0)->name);
	OK(!strcmp(block(p, 1)->name, "it") && page_heading(p, "it") == 1 && page_heading(p, "no") == -1, "its own name");
	is(p, 1, 0, 0, "Named", 0, NULL);
	OK(block(p, 2)->first && !block(p, 3)->first && block(p, 3)->cells->len == 2, "the table");
	is(p, 3, 1, 0, "2 | 3", 0, NULL);
	OK(block(p, 4)->number == 1 && block(p, 4)->first, "a second table");
	OK(block(p, 5)->kind == B_PICTURE && !strcmp(block(p, 5)->name, "a.png"), "the picture");
	OK(block(p, 6)->kind == B_WORDS && p->blocks->len == 7, "a picture from elsewhere is only words");
	page_free(p);

	p = page("[a](files) [b](files#x) [c](#y) [d](settings:wifi) [e](https://g4linux.com/) [f](javascript:x) [g](/etc/passwd) [h](http://x) *a **b `c {d [e [f]( {} **");
	is(p, 0, 0, 0, "a", 0, "files");
	is(p, 0, 0, 2, "b", 0, "files#x");
	is(p, 0, 0, 4, "c", 0, "#y");
	is(p, 0, 0, 6, "d", 0, "settings:wifi");
	is(p, 0, 0, 8, "e", 0, "https://g4linux.com/");
	for (guint i = 9; span(p, 0, 0, i); i++)
		OK(!span(p, 0, 0, i)->link, "\"%s\" goes to %s", span(p, 0, 0, i)->text, span(p, 0, 0, i)->link);
	page_free(p);
	const char *bad[] = {"", "#", "../x", "Files", "a b", "settings:", "settings:-x", "settings:a;b", "https://", "https:///x", "https://a b", "https://a\"b",
			     "https://\xc3\xa9", "file:///x", "a#", "a#b/c"};
	for (guint i = 0; i < G_N_ELEMENTS(bad); i++)
		OK(!link_ok(bad[i]), "\"%s\" passed as a link", bad[i]);
	p = page("a\xe2\x80\xaexe\x01z\xef\xbb\xbf");
	is(p, 0, 0, 0, "axez", 0, NULL);
	page_free(p);
	OK(!page_parse("\xff\xfe", 2, NULL), "bad UTF-8 was read");
	char *big = g_strnfill(300 * 1024, 'x');
	OK(!page(big), "a huge page was read");
	big[250 * 1024] = 0;
	p = page(big);
	OK(p && strlen(span(p, 0, 0, 0)->text) == 8000, "a huge paragraph wasn't cut");
	page_free(p);
	memset(big, '[', 200 * 1024);
	gint64 t = g_get_monotonic_time();
	page_free(page(big));
	memset(big, '*', 200 * 1024);
	page_free(page(big));
	OK(g_get_monotonic_time() - t < 5 * G_USEC_PER_SEC, "signs without an end take too long");
	g_free(big);
}

static void spoilt(const char *dir)
{
	GRand *r = g_rand_new_with_seed(27);
	g_autofree char *f = g_build_filename(dir, "keyboard-shortcuts.md", NULL);
	g_autofree char *s = NULL;
	gsize n;
	const char *signs = "*`{}[]()|#>-!\\ \n.1";
	if (!g_file_get_contents(f, &s, &n, NULL))
		return;
	for (int i = 0; i < 3000; i++) {
		int from = g_rand_int_range(r, 0, (int)n - 400);
		g_autofree char *c = g_strndup(s + from, (gsize)g_rand_int_range(r, 1, 400));
		for (int k = g_rand_int_range(r, 0, 30); k > 0 && *c; k--)
			c[g_rand_int_range(r, 0, (int)strlen(c))] = signs[g_rand_int_range(r, 0, (int)strlen(signs))];
		Page *p = page(c);
		for (guint b = 0; p && b < p->blocks->len; b++) {
			g_free(block_plain(p->blocks->pdata[b]));
			if (!block(p, b)->cells->len)
				OK(0, "a block with no cells");
		}
		page_free(p);
	}
	passed++;
	g_rand_free(r);
}

static void searching(const char *dir)
{
	g_autofree char *a = fold("Caf\xc3\xa9 \xe2\x80\x99 \xc4\x80");
	OK(!strcmp(a, "cafe ' a"), "fold: %s", a);
	Book *b = book_open(dir, NULL);
	OK(b != NULL, "no topics in %s", dir);
	if (!b)
		return;
	const char *ask[][2] = {{"trash", "files"}, {"put back", "files"}, {"RENAME", "files"}, {"screen picture", "keyboard-shortcuts"}, {"launchp", "getting-started"}};
	for (guint i = 0; i < G_N_ELEMENTS(ask); i++) {
		GPtrArray *f = book_search(b, ask[i][0]);
		gboolean there = FALSE;
		for (guint k = 0; k < f->len; k++) {
			Found *x = f->pdata[k];
			there |= !strcmp(((Topic *)b->topics->pdata[x->topic])->id, ask[i][1]);
			OK(!x->words || g_utf8_validate(x->words, -1, NULL), "words cut in a character");
		}
		OK(there, "\"%s\" doesn't find %s", ask[i][0], ask[i][1]);
		g_ptr_array_unref(f);
	}
	const char *none[] = {"", "  ", "zzyzx", "trash zzyzx", "\xff"};
	for (guint i = 0; i < G_N_ELEMENTS(none); i++) {
		GPtrArray *f = book_search(b, none[i]);
		OK(!f->len, "\"%s\" finds something", none[i]);
		g_ptr_array_unref(f);
	}
	g_autofree char *to = book_for_app(b, "g4-files"), *no = book_for_app(b, "g4-file"), *zip = book_for_app(b, "g4-archive");
	OK(!g_strcmp0(to, "files") && !no && !g_strcmp0(zip, "programs#archive"), "the programs' pages: %s %s %s", to, no, zip);
	book_free(b);
}

static gboolean pane_known(const char *id)
{
	const char *panes[] = {"general", "desktop", "lock", "users", "update", "wifi", "bluetooth", "sound", "keyboard", "printers", "displays", "energy", "datetime"};
	for (guint i = 0; i < G_N_ELEMENTS(panes); i++)
		if (!strcmp(panes[i], id))
			return TRUE;
	return FALSE;
}

static void own_pages(const char *dir)
{
	Book *b = book_open(dir, NULL);
	for (guint i = 0; b && i < b->topics->len; i++) {
		Topic *t = b->topics->pdata[i];
		Page *p = book_page(b, (int)i, NULL);
		OK(p != NULL, "%s: no page", t->id);
		if (!p)
			continue;
		OK(!strcmp(p->title, t->title), "%s: \"%s\" on the page, \"%s\" in topics", t->id, p->title, t->title);
		OK(t->section && t->words, "%s: no section or words", t->id);
		for (char **a = t->apps; a && *a; a++)
			OK(!strchr(*a, '#') || page_heading(p, strchr(*a, '#') + 1) >= 0, "%s: no heading for %s", t->id, *a);
		for (guint k = 0; k < p->blocks->len; k++) {
			Block *x = p->blocks->pdata[k];
			g_autofree char *plain = block_plain(x);
			OK(!strstr(plain, "**") && !strstr(plain, "](") && !strpbrk(plain, "{}"), "%s: a sign without its end: %s", t->id, plain);
			for (guint c = 0; c < x->cells->len; c++)
				for (guint s = 0; s < ((GPtrArray *)x->cells->pdata[c])->len; s++) {
					Span *sp = span(p, k, c, s);
					if (!sp->link || g_str_has_prefix(sp->link, "https://"))
						continue;
					if (g_str_has_prefix(sp->link, "settings:")) {
						OK(pane_known(sp->link + 9), "%s: no pane %s", t->id, sp->link);
						continue;
					}
					g_auto(GStrv) to = g_strsplit(sp->link, "#", 2);
					int at = *to[0] ? book_find(b, to[0]) : (int)i;
					Page *q = book_page(b, at, NULL);
					OK(q && (!to[1] || page_heading(q, to[1]) >= 0), "%s: no page %s", t->id, sp->link);
				}
		}
	}
	/* every page is in topics; a translation's English hasn't changed since */
	GDir *d = g_dir_open(dir, 0, NULL);
	const char *f;
	while (d && (f = g_dir_read_name(d))) {
		g_autofree char *path = g_build_filename(dir, f, NULL);
		if (g_str_has_suffix(f, ".md")) {
			g_autofree char *id = g_strndup(f, strlen(f) - 3);
			OK(book_find(b, id) >= 0, "%s isn't in topics", f);
		} else if (g_file_test(path, G_FILE_TEST_IS_DIR) && strcmp(f, "pictures")) {
			GDir *l = g_dir_open(path, 0, NULL);
			const char *m;
			while (l && (m = g_dir_read_name(l))) {
				g_autofree char *theirs = g_build_filename(path, m, NULL), *ours = g_build_filename(dir, m, NULL), *a = NULL, *e = NULL;
				gsize n = 0;
				if (g_str_has_suffix(m, ".md") && g_file_get_contents(theirs, &a, NULL, NULL) && g_file_get_contents(ours, &e, &n, NULL)) {
					g_autofree char *sum = g_compute_checksum_for_data(G_CHECKSUM_SHA256, (guchar *)e, n), *want = g_strdup_printf("<!-- from %.8s -->", sum);
					if (!g_str_has_prefix(a, want))
						g_print("old: %s/%s was made from another English page (now %s)\n", f, m, want);
				}
			}
			if (l)
				g_dir_close(l);
		}
	}
	if (d)
		g_dir_close(d);
	book_free(b);
}

int main(int argc, char **argv)
{
	const char *dir = argc > 1 ? argv[1] : "pages";
	reading();
	searching(dir);
	spoilt(dir);
	own_pages(dir);
	g_print("guide: %d checks passed, %d failed\n", passed, failed);
	return failed != 0;
}
