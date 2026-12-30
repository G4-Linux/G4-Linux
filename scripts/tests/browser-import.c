/* SPDX-License-Identifier: GPL-2.0-or-later */
/* browser-import.sh's: browser/bookmarks-file.h with made-up files, as four browsers write them, broken ones, 60,000 damaged at random,
 * and 8 MB of what would take longest. */
#include "bookmarks-file.h"
#include <stdio.h>
static int bad, looked;
#define HEAD "<!DOCTYPE NETSCAPE-Bookmark-file-1>\n<META HTTP-EQUIV=\"Content-Type\" CONTENT=\"text/html; charset=UTF-8\">\n<TITLE>Bookmarks</TITLE>\n<H1>Bookmarks</H1>\n"
static void ok(gboolean good, const char *what, const char *got) { printf("   %s: %s%s%s\n", good ? "ok" : "BAD", what, good ? "" : ", got ", good ? "" : got); bad += !good; looked++; }

static char *read_all(const char *data, gsize size)      /* in memory of exactly its size: a byte read too far is an error */
{
	char *own = g_malloc(size + !size);
	memcpy(own, data, size);
	GPtrArray *a = marks_read(own, size);
	g_free(own);
	GString *o = g_string_new(a ? "" : "no such file");
	for (guint i = 0; a && i < a->len; i++) {
		const char *l = a->pdata[i], *tab = strchr(l, '\t');
		if (!tab || strchr(tab + 1, '\t') || strpbrk(l, "\r\n") || !tab[1] || !g_utf8_validate(l, -1, NULL) || (strncmp(l, "http://", 7) && strncmp(l, "https://", 8))) { ok(FALSE, "a line as bookmarks.tsv has them", l); break; }
		g_string_append_printf(o, "%s%.*s=%s", i ? "|" : "", (int)(tab - l), l, tab + 1);
	}
	if (a)
		g_ptr_array_unref(a);
	return g_string_free(o, FALSE);
}
static void look(const char *what, const char *file, const char *want) { char *got = read_all(file, strlen(file)); ok(!strcmp(got, want), what, got); g_free(got); }
static void quick(const char *what, const char *piece)
{
	GString *s = g_string_new(HEAD);
	while (s->len + strlen(piece) < MARKS_FILE_MOST)
		g_string_append(s, piece);
	gint64 t = g_get_monotonic_time();
	GPtrArray *a = marks_read(s->str, s->len);
	double ms = (g_get_monotonic_time() - t) / 1e3;
	printf("      %s: %.0f ms, %u bookmarks\n", what, ms, a->len);
	ok(ms < 4000, "8 MB in a moment", what);
	g_ptr_array_unref(a);
	g_string_free(s, TRUE);
}

int main(void)
{
	const char *firefox = HEAD "<DL><p>\n    <DT><A HREF=\"https://a.example/\" ADD_DATE=\"1700000000\" ICON_URI=\"https://a.example/i.ico\" ICON=\"data:image/png;base64,AAAA>BBBB\">First &amp; best</A>\n"
		"    <DT><H3 ADD_DATE=\"1\">Folder</H3>\n    <DL><p>\n        <DT><A HREF=\"https://b.example/?x=1&amp;y=2\">In a folder</A>\n        <DD>What it is\n    </DL><p>\n"
		"    <DT><H3 ADD_DATE=\"1\" PERSONAL_TOOLBAR_FOLDER=\"true\">Bookmarks Toolbar</H3>\n    <DL><p>\n        <DT><A HREF=\"https://bar.example/\">Bar</A>\n        <DT><H3>Inside</H3>\n        <DL><p>\n            <DT><A HREF=\"https://bar2.example/\">Bar, inside</A>\n        </DL><p>\n        <DT><A HREF=\"https://bar3.example/\">Bar 3</A>\n    </DL><p>\n"
		"    <DT><A HREF=\"place:sort=8\">Most visited</A>\n    <DT><A HREF=\"https://z.example/\">Last</A>\n</DL>\n";
	look("Firefox: the bar's folder first, the others in their order", firefox, "https://bar.example/=Bar|https://bar2.example/=Bar, inside|https://bar3.example/=Bar 3|https://a.example/=First & best|https://b.example/?x=1&y=2=In a folder|https://z.example/=Last");
	look("Safari: small differences", "<!DOCTYPE NETSCAPE-Bookmark-file-1>\n\t<HTML>\n\t<META HTTP-EQUIV=\"Content-Type\" CONTENT=\"text/html; charset=UTF-8\">\n\t<Title>Bookmarks</Title>\n\t<H1>Bookmarks</H1>\n\t<DT><H3 FOLDED>Favourites</H3>\n\t<DL><p>\n\t\t<DT><A HREF=\"https://s.example/\">Safari</A>\n\t</DL><p>\n\t<DT><H3 FOLDED id=\"com.apple.ReadingList\">Reading List</H3>\n\t<DL><p>\n\t</DL><p>\n</HTML>\n", "https://s.example/=Safari");
	look("small letters, single quotes, none, spaces", HEAD "<dl><dt><a add_date=1 href = 'http://q.example/a b' >One</a><dt><a href=HTTP://N.example/x>Two</a>", "http://q.example/a%20b=One|http://N.example/x=Two");
	look("other alphabets and entities", HEAD "<A HREF=\"https://e.example/\">M\u0101ori &#26085;&#x672c; &quot;x&quot; &#39;y&#39; &lt;b&gt; &unknown; &#0; &#x110000; &amp</A>", "https://e.example/=M\u0101ori \u65e5\u672c \"x\" 'y' <b> &unknown; \ufffd \ufffd &amp");
	look("entities are read once", HEAD "<A HREF=\"https://e.example/?a=&amp;amp;b\">&amp;lt;</A>", "https://e.example/?a=&amp;b=&lt;");
	look("only websites", HEAD "<A HREF=\"javascript:alert(1)\">a</A><A HREF=\"file:///etc/passwd\">b</A><A HREF=\"chrome://settings\">c</A><A HREF=\"java&#115;cript:x\">d</A><A HREF=\"about:blank\">e</A><A HREF=\"\">f</A><A>g</A><A HREF=\"https://\">h</A><A HREF=\"https:///x\">i</A><A HREF=\"data:text/html,x\">j</A><A HREF=\" https://k.example/ \">k</A>", "https://k.example/=k");
	look("no title: the address", HEAD "<A HREF=\"https://n.example/\"></A><A HREF=\"https://m.example/\"> \n\t </A>", "https://n.example/=https://n.example/|https://m.example/=https://m.example/");
	look("a title in pieces", HEAD "<A HREF=\"https://t.example/\">One\n   <b>two</b>\t&#9;three &#10; a < b</A>", "https://t.example/=One two three a < b");
	look("a line end in an address", HEAD "<A HREF=\"https://l.example/a&#10;b\tc&#9;d\">x</A>", "https://l.example/abcd=x");
	look("ends that are missing", HEAD "<DL><DT><A HREF=\"https://1.example/\">One<DT><A HREF=\"https://2.example/\">Two</DL><DT><A HREF=\"https://3.example/\">Three", "https://1.example/=One|https://2.example/=Two|https://3.example/=Three");
	look("a quote that never ends", HEAD "<A HREF=\"https://1.example/\">One</A><A HREF=\"https://2.example/>Two</A>", "https://1.example/=One|https://2.example/=Two");
	look("lists that end more often than they begin", HEAD "</DL></DL><H3 PERSONAL_TOOLBAR_FOLDER=\"true\">x</H3><DL><A HREF=\"https://1.example/\">One</A></DL></DL><A HREF=\"https://2.example/\">Two</A>", "https://1.example/=One|https://2.example/=Two");
	look("a comment", HEAD "<!-- <A HREF=\"https://no.example/\">no</A> --><A HREF=\"https://1.example/\">One</A><!-- <A HREF=\"https://2.example/\">Two</A>", "https://1.example/=One|https://2.example/=Two");
	look("cut off in a tag", HEAD "<A HREF=\"https://1.example/\">One</A><A HREF", "https://1.example/=One");
	look("a script in it is only words", HEAD "<script>alert(1)</script><A HREF=\"https://1.example/\"><script>alert(2)</script></A>", "https://1.example/=alert(2)");
	look("an ordinary page", "<!DOCTYPE html><title>x</title><a href=\"https://1.example/\">One</a>", "no such file");
	look("nothing at all", "", "no such file");
	look("no bookmarks", HEAD "<DL><p>\n</DL>\n", "");
	const char *f = HEAD "<A HREF=\"https://1.example/\">M\u0101ori caf\xe9</A>";
	char *got = read_all(f, strlen(f));
	ok(!strcmp(got, "https://1.example/=M\u0101ori caf\ufffd"), "UTF-8 with a damaged letter", got); g_free(got);
	f = "<!DOCTYPE NETSCAPE-Bookmark-file-1><A HREF=\"https://1.example/\">caf\xe9</A>";
	got = read_all(f, strlen(f));
	ok(!strcmp(got, "https://1.example/=caf\u00e9"), "an old file, Western Europe's letters", got); g_free(got);
	GString *longer = g_string_new(HEAD "<A HREF=\"https://1.example/\">");
	for (int i = 0; i < 100000; i++) g_string_append(longer, "\u0101");
	g_string_append(longer, "</A><A HREF=\"https://2.example/");
	for (int i = 0; i < 100000; i++) g_string_append_c(longer, 'x');
	g_string_append(longer, "\">Two</A><A HREF=\"https://3.example/\">Three</A>");
	got = read_all(longer->str, longer->len);
	ok(g_utf8_strlen(got, -1) == 19 + MARKS_TITLE_MOST + 25 && g_str_has_suffix(got, "|https://3.example/=Three"), "a title of 100,000 letters is cut, an address of 100,000 left out", got); g_free(got); g_string_free(longer, TRUE);

	int before = bad;
	GRand *r = g_rand_new_with_seed(4);
	static const char *const BITS[] = {"<", ">", "\"", "'", "&", ";", "=", "<A HREF=", "</A>", "<!--", "-->", "<DL>", "</DL>", "&#", "\t", "\n", "https://", "<H3", "PERSONAL_TOOLBAR_FOLDER=\"true\"", "\xff", "\xc4"};
	for (int i = 0; i < 60000 && bad == before; i++) {
		GString *s = g_string_new(firefox);
		for (int k = g_rand_int_range(r, 1, 12); k > 0; k--) {
			gsize at = g_rand_int_range(r, 40, s->len), some = g_rand_int_range(r, 0, 30), n = MIN(s->len - at, some);
			if (g_rand_boolean(r)) g_string_erase(s, at, n);
			else g_string_insert(s, at, BITS[g_rand_int_range(r, 0, G_N_ELEMENTS(BITS))]);
			if (g_rand_int_range(r, 0, 9) == 0) s->str[g_rand_int_range(r, 40, s->len)] = g_rand_int_range(r, 0, 256);
		}
		if (g_rand_int_range(r, 0, 5) == 0) g_string_truncate(s, g_rand_int_range(r, 0, s->len));
		g_free(read_all(s->str, s->len));
		g_string_free(s, TRUE);
	}
	g_rand_free(r);
	ok(bad == before, "60,000 files damaged at random", "one that isn't right");
	quick("bookmarks", "<DT><A HREF=\"https://example.co.nz/a/page\" ADD_DATE=\"1700000000\" ICON=\"data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAABAAAAAQCAYAAAAf8\">A page of theirs</A>\n");
	quick("comments that never end", "<!--"); quick("quotes that never end", "<A HREF='"); quick("both quotes", "<A HREF='\" "); quick("tags that never end", "<A "); quick("smaller-than signs", "<"); quick("a title that never ends", "<A HREF=\"https://x.example\"><b>&"); quick("lists", "<DL>");
	printf("%d looked at, %d bad\n", looked, bad);
	return bad != 0;
}
