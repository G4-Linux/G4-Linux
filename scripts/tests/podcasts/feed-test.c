/* SPDX-License-Identifier: GPL-2.0-or-later */
/* feed-test: Podcasts' readers (apps/podcasts/feed.c, notes.c) fed good feeds, broken ones and nonsense. Built with
 * -fsanitize=address,undefined by podcasts-app.sh; runs without a screen or a network.
 *   feed-test [ROUNDS]     ROUNDS of each feed with random damage (300) */
#include <time.h>
#include "feed.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failed, passed;
#define OK(what, cond) do { if (cond) passed++; else { failed++; printf("FAIL %s (line %d)\n", what, __LINE__); } } while (0)
#define SAME(what, a, b) do { const char *a_ = (a); if (!g_strcmp0(a_, b)) passed++; \
	else { failed++; printf("FAIL %s: \"%s\", not \"%s\" (line %d)\n", what, a_ ? a_ : "(none)", b, __LINE__); } } while (0)

static GPtrArray *eps;                   /* copies of what came */
static gsize biggest;

static void ep_free(FeedEpisode *e)
{
	g_free(e->guid); g_free(e->title); g_free(e->notes); g_free(e->link); g_free(e->url); g_free(e->type); g_free(e->art);
	g_free(e->chapters_url); g_free(e->chapters);
	g_free(e);
}

static void each(const FeedEpisode *e, gpointer u)
{
	(void)u;
	g_assert(e->url && e->guid && e->title);
	g_assert(g_str_has_prefix(e->url, "http://") || g_str_has_prefix(e->url, "https://"));
	const char *all[] = {e->guid, e->title, e->notes, e->link, e->url, e->type, e->art, e->chapters_url, e->chapters};
	for (guint i = 0; i < G_N_ELEMENTS(all); i++)
		if (all[i]) {
			g_assert(g_utf8_validate(all[i], -1, NULL));
			biggest = MAX(biggest, strlen(all[i]));
		}
	g_assert(e->duration >= 0 && e->size >= 0 && e->published >= 0);
	if (!eps)
		return;
	FeedEpisode *c = g_new0(FeedEpisode, 1);
	*c = *e;
	c->guid = g_strdup(e->guid); c->title = g_strdup(e->title); c->notes = g_strdup(e->notes); c->link = g_strdup(e->link);
	c->url = g_strdup(e->url); c->type = g_strdup(e->type); c->art = g_strdup(e->art); c->chapters_url = g_strdup(e->chapters_url);
	c->chapters = g_strdup(e->chapters);
	g_ptr_array_add(eps, c);
}

static FeedShow *read_it(const char *d, gsize n, gsize step)
{
	if (eps)
		g_ptr_array_set_size(eps, 0);
	FeedParser *p = feed_parser_new(each, NULL);
	for (gsize at = 0; at < n; at += step)
		if (!feed_parser_push(p, d + at, MIN(step, n - at)))
			break;
	return feed_parser_end(p);
}
#define EP(i) ((FeedEpisode *)eps->pdata[i])
#define READ(s) read_it(s, strlen(s), 7)
#define RSS "<?xml version=\"1.0\" encoding=\"UTF-8\"?><rss version=\"2.0\" xmlns:itunes=\"http://www.itunes.com/dtds/podcast-1.0.dtd\"" \
	" xmlns:content=\"http://purl.org/rss/1.0/modules/content/\" xmlns:podcast=\"https://podcastindex.org/namespace/1.0\"" \
	" xmlns:psc=\"http://podlove.org/simple-chapters\" xmlns:atom=\"http://www.w3.org/2005/Atom\"><channel>"
#define END "</channel></rss>"
#define ITEM(x) "<item><title>T</title><enclosure url=\"https://a.example/1.mp3\" type=\"audio/mpeg\" length=\"9\"/>" x "</item>"

static const char GOOD[] = "\n " RSS
	"<atom:link href=\"https://a.example/feed\" rel=\"self\"/><title>Tea &amp;amp; Tides</title><link>https://a.example/</link>"
	"<itunes:author>Ann O&#39;Nymous</itunes:author><description><![CDATA[<p>About <b>tides</b>.</p>]]></description><ttl>90</ttl>"
	"<image><url>https://a.example/small.png</url><title>no</title></image><itunes:image href=\"https://a.example/big.jpg?a=1&amp;b=2\"/>"
	"<item><title>One\n  &nbsp;two</title><guid>g1</guid><pubDate>Tue, 22 Dec 2026 10:00:00 +1300</pubDate>"
	"<itunes:duration>1:02:03</itunes:duration><description>short</description><content:encoded><![CDATA[<p>Long &amp; full</p>]]></content:encoded>"
	"<enclosure url=\"https://a.example/1.mp3?x=1&amp;y=2\" type=\"audio/mpeg\" length=\"12345\"/><link>https://a.example/1</link>"
	"<podcast:chapters url=\"https://a.example/1.json\" type=\"application/json+chapters\"/>"
	"<psc:chapters><psc:chapter start=\"0:00\" title=\"Start\"/><psc:chapter start=\"00:10:00.5\" title=\"Next\"/></psc:chapters></item>"
	"<item><title>Nothing to play</title></item>"
	"<item><enclosure url=\"file:///etc/passwd\" type=\"audio/mpeg\"/><title>Not that</title></item>"
	"<item><enclosure url=\"https://a.example/2.mp3\"/></item>" END;

static const char ATOM[] = "<feed xmlns=\"http://www.w3.org/2005/Atom\"><title>Atomic</title><author><name>Bo</name></author>"
	"<link rel=\"alternate\" href=\"https://b.example/\"/><entry><title>First</title><id>urn:1</id><updated>2026-12-01T10:00:00Z</updated>"
	"<link rel=\"enclosure\" type=\"audio/ogg\" href=\"https://b.example/1.ogg\" length=\"7\"/><link href=\"https://b.example/1\"/>"
	"<content type=\"html\">&lt;p&gt;Hi&lt;/p&gt;</content></entry></feed>";

static const char BOMB[] = "<?xml version=\"1.0\"?><!DOCTYPE rss [<!ENTITY a \"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\">"
	"<!ENTITY b \"&a;&a;&a;&a;&a;&a;&a;&a;&a;&a;&a;&a;&a;&a;&a;&a;\"><!ENTITY c \"&b;&b;&b;&b;&b;&b;&b;&b;&b;&b;&b;&b;&b;&b;&b;&b;\">"
	"<!ENTITY d \"&c;&c;&c;&c;&c;&c;&c;&c;&c;&c;&c;&c;&c;&c;&c;&c;\"><!ENTITY e \"&d;&d;&d;&d;&d;&d;&d;&d;&d;&d;&d;&d;&d;&d;&d;&d;\">"
	"<!ENTITY f SYSTEM \"file:///etc/passwd\">]><rss><channel><title>x&e;&f;y</title>"
	ITEM("<description>&e;&f;</description>") "</channel></rss>";

static void feeds(void)
{
	FeedShow *s = READ(GOOD);
	OK("it's a feed", s->feed);
	SAME("title", s->title, "Tea & Tides");
	SAME("author", s->author, "Ann O'Nymous");
	SAME("the larger artwork", s->art, "https://a.example/big.jpg?a=1&b=2");
	SAME("link", s->link, "https://a.example/");
	OK("ttl", s->ttl == 90);
	OK("only what can be played", eps->len == 2 && s->episodes == 2);
	SAME("title on one line", EP(0)->title, "One two");
	SAME("fullest notes", EP(0)->notes, "<p>Long &amp; full</p>");
	SAME("address", EP(0)->url, "https://a.example/1.mp3?x=1&y=2");
	OK("date", EP(0)->published == 1797886800);
	OK("length", EP(0)->duration == 3723);
	OK("size", EP(0)->size == 12345);
	SAME("chapters", EP(0)->chapters, "0.00\tStart\n600.00\tNext\n");
	SAME("chapters' address", EP(0)->chapters_url, "https://a.example/1.json");
	SAME("no guid: the address", EP(1)->guid, "https://a.example/2.mp3");
	feed_show_free(s);

	s = READ(ATOM);
	OK("Atom", s->feed && eps->len == 1);
	SAME("Atom's title", s->title, "Atomic");
	SAME("Atom's author", s->author, "Bo");
	SAME("Atom's enclosure", EP(0)->url, "https://b.example/1.ogg");
	SAME("Atom's notes", EP(0)->notes, "<p>Hi</p>");
	OK("Atom's date", EP(0)->published == 1796119200);
	feed_show_free(s);

	s = READ(BOMB);
	OK("entities it makes itself aren't put in", !s->title || strlen(s->title) < 40);
	OK("nor files", !s->title || !strstr(s->title, "root"));
	feed_show_free(s);

	s = READ("<!DOCTYPE html><html><head><title>No</title></head><body><item></body></html>");
	OK("a web page isn't a feed", !s->feed && !eps->len);
	feed_show_free(s);
	s = READ("");
	OK("nothing isn't a feed", !s->feed);
	feed_show_free(s);
	s = READ(RSS "<title>Cut</title>" ITEM("") "<item><title>half");
	OK("cut off: what was whole", s->feed && eps->len == 1);
	feed_show_free(s);
	s = READ(RSS "<title>Bad & worse <b></title>" ITEM("<description>a & b < c</description>") ITEM("") END);
	OK("mistakes in it", s->feed);
	feed_show_free(s);
	s = READ("<?xml version=\"1.0\" encoding=\"ISO-8859-1\"?><rss><channel><title>Caf\xe9</title>" ITEM("") "</channel></rss>");
	SAME("Latin 1", s->title, "Café");
	feed_show_free(s);
	s = READ(RSS "<title>&#x202e;evil&#7;\xe2\x80\xae</title>" END);
	SAME("no direction overrides", s->title, "evil");
	feed_show_free(s);

	/* Far too much of everything */
	GString *g = g_string_new(RSS "<title>Many</title>");
	for (int i = 0; i < FEED_MAX_EPISODES + 500; i++)
		g_string_append_printf(g, "<item><title>%d</title><enclosure url=\"https://a.example/%d.mp3\"/></item>", i, i);
	g_string_append(g, END);
	s = read_it(g->str, g->len, 4096);
	OK("no more than the greatest number", eps->len == FEED_MAX_EPISODES && s->cut);
	feed_show_free(s);
	g_string_assign(g, RSS "<title>");
	for (int i = 0; i < 300000; i++)
		g_string_append(g, "é");
	g_string_append(g, "</title><item><enclosure url=\"https://a.example/1.mp3\"/><description>");
	for (int i = 0; i < 300000; i++)
		g_string_append(g, "ü");
	g_string_append(g, "</description></item>" END);
	s = read_it(g->str, g->len, 4096);
	OK("a long title is cut", s->title && strlen(s->title) <= FEED_MAX_TITLE && g_utf8_validate(s->title, -1, NULL));
	OK("long notes are cut", eps->len == 1 && EP(0)->notes && strlen(EP(0)->notes) <= FEED_MAX_NOTES);
	feed_show_free(s);
	g_string_assign(g, "<rss><channel>");
	for (int i = 0; i < 100000; i++)
		g_string_append(g, "<a>");
	s = read_it(g->str, g->len, 4096);
	OK("deep nesting", s->feed);
	feed_show_free(s);
	g_string_free(g, TRUE);
}

static void small_things(void)
{
	OK("RFC 822", feed_date("Mon, 1 Jun 2026 00:00:00 GMT") == 1780272000);
	OK("no day name, no seconds", feed_date("01 Jun 2026 00:00 EST") == 1780272000 + 5 * 3600);
	OK("two-digit year, long month", feed_date("1 June 26 00:00:00 +0000") == 1780272000);
	OK("ISO", feed_date("2026-06-01") == 1780272000 && feed_date("2026-06-01T01:00:00+01:00") == 1780272000);
	OK("not dates", !feed_date("") && !feed_date("yesterday") && !feed_date("99 Foo 2026") && !feed_date("31 Feb 2026 10:00:00") &&
			!feed_date(NULL) && !feed_date("2026-99-99"));
	OK("durations", feed_duration("62:03") == 3723 && feed_duration("90") == 90 && feed_duration("90.7") == 90 && !feed_duration("-5") &&
			!feed_duration("99999999999999999999") && !feed_duration("nan") && !feed_duration("") && !feed_duration(NULL));
	static const char *const bad[] = {"file:///etc/passwd", "javascript:alert(1)", "ftp://a/b", "http://", "", " ", "/x", "data:text/html,x",
					  "https://a.example/\nHost: b", NULL};
	for (int i = 0; bad[i]; i++) {
		g_autofree char *u = clean_url(bad[i], NULL);
		OK(bad[i], u == NULL);
	}
	g_autofree char *a = clean_url(" https://A.example/x y ", NULL), *b = clean_url("../f.xml", "https://a.example/b/c");
	OK("an address with a space in it is mended or left out", !a || !strchr(a, ' '));
	SAME("a page's own address", b, "https://a.example/f.xml");
	static const char PAGE[] = "<html><head><link rel=stylesheet href=x.css><link rel='alternate' type='application/rss+xml' href='/pod.xml'>";
	g_autofree char *f = feed_in_page(PAGE, strlen(PAGE), "https://a.example/show/");
	SAME("a page's feed", f, "https://a.example/pod.xml");
	static const char J[] = "{\"version\":\"1.2\",\"chapters\":[{\"startTime\":0,\"title\":\"A\"},{\"startTime\":65.5,\"title\":\"B\\tC\"},"
				"{\"startTime\":\"x\",\"title\":\"D\"},{\"startTime\":5},7,{\"startTime\":9,\"title\":\"hid\",\"toc\":false},"
				"{\"startTime\":1e99,\"title\":\"far\"}]}";
	g_autofree char *c = chapters_from_json(J, strlen(J));
	OK("chapters", c && g_str_has_prefix(c, "0.00\tA\n65.50\tB C\n") && !strstr(c, "hid") && !strstr(c, "far"));
	static const char *const odd[] = {"", "[]", "{", "{\"chapters\":{}}", "{\"chapters\":[]}", "null", NULL};
	for (int i = 0; odd[i]; i++) {
		g_autofree char *n = chapters_from_json(odd[i], strlen(odd[i]));
		OK("not chapters", n == NULL);
	}
	GPtrArray *cs = chapters_from_text("5\tB\nx\n\t\n1.5\tA\nnan\tC\n");
	OK("chapters in order", cs->len == 3 && !strcmp(((Chapter *)cs->pdata[1])->title, "A"));
	g_ptr_array_unref(cs);
}

static void lists(void)
{
	static const char O[] = "<?xml version=\"1.0\"?><opml version=\"1.0\"><body><outline text=\"Folder\"><outline type=\"rss\" text=\"A &amp; B\""
				" xmlUrl=\"https://a.example/f?x=1&amp;y=2\"/></outline><outline text=\"again\" xmlUrl=\"https://a.example/f?x=1&amp;y=2\"/>"
				"<outline text=\"bad\" xmlUrl=\"file:///etc/passwd\"/><outline text=\"C\" xmlUrl=\"http://c.example/\"/></body></opml>";
	GPtrArray *a = opml_read(O, strlen(O));
	OK("OPML", a && a->len == 2);
	SAME("a name", ((OpmlShow *)a->pdata[0])->title, "A & B");
	SAME("an address", ((OpmlShow *)a->pdata[0])->url, "https://a.example/f?x=1&y=2");
	g_autofree char *out = opml_write(a, "My <list>");
	GPtrArray *b = opml_read(out, strlen(out));
	OK("written and read again", b && b->len == 2 && !strcmp(((OpmlShow *)b->pdata[0])->url, ((OpmlShow *)a->pdata[0])->url) &&
				     !strcmp(((OpmlShow *)b->pdata[0])->title, "A & B"));
	g_ptr_array_unref(a);
	g_ptr_array_unref(b);
	OK("not OPML", !opml_read("<rss/>", 6) && !opml_read("", 0) && !opml_read("nonsense", 8));
}

static int count(Notes *n, MarkKind k)
{
	int c = 0;
	for (guint i = 0; i < n->marks->len; i++)
		c += g_array_index(n->marks, Mark, i).kind == k;
	return c;
}

static void notes(void)
{
	Notes *n = notes_read("<h2>Hi</h2><script>alert(1)</script><style>p{}</style><p>One <b>two</b><br>three</p><ul><li>a<li>b</ul>"
			      "<iframe src=\"https://x.example\">in</iframe><a href=\"javascript:x()\">no</a> <a href=\"https://a.example/z\">yes</a>"
			      "<form><input><button>Send</button></form>", NULL);
	SAME("words", n->text, "Hi\n\nOne two\nthree\n\n• a\n• b\n\nno yes");
	OK("one link", count(n, MARK_LINK) == 1);
	OK("bold", count(n, MARK_BOLD) == 1);
	notes_free(n);
	n = notes_read("Plain words\n\nSee https://a.example/x. At 12:34 and 1:02:03, not 99:99 or 3:1 or 12:345.", NULL);
	OK("an address in plain words", count(n, MARK_LINK) == 1);
	OK("times", count(n, MARK_TIME) == 2);
	OK("lines kept", strstr(n->text, "words\n\nSee") != NULL);
	notes_free(n);
	n = notes_read("<p><img src=\"https://t.example/pixel.gif\" width=1 height=1><img src='https://a.example/p.jpg' alt='A \"cat\"'><img src='file:///x'></p>", NULL);
	OK("pictures are only counted", n->pictures == 1 && count(n, MARK_PICTURE) == 1);
	SAME("and named", n->text, "[A \"cat\"]");
	notes_free(n);
	n = notes_read(NULL, NULL);
	SAME("none", n->text, "");
	notes_free(n);
	GString *g = g_string_new(NULL);
	for (int i = 0; i < 20000; i++)
		g_string_append(g, "<b>");
	g_string_append(g, "deep");
	n = notes_read(g->str, NULL);
	notes_free(n);
	g_string_truncate(g, 0);
	for (int i = 0; i < 6000; i++)
		g_string_append(g, "<a href=https://a.example/>x</a> 1:23 ");
	n = notes_read(g->str, NULL);
	OK("not endless marks", n->marks->len <= 4000);
	notes_free(n);
	g_string_assign(g, "<ul><ul><ul><ul><ul><ul><ul><ul><ul>");
	for (int i = 0; i < 20000; i++)
		g_string_append(g, "<li>");
	n = notes_read(g->str, NULL);
	OK("what lists add counts too", strlen(n->text) <= FEED_MAX_NOTES + 200);
	notes_free(n);
	g_string_assign(g, "x ");
	for (int i = 0; i < 9000; i++)
		g_string_append(g, "http://(");
	clock_t t = clock();               /* (its own time: the machine may be busy) */
	n = notes_read(g->str, NULL);
	OK("addresses that aren't, many of them, take no time", clock() - t < 2 * CLOCKS_PER_SEC);
	notes_free(n);
	g_string_free(g, TRUE);
}

/* The good ones with bytes changed, taken out, doubled and cut: nothing may go wrong, whatever is made of them */
static void nonsense(int rounds)
{
	static const char *const from[] = {GOOD, ATOM, BOMB,
		"<opml><body><outline text='a' xmlUrl='https://a.example/'/><outline text='b' xmlUrl='https://b.example/'/></body></opml>",
		"<h2>Hi</h2><ul><li>a<ol><li>b</ul><p>1:23 <a href='https://a.example'>x<b>y</a>z</b><img src=https://a.example/i.png><pre> a\n b</pre>",
		"{\"chapters\":[{\"startTime\":0,\"title\":\"A\"},{\"startTime\":65.5,\"title\":\"B\"}]}"};
	static const char bits[] = "<>&;\"'/![]- \n\0\xff\xe2\x80";
	g_autoptr(GRand) r = g_rand_new_with_seed(22);
	GPtrArray *keep = eps;
	eps = NULL;
	for (int i = 0; i < rounds; i++)
		for (guint k = 0; k < G_N_ELEMENTS(from); k++) {
			g_autoptr(GByteArray) b = g_byte_array_new();
			g_byte_array_append(b, (const guint8 *)from[k], (guint)strlen(from[k]));
			for (int hits = g_rand_int_range(r, 1, 12); hits && b->len > 8; hits--) {
				guint at = (guint)g_rand_int_range(r, 0, (int)b->len - 4);
				guint some = (guint)g_rand_int_range(r, 1, 200);     /* (not in MIN(), which asks twice) */
				some = MIN(some, b->len - at);
				switch (g_rand_int_range(r, 0, 5)) {
				case 0: b->data[at] = (guint8)g_rand_int(r); break;
				case 1: b->data[at] = (guint8)bits[g_rand_int_range(r, 0, sizeof bits)]; break;
				case 2: g_byte_array_remove_range(b, at, MIN(some, 40)); break;
				case 3: {
					g_autofree guint8 *c = g_memdup2(b->data + at, some);
					g_byte_array_append(b, c, some);
					break;
				}
				default: if (!g_rand_int_range(r, 0, 4)) g_byte_array_set_size(b, at); break;
				}
			}
			FeedShow *s = read_it((char *)b->data, b->len, (gsize)g_rand_int_range(r, 1, 300));
			feed_show_free(s);
			GPtrArray *o = opml_read((char *)b->data, b->len);
			if (o)
				g_ptr_array_unref(o);
			g_autofree char *t = g_strndup((char *)b->data, b->len), *c = chapters_from_json((char *)b->data, b->len),
				       *p = feed_in_page((char *)b->data, b->len, "https://a.example/"), *l = clean_line(t, 100);
			Notes *n = notes_read(t, "https://a.example/");
			g_assert(g_utf8_validate(n->text, -1, NULL));
			gsize len = strlen(n->text);
			for (guint m = 0; m < n->marks->len; m++) {
				Mark *a = &g_array_index(n->marks, Mark, m);
				g_assert(a->start >= 0 && a->end >= a->start && (gsize)a->end <= len);
			}
			notes_free(n);
		}
	eps = keep;
	OK("nonsense", TRUE);
}

int main(int argc, char **argv)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
	eps = g_ptr_array_new_with_free_func((GDestroyNotify)ep_free);
	feeds();
	small_things();
	lists();
	notes();
	nonsense(argc > 1 ? atoi(argv[1]) : 300);
	g_ptr_array_unref(eps);
	printf("feed-test: %d passed, %d failed (longest thing kept: %zu bytes)\n", passed, failed, biggest);
	return failed != 0;
}
