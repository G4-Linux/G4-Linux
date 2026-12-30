/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * tabsleep.h: tabs in the background: they load one after another, and give their memory back when it gets short.
 * (A part of g4-browser.c.)
 *
 * LOADING. The page in front first, then the others, as many at a time as the Mac has processors, two at most. Eight
 * at once on one processor and one disk meant that none came, and the window itself didn't answer for more than a
 * minute. The next one begins when the processors have time to spare: a page has often much to do when all of it is
 * there, and one that computes says nothing for a long while. One that waits for its server leaves the processors
 * alone, so after a while it doesn't hold up the next. A click on a tab loads it at once. While memory is short the
 * rest wait until they're clicked.
 *
 * PUTTING AWAY. Each page has a process of its own, 30 MB and more, and works in the background too. When memory gets
 * short, the tab that hasn't been looked at for longest is put away: its process moves its own memory out (putaway.h),
 * into the compressed memory, which takes a half or less of it. The page lives on, and takes back what it needs when it's
 * clicked: on a PowerBook a news page was there again after 0.4 seconds, and loading it takes 7. One at a time, and only
 * as many as it takes.
 *
 * Only while there's room for all of it in the compressed memory. On a disk it would come back 4 KB at a time: only for a
 * tab left for half an hour, never on a disk that turns, and that swap stays half empty for what the Mac itself needs.
 * One that takes its memory back while nobody looks (it has much to do) isn't put away again.
 *
 * SLEEPING. When nothing is left to put away, or there's no room, and memory is still short, the tab that hasn't been
 * looked at for longest goes to sleep: its process ends; its title, address, history
 * and place on the page stay. A click loads it again, from the cache where it can. One at a time, and only as many
 * as it takes.
 *
 * Neither, ever: the tab in front of a window; one that's loading, has a download going, or a film or sound that has begun; one with
 * something typed into it, or that wants to ask before it's left; the answer to a sent form, for that would have to be
 * sent again; one that shares its process with the page that opened it; the Browser's own
 * words that a page didn't come or needed too much memory, for waking would load that page again; one that was in front a moment ago. A page that
 * changes its title in the background (somebody has written) sleeps only when no other is left.
 *
 * AFTER THE MAC'S OWN SLEEP. A page that was still loading when the lid was closed waits on a connection that's long dead, and nothing
 * tells it so: it would wait until somebody presses Reload. If nothing more of it comes when the Mac is awake and has a network, it's
 * loaded again, once. Not one that's there but for a picture or so: somebody may be reading it. And never when a form was sent, for
 * that would send it again.
 */
#include <sys/stat.h>
#include <sys/sysmacros.h>

#define TABS_PRESSURE "some 300000 2000000"   /* the kernel says so when 0.3 s in 2 are lost waiting for memory */
#define TABS_PRESSURE_WITHIN 7                /* twice in so many seconds, and it counts */
#define TABS_NEXT 4                           /* seconds from one to the next, for the memory to come back */
#define TABS_ANSWER 6                         /* seconds a page has to say whether it may sleep */
#define TABS_KEPT 300                         /* seconds until a page that's not to sleep is asked again */
#define TABS_STUCK 15                         /* seconds without getting further: a page on a G4 may well need a minute, but it goes on */
#define TABS_LOOK 500                         /* milliseconds from one look at who may load next to the following one */
#define TABS_IDLE 0.3                         /* time to spare: the processors had this much of the last two looks free */
#define TABS_LATEST 60                        /* without it the next one begins all the same, so many seconds after the last began or
					       * had loaded, for each that still loads: a fixed time would pile them up on a slow Mac */
#define TABS_LATEST_LOADED 15                 /* and after so many, if none loads: a page in front may move all the time */
#ifndef TABS_LEFT_AGO                         /* (the test has its own) */
#define TABS_LEFT_AGO 120                     /* seconds since a tab was in front */
#endif
#ifndef TABS_MEMINFO
#define TABS_MEMINFO "/proc/meminfo"
#endif
#ifndef TABS_STAT
#define TABS_STAT "/proc/stat"
#endif
#ifndef TABS_SLEPT                            /* (the test has its own) */
#define TABS_SLEPT 3                          /* seconds of the Mac's sleep that count: the two clocks aren't read at the same moment */
#endif
#ifndef TABS_LOST
#define TABS_LOST 8                           /* seconds without anything, awake and with a network: the rest of the page won't come */
#define TABS_NOW_AND_THEN 15
#endif
#ifndef TABS_ONLINE
#define TABS_ONLINE g_network_monitor_get_network_available(g_network_monitor_get_default())
#endif
#define TABS_TITLED 600                       /* seconds since it changed its title by itself */
#define TABS_AWAY_WAIT 20                     /* seconds a page has to put its memory away */
#define TABS_AWAY_LEAST 8192                  /* KB: less isn't worth it */
#define TABS_AWAY_TAKES 0.65                  /* and it's not worth it if the compressed memory takes more than this much of what's in it */
#define TABS_AWAY_GUESS 0.4                   /* until there's enough in it to tell */
#define TABS_WAKES 10                         /* seconds after a tab that was away is clicked: the kernel says that memory is waited for, but it's only coming back */
#ifndef TABS_LONG_AGO
#define TABS_LONG_AGO 1800                    /* seconds since a tab was in front, for the disk */
#endif
#ifndef TABS_SWAPS
#define TABS_SWAPS "/proc/swaps"
#define TABS_ZRAM "/sys/block/%s/mm_stat"
#define TABS_STATUS "/proc/%d/status"
#define TABS_TURNS "/sys/class/block/%s/queue/rotational"
#endif

typedef struct {
	gboolean waiting;      /* hasn't begun to load: its address is in "first-page" */
	gboolean asleep, seen, shared;
	int downloads;
	double left;           /* when it was in front last, or had loaded */
	double titled;         /* when it changed its title in the background */
	double not_before;     /* it's not to sleep, or didn't answer: not asked again until then */
	double further;        /* when it got further with loading */
	char *sent;            /* the address a form was sent to */
	gboolean answer;       /* this page is what came back */
	int pid;               /* its process, once it's known (g4-browser.c says how) */
	int number;            /* WebKit's number of the process its page is in, as the page says it (giveway.h) */
	gboolean started, written;   /* it has one; somebody has typed into this page */
	gboolean ours, ours_next;   /* the Browser's own words are shown: that a page didn't come, or needed too much memory */
	char *at;              /* its place, as JavaScript: "x, y" */
	gboolean put_back;     /* woken: to its place, once it has loaded */
	double silent, silent_until;   /* it doesn't answer: since when, or 0; and not to be said before (noanswer.h) */
	double asked;                  /* when the Browser asked it last */
	gint64 begun;          /* when it last began to load, seconds */
	gint64 plain;          /* opened again without JavaScript's compiler after a crash: when (compiler.h) */
	double away;           /* its memory was put away: when, or 0 */
	gboolean going;        /* it's being put away */
	gboolean restless;     /* it took its memory back by itself, or none went */
	long away_kb;          /* so much was out at the end */
	double slept;          /* how long the Mac had slept in all when it began to load, or was looked at last */
	double lost;           /* it was loading while the Mac slept: when it had got further last, or 0 */
	char *next, *meant;    /* the address WebKit asked about last; the one the page that loads now began with */
} Rest;

static gboolean tabs_may_sleep = TRUE;
static guint tabs_again, tabs_next_soon, tabs_lost_soon;
static WebKitWebView *tabs_asked;             /* the one that's asked just now whether it may sleep */
static double tabs_asked_at, tabs_pressed[2];
static double tabs_wake_until;                /* one that was away comes back: until then memory is waited for because of that */

static void load_in(WebKitWebView *v, const char *uri);
static void load_as_it_is(WebKitWebView *v, const char *uri);
static gboolean tabs_look(gpointer unused);
static gboolean tabs_next(gpointer unused);
static int process_numbered(int number);      /* (giveway.h) */

static void rest_free(gpointer p)
{
	g_free(((Rest *)p)->sent);
	g_free(((Rest *)p)->at);
	g_free(((Rest *)p)->next);
	g_free(((Rest *)p)->meant);
	g_free(p);
}

static Rest *rest_of(WebKitWebView *v)
{
	Rest *r = g_object_get_data(G_OBJECT(v), "rest");
	if (!r) {
		r = g_new0(Rest, 1);
		g_object_set_data_full(G_OBJECT(v), "rest", r, rest_free);
	}
	return r;
}

static double tabs_now(void) { return g_get_monotonic_time() / 1e6; }

/* How long the Mac has slept since it was started, in seconds: one clock goes on meanwhile, the other stands still. (elogind tells
 * of a sleep, but not of a closed lid's: that one is g4-sleep's.) */
static double mac_slept(void)
{
	struct timespec awake, all;
	if (clock_gettime(CLOCK_MONOTONIC, &awake) || clock_gettime(CLOCK_BOOTTIME, &all))
		return 0;
	return (double)(all.tv_sec - awake.tv_sec) + (all.tv_nsec - awake.tv_nsec) / 1e9;
}

static void tab_dim(WebKitWebView *v, gboolean dim)
{
	GtkWidget *label = g_object_get_data(G_OBJECT(v), "label");
	if (label)
		gtk_widget_set_opacity(label, dim ? 0.5 : 1.0);
}

static gboolean in_front(WebKitWebView *v)
{
	GtkWidget *nb = gtk_widget_get_ancestor(GTK_WIDGET(v), GTK_TYPE_NOTEBOOK);
	return !nb || gtk_notebook_get_nth_page(GTK_NOTEBOOK(nb), gtk_notebook_get_current_page(GTK_NOTEBOOK(nb))) == GTK_WIDGET(v);
}

/* ---- Is memory short? With 1 GB or less, that's said early; with more, only when it really is. ---- */

static gboolean memory_short(void)
{
	g_autofree char *s = NULL;
	if (!g_file_get_contents(TABS_MEMINFO, &s, NULL, NULL))
		return FALSE;
	const char *t = strstr(s, "MemTotal:"), *a = strstr(s, "MemAvailable:");
	double total = t ? g_ascii_strtod(t + 9, NULL) : 0, left = a && total > 0 ? g_ascii_strtod(a + 13, NULL) * 100 / total : 100;
	gboolean pressed = tabs_pressed[0] > 0 && tabs_now() - tabs_pressed[0] < TABS_PRESSURE_WITHIN;
	return total <= 1100 * 1024 ? left < 25 || (pressed && left < 60) : left < 10 || (pressed && left < 20);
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
		gtk_label_set_text(GTK_LABEL(label), own_page(uri) ? "New tab" : host && host[3] != '/' ? host + 3 : uri);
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

/* ---- Sleeping ---- */

static gboolean may_sleep(WebKitWebView *v)
{
	Rest *r = rest_of(v);
	const char *uri = webkit_web_view_get_uri(v);
	double now = tabs_now();
	return !r->asleep && !r->waiting && !r->shared && !r->downloads && !r->answer && !r->ours && now >= r->not_before &&
	       uri && *uri && !in_front(v) && !webkit_web_view_is_loading(v) && (!r->seen || now - r->left > TABS_LEFT_AGO) &&
	       !webkit_web_view_is_playing_audio(v) &&
	       webkit_web_view_get_camera_capture_state(v) == WEBKIT_MEDIA_CAPTURE_STATE_NONE &&
	       webkit_web_view_get_microphone_capture_state(v) == WEBKIT_MEDIA_CAPTURE_STATE_NONE;
}

/* ---- Putting away ---- */

/* The number behind a word in one of the kernel's lists; -1: it isn't there. */
static long kernel_kb(const char *s, const char *word)
{
	const char *p = s ? strstr(s, word) : NULL;
	return p ? strtol(p + strlen(word), NULL, 10) : -1;
}

/* Has the disk that this file is on parts that turn? If there's no telling, yes. */
static gboolean disk_turns(const char *path)
{
	struct stat st;
	char at[64];
	if (stat(path, &st))
		return TRUE;
	dev_t d = S_ISBLK(st.st_mode) ? st.st_rdev : st.st_dev;
	g_snprintf(at, sizeof at, "/sys/dev/block/%u:%u", major(d), minor(d));
	g_autofree char *real = realpath(at, NULL);
	for (int up = 0; real && up < 2; up++) {      /* (a partition lies in its disk's folder) */
		g_autofree char *name = g_path_get_basename(real), *s = NULL;
		g_autofree char *file = g_strdup_printf(TABS_TURNS, name);
		if (g_file_get_contents(file, &s, NULL, NULL))
			return *s != '0';
		char *slash = strrchr(real, '/');
		if (slash)
			*slash = 0;
	}
	return TRUE;
}

/* Is there room for so many KB, and does it help? long_ago: the disk will do too. */
static gboolean room_for(long kb, gboolean long_ago)
{
	g_autofree char *s = NULL;
	if (!g_file_get_contents(TABS_SWAPS, &s, NULL, NULL))
		return FALSE;
	long fast = 0, fast_size = 0, size = 0, used = 0;
	gboolean turns = FALSE;
	double takes = TABS_AWAY_GUESS;
	g_auto(GStrv) lines = g_strsplit(s, "\n", -1);
	for (int i = 0; lines[i]; i++) {
		char name[256], kind[32];
		long all, in;
		if (sscanf(lines[i], "%255s %31s %ld %ld", name, kind, &all, &in) != 4)
			continue;      /* (the first line has the words) */
		if (!strncmp(name, "/dev/zram", 9)) {
			g_autofree char *file = g_strdup_printf(TABS_ZRAM, name + 5), *m = NULL;
			double what, packed, takes_up;
			fast += all - in;
			fast_size += all;
			if (g_file_get_contents(file, &m, NULL, NULL) && sscanf(m, "%lf %lf %lf", &what, &packed, &takes_up) == 3 && what > 16 << 20)
				takes = takes_up / what;
		} else {
			size += all;
			used += in;
			turns |= disk_turns(name);
		}
	}
	/* (Without a swap file a quarter stays free: it's all that the page in front has to grow into, and standstill.h looks at it.) */
	if (fast > kb + (size ? kb / 10 : fast_size / 4))
		return takes <= TABS_AWAY_TAKES;
	return long_ago && size && !turns && used + kb <= size / 2;
}

/* Its process, if this tab has one to itself; and how much of its own memory is there and out, in KB. */
static int tab_memory(WebKitWebView *v, long *there, long *out)
{
	Rest *r = rest_of(v);
	for (GList *l = views; l; l = l->next)
		if (l->data != v && r->number && rest_of(l->data)->number == r->number)
			return 0;
	int pid = r->number ? process_numbered(r->number) : 0;
	g_autofree char *path = g_strdup_printf(TABS_STATUS, pid), *s = NULL;
	if (!pid || !g_file_get_contents(path, &s, NULL, NULL))
		return 0;
	*there = kernel_kb(s, "RssAnon:");
	*out = kernel_kb(s, "VmSwap:");
	return *there >= 0 && *out >= 0 ? pid : 0;
}

/* (tabs_tidy has asked may_sleep) */
static gboolean may_go_away(WebKitWebView *v)
{
	Rest *r = rest_of(v);
	long there, out;
	if (r->restless || r->going || !tab_memory(v, &there, &out))
		return FALSE;
	if (r->away > 0) {
		if (out >= r->away_kb / 2)
			return FALSE;
		g_debug("took its memory back: %s", webkit_web_view_get_uri(v));
		r->away = 0;
		r->restless = TRUE;
		return FALSE;
	}
	return there >= TABS_AWAY_LEAST && room_for(there, r->seen && tabs_now() - r->left > TABS_LONG_AGO);
}

static void tab_puts_away(WebKitWebView *v)
{
	rest_of(v)->going = TRUE;
	g_debug("is put away: %s", webkit_web_view_get_uri(v));
	webkit_web_view_send_message_to_page(v, webkit_user_message_new("g4-put-away", NULL), NULL, NULL, NULL);
	if (tabs_again)
		g_source_remove(tabs_again);
	tabs_again = g_timeout_add_seconds(TABS_AWAY_WAIT, tabs_look, NULL);
}

/* Its process says that it has done so. (The other pages' processes may say what they like: only one that was asked.) */
static void tab_is_away(WebKitWebView *v)
{
	Rest *r = rest_of(v);
	long there, out;
	if (!r->going)
		return;
	r->going = FALSE;
	if (tab_memory(v, &there, &out) && out >= TABS_AWAY_LEAST && out >= there / 4) {
		r->away = tabs_now();
		r->away_kb = out;
	} else {
		r->restless = TRUE;
	}
	tabs_pressed[0] = tabs_pressed[1] = 0;      /* (is memory still waited for, now?) */
	g_debug("%s: %s", r->away > 0 ? "is away" : "couldn't be put away", webkit_web_view_get_uri(v));
	if (tabs_again)
		g_source_remove(tabs_again);
	tabs_again = g_timeout_add_seconds(1, tabs_look, NULL);
}

/* It's clicked. What it needs comes back as it touches it: asking the kernel for all of it at once took three times as long.
 * (A tab left for so short a time that it's still going out stays: tabs_tidy() doesn't take one that was in front a moment ago.) */
static void tab_comes_back(WebKitWebView *v)
{
	Rest *r = rest_of(v);
	if (r->going) {
		webkit_web_view_send_message_to_page(v, webkit_user_message_new("g4-stay", NULL), NULL, NULL, NULL);
		if (tabs_again)
			g_source_remove(tabs_again);
		tabs_again = g_timeout_add_seconds(TABS_NEXT, tabs_look, NULL);
	}
	if (r->going || r->away > 0) {
		tabs_wake_until = tabs_now() + TABS_WAKES;
		tabs_pressed[0] = tabs_pressed[1] = 0;
	}
	r->going = r->restless = FALSE;
	r->away = 0;
}

static void tab_sleeps(WebKitWebView *v)
{
	rest_of(v)->asleep = TRUE;
	rest_of(v)->away = 0;
	rest_of(v)->going = FALSE;
	tab_dim(v, TRUE);
	g_debug("asleep: %s", webkit_web_view_get_uri(v));
	webkit_web_view_terminate_web_process(v);
	if (!tabs_again)
		tabs_again = g_timeout_add_seconds(TABS_NEXT, tabs_look, NULL);
}

/* Asked in the page: "kept" if something in it would be lost, or it wants to ask before it's left; else where it is.
 * (In a world of its own: none of the page's scripts see it, but its beforeunload is called, as when it's closed. A
 * film counts from its start to its end: the engine holds a silent one by itself while its tab is hidden, and here none
 * starts without a click.) */
static const char tab_question[] =
	"(function () {"
	"	function kept(w) {"
	"		var d = w.document, l = d.querySelectorAll('input,textarea,select,video,audio,[contenteditable]'), i, e, t;"
	"		for (i = 0; i < l.length; i++) {"
	"			e = l[i]; t = e.localName;"
	"			if (t == 'video' || t == 'audio') { if (e.currentTime > 0 && !e.ended) return true; }"
	"			else if (t == 'select') { for (var o of e.options) if (o.selected != o.defaultSelected && e.selectedIndex > 0) return true; }"
	"			else if (t == 'input' && (e.type == 'checkbox' || e.type == 'radio')) { if (e.checked != e.defaultChecked) return true; }"
	"			else if (t == 'input' && e.type == 'hidden') continue;"
	"			else if (t == 'input' || t == 'textarea') { if (e.value != e.defaultValue) return true; }"
	"			else if (e.isContentEditable && e.textContent.trim()) return true;"
	"		}"
	"		e = d.createEvent('BeforeUnloadEvent'); e.initEvent('beforeunload', false, true); w.dispatchEvent(e);"
	"		if (e.defaultPrevented || (typeof e.returnValue == 'string' && e.returnValue)) return true;"
	"		for (i = 0; i < w.frames.length; i++) {"
	"			try { w.frames[i].document.body; } catch (x) { continue; }"
	"			if (kept(w.frames[i])) return true;"
	"		}"
	"		return false;"
	"	}"
	"	return kept(window) ? 'kept' : scrollX + ', ' + scrollY;"
	"})()";

static void on_tab_answers(GObject *o, GAsyncResult *res, gpointer unused)
{
	(void)unused;
	WebKitWebView *v = WEBKIT_WEB_VIEW(o);
	Rest *r = rest_of(v);
	g_autoptr(JSCValue) a = webkit_web_view_evaluate_javascript_finish(v, res, NULL);
	g_autofree char *s = a ? jsc_value_to_string(a) : NULL;
	gboolean late = tabs_asked != v;
	if (!late)
		tabs_asked = NULL;
	if (s && g_ascii_isdigit(*s)) {
		g_free(r->at);
		r->at = g_steal_pointer(&s);
		if (!late && may_sleep(v)) {
			if (may_go_away(v)) {
				tab_puts_away(v);
				return;
			}
			tab_sleeps(v);
		}
	} else {   /* (no answer at all: its scripts are off, and nobody knows what's in its forms) */
		r->not_before = tabs_now() + TABS_KEPT;
	}
	if (!tabs_again)
		tabs_again = g_timeout_add_seconds(1, tabs_look, NULL);
}

/* One tab, if memory is short and there is one that may; then it looks again. First those that can be put away. */
static void tabs_tidy(void)
{
	double now = tabs_now();
	if (!tabs_may_sleep || tabs_again || (tabs_asked && now - tabs_asked_at < TABS_ANSWER) || !memory_short())
		return;
	if (tabs_asked)
		rest_of(tabs_asked)->not_before = now + TABS_KEPT;
	tabs_asked = NULL;
	WebKitWebView *best = NULL;
	gboolean best_goes = FALSE;
	for (GList *l = views; l; l = l->next) {
		if (!may_sleep(l->data))
			continue;
		Rest *r = rest_of(l->data), *b = best ? rest_of(best) : NULL;
		if (r->going) {      /* (it had its time and hasn't said that it's done) */
			r->going = FALSE;
			r->restless = TRUE;
		}
		gboolean goes = may_go_away(l->data);
		gboolean talks = r->titled > 0 && now - r->titled < TABS_TITLED, best_talks = b && b->titled > 0 && now - b->titled < TABS_TITLED;
		if (!b || goes > best_goes || (goes == best_goes && (talks < best_talks || (talks == best_talks && r->left < b->left)))) {
			best = l->data;
			best_goes = goes;
		}
	}
	if (best && !rest_of(best)->seen) {   /* (nobody has typed into it) */
		best_goes ? tab_puts_away(best) : tab_sleeps(best);
	} else if (best) {
		tabs_asked = best;
		tabs_asked_at = now;
		webkit_web_view_evaluate_javascript(best, tab_question, -1, "g4-tabs", NULL, NULL, on_tab_answers, NULL);
		tabs_again = g_timeout_add_seconds(TABS_ANSWER + 1, tabs_look, NULL);
	}
}

static gboolean tabs_look(gpointer unused)
{
	(void)unused;
	tabs_again = 0;
	tabs_tidy();
	return G_SOURCE_REMOVE;
}

/* ---- What g4-browser.c tells ---- */

/* The tab in front is being left. */
static void tab_left(WebKitWebView *v)
{
	Rest *r = rest_of(v);
	r->seen = TRUE;
	r->not_before = 0;
	r->left = tabs_now();
}

/* It's in front: it loads, or wakes. */
static void tab_shown(WebKitWebView *v)
{
	Rest *r = rest_of(v);
	r->titled = 0;
	tab_comes_back(v);
	if (r->waiting) {
		g_autofree char *uri = g_strdup(g_object_get_data(G_OBJECT(v), "first-page"));
		load_in(v, uri);
	} else if (r->asleep) {
		r->asleep = FALSE;
		r->put_back = r->at != NULL;
		tab_begins(v);
		tab_dim(v, FALSE);
		g_object_set_data(G_OBJECT(v), "woken", GINT_TO_POINTER(TRUE));   /* (for look_late(), once the tab is really in front) */
		webkit_web_view_reload(v);   /* (with no process, WebKit goes to the entry in the history, from the cache if it can) */
	}
}

static void tab_sends_form(WebKitWebView *v, const char *to, gboolean post)
{
	Rest *r = rest_of(v);
	g_free(r->next);
	r->next = g_strdup(to);
	if (post) {
		g_free(r->sent);
		r->sent = g_strdup(to);
	} else if (!g_strcmp0(to, r->sent)) {   /* (sent there again, but now it only asks for it) */
		g_clear_pointer(&r->sent, g_free);
	}
}

static void tab_loads(WebKitWebView *v, WebKitLoadEvent ev)
{
	Rest *r = rest_of(v);
	r->further = tabs_now();
	if (ev == WEBKIT_LOAD_STARTED) {
		r->slept = mac_slept();
		r->lost = 0;
		g_free(r->meant);
		r->meant = g_steal_pointer(&r->next);
	}
	if (ev == WEBKIT_LOAD_COMMITTED) {
		r->ours = r->ours_next;
		r->ours_next = FALSE;
		r->answer = r->sent && !g_strcmp0(r->sent, webkit_web_view_get_uri(v));
		r->not_before = 0;
		r->restless = r->going = FALSE;      /* (another page) */
		r->away = 0;
		g_clear_pointer(&r->sent, g_free);
	}
	if (ev != WEBKIT_LOAD_FINISHED)
		return;
	r->titled = 0;
	g_debug("has loaded: %s", webkit_web_view_get_uri(v));
	if (!r->seen)
		r->left = r->further;
	if (r->put_back) {
		g_autofree char *to = g_strdup_printf("if (!scrollX && !scrollY) scrollTo(%s)", r->at);
		webkit_web_view_evaluate_javascript(v, to, -1, "g4-tabs", NULL, NULL, NULL, NULL);
		r->put_back = FALSE;
	}
	tabs_tidy();
}

/* Its title, address or progress has changed. TRUE: the tab is to stay as it looks. */
static gboolean tab_changed(WebKitWebView *v, const char *what)
{
	Rest *r = rest_of(v);
	if (r->asleep || r->waiting)
		return TRUE;
	r->further = tabs_now();
	if (!g_strcmp0(what, "title") && !webkit_web_view_is_loading(v) && !in_front(v))
		r->titled = r->further;
	return FALSE;
}

static void tab_gone(gpointer v)
{
	if (tabs_asked == v)
		tabs_asked = NULL;
}

/* ---- After the Mac's own sleep ---- */

static gboolean still_lost(WebKitWebView *v)
{
	Rest *r = rest_of(v);
	return r->lost && r->lost == r->further && webkit_web_view_is_loading(v);
}

static void on_how_far(GObject *view, GAsyncResult *res, gpointer unused)
{
	(void)unused;
	WebKitWebView *v = WEBKIT_WEB_VIEW(view);
	g_autoptr(JSCValue) is = webkit_web_view_evaluate_javascript_finish(v, res, NULL);
	if (!is || !g_list_find(views, v) || !still_lost(v) || !jsc_value_to_boolean(is))
		return;
	g_debug("loads again, after the Mac's sleep: %s", webkit_web_view_get_uri(v));
	rest_of(v)->lost = 0;
	webkit_web_view_reload(v);
}

/* Nothing of it had come: the page before it is still there, or none. */
static void begin_again(WebKitWebView *v)
{
	Rest *r = rest_of(v);
	int how = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(v), "there-before")) - 1;
	WebKitBackForwardListItem *item = webkit_back_forward_list_get_current_item(webkit_web_view_get_back_forward_list(v));
	const char *now = webkit_web_view_get_uri(v);
	/* (With a link, WebKit's address is still the page's with the link on it.) */
	g_autofree char *uri = g_strdup(r->meant && !g_strcmp0(now, g_object_get_data(G_OBJECT(v), "there")) ? r->meant : now);
	g_debug("begins again, after the Mac's sleep: %s", uri);
	r->lost = 0;
	if (how == WEBKIT_NAVIGATION_TYPE_BACK_FORWARD && item)      /* (its place in the history is that page's already) */
		webkit_web_view_go_to_back_forward_list_item(v, item);
	else if (how == WEBKIT_NAVIGATION_TYPE_RELOAD)
		webkit_web_view_reload(v);
	else if (uri && *uri)
		load_as_it_is(v, uri);
}

static gboolean tabs_lost(gpointer unused)
{
	(void)unused;
	static gboolean was_off;
	GList *lost = NULL;
	for (GList *l = views; l; l = l->next)
		if (still_lost(l->data))
			lost = g_list_prepend(lost, l->data);
	gboolean off = !TABS_ONLINE, wait = lost && (off || was_off);      /* (it's only just back: that long once more) */
	was_off = lost && off;
	for (GList *l = wait ? NULL : lost; l; l = l->next) {
		if (g_object_get_data(l->data, "came"))      /* some of it is there: enough? */
			webkit_web_view_evaluate_javascript(l->data, "document.readyState == 'loading'", -1, "g4-tabs", NULL, NULL, on_how_far, NULL);
		else
			begin_again(l->data);
	}
	g_list_free(lost);
	if (!wait)
		tabs_lost_soon = 0;
	return wait;
}

static void tabs_after_sleep(void)
{
	double slept = mac_slept();
	for (GList *l = views; l; l = l->next) {
		GObject *v = l->data;
		Rest *r = rest_of(l->data);
		if (slept - r->slept > TABS_SLEPT && webkit_web_view_is_loading(l->data) && !r->waiting && !r->asleep && !r->ours && !r->written &&
		    !r->sent && !r->answer && !g_object_get_data(v, "by-form") && !g_object_get_data(v, "posted")) {
			r->lost = r->further;
			if (!tabs_lost_soon)
				tabs_lost_soon = g_timeout_add_seconds(TABS_LOST, tabs_lost, NULL);
		}
		r->slept = slept;
	}
}

/* ---- When it looks: the kernel says that memory is short, a page has loaded, and now and then ---- */

static gboolean on_memory_pressure(int fd, GIOCondition c, gpointer unused)
{
	(void)fd; (void)unused;
	if (c & (G_IO_ERR | G_IO_NVAL))
		return G_SOURCE_REMOVE;
	if (tabs_now() < tabs_wake_until)
		return G_SOURCE_CONTINUE;
	tabs_pressed[0] = tabs_pressed[1];
	tabs_pressed[1] = tabs_now();
	tabs_tidy();
	return G_SOURCE_CONTINUE;
}

static gboolean tabs_now_and_then(gpointer unused)   /* (a page grows without anything the Browser hears of) */
{
	(void)unused;
	tabs_after_sleep();
	if (views && views->next)
		tabs_tidy();
	return G_SOURCE_CONTINUE;
}

static void tabs_start(void)
{
	int fd = g_open("/proc/pressure/memory", O_RDWR | O_NONBLOCK | O_CLOEXEC, 0);
	if (fd >= 0 && write(fd, TABS_PRESSURE, sizeof TABS_PRESSURE) > 0)
		g_unix_fd_add(fd, G_IO_PRI | G_IO_ERR, on_memory_pressure, NULL);
	g_timeout_add_seconds(TABS_NOW_AND_THEN, tabs_now_and_then, NULL);
}
