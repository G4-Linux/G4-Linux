// SPDX-License-Identifier: GPL-2.0-or-later
// Podcasts: what's done right after a search's last letter is done to an episode that was found, not to the one chosen before. The whole program runs
// (its main() is podcasts_main here), with a show of its own; nothing is fetched. One case for each run. By search-at-once.sh.
#include "podcasts.h"
#include "find-hands.h"

int podcasts_main(int argc, char **argv);
static gint64 ids[4];
static const char *const NAMES[] = {"Alpha", "Bravo wharf", "Charlie", "Delta wharf"};

static gint64 id_of(const char *title)
{
	g_autoptr(GPtrArray) a = store_episodes(db, LIST_LATEST, 0, title);
	return a->len ? ((Episode *)a->pdata[0])->id : 0;
}

/* Each episode's state, as kept: "Alpha queued, Charlie played" */
static void are(const char *want)
{
	wait_ms(400);
	GString *s = g_string_new(NULL);
	for (int i = 0; i < 4; i++) {
		Episode *e = store_episode(db, ids[i]);
		if (e && (e->queued || e->state == EP_PLAYED))
			g_string_append_printf(s, "%s%s%s%s", s->len ? ", " : "", NAMES[i], e->queued ? " queued" : "", e->state == EP_PLAYED ? " played" : "");
		episode_free_(e);
	}
	g_autofree char *what = g_strdup_printf("it's to be “%s”, is", want);
	check(!strcmp(s->str, want), what, s->str);
}

/* The list draws its rows itself: the window's largest drawing area */
static void largest(GtkWidget *w, gpointer best)
{
	GtkWidget **b = best;
	if (GTK_IS_DRAWING_AREA(w) && gtk_widget_get_mapped(w) && gtk_widget_get_can_focus(w) &&
	    (!*b || gtk_widget_get_allocated_height(w) > gtk_widget_get_allocated_height(*b)))
		*b = w;
	if (GTK_IS_CONTAINER(w))
		gtk_container_forall(GTK_CONTAINER(w), largest, best);
}

static void click_first(void)
{
	GtkWidget *list = NULL;
	largest(app_window, &list);
	check(list != NULL, "there's to be", "a list");
	if (list)
		press_at(gtk_widget_get_window(list), 60, 20);
}

static void go(void)
{
	window_go("latest");
	wait_ms(300);
	list_select(ids[0]);
	check(list_selected() == ids[0], "to begin with it's to be chosen", NAMES[0]);
	key(GDK_KEY_f, GDK_CONTROL_MASK);
	CASE("Podcasts: Play Later, another one searched for") {
		letters("bravo");
		key(GDK_KEY_u, GDK_CONTROL_MASK);
		are("Bravo wharf queued");
	}
	CASE("Podcasts: Play Next, another one searched for") {
		letters("delta");
		key(GDK_KEY_U, GDK_CONTROL_MASK | GDK_SHIFT_MASK);
		are("Delta wharf queued");
	}
	CASE("Podcasts: Played, another one searched for") {
		letters("bravo");
		key(GDK_KEY_M, GDK_CONTROL_MASK | GDK_SHIFT_MASK);
		are("Bravo wharf played");
	}
	CASE("Podcasts: Played, another one searched for and waited") {
		letters("bravo");
		wait_ms(400);
		key(GDK_KEY_M, GDK_CONTROL_MASK | GDK_SHIFT_MASK);
		are("Bravo wharf played");
	}
	CASE("Podcasts: Played, nothing found") {
		letters("zulu");
		key(GDK_KEY_M, GDK_CONTROL_MASK | GDK_SHIFT_MASK);
		are("");
	}
	CASE("Podcasts: Played, itself searched for") {
		letters("alph");
		key(GDK_KEY_M, GDK_CONTROL_MASK | GDK_SHIFT_MASK);
		are("Alpha played");
	}
	CASE("Podcasts: Played, one chosen right after the last letter") {
		letters("wharf");
		list_select(ids[2]);             /* (Charlie, still in the list) */
		key(GDK_KEY_M, GDK_CONTROL_MASK | GDK_SHIFT_MASK);
		are("Charlie played");
	}
	CASE("Podcasts: Played, the same one clicked again right after the last letter") {
		letters("bravo");
		click_first();                   /* (Alpha, still in the list) */
		check(list_selected() == ids[0], "still to be chosen", NAMES[0]);
		key(GDK_KEY_M, GDK_CONTROL_MASK | GDK_SHIFT_MASK);
		are("Alpha played");
	}
	CASE("Podcasts: Play Later, then on in the list") {
		letters("wharf");
		key(GDK_KEY_u, GDK_CONTROL_MASK);
		wait_ms(400);
		check(list_selected() == ids[1] || list_selected() == ids[3], "one that was found is to be", "chosen");
		Episode *e = store_episode(db, list_selected());
		check(e && e->queued, "it's to be", "the one lined up");
		episode_free_(e);
	}
}

static void no_list(void)
{
	CASE("Podcasts: Played, while the shows are shown and no episodes") {
		window_go("shows");
		wait_ms(300);
		key(GDK_KEY_M, GDK_CONTROL_MASK | GDK_SHIFT_MASK);
		are("");
	}
	CASE("Podcasts: Played, after another page and back") {
		letters("wharf");
		window_go("downloaded");
		window_go("latest");
		letters("char");
		wait_ms(400);
		key(GDK_KEY_M, GDK_CONTROL_MASK | GDK_SHIFT_MASK);
		are("Alpha played");             /* (the keyboard is in the list by then: nothing's searched for, the first is chosen) */
	}
}

static gboolean start(gpointer u)
{
	(void)u;
	if (!app_window || !gtk_widget_get_mapped(app_window))
		return G_SOURCE_CONTINUE;
	hands_on = app_window;
	wait_ms(300);
	go();
	no_list();
	fflush(stdout);
	_exit(wrong ? 1 : 0);
}

static void fill(void)
{
	db = store_open(NULL);
	gint64 show = store_show_add(db, "http://127.0.0.1:1/feed", "Harbour Talk");
	Merge *m = store_merge_begin(db, show);
	for (int i = 0; i < 4; i++) {
		FeedEpisode e = {.guid = (char *)NAMES[i], .title = (char *)NAMES[i], .url = (char *)"http://127.0.0.1:1/a.mp3", .type = (char *)"audio/mpeg",
				 .published = 1797000000 - i * 1000, .duration = 60};
		store_merge_episode(&e, m);
	}
	FeedShow f = {.title = (char *)"Harbour Talk", .episodes = 4, .feed = TRUE};
	int fresh;
	store_merge_end(m, &f, NULL, NULL, 86400, &fresh);
	for (int i = 0; i < 4; i++)
		ids[i] = id_of(NAMES[i]);
	store_close(db);
	db = NULL;
}

int main(int argc, char **argv)
{
	which = argv[1];
	fill();
	argv[1] = argv[0];
	g_timeout_add(50, start, NULL);
	return podcasts_main(argc - 1, argv + 1);
}
