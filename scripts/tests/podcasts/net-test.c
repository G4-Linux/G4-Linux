/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Podcasts' own net.c, store.c and feed.c without a window, against net-server.py: a feed that comes a few bytes at a
 * time, one that never ends, and one whose server sends http on to https. podcasts.sh builds and runs it:
 *
 *   net-test PORT redirect | slow | hasty | gone      (hasty: built with -DPATIENCE=2) */
#include "podcasts.h"
#include <libxml/parser.h>
#include <stdio.h>

/* The window's side of things */
GtkWidget *app_window = (GtkWidget *)1;
Episode *playing;
gboolean player_on, player_paused, player_waiting;
static int refreshed;
void window_error(const char *a, const char *b) { g_print("  %s: %s\n", a, b); }
void window_shows_changed(void) { refreshed++; }
void window_art_came(gint64 s) { (void)s; }
void player_library_changed(void) {}
void list_changed(gint64 e) { (void)e; }
int setting(const char *k, int o) { (void)k; return o; }

static GMainLoop *loop;
static AddResult last;
static gint64 last_id;
static int bad;

static void ok(const char *what, gboolean good, const char *more)
{
	g_print("%s%s%s%s%s\n", good ? "ok    " : "FAIL  ", what, more ? "  (" : "", more ? more : "", more ? ")" : "");
	bad += !good;
}

static void added(AddResult r, gint64 show, const char *why)
{
	last = r;
	last_id = show;
	if (why)
		g_print("  it says: %s\n", why);
	g_main_loop_quit(loop);
}

static gint64 add(const char *url)
{
	net_add_show(url, added);
	g_main_loop_run(loop);
	return last_id;
}

static gboolean quit(gpointer u) { (void)u; g_main_loop_quit(loop); return G_SOURCE_REMOVE; }
static void rest(guint ms) { g_timeout_add(ms, quit, NULL); g_main_loop_run(loop); }

static int count(gint64 show)
{
	g_autoptr(GPtrArray) a = store_episodes(db, LIST_SHOW, show, NULL);
	return (int)a->len;
}

static gboolean refreshes_within(int seconds)
{
	int l;
	for (int i = 0; i < seconds * 10 && net_refreshing(&l); i++)
		rest(100);
	return !net_refreshing(&l);
}

static char *words(const char *f, ...) G_GNUC_PRINTF(1, 2);
static char *words(const char *f, ...)
{
	static char t[4][300];
	static int i;
	va_list a;
	va_start(a, f);
	i = (i + 1) % 4;
	vsnprintf(t[i], sizeof t[i], f, a);
	va_end(a);
	return t[i];
}

static void redirect(const char *port)
{
	gint64 plain = add(words("http://localhost:%s/plain.xml", port));
	ok("a feed at an http address", last == ADD_OK && count(plain) == 5, NULL);
	gint64 id = add(words("http://localhost:%s/sent-on.xml", port));
	Show *s = store_show(db, id);
	ok("one whose server sends http on to https is added", last == ADD_OK && s && id != plain && count(id) == 5, NULL);
	ok("and its https address is remembered", s && g_str_has_prefix(s->url, "https://"), s ? s->url : "no show");
	show_free(s);
	gint64 again = add(words("https://localhost:%s/sent-on.xml", port));
	ok("its https address is the show there is", last == ADD_HAVE && again == id, NULL);
	again = add(words("http://localhost:%s/sent-on.xml", port));
	ok("and so is the http one", last == ADD_HAVE && again == id, NULL);
	again = add(words("http://localhost:%s/to-plain.xml", port));
	ok("an address that leads to another show here is that show", last == ADD_HAVE && again == plain, NULL);
	g_autoptr(GPtrArray) all = store_shows(db);
	ok("two shows, then", all->len == 2, words("%u", all->len));
}

/* Something the window's thread does while the feed comes: how long it stood still, and whether it's kept */
static void meanwhile(const char *what, gint64 since, gboolean kept)
{
	double took = (double)(g_get_monotonic_time() - since) / G_USEC_PER_SEC;
	ok(what, took < 1 && kept, words("%.2f s, %s", took, kept ? "kept" : "NOT kept"));
}

static void slow(const char *port)
{
	gint64 id = add(words("http://localhost:%s/slow.xml?first=5", port));
	g_autoptr(GPtrArray) eps = store_episodes(db, LIST_SHOW, id, NULL);
	ok("a show is added", last == ADD_OK && eps->len == 5, NULL);
	if (eps->len != 5)
		return;
	Episode *e = eps->pdata[0], *f = eps->pdata[1];
	int l;
	net_refresh(id, TRUE);           /* (from now on it drips: about ten seconds of it, with a sixth episode) */
	rest(1500);
	ok("its feed is coming", net_refreshing(&l) && count(id) == 5, NULL);
	gint64 t = g_get_monotonic_time();
	store_set_played(db, e->id, TRUE);
	Episode *n = store_episode(db, e->id);
	meanwhile("Mark as Played", t, n->state == EP_PLAYED);
	episode_free_(n);
	t = g_get_monotonic_time();
	store_queue_add(db, e->id, FALSE);
	store_queue_add(db, f->id, FALSE);
	meanwhile("Play Later, twice", t, store_queue_first(db) == e->id);
	t = g_get_monotonic_time();
	g_autoptr(GArray) order = g_array_new(FALSE, FALSE, sizeof(gint64));
	g_array_append_val(order, f->id);
	g_array_append_val(order, e->id);
	store_queue_order(db, order);
	meanwhile("another order in Up Next", t, store_queue_first(db) == f->id);
	t = g_get_monotonic_time();
	store_set_place(db, f->id, 321, 0);
	n = store_episode(db, f->id);
	meanwhile("the place in what's playing", t, n->pos > 300);
	episode_free_(n);
	ok("the feed was still coming all the while", net_refreshing(&l), NULL);
	ok("the feed comes to its end", refreshes_within(40), NULL);
	ok("the new episode is there", count(id) == 6, words("%d episodes", count(id)));
	n = store_episode(db, e->id);
	ok("and what was done meanwhile stayed", n->state == EP_PLAYED && store_queue_first(db) == f->id, NULL);
	episode_free_(n);

	/* Removed while its feed comes: nothing of it comes back */
	net_refresh(id, TRUE);
	rest(1500);
	ok("asked again, it's coming", net_refreshing(&l), NULL);
	t = g_get_monotonic_time();
	store_show_remove(db, id);
	g_autoptr(GPtrArray) all = store_shows(db);
	meanwhile("the show removed", t, all->len == 0);
	refreshes_within(40);
	ok("no episodes of a show that's gone", count(id) == 0, words("%d", count(id)));
}

static void hasty(const char *port)
{
	gint64 id = add(words("http://localhost:%s/endless.xml?first=5", port));
	ok("a show is added", last == ADD_OK && count(id) == 5, NULL);
	gint64 t = g_get_monotonic_time();
	net_refresh(id, TRUE);
	gboolean done = refreshes_within(30);
	ok("a feed that never ends isn't waited for without end", done, words("%.1f s", (double)(g_get_monotonic_time() - t) / G_USEC_PER_SEC));
	Show *s = store_show(db, id);
	ok("the show says why, and keeps what it had", s && s->error && count(id) == 5, s && s->error ? s->error : "nothing said");
	show_free(s);
	gint64 other = add(words("http://localhost:%s/plain.xml", port));
	ok("others can be asked for again", last == ADD_OK && count(other) == 5, NULL);
}

/* What's in the downloads' folder */
static int kept(void)
{
	g_autofree char *d = g_build_filename(data_dir(), "downloads", NULL);
	g_autoptr(GDir) in = g_dir_open(d, 0, NULL);
	int n = 0;
	while (in && g_dir_read_name(in))
		n++;
	return n;
}

static void gone(const char *port)
{
	for (int large = 0; large < 2; large++) {
		gint64 id = add(words("http://localhost:%s/two.xml", port));
		g_autoptr(GPtrArray) eps = store_episodes(db, LIST_SHOW, id, NULL);
		ok("a show is added", last == ADD_OK && eps->len == 2, NULL);
		if (eps->len != 2)
			return;
		Episode *e = eps->pdata[0], *f = eps->pdata[1];
		net_download(large == (strstr(e->url, "large") != NULL) ? e->id : f->id, TRUE);
		for (int i = 0; i < 100 && !kept(); i++)
			rest(100);
		rest(1000);
		ok(large ? "a large episode is coming" : "an episode is coming", kept() > 0, NULL);
		store_show_remove(db, id);
		int tenths = 0;
		for (; tenths < 100 && kept(); tenths++)
			rest(100);
		ok(large ? "its show is removed: it stops, and nothing of it stays" : "its show is removed: the file doesn't stay when it's all here",
		   !kept(), words("%d kept after %.1f s", kept(), tenths / 10.0));
	}
}

int main(int argc, char **argv)
{
	if (argc < 3)
		return 2;
	setvbuf(stdout, NULL, _IOLBF, 0);
	g4_tr_init();
	xmlInitParser();
	loop = g_main_loop_new(NULL, FALSE);
	g_autoptr(GError) e = NULL;
	db = store_open(&e);
	if (!db) {
		g_print("FAIL  the library can't be opened: %s\n", e->message);
		return 1;
	}
	net_start();
	(!strcmp(argv[2], "redirect") ? redirect : !strcmp(argv[2], "slow") ? slow : !strcmp(argv[2], "gone") ? gone : hasty)(argv[1]);
	net_stop();
	store_close(db);
	return bad != 0;
}
