/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Asking for things. Two threads, each with a libsoup session of its own: one for what's small and wanted soon
 * (feeds, artwork, the directory, chapters, a picture in the notes), one thing at a time; one for downloads, one
 * at a time. They start with the first thing asked for, and sleep when there's nothing to do.
 *
 * Feeds are asked for politely: with the ETag and Last-Modified the server gave, so what hasn't changed isn't
 * sent; as often as the show has something new, and never more than once an hour by itself (store.c); longer
 * after a failure, or when the server says so (Retry-After, max-age). One timer waits for the next show that's
 * due, while the window is open. When Podcasts isn't open, nothing runs.
 *
 * Each answer has a greatest size, counted unpacked. Redirections are followed here, not by libsoup, so one
 * that's permanent can be remembered, and only ever to http or https. What a feed says is written when all of it
 * is here, not as it comes: a slow server would keep the window from writing anything meanwhile.
 *
 * The directory is gpodder.net's: open to any program, without an account or a key. It's asked only when the
 * person searches, and told only the words typed. G4_PODCASTS_DIRECTORY is another, for the tests.
 */
#include "podcasts.h"
#include "g4save.h"
#include <json-glib/json-glib.h>
#include <libsoup/soup.h>
#include <sys/statvfs.h>
#include "g4tr.h"

#define REDIRECTS 8
#ifndef PATIENCE
#define PATIENCE (5 * 60)                       /* seconds for one small thing, however slowly it drips: others wait behind it */
#endif
#define MAX_ART (16 * 1024 * 1024)               /* (some are PNGs of 11 MB; how large it is as a picture, art.c minds) */
#define MAX_EPISODE ((gint64)4 * 1024 * 1024 * 1024)
#define DISK_ROOM ((gint64)300 * 1024 * 1024)    /* left free on the disk, whatever the limit */

typedef enum { J_ADD, J_FEED, J_ART, J_SEARCH, J_GET, J_DOWNLOAD } JobKind;

typedef struct {
	JobKind kind;
	gint64 id;                       /* the show or the episode */
	char *url;
	gsize max;
	gboolean by_hand;
	int serial;
	gpointer done, u;
	/* What came of it */
	GBytes *bytes;
	GPtrArray *found;
	char *why;
	AddResult added;
	int fresh;
	gboolean changed;
	gint64 have;                     /* J_ADD: its address led to this one, which is here already */
	gboolean big;                    /* what was asked for is too big to take */
} Job;

typedef struct {
	GThread *thread;
	GAsyncQueue *jobs;
	SoupSession *soup;
	Store *store;
} Worker;

static Worker quick, slow;
static GCancellable *leaving;            /* everything stops */
static GHashTable *asked;                /* shows waiting to be asked, or being asked (window's side) */
static int left;
static int search_serial;
static guint due_timer;
static Job quit_job;

static GMutex lock;                      /* the downloads: */
static GCancellable *download_stop;      /* the one under way */
static gint64 download_id;
static double download_part;
static GHashTable *downloads;            /* ids waiting or under way (window's side) */
static gint64 downloads_limit;           /* bytes; 0: no limit */
static gint64 downloads_but;             /* the episode playing: its file stays */

static void job_free(Job *j)
{
	g_free(j->url);
	g_free(j->why);
	if (j->bytes)
		g_bytes_unref(j->bytes);
	if (j->found)
		g_ptr_array_unref(j->found);
	g_free(j);
}

static gboolean job_done(gpointer j);

/* ---- Asking, in a thread ---- */

typedef struct {
	SoupMessage *m;
	GInputStream *in;
	char *url;                       /* where it came from in the end */
	gboolean moved;                  /* every redirection on the way was permanent (and there was one) */
	guint status;
	char *why;                       /* it couldn't be asked: said for a person */
	gboolean big;                    /* longer than was wanted */
} Answer;

static void answer_clear(Answer *a)
{
	if (a->in)
		g_input_stream_close(a->in, NULL, NULL);
	g_clear_object(&a->in);
	g_clear_object(&a->m);
	g_clear_pointer(&a->url, g_free);
	g_clear_pointer(&a->why, g_free);
}

static char *why_text(const GError *e)
{
	if (g_error_matches(e, G_IO_ERROR, G_IO_ERROR_TIMED_OUT) || g_error_matches(e, G_IO_ERROR, G_IO_ERROR_CONNECTION_REFUSED))
		return g_strdup(_("The server isn't answering."));
	if (e->domain == G_RESOLVER_ERROR)
		return g_strdup(_("The server can't be found. Check the address, and that this Mac is online."));
	if (e->domain == G_TLS_ERROR)
		return g_strdup(_("A secure connection to the server couldn't be made."));
	if (g_error_matches(e, G_IO_ERROR, G_IO_ERROR_NETWORK_UNREACHABLE) || g_error_matches(e, G_IO_ERROR, G_IO_ERROR_HOST_UNREACHABLE))
		return g_strdup(_("This Mac isn't online."));
	return g_strdup(_("The connection to the server was lost."));
}

typedef void (*HeadersFunc)(SoupMessageHeaders *h, gpointer u);

static gboolean ask(Worker *w, const char *url, HeadersFunc headers, gpointer u, GCancellable *stop, Answer *a)
{
	memset(a, 0, sizeof *a);
	a->url = clean_url(url, NULL);
	gboolean permanent = TRUE;
	for (int hop = 0; a->url && hop <= REDIRECTS; hop++) {
		a->m = soup_message_new("GET", a->url);
		if (!a->m)
			break;
		soup_message_add_flags(a->m, SOUP_MESSAGE_NO_REDIRECT);
		if (headers)
			headers(soup_message_get_request_headers(a->m), u);
		g_autoptr(GError) e = NULL;
		a->in = soup_session_send(w->soup, a->m, stop, &e);
		if (!a->in) {
			a->why = why_text(e);
			return FALSE;
		}
		a->status = soup_message_get_status(a->m);
		if (a->status != 301 && a->status != 302 && a->status != 303 && a->status != 307 && a->status != 308) {
			a->moved = hop > 0 && permanent;
			return TRUE;
		}
		permanent = permanent && (a->status == 301 || a->status == 308);
		const char *to = soup_message_headers_get_one(soup_message_get_response_headers(a->m), "Location");
		char *next = clean_url(to, a->url);
		g_input_stream_close(a->in, NULL, NULL);
		g_clear_object(&a->in);
		g_clear_object(&a->m);
		g_free(a->url);
		a->url = next;
	}
	a->why = g_strdup(_("The address leads nowhere."));
	return FALSE;
}

/* All of an answer, up to MAX bytes; NULL if it's longer, or the connection failed */
static GBytes *read_all(Answer *a, gsize max, GCancellable *stop)
{
	g_autoptr(GByteArray) all = g_byte_array_new();
	g_autofree guint8 *buf = g_malloc(32768);
	gint64 until = g_get_monotonic_time() + PATIENCE * G_USEC_PER_SEC;
	for (;;) {
		gssize n = g_input_stream_read(a->in, buf, 32768, stop, NULL);
		if (n > 0 && all->len + (gsize)n > max)
			a->big = TRUE;
		if (n < 0 || a->big || g_get_monotonic_time() > until)
			return NULL;
		if (!n)
			return g_byte_array_free_to_bytes(g_steal_pointer(&all));
		g_byte_array_append(all, buf, (guint)n);
	}
}

static gint64 seconds_header(Answer *a, const char *name)
{
	const char *v = soup_message_headers_get_one(soup_message_get_response_headers(a->m), name);
	if (!v)
		return 0;
	if (g_ascii_isdigit(*v))
		return CLAMP(g_ascii_strtoll(v, NULL, 10), 0, 30 * 86400);
	gint64 t = feed_date(v);
	return t ? CLAMP(t - g_get_real_time() / G_USEC_PER_SEC, 0, 30 * 86400) : 0;
}

static gint64 max_age(Answer *a)
{
	const char *c = soup_message_headers_get_list(soup_message_get_response_headers(a->m), "Cache-Control");
	const char *m = c ? strstr(c, "max-age=") : NULL;
	return m ? CLAMP(g_ascii_strtoll(m + 8, NULL, 10), 0, 86400) : 0;
}

/* ---- Feeds ---- */

static void feed_headers(SoupMessageHeaders *h, gpointer u)
{
	FeedState *f = u;
	soup_message_headers_replace(h, "Accept", "application/rss+xml, application/atom+xml, application/xml;q=0.9, text/xml;q=0.9, */*;q=0.5");
	if (f && f->etag)
		soup_message_headers_replace(h, "If-None-Match", f->etag);
	if (f && f->modified)
		soup_message_headers_replace(h, "If-Modified-Since", f->modified);
}

static char *header(Answer *a, const char *name)
{
	const char *v = soup_message_headers_get_one(soup_message_get_response_headers(a->m), name);
	return v && strlen(v) < 512 && g_utf8_validate(v, -1, NULL) ? g_strdup(v) : NULL;
}

static void keep_episode(const FeedEpisode *e, gpointer u)
{
	g_ptr_array_add(u, feed_episode_copy(e));
}

/* One feed, asked for and kept. For a show being added, PAGE is what came if it wasn't a feed (it may be a web
 * page that names one). FALSE: *why says what's wrong. */
static gboolean feed(Worker *w, gint64 show, const char *url, FeedState *f, Job *j, GBytes **page, char **why)
{
	Answer a;
	gboolean ok = FALSE;
	if (!ask(w, url, feed_headers, f, leaving, &a)) {
		*why = g_steal_pointer(&a.why);
		if (f && !g_cancellable_is_cancelled(leaving))
			store_feed_failed(w->store, show, *why, 0, FALSE);
		answer_clear(&a);
		return FALSE;
	}
	if (a.status == 304 && f) {
		store_feed_same(w->store, show, max_age(&a));
		answer_clear(&a);
		return TRUE;
	}
	if (a.status != 200) {
		*why = a.status == 404 ? g_strdup(_("There's nothing at this address."))
		     : a.status == 410 ? g_strdup(_("This show has ended: its address has been taken away."))
		     : a.status == 401 || a.status == 403 ? g_strdup(_("The server won't give this feed out."))
		     : a.status == 429 ? g_strdup(_("The server has been asked too often. Podcasts will wait."))
				       : g_strdup_printf(_("The server says it can't give the feed just now (%u)."), a.status);
		if (f)
			store_feed_failed(w->store, show, *why, seconds_header(&a, "Retry-After"), a.status == 410);
		answer_clear(&a);
		return FALSE;
	}
	if (!f && strcmp(a.url, url)) {
		j->have = store_show_by_url(w->store, a.url);
		if (j->have == show)             /* (itself: only from http to https) */
			j->have = 0;
		if (j->have) {
			answer_clear(&a);
			return FALSE;
		}
	}
	g_autoptr(GPtrArray) came = g_ptr_array_new_with_free_func((GDestroyNotify)feed_episode_free);
	FeedParser *p = feed_parser_new(keep_episode, came);
	g_autofree char *buf = g_malloc(32768);
	g_autoptr(GByteArray) head = page ? g_byte_array_new() : NULL;
	gsize all = 0;
	gssize n = 0;
	gboolean more = TRUE, long_ = FALSE, late = FALSE;
	gint64 until = g_get_monotonic_time() + PATIENCE * G_USEC_PER_SEC;
	while ((n = g_input_stream_read(a.in, buf, 32768, leaving, NULL)) > 0) {
		late = g_get_monotonic_time() > until;
		if (late)
			break;
		all += (gsize)n;
		if (all > FEED_MAX_BYTES) {
			long_ = TRUE;
			break;
		}
		if (head && head->len < 512 * 1024)
			g_byte_array_append(head, (guint8 *)buf, (guint)n);
		if (more)
			more = feed_parser_push(p, buf, (gsize)n);
		if (!more && !(head && head->len < 512 * 1024))
			break;                   /* (all that's wanted: the rest isn't read) */
	}
	FeedShow *s = feed_parser_end(p);
	/* (a feed longer than is read keeps what came, the newest being first; one cut off by the network doesn't) */
	gboolean whole = (n >= 0 && !late) || !more, good = whole && s->feed && (s->episodes || (s->title && !long_));
	g_autofree char *etag = header(&a, "ETag"), *modified = header(&a, "Last-Modified");
	gint64 age = MAX(max_age(&a), (gint64)s->ttl * 60);
	if (good) {
		Merge *m = store_merge_begin(w->store, show);
		for (guint i = 0; i < came->len; i++)
			store_merge_episode(came->pdata[i], m);
		ok = store_merge_end(m, s, etag, modified, age, &j->fresh);
	}
	j->changed = ok;
	if (ok && a.moved)
		store_feed_moved(w->store, show, a.url);
	if (!ok) {
		*why = g_strdup(late	     ? _("The server isn't answering.")
				: !whole     ? _("The connection to the server was lost.")
				: !s->feed   ? _("This address isn't a podcast.")
				: good	     ? _("What the feed says couldn't be saved. Is the disk full?")
					     : _("The feed is damaged, or has no episodes."));
		if (f && !g_cancellable_is_cancelled(leaving))
			store_feed_failed(w->store, show, *why, 0, FALSE);
		if (page && whole && !s->feed)
			*page = g_byte_array_free_to_bytes(g_steal_pointer(&head));
	}
	if (page && !ok) {
		g_free(j->url);
		j->url = g_strdup(a.url);        /* (what a page's own addresses go by) */
	}
	feed_show_free(s);
	answer_clear(&a);
	return ok;
}

static void do_feed(Worker *w, Job *j)
{
	FeedState f;
	Show *s = store_show(w->store, j->id);
	if (!s)
		return;
	store_feed_state(w->store, j->id, &f);
	if (!s->episodes) {                      /* (nothing here yet: all of it, whatever was said before) */
		g_clear_pointer(&f.etag, g_free);
		g_clear_pointer(&f.modified, g_free);
	}
	feed(w, j->id, s->url, &f, j, NULL, &j->why);
	g_free(f.etag);
	g_free(f.modified);
	show_free(s);
}

/* What was typed, as addresses to try in turn */
static GPtrArray *addresses(const char *typed)
{
	GPtrArray *a = g_ptr_array_new_with_free_func(g_free);
	g_autofree char *t = g_strstrip(g_strdup(typed));
	static const char *const others[] = {"feed:", "podcast:", "pcast:", "itpc:", "rss:"};
	const char *rest = t;
	for (guint i = 0; i < G_N_ELEMENTS(others); i++)
		if (!g_ascii_strncasecmp(rest, others[i], strlen(others[i])))
			rest += strlen(others[i]);
	if (g_str_has_prefix(rest, "//"))
		rest += 2;
	if (!g_ascii_strncasecmp(rest, "http://", 7) || !g_ascii_strncasecmp(rest, "https://", 8)) {
		char *u = clean_url(rest, NULL);
		if (u)
			g_ptr_array_add(a, u);
	} else if (!strstr(rest, "://") && strpbrk(rest, ".:") && !strpbrk(rest, " \t")) {
		for (int i = 0; i < 2; i++) {
			g_autofree char *full = g_strconcat(i ? "http://" : "https://", rest, NULL);
			char *u = clean_url(full, NULL);
			if (u)
				g_ptr_array_add(a, u);
		}
	}
	return a;
}

static gboolean add_one(Worker *w, Job *j, const char *url, GBytes **page)
{
	j->id = store_show_by_url(w->store, url);
	if (j->id) {
		j->added = ADD_HAVE;
		return TRUE;
	}
	j->id = store_show_add(w->store, url, NULL);
	g_clear_pointer(&j->why, g_free);
	if (j->id && feed(w, j->id, url, NULL, j, page, &j->why)) {
		j->added = ADD_OK;
		return TRUE;
	}
	if (j->id)
		store_show_remove(w->store, j->id);
	if (j->have) {
		j->id = j->have;
		j->added = ADD_HAVE;
		return TRUE;
	}
	if (!j->why)
		j->why = g_strdup(_("The show couldn't be saved."));
	j->id = 0;
	return FALSE;
}

static void do_add(Worker *w, Job *j)
{
	g_autoptr(GPtrArray) try = addresses(j->url);
	j->added = ADD_FAILED;
	if (!try->len)
		j->why = g_strdup(_("That isn't an address. A podcast's looks like example.com/feed.xml."));
	for (guint i = 0; i < try->len; i++) {
		GBytes *page = NULL;
		if (add_one(w, j, try->pdata[i], &page))
			return;
		if (page) {
			gsize n;
			const char *d = g_bytes_get_data(page, &n);
			g_autofree char *named = feed_in_page(d, n, j->url);
			g_bytes_unref(page);
			if (named && add_one(w, j, named, NULL))
				return;
			return;                  /* (the server is there: http wouldn't be otherwise) */
		}
	}
}

/* ---- Artwork, the directory, other small things ---- */

static void do_get(Worker *w, Job *j)
{
	Answer a;
	if (ask(w, j->url, NULL, NULL, leaving, &a) && a.status == 200)
		j->bytes = read_all(&a, j->max, leaving);
	j->big = a.big;
	if (!j->bytes)
		g_debug("%s didn't come: status %u, %s", j->url, a.status, a.why ? a.why : a.big ? "too big" : "cut off");
	answer_clear(&a);
}

static void do_art(Worker *w, Job *j)
{
	j->max = MAX_ART;
	do_get(w, j);
	g_autofree char *key = art_key(j->id);
	gsize n = 0;
	const char *d = j->bytes ? g_bytes_get_data(j->bytes, &n) : NULL;
	j->changed = d && art_store(key, d, n);
	if (d && !j->changed)
		g_debug("%s isn't a picture to show (%zu bytes)", j->url, n);
	/* (one that can't be used isn't fetched again, until the feed changes) */
	if (j->big || (d && !j->changed))
		store_show_no_art(w->store, j->id);
}

static void found_free(Found *f)
{
	g_free(f->title); g_free(f->author); g_free(f->about); g_free(f->url); g_free(f->logo);
	g_free(f);
}

static const char *directory(void)
{
	const char *t = g_getenv("G4_PODCASTS_DIRECTORY");
	return t ? t : DIRECTORY;
}

gboolean net_can_search(void)
{
	return *directory() != 0;
}

static char *member(JsonObject *o, const char *name, gsize max)
{
	JsonNode *n = json_object_get_member(o, name);
	return n && JSON_NODE_HOLDS_VALUE(n) && json_node_get_value_type(n) == G_TYPE_STRING ? clean_line(json_node_get_string(n), max) : NULL;
}

static void do_search(Worker *w, Job *j)
{
	g_autofree char *q = g_uri_escape_string(j->url, NULL, FALSE);
	g_autofree char *url = g_strdup_printf("%s/search.json?q=%s&scale_logo=%d", directory(), q, ART_FOUND);
	Answer a;
	g_autoptr(GBytes) b = NULL;
	if (!ask(w, url, NULL, NULL, leaving, &a))
		j->why = g_steal_pointer(&a.why);
	else if (a.status != 200 || !(b = read_all(&a, 2 * 1024 * 1024, leaving)))
		j->why = g_strdup(_("The directory isn't answering just now. Try again later, or add a show by its address."));
	answer_clear(&a);
	if (!b)
		return;
	gsize n;
	const char *d = g_bytes_get_data(b, &n);
	g_autoptr(JsonParser) p = json_parser_new();
	JsonNode *root = json_parser_load_from_data(p, d, (gssize)n, NULL) ? json_parser_get_root(p) : NULL;
	if (!root || !JSON_NODE_HOLDS_ARRAY(root)) {
		j->why = g_strdup(_("The directory's answer made no sense. Try again later."));
		return;
	}
	j->found = g_ptr_array_new_with_free_func((GDestroyNotify)found_free);
	JsonArray *all = json_node_get_array(root);
	g_autoptr(GUri) dir = g_uri_parse(directory(), G_URI_FLAGS_NONE, NULL);
	for (guint i = 0; i < json_array_get_length(all) && j->found->len < 50; i++) {
		JsonNode *e = json_array_get_element(all, i);
		if (!e || !JSON_NODE_HOLDS_OBJECT(e))
			continue;
		JsonObject *o = json_node_get_object(e);
		g_autofree char *raw = member(o, "url", FEED_MAX_URL), *logo = member(o, "scaled_logo_url", FEED_MAX_URL);
		Found *f = g_new0(Found, 1);
		f->url = clean_url(raw, NULL);
		f->title = member(o, "title", FEED_MAX_TITLE);
		f->author = member(o, "author", FEED_MAX_TITLE);
		f->about = member(o, "description", 600);
		/* (its picture only from the directory itself: a search tells no one else) */
		f->logo = clean_url(logo, directory());
		g_autoptr(GUri) l = f->logo ? g_uri_parse(f->logo, G_URI_FLAGS_NONE, NULL) : NULL;
		if (l && dir && !g_strcmp0(g_uri_get_host(l), g_uri_get_host(dir))) {
			if (!strcmp(g_uri_get_scheme(dir), "https") && g_str_has_prefix(f->logo, "http://")) {
				char *s = g_strconcat("https", f->logo + 4, NULL);
				g_free(f->logo);
				f->logo = s;
			}
		} else {
			g_clear_pointer(&f->logo, g_free);
		}
		if (f->url && f->title)
			g_ptr_array_add(j->found, f);
		else
			found_free(f);
	}
}

/* ---- Downloads ---- */

typedef struct {
	gint64 from;
	char *tag;
} Resume;

static void range_headers(SoupMessageHeaders *h, gpointer u)
{
	Resume *r = u;
	soup_message_headers_replace(h, "Accept-Encoding", "identity");
	if (r->from > 0 && r->tag) {
		g_autofree char *v = g_strdup_printf("bytes=%" G_GINT64_FORMAT "-", r->from);
		soup_message_headers_replace(h, "Range", v);
		soup_message_headers_replace(h, "If-Range", r->tag);
	}
}

static const char *ending(const char *type, const char *url)
{
	static const struct { const char *type, *end; } types[] = {
		{"audio/mpeg", "mp3"}, {"audio/mp3", "mp3"}, {"audio/mp4", "m4a"}, {"audio/x-m4a", "m4a"}, {"audio/m4a", "m4a"},
		{"audio/aac", "aac"}, {"audio/ogg", "ogg"}, {"audio/opus", "opus"}, {"audio/flac", "flac"}, {"video/mp4", "mp4"},
		{"video/x-m4v", "m4v"},
	};
	for (guint i = 0; type && i < G_N_ELEMENTS(types); i++)
		if (!strcmp(type, types[i].type))
			return types[i].end;
	for (guint i = 0; i < G_N_ELEMENTS(types); i++) {
		g_autofree char *dot = g_strconcat(".", types[i].end, NULL);
		if (strstr(url, dot))
			return types[i].end;
	}
	return "audio";
}

static gint64 disk_free(void)
{
	struct statvfs v;
	return statvfs(data_dir(), &v) == 0 ? (gint64)v.f_bavail * (gint64)v.f_frsize : G_MAXINT64;
}

/* Whether an episode is still in the library: its show may have been removed while it comes */
static gboolean still_there(Store *s, gint64 id)
{
	Episode *e = store_episode(s, id);
	gboolean there = e != NULL;
	episode_free_(e);
	return there;
}

/* TRUE: the line went dead with more of it here than before, so it's worth going on at once */
static gboolean download_some(Worker *w, Job *j)
{
	gboolean again = FALSE;
	g_autoptr(GCancellable) stop = g_cancellable_new();
	Episode *e = store_episode(w->store, j->id);
	if (!e || e->file) {
		episode_free_(e);
		return FALSE;
	}
	g_mutex_lock(&lock);
	gint64 limit = downloads_limit, but = downloads_but;
	download_stop = g_object_ref(stop);
	download_id = j->id;
	download_part = 0;
	g_mutex_unlock(&lock);
	if (g_cancellable_is_cancelled(leaving))
		g_cancellable_cancel(stop);
	g_autofree char *name = g_strdup_printf("%" G_GINT64_FORMAT ".%s", e->id, ending(e->type, e->url));
	g_autofree char *dest = g_build_filename(data_dir(), "downloads", name, NULL);
	g_autofree char *part = g_strconcat(dest, ".part", NULL), *tagfile = g_strconcat(part, ".tag", NULL);
	/* What came last time goes on from there, if the server has the same one still (its tag is the first line of
	 * the file beside it, the address the second). */
	Resume r = {0, NULL};
	struct stat st;
	g_autofree char *tag = NULL;
	if (stat(part, &st) == 0 && st.st_size > 0 && g_file_get_contents(tagfile, &tag, NULL, NULL)) {
		g_auto(GStrv) l = g_strsplit(tag, "\n", 3);
		if (l[0] && *l[0] && l[1] && !strcmp(l[1], e->url)) {
			r.from = st.st_size;
			r.tag = g_strdup(l[0]);
		}
	}
	Answer a;
	gint64 used = store_downloads_size(w->store);
	int fd = -1;
	if (!ask(w, e->url, range_headers, &r, stop, &a)) {
		j->why = g_steal_pointer(&a.why);
	} else if (a.status != 200 && a.status != 206) {
		if (a.status == 416) {           /* (the part here is no use: from the start next time) */
			g_unlink(part);
			g_unlink(tagfile);
		}
		j->why = g_strdup(a.status == 404 || a.status == 410 ? _("The episode isn't on the server any more.")
								      : _("The server won't give the episode out just now."));
	} else {
		goffset from = 0, to = 0, whole = 0;
		SoupMessageHeaders *h = soup_message_get_response_headers(a.m);
		gboolean on = a.status == 206 && soup_message_headers_get_content_range(h, &from, &to, &whole) && from == r.from;
		if (!on)
			r.from = 0;
		goffset len = soup_message_headers_get_encoding(h) == SOUP_ENCODING_CONTENT_LENGTH ? soup_message_headers_get_content_length(h) : 0;
		/* (an absurd length is only that, not one that overflows) */
		gint64 total = len > 0 ? MIN((gint64)len, MAX_EPISODE + 1) + r.from : 0, got = r.from;
		const char *type = soup_message_headers_get_content_type(h, NULL);
		/* (many feeds don't say how big an episode is, or say it wrong: room is made now that it's known) */
		if (limit > 0 && total <= limit && used + total > limit && store_clean(w->store, limit, -1, total, but))
			used = store_downloads_size(w->store);
		if (a.status == 206 && !on)
			j->why = g_strdup(_("The server sent another part of the episode than was asked for."));
		else if (type && (g_str_has_prefix(type, "text/") || strstr(type, "html")))
			j->why = g_strdup(_("The server sent a web page, not the episode. (Does this network ask you to sign in?)"));
		else if (total > MAX_EPISODE)
			j->why = g_strdup(_("The episode is too big."));
		else if (limit > 0 && used + MAX(total, got) > limit)
			j->why = g_strdup(_("Downloads have reached the space set for them in Preferences."));
		else if (disk_free() - (total - got) < DISK_ROOM)
			j->why = g_strdup(_("There isn't enough room on the disk."));
		else if ((fd = open(part, O_WRONLY | O_CREAT | O_CLOEXEC | O_NOFOLLOW | (r.from ? O_APPEND : O_TRUNC), 0600)) < 0)
			j->why = g_strdup(_("The download can't be saved."));
		if (fd >= 0) {
			g_autofree char *etag = header(&a, "ETag"), *mod = header(&a, "Last-Modified");
			const char *t = etag && !g_str_has_prefix(etag, "W/") ? etag : mod ? mod : "";
			g_autofree char *tl = g_strdup_printf("%s\n%s\n", t, e->url);
			g_file_set_contents(tagfile, tl, -1, NULL);
			g_autofree char *buf = g_malloc(65536);
			gssize n = 0;
			gint64 checked = got;
			while (!j->why && (n = g_input_stream_read(a.in, buf, 65536, stop, NULL)) > 0) {
				for (gssize at = 0; at < n && !j->why;) {
					gssize k = write(fd, buf + at, (gsize)(n - at));
					if (k > 0)
						at += k;
					else if (errno != EINTR)
						j->why = g_strdup(errno == ENOSPC ? _("The disk is full.") : _("The download can't be saved."));
				}
				got += n;
				if (got - checked > 8 * 1024 * 1024) {
					checked = got;
					if (disk_free() < DISK_ROOM)
						j->why = g_strdup(_("There isn't enough room on the disk."));
					if (!still_there(w->store, j->id))
						g_cancellable_cancel(stop);
				}
				if (got > MAX_EPISODE || (limit > 0 && used + got > limit))
					j->why = g_strdup(_("Downloads have reached the space set for them in Preferences."));
				g_mutex_lock(&lock);
				download_part = total ? MIN(1.0, (double)got / total) : 0;
				g_mutex_unlock(&lock);
			}
			close(fd);
			gboolean cancelled = g_cancellable_is_cancelled(stop);
			g_autoptr(GError) err = NULL;
			if (j->why) {
				;
			} else if (n < 0 || (total && got != total) || !got) {
				again = !cancelled && got > r.from;
				j->why = cancelled ? NULL : g_strdup(_("The connection was lost. The rest comes when you download it again."));
			} else if (!g4_save_commit(g_strdup(part), dest, &err)) {
				j->why = g_strdup(err->message);
			} else {
				g_unlink(tagfile);
				store_downloaded(w->store, j->id, name, got);
				j->changed = TRUE;
			}
		}
	}
	g_mutex_lock(&lock);
	/* (stopped by the person: the part isn't kept; stopped by quitting: it is) */
	gboolean dropped = g_cancellable_is_cancelled(stop) && !g_cancellable_is_cancelled(leaving);
	g_clear_object(&download_stop);
	download_id = 0;
	g_mutex_unlock(&lock);
	if ((dropped && !j->changed) || !still_there(w->store, j->id)) {
		g_unlink(part);
		g_unlink(tagfile);
	}
	g_free(r.tag);
	answer_clear(&a);
	episode_free_(e);
	return again && !dropped;
}

static void do_download_job(Worker *w, Job *j)
{
	/* (a line that keeps going dead: five times, and the rest when it's asked for again) */
	for (int i = 0; i < 5 && download_some(w, j) && !g_cancellable_is_cancelled(leaving); i++)
		if (i < 4)
			g_clear_pointer(&j->why, g_free);
}

/* ---- The threads ---- */

static gpointer worker_thread(gpointer u)
{
	Worker *w = u;
	g_autoptr(GMainContext) c = g_main_context_new();
	g_main_context_push_thread_default(c);
	w->soup = soup_session_new_with_options("user-agent", USER_AGENT, "timeout", 30, "max-conns", 2, "max-conns-per-host", 1, NULL);
	/* (feeds are asked with Accept-Encoding by libsoup's own decoder; no cookies are kept: none is added) */
	w->store = store_open(NULL);
	Job *j;
	while ((j = g_async_queue_pop(w->jobs)) != &quit_job) {
		if (w->store && !g_cancellable_is_cancelled(leaving)) {
			switch (j->kind) {
			case J_ADD: do_add(w, j); break;
			case J_FEED: do_feed(w, j); break;
			case J_ART: do_art(w, j); break;
			case J_SEARCH: do_search(w, j); break;
			case J_GET: do_get(w, j); break;
			case J_DOWNLOAD: do_download_job(w, j); break;
			}
		}
		/* (a connection kept open would wake the program when the server closes it) */
		if (g_async_queue_length(w->jobs) <= 0)
			soup_session_abort(w->soup);
		g_idle_add_full(G_PRIORITY_DEFAULT, job_done, j, NULL);
	}
	store_close(w->store);
	g_clear_object(&w->soup);
	g_main_context_pop_thread_default(c);
	return NULL;
}

static void give(Worker *w, Job *j)
{
	if (!w->jobs)
		w->jobs = g_async_queue_new();
	if (!w->thread)
		w->thread = g_thread_new(w == &slow ? "downloads" : "asking", worker_thread, w);
	if (j->by_hand || j->kind == J_SEARCH || j->kind == J_GET || j->kind == J_ADD)
		g_async_queue_push_front(w->jobs, j);     /* (someone is waiting for it) */
	else
		g_async_queue_push(w->jobs, j);
}

/* Back at the window */
static gboolean job_done(gpointer u)
{
	Job *j = u;
	if (g_cancellable_is_cancelled(leaving) || !app_window) {
		job_free(j);
		return G_SOURCE_REMOVE;
	}
	switch (j->kind) {
	case J_ADD:
	case J_FEED:
		if (j->kind == J_FEED) {
			g_hash_table_remove(asked, &j->id);
			left--;
		}
		if (j->added != ADD_FAILED || j->kind == J_FEED) {
			Show *s = j->id ? store_show(db, j->id) : NULL;
			g_autofree char *key = art_key(j->id);
			/* (a picture that didn't come is asked for again when its show is, twice a day at most, though the
			 * show may never change again) */
			if (s && s->art && !j->why && !art_get(key, ART_GRID))
				net_art(s->id, s->art);
			show_free(s);
		}
		if (j->kind == J_ADD)
			((AddFunc)j->done)(j->added, j->id, j->why);
		if (j->changed || j->why || !left)
			window_shows_changed();
		if (!left) {
			net_wanted();
			net_schedule();
		}
		break;
	case J_ART:
		if (j->changed) {
			g_autofree char *key = art_key(j->id);
			art_forget(key);
			window_art_came(j->id);
		}
		break;
	case J_SEARCH:
		if (j->serial == search_serial)
			((FoundFunc)j->done)(j->found, j->why, j->serial);
		break;
	case J_GET:
		((BytesFunc)j->done)(j->bytes, j->u);
		break;
	case J_DOWNLOAD:
		g_hash_table_remove(downloads, &j->id);
		if (j->why && j->by_hand)
			window_error(_("The episode couldn't be downloaded"), j->why);
		player_library_changed();
		list_changed(j->id);
		window_shows_changed();
		break;
	}
	job_free(j);
	return G_SOURCE_REMOVE;
}

/* ---- What the window asks ---- */

void net_start(void)
{
	leaving = g_cancellable_new();
	asked = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	downloads = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
}

void net_stop(void)
{
	if (due_timer)
		g_source_remove(due_timer);
	due_timer = 0;
	g_cancellable_cancel(leaving);
	g_mutex_lock(&lock);
	if (download_stop)
		g_cancellable_cancel(download_stop);
	g_mutex_unlock(&lock);
	Worker *both[] = {&quick, &slow};
	for (int i = 0; i < 2; i++)
		if (both[i]->thread) {
			g_async_queue_push(both[i]->jobs, &quit_job);
			g_thread_join(both[i]->thread);
			both[i]->thread = NULL;
		}
}

void net_add_show(const char *address, AddFunc done)
{
	Job *j = g_new0(Job, 1);
	j->kind = J_ADD;
	j->url = g_strdup(address);
	j->done = done;
	give(&quick, j);
}

void net_refresh(gint64 show, gboolean by_hand)
{
	gint64 now = g_get_real_time() / G_USEC_PER_SEC;
	g_autoptr(GArray) due = NULL;
	if (show) {
		due = g_array_new(FALSE, FALSE, sizeof(gint64));
		g_array_append_val(due, show);
	} else if (by_hand) {
		due = g_array_new(FALSE, FALSE, sizeof(gint64));
		g_autoptr(GPtrArray) all = store_shows(db);
		for (guint i = 0; i < all->len; i++) {
			Show *s = all->pdata[i];
			/* (even by hand, not a server asked within the last minute) */
			if (now - s->checked >= 60 || s->checked > now)
				g_array_append_val(due, s->id);
		}
	} else {
		due = store_due(db, now);
	}
	for (guint i = 0; i < due->len; i++) {
		gint64 id = g_array_index(due, gint64, i);
		if (g_hash_table_contains(asked, &id))
			continue;
		g_hash_table_add(asked, g_memdup2(&id, sizeof id));
		left++;
		Job *j = g_new0(Job, 1);
		j->kind = J_FEED;
		j->id = id;
		give(&quick, j);
	}
	if (!due->len)
		net_schedule();
}

gboolean net_refreshing(int *n)
{
	if (n)
		*n = left;
	return left > 0;
}

static gboolean on_due(gpointer u)
{
	(void)u;
	due_timer = 0;
	net_refresh(0, FALSE);
	return G_SOURCE_REMOVE;
}

void net_schedule(void)
{
	if (due_timer)
		g_source_remove(due_timer);
	due_timer = 0;
	gint64 next = store_next_due(db);
	if (!next || !app_window)
		return;
	/* (shows due close together are asked together: at most every ten minutes) */
	gint64 wait = CLAMP(next - g_get_real_time() / G_USEC_PER_SEC, 600, 12 * 3600);
	due_timer = g_timeout_add_seconds((guint)wait, on_due, NULL);
}

void net_art(gint64 show, const char *url)
{
	Job *j = g_new0(Job, 1);
	j->kind = J_ART;
	j->id = show;
	j->url = g_strdup(url);
	give(&quick, j);
}

int net_search(const char *q, FoundFunc done)
{
	Job *j = g_new0(Job, 1);
	j->kind = J_SEARCH;
	j->url = g_strdup(q);
	j->done = done;
	j->serial = ++search_serial;
	give(&quick, j);
	return j->serial;
}

void net_get(const char *url, gsize max, BytesFunc done, gpointer u)
{
	Job *j = g_new0(Job, 1);
	j->kind = J_GET;
	j->url = g_strdup(url);
	j->max = max;
	j->done = done;
	j->u = u;
	give(&quick, j);
}

void net_download(gint64 id, gboolean by_hand)
{
	if (g_hash_table_contains(downloads, &id))
		return;
	gint64 limit = (gint64)setting("limit-mb", 2000) * 1000000;
	store_clean(db, limit, setting("clean-days", 1), 0, playing ? playing->id : 0);
	Episode *e = store_episode(db, id);
	if (e && limit > 0)
		store_clean(db, limit, -1, e->size, playing ? playing->id : 0);
	episode_free_(e);
	g_mutex_lock(&lock);
	downloads_limit = limit;
	downloads_but = playing ? playing->id : 0;
	g_mutex_unlock(&lock);
	g_hash_table_add(downloads, g_memdup2(&id, sizeof id));
	Job *j = g_new0(Job, 1);
	j->kind = J_DOWNLOAD;
	j->id = id;
	j->by_hand = by_hand;
	give(&slow, j);
}

void net_download_cancel(gint64 id)
{
	g_mutex_lock(&lock);
	if (download_id == id && download_stop)
		g_cancellable_cancel(download_stop);
	g_mutex_unlock(&lock);
	/* (one still waiting: taken out of the line) */
	if (slow.jobs) {
		g_autoptr(GPtrArray) keep = g_ptr_array_new();
		Job *j;
		while ((j = g_async_queue_try_pop(slow.jobs)))
			if (j != &quit_job && j->id == id) {
				g_hash_table_remove(downloads, &id);
				job_free(j);
			} else {
				g_ptr_array_add(keep, j);
			}
		for (guint i = 0; i < keep->len; i++)
			g_async_queue_push(slow.jobs, keep->pdata[i]);
	}
}

double net_download_progress(gint64 id)
{
	if (!g_hash_table_contains(downloads, &id))
		return -1;
	g_mutex_lock(&lock);
	double p = download_id == id ? download_part : 0;
	g_mutex_unlock(&lock);
	return p;
}

gboolean net_downloading(void)
{
	return downloads && g_hash_table_size(downloads) > 0;
}

void net_wanted(void)
{
	g_autoptr(GArray) a = store_wanted(db);
	gint64 limit = (gint64)setting("limit-mb", 2000) * 1000000, size = store_downloads_size(db);
	for (guint i = 0; i < a->len; i++) {
		gint64 id = g_array_index(a, gint64, i);
		Episode *e = store_episode(db, id);
		/* (by itself, only what fits with nothing unplayed taken away) */
		gboolean fits = e && (!limit || size + e->size < limit);
		if (fits) {
			size += e->size;
			net_download(id, FALSE);
		}
		episode_free_(e);
	}
}
