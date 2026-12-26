/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * tabsleep.h: tabs in the background load one after another.
 * (A part of g4-browser.c.)
 *
 * LOADING. The page in front first, then the others, as many at a time as the Mac has processors, two at most. Eight
 * at once on one processor and one disk meant that none came, and the window itself didn't answer for more than a
 * minute. The next one begins when the processors have time to spare: a page has often much to do when all of it is
 * there, and one that computes says nothing for a long while. One that waits for its server leaves the processors
 * alone, so after a while it doesn't hold up the next. A click on a tab loads it at once. While memory is short the
 * rest wait until they're clicked.
 */
#define TABS_STUCK 15                         /* seconds without getting further: a page on a G4 may well need a minute, but it goes on */
#define TABS_LOOK 500                         /* milliseconds from one look at who may load next to the following one */
#define TABS_IDLE 0.3                         /* time to spare: the processors had this much of the last two looks free */
#define TABS_LATEST 60                        /* without it the next one begins all the same, so many seconds after the last began or
					       * had loaded, for each that still loads: a fixed time would pile them up on a slow Mac */
#define TABS_LATEST_LOADED 15                 /* and after so many, if none loads: a page in front may move all the time */
#ifndef TABS_MEMINFO
#define TABS_MEMINFO "/proc/meminfo"
#endif
#ifndef TABS_STAT
#define TABS_STAT "/proc/stat"
#endif

typedef struct {
	gboolean waiting;      /* hasn't begun to load: its address is in "first-page" */
	double further;        /* when it got further with loading */
} Rest;

static guint tabs_next_soon;

static void load_in(WebKitWebView *v, const char *uri);
static gboolean tabs_next(gpointer unused);

static Rest *rest_of(WebKitWebView *v)
{
	Rest *r = g_object_get_data(G_OBJECT(v), "rest");
	if (!r) {
		r = g_new0(Rest, 1);
		g_object_set_data_full(G_OBJECT(v), "rest", r, g_free);
	}
	return r;
}

static double tabs_now(void) { return g_get_monotonic_time() / 1e6; }

static void tab_dim(WebKitWebView *v, gboolean dim)
{
	GtkWidget *label = g_object_get_data(G_OBJECT(v), "label");
	if (label)
		gtk_widget_set_opacity(label, dim ? 0.5 : 1.0);
}

/* ---- Is memory short? With 1 GB or less, that's said early; with more, only when it really is. ---- */

static gboolean memory_short(void)
{
	g_autofree char *s = NULL;
	if (!g_file_get_contents(TABS_MEMINFO, &s, NULL, NULL))
		return FALSE;
	const char *t = strstr(s, "MemTotal:"), *a = strstr(s, "MemAvailable:");
	double total = t ? g_ascii_strtod(t + 9, NULL) : 0, left = a && total > 0 ? g_ascii_strtod(a + 13, NULL) * 100 / total : 100;
	return total <= 1100 * 1024 ? left < 25 : left < 10;
}

/* How much of the time since the last call the processors had nothing to do, 0 to 1; at the first, 0. (The time the disk
 * is waited for isn't free.) before: all their time, and the idle, for whoever asks to keep. */
static double processors_idle(guint64 before[2])
{
	g_autofree char *s = NULL;
	guint64 all = 0, idle = 0;
	if (!g_file_get_contents(TABS_STAT, &s, NULL, NULL) || strncmp(s, "cpu ", 4))
		return 0;
	char *p = s + 4;
	for (int i = 0; i < 8; i++) {   /* user, nice, system, idle, iowait, irq, softirq, steal */
		guint64 n = g_ascii_strtoull(p, &p, 10);
		all += n;
		if (i == 3)
			idle = n;
	}
	double share = before[0] && all > before[0] ? (double)(idle - before[1]) / (all - before[0]) : 0;
	before[0] = all;
	before[1] = idle;
	return share;
}

/* ---- Loading, one after another ---- */

/* The next page that waits, if it's its turn and there's memory for it. */
static gboolean tabs_next(gpointer unused)
{
	(void)unused;
	static guint64 before[2];
	static double idle_before, changed;
	static int were = -1;         /* so many loaded at the last look (-1: none waited, nobody looked), and when that changed */
	tabs_next_soon = 0;
	WebKitWebView *next = NULL;
	int loading = 0, stuck = 0, at_once = CLAMP(sysconf(_SC_NPROCESSORS_ONLN), 1, 2);
	double now = tabs_now(), idle = processors_idle(before), latest = 0;
	for (GList *l = views; l; l = l->next) {   /* (the newest is the first) */
		if (rest_of(l->data)->waiting)
			next = l->data;
		else if (webkit_web_view_is_loading(l->data))
			now - rest_of(l->data)->further < TABS_STUCK ? loading++ : stuck++;
		latest = MAX(latest, rest_of(l->data)->further);
	}
	if (!next) {
		before[0] = idle_before = 0;
		were = -1;
		return G_SOURCE_REMOVE;
	}
	if (loading + stuck != were) {
		changed = were < 0 ? latest : now;
		were = loading + stuck;
	}
	gboolean free_time = (idle + idle_before) / 2 >= TABS_IDLE || now - changed > (were ? TABS_LATEST * were : TABS_LATEST_LOADED);
	idle_before = idle;
	if (loading < at_once && free_time && !memory_short()) {
		g_autofree char *uri = g_strdup(g_object_get_data(G_OBJECT(next), "first-page"));
		load_in(next, uri);
	}
	tabs_next_soon = g_timeout_add(TABS_LOOK, tabs_next, NULL);
	return G_SOURCE_REMOVE;
}

/* A page in the background: it loads when it's its turn, or when it's clicked. Until then its tab shows the address. */
static void tab_waits(WebKitWebView *v)
{
	GtkWidget *label = g_object_get_data(G_OBJECT(v), "label");
	const char *uri = g_object_get_data(G_OBJECT(v), "first-page"), *host = uri ? strstr(uri, "://") : NULL;
	rest_of(v)->waiting = TRUE;
	if (label && uri)
		gtk_label_set_text(GTK_LABEL(label), !strcmp(uri, START_PAGE) ? "New tab" : host && host[3] != '/' ? host + 3 : uri);
	tab_dim(v, TRUE);
	if (!tabs_next_soon)
		tabs_next_soon = g_timeout_add(500, tabs_next, NULL);
}

/* It loads, whoever asked for it. */
static void tab_begins(WebKitWebView *v)
{
	Rest *r = rest_of(v);
	r->further = tabs_now();
	if (r->waiting) {
		r->waiting = FALSE;
		tab_dim(v, FALSE);
	}
}

/* ---- What g4-browser.c tells ---- */

/* It's in front. */
static void tab_shown(WebKitWebView *v)
{
	if (rest_of(v)->waiting) {
		g_autofree char *uri = g_strdup(g_object_get_data(G_OBJECT(v), "first-page"));
		load_in(v, uri);
	}
}

/* Its title, address or progress has changed. TRUE: the tab is to stay as it looks. */
static gboolean tab_changed(WebKitWebView *v)
{
	Rest *r = rest_of(v);
	if (r->waiting)
		return TRUE;
	r->further = tabs_now();
	return FALSE;
}
