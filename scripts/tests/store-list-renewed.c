// SPDX-License-Identifier: GPL-2.0-or-later
// The App Store: Get and Remove are done to the app whose page is shown, or that was asked about, also when a newer list of the repository, or newer
// shelves, come meanwhile. The whole program runs (its main() is store_main here), with a g4 and a pkexec of the test's. One case for each run. By
// store-list-renewed.sh.
#include "g4-store.c"

int store_main(int argc, char **argv);
static const char *which, *asked;
static int wrong;
static gboolean answer_waits;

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

/* A question is answered with yes, once what's to come meanwhile has come. */
static gboolean on_question(gpointer u)
{
	(void)u;
	static int after;
	g_autoptr(GList) tops = gtk_window_list_toplevels();
	for (GList *l = tops; l; l = l->next)
		if (GTK_IS_MESSAGE_DIALOG(l->data) && gtk_widget_get_visible(l->data)) {
			if (!asked)
				g_object_get(l->data, "text", &asked, NULL);
			if (!answer_waits && ++after > 5)
				gtk_dialog_response(GTK_DIALOG(l->data), GTK_RESPONSE_ACCEPT);
		}
	return G_SOURCE_CONTINUE;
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

static void press(const char *words)
{
	GtkWidget *b = button(content, words);
	check(b != NULL, "there's to be a button", words);
	if (b)
		gtk_button_clicked(GTK_BUTTON(b));
}

/* The page of a package that only the whole repository's list has, opened from a search. */
static void from_search(const char *package)
{
	gtk_entry_set_text(GTK_ENTRY(search), strchr(package, '/') + 1);
	wait_ms(400);
	check(!everything_done, "the newer list", "it's here too early for this test");
	g_autofree char *where = g_strconcat("app:", package, NULL);
	go(where);
	wait_ms(50);
}

static void newer_list(void)
{
	for (int i = 0; i < 1000 && !everything_done; i++)
		wait_ms(10);
	check(everything_done, "the newer list", "it didn't come");
	wait_ms(50);
}

static gboolean later(gpointer done) { *(gboolean *)done = TRUE; newer_list(); answer_waits = FALSE; return G_SOURCE_REMOVE; }

/* The website's shelves are here, as on_store_fetched has them, and something that was being installed is done. */
static gboolean shelves(gpointer u)
{
	(void)u;
	load_store();
	load_store();
	renew();
	answer_waits = FALSE;
	return G_SOURCE_REMOVE;
}

/* What was asked of pkexec: "remove dev-tool/tool0700" */
static void done_is(const char *want)
{
	g_autofree char *log = NULL;
	for (int i = 0; i < 300 && !log; i++) {
		wait_ms(10);
		g_file_get_contents(g_getenv("PKEXEC_LOG"), &log, NULL, NULL);
	}
	if (log)
		g_strchomp(log);
	g_autofree char *say = g_strdup_printf("to be done: %s; done", want);
	g_autofree char *is = log ? g_strescape(log, NULL) : NULL;     /* (it can be anything, if it's wrong) */
	check(!g_strcmp0(log, want), say, is);
}

#define CASE(name) if (!strcmp(which, name))
static gboolean start(gpointer u)
{
	(void)u;
	gboolean here = FALSE;
	g_timeout_add(20, on_question, NULL);
	CASE("Get, on a page opened from a search, once the newer list is here") {
		from_search("dev-tool/tool0300");
		newer_list();
		press("GET");
		done_is("install dev-tool/tool0300");
	}
	CASE("Remove, on a page opened from a search, once the newer list is here") {
		from_search("dev-tool/tool0700");
		newer_list();
		press("Remove…");
		check(!g_strcmp0(asked, "Remove tool0700?"), "asked", asked);
		done_is("remove dev-tool/tool0700");
	}
	CASE("Remove is asked about, and the newer list comes") {
		from_search("dev-tool/tool0700");
		answer_waits = TRUE;
		g_timeout_add(200, later, &here);
		press("Remove…");
		check(!g_strcmp0(asked, "Remove tool0700?"), "asked", asked);
		done_is("remove dev-tool/tool0700");
	}
	CASE("Remove is asked about, and the shelves are read again") {
		go("app:app-shelf/shelf30");
		wait_ms(100);
		answer_waits = TRUE;
		g_timeout_add(200, shelves, NULL);
		press("Remove…");
		check(!g_strcmp0(asked, "Remove Shelf 30?"), "asked", asked);
		done_is("remove app-shelf/shelf30");
	}
	CASE("Get, with nothing new") {
		from_search("dev-tool/tool0300");
		press("GET");
		done_is("install dev-tool/tool0300");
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
