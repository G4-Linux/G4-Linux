/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * giveway.h: a page that nobody sees gives way to the one in front. (A part of g4-browser.c.)
 *
 * Each tab's page has a process of its own, and one that computes in the background took half of a G4's one processor from
 * the page somebody writes in. So its threads get a lower priority ("nice") while its tab isn't in front of a window: it
 * still has all the time that's to spare. When the page in front never pauses, a page behind with one or two busy threads gets 1 to 3 %:
 * Linux gives by weights, 1024 for the usual priority, 15 for nice 19 (110 for nice 10, which left it 18 %).
 *
 * Never lowered: a process that has any page in front, or one that plays sound, or hears or sees; and one whose tab isn't
 * known for sure (page-part.c says it). Nor is anything done if it couldn't be taken back: an ordinary program may always
 * lower a priority, and raise it only as far as the RLIMIT_NICE of the process it's done to allows; a page's process has the Browser's.
 * The package's limits.d/g4-browser.conf allows people's accounts to go as far as the usual priority, from the next login on. */
#include <sys/resource.h>

#define GIVE_WAY 19

static guint give_way_soon_id;

/* The process that WebKit has given this number; 0: it isn't there. */
static int process_numbered(int number)
{
	for (int look = 0; look < 2; look++) {
		GHashTableIter i;
		gpointer pid, n;
		g_hash_table_iter_init(&i, seen_pages);
		while (g_hash_table_iter_next(&i, &pid, &n)) {
			if (GPOINTER_TO_INT(n) != number)
				continue;
			g_autofree char *path = g_strdup_printf("/proc/%d/cmdline", GPOINTER_TO_INT(pid)), *s = NULL;
			gsize len = 0;
			if (g_file_get_contents(path, &s, &len, NULL) && strlen(s) + 1 < len && strstr(s, "WebKitWebProcess") && atoi(s + strlen(s) + 1) == number)
				return GPOINTER_TO_INT(pid);
		}
		if (!look)
			g4_pages_mark();   /* (it's new: page_found writes it down) */
	}
	return 0;
}

/* Every thread, for Linux has a priority for each; again until there's none left, for they start others meanwhile. One that
 * starts later has the priority of the thread that starts it. (Up to WebKit 2.52. 2.54 sets nice 0 itself, with sched_setattr: for
 * each thread it starts, and for the page's main thread when the page is hidden. The second look in give_way finds the main thread;
 * a worker started later would keep the usual priority.) How many it has changed. */
static int set_priority(int pid, int from, int to)
{
	int all = 0;
	g_autofree char *path = g_strdup_printf("/proc/%d/task", pid);
	for (int changed = 1, k = 0; changed && k < 5; k++) {
		GDir *d = g_dir_open(path, 0, NULL);
		const char *name;
		changed = 0;
		while (d && (name = g_dir_read_name(d)))
			if (getpriority(PRIO_PROCESS, atoi(name)) == from && !setpriority(PRIO_PROCESS, atoi(name), to))
				changed++;
		if (d)
			g_dir_close(d);
		all += changed;
	}
	return all;
}

static gboolean counts_as_seen(WebKitWebView *v)
{
	Browser *b = g_object_get_data(G_OBJECT(v), "browser");
	return !b || current_view(b) == v || webkit_web_view_is_playing_audio(v) ||
	       webkit_web_view_get_microphone_capture_state(v) != WEBKIT_MEDIA_CAPTURE_STATE_NONE ||
	       webkit_web_view_get_camera_capture_state(v) != WEBKIT_MEDIA_CAPTURE_STATE_NONE;
}

static gboolean give_way(gpointer unused)
{
	(void)unused;
	int changed = 0;
	give_way_soon_id = 0;
	struct rlimit most;
	if (getrlimit(RLIMIT_NICE, &most) || (most.rlim_cur != RLIM_INFINITY && most.rlim_cur < 20))
		return G_SOURCE_REMOVE;
	g_autoptr(GHashTable) front = g_hash_table_new(NULL, NULL);
	for (GList *l = views; l; l = l->next)
		if (rest_of(l->data)->number && counts_as_seen(l->data))
			g_hash_table_add(front, GINT_TO_POINTER(rest_of(l->data)->number));
	for (GList *l = views; l; l = l->next) {
		int n = rest_of(l->data)->number, pid = n ? process_numbered(n) : 0;
		gboolean seen = g_hash_table_contains(front, GINT_TO_POINTER(n));
		int those = pid ? set_priority(pid, seen ? GIVE_WAY : 0, seen ? 0 : GIVE_WAY) : 0;
		changed += those;
		if (those)
			g_debug("process %d %s", pid, seen ? "has its usual priority" : "gives way");
	}
	/* (Once more a little later, until there's nothing to do: WebKit is still at work on the change itself.) */
	if (changed && !give_way_soon_id)
		give_way_soon_id = g_timeout_add_seconds(2, give_way, NULL);
	return G_SOURCE_REMOVE;
}

/* Before anything is drawn again: a page that comes to the front is to have its time at once. */
static void give_way_soon(void)
{
	if (give_way_soon_id)
		g_source_remove(give_way_soon_id);   /* (it may be the later look) */
	give_way_soon_id = g_idle_add_full(G_PRIORITY_HIGH, give_way, NULL, NULL);
}

static void ends_page(WebKitWebView *v, WebKitUserMessage *m, int number);      /* pageends.h */
static gboolean on_page_says(WebKitWebView *v, WebKitUserMessage *m, gpointer unused)
{
	(void)unused;
	if (!strcmp(webkit_user_message_get_name(m), "g4-here")) {
		silent_over(v);
		return TRUE;
	}
	if (!strcmp(webkit_user_message_get_name(m), "g4-away")) {
		tab_is_away(v);
		return TRUE;
	}
	GVariant *n = webkit_user_message_get_parameters(m);
	if (strcmp(webkit_user_message_get_name(m), "g4-process") || !n || !g_variant_is_of_type(n, G_VARIANT_TYPE_INT32))
		return FALSE;
	rest_of(v)->number = g_variant_get_int32(n);
	ends_page(v, m, g_variant_get_int32(n));
	give_way_soon();
	return TRUE;
}

static void gives_way(WebKitWebView *v)
{
	g_signal_connect(v, "user-message-received", G_CALLBACK(on_page_says), NULL);
	g_signal_connect(v, "notify::is-playing-audio", G_CALLBACK(give_way_soon), NULL);
	g_signal_connect(v, "notify::microphone-capture-state", G_CALLBACK(give_way_soon), NULL);
	g_signal_connect(v, "notify::camera-capture-state", G_CALLBACK(give_way_soon), NULL);
}
