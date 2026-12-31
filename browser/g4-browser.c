/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * g4-browser: G4 Linux's web browser, WebKitGTK in a small GTK 3 window.
 *
 * Tabs, one box for addresses and searches (with the pages you've been to),
 * bookmarks, find in page, zoom, an ad and tracker blocker (EasyList and
 * EasyPrivacy, compiled when the package is built; it can be turned off for a
 * site), a lighter version of a site on request (the phone's), Reader (an article on
 * its own, with none of its page's scripts: reader.c), a site's own light edition (lightway.h), and a switch for JavaScript. Tuned for a 1 GHz G4 with 1.25 GB: pages draw in software (no GPU
 * compositing), no WebGL, no autoplaying video, and each page's process tidies up
 * against half the Mac's memory. Per-site choices are kept in ~/.config/g4-browser/sites.ini.
 *
 *   g4-browser [URL...]     open the URLs (or the start page) in tabs
 *
 * Keys (Ctrl, or the Command key): T new tab, W close tab, L address box, D bookmark,
 * R reload, Shift+R Reader, F find, +/-/0 zoom, Tab next tab, comma settings, Q quit, [ and ] back and
 * forward; Alt+Left/Right back and forward too, or a word along where something is being written; Esc stops
 * loading or closes the find bar.
 */
#define _GNU_SOURCE   /* (dladdr, for compiler.h) */
#include <gtk/gtk.h>
#include <webkit2/webkit2.h>
#include <libsoup/soup.h>
#include <string.h>
#include "reader.h"
#include "standstill.h"
#define G4_PAGES_FOUND(pid) page_found(pid)
static void page_found(int pid);
#include "g4pages.h"
#include <glib/gstdio.h>
#include <glib-unix.h>
#include <fcntl.h>
#include <unistd.h>

#define APP_ID "org.g4linux.Browser"
#ifndef START_FILE
#define START_FILE "/usr/share/g4-browser/start.html"
#endif
#define DEFAULT_START "g4-start:page"    /* START_FILE, with the bookmarks in it: startpage.h */
#define BLANK_PAGE "g4-start:blank"
#define SEARCH "https://html.duckduckgo.com/html/?q="
#ifndef FILTERS
#define FILTERS "/usr/share/g4-browser/filters"   /* the blocker's lists, compiled */
#endif
/* "Request lighter version": many sites send a phone far less JavaScript. Safari on an
 * iPhone, as it's WebKit too, so a site's WebKit code paths are the ones it gets. The
 * browser's own User-Agent stays the honest one everywhere else. */
#define LIGHTER_UA "Mozilla/5.0 (iPhone; CPU iPhone OS 18_6 like Mac OS X) AppleWebKit/605.1.15 " \
	"(KHTML, like Gecko) Version/18.6 Mobile/15E148 Safari/604.1"

typedef struct {
	GtkApplicationWindow *window;
	GtkNotebook *tabs;
	GtkEntry *address;
	GtkButton *back, *forward, *reload;
	GtkSearchBar *findbar;
	GtkEntry *find;
	GtkCheckMenuItem *js_item;
	GtkWidget *watch;          /* Watch in mpv, on video pages */
	guint chrome_soon;         /* update_chrome(), once there's time */
	int reload_shows;          /* the reload button's picture: 1 reload, 2 stop */
	int reader_shows;          /* Reader's button: 0 none, 1 offered, 2 lit */
	gboolean drawn;            /* the window has been drawn: its pages may start */
	guint first_pages;         /* first_pages(), when it's time for them */
	GtkWidget *bar, *bar_row, *bar_more;   /* the bookmarks bar, if it's shown: marksbar.h */
	guint bar_fit;             /* so many bookmarks are on it */
	GtkWidget *silent_bar;     /* the page in front doesn't answer: noanswer.h */
	guint silent_soon;
	GtkWidget *offer_bar;      /* a light edition is offered for this site: lightway.h */
	char *offer_site;
	WebKitWebView *whole;      /* this page has the whole screen, or is about to: wholescreen.h */
	gboolean whole_before, bare;   /* the window was that large before; its bars are gone */
	GtkWidget *pointer_from;
	GdkWindow *pointer_window;
	GdkCursor *no_pointer, *page_pointer;      /* it's hidden now, instead of what the page has */
	gint64 pointer_moved;
	guint pointer_soon, whole_late;
	GtkWidget *whole_notice;   /* whose page it is, and how to leave: for the first seconds */
	gint64 notice_seen;        /* since then; 0: not drawn yet */
	guint notice_tick;
} Browser;

static WebKitWebContext *context;
static WebKitSettings *settings, *lighter;   /* lighter: the same, with the phone's User-Agent */
static GPtrArray *filters;                   /* the blocker's lists, compiled */
static GList *views;                         /* every tab, for lists that arrive late */
static WebKitCookieManager *cookie_manager;
static gboolean javascript = TRUE;
static gboolean jit_forced_off;   /* /etc/g4linux/browser-no-jit: turned off for this Mac */
static char *START_PAGE;   /* the person's own start page, or ours */

static gboolean tabs_blank;   /* new tabs have BLANK_PAGE, not the start page */

/* A page of the Browser's own that a new tab may have: its address is nobody's business. */
static gboolean own_page(const char *uri)
{
	return uri && (!strcmp(uri, START_PAGE) || !strcmp(uri, BLANK_PAGE));
}

static WebKitWebView *new_tab(Browser *b, const char *uri, WebKitWebView *related, gboolean focus);
static void update_chrome(Browser *b);
static gboolean on_page_prints(WebKitWebView *v, WebKitPrintOperation *op, Browser *b);
static char *settings_path(void);
static gboolean jit_wanted(void);
static void apply_jit(gboolean on);
static void settings_show(void);

static WebKitWebView *current_view(Browser *b)
{
	int n = gtk_notebook_get_current_page(b->tabs);
	return n < 0 ? NULL : WEBKIT_WEB_VIEW(gtk_notebook_get_nth_page(b->tabs, n));
}

static void look_show(WebKitWebView *v, const char *uri);      /* lastlook.h, and the next three */
static void look_end(WebKitWebView *v);
static void look_gone(WebKitWebView *v);
static void look_failed(WebKitWebView *v);
#include "tabsleep.h"
#include "compiler.h"
#include "kept.h"

/* ---- Which process a tab has ----
 *
 * WebKit doesn't tell. But it numbers them as it starts them, and the number is the first word after the program's
 * name: so the first tab whose process isn't known has the lowest number that isn't given away. They're only matched
 * when there are as many of the one as of the other. It's for one thing alone: the page somebody writes in is to be
 * the last that's ended for want of memory (standstill.h). A tab whose process stays unknown is ended like any other. */
static GPtrArray *starting;     /* the tabs, in the order their processes were started; NULL: some other's */
static GArray *found;           /* struct { pid, number } of those no tab has yet */
static GHashTable *seen_pages;  /* pid: number */
typedef struct { int pid, number; } Found;
#ifndef PAGE_PART
#define PAGE_PART "/usr/lib/g4-browser"      /* the folder of g4-page.so (page-part.c) */
#endif

static void written_in(WebKitWebView *v, gboolean yes)
{
	Rest *r = rest_of(v);
	r->written = yes;
	if (yes && r->pid)
		standstill_written(r->pid);
	else if (!yes && r->pid && atomic_load(&standstill.written) == r->pid)
		standstill_written(0);
}

static gboolean page_started(gpointer unused)
{
	(void)unused;
	static double last;
	WebKitWebView *one = NULL;
	int n = 0;
	if (tabs_now() - last > 90) {   /* (one that ended before it was seen would keep the two apart for ever) */
		g_ptr_array_set_size(starting, 0);
		g_array_set_size(found, 0);
	}
	last = tabs_now();
	for (GList *l = views; l; l = l->next) {
		Rest *r = rest_of(l->data);
		if (!r->started && !r->shared && webkit_web_view_is_loading(l->data)) {
			r->started = TRUE;
			one = l->data;
			n++;
		}
	}
	g_ptr_array_add(starting, n == 1 ? one : NULL);
	return G_SOURCE_REMOVE;
}

/* (WebKit says it before it starts one, and the tab begins to load right after it) */
static void on_page_starts(WebKitWebContext *c, gpointer unused)
{
	(void)c; (void)unused;
	g_idle_add_full(G_PRIORITY_HIGH, page_started, NULL, NULL);
}

static gint by_number(gconstpointer a, gconstpointer b) { return ((const Found *)a)->number - ((const Found *)b)->number; }

static void page_found(int pid)
{
	standstill_page(pid);
	g_autofree char *path = g_strdup_printf("/proc/%d/cmdline", pid), *s = NULL;
	gsize len = 0;
	if (!starting || !g_file_get_contents(path, &s, &len, NULL) || strlen(s) + 1 >= len)
		return;
	Found f = { pid, atoi(s + strlen(s) + 1) };
	if (!f.number || GPOINTER_TO_INT(g_hash_table_lookup(seen_pages, GINT_TO_POINTER(pid))) == f.number)
		return;
	g_hash_table_insert(seen_pages, GINT_TO_POINTER(pid), GINT_TO_POINTER(f.number));
	g_array_append_val(found, f);
	if (found->len != starting->len)
		return;
	g_array_sort(found, by_number);
	for (guint i = 0; i < found->len; i++) {
		WebKitWebView *v = g_ptr_array_index(starting, i);
		if (!v)
			continue;
		rest_of(v)->pid = g_array_index(found, Found, i).pid;
		g_debug("process %d: %s", rest_of(v)->pid, webkit_web_view_get_uri(v));
		if (rest_of(v)->written)
			standstill_written(rest_of(v)->pid);
	}
	g_array_set_size(found, 0);
	g_ptr_array_set_size(starting, 0);
}

/* The tab's process has ended (gone FALSE), or the tab is gone. */
static void page_ended(gpointer v, Rest *r, gboolean gone)
{
	guint i;
	if (g_ptr_array_find(starting, v, &i)) {
		if (gone)
			g_ptr_array_index(starting, i) = NULL;
		else
			g_ptr_array_remove_index(starting, i);
	}
	if (r) {
		if (r->pid && atomic_load(&standstill.written) == r->pid)
			standstill_written(0);
		r->started = r->written = r->going = r->restless = FALSE;
		r->away = 0;
		r->pid = r->number = 0;
	}
}

static void silent_look(Browser *b);
static void silent_over(WebKitWebView *v);
#include "giveway.h"
#include "noanswer.h"
#include "wholescreen.h"
#include "pageends.h"

/* ---- What the person typed: an address, or a search ---- */

static char *to_uri(const char *text)
{
	g_autofree char *t = g_strstrip(g_strdup(text));
	if (!*t)
		return g_strdup(START_PAGE);
	/* "https://..." or "about:...", but not "example.com:8080": a host and its port. */
	const char *scheme = g_uri_peek_scheme(t), *rest = scheme ? t + strlen(scheme) + 1 : NULL;
	if (rest && !strchr(t, ' ') && (g_str_has_prefix(rest, "//") || !g_ascii_isdigit(*rest)))
		return g_strdup(t);
	if (t[0] == '/' || t[0] == '~') {
		g_autofree char *path = t[0] == '~' ? g_build_filename(g_get_home_dir(), t + 1, NULL) : g_strdup(t);
		return g_filename_to_uri(path, NULL, NULL);
	}
	/* A dot and no spaces: a web address. Secure unless it says otherwise. */
	gboolean here = g_str_has_prefix(t, "localhost");
	if (!strchr(t, ' ') && (strchr(t, '.') || here))
		return g_strconcat(here ? "http://" : "https://", t, NULL);
	g_autofree char *q = g_uri_escape_string(t, NULL, TRUE);
	return g_strconcat(SEARCH, q, NULL);
}

/* ---- History and bookmarks: two small text files beside the browser's other data ---- */

enum { COL_TITLE, COL_URI, COL_SEEK, N_COLS };   /* COL_SEEK: both, as they are looked through */
static GtkListStore *visited;     /* the address box's suggestions, newest first */
static GPtrArray *marks;          /* bookmarks, "address<TAB>title", in the order made */
#define HISTORY_KEEP 2000
static gboolean bar_on;           /* marksbar.h */
#define MENU_MARKS 8              /* so many are in the menu itself at most, and MENU_LEAST however low the screen is; the others behind "All bookmarks" */
#define MENU_LEAST 3
static void marks_changed(void);  /* bookmarks.h */
static void icon_drop(const char *uri);   /* markicons.h, and the next */
static void icon_ask_soon(WebKitWebView *v);

static char *data_path(const char *name)
{
	return g_build_filename(g_get_user_data_dir(), "g4-browser", name, NULL);
}

static gboolean worth_keeping(const char *uri)
{
	return uri && (g_str_has_prefix(uri, "http://") || g_str_has_prefix(uri, "https://"));
}

static char *one_line(const char *s)
{
	char *t = g_strdup(s ? s : "");
	for (char *c = t; *c; c++)
		if (*c == '\t' || *c == '\n' || *c == '\r')
			*c = ' ';
	return t;
}

/* A page's title and address without capitals, once and for all: 2000 of them are looked through at every key in the address box.
 * (g_utf8_casefold() makes the same of plain ASCII, only slower.) */
static char *seekable(const char *title, const char *uri)
{
	g_autofree char *both = g_strconcat(title, "\n", uri, NULL);
	return g_str_is_ascii(both) ? g_ascii_strdown(both, -1) : g_utf8_casefold(both, -1);
}

/* A page that opened: to the top of the suggestions, once, and onto the end of the file. */
static void remember(const char *uri, const char *title)
{
	if (!worth_keeping(uri))
		return;
	g_autofree char *t = one_line(title && *title ? title : uri);
	GtkTreeIter it;
	int row = 0;
	for (gboolean ok = gtk_tree_model_get_iter_first(GTK_TREE_MODEL(visited), &it); ok;
	     ok = gtk_tree_model_iter_next(GTK_TREE_MODEL(visited), &it), row++) {
		g_autofree char *u = NULL, *was = NULL;
		gtk_tree_model_get(GTK_TREE_MODEL(visited), &it, COL_URI, &u, COL_TITLE, &was, -1);
		if (!g_strcmp0(u, uri)) {
			if (row == 0 && !g_strcmp0(was, t))
				return;           /* nothing new: the same page, its title unchanged */
			/* A title the page gave itself beats its address. */
			if (!strcmp(t, uri) && was && strcmp(was, uri)) {
				g_free(t);
				t = g_strdup(was);
			}
			gtk_list_store_remove(visited, &it);
			break;
		}
	}
	g_autofree char *seek = seekable(t, uri);
	gtk_list_store_insert_with_values(visited, NULL, 0, COL_TITLE, t, COL_URI, uri, COL_SEEK, seek, -1);
	g_autofree char *path = data_path("history.tsv");
	FILE *f = fopen(path, "a");
	if (f) {
		fprintf(f, "%s\t%s\n", uri, t);
		fclose(f);
	}
}

/* The pages of the last visit are on the disk soon after the next start, as when the file was written anew each time; no window waits for it. */
static gpointer history_to_disk(gpointer path)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd >= 0) {
		fdatasync(fd);
		close(fd);
	}
	g_free(path);
	return NULL;
}

static void load_history(void)
{
	visited = gtk_list_store_new(N_COLS, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
	g_autofree char *dir = g_build_filename(g_get_user_data_dir(), "g4-browser", NULL);
	g_mkdir_with_parents(dir, 0700);
	g_autofree char *path = data_path("history.tsv"), *text = NULL;
	gsize size;
	if (!g_file_get_contents(path, &text, &size, NULL))
		return;
	g_auto(GStrv) lines = g_strsplit(text, "\n", -1);
	g_autoptr(GHashTable) seen = g_hash_table_new(g_str_hash, g_str_equal);
	g_autoptr(GPtrArray) kept = g_ptr_array_new();
	/* The file is oldest first: take the newest visit to each address, up to the limit. */
	for (int i = (int)g_strv_length(lines) - 1; i >= 0 && kept->len < HISTORY_KEEP; i--) {
		char *tab = strchr(lines[i], '\t');
		if (!tab)
			continue;
		*tab = 0;
		if (!worth_keeping(lines[i]) || g_hash_table_contains(seen, lines[i]))
			continue;
		g_hash_table_add(seen, lines[i]);
		g_autofree char *seek = seekable(tab + 1, lines[i]);
		gtk_list_store_insert_with_values(visited, NULL, -1, COL_TITLE, tab + 1, COL_URI, lines[i], COL_SEEK, seek, -1);
		g_ptr_array_add(kept, lines[i]);
	}
	/* Written back without the repeats, oldest first, so the file stays small. Not at every start: that waits for the disk.
	 * But always when its end is torn (the power went while it was written): the next page would be joined to that line. */
	gboolean torn = size && (strlen(text) != size || text[size - 1] != '\n');
	if (!torn && g_strv_length(lines) < kept->len + 500) {
		g_thread_unref(g_thread_new("history", history_to_disk, g_strdup(path)));
		return;
	}
	GString *out = g_string_new(NULL);
	for (int i = (int)kept->len - 1; i >= 0; i--) {
		const char *u = kept->pdata[i];
		g_string_append_printf(out, "%s\t%s\n", u, u + strlen(u) + 1);
	}
	g_file_set_contents(path, out->str, out->len, NULL);
	g_string_free(out, TRUE);
}

static gboolean suggestion_matches(GtkEntryCompletion *c, const char *key, GtkTreeIter *it, gpointer data)
{
	(void)data;
	g_autofree char *seek = NULL;
	gtk_tree_model_get(gtk_entry_completion_get_model(c), it, COL_SEEK, &seek, -1);
	return seek && strstr(seek, key);
}

static void load_marks(void)
{
	marks = g_ptr_array_new_with_free_func(g_free);
	g_autofree char *path = data_path("bookmarks.tsv"), *text = NULL;
	if (!g_file_get_contents(path, &text, NULL, NULL))
		return;
	g_auto(GStrv) lines = g_strsplit(text, "\n", -1);
	for (int i = 0; lines[i]; i++)
		if (strchr(lines[i], '\t') && worth_keeping(lines[i]))
			g_ptr_array_add(marks, g_strdup(lines[i]));
}

static int mark_index(const char *uri)
{
	if (!uri)
		return -1;
	size_t n = strlen(uri);
	for (guint i = 0; i < marks->len; i++) {
		const char *line = marks->pdata[i];
		if (!strncmp(line, uri, n) && line[n] == '\t')
			return i;
	}
	return -1;
}

static gboolean save_marks(GError **err)
{
	GString *out = g_string_new(NULL);
	for (guint k = 0; k < marks->len; k++)
		g_string_append_printf(out, "%s\n", (char *)marks->pdata[k]);
	g_autofree char *path = data_path("bookmarks.tsv");
	gboolean good = g_file_set_contents(path, out->str, out->len, err);
	g_string_free(out, TRUE);
	marks_changed();
	return good;
}

/* The page in front: bookmarked if it wasn't, and not if it was. */
static void toggle_mark(Browser *b)
{
	WebKitWebView *v = current_view(b);
	const char *uri = v ? webkit_web_view_get_uri(v) : NULL;
	if (!worth_keeping(uri))
		return;
	int i = mark_index(uri);
	if (i >= 0) {
		icon_drop(uri);
		g_ptr_array_remove_index(marks, i);
	} else {
		icon_ask_soon(v);
		g_autofree char *title = one_line(webkit_web_view_get_title(v));
		g_ptr_array_add(marks, g_strdup_printf("%s\t%s", uri, *title ? title : uri));
	}
	save_marks(NULL);
}

/* ---- Per-site choices: the blocker off, the lighter version, and lightway.h's ---- */

static GKeyFile *sites;   /* [example.co.nz] blocking=false / lighter=true / light=true / reader=true */

static char *sites_path(void)
{
	return g_build_filename(g_get_user_config_dir(), "g4-browser", "sites.ini", NULL);
}

static void load_sites(void)
{
	sites = g_key_file_new();
	g_autofree char *path = sites_path();
	g_key_file_load_from_file(sites, path, G_KEY_FILE_KEEP_COMMENTS, NULL);
}

/* The site an address is part of: its registered name (shop.example.co.nz is
 * example.co.nz), so a choice also holds for the site's sign-in and checkout pages. */
static char *site_of(const char *uri)
{
	if (!uri || !(g_str_has_prefix(uri, "http://") || g_str_has_prefix(uri, "https://")))
		return NULL;
	g_autoptr(GUri) u = g_uri_parse(uri, G_URI_FLAGS_NONE, NULL);
	const char *host = u ? g_uri_get_host(u) : NULL;
	if (!host || !*host)
		return NULL;
	const char *base = soup_tld_get_base_domain(host, NULL);
	return g_ascii_strdown(base ? base : host, -1);
}

static gboolean site_says(const char *site, const char *key, gboolean otherwise)
{
	g_autoptr(GError) err = NULL;
	gboolean v = site ? g_key_file_get_boolean(sites, site, key, &err) : otherwise;
	return err ? otherwise : v;
}

static void site_set(const char *site, const char *key, gboolean value, gboolean otherwise)
{
	if (value == otherwise) {
		g_key_file_remove_key(sites, site, key, NULL);
		gsize n = 1;
		g_auto(GStrv) keys = g_key_file_get_keys(sites, site, &n, NULL);
		if (keys && n == 0)
			g_key_file_remove_group(sites, site, NULL);
	} else {
		g_key_file_set_boolean(sites, site, key, value);
	}
	g_autofree char *path = sites_path(), *dir = g_path_get_dirname(path);
	g_mkdir_with_parents(dir, 0700);
	g_key_file_save_to_file(sites, path, NULL);
}

/* A tab's blocker on or off: its own content manager, with the lists or without. */
static void set_blocking(WebKitWebView *v, gboolean on)
{
	if (GPOINTER_TO_INT(g_object_get_data(G_OBJECT(v), "blocking")) == on)
		return;
	WebKitUserContentManager *ucm = webkit_web_view_get_user_content_manager(v);
	if (on)
		for (guint i = 0; i < filters->len; i++)
			webkit_user_content_manager_add_filter(ucm, filters->pdata[i]);
	else
		webkit_user_content_manager_remove_all_filters(ucm);
	g_object_set_data(G_OBJECT(v), "blocking", GINT_TO_POINTER(on));
}

static gboolean load_again(gpointer data)
{
	WebKitWebView *v = data;
	const char *uri = g_object_get_data(G_OBJECT(v), "load-again");
	if (uri)
		webkit_web_view_load_uri(v, uri);
	g_object_set_data(G_OBJECT(v), "load-again", NULL);
	g_object_unref(v);
	return G_SOURCE_REMOVE;
}

/* The site's choices for a tab about to show it. A page already on its way with the
 * other User-Agent is asked for again (not a form's reply: that would send it twice). */
static gboolean reading(const char *uri);
static WebKitSettings *reader_settings;

static void apply_site(WebKitWebView *v, const char *uri, gboolean asked_already)
{
	if (reading(uri)) {   /* Reader's own page: scripts off, whatever the site's choices */
		if (webkit_web_view_get_settings(v) != reader_settings)
			webkit_web_view_set_settings(v, reader_settings);
		set_blocking(v, TRUE);
		return;
	}
	g_autofree char *site = site_of(uri);
	set_blocking(v, site_says(site, "blocking", TRUE));
	WebKitSettings *want = site_says(site, "lighter", FALSE) ? lighter : settings;
	if (webkit_web_view_get_settings(v) == want)
		return;
	webkit_web_view_set_settings(v, want);
	if (asked_already && uri && g_strcmp0(uri, g_object_get_data(G_OBJECT(v), "posted"))) {
		g_object_set_data_full(G_OBJECT(v), "load-again", g_strdup(uri), g_free);
		g_idle_add(load_again, g_object_ref(v));
	}
}

static void load_as_it_is(WebKitWebView *v, const char *uri)
{
	g_object_set_data(G_OBJECT(v), "first-page", NULL);   /* (this one instead) */
	g_debug("begins to load: %s", uri);
	tab_begins(v);
	look_show(v, uri);
	apply_site(v, uri, FALSE);
	webkit_web_view_load_uri(v, uri);
}

static char *light_way(const char *uri, const char *from);
static void load_full(WebKitWebView *v, const char *uri);

/* An address that somebody typed or chose, or a tab's first: opened as its site's choices say. */
static void load_in(WebKitWebView *v, const char *uri)
{
	g_autofree char *from = g_object_steal_data(G_OBJECT(v), "opened-from");
	if (g_object_steal_data(G_OBJECT(v), "first-full")) {
		load_full(v, uri);
		return;
	}
	g_autofree char *asked = g_strdup(uri), *way = light_way(uri, from);
	gboolean light = way && !reading(way);
	g_object_set_data(G_OBJECT(v), "full", NULL);
	load_as_it_is(v, way ? way : asked);
	g_object_set_data_full(G_OBJECT(v), "instead-of", light ? g_steal_pointer(&asked) : NULL, g_free);
}

/* ---- Reader: the article alone, with none of the page's scripts ---- */

/* g4-reader:https://example.com/story is Reader's page for that story (reader.c finds the
 * article). Its text comes from the page's own HTML, as the server sent it, kept when the
 * page was loaded; or, opened on a link, fetched here: the page's scripts never run. */
#define READER "g4-reader:"
#define KEEP_PAGES 4                      /* readable pages whose HTML is kept, the latest */
static SoupSession *fetcher;
static GHashTable *kept;                  /* address -> GBytes */
static GQueue kept_order = G_QUEUE_INIT;

static gboolean reading(const char *uri)
{
	return uri && g_str_has_prefix(uri, READER);
}

static char *page_key(const char *uri)   /* an address without its #part */
{
	const char *hash = strchr(uri, '#');
	return hash ? g_strndup(uri, hash - uri) : g_strdup(uri);
}

static void keep_page(const char *uri, GBytes *html)
{
	char *key = page_key(uri);
	if (g_hash_table_contains(kept, key)) {
		g_free(key);
		return;
	}
	g_hash_table_insert(kept, key, g_bytes_ref(html));
	g_queue_push_tail(&kept_order, key);
	while (g_queue_get_length(&kept_order) > KEEP_PAGES)
		g_hash_table_remove(kept, g_queue_pop_head(&kept_order));
}

/* Light or dark, as the person chose in Settings (_G4_APPEARANCE on the root window,
 * "dark accent=... mode=..."); GTK's own preference elsewhere. */
static gboolean appearance_dark(void)
{
	GdkAtom type;
	gint format, len = 0;
	guchar *data = NULL;
	if (gdk_property_get(gdk_get_default_root_window(), gdk_atom_intern_static_string("_G4_APPEARANCE"),
			     GDK_NONE, 0, 64, FALSE, &type, &format, &len, &data) && data) {
		gboolean dark = len >= 4 && !strncmp((const char *)data, "dark", 4);
		g_free(data);
		return dark;
	}
	gboolean prefer = FALSE;
	g_object_get(gtk_settings_get_default(), "gtk-application-prefer-dark-theme", &prefer, NULL);
	return prefer;
}

/* In Dark, websites that have a dark version are asked for it. WebKit goes by this setting of GTK's, or by a theme
 * whose name ends in "-dark"; ours is G4-Appearance-1, light or dark. (g4-settingsd sets the word on the root window
 * before GTK hears of the change.) Someone who chose another theme keeps theirs as it is.
 *
 * The setting is for WebKit alone: GTK would read its whole theme again, a few hundred milliseconds on a G4, and that's
 * dark already. So GTK's own part of the change is left out. */
static void follow_appearance(void)
{
	GtkSettings *s = gtk_settings_get_default();
	g_autofree char *theme = NULL;
	gboolean now = FALSE, dark = appearance_dark();
	g_object_get(s, "gtk-theme-name", &theme, "gtk-application-prefer-dark-theme", &now, NULL);
	if (now == dark || !theme || g_ascii_strncasecmp(theme, "G4", 2))
		return;
	GObjectClass *k = G_OBJECT_GET_CLASS(s);
	void (*act)(GObject *, GParamSpec *) = k->notify;
	k->notify = NULL;
	g_object_set(s, "gtk-application-prefer-dark-theme", dark, NULL);
	k->notify = act;
}

/* -- Whether to offer Reader: a quick look at each page's HTML, away from the window -- */

typedef struct {
	WebKitWebView *v;
	char *uri;
	GBytes *html;
} Look;

static void look_free(Look *l)
{
	g_object_unref(l->v);
	g_free(l->uri);
	if (l->html)
		g_bytes_unref(l->html);
	g_free(l);
}

static void look_thread(GTask *t, gpointer src, gpointer data, GCancellable *c)
{
	(void)src; (void)c;
	Look *l = data;
	gsize n;
	const char *html = g_bytes_get_data(l->html, &n);
	g_task_return_boolean(t, reader_probably_article(html, n, l->uri));
}

static void article_came(WebKitWebView *v, const char *uri);

static void on_looked(GObject *src, GAsyncResult *res, gpointer data)
{
	(void)src; (void)data;
	Look *l = g_task_get_task_data(G_TASK(res));
	gboolean yes = g_task_propagate_boolean(G_TASK(res), NULL);
	if (yes)
		keep_page(l->uri, l->html);
	if (!g_strcmp0(webkit_web_view_get_uri(l->v), l->uri)) {
		g_object_set_data(G_OBJECT(l->v), "readable", GINT_TO_POINTER(yes));
		Browser *b = g_object_get_data(G_OBJECT(l->v), "browser");
		if (b && l->v == current_view(b))
			update_chrome(b);
		if (yes)
			article_came(l->v, l->uri);
	}
}

static void on_page_html(GObject *res_obj, GAsyncResult *res, gpointer data)
{
	Look *l = data;
	gsize n = 0;
	guchar *bytes = webkit_web_resource_get_data_finish(WEBKIT_WEB_RESOURCE(res_obj), res, &n, NULL);
	if (!bytes || n > 8 * 1024 * 1024) {
		g_free(bytes);
		look_free(l);
		return;
	}
	l->html = g_bytes_new_take(bytes, n);
	GTask *t = g_task_new(NULL, NULL, on_looked, NULL);
	g_task_set_task_data(t, l, (GDestroyNotify)look_free);
	g_task_run_in_thread(t, look_thread);
	g_object_unref(t);
}

/* The page's HTML, once it has all come (which, on a heavy page, is long before its
 * scripts and pictures are done: Reader can be chosen before they've cost much). */
static void look_at(WebKitWebView *v, WebKitWebResource *r)
{
	const char *uri = webkit_web_view_get_uri(v);
	WebKitURIResponse *resp = webkit_web_resource_get_response(r);
	const char *mime = resp ? webkit_uri_response_get_mime_type(resp) : NULL;
	if (!uri || !(g_str_has_prefix(uri, "http://") || g_str_has_prefix(uri, "https://")) ||
	    (mime && !strstr(mime, "html")) || !g_strcmp0(g_object_get_data(G_OBJECT(v), "looked"), uri))
		return;
	g_object_set_data_full(G_OBJECT(v), "looked", g_strdup(uri), g_free);
	Look *l = g_new0(Look, 1);
	l->v = g_object_ref(v);
	l->uri = g_strdup(uri);
	webkit_web_resource_get_data(r, NULL, on_page_html, l);
}

static void on_page_finished(WebKitWebResource *r, WebKitWebView *v)
{
	look_at(v, r);
}

/* -- Reader's pages -- */

typedef struct {
	WebKitURISchemeRequest *req;
	char *uri;
	GBytes *html;
	SoupMessage *msg;
	gboolean dark;
	char *always;     /* the site, if all its articles open in Reader (lightway.h) */
	gboolean none;    /* there's no article on it */
} Read;

static void read_free(Read *r)
{
	g_object_unref(r->req);
	g_free(r->uri);
	if (r->html)
		g_bytes_unref(r->html);
	if (r->msg)
		g_object_unref(r->msg);
	g_free(r->always);
	g_free(r);
}

static void extract_thread(GTask *t, gpointer src, gpointer data, GCancellable *c)
{
	(void)src; (void)c;
	Read *r = data;
	gsize n = 0;
	const char *html = r->html ? g_bytes_get_data(r->html, &n) : NULL;
	ReaderArticle *a = n ? reader_extract(html, n, r->uri) : NULL;
	g_autofree char *never_again = g_strconcat(READER "full:", r->uri, NULL);
	r->none = !a || !a->body || (r->always && !reader_probably_article(html, n, r->uri));
	g_task_return_pointer(t, reader_page(a, r->uri, r->dark, r->always, never_again), g_free);
	reader_article_free(a);
}

static void load_soon(WebKitWebView *v, const char *uri, gboolean full);
static void no_article(const char *uri);

static void on_extracted(GObject *src, GAsyncResult *res, gpointer data)
{
	(void)src; (void)data;
	Read *r = g_task_get_task_data(G_TASK(res));
	char *page = g_task_propagate_pointer(G_TASK(res), NULL);
	WebKitWebView *v = webkit_uri_scheme_request_get_web_view(r->req);
	const char *asked = webkit_uri_scheme_request_get_uri(r->req);
	if (r->always && r->none && v && !g_strcmp0(webkit_web_view_get_uri(v), asked)) {      /* nobody asked for Reader: the page itself */
		g_autoptr(GError) e = g_error_new_literal(WEBKIT_NETWORK_ERROR, WEBKIT_NETWORK_ERROR_CANCELLED, "There's no article on this page.");
		no_article(asked + strlen(READER));
		load_soon(v, asked + strlen(READER), TRUE);
		webkit_uri_scheme_request_finish_error(r->req, e);
		g_free(page);
		return;
	}
	if (v)
		g_object_set_data_full(G_OBJECT(v), "original", page_key(r->uri), g_free);
	gsize n = strlen(page);
	g_autoptr(GInputStream) in = g_memory_input_stream_new_from_data(page, n, g_free);
	webkit_uri_scheme_request_finish(r->req, in, n, "text/html");
}

static void extract(Read *r)
{
	GTask *t = g_task_new(NULL, NULL, on_extracted, NULL);
	g_task_set_task_data(t, r, (GDestroyNotify)read_free);
	g_task_run_in_thread(t, extract_thread);
	g_object_unref(t);
}

static void on_fetched(GObject *src, GAsyncResult *res, gpointer data)
{
	Read *r = data;
	GBytes *body = soup_session_send_and_read_finish(SOUP_SESSION(src), res, NULL);
	if (body && SOUP_STATUS_IS_SUCCESSFUL(soup_message_get_status(r->msg))) {
		g_free(r->uri);
		r->uri = g_uri_to_string(soup_message_get_uri(r->msg));   /* where it ended up */
		r->html = body;
	} else if (body) {
		g_bytes_unref(body);
	}
	extract(r);
}

/* A page not loaded: asked for here, as the browser would (its User-Agent for the site,
 * the person's cookies for it, so a site they're signed in to sends what it sends them). */
static void on_cookies(GObject *src, GAsyncResult *res, gpointer data)
{
	Read *r = data;
	GList *cookies = webkit_cookie_manager_get_cookies_finish(WEBKIT_COOKIE_MANAGER(src), res, NULL);
	r->msg = soup_message_new("GET", r->uri);
	if (!r->msg) {
		g_list_free_full(cookies, (GDestroyNotify)soup_cookie_free);
		extract(r);
		return;
	}
	SoupMessageHeaders *h = soup_message_get_request_headers(r->msg);
	g_autofree char *site = site_of(r->uri);
	soup_message_headers_replace(h, "User-Agent", webkit_settings_get_user_agent(
		site_says(site, "lighter", FALSE) ? lighter : settings));
	soup_message_headers_replace(h, "Accept", "text/html,application/xhtml+xml");
	if (cookies) {
		GSList *list = NULL;   /* (WebKit gives a GList, libsoup wants a GSList) */
		for (GList *l = g_list_last(cookies); l; l = l->prev)
			list = g_slist_prepend(list, l->data);
		g_autofree char *c = soup_cookies_to_cookie_header(list);
		soup_message_headers_replace(h, "Cookie", c);
		g_slist_free(list);
		g_list_free_full(cookies, (GDestroyNotify)soup_cookie_free);
	}
	soup_session_send_and_read_async(fetcher, r->msg, G_PRIORITY_DEFAULT, NULL, on_fetched, r);
}

static void on_reader_request(WebKitURISchemeRequest *req, gpointer data)
{
	(void)data;
	Read *r = g_new0(Read, 1);
	r->req = g_object_ref(req);
	r->uri = page_key(webkit_uri_scheme_request_get_uri(req) + strlen(READER));
	r->dark = appearance_dark();
	g_autofree char *site = site_of(r->uri);
	r->always = site_says(site, "reader", FALSE) ? g_steal_pointer(&site) : NULL;
	if (!g_str_has_prefix(r->uri, "http://") && !g_str_has_prefix(r->uri, "https://")) {
		extract(r);
		return;
	}
	GBytes *html = g_hash_table_lookup(kept, r->uri);
	if (html) {
		r->html = g_bytes_ref(html);
		extract(r);
		return;
	}
	if (!fetcher)
		fetcher = soup_session_new_with_options("timeout", 40, NULL);
	webkit_cookie_manager_get_cookies(cookie_manager, r->uri, NULL, on_cookies, r);
}

/* Reader on, or off again (back to the page, kept for Back, or loaded again). */
static void toggle_reader(Browser *b)
{
	WebKitWebView *v = current_view(b);
	const char *uri = v ? webkit_web_view_get_uri(v) : NULL;
	if (!uri)
		return;
	if (reading(uri)) {
		const char *page = uri + strlen(READER);
		WebKitBackForwardListItem *back = webkit_back_forward_list_get_back_item(webkit_web_view_get_back_forward_list(v));
		if (back && !g_strcmp0(webkit_back_forward_list_item_get_uri(back), page))
			webkit_web_view_go_back(v);
		else
			load_full(v, page);
		return;
	}
	if (!g_object_get_data(G_OBJECT(v), "readable"))
		return;
	g_autofree char *r = g_strconcat(READER, uri, NULL);
	load_in(v, r);
}

static void on_reader_icon(GtkEntry *e, GtkEntryIconPosition pos, GdkEvent *ev, Browser *b)
{
	(void)e; (void)ev;
	if (pos == GTK_ENTRY_ICON_PRIMARY)
		toggle_reader(b);
}

/* "Open Link in Reader": the story without ever loading its page. */
static void on_open_in_reader(GSimpleAction *act, GVariant *param, Browser *b)
{
	(void)act;
	g_autofree char *r = g_strconcat(READER, g_variant_get_string(param, NULL), NULL);
	new_tab(b, r, NULL, TRUE);
}

#include "markicons.h"
#include "lightway.h"
#include "lastlook.h"

/* (WebKitGTK 4.1 gives the event too; 6.0 doesn't. Without it here the event is taken for what's under the
 * pointer, and every right-click ends the Browser.) */
static gboolean on_context_menu(WebKitWebView *v, WebKitContextMenu *menu, GdkEvent *ev, WebKitHitTestResult *hit, Browser *b)
{
	(void)v;
	(void)ev;
	const char *link = webkit_hit_test_result_context_is_link(hit) ? webkit_hit_test_result_get_link_uri(hit) : NULL;
	if (!link || !(g_str_has_prefix(link, "http://") || g_str_has_prefix(link, "https://")))
		return FALSE;
	GAction *act = g_object_get_data(G_OBJECT(b->window), "open-in-reader");
	webkit_context_menu_insert(menu, webkit_context_menu_item_new_from_gaction(act, "Open Link in Reader",
				   g_variant_new_string(link)), 1);
	return FALSE;
}

/* ---- Keeping the window in step with the current tab ---- */

/* ---- Videos in mpv ---- */

/* Pages whose video g4-watch (yt-dlp and mpv, through XVideo) plays more
 * smoothly than the page itself can on a G4. */
static gboolean video_page(const char *uri)
{
	if (!uri || !g_str_has_prefix(uri, "http"))
		return FALSE;
	g_autoptr(GUri) u = g_uri_parse(uri, G_URI_FLAGS_NONE, NULL);
	const char *host = u ? g_uri_get_host(u) : NULL, *path = u ? g_uri_get_path(u) : NULL;
	if (!host || !path)
		return FALSE;
	if (g_str_has_prefix(host, "www."))
		host += 4;
	else if (g_str_has_prefix(host, "m."))
		host += 2;
	if (!strcmp(host, "youtube.com"))
		return g_str_has_prefix(path, "/watch") || g_str_has_prefix(path, "/shorts/");
	if (!strcmp(host, "youtu.be"))
		return path[0] == '/' && path[1];
	if (!strcmp(host, "vimeo.com"))
		return path[0] == '/' && g_ascii_isdigit(path[1]);
	if (!strcmp(host, "dailymotion.com"))
		return g_str_has_prefix(path, "/video/");
	return FALSE;
}

static void watch_in_mpv(Browser *b)
{
	WebKitWebView *v = current_view(b);
	const char *uri = v ? webkit_web_view_get_uri(v) : NULL;
	if (!uri || !g_str_has_prefix(uri, "http"))
		return;
	/* The page's own player stops, or both would play. */
	webkit_web_view_evaluate_javascript(v, "document.querySelectorAll('video').forEach(e => e.pause())", -1,
					    NULL, NULL, NULL, NULL, NULL);
	char *argv[] = {"g4-watch", (char *)uri, NULL};
	g_autoptr(GError) err = NULL;
	if (!g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, &err))
		g_warning("g4-watch: %s", err->message);
}
static void on_watch(GtkWidget *w, Browser *b) { (void)w; watch_in_mpv(b); }

/* Called for every step of a page's progress: only what's different is set. (GTK lays the whole window out
 * again for a new picture on a button, even the same one.) */
static void update_chrome(Browser *b)
{
	WebKitWebView *v = current_view(b);
	if (!v)
		return;
	const char *uri = webkit_web_view_get_uri(v);
	gboolean in_reader = reading(uri);
	const char *shown = in_reader ? uri + strlen(READER) : uri;
	if (!gtk_widget_has_focus(GTK_WIDGET(b->address)))
		gtk_entry_set_text(b->address, shown && !own_page(shown) ? shown : "");
	/* Reader's button, where the page looks like an article (lit while Reader shows it). */
	int reader = in_reader ? 2 : g_object_get_data(G_OBJECT(v), "readable") ? 1 : 0;
	if (reader != b->reader_shows) {
		b->reader_shows = reader;
		gtk_entry_set_icon_from_icon_name(b->address, GTK_ENTRY_ICON_PRIMARY, reader ? "format-justify-left-symbolic" : NULL);
		if (reader)
			gtk_entry_set_icon_tooltip_text(b->address, GTK_ENTRY_ICON_PRIMARY,
				in_reader ? "Leave Reader (Ctrl+Shift+R)" : "Reader: just the article, without the page's scripts (Ctrl+Shift+R)");
		GtkStyleContext *sc = gtk_widget_get_style_context(GTK_WIDGET(b->address));
		if (in_reader)
			gtk_style_context_add_class(sc, "reading");
		else
			gtk_style_context_remove_class(sc, "reading");
	}
	gtk_widget_set_sensitive(GTK_WIDGET(b->back), webkit_web_view_can_go_back(v));
	gtk_widget_set_sensitive(GTK_WIDGET(b->forward), webkit_web_view_can_go_forward(v));
	gboolean loading = webkit_web_view_is_loading(v);
	if (b->reload_shows != 1 + loading) {
		b->reload_shows = 1 + loading;
		gtk_button_set_image(b->reload, gtk_image_new_from_icon_name(
			loading ? "process-stop-symbolic" : "view-refresh-symbolic", GTK_ICON_SIZE_BUTTON));
	}
	double p = webkit_web_view_get_estimated_load_progress(v);
	gtk_entry_set_progress_fraction(b->address, loading && p < 1.0 ? p : 0.0);
	const char *title = webkit_web_view_get_title(v);
	if (!title || !*title)
		title = "Browser";
	if (g_strcmp0(title, gtk_window_get_title(GTK_WINDOW(b->window))))
		gtk_window_set_title(GTK_WINDOW(b->window), title);
	gtk_widget_set_visible(b->watch, video_page(uri));
}

static void tab_title(WebKitWebView *v)
{
	GtkWidget *label = g_object_get_data(G_OBJECT(v), "label");
	const char *t = webkit_web_view_get_title(v);
	const char *u = webkit_web_view_get_uri(v);
	const char *text = t && *t ? t : u && !own_page(u) ? u : "New tab";
	if (strcmp(text, gtk_label_get_text(GTK_LABEL(label)))) {   /* (setting it lays the window out again) */
		gtk_label_set_text(GTK_LABEL(label), text);
		gtk_widget_set_tooltip_text(label, t);
	}
}

static void on_view_changed(WebKitWebView *v, GParamSpec *pspec, Browser *b)
{
	if (tab_changed(v, pspec ? g_param_spec_get_name(pspec) : NULL))
		return;
	/* The title comes after the page has loaded, as often as not. */
	if (pspec && !strcmp(g_param_spec_get_name(pspec), "title")) {
		const char *t = webkit_web_view_get_title(v);
		if (t && *t)
			remember(webkit_web_view_get_uri(v), t);
	}
	tab_title(v);
	if (v == current_view(b))
		update_chrome(b);
}

static void on_load_changed(WebKitWebView *v, WebKitLoadEvent ev, Browser *b)
{
	/* Kept for on_crashed(): a page that crashes early leaves the view without an address. */
	const char *uri = webkit_web_view_get_uri(v);
	if (ev != WEBKIT_LOAD_FINISHED && uri && *uri)
		g_object_set_data_full(G_OBJECT(v), "wanted", g_strdup(uri), g_free);
	if (ev != WEBKIT_LOAD_FINISHED)
		apply_site(v, uri, ev != WEBKIT_LOAD_COMMITTED);
	if (ev == WEBKIT_LOAD_STARTED) {
		g_object_set_data(G_OBJECT(v), "readable", NULL);
		g_object_set_data(G_OBJECT(v), "there-before", g_object_steal_data(G_OBJECT(v), "goes-back"));
		rest_of(v)->begun = g_get_monotonic_time() / G_USEC_PER_SEC;
	}
	if (ev == WEBKIT_LOAD_COMMITTED) {
		whole_arrived(v, reading(uri) ? uri + strlen(READER) : uri, b);
		written_in(v, FALSE);
		silent_over(v);   /* (another process perhaps, and what the last one was asked has no answer) */
		g_object_set_data(G_OBJECT(v), "instead-of", NULL);
		if (v == current_view(b))
			offer_look(b);
	}
	WebKitWebResource *page = ev == WEBKIT_LOAD_COMMITTED || ev == WEBKIT_LOAD_FINISHED ?
		webkit_web_view_get_main_resource(v) : NULL;
	if (page && ev == WEBKIT_LOAD_COMMITTED)
		g_signal_connect_object(page, "finished", G_CALLBACK(on_page_finished), v, 0);
	else if (page)
		look_at(v, page);   /* (if it had all come before the signal was connected) */
	if (ev == WEBKIT_LOAD_FINISHED)
		remember(uri, webkit_web_view_get_title(v));
	tab_loads(v, ev);
	look_tells(v, ev);
	icon_tells(v, ev, uri);
	if (v == current_view(b))
		update_chrome(b);
}

static gboolean on_chrome_soon(gpointer b)
{
	((Browser *)b)->chrome_soon = 0;
	update_chrome(b);
	silent_front(b);
	offer_look(b);
	if (current_view(b)) {
		look_late(current_view(b));
		if (looks_on && !webkit_web_view_is_loading(current_view(b)))
			look_keep_soon(current_view(b));
	}
	return G_SOURCE_REMOVE;
}

static void on_switch_page(GtkNotebook *nb, GtkWidget *page, guint n, Browser *b)
{
	(void)nb; (void)n;
	WebKitWebView *before = current_view(b);
	if (b->whole && GTK_WIDGET(b->whole) != page)
		whole_leave(b);
	if (before && GTK_WIDGET(before) != page && !gtk_widget_in_destruction(GTK_WIDGET(before)))
		tab_left(before);
	tab_shown(WEBKIT_WEB_VIEW(page));
	give_way_soon();
	if (!b->chrome_soon)
		b->chrome_soon = g_idle_add(on_chrome_soon, b);
}

/* A new window's first pages wait until it has been drawn: starting them starts three more processes, which on one processor
 * kept the window itself, and its address box, from showing. */
static gboolean first_pages(gpointer data)
{
	Browser *b = data;
	b->first_pages = 0;
	b->drawn = TRUE;
	for (int i = 0; i < gtk_notebook_get_n_pages(b->tabs); i++) {
		WebKitWebView *v = WEBKIT_WEB_VIEW(gtk_notebook_get_nth_page(b->tabs, i));
		g_autofree char *uri = g_strdup(g_object_get_data(G_OBJECT(v), "first-page"));
		if (uri && v == current_view(b))
			load_in(v, uri);
		else if (uri)
			tab_waits(v);
	}
	return G_SOURCE_REMOVE;
}

static gboolean on_window_drawn(GtkWidget *w, cairo_t *cr, Browser *b)
{
	(void)cr;
	g_signal_handlers_disconnect_by_func(w, on_window_drawn, b);
	g_clear_handle_id(&b->first_pages, g_source_remove);
	if (!b->drawn)
		b->first_pages = g_idle_add(first_pages, b);   /* after this picture is on the screen */
	return FALSE;
}

/* Closed before there was time for it: there's nothing left to bring up to date. */
static void on_window_gone(GtkWidget *w, Browser *b)
{
	(void)w;
	g_clear_handle_id(&b->first_pages, g_source_remove);
	g_clear_handle_id(&b->silent_soon, g_source_remove);
	g_clear_handle_id(&b->whole_late, g_source_remove);
	notice_goes(b);
	pointer_stays(b);
	b->whole = NULL;
	g_clear_pointer(&b->offer_site, g_free);
	b->offer_bar = NULL;
	g_signal_handlers_disconnect_by_func(b->tabs, on_switch_page, b);
	g_clear_handle_id(&b->chrome_soon, g_source_remove);
}

/* ---- Pages that open pages, downloads, and certificate trouble ---- */

static GtkWidget *on_create(WebKitWebView *v, WebKitNavigationAction *action, Browser *b)
{
	(void)action;
	return GTK_WIDGET(new_tab(b, NULL, v, TRUE));
}

static void on_close_request(WebKitWebView *v, Browser *b)
{
	int n = gtk_notebook_page_num(b->tabs, GTK_WIDGET(v));
	if (n >= 0)
		gtk_notebook_remove_page(b->tabs, n);
	if (gtk_notebook_get_n_pages(b->tabs) == 0)
		gtk_widget_destroy(GTK_WIDGET(b->window));
}

/* A page of the browser's own, where one could not be shown. again: the words of the link to it, or NULL. */
static void notice(WebKitWebView *v, const char *uri, const char *title, const char *colour,
		   const char *heading, const char *text, const char *again)
{
	g_autofree char *page = g_markup_printf_escaped(
		"<!DOCTYPE html><meta charset=utf-8><title>%s</title>"
		"<style>:root{color-scheme:light dark}body{font:15px DejaVu Sans,sans-serif;background:#f5f5f7;color:#1d1d1f;"
		"max-width:36em;margin:4em auto}h1{color:%s;font-size:1.4em}a{color:#0066d6}"
		"@media(prefers-color-scheme:dark){body{background:#1e1e20;color:#e5e5e7}a{color:#6cb2ff}}</style>"
		"<h1>%s</h1><p>%s</p>", title, colour, heading, text);
	g_autofree char *link = again ? g_markup_printf_escaped("<p><a href=\"%s\">%s</a></p>", uri, again) : NULL;
	g_autofree char *html = g_strconcat(page, link, NULL);
	rest_of(v)->ours_next = TRUE;
	webkit_web_view_load_alternate_html(v, html, uri, NULL);
}

static gboolean on_tls_error(WebKitWebView *v, char *uri, GTlsCertificate *cert,
			     GTlsCertificateFlags errors, Browser *b)
{
	(void)cert; (void)b;
	look_end(v);
	if (light_missing(v))
		return TRUE;
	g_autoptr(GUri) parsed = g_uri_parse(uri, G_URI_FLAGS_NONE, NULL);
	const char *host = parsed && g_uri_get_host(parsed) ? g_uri_get_host(parsed) : uri;
	const char *why =
		errors & G_TLS_CERTIFICATE_EXPIRED ? "Its certificate has expired." :
		errors & G_TLS_CERTIFICATE_BAD_IDENTITY ? "Its certificate is for a different site." :
		errors & G_TLS_CERTIFICATE_UNKNOWN_CA ? "Its certificate isn't from an authority this computer trusts." :
		errors & G_TLS_CERTIFICATE_NOT_ACTIVATED ? "Its certificate isn't valid yet (is the clock right?)." :
		"Its certificate didn't check out.";
	g_autofree char *heading = g_strdup_printf("This connection to %s isn't safe", host);
	g_autofree char *text = g_strconcat(why, " Someone could be pretending to be the site, "
					    "so G4 Linux's browser stopped here.", NULL);
	notice(v, uri, "Not a safe connection", "#e03a3e", heading, text, NULL);
	return TRUE;
}

static gboolean on_load_failed(WebKitWebView *v, WebKitLoadEvent ev, char *uri, GError *err, Browser *b)
{
	(void)ev; (void)b;
	/* Stopped, turned into a download, or a film or song: nothing went wrong. */
	if (g_error_matches(err, WEBKIT_NETWORK_ERROR, WEBKIT_NETWORK_ERROR_CANCELLED) ||
	    g_error_matches(err, WEBKIT_POLICY_ERROR, WEBKIT_POLICY_ERROR_FRAME_LOAD_INTERRUPTED_BY_POLICY_CHANGE) ||
	    g_error_matches(err, WEBKIT_PLUGIN_ERROR, WEBKIT_PLUGIN_ERROR_WILL_HANDLE_LOAD))
		return FALSE;
	if (light_missing(v))
		return TRUE;
	look_failed(v);
	gboolean online = g_network_monitor_get_network_available(g_network_monitor_get_default());
	notice(v, uri, "This page didn't open", "inherit", "This page didn't open", online ? err->message :
	       "This computer isn't online. Choose a network from the Wi-Fi menu in the menu bar.", "Try Again");
	return TRUE;
}

/* What the person is told of it, once by a notice and after that in the settings. */
#define CRASH_WORDS "A page stopped working and was opened again"
static const char *compiler_told(gboolean stays_off)
{
	return stays_off ? "It's the second time in a week, so JavaScript is no longer turned into fast code until the next update of the Browser's engine." :
	                   "In case turning JavaScript into fast code was the reason, that's off until you open the Browser again.";
}

/* (once it's known how the page's process ended: it may have been taken back by then) */
static gboolean compiler_tell(gpointer off)
{
	if (compiler.rests) {
		const char *argv[] = {"notify-send", "-i", "dialog-information", CRASH_WORDS, compiler_told(off != NULL), NULL};
		g_spawn_async(NULL, (char **)argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL);
	}
	return G_SOURCE_REMOVE;
}

/* A page's process crashed. With JavaScript's compiler on it may have been that: then the page is opened once more, without
 * it (compiler.h), and TRUE is the answer. */
static gboolean without_compiler(WebKitWebView *v, const char *uri)
{
	Rest *r = rest_of(v);
	gint64 now = g_get_monotonic_time() / G_USEC_PER_SEC;
	g_autofree char *path = settings_path();
	if (r->plain) {
		if (now - r->plain < 120 && compiler.rests) {   /* the same page again, without it: so that wasn't it */
			compiler_cleared(path);
			apply_jit(jit_wanted());
			settings_show();
		}
		r->plain = 0;
		return FALSE;
	}
	if (compiler.rests ? r->begun > compiler.crashed : !compiler.on)   /* (while it rests: only a page from before that can have had it) */
		return FALSE;
	gboolean off = compiler_crashed(path, g_get_real_time() / G_USEC_PER_SEC, now) == COMPILER_STAYS_OFF;
	apply_jit(jit_wanted());
	settings_show();
	r->plain = now;
	static gint64 told;
	if (now - told > COMPILER_SAME)
		g_timeout_add(ENDS_WAIT + 1000, compiler_tell, GINT_TO_POINTER(off));
	told = now;
	webkit_web_view_load_uri(v, uri);
	return TRUE;
}

/* The page's own process died, or somebody stopped it (noanswer.h): say so, rather than leave a blank window. */
static void on_crashed(WebKitWebView *v, WebKitWebProcessTerminationReason why, Browser *b)
{
	if (v == b->whole)
		whole_over(b);
	look_gone(v);
	page_ended(v, rest_of(v), FALSE);
	silent_over(v);
	if (why == WEBKIT_WEB_PROCESS_TERMINATED_BY_API && rest_of(v)->asleep)
		return;
	/* (standstill.h ends the largest page when it's needed, or the kernel does, and WebKit calls that a crash) */
	gboolean ours = standstill_ended(), kernels = g4_pages_out_of_memory(), memory = ours || kernels || why == WEBKIT_WEB_PROCESS_EXCEEDED_MEMORY_LIMIT;
	PageEnd *end = why != WEBKIT_WEB_PROCESS_TERMINATED_BY_API ? ends_note(v, why, ours, kernels) : NULL;
	if (why == WEBKIT_WEB_PROCESS_CRASHED && !memory)
		kept_crashed(g_getenv("WEBKIT_SCRIPT_CACHE_DIR"), rest_of(v)->begun, g_get_monotonic_time() / G_USEC_PER_SEC);
	const char *now = webkit_web_view_get_uri(v), *wanted = g_object_get_data(G_OBJECT(v), "wanted");
	g_autofree char *uri = g_strdup(now && *now ? now : wanted ? wanted : START_PAGE);
	if (why == WEBKIT_WEB_PROCESS_CRASHED && !memory && without_compiler(v, uri)) {
		if (end)
			ends_counted(end);
		return;
	}
	if (why == WEBKIT_WEB_PROCESS_TERMINATED_BY_API) {
		notice(v, uri, "This page was stopped", "inherit", "This page was stopped", "It wasn't answering. The rest of the browser is fine.", "Open Again");
		return;
	}
	notice(v, uri, "This page stopped working", "inherit", "This page stopped working",
	       memory ?
	       "It needed more memory than this computer could spare." :
	       "Something on it crashed. The rest of the browser is fine.", "Open Again");
}

static void on_download_finished(WebKitDownload *d, gpointer data)
{
	(void)data;
	if (g_object_get_data(G_OBJECT(d), "from"))
		rest_of(g_object_get_data(G_OBJECT(d), "from"))->downloads--;
	if (g_object_get_data(G_OBJECT(d), "failed"))
		return;   /* "finished" follows "failed" */
	const char *dest = webkit_download_get_destination(d);
	g_autofree char *path = dest ? g_filename_from_uri(dest, NULL, NULL) : NULL;
	g_autofree char *name = g_path_get_basename(path ? path : dest ? dest : "the file");
	const char *argv[] = {"notify-send", "-i", "folder-download", "Downloaded", name, NULL};
	g_spawn_async(NULL, (char **)argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL);
}

static void on_download_failed(WebKitDownload *d, GError *err, gpointer data)
{
	(void)data;
	g_object_set_data(G_OBJECT(d), "failed", GINT_TO_POINTER(1));
	if (g_error_matches(err, WEBKIT_DOWNLOAD_ERROR, WEBKIT_DOWNLOAD_ERROR_CANCELLED_BY_USER))
		return;
	g_warning("download failed: %s", err->message);
	const char *argv[] = {"notify-send", "-i", "dialog-error", "The download failed", err->message, NULL};
	g_spawn_async(NULL, (char **)argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL);
}

/* Into ~/Downloads: as "name 2.ext", and so on, where there is a "name.ext" already. */
static gboolean on_decide_destination(WebKitDownload *d, const char *suggested, gpointer data)
{
	(void)data;
	const char *dir = g_get_user_special_dir(G_USER_DIRECTORY_DOWNLOAD);
	if (!dir)
		dir = g_get_home_dir();
	g_mkdir_with_parents(dir, 0755);
	g_autofree char *name = g_strdelimit(g_strdup(suggested && *suggested ? suggested : "download"),
					     G_DIR_SEPARATOR_S, '_');
	char *dot = strrchr(name, '.');
	int stem = dot && dot > name ? dot - name : (int)strlen(name);
	g_autofree char *path = g_build_filename(dir, name, NULL);
	for (int n = 2; g_file_test(path, G_FILE_TEST_EXISTS); n++) {
		g_autofree char *other = g_strdup_printf("%.*s %d%s", stem, name, n, name + stem);
		g_free(path);
		path = g_build_filename(dir, other, NULL);
	}
	g_autofree char *uri = g_filename_to_uri(path, NULL, NULL);
	webkit_download_set_destination(d, uri);
	return TRUE;
}

static void on_download_started(WebKitWebContext *ctx, WebKitDownload *d, gpointer data)
{
	(void)ctx; (void)data;
	WebKitWebView *from = webkit_download_get_web_view(d);
	if (from) {
		rest_of(from)->downloads++;
		g_object_set_data_full(G_OBJECT(d), "from", g_object_ref(from), g_object_unref);
	}
	g_signal_connect(d, "decide-destination", G_CALLBACK(on_decide_destination), NULL);
	g_signal_connect(d, "failed", G_CALLBACK(on_download_failed), NULL);
	g_signal_connect(d, "finished", G_CALLBACK(on_download_finished), NULL);
}

static gboolean on_decide_policy(WebKitWebView *v, WebKitPolicyDecision *dec,
				 WebKitPolicyDecisionType type, Browser *b)
{
	if (type == WEBKIT_POLICY_DECISION_TYPE_NAVIGATION_ACTION) {
		/* A middle click, or one with Ctrl or Command held: the link opens in a new tab. */
		WebKitNavigationAction *act = webkit_navigation_policy_decision_get_navigation_action(
			WEBKIT_NAVIGATION_POLICY_DECISION(dec));
		WebKitURIRequest *req = webkit_navigation_action_get_request(act);
		gboolean post = !g_strcmp0(webkit_uri_request_get_http_method(req), "POST");
		g_object_set_data_full(G_OBJECT(v), "posted", post ? g_strdup(webkit_uri_request_get_uri(req)) : NULL, g_free);
		tab_sends_form(v, webkit_uri_request_get_uri(req), post);
		WebKitNavigationType kind = webkit_navigation_action_get_navigation_type(act);
		if (!webkit_navigation_action_is_redirect(act))      /* (for lastlook.h) */
			g_object_set_data(G_OBJECT(v), "form-next", GINT_TO_POINTER(post || kind == WEBKIT_NAVIGATION_TYPE_FORM_SUBMITTED || kind == WEBKIT_NAVIGATION_TYPE_FORM_RESUBMITTED));
		if (webkit_navigation_action_get_navigation_type(act) == WEBKIT_NAVIGATION_TYPE_LINK_CLICKED &&
		    !g_str_has_prefix(webkit_uri_request_get_uri(req), FULL_FROM_NOW_ON) &&      /* (that's no page) */
		    (webkit_navigation_action_get_mouse_button(act) == 2 ||
		     webkit_navigation_action_get_modifiers(act) & (GDK_CONTROL_MASK | GDK_SUPER_MASK | GDK_MOD4_MASK))) {
			const char *to = webkit_uri_request_get_uri(req);
			WebKitWebView *n = new_tab(b, to, NULL, FALSE);
			if (is_original(v, to))
				g_object_set_data(G_OBJECT(n), "first-full", GINT_TO_POINTER(TRUE));
			g_object_set_data_full(G_OBJECT(n), "opened-from", g_strdup(webkit_web_view_get_uri(v)), g_free);
			webkit_policy_decision_ignore(dec);
			return TRUE;
		}
		WebKitNavigationType how = webkit_navigation_action_get_navigation_type(act);
		if (how == WEBKIT_NAVIGATION_TYPE_BACK_FORWARD || how == WEBKIT_NAVIGATION_TYPE_RELOAD)
			g_object_set_data(G_OBJECT(v), "goes-back", GINT_TO_POINTER((int)how + 1));
		if (how == WEBKIT_NAVIGATION_TYPE_LINK_CLICKED && !post && !webkit_navigation_action_is_redirect(act) &&
		    link_goes_light(v, webkit_uri_request_get_uri(req))) {
			webkit_policy_decision_ignore(dec);
			return TRUE;
		}
	}
	if (type == WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION) {      /* a link that opens a tab itself: lightway.h may have another way */
		WebKitNavigationAction *act = webkit_navigation_policy_decision_get_navigation_action(WEBKIT_NAVIGATION_POLICY_DECISION(dec));
		const char *to = webkit_uri_request_get_uri(webkit_navigation_action_get_request(act));
		g_autofree char *way = webkit_navigation_action_get_navigation_type(act) == WEBKIT_NAVIGATION_TYPE_LINK_CLICKED ? light_way(to, webkit_web_view_get_uri(v)) : NULL;
		if (way) {
			new_tab(b, to, NULL, TRUE);
			webkit_policy_decision_ignore(dec);
			return TRUE;
		}
	}
	if (type == WEBKIT_POLICY_DECISION_TYPE_RESPONSE && webkit_response_policy_decision_is_main_frame_main_resource(WEBKIT_RESPONSE_POLICY_DECISION(dec)) &&
	    check_wants_own_name(b, v, webkit_response_policy_decision_get_response(WEBKIT_RESPONSE_POLICY_DECISION(dec)))) {
		webkit_policy_decision_ignore(dec);
		return TRUE;
	}
	if (type == WEBKIT_POLICY_DECISION_TYPE_RESPONSE && webkit_response_policy_decision_is_main_frame_main_resource(WEBKIT_RESPONSE_POLICY_DECISION(dec)) &&
	    webkit_uri_response_get_status_code(webkit_response_policy_decision_get_response(WEBKIT_RESPONSE_POLICY_DECISION(dec))) >= 400 && light_missing(v)) {
		webkit_policy_decision_ignore(dec);
		return TRUE;
	}
	if (type == WEBKIT_POLICY_DECISION_TYPE_RESPONSE &&
	    !webkit_response_policy_decision_is_mime_type_supported(WEBKIT_RESPONSE_POLICY_DECISION(dec))) {
		webkit_policy_decision_download(dec);
		return TRUE;
	}
	return FALSE;
}

/* ---- Tabs ---- */

static void on_tab_close(GtkButton *button, WebKitWebView *v)
{
	(void)button;
	webkit_web_view_try_close(v);
}

static void on_view_gone(gpointer data, GObject *gone)
{
	(void)data;
	views = g_list_remove(views, gone);
	page_ended(gone, NULL, TRUE);
	tab_gone(gone);
	give_way_soon();
}

static WebKitWebView *new_tab(Browser *b, const char *uri, WebKitWebView *related, gboolean focus)
{
	/* Each tab has its own content manager, so the blocker can be off on one site only.
	 * No video or sound starts by itself, muted or not: the G4's time is the page's. */
	g_autoptr(WebKitUserContentManager) ucm = webkit_user_content_manager_new();
	g_autoptr(WebKitWebsitePolicies) policies = webkit_website_policies_new_with_policies(
		"autoplay", WEBKIT_AUTOPLAY_DENY, NULL);
	WebKitWebView *v = related ?
		WEBKIT_WEB_VIEW(g_object_new(WEBKIT_TYPE_WEB_VIEW, "related-view", related,
					     "settings", webkit_web_view_get_settings(related),
					     "user-content-manager", ucm, "website-policies", policies, NULL)) :
		WEBKIT_WEB_VIEW(g_object_new(WEBKIT_TYPE_WEB_VIEW, "web-context", context,
					     "settings", settings, "user-content-manager", ucm,
					     "website-policies", policies, NULL));
	views = g_list_prepend(views, v);
	g_object_weak_ref(G_OBJECT(v), on_view_gone, NULL);
	if (related) {
		rest_of(v)->shared = rest_of(related)->shared = TRUE;
		rest_of(v)->pid = rest_of(related)->pid;
	}
	gives_way(v);
	set_blocking(v, TRUE);
	g_object_set_data(G_OBJECT(v), "browser", b);

	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
	GtkWidget *label = gtk_label_new("New tab");
	gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
	gtk_label_set_width_chars(GTK_LABEL(label), 14);
	gtk_label_set_max_width_chars(GTK_LABEL(label), 22);
	GtkWidget *close = gtk_button_new_from_icon_name("window-close-symbolic", GTK_ICON_SIZE_MENU);
	gtk_button_set_relief(GTK_BUTTON(close), GTK_RELIEF_NONE);
	gtk_widget_set_focus_on_click(close, FALSE);
	gtk_box_pack_start(GTK_BOX(box), label, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(box), close, FALSE, FALSE, 0);
	gtk_widget_show_all(box);
	g_object_set_data(G_OBJECT(v), "label", label);
	g_signal_connect(close, "clicked", G_CALLBACK(on_tab_close), v);

	g_signal_connect(v, "notify::title", G_CALLBACK(on_view_changed), b);
	g_signal_connect(v, "notify::uri", G_CALLBACK(on_view_changed), b);
	g_signal_connect(v, "notify::estimated-load-progress", G_CALLBACK(on_view_changed), b);
	g_signal_connect(v, "load-changed", G_CALLBACK(on_load_changed), b);
	g_signal_connect(v, "create", G_CALLBACK(on_create), b);
	g_signal_connect(v, "close", G_CALLBACK(on_close_request), b);
	g_signal_connect(v, "load-failed", G_CALLBACK(on_load_failed), b);
	g_signal_connect(v, "load-failed-with-tls-errors", G_CALLBACK(on_tls_error), b);
	g_signal_connect(v, "web-process-terminated", G_CALLBACK(on_crashed), b);
	g_signal_connect(v, "notify::is-web-process-responsive", G_CALLBACK(on_answers), b);
	g_signal_connect(v, "button-press-event", G_CALLBACK(on_press), b);
	g_signal_connect(v, "decide-policy", G_CALLBACK(on_decide_policy), b);
	g_signal_connect(v, "context-menu", G_CALLBACK(on_context_menu), b);
	g_signal_connect(v, "print", G_CALLBACK(on_page_prints), b);
	g_signal_connect(v, "enter-fullscreen", G_CALLBACK(on_whole), b);
	g_signal_connect(v, "leave-fullscreen", G_CALLBACK(on_whole_left), b);

	gtk_widget_show(GTK_WIDGET(v));
	int n = gtk_notebook_append_page(b->tabs, GTK_WIDGET(v), box);
	gtk_notebook_set_tab_reorderable(b->tabs, GTK_WIDGET(v), TRUE);
	tab_row(b);
	if (focus)
		gtk_notebook_set_current_page(b->tabs, n);
	const char *first = uri ? uri : tabs_blank ? BLANK_PAGE : START_PAGE;
	if (!related)
		g_object_set_data_full(G_OBJECT(v), "first-page", g_strdup(first), g_free);
	if (!related && b->drawn && v == current_view(b))
		load_in(v, first);
	else if (!related && b->drawn)
		tab_waits(v);
	if (!uri && !related)
		gtk_widget_grab_focus(GTK_WIDGET(b->address));
	return v;
}

static void on_page_removed(GtkNotebook *nb, GtkWidget *child, guint n, Browser *b)
{
	(void)nb; (void)n;
	if ((gpointer)child == b->whole)
		whole_over(b);
	tab_row(b);
}

/* ---- The toolbar and the menu ---- */

static void go(GtkEntry *e, Browser *b)
{
	g_autofree char *uri = to_uri(gtk_entry_get_text(e));
	WebKitWebView *v = current_view(b);
	if (!v)
		v = new_tab(b, NULL, NULL, TRUE);
	load_in(v, uri);
	gtk_widget_grab_focus(GTK_WIDGET(v));
}

static gboolean on_suggestion(GtkEntryCompletion *c, GtkTreeModel *m, GtkTreeIter *it, Browser *b)
{
	(void)c;
	g_autofree char *uri = NULL;
	gtk_tree_model_get(m, it, COL_URI, &uri, -1);
	gtk_entry_set_text(b->address, uri);
	go(b->address, b);
	return TRUE;
}

static void on_mark(GtkMenuItem *i, Browser *b) { (void)i; toggle_mark(b); }

/* In the tab in front; in a new one with a middle click, or with Ctrl or Command held, as links do. */
static void open_mark(Browser *b, const char *uri)
{
	g_autoptr(GdkEvent) ev = gtk_get_current_event();
	GdkModifierType held = 0;
	guint button = 0;
	if (ev) {
		gdk_event_get_state(ev, &held);
		gdk_event_get_button(ev, &button);
	}
	WebKitWebView *v = current_view(b);
	if (!v || button == 2 || held & (GDK_CONTROL_MASK | GDK_SUPER_MASK | GDK_MOD4_MASK))
		v = new_tab(b, uri, NULL, !v);
	else
		load_in(v, uri);
	g_object_set_data_full(G_OBJECT(v), "next-mark", g_strdup(uri), g_free);      /* (markicons.h: whatever address it ends at) */
}

static void on_open_mark(GtkMenuItem *item, Browser *b) { open_mark(b, g_object_get_data(G_OBJECT(item), "uri")); }
static void mark_menu(Browser *b, const char *uri, const GdkEvent *ev);      /* bookmarks.h */

/* A right click on a bookmark in a menu: that menu goes, and one with what can be done with the bookmark comes. */
static gboolean on_mark_item_press(GtkWidget *item, GdkEventButton *ev, Browser *b)
{
	if (ev->button != 3)
		return FALSE;
	g_autofree char *uri = g_strdup(g_object_get_data(G_OBJECT(item), "uri"));
	gtk_menu_shell_deactivate(GTK_MENU_SHELL(gtk_widget_get_parent(item)));
	mark_menu(b, uri, (GdkEvent *)ev);
	return TRUE;
}

static void on_all_marks(GtkMenuItem *item, Browser *b);
static void on_import(GtkMenuItem *item, Browser *b);

/* An item for each bookmark from this one on, so many at most (hundreds would take a G4 seconds, and nobody finds theirs
 * among them), and one that leads to all: in the menu always, since several are renamed or removed there, and behind the
 * bar's "»" if that isn't all. */
static void add_marks(GtkWidget *menu, int pos, guint from, guint most, Browser *b)
{
	guint one = from ? 1 : 0;      /* (behind "»" there's no item in place of a single one) */
	guint to = marks->len - from > most + one ? from + most : marks->len;
	gboolean icon = FALSE;
	for (guint i = from; i < to && !icon; i++) {
		g_autofree char *uri = g_strndup(marks->pdata[i], strcspn(marks->pdata[i], "\t"));
		icon = icon_of(uri) != NULL;
	}
	for (guint i = from; i < to; i++) {
		const char *line = marks->pdata[i], *tab = strchr(line, '\t');
		GtkWidget *it = gtk_menu_item_new_with_label(tab + 1);
		GtkWidget *label = gtk_bin_get_child(GTK_BIN(it));
		gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
		gtk_label_set_max_width_chars(GTK_LABEL(label), 40);
		g_object_set_data(G_OBJECT(it), "bookmark", GINT_TO_POINTER(1));
		g_object_set_data_full(G_OBJECT(it), "uri", g_strndup(line, tab - line), g_free);
		icon_beside(it, g_object_get_data(G_OBJECT(it), "uri"), icon);
		g_signal_connect(it, "activate", G_CALLBACK(on_open_mark), b);
		g_signal_connect(it, "button-press-event", G_CALLBACK(on_mark_item_press), b);
		gtk_menu_shell_insert(GTK_MENU_SHELL(menu), it, pos++);
		gtk_widget_show(it);
	}
	if (to == marks->len && (from || !marks->len))
		return;
	g_autofree char *all = to < marks->len ? g_strdup_printf("All %u bookmarks…", marks->len) : g_strdup("All bookmarks…");
	GtkWidget *it = gtk_menu_item_new_with_label(all);
	g_object_set_data(G_OBJECT(it), "bookmark", GINT_TO_POINTER(1));
	g_signal_connect(it, "activate", G_CALLBACK(on_all_marks), b);
	gtk_menu_shell_insert(GTK_MENU_SHELL(menu), it, pos);
	gtk_widget_show(it);
}

static void on_clear_history(GtkMenuItem *i, Browser *b)
{
	(void)i; (void)b;
	gtk_list_store_clear(visited);
	g_autofree char *path = data_path("history.tsv");
	g_unlink(path);
	looks_clear(NULL);
}

#include "sitedata.h"

/* So many bookmarks fit into the menu, which has everything else already: into the part of the screen that the menu bar and
 * the Dock leave, or the menu's last items would be behind an arrow. */
static guint marks_that_fit(GtkWidget *menu, Browser *b)
{
	GdkWindow *win = gtk_widget_get_window(GTK_WIDGET(b->window));
	GtkWidget *mark = g_object_get_data(G_OBJECT(menu), "mark-item");
	GdkRectangle free;
	int high, row;
	gdk_monitor_get_workarea(gdk_display_get_monitor_at_window(gdk_window_get_display(win), win), &free);
	gtk_widget_get_preferred_height(gtk_widget_get_toplevel(menu), NULL, &high);
	gtk_widget_get_preferred_height(mark, NULL, &row);
	int fit = row > 0 ? (free.height - high) / row - 1 : MENU_MARKS;      /* (one is "All bookmarks…") */
	return CLAMP(fit, MENU_LEAST, MENU_MARKS);
}

/* The menu as it opens: the bookmarks as they are now, and whether this page is one. */
static void on_menu_show(GtkWidget *menu, Browser *b)
{
	GList *kids = gtk_container_get_children(GTK_CONTAINER(menu));
	for (GList *l = kids; l; l = l->next)
		if (g_object_get_data(G_OBJECT(l->data), "bookmark"))
			gtk_widget_destroy(GTK_WIDGET(l->data));
	g_list_free(kids);
	gtk_check_menu_item_set_active(g_object_get_data(G_OBJECT(menu), "bar-item"), bar_on);
	GtkWidget *mark = g_object_get_data(G_OBJECT(menu), "mark-item");
	WebKitWebView *v = current_view(b);
	const char *uri = v ? webkit_web_view_get_uri(v) : NULL;
	gtk_menu_item_set_label(GTK_MENU_ITEM(mark), mark_index(uri) >= 0 ? "Remove this bookmark" : "Bookmark this page");
	gtk_widget_set_sensitive(mark, worth_keeping(uri));
	g_autofree char *site = site_of(uri);
	GtkWidget *block = g_object_get_data(G_OBJECT(menu), "block-item"), *light = g_object_get_data(G_OBJECT(menu), "light-item");
	gtk_menu_item_set_label(GTK_MENU_ITEM(block), site_says(site, "blocking", TRUE) ?
				"Turn off blocking for this site" : "Turn on blocking for this site");
	gtk_menu_item_set_label(GTK_MENU_ITEM(light), site_says(site, "lighter", FALSE) ?
				"Request full version" : "Request lighter version");
	gtk_widget_set_sensitive(block, site && filters->len);
	GtkWidget *rd = g_object_get_data(G_OBJECT(menu), "reader-item");
	gtk_menu_item_set_label(GTK_MENU_ITEM(rd), reading(uri) ? "Hide Reader" : "Show Reader");
	gtk_widget_set_sensitive(rd, reading(uri) || (v && g_object_get_data(G_OBJECT(v), "readable")));
	gtk_widget_set_sensitive(light, site != NULL);
	light_items(menu, uri);
	kids = gtk_container_get_children(GTK_CONTAINER(menu));
	int pos = g_list_index(kids, mark) + 1;
	g_list_free(kids);
	if (gtk_widget_get_realized(GTK_WIDGET(b->window)))      /* (not while the window is being made: they'd be made again when it opens) */
		add_marks(menu, pos, 0, marks_that_fit(menu, b), b);
}

static void on_back(GtkButton *x, Browser *b) { (void)x; if (current_view(b)) webkit_web_view_go_back(current_view(b)); }
static void on_forward(GtkButton *x, Browser *b) { (void)x; if (current_view(b)) webkit_web_view_go_forward(current_view(b)); }

static void on_reload(GtkButton *x, Browser *b)
{
	(void)x;
	WebKitWebView *v = current_view(b);
	if (!v) return;
	if (webkit_web_view_is_loading(v)) {
		webkit_web_view_stop_loading(v);
		look_end(v);
	}
	else webkit_web_view_reload(v);
}

static void zoom(Browser *b, double factor)
{
	WebKitWebView *v = current_view(b);
	if (!v) return;
	look_end(v);
	double z = factor == 0 ? 1.0 : webkit_web_view_get_zoom_level(v) * factor;
	webkit_web_view_set_zoom_level(v, CLAMP(z, 0.3, 4.0));
}

static void on_javascript(GtkCheckMenuItem *item, Browser *b)
{
	(void)b;
	javascript = gtk_check_menu_item_get_active(item);
	webkit_settings_set_enable_javascript(settings, javascript);
	webkit_settings_set_enable_javascript(lighter, javascript);
}

/* ---- The fast JavaScript engine (JIT) ----
 * WebKit turns busy scripts' regular expressions into PowerPC code, and with the compiler (below) the
 * scripts' own functions too. Switched off, pages opened from then on run every script in the
 * interpreter: slower, but a way round any trouble with the JIT. The choice is kept in settings.ini;
 * /etc/g4linux/browser-no-jit (made from a Help session) turns it off on the whole Mac.
 * The compiler has its own setting, and a way back when a page crashes with it: compiler.h. */
static char *settings_path(void)
{
	return g_build_filename(g_get_user_config_dir(), "g4-browser", "settings.ini", NULL);
}

static gboolean jit_wanted(void)
{
	if (jit_forced_off) return FALSE;
	g_autoptr(GKeyFile) k = g_key_file_new();
	g_autofree char *path = settings_path();
	GError *err = NULL;
	if (!g_key_file_load_from_file(k, path, G_KEY_FILE_NONE, NULL)) return TRUE;
	gboolean on = g_key_file_get_boolean(k, "engine", "jit", &err);
	if (err) { g_error_free(err); return TRUE; }
	return on;
}

static gboolean sleep_wanted(void)
{
	g_autoptr(GKeyFile) k = g_key_file_new();
	g_autofree char *path = settings_path();
	return !g_key_file_load_from_file(k, path, G_KEY_FILE_NONE, NULL) || !g_key_file_has_key(k, "tabs", "sleep", NULL) ||
	       g_key_file_get_boolean(k, "tabs", "sleep", NULL);
}

static void setting(const char *group, const char *key, gboolean on)
{
	g_autoptr(GKeyFile) k = g_key_file_new();
	g_autofree char *path = settings_path(), *dir = g_path_get_dirname(path);
	g_key_file_load_from_file(k, path, G_KEY_FILE_KEEP_COMMENTS, NULL);
	g_key_file_set_boolean(k, group, key, on);
	g_mkdir_with_parents(dir, 0700);
	g_key_file_save_to_file(k, path, NULL);
}

static void on_sleep(GtkCheckMenuItem *item, Browser *b)
{
	(void)b;
	tabs_may_sleep = gtk_check_menu_item_get_active(item);
	setting("tabs", "sleep", tabs_may_sleep);
}

static void apply_jit(gboolean on)   /* for the web processes started from now on */
{
	g_autofree char *path = settings_path();
	compiler_apply(path, on);
	if (on) g_unsetenv("JSC_useJIT");
	else g_setenv("JSC_useJIT", "false", TRUE);
}

static void on_jit(GtkCheckMenuItem *item, Browser *b)
{
	(void)b;
	gboolean on = gtk_check_menu_item_get_active(item);
	setting("engine", "jit", on);
	apply_jit(on);
	settings_show();
}

#define JIT_WORDS "Fast JavaScript engine (JIT)"
#include "startpage.h"
#include "settings.h"
#include "marksbar.h"
#include "bookmarks.h"

static void on_settings(GtkMenuItem *i, Browser *b) { (void)i; open_settings(b); }

/* The blocker off (or on again) for the site in front: every tab of it, and this page again. */
static void on_blocking(GtkMenuItem *i, Browser *b)
{
	(void)i;
	WebKitWebView *v = current_view(b);
	g_autofree char *site = v ? site_of(webkit_web_view_get_uri(v)) : NULL;
	if (!site)
		return;
	gboolean on = !site_says(site, "blocking", TRUE);
	site_set(site, "blocking", on, TRUE);
	for (GList *l = views; l; l = l->next) {
		g_autofree char *s = site_of(webkit_web_view_get_uri(l->data));
		if (!g_strcmp0(s, site))
			set_blocking(l->data, on);
	}
	webkit_web_view_reload(v);
}

/* The site as a phone would have it (or not), from now on: this page asked for again. */
static void on_lighter(GtkMenuItem *i, Browser *b)
{
	(void)i;
	WebKitWebView *v = current_view(b);
	const char *uri = v ? webkit_web_view_get_uri(v) : NULL;
	g_autofree char *site = site_of(uri), *again = g_strdup(uri);
	if (!site)
		return;
	site_set(site, "lighter", !site_says(site, "lighter", FALSE), FALSE);
	load_full(v, again);
}

static void on_about(GtkMenuItem *i, Browser *b)
{
	(void)i;
	GtkWidget *d = gtk_about_dialog_new();
	GtkAboutDialog *a = GTK_ABOUT_DIALOG(d);
	gtk_about_dialog_set_program_name(a, "Web browser");
	gtk_about_dialog_set_logo_icon_name(a, "web-browser");
	gtk_about_dialog_set_comments(a, "G4 Linux's web browser: WebKitGTK, tuned for the G4.\n"
		"Its blocker uses EasyList and EasyPrivacy, by the EasyList authors, under the "
		"GNU GPL version 3 or Creative Commons Attribution-ShareAlike 3.0.");
	gtk_about_dialog_set_license_type(a, GTK_LICENSE_GPL_2_0);
	gtk_about_dialog_set_website(a, "https://g4linux.com");
	const char *lists[] = {"EasyList and EasyPrivacy, The EasyList authors https://easylist.to/", NULL, NULL};
	g_autofree char *sources = NULL;
	if (g_file_get_contents(FILTERS "/SOURCES", &sources, NULL, NULL) && strstr(sources, "\nublock-"))
		lists[1] = "uBlock Origin's filters, Raymond Hill and contributors https://github.com/uBlockOrigin/uAssets";
	gtk_about_dialog_add_credit_section(a, "Ad and tracker lists", lists);
	gtk_window_set_transient_for(GTK_WINDOW(d), GTK_WINDOW(b->window));
	gtk_dialog_run(GTK_DIALOG(d));
	gtk_widget_destroy(d);
}

/* ---- Printing: the page as WebKit lays it out for paper, through GTK's print dialog (CUPS's printers, and
 * Print to File, a PDF named after the page, in Documents, with no printer at all). What was chosen is kept
 * for the next page. ---- */

static GtkPrintSettings *print_settings;

static void on_print_failed(WebKitPrintOperation *op, GError *e, Browser *b)
{
	(void)op;
	GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(b->window), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
					      GTK_MESSAGE_WARNING, GTK_BUTTONS_OK, "This page couldn’t be printed.");
	gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", e ? e->message : "The printer didn’t say why.");
	gtk_dialog_run(GTK_DIALOG(d));
	gtk_widget_destroy(d);
}

/* What was chosen, for the next page (WebKit prints after the dialog has gone, and says so when it's done) */
static void on_print_finished(WebKitPrintOperation *op, gpointer u)
{
	(void)u;
	g_clear_object(&print_settings);
	print_settings = gtk_print_settings_copy(webkit_print_operation_get_print_settings(op));
}

/* How every page is printed: from the menu, and with a button of its own */
static void print_prepare(WebKitPrintOperation *op, WebKitWebView *v, Browser *b)
{
	GtkPrintSettings *s = print_settings ? gtk_print_settings_copy(print_settings) : gtk_print_settings_new();
	const char *title = webkit_web_view_get_title(v);
	g_autofree char *base = g_strdup(title && *title ? title : "Web Page");
	g_strdelimit(base, "/", '-');
	/* (a file's name has room for 255 bytes, ".pdf" with them) */
	char *cut = strlen(base) > 200 ? g_utf8_find_prev_char(base, base + 201) : NULL;
	if (cut)
		*cut = '\0';
	gtk_print_settings_set(s, GTK_PRINT_SETTINGS_OUTPUT_BASENAME, base);
	gtk_print_settings_set(s, GTK_PRINT_SETTINGS_OUTPUT_FILE_FORMAT, "pdf");
	/* The folder of the PDF made last, or Documents. (A path, not an address: GTK makes the address itself. The last
	 * PDF's own address goes, or this one would be given its name.) */
	const char *last = gtk_print_settings_get(s, GTK_PRINT_SETTINGS_OUTPUT_URI);
	g_autofree char *file = last ? g_filename_from_uri(last, NULL, NULL) : NULL, *dir = file ? g_path_get_dirname(file) : NULL;
	if (!dir || !g_file_test(dir, G_FILE_TEST_IS_DIR)) {
		const char *docs = g_get_user_special_dir(G_USER_DIRECTORY_DOCUMENTS);
		g_free(dir);
		dir = g_strdup(docs && g_file_test(docs, G_FILE_TEST_IS_DIR) ? docs : g_get_home_dir());
	}
	gtk_print_settings_unset(s, GTK_PRINT_SETTINGS_OUTPUT_URI);
	gtk_print_settings_set(s, GTK_PRINT_SETTINGS_OUTPUT_DIR, dir);
	webkit_print_operation_set_print_settings(op, s);
	g_object_unref(s);
	g_signal_connect(op, "failed", G_CALLBACK(on_print_failed), b);
	g_signal_connect(op, "finished", G_CALLBACK(on_print_finished), NULL);
}

static void print_page(Browser *b)
{
	WebKitWebView *v = current_view(b);
	if (!v)
		return;
	WebKitPrintOperation *op = webkit_print_operation_new(v);
	print_prepare(op, v, b);
	if (webkit_print_operation_run_dialog(op, GTK_WINDOW(b->window)) == WEBKIT_PRINT_OPERATION_RESPONSE_PRINT)
		g_signal_connect(op, "finished", G_CALLBACK(g_object_unref), NULL);
	else
		g_object_unref(op);
}

/* A page's own Print button: WebKit opens the dialog itself (FALSE), for the frame that asked, while the page waits. */
static gboolean on_page_prints(WebKitWebView *v, WebKitPrintOperation *op, Browser *b)
{
	print_prepare(op, v, b);
	return FALSE;
}

static void on_print(GtkMenuItem *i, Browser *b) { (void)i; print_page(b); }
static void on_new_tab(GtkMenuItem *i, Browser *b) { (void)i; new_tab(b, NULL, NULL, TRUE); }
static void on_zoom_in(GtkMenuItem *i, Browser *b) { (void)i; zoom(b, 1.1); }
static void on_zoom_out(GtkMenuItem *i, Browser *b) { (void)i; zoom(b, 1 / 1.1); }
static void on_zoom_reset(GtkMenuItem *i, Browser *b) { (void)i; zoom(b, 0); }

static void on_downloads(GtkMenuItem *i, Browser *b)
{
	(void)i; (void)b;
	const char *dir = g_get_user_special_dir(G_USER_DIRECTORY_DOWNLOAD);
	g_autofree char *uri = g_filename_to_uri(dir ? dir : g_get_home_dir(), NULL, NULL);
	g_app_info_launch_default_for_uri(uri, NULL, NULL);
}

static GtkWidget *build_menu(Browser *b)
{
	GtkWidget *menu = gtk_menu_new();
	struct { const char *label; GCallback cb; } items[] = {
		{"Watch this page's video in mpv", G_CALLBACK(on_watch)},
		{"New tab", G_CALLBACK(on_new_tab)},
		{"Zoom in", G_CALLBACK(on_zoom_in)},
		{"Zoom out", G_CALLBACK(on_zoom_out)},
		{"Actual size", G_CALLBACK(on_zoom_reset)},
		{"Downloads folder", G_CALLBACK(on_downloads)},
		{"Print…", G_CALLBACK(on_print)},
	};
	for (size_t k = 0; k < G_N_ELEMENTS(items); k++) {
		GtkWidget *it = gtk_menu_item_new_with_label(items[k].label);
		g_signal_connect(it, "activate", items[k].cb, b);
		gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);
	}
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
	GtkWidget *mark = gtk_menu_item_new_with_label("Bookmark this page");
	g_signal_connect(mark, "activate", G_CALLBACK(on_mark), b);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), mark);
	g_object_set_data(G_OBJECT(menu), "mark-item", mark);
	GtkWidget *import = gtk_menu_item_new_with_label("Import bookmarks…");
	gtk_widget_set_tooltip_text(import, "From the file that Firefox, Chrome, Brave or Safari exports");
	g_signal_connect(import, "activate", G_CALLBACK(on_import), b);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), import);
	GtkWidget *bar = gtk_check_menu_item_new_with_label("Show bookmarks bar");
	gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(bar), bar_on);
	g_signal_connect(bar, "toggled", G_CALLBACK(on_bar_wanted), b);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), bar);
	g_object_set_data(G_OBJECT(menu), "bar-item", bar);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
	GtkWidget *rd = gtk_menu_item_new_with_label("Show Reader");
	g_signal_connect_swapped(rd, "activate", G_CALLBACK(toggle_reader), b);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), rd);
	g_object_set_data(G_OBJECT(menu), "reader-item", rd);
	add_light_items(menu, b);
	GtkWidget *block = gtk_menu_item_new_with_label("Turn off blocking for this site");
	g_signal_connect(block, "activate", G_CALLBACK(on_blocking), b);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), block);
	g_object_set_data(G_OBJECT(menu), "block-item", block);
	GtkWidget *light = gtk_menu_item_new_with_label("Request lighter version");
	gtk_widget_set_tooltip_text(light, "Asks this site for the version it sends phones: often much less for the G4 to run");
	g_signal_connect(light, "activate", G_CALLBACK(on_lighter), b);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), light);
	g_object_set_data(G_OBJECT(menu), "light-item", light);
	GtkWidget *js = gtk_check_menu_item_new_with_label("JavaScript (off: faster, simpler pages)");
	gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(js), javascript);
	g_signal_connect(js, "toggled", G_CALLBACK(on_javascript), b);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), js);
	b->js_item = GTK_CHECK_MENU_ITEM(js);
	GtkWidget *jit = gtk_check_menu_item_new_with_label(JIT_WORDS);
	gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(jit), jit_wanted());
	gtk_widget_set_tooltip_text(jit, jit_forced_off ? "Turned off for this Mac (/etc/g4linux/browser-no-jit)" :
		"Off: pages opened from now on run their scripts without it. Slower; try it if a page misbehaves");
	gtk_widget_set_sensitive(jit, !jit_forced_off);
	g_signal_connect(jit, "toggled", G_CALLBACK(on_jit), b);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), jit);
	GtkWidget *rest = gtk_check_menu_item_new_with_label("Unused tabs sleep when memory is short");
	gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(rest), tabs_may_sleep);
	gtk_widget_set_tooltip_text(rest, "A tab you haven't looked at for a while gives its memory back, and loads again when you click it");
	g_signal_connect(rest, "toggled", G_CALLBACK(on_sleep), b);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), rest);
	GtkWidget *clear = gtk_menu_item_new_with_label("Clear history");
	g_signal_connect(clear, "activate", G_CALLBACK(on_clear_history), b);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), clear);
	GtkWidget *forget = gtk_menu_item_new_with_label("Clear cookies and website data…");
	g_signal_connect(forget, "activate", G_CALLBACK(on_clear_site_data), b);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), forget);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
	GtkWidget *choices = gtk_menu_item_new_with_label("Settings…");
	g_signal_connect(choices, "activate", G_CALLBACK(on_settings), b);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), choices);
	GtkWidget *about = gtk_menu_item_new_with_label("About the Web browser");
	g_signal_connect(about, "activate", G_CALLBACK(on_about), b);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), about);
	g_signal_connect(menu, "show", G_CALLBACK(on_menu_show), b);
	gtk_widget_show_all(menu);
	return menu;
}

/* ---- Find in page ---- */

static void find(Browser *b, gboolean backwards)
{
	WebKitWebView *v = current_view(b);
	const char *text = gtk_entry_get_text(b->find);
	if (!v || !*text) return;
	WebKitFindController *fc = webkit_web_view_get_find_controller(v);
	if (g_strcmp0(webkit_find_controller_get_search_text(fc), text) != 0)
		webkit_find_controller_search(fc, text,
			WEBKIT_FIND_OPTIONS_CASE_INSENSITIVE | WEBKIT_FIND_OPTIONS_WRAP_AROUND, G_MAXUINT);
	else if (backwards)
		webkit_find_controller_search_previous(fc);
	else
		webkit_find_controller_search_next(fc);
}

static void on_find_changed(GtkSearchEntry *e, Browser *b) { (void)e; find(b, FALSE); }
static void on_find_next(GtkSearchEntry *e, Browser *b) { (void)e; find(b, FALSE); }
static void on_find_previous(GtkSearchEntry *e, Browser *b) { (void)e; find(b, TRUE); }

static void on_find_mode(GtkSearchBar *bar, GParamSpec *p, Browser *b)
{
	(void)p;
	WebKitWebView *v = current_view(b);
	if (!gtk_search_bar_get_search_mode(bar) && v)
		webkit_find_controller_search_finish(webkit_web_view_get_find_controller(v));
}

/* ---- Keys ---- */

static gboolean on_key(GtkWidget *w, GdkEventKey *ev, Browser *b)
{
	(void)w;
	guint mods = ev->state & gtk_accelerator_get_default_mod_mask();
	guint held = mods & ~GDK_SHIFT_MASK;   /* Shift makes the "+", and turns Tab round */
	gboolean cmd = held == GDK_CONTROL_MASK || held == GDK_SUPER_MASK || held == GDK_MOD4_MASK;
	WebKitWebView *v = current_view(b);
	if (b->bare) {
		guint k = gdk_keyval_to_lower(ev->keyval);
		if (k == GDK_KEY_Escape || (cmd && (k == GDK_KEY_f || k == GDK_KEY_l)))
			whole_leave(b);
		if (k == GDK_KEY_Escape || (cmd && k == GDK_KEY_f))
			return TRUE;
		if (cmd && k == GDK_KEY_l) {      /* (the address box is needed now) */
			b->whole = NULL;
			whole_look(b);
		}
	}
	if (cmd) {
		switch (gdk_keyval_to_lower(ev->keyval)) {
		case GDK_KEY_t: new_tab(b, NULL, NULL, TRUE); return TRUE;
		case GDK_KEY_d: toggle_mark(b); return TRUE;
		case GDK_KEY_p: print_page(b); return TRUE;
		case GDK_KEY_comma: open_settings(b); return TRUE;
		case GDK_KEY_w: if (v) webkit_web_view_try_close(v); return TRUE;
		case GDK_KEY_l: gtk_widget_grab_focus(GTK_WIDGET(b->address)); return TRUE;
		case GDK_KEY_r:
			if (ev->state & GDK_SHIFT_MASK)
				toggle_reader(b);
			else if (v)
				webkit_web_view_reload(v);
			return TRUE;
		case GDK_KEY_f:
			gtk_search_bar_set_search_mode(b->findbar, TRUE);
			gtk_widget_grab_focus(GTK_WIDGET(b->find));
			return TRUE;
		case GDK_KEY_plus: case GDK_KEY_equal: zoom(b, 1.1); return TRUE;
		case GDK_KEY_minus: zoom(b, 1 / 1.1); return TRUE;
		case GDK_KEY_0: zoom(b, 0); return TRUE;
		case GDK_KEY_bracketleft: if (v) webkit_web_view_go_back(v); return TRUE;
		case GDK_KEY_bracketright: if (v) webkit_web_view_go_forward(v); return TRUE;
		case GDK_KEY_q: gtk_widget_destroy(GTK_WIDGET(b->window)); return TRUE;
		case GDK_KEY_Tab: case GDK_KEY_ISO_Left_Tab: {
			int n = gtk_notebook_get_n_pages(b->tabs);
			int c = gtk_notebook_get_current_page(b->tabs);
			gtk_notebook_set_current_page(b->tabs, (c + (ev->state & GDK_SHIFT_MASK ? n - 1 : 1)) % n);
			return TRUE;
		}
		}
	}
	if (v && !shown_on(v) && !(mods & GDK_MOD1_MASK) && (!cmd || gdk_keyval_to_lower(ev->keyval) == GDK_KEY_v) &&
	    gdk_keyval_to_unicode(ev->keyval) > ' ' && gtk_window_get_focus(GTK_WINDOW(b->window)) == GTK_WIDGET(v))
		written_in(v, TRUE);
	if (ev->keyval == GDK_KEY_F5 && v) { webkit_web_view_reload(v); return TRUE; }
	if (ev->keyval == GDK_KEY_Escape) {
		if (gtk_search_bar_get_search_mode(b->findbar)) {
			gtk_search_bar_set_search_mode(b->findbar, FALSE);
			return TRUE;
		}
		if (v && (webkit_web_view_is_loading(v) || shown_on(v))) {
			webkit_web_view_stop_loading(v);
			look_end(v);
			return TRUE;
		}
	}
	return FALSE;
}

/* A key that nothing in the window has taken. Option with Left or Right goes a word along where something is being written, in the
 * address box as on a page. A page has it first, and it comes here only if neither the page's text nor its scripts had a use for it:
 * WebKit's window gives it back then, by our engine's patch 0306. */
static gboolean on_key_left_over(GtkWidget *w, GdkEventKey *ev, Browser *b)
{
	(void)w;
	WebKitWebView *v = current_view(b);
	if (!v || (ev->state & gtk_accelerator_get_default_mod_mask()) != GDK_MOD1_MASK)
		return FALSE;
	if (ev->keyval == GDK_KEY_Left || ev->keyval == GDK_KEY_KP_Left)
		webkit_web_view_go_back(v);
	else if (ev->keyval == GDK_KEY_Right || ev->keyval == GDK_KEY_KP_Right)
		webkit_web_view_go_forward(v);
	else
		return FALSE;
	return TRUE;
}

/* ---- The window ---- */

static Browser *new_window(GtkApplication *app)
{
	Browser *b = g_new0(Browser, 1);
	b->window = GTK_APPLICATION_WINDOW(gtk_application_window_new(app));
	gtk_window_set_default_size(GTK_WINDOW(b->window), 960, 700);
	g_object_set_data_full(G_OBJECT(b->window), "browser", b, g_free);

	GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
	gtk_container_set_border_width(GTK_CONTAINER(bar), 3);
	b->back = GTK_BUTTON(gtk_button_new_from_icon_name("go-previous-symbolic", GTK_ICON_SIZE_BUTTON));
	b->forward = GTK_BUTTON(gtk_button_new_from_icon_name("go-next-symbolic", GTK_ICON_SIZE_BUTTON));
	b->reload = GTK_BUTTON(gtk_button_new_from_icon_name("view-refresh-symbolic", GTK_ICON_SIZE_BUTTON));
	b->reload_shows = 1;
	b->address = GTK_ENTRY(gtk_entry_new());
	gtk_entry_set_placeholder_text(b->address, "Search, or type a web address");
	gtk_entry_set_input_purpose(b->address, GTK_INPUT_PURPOSE_URL);
	/* Suggestions from the pages you've been to: their titles, and their addresses in grey. */
	GtkEntryCompletion *c = gtk_entry_completion_new();
	gtk_entry_completion_set_model(c, GTK_TREE_MODEL(visited));
	gtk_entry_completion_set_match_func(c, suggestion_matches, NULL, NULL);
	gtk_entry_completion_set_minimum_key_length(c, 2);
	GtkCellRenderer *title = gtk_cell_renderer_text_new(), *where = gtk_cell_renderer_text_new();
	g_object_set(title, "ellipsize", PANGO_ELLIPSIZE_END, "width-chars", 30, NULL);
	g_object_set(where, "ellipsize", PANGO_ELLIPSIZE_MIDDLE, "width-chars", 30, "foreground", "#8a8f98", NULL);
	gtk_cell_layout_pack_start(GTK_CELL_LAYOUT(c), title, TRUE);
	gtk_cell_layout_add_attribute(GTK_CELL_LAYOUT(c), title, "text", COL_TITLE);
	gtk_cell_layout_pack_start(GTK_CELL_LAYOUT(c), where, TRUE);
	gtk_cell_layout_add_attribute(GTK_CELL_LAYOUT(c), where, "text", COL_URI);
	g_signal_connect(c, "match-selected", G_CALLBACK(on_suggestion), b);
	gtk_entry_set_completion(b->address, c);
	g_object_unref(c);
	GtkWidget *menubutton = gtk_menu_button_new();
	gtk_button_set_image(GTK_BUTTON(menubutton), gtk_image_new_from_icon_name("open-menu-symbolic", GTK_ICON_SIZE_BUTTON));
	gtk_menu_button_set_popup(GTK_MENU_BUTTON(menubutton), build_menu(b));
	gtk_box_pack_start(GTK_BOX(bar), GTK_WIDGET(b->back), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(bar), GTK_WIDGET(b->forward), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(bar), GTK_WIDGET(b->reload), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(bar), GTK_WIDGET(b->address), TRUE, TRUE, 4);
	b->watch = gtk_button_new_with_label("Watch in mpv");
	gtk_button_set_image(GTK_BUTTON(b->watch), gtk_image_new_from_icon_name("media-playback-start-symbolic", GTK_ICON_SIZE_BUTTON));
	gtk_button_set_always_show_image(GTK_BUTTON(b->watch), TRUE);
	gtk_widget_set_tooltip_text(b->watch, "Plays this video in mpv, which a G4 plays far more smoothly");
	gtk_widget_set_no_show_all(b->watch, TRUE);
	g_signal_connect(b->watch, "clicked", G_CALLBACK(on_watch), b);
	gtk_box_pack_start(GTK_BOX(bar), b->watch, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(bar), menubutton, FALSE, FALSE, 0);

	b->find = GTK_ENTRY(gtk_search_entry_new());
	gtk_entry_set_width_chars(b->find, 30);
	b->findbar = GTK_SEARCH_BAR(gtk_search_bar_new());
	gtk_container_add(GTK_CONTAINER(b->findbar), GTK_WIDGET(b->find));
	gtk_search_bar_connect_entry(b->findbar, b->find);
	gtk_search_bar_set_show_close_button(b->findbar, TRUE);

	b->tabs = GTK_NOTEBOOK(gtk_notebook_new());
	gtk_notebook_set_scrollable(b->tabs, TRUE);
	gtk_notebook_set_show_border(b->tabs, FALSE);

	GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	gtk_box_pack_start(GTK_BOX(vbox), bar, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), GTK_WIDGET(b->findbar), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(vbox), GTK_WIDGET(b->tabs), TRUE, TRUE, 0);
	gtk_container_add(GTK_CONTAINER(b->window), vbox);
	if (bar_on)
		bar_make(b);

	g_signal_connect(b->address, "activate", G_CALLBACK(go), b);
	g_signal_connect(b->address, "icon-press", G_CALLBACK(on_reader_icon), b);
	GSimpleAction *open_reader = g_simple_action_new("open-in-reader", G_VARIANT_TYPE_STRING);
	g_signal_connect(open_reader, "activate", G_CALLBACK(on_open_in_reader), b);
	g_object_set_data_full(G_OBJECT(b->window), "open-in-reader", open_reader, g_object_unref);
	g_signal_connect(b->back, "clicked", G_CALLBACK(on_back), b);
	g_signal_connect(b->forward, "clicked", G_CALLBACK(on_forward), b);
	g_signal_connect(b->reload, "clicked", G_CALLBACK(on_reload), b);
	g_signal_connect(b->tabs, "switch-page", G_CALLBACK(on_switch_page), b);
	g_signal_connect(b->tabs, "page-removed", G_CALLBACK(on_page_removed), b);
	g_signal_connect(b->find, "search-changed", G_CALLBACK(on_find_changed), b);
	g_signal_connect(b->find, "activate", G_CALLBACK(on_find_next), b);
	g_signal_connect(b->find, "next-match", G_CALLBACK(on_find_next), b);
	g_signal_connect(b->find, "previous-match", G_CALLBACK(on_find_previous), b);
	g_signal_connect(b->findbar, "notify::search-mode-enabled", G_CALLBACK(on_find_mode), b);
	g_signal_connect(b->window, "key-press-event", G_CALLBACK(on_key), b);
	g_signal_connect_after(b->window, "key-press-event", G_CALLBACK(on_key_left_over), b);
	g_signal_connect(b->window, "destroy", G_CALLBACK(on_window_gone), b);
	g_signal_connect(b->window, "window-state-event", G_CALLBACK(on_window_state), b);
	g_signal_connect_after(b->window, "draw", G_CALLBACK(on_window_drawn), b);
	b->first_pages = g_timeout_add(2000, first_pages, b);   /* (not drawn: on another desktop, or minimised) */

	gtk_widget_show_all(GTK_WIDGET(b->window));
	return b;
}

/* ---- The blocker: EasyList and EasyPrivacy, as WebKit content rules ---- */

/* The lists are compiled when the package is built (scripts/browser/make-blocklist.py
 * makes them, compile-blocklists compiles them; a G4 would take minutes) and read from
 * /usr/share, shared by every page's process. Only if this WebKit can't read them (a
 * newer WebKit than the one they were compiled with) does a copy go to the person's
 * cache, where WebKit compiles it again from the rules inside it, once. */
static int lists_waiting;

static void add_list(WebKitUserContentFilter *f)
{
	g_ptr_array_add(filters, webkit_user_content_filter_ref(f));
	for (GList *l = views; l; l = l->next)
		if (g_object_get_data(G_OBJECT(l->data), "blocking"))
			webkit_user_content_manager_add_filter(webkit_web_view_get_user_content_manager(l->data), f);
}

static char *user_filters(void)
{
	return g_build_filename(g_get_user_cache_dir(), "g4-browser", "filters", NULL);
}

/* A note in the cache that this WebKit can't read the shipped lists, so start-up
 * doesn't try them again: "<WebKit version> <the lists' date>". */
static char *stale_note(void)
{
	GStatBuf st = {0};
	g_stat(FILTERS "/SOURCES", &st);
	return g_strdup_printf("%u.%u.%u %ld", webkit_get_major_version(), webkit_get_minor_version(),
			       webkit_get_micro_version(), (long)st.st_mtime);
}

static void on_user_list(GObject *store, GAsyncResult *res, gpointer data)
{
	g_autofree char *id = data;
	g_autoptr(GError) err = NULL;
	WebKitUserContentFilter *f = webkit_user_content_filter_store_load_finish(
		WEBKIT_USER_CONTENT_FILTER_STORE(store), res, &err);
	if (f) {
		add_list(f);
		webkit_user_content_filter_unref(f);
	} else {
		g_warning("blocker list %s not loaded: %s", id, err->message);
	}
	lists_waiting--;
}

/* From the person's cache, copied there from /usr/share when that copy is newer. */
static void load_user_list(const char *id)
{
	g_autofree char *dir = user_filters(), *name = g_strconcat("ContentRuleList-", id, NULL);
	g_autofree char *from = g_build_filename(FILTERS, name, NULL), *to = g_build_filename(dir, name, NULL);
	GStatBuf a, b;
	if (g_stat(from, &a) == 0 && (g_stat(to, &b) != 0 || a.st_mtime > b.st_mtime)) {
		g_mkdir_with_parents(dir, 0700);
		g_autoptr(GFile) src = g_file_new_for_path(from);
		g_autoptr(GFile) dst = g_file_new_for_path(to);
		g_file_copy(src, dst, G_FILE_COPY_OVERWRITE, NULL, NULL, NULL, NULL);
	}
	g_autoptr(WebKitUserContentFilterStore) store = webkit_user_content_filter_store_new(dir);
	lists_waiting++;
	webkit_user_content_filter_store_load(store, id, NULL, on_user_list, g_strdup(id));
}

static void on_shipped_list(GObject *store, GAsyncResult *res, gpointer data)
{
	g_autofree char *id = data;
	g_autoptr(GError) err = NULL;
	WebKitUserContentFilter *f = webkit_user_content_filter_store_load_finish(
		WEBKIT_USER_CONTENT_FILTER_STORE(store), res, &err);
	if (f) {
		add_list(f);
		webkit_user_content_filter_unref(f);
	} else {
		g_message("blocker list %s: %s; compiling it again for this WebKit", id, err->message);
		g_autofree char *dir = user_filters(), *path = g_build_filename(dir, "stale", NULL), *note = stale_note();
		g_mkdir_with_parents(dir, 0700);
		g_file_set_contents(path, note, -1, NULL);
		load_user_list(id);
	}
	lists_waiting--;
}

static gboolean lists_late(gpointer data)
{
	*(gboolean *)data = TRUE;
	return G_SOURCE_REMOVE;
}

static void load_blocker(void)
{
	filters = g_ptr_array_new_with_free_func((GDestroyNotify)webkit_user_content_filter_unref);
	g_autofree char *dir = user_filters(), *path = g_build_filename(dir, "stale", NULL);
	g_autofree char *old = g_build_filename(dir, "ContentRuleList-g4-blocklist", NULL);
	g_unlink(old);   /* the 73 rules browsers before December 2026 compiled at every start */
	g_autofree char *list = NULL;
	if (!g_file_get_contents(FILTERS "/lists", &list, NULL, NULL))
		return;
	g_autofree char *note = stale_note(), *was = NULL;
	gboolean stale = g_file_get_contents(path, &was, NULL, NULL) && !strcmp(g_strstrip(was), note);
	g_autoptr(WebKitUserContentFilterStore) shipped = webkit_user_content_filter_store_new(FILTERS);
	g_auto(GStrv) ids = g_strsplit(list, "\n", -1);
	for (int i = 0; ids[i]; i++) {
		char *id = g_strstrip(ids[i]);
		if (!*id || *id == '#')
			continue;
		if (stale) {
			load_user_list(id);
		} else {
			lists_waiting++;
			webkit_user_content_filter_store_load(shipped, id, NULL, on_shipped_list, g_strdup(id));
		}
	}
	/* The first page waits for the lists (they're mapped, not read: a moment), but not
	 * for a list being compiled again: that one joins the tabs when it's ready. */
	gboolean late = FALSE;
	guint timer = g_timeout_add_seconds(3, lists_late, &late);
	while (lists_waiting > 0 && !late)
		g_main_context_iteration(NULL, TRUE);
	if (!late)
		g_source_remove(timer);
}

/* ---- Start-up ---- */

/* WebKit's sandbox keeps a page that breaks into its process away from the person's files.
 * It needs user namespaces, which the build's preview (a chroot) does not have. */
static gboolean sandbox_works(void)
{
	const char *argv[] = {"bwrap", "--unshare-user", "--ro-bind", "/", "/", "--dev", "/dev", "true", NULL};
	int status;
	return g_spawn_sync(NULL, (char **)argv, NULL,
		G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL,
		NULL, NULL, NULL, NULL, &status, NULL) && g_spawn_check_wait_status(status, NULL);
}

/* WebKit's settings. Without "speculation rules": a page may name links there that are to be loaded ahead. The Browser doesn't,
 * for memory, network and processor cost a G4 more than that brings; and up to its 2.52 series, WebKit went through every element of
 * a page for such links after each change of a style, in pages without rules too: four times a letter typed into a forum's box. */
static WebKitSettings *new_settings(void)
{
	WebKitSettings *s = webkit_settings_new();
	WebKitFeatureList *all = webkit_settings_get_all_features();
	for (gsize i = 0; i < webkit_feature_list_get_length(all); i++) {
		WebKitFeature *f = webkit_feature_list_get(all, i);
		if (!strcmp(webkit_feature_get_identifier(f), "SpeculationRulesPrefetch"))
			webkit_settings_set_feature_enabled(s, f, FALSE);
	}
	webkit_feature_list_unref(all);
	return s;
}

/* The same settings, to be given another User-Agent. (Features aren't properties: they come from new_settings.) */
static WebKitSettings *copy_settings(WebKitSettings *from)
{
	WebKitSettings *to = new_settings();
	guint n;
	g_autofree GParamSpec **props = g_object_class_list_properties(G_OBJECT_GET_CLASS(from), &n);
	for (guint i = 0; i < n; i++) {
		GParamFlags f = props[i]->flags;
		if (!(f & G_PARAM_READABLE) || !(f & G_PARAM_WRITABLE) || (f & (G_PARAM_CONSTRUCT_ONLY | G_PARAM_DEPRECATED)))
			continue;
		GValue v = G_VALUE_INIT;
		g_value_init(&v, props[i]->value_type);
		g_object_get_property(G_OBJECT(from), props[i]->name, &v);
		g_object_set_property(G_OBJECT(to), props[i]->name, &v);
		g_value_unset(&v);
	}
	return to;
}

static gboolean on_standstill_asks(int fd, GIOCondition c, gpointer unused)
{
	(void)fd; (void)c; (void)unused;
	standstill_answer();
	return G_SOURCE_CONTINUE;
}

static void setup(GApplication *app, gpointer data)
{
	(void)app; (void)data;
	follow_appearance();
	g_signal_connect(gtk_settings_get_default(), "notify::gtk-theme-name", G_CALLBACK(follow_appearance), NULL);
	g_signal_connect(gtk_settings_get_default(), "notify::gtk-color-scheme", G_CALLBACK(follow_appearance), NULL);
	g_autofree char *own = g_build_filename(g_get_user_config_dir(), "g4-browser", "start.html", NULL);
	START_PAGE = g_file_test(own, G_FILE_TEST_EXISTS) ? g_filename_to_uri(own, NULL, NULL) : g_strdup(DEFAULT_START);

	g_autofree char *data_dir = g_build_filename(g_get_user_data_dir(), "g4-browser", NULL);
	g_autofree char *cache_dir = g_build_filename(g_get_user_cache_dir(), "g4-browser", NULL);
	WebKitWebsiteDataManager *data_mgr = webkit_website_data_manager_new(
		"base-data-directory", data_dir, "base-cache-directory", cache_dir, NULL);
	webkit_website_data_manager_set_itp_enabled(data_mgr, TRUE);

	/* Each page's process is asked to tidy up as it grows, against half the Mac's memory
	 * (640 MB on 1.25 GB, 256 MB on 512 MB): gently from 60%, hard from 80%. WebKit counts
	 * resident memory, shared libraries and all (about 150 MB for a page that's just
	 * started on a G4), so lower points kept heavy pages in constant collecting and
	 * purging while their scripts ran.
	 * NOTE: these do nothing yet. WebKit starts a page's monitor only with its own allocator,
	 * and ours is built with the system's malloc. What works today is its check of the whole
	 * Mac's memory, at 90% and 95% used. */
	guint64 ram_mb = (guint64)sysconf(_SC_PHYS_PAGES) * (guint64)sysconf(_SC_PAGESIZE) / (1024 * 1024);
	WebKitMemoryPressureSettings *mem = webkit_memory_pressure_settings_new();
	webkit_memory_pressure_settings_set_memory_limit(mem, MAX(ram_mb / 2, 256));
	/* The hard point first: WebKit starts at 33% and 50%, and refuses a gentle point above the hard one. */
	webkit_memory_pressure_settings_set_strict_threshold(mem, 0.8);
	webkit_memory_pressure_settings_set_conservative_threshold(mem, 0.6);

	/* Big scripts' compiled bytecode is kept between visits (WebKit patch 0025, kept.h): a script the
	 * browser has run before skips parsing, most of its start-up cost on a G4. A WebKit
	 * without the patch ignores the variable. (The browser has no private browsing yet;
	 * a private window, when it has one, would leave this unset.) */
	scripts_dir = g_build_filename(cache_dir, "scripts", NULL);
	g_mkdir_with_parents(scripts_dir, 0700);
	g_autofree char *choices = settings_path();
	kept_apply(choices, scripts_dir);
	jit_forced_off = g_file_test("/etc/g4linux/browser-no-jit", G_FILE_TEST_EXISTS);
	compiler_engine((void *)webkit_web_view_new);
	apply_jit(jit_wanted());
	/* Engine r420 alone: its JPEG subsampling (WebKit patch 0022) decodes a JPEG again on every
	 * repaint while it's on screen, so scrolling past photos stalls (1.5 s frames on a G4; off:
	 * 0.5 s at worst, 17% faster on average). r430 doesn't, and once that's installed this does
	 * nothing. WebKit only checks that the variable is set, so WEBKIT_DISABLE_IMAGE_SUBSAMPLING=0
	 * in the person's own environment keeps subsampling on, for testing. (Mail does the same.) */
	const char *subsampling = g_getenv("WEBKIT_DISABLE_IMAGE_SUBSAMPLING");
	if (!subsampling && g_file_test("/var/db/pkg/net-libs/webkit-gtk-2.52.6-r420", G_FILE_TEST_IS_DIR))
		g_setenv("WEBKIT_DISABLE_IMAGE_SUBSAMPLING", "1", TRUE);
	else if (!g_strcmp0(subsampling, "0"))
		g_unsetenv("WEBKIT_DISABLE_IMAGE_SUBSAMPLING");

	context = WEBKIT_WEB_CONTEXT(g_object_new(WEBKIT_TYPE_WEB_CONTEXT,
		"website-data-manager", data_mgr, "memory-pressure-settings", mem, NULL));
	webkit_memory_pressure_settings_free(mem);
	webkit_web_context_set_web_extensions_directory(context, PAGE_PART);   /* (before any page's process: its sandbox lets it see this) */
	if (sandbox_works()) {
		webkit_web_context_set_sandbox_enabled(context, TRUE);
		webkit_web_context_add_path_to_sandbox(context, scripts_dir, FALSE);   /* read-write */
	} else {
		g_warning("no sandbox here: pages run with the browser's own permissions");
	}
	g4_pages_go_first(context);
	starting = g_ptr_array_new();
	found = g_array_new(FALSE, FALSE, sizeof(Found));
	seen_pages = g_hash_table_new(NULL, NULL);
	g_signal_connect(context, "initialize-web-extensions", G_CALLBACK(on_page_starts), NULL);
	standstill_start();
	if (standstill.ask > 0)
		g_unix_fd_add(standstill.ask, G_IO_IN, on_standstill_asks, NULL);
	tabs_may_sleep = sleep_wanted();
	tabs_start();
	g_signal_connect(context, "download-started", G_CALLBACK(on_download_started), NULL);

	g_autofree char *cookies = g_build_filename(data_dir, "cookies.sqlite", NULL);
	WebKitCookieManager *cm = webkit_website_data_manager_get_cookie_manager(data_mgr);
	webkit_cookie_manager_set_persistent_storage(cm, cookies, WEBKIT_COOKIE_PERSISTENT_STORAGE_SQLITE);
	webkit_cookie_manager_set_accept_policy(cm, WEBKIT_COOKIE_POLICY_ACCEPT_NO_THIRD_PARTY);
	cookie_manager = cm;   /* (the context keeps the data manager, and it its cookie manager) */
	g_object_unref(data_mgr);

	/* Reader's pages, g4-reader:ADDRESS; no web page may show or open one. */
	webkit_web_context_register_uri_scheme(context, "g4-reader", on_reader_request, NULL, NULL);
	webkit_security_manager_register_uri_scheme_as_display_isolated(
		webkit_web_context_get_security_manager(context), "g4-reader");
	kept = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)g_bytes_unref);
	start_page_ready(context);
	g_autoptr(GtkCssProvider) css = gtk_css_provider_new();
	gtk_css_provider_load_from_data(css, "entry.reading image.left { color: @theme_selected_bg_color; }"
		".g4-settings .note { font-size: 9pt; opacity: .75; } .g4-settings scale { padding: 4px 12px 0 0; }"
		".marks-bar { padding: 0 3px 3px; } .marks-bar button { padding: 0 8px; min-height: 22px; }"
		".whole-notice { background: #2b2b2b; } .whole-notice > box { background: #2b2b2b; color: #f2f2f2; padding: 13px 24px 14px; border: 1px solid #555; }"
		".whole-notice .site { font-size: 14pt; font-weight: bold; }", -1, NULL);
	gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(css),
						  GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);

	/* WebKit's cache model stays "web browser": for 1 to 1.5 GB of memory that's a 64 MB
	 * memory cache (32 MB below 1 GB) and two pages kept for Back, and a disk cache of up
	 * to 1 GB (less on a fuller disk). */
	settings = new_settings();
	webkit_settings_set_hardware_acceleration_policy(settings, WEBKIT_HARDWARE_ACCELERATION_POLICY_NEVER);
	webkit_settings_set_enable_webgl(settings, FALSE);
	webkit_settings_set_enable_smooth_scrolling(settings, FALSE);
	webkit_settings_set_media_playback_requires_user_gesture(settings, TRUE);
	webkit_settings_set_enable_page_cache(settings, TRUE);
	webkit_settings_set_enable_javascript(settings, javascript);
	webkit_settings_set_default_font_family(settings, "DejaVu Sans");
	webkit_settings_set_monospace_font_family(settings, "DejaVu Sans Mono");
	lighter = copy_settings(settings);
	webkit_settings_set_user_agent(lighter, LIGHTER_UA);
	reader_settings = copy_settings(settings);
	webkit_settings_set_enable_javascript(reader_settings, FALSE);   /* Reader: no scripts at all */
	load_history();
	load_marks();
	bar_on = bar_wanted();
	looks_on = looks_wanted();
	load_sites();
	load_blocker();
}

static void activate(GtkApplication *app, gpointer data)
{
	(void)data;
	gboolean first = !gtk_application_get_windows(app);
	g_autofree char *home = first ? home_page() : NULL;      /* (for the first window of a start) */
	Browser *b = new_window(app);
	WebKitWebView *v = new_tab(b, home ? home : first ? START_PAGE : NULL, NULL, TRUE);
	/* (A page of their own has the keyboard, as with an address on the command line.) */
	gtk_widget_grab_focus(home ? GTK_WIDGET(v) : GTK_WIDGET(b->address));
}

static void open_uris(GApplication *app, GFile **files, int n, const char *hint, gpointer data)
{
	(void)hint; (void)data;
	GtkWindow *w = gtk_application_get_active_window(GTK_APPLICATION(app));
	Browser *b = w ? g_object_get_data(G_OBJECT(w), "browser") : new_window(GTK_APPLICATION(app));
	for (int i = 0; i < n; i++) {
		g_autofree char *uri = g_file_get_uri(files[i]);
		WebKitWebView *v = new_tab(b, uri, NULL, i == 0);
		if (!i)      /* its page has the keyboard: without this a new window gives it to the toolbar */
			gtk_widget_grab_focus(GTK_WIDGET(v));
	}
	gtk_window_present(GTK_WINDOW(b->window));
}

int main(int argc, char **argv)
{
	/* Web video in what a G4 decodes best: with no VP9 or AV1 decoder to offer,
	 * YouTube and others send H.264. (All three have AltiVec code now, and H.264
	 * is still the lightest: ten seconds at 360p take a 1 GHz G4 3.7 seconds,
	 * VP9's take 4.5, and AV1's 14.) */
	g_setenv("GST_PLUGIN_FEATURE_RANK",
		 "avdec_vp9:NONE,vp9dec:NONE,avdec_av1:NONE,av1dec:NONE,dav1ddec:NONE", FALSE);
	/* Pages are drawn by the processor here (acceleration "never", no WebGL). The engine still set up OpenGL for
	 * the first one, to find out which buffers the graphics card shares, and the window stood still for it. */
	g_setenv("WEBKIT_DISABLE_DMABUF_RENDERER", "1", FALSE);
	/* Pages have no way to the message bus: nothing here asks them over it, and the window stood still until each page's
	 * own proxy to it was ready. (An owner's playerctl doesn't see a film in a page any more.) */
	g_setenv("WEBKIT_PAGES_WITHOUT_SESSION_BUS", "1", FALSE);
	/* With two processors the script engine's clean-up waited, for every object it looked at, until both agreed on the memory. Where
	 * one load must come after another, its address comes from the first, and PowerPC keeps those in order; the rest was for cleaning
	 * up beside a running script, which this build doesn't do. With one processor the engine leaves it out itself (WebKit patch 0225). */
	g_setenv("WTF_fenceForOtherProcessors", "0", FALSE);
	GtkApplication *app = gtk_application_new(APP_ID, G_APPLICATION_HANDLES_OPEN);
	g_set_prgname("g4-browser");
	g_signal_connect(app, "startup", G_CALLBACK(setup), NULL);
	g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
	g_signal_connect(app, "open", G_CALLBACK(open_uris), NULL);
	int status = g_application_run(G_APPLICATION(app), argc, argv);
	icons_end();
	g_object_unref(app);
	return status;
}
