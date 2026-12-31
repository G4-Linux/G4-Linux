/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * lightway.h: a site's own light way. (A part of g4-browser.c.)
 *
 * LIGHT EDITIONS. Some sites have a text or "lite" edition of their own, with a fraction of the full one's work for a G4. The
 * Browser knows a few (LIGHT_SITES), and offers it once for each site, in a bar under the address; the answer is in sites.ini, and
 * the menu changes it. No server is asked for any of this. With "Use this site's light edition", an address of the site that's
 * typed, a bookmark, or a link from elsewhere opens there. A link on the site itself is left alone: on the light edition it leads
 * to the light edition anyway, or, the one that says so, to the full page. If the light edition doesn't have the page, or
 * is gone, the full page opens.
 *
 * READER FOR A SITE. With "Always use Reader for this site" an address that looks like an article's goes straight to Reader (reader.c),
 * and its page is never loaded. If Reader finds no article there, the page opens. One that didn't look like it loads, and gives
 * way to Reader when its HTML has come and is an article's. Back, Forward and Reload show what was there.
 *
 *   [example.co.nz]
 *   light=true             the light edition, where it has one
 *   light-offered=true     it has been offered
 *   reader=true
 */

/* Each line: the site; an address of its full edition, and the same page's in the light one; an address in the light one, and the same
 * page's in the full one. The first line that fits counts. Looked at on 30 December 2026, a front page and an article of each
 * (scripts/tests/browser-light-sites.py looks again). */
typedef struct { const char *site, *full, *to_light, *light, *to_full; } LightSite;
static const LightSite LIGHT_SITES[] = {
#ifdef LIGHT_TEST
	LIGHT_TEST
#endif
	{"cnn.com", "^https?://(?:(?:www|edition|us)\\.)?cnn\\.com/(20\\d\\d/\\d\\d/\\d\\d/[^?#]+)", "https://lite.cnn.com/\\1",
	            "^https?://lite\\.cnn\\.com/(20\\d\\d/[^?#]+)", "https://www.cnn.com/\\1"},
	{"cnn.com", "^https?://(?:(?:www|edition|us)\\.)?cnn\\.com/?(?:[?#]|$)", "https://lite.cnn.com/",
	            "^https?://lite\\.cnn\\.com/", "https://www.cnn.com/"},
	{"npr.org", "^https?://(?:www\\.)?npr\\.org/(?:[^?#]*/)?20\\d\\d/\\d\\d/\\d\\d/((?:[a-z]+-s1-)?\\d+)(?:[/?#]|$)", "https://text.npr.org/\\1",
	            "^https?://text\\.npr\\.org/(?:[^?#]*/)?((?:[a-z]+-s1-)?\\d{5,})(?:[/?#]|$)", "https://www.npr.org/\\1"},
	{"npr.org", "^https?://(?:www\\.)?npr\\.org/?(?:[?#]|$)", "https://text.npr.org/",
	            "^https?://text\\.npr\\.org/", "https://www.npr.org/"},
	{"csmonitor.com", "^https?://(?:www\\.)?csmonitor\\.com/((?!layout/|text_edition/)[^?#]+/20\\d\\d/\\d{4}/[^?#]+)", "https://www.csmonitor.com/text_edition/\\1",
	                  "^https?://www\\.csmonitor\\.com/(?:layout/set/text|text_edition)/([^?#]+/20\\d\\d/[^?#]+)", "https://www.csmonitor.com/\\1"},
	{"csmonitor.com", "^https?://(?:www\\.)?csmonitor\\.com/?(?:[?#]|$)", "https://www.csmonitor.com/layout/set/text/textedition",
	                  "^https?://www\\.csmonitor\\.com/(?:layout/set/text|text_?edition)", "https://www.csmonitor.com/"},
	{"cbc.ca", "^https?://(?:www\\.)?cbc\\.ca/(?!lite/)[^?#]+-(\\d\\.\\d{5,})(?:[?#]|$)", "https://www.cbc.ca/lite/story/\\1",
	           "^https?://www\\.cbc\\.ca/lite/story/(\\d\\.\\d+)", "https://www.cbc.ca/\\1"},
	{"cbc.ca", "^https?://(?:www\\.)?cbc\\.ca/(?:news/?)?(?:[?#]|$)", "https://www.cbc.ca/lite/news",
	           "^https?://www\\.cbc\\.ca/lite(?:/|$)", "https://www.cbc.ca/news"},
	/* (the BBC's news in other languages; the one in English has none) */
#define BBC "(?:afrique|arabic|gahuza|hindi|indonesia|mundo|persian|pidgin|portuguese|russian|swahili|turkce|ukrainian|urdu|vietnamese)"
	{"bbc.com", "^https?://(?:www\\.)?bbc\\.com/(" BBC "(?:/(?:articles|topics)/\\w+)?)/?(?:[?#]|$)", "https://www.bbc.com/\\1.lite",
	            "^https?://www\\.bbc\\.com/(" BBC "[^?#]*)\\.lite(?:[?#]|$)", "https://www.bbc.com/\\1"},
#undef BBC
	{"duckduckgo.com", "^https?://(?:www\\.)?duckduckgo\\.com/\\?(?:[^#]*&)?(q=[^&#]+)", "https://lite.duckduckgo.com/lite/?\\1",
	                   "^https?://lite\\.duckduckgo\\.com/lite/\\?(?:[^#]*&)?(q=[^&#]+)", "https://duckduckgo.com/?\\1"},
	{"duckduckgo.com", "^https?://(?:www\\.)?duckduckgo\\.com/?(?:#|$)", "https://lite.duckduckgo.com/lite/",
	                   "^https?://lite\\.duckduckgo\\.com/", "https://duckduckgo.com/"},
};

/* The same page in the light edition (or, from there, in the full one), or NULL. */
static char *other_edition(const char *uri, gboolean to_light)
{
	g_autofree char *site = site_of(uri);
	for (gsize i = 0; site && i < G_N_ELEMENTS(LIGHT_SITES); i++) {
		const LightSite *l = &LIGHT_SITES[i];
		if (strcmp(site, l->site))
			continue;
		g_autoptr(GRegex) from = g_regex_new(to_light ? l->full : l->light, 0, 0, NULL);
		g_autoptr(GMatchInfo) m = NULL;
		if (g_regex_match(from, uri, 0, &m))
			return g_match_info_expand_references(m, to_light ? l->to_light : l->to_full, NULL);
	}
	return NULL;
}

static gboolean has_light_edition(const char *site)
{
	for (gsize i = 0; site && i < G_N_ELEMENTS(LIGHT_SITES); i++)
		if (!strcmp(site, LIGHT_SITES[i].site))
			return TRUE;
	return FALSE;
}

/* The site of what's shown: of the article, if that's Reader. */
static char *site_shown(const char *uri)
{
	return site_of(reading(uri) ? uri + strlen(READER) : uri);
}

/* ---- Which addresses are articles ---- */

static GHashTable *no_articles;     /* where Reader found none, until the Browser is closed */

/* Going by the address alone: several words in its last part, a long number or a date. (If it's wrong, the page is asked for
 * twice, so rather no than yes: an article that isn't recognised here is, once its HTML has come.) */
static gboolean like_an_article(const char *uri)
{
	static GRegex *yes, *no;
	if (!yes) {
		yes = g_regex_new("^https?://[^/]+/(?:[^?#]*/)?(?:[^/?#]*[^/?#_-]+(?:[_-][^/?#_-]+){3,}/?|[^/?#]*\\d{6,}[^/?#]*/?|(?:19|20)\\d\\d/(?:\\d\\d?|[a-z]{3})/[^?#]*[^/?#]{8,}/?)(?:[?#]|$)", G_REGEX_CASELESS | G_REGEX_OPTIMIZE, 0, NULL);
		no = g_regex_new("^https?://[^/]+/(?:[^?#]*/)?(?:tags?|topics?|category|categories|sections?|search|authors?|profile|users?|live|live-news|videos?|gallery|galleries|login|signin|account|cart|checkout)/"
		                 "|\\.(?:jpe?g|png|gif|webp|svg|pdf|zip|gz|dmg|iso|mp[34]|m4[av]|webm|ogg|xml|rss|json|txt|css|js)(?:[?#]|$)", G_REGEX_CASELESS | G_REGEX_OPTIMIZE, 0, NULL);
	}
	g_autofree char *key = page_key(uri);
	return g_regex_match(yes, uri, 0, NULL) && !g_regex_match(no, uri, 0, NULL) && !(no_articles && g_hash_table_contains(no_articles, key));
}

static void no_article(const char *uri)
{
	if (!no_articles)
		no_articles = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	g_hash_table_add(no_articles, page_key(uri));
}

/* ---- Going there ---- */

/* Where the site's choices lead from this address, or NULL: it's opened as it is. from: the page with the link, or NULL. */
static char *light_way(const char *uri, const char *from)
{
	g_autofree char *site = site_of(uri), *here = site_shown(from);
	if (!site)
		return NULL;
	if (site_says(site, "reader", FALSE) && like_an_article(uri))
		return g_strconcat(READER, uri, NULL);
	return site_says(site, "light", FALSE) && g_strcmp0(site, here) ? other_edition(uri, TRUE) : NULL;
}

/* The page itself, whatever is chosen for its site. */
static void load_full(WebKitWebView *v, const char *uri)
{
	char *key = page_key(uri);
	load_as_it_is(v, uri);
	g_object_set_data_full(G_OBJECT(v), "full", key, g_free);
}

static gboolean wants_full(WebKitWebView *v, const char *uri)
{
	const char *full = g_object_get_data(G_OBJECT(v), "full");
	g_autofree char *key = full ? page_key(uri) : NULL;
	return full && !strcmp(full, key);
}

typedef struct { WebKitWebView *v; char *uri; gboolean full; } Soon;

static gboolean on_soon(gpointer data)
{
	Soon *s = data;
	if (g_object_get_data(G_OBJECT(s->v), "browser") && gtk_widget_get_parent(GTK_WIDGET(s->v)))
		(s->full ? load_full : load_as_it_is)(s->v, s->uri);
	g_object_unref(s->v);
	g_free(s->uri);
	g_free(s);
	return G_SOURCE_REMOVE;
}

/* (WebKit is asking about another address just now: when that's answered.) */
static void load_soon(WebKitWebView *v, const char *uri, gboolean full)
{
	Soon *s = g_new0(Soon, 1);
	s->v = g_object_ref(v);
	s->uri = g_strdup(uri);
	s->full = full;
	g_idle_add_full(G_PRIORITY_DEFAULT, on_soon, s, NULL);
}

/* The page that Reader shows the article of. ("Show this page", or "The original page" at its end) */
static gboolean is_original(WebKitWebView *v, const char *to)
{
	const char *from = webkit_web_view_get_uri(v), *original = g_object_get_data(G_OBJECT(v), "original");
	if (!reading(from))
		return FALSE;
	g_autofree char *key = page_key(to), *here = page_key(from);
	return !strcmp(key, here + strlen(READER)) || !g_strcmp0(key, original);
}

/* A link was clicked. TRUE: the page isn't opened as it is, but another way. */
#define FULL_FROM_NOW_ON READER "full:"      /* in Reader's page for such a site; no web page may lead to an address of Reader's */
static gboolean link_goes_light(WebKitWebView *v, const char *to)
{
	const char *from = webkit_web_view_get_uri(v);
	if (reading(from) && g_str_has_prefix(to, FULL_FROM_NOW_ON)) {
		g_autofree char *site = site_shown(from);
		site_set(site, "reader", FALSE, FALSE);
		load_soon(v, to + strlen(FULL_FROM_NOW_ON), TRUE);
		return TRUE;
	}
	g_autofree char *key = page_key(to), *here = from ? page_key(from) : NULL;
	if (!g_strcmp0(key, here))      /* another place on this page */
		return FALSE;
	if (is_original(v, to)) {
		g_object_set_data_full(G_OBJECT(v), "full", g_steal_pointer(&key), g_free);
		return FALSE;
	}
	g_object_set_data(G_OBJECT(v), "full", NULL);
	g_autofree char *way = light_way(to, from);
	if (!way)
		return FALSE;
	g_object_set_data_full(G_OBJECT(v), "instead-of", reading(way) ? NULL : g_strdup(to), g_free);
	load_soon(v, way, FALSE);
	return TRUE;
}

/* The light edition didn't have it: the full page. (If that's what fails, there's nothing else to try.) */
static gboolean light_missing(WebKitWebView *v)
{
	g_autofree char *full = g_strdup(g_object_get_data(G_OBJECT(v), "instead-of"));
	g_object_set_data(G_OBJECT(v), "instead-of", NULL);
	if (full)
		load_soon(v, full, TRUE);
	return full != NULL;
}

/* The page's HTML has come, and it's an article's. */
static void article_came(WebKitWebView *v, const char *uri)
{
	g_autofree char *site = site_of(uri);
	if (!site_says(site, "reader", FALSE) || wants_full(v, uri) || g_object_get_data(G_OBJECT(v), "there-before"))
		return;
	g_autofree char *r = g_strconcat(READER, uri, NULL);
	load_as_it_is(v, r);
}

/* ---- The bar that offers it ---- */

static void offer_close(Browser *b)
{
	if (b->offer_bar)
		gtk_widget_destroy(g_steal_pointer(&b->offer_bar));
	g_clear_pointer(&b->offer_site, g_free);
}

static void on_offer(GtkInfoBar *bar, int choice, Browser *b)
{
	(void)bar;
	WebKitWebView *v = current_view(b);
	g_autofree char *site = g_steal_pointer(&b->offer_site), *uri = v ? g_strdup(webkit_web_view_get_uri(v)) : NULL;
	offer_close(b);
	if (choice != GTK_RESPONSE_YES || !site)
		return;
	site_set(site, "light", TRUE, FALSE);
	if (v)
		load_in(v, uri);
}

/* What's in front has changed. The bar stays as long as that's a page of the site, and isn't shown a second time. */
static void offer_look(Browser *b)
{
	WebKitWebView *v = current_view(b);
	const char *uri = v ? webkit_web_view_get_uri(v) : NULL;
	g_autofree char *site = site_of(uri);
	if (b->offer_bar && (!g_strcmp0(site, b->offer_site)))
		return;
	offer_close(b);
	if (!has_light_edition(site) || site_says(site, "light", FALSE) || site_says(site, "light-offered", FALSE) ||
	    webkit_web_view_is_ephemeral(v))
		return;
	g_autofree char *light = other_edition(uri, TRUE);
	if (!light)
		return;
	site_set(site, "light-offered", TRUE, FALSE);
	b->offer_site = g_steal_pointer(&site);
	b->offer_bar = bar_below(b, "This site has a light edition of its own. It’s much quicker here.");
	gtk_widget_set_tooltip_text(gtk_info_bar_add_button(GTK_INFO_BAR(b->offer_bar), "No, Thanks", GTK_RESPONSE_NO), "The menu has it, should you want it later");
	gtk_widget_set_tooltip_text(gtk_info_bar_add_button(GTK_INFO_BAR(b->offer_bar), "Use It", GTK_RESPONSE_YES), "For all of this site’s pages that are in it. The menu changes it back");
	g_signal_connect(b->offer_bar, "response", G_CALLBACK(on_offer), b);
	gtk_widget_show_all(b->offer_bar);
}

/* Some sites have every visitor checked first, by a page of Cloudflare's that asks the browser
 * what it is. While the site is asked for as a phone ("Request lighter version") the answers
 * don't fit the name, and the check comes round again for ever. Such a page says what it is in
 * its header: the site gets the browser's own name from then on, and is asked for again.
 * TRUE: that's on its way. (A form's reply stays: asking again would lose what was typed.) */
static gboolean check_wants_own_name(Browser *b, WebKitWebView *v, WebKitURIResponse *resp)
{
	SoupMessageHeaders *h = webkit_uri_response_get_http_headers(resp);
	const char *is = h ? soup_message_headers_get_one(h, "cf-mitigated") : NULL, *uri = webkit_uri_response_get_uri(resp);
	g_autofree char *site = site_of(uri);
	if (!is || g_ascii_strcasecmp(is, "challenge") || !site_says(site, "lighter", FALSE))
		return FALSE;
	site_set(site, "lighter", FALSE, FALSE);
	if (v == current_view(b)) {
		offer_close(b);
		b->offer_site = g_strdup(site);
		b->offer_bar = bar_below(b, "This site checks its visitors, and doesn’t let the lighter version in. It’s the full version again.");
		gtk_info_bar_add_button(GTK_INFO_BAR(b->offer_bar), "OK", GTK_RESPONSE_OK);
		g_signal_connect(b->offer_bar, "response", G_CALLBACK(on_offer), b);
		gtk_widget_show_all(b->offer_bar);
	}
	if (!g_strcmp0(uri, g_object_get_data(G_OBJECT(v), "posted")))
		return FALSE;
	load_soon(v, uri, TRUE);
	return TRUE;
}

/* ---- In the menu ---- */

static void on_always_light(GtkCheckMenuItem *item, Browser *b)
{
	WebKitWebView *v = current_view(b);
	const char *uri = v ? webkit_web_view_get_uri(v) : NULL;
	g_autofree char *site = site_shown(uri);
	gboolean on = gtk_check_menu_item_get_active(item);
	if (!site || on == site_says(site, "light", FALSE))
		return;
	site_set(site, "light", on, FALSE);
	site_set(site, "light-offered", TRUE, FALSE);
	offer_close(b);
	g_autofree char *there = reading(uri) ? NULL : other_edition(uri, on);
	if (there && on)
		load_in(v, uri);
	else if (there)
		load_full(v, there);
}

static void on_always_reader(GtkCheckMenuItem *item, Browser *b)
{
	WebKitWebView *v = current_view(b);
	const char *uri = v ? webkit_web_view_get_uri(v) : NULL;
	g_autofree char *site = site_shown(uri);
	gboolean on = gtk_check_menu_item_get_active(item);
	if (!site || on == site_says(site, "reader", FALSE))
		return;
	site_set(site, "reader", on, FALSE);
	if (on != reading(uri))
		toggle_reader(b);      /* (it does nothing where there's no article) */
}

static void light_items(GtkWidget *menu, const char *uri)
{
	g_autofree char *site = site_shown(uri);
	GtkWidget *reader = g_object_get_data(G_OBJECT(menu), "always-reader-item"), *light = g_object_get_data(G_OBJECT(menu), "always-light-item");
	gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(reader), site_says(site, "reader", FALSE));
	gtk_widget_set_sensitive(reader, site != NULL);
	gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(light), site_says(site, "light", FALSE));
	gtk_widget_set_visible(light, has_light_edition(site));
}

static void add_light_items(GtkWidget *menu, Browser *b)
{
	GtkWidget *reader = gtk_check_menu_item_new_with_label("Always use Reader for this site"), *light = gtk_check_menu_item_new_with_label("Use this site's light edition");
	gtk_widget_set_tooltip_text(reader, "Its articles open in Reader at once, and their pages aren't loaded: far less for the G4 to do");
	gtk_widget_set_tooltip_text(light, "It has one of its own, with little more than the text");
	g_signal_connect(reader, "toggled", G_CALLBACK(on_always_reader), b);
	g_signal_connect(light, "toggled", G_CALLBACK(on_always_light), b);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), reader);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), light);
	gtk_widget_set_no_show_all(light, TRUE);
	g_object_set_data(G_OBJECT(menu), "always-reader-item", reader);
	g_object_set_data(G_OBJECT(menu), "always-light-item", light);
}
