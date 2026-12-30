// SPDX-License-Identifier: GPL-2.0-or-later
// The App Store's search beyond its shelves ("More Packages"): programs before libraries, nothing that's left out on purpose, the size, and installed as
// every other app is. The whole program runs (its main() is store_main here), with a g4 and a pkexec of the test's. One case for each run. By store-more.sh.
#include "g4-store.c"
#include <malloc.h>

int store_main(int argc, char **argv);
static const char *which;
static int wrong;

static void check(gboolean good, const char *what, const char *got)
{
	if (!good) {
		wrong++;
		g_print("     %s: %s\n", what, got && *got ? got : "nothing");
	}
}

static void wait_ms(int ms)
{
	for (gint64 end = g_get_monotonic_time() + ms * 1000; g_get_monotonic_time() < end; )
		if (!g_main_context_iteration(NULL, FALSE))
			g_usleep(1000);
}

/* The words on the page, a line each, in their order. */
static void read_page(GtkWidget *w, gpointer all)
{
	if (GTK_IS_LABEL(w))
		g_string_append_printf(all, "%s\n", gtk_label_get_text(GTK_LABEL(w)));
	else if (GTK_IS_CONTAINER(w))
		gtk_container_foreach(GTK_CONTAINER(w), read_page, all);
}

static char *on_page(void)
{
	GString *s = g_string_new("\n");
	read_page(content, s);
	return g_string_free(s, FALSE);
}

static char *searched(const char *words)
{
	gtk_entry_set_text(GTK_ENTRY(search), words);
	for (int i = 0; i < 600 && !(page && !strcmp(page, "search") && everything_done && !rest_due && i > 60); i++)
		wait_ms(10);
	return on_page();
}

static gboolean before(const char *text, const char *a, const char *b)
{
	const char *pa = strstr(text, a), *pb = strstr(text, b);
	return pa && pb && pa < pb;
}

static GtkWidget *button(GtkWidget *w, const char *words)
{
	if (GTK_IS_BUTTON(w) && !g_strcmp0(gtk_button_get_label(GTK_BUTTON(w)), words))
		return w;
	GtkWidget *found = NULL;
	if (GTK_IS_CONTAINER(w)) {
		g_autoptr(GList) kids = gtk_container_get_children(GTK_CONTAINER(w));
		for (GList *k = kids; k && !found; k = k->next)
			found = button(k->data, words);
	}
	return found;
}

/* This process' time on the processor; and what it holds of its own, in KB: as the kernel sees it, and what it has asked malloc for (that's
 * right in emulation too, where the first would be the emulator's) */
static double worked(void)
{
	struct timespec t;
	clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t);
	return t.tv_sec * 1000.0 + t.tv_nsec / 1e6;
}

static int holds_kb(void)
{
	g_autofree char *s = NULL;
	int kb = 0;
	if (g_file_get_contents("/proc/self/smaps_rollup", &s, NULL, NULL)) {
		const char *d = strstr(s, "Private_Dirty:");
		kb = d ? atoi(d + strlen("Private_Dirty:")) : 0;
	}
	return kb;
}

static int asked_kb(void)
{
	struct mallinfo2 m = mallinfo2();
	return (m.uordblks + m.hblkhd) / 1024;
}

static gboolean on_seen(GtkWidget *w, cairo_t *cr, gpointer seen) { (void)w; (void)cr; ++*(int *)seen; return FALSE; }

/* What a letter costs: from the key to the results drawn; and the longest that what comes after them keeps the next letter waiting. */
static void letters(const char *word, gboolean say)
{
	int seen = 0;
	gulong h = g_signal_connect_after(win, "draw", G_CALLBACK(on_seen), &seen);
	for (gsize n = 1; n <= strlen(word); n++) {
		g_autofree char *part = g_strndup(word, n);
		g_signal_handlers_block_by_func(search, on_search, NULL);
		gtk_entry_set_text(GTK_ENTRY(search), part);
		wait_ms(300);
		g_signal_handlers_unblock_by_func(search, on_search, NULL);
		seen = 0;
		double t0 = worked();
		on_search(GTK_SEARCH_ENTRY(search), NULL);
		double t1 = worked();
		while (!seen)
			g_main_context_iteration(NULL, TRUE);
		double t2 = worked();
		int rows = rest_found ? (int)(rest_shelf->len + rest_found->len) : 0;
		double longest = 0, last = t2;
		for (int quiet = 0; rest_due || quiet < 30; quiet++) {      /* (and the drawing of the last of them) */
			if (!g_main_context_iteration(NULL, FALSE))
				g_usleep(2000);
			double now = worked();
			longest = MAX(longest, now - last);
			last = now;
		}
		if (say)
			g_print("time %-6s %6.1f ms the page, %6.1f with it drawn; then %2d more rows, %5.1f in all, at most %5.1f at once\n", part, t1 - t0, t2 - t0, rows, last - t2, longest);
	}
	g_signal_handler_disconnect(win, h);
}

#define CASE(name) if (!strcmp(which, name))
static gboolean start(gpointer u)
{
	(void)u;
	g_autofree char *kept = cache_path("catalogue");
	CASE("Programs come under the shelves' own, then libraries by their names") {
		g_autofree char *is = searched("picture");
		check(before(is, "\nPictures\n", "\nMore Packages\n"), "the shelves' own come first", is);
		check(before(is, "\nMore Packages\n", "We haven't chosen or tried these."), "it's said that they aren't tried", is);
		check(before(is, "We haven't chosen or tried these.", "\npicturetool\n"), "a program is there", is);
		check(before(is, "\npicturetool\n", "\nlibpicture\n"), "a library with that name comes last", is);
		check(!strstr(is, "\nlibjpeg-x\n"), "a library that's only about pictures isn't there", is);
		check(before(is, "\npicturetool\n", "\nTurns pictures around\n"), "its own description is under it", is);
		check(strstr(is, "\n1.2\u00a0MB to download\n") != NULL, "what it downloads, with the library it needs", is);
		check(!g_file_test(g_getenv("G4_LOG"), G_FILE_TEST_EXISTS), "g4 catalogue wasn't asked", "it was");
		check(!g_file_test(kept, G_FILE_TEST_EXISTS), "its old list is gone", "it's there");
	}
	CASE("What's found by the command it brings, and what's here already") {
		g_autofree char *is = searched("turnpic");
		check(strstr(is, "\npicturetool\n") != NULL, "turnpic is picturetool's", is);
		g_autofree char *both = searched("editor");
		check(before(both, "\nneweditor\n", "\nhaseditor\n"), "one that's here already comes after one that isn't", both);
		check(strstr(both, "INSTALLED") != NULL, "and says so", both);
		g_autofree char *none = searched("desktop org");
		check(!strstr(none, "\nneweditor\n"), "org.example.NewEditor.desktop isn't found by \"desktop org\"", none);
	}
	CASE("What the shelves leave out on purpose isn't offered") {
		g_autofree char *is = searched("bubble");
		check(strstr(is, "\nbubblewrap-game\n") != NULL, "another game with bubbles is there", is);
		check(!strstr(is, "\nfrozen-bubble\n"), "the list that came with the system leaves one out", is);
		check(!strstr(is, "\nbubble-old\n"), "one is for older releases only", is);
		check(!strstr(is, "\nbubble-web\n"), "the website's list leaves one out by its package's name", is);
	}
	CASE("Get does what it does for every app") {
		g_autofree char *is = searched("picturetool"), *log = NULL;
		GtkWidget *b = button(content, "GET");
		check(b != NULL, "there's a GET", is);
		if (b)
			gtk_button_clicked(GTK_BUTTON(b));
		for (int i = 0; i < 300 && !log; i++) {
			wait_ms(10);
			g_file_get_contents(g_getenv("PKEXEC_LOG"), &log, NULL, NULL);
		}
		check(log && g_str_has_prefix(log, "g4 install ") && g_str_has_suffix(log, " media-gfx/picturetool\n"), "what's asked of pkexec", log);
		go("app:media-gfx/picturetool");
		wait_ms(100);
		g_autofree char *own = on_page();
		check(strstr(own, "we haven't tried it") != NULL, "its page says that it isn't tried", own);
		check(strstr(own, "1.2\u00a0MB to download") != NULL, "its page has the size", own);
		go("app:g4linux/pictures");
		wait_ms(100);
		g_autofree char *ours = on_page();
		check(!strstr(ours, "we haven't tried it"), "the page of an app from the shelves doesn't", ours);
	}
	CASE("Typed before the index is read") {
		check(everything_done && page && !strcmp(page, "search"), "the search has its list", page);
		for (int i = 0; i < 300 && rest_due; i++)
			wait_ms(10);
		g_autofree char *is = on_page();
		check(strstr(is, "\npicturetool\n") != NULL, "picturetool is there", is);
	}
	CASE("An index that doesn't say what its packages are") {
		g_autofree char *is = searched("picture");
		check(g_file_test(g_getenv("G4_LOG"), G_FILE_TEST_EXISTS), "g4 catalogue is asked", "it isn't");
		check(before(is, "\nMore Packages\n", "\nlibpicture\n"), "what it says is shown", is);
		check(g_file_test(kept, G_FILE_TEST_EXISTS), "and kept", "it isn't");
		check(!strstr(is, "\nfrozen-bubble\n"), "nothing that's left out", is);
	}
	CASE("time") {
		wait_ms(1500);
		int kb = holds_kb(), asked = asked_kb();
		for (int round = 0; round < 3; round++) {      /* (in emulation the first round is mostly the emulator's own work) */
			letters("image", round == 2);
			letters("lib", round == 2);
			letters("e", round == 2);
		}
		wait_ms(500);
		g_print("time %d KB when it's open, %d KB more after these searches; from malloc: %d and %d\n", kb, holds_kb() - kb, asked, asked_kb() - asked);
		double t0 = worked();
		GTask *t = g_task_new(NULL, NULL, NULL, NULL);
		read_index(t, NULL, NULL, NULL);
		g_print("time %.1f ms to read the index, off the main loop\n", worked() - t0);
	}
	fflush(stdout);
	_exit(wrong ? 1 : 0);
}

int main(int argc, char **argv)
{
	which = argv[1];
	argv[1] = argv[0];
	g_timeout_add(1500, start, NULL);
	return store_main(argc - 1, argv + 1);
}
