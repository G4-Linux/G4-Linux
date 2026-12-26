/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The App Store's searching, sizes and reasons, with no window (scripts/tests/store-logic.sh). */
#define main store_main
#include "g4-store.c"
#undef main

static int passed, failed;
static void check(gboolean ok, const char *what)
{
	printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
	ok ? passed++ : failed++;
}

/* Is NAME among the first N apps found for TYPED (with all its words)? */
static void finds(const char *typed, const char *name, guint n)
{
	g_auto(GStrv) words = words_of(typed);
	g_autoptr(GArray) found = g_array_new(FALSE, FALSE, sizeof(Found));
	for (guint i = 0; i < apps->len; i++) {
		Found f = look(apps->pdata[i], words);
		if (f.words == (int)g_strv_length(words))
			g_array_append_val(found, f);
	}
	g_array_sort(found, best_first);
	gboolean ok = FALSE;
	for (guint i = 0; i < found->len && i < n; i++)
		ok |= !strcmp(g_array_index(found, Found, i).a->name, name);
	g_autofree char *what = g_strdup_printf("“%s” finds %s (first of %u: %s)", typed, name, found->len,
						found->len ? g_array_index(found, Found, 0).a->name : "none");
	check(ok, what);
}

static void took(GObject *o, GAsyncResult *r, gpointer loop)
{
	(void)o;
	index_info = g_task_propagate_pointer(G_TASK(r), NULL);
	g_main_loop_quit(loop);
}

static void because(gboolean removing, const char *said, const char *has)
{
	gboolean again;
	g_autofree char *why = reason(removing, said, &again), *what = g_strdup_printf("Said as: %s", why);
	check(strstr(why, has) != NULL, what);
}

/* What the App Store shows for a line of the `g4` command's or emerge's. */
static void shows(const char *line, const char *words)
{
	double f = -1;
	g_autofree char *said = plain(line, &f), *what = g_strdup_printf("“%s” is shown as: %s", line, said ? said : "nothing");
	check(!g_strcmp0(said, words), what);
}

int main(void)
{
	shows("Installing g4linux/radio...", "Getting ready…");
	shows("Installing games-emulation/openmsx games-emulation/msx-games...", "Getting ready…");
	shows("Calculating dependencies  ... done!", "Working out what it needs…");
	shows(">>> Fetching (1 of 2) g4linux/radio-1::g4linux", "Downloading 1 of 2…");
	shows(">>> Installing (2 of 2) g4linux/radio-1-r3::g4linux", "Installing 2 of 2: radio");
	shows("Done.", NULL);
	load_store();
	static const char *const q[][2] = {
		{"email", "Browser"}, {"photo editor", "Pictures"}, {"word processor", "AbiWord"}, {"spreadsheets", "Gnumeric"},
		{"video player", "Videos"}, {"music player", "Music"}, {"solitaire", "Aisleriot"}, {"card games", "Aisleriot"},
		{"racing", "Extreme Tux Racer"}, {"games for kids", "Extreme Tux Racer"}, {"tetris", "LTris"}, {"dvd burning", "Xfburn"},
		{"backup", "Grsync"}, {"pdf", "Books"}, {"unzip", "Archive Utility"}, {"nintendo", "FCEUX"}, {"chess", "XBoard"},
		{"train", "OpenTTD"}, {"the text app", "Text"}, {"vlc", NULL},
	};
	for (guint i = 0; i < G_N_ELEMENTS(q); i++)
		if (q[i][1])
			finds(q[i][0], q[i][1], 4);
	App *a = find_app("games-puzzle/neverball#Neverputt");
	check(a && !strcmp(a->name, "Neverputt"), "Two apps of one package each have their page");

	/* A small repository: APP needs LIB (here), NEW (which needs DEEP), either of two, and blocks one. */
	GMainLoop *loop = g_main_loop_new(NULL, FALSE);
	GTask *t = g_task_new(NULL, NULL, took, loop);
	g_task_run_in_thread(t, read_index);
	g_main_loop_run(loop);
	int others;
	gint64 all = download_of("app-x/app", &others);
	g_autofree char *what = g_strdup_printf("What an app downloads: itself and what isn't here (%d bytes, %d others)", (int)all, others);
	check(all == 1000 + 200 + 30 + 4 && others == 3, what);
	check(download_of("app-x/none", &others) == -1, "...not known for what the repository hasn't");
	Info *i = info_of("app-x/app");
	check(i && !strcmp(i->version, "1.10-r2"), "The newest version is 1.10-r2, not 1.9");
	g_autofree char *v = installed_version("lib-x/lib-2go");
	check(v && !strcmp(v, "3.0"), "A name with a number in it (lib-2go 3.0)");
	check(!installed("app-x/half"), "One still being merged isn't installed");

	because(FALSE, "tar: No space left on device\n", "disk is full");
	because(FALSE, "g4: could not fetch the list of packages. Is this Mac online?\n", "online");
	because(FALSE, "!!! Invalid signature\n", "signature");
	because(TRUE, "x\ng4: a/b is still needed by app-office/gnumeric, x11-libs/gtk+\n", "Gnumeric, gtk+");
	because(FALSE, "", "went wrong");
	printf("%d passed, %d failed\n", passed, failed);
	return failed != 0;
}
