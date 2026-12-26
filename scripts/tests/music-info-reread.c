// SPDX-License-Identifier: GPL-2.0-or-later
// Music, Get Album Info: the library is read again while Music asks whether to write to the songs. What's written goes into the songs that were shown, and
// into no others. The whole program runs (its main() is music_main here); MusicBrainz's answer is the test's own. One case for each run. By
// music-info-reread.sh.
#include "online.c"
#include <errno.h>
#include <fcntl.h>
#include <sys/syscall.h>
#include <unistd.h>

int music_main(int argc, char **argv);
static const char *which;
static int wrong;
static gboolean asked, changed_now;
static char *said;                 /* what Music said afterwards */

static void check(gboolean good, const char *what, const char *got)
{
	if (!good) {
		wrong++;
		g_print("     %s: %s\n", what, got && *got ? got : "nothing");
	}
}

/* A slow disk: a song's copy lies there for a while before anything's written to it. */
int posix_fallocate(int fd, off_t from, off_t n)
{
	if (strstr(which, "while they're written"))
		g_usleep(30000);
	return syscall(SYS_fallocate, fd, 0, from, n) ? errno : 0;
}

static void wait_ms(int ms)
{
	for (gint64 end = g_get_monotonic_time() + ms * 1000; g_get_monotonic_time() < end; )
		if (!g_main_context_iteration(NULL, FALSE))
			g_usleep(1000);
}

static void sh(const char *what)
{
	const char *argv[] = {"sh", "-c", what, NULL};
	g_spawn_sync(NULL, (char **)argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL, NULL, NULL);
}

static void meanwhile(void)
{
	if (g_str_has_prefix(which, "Three songs are replaced"))
		sh("cp \"$HOME\"/more/*.ogg \"$HOME\"/Music/A/");
	if (g_str_has_prefix(which, "Three songs are moved"))
		sh("mv \"$HOME\"/Music/A/0[678].ogg \"$HOME\"/away/; cp \"$HOME\"/more/03.ogg \"$HOME\"/Music/A/new.ogg");
	if (!strstr(which, "hasn't seen"))
		for (int i = 0; i < 3; i++) {        /* (the library is made anew each time) */
			g_autofree char *t = g_strdup_printf("touch -d '2026-02-0%d' \"$HOME\"/Music/B/*.ogg", i + 1);
			sh(t);
			lib_scan();
			while (lib_scanning)
				wait_ms(10);
		}
}

/* "Write to the Songs", once the library has been read again. */
static gboolean on_question(gpointer u)
{
	(void)u;
	static gboolean in;
	g_autoptr(GList) tops = gtk_window_list_toplevels();
	for (GList *l = tops; l && !in; l = l->next)
		if (GTK_IS_DIALOG(l->data) && gtk_widget_get_visible(l->data) && !g_strcmp0(gtk_window_get_title(l->data), "Get Album Info") && !asked) {
			in = asked = TRUE;
			meanwhile();
			wait_ms(200);
			changed_now = TRUE;
			gtk_dialog_response(GTK_DIALOG(l->data), GTK_RESPONSE_OK);
			in = FALSE;
			break;
		}
	for (GList *l = tops; l && !in; l = l->next)
		if (GTK_IS_MESSAGE_DIALOG(l->data) && gtk_widget_get_visible(l->data)) {
			g_autofree char *t = NULL, *more = NULL, *was = said;
			g_object_get(l->data, "text", &t, "secondary-text", &more, NULL);
			said = g_strdup_printf("%s%s%s %s", was ? was : "", was ? " | " : "", t, more ? more : "");
			gtk_dialog_response(GTK_DIALOG(l->data), GTK_RESPONSE_CLOSE);
			break;
		}
	return G_SOURCE_CONTINUE;
}

static void is_said(const char *want) { check(want ? said && g_str_has_prefix(said, want) && !strchr(said, '|') : !said, want ? want : "nothing is to be said", said); }

/* The names in the songs' files: "01=New 1 02=New 2 ..." */
static void names_are(const char *folder, const char *want)
{
	g_autofree char *dir = g_build_filename(g_get_home_dir(), "Music", folder, NULL);
	GString *s = g_string_new(NULL);
	for (int i = 1; i <= 12; i++) {
		g_autofree char *n = g_strdup_printf("%02d.ogg", i), *f = g_build_filename(dir, n, NULL);
		if (!g_file_test(f, G_FILE_TEST_EXISTS))
			continue;
		Track *t = track_new_from_file(f);
		g_string_append_printf(s, "%s%02d=%s", s->len ? " " : "", i, t ? t->title : "unreadable");
		track_unref(t);
	}
	g_autofree char *say = g_strdup_printf("%s is to be: %s\n     and is", folder, want);
	check(!strcmp(s->str, want), say, s->str);
	g_string_free(s, TRUE);
}

static char *names(const char *how, const char *other, int from, int to)
{
	GString *s = g_string_new(NULL);
	for (int i = 1; i <= 12; i++)
		if (i < from || i > to || other)
			g_string_append_printf(s, "%s%02d=%s %d", s->len ? " " : "", i, i < from || i > to ? how : other, i);
	return g_string_free(s, FALSE);
}

#define CASE(name) if (!strcmp(which, name))
static gboolean start(gpointer u)
{
	(void)u;
	for (int i = 0; i < 3000 && (!lib_loaded || lib_scanning || lib_tracks->len < 24); i++)
		wait_ms(10);
	check(lib_tracks->len == 24, "the library", "it isn't there");
	Album *a = NULL;
	for (guint i = 0; i < lib_albums->len; i++)
		if (!strcmp(((Album *)lib_albums->pdata[i])->title, "First"))
			a = lib_albums->pdata[i];
	check(a && a->tracks->len == 12, "the album", "it isn't there");
	if (!wrong) {
		GString *js = g_string_new("{\"id\":\"x\",\"title\":\"First, again\",\"date\":\"1999\",\"artist-credit\":[{\"name\":\"Someone\"}],\"media\":[{\"position\":1,\"tracks\":[");
		for (int i = 1; i <= 12; i++)
			g_string_append_printf(js, "%s{\"position\":%d,\"title\":\"New %d\"}", i > 1 ? "," : "", i, i);
		g_string_append(js, "]}]}");
		InfoAsk *ia = g_new0(InfoAsk, 1);
		ia->key = g_strdup(a->key);
		g_hash_table_add(pending, g_strdup(a->key));
		g_timeout_add(20, on_question, NULL);
		on_release(g_string_free_to_bytes(js), 200, ia);
		check(asked && changed_now, "the question", "it wasn't asked");
		wait_ms(300);
		for (int i = 0; i < 30000 && tags_writing(); i++) {
			if (strstr(which, "while they're written") && !lib_scanning)
				lib_scan_quietly();
			wait_ms(1);
		}
		wait_ms(200);
	}
	g_autofree char *b = names("Other", NULL, 13, 13), *whole = names("New", NULL, 13, 13);
	CASE("Nothing happens meanwhile") {
		is_said(NULL);
		names_are("A", whole);
	}
	CASE("The library is read again") {
		is_said(NULL);
		names_are("A", whole);
	}
	CASE("The library is read again and again while they're written") {
		is_said(NULL);
		names_are("A", whole);
	}
	CASE("Three songs are replaced by others") {
		is_said("Not all of the songs were changed");
		g_autofree char *w = names("New", "Quite another", 3, 5);
		names_are("A", w);
	}
	CASE("Three songs are replaced by others, and the library hasn't seen it") {
		is_said("Not all of the songs were changed");
		g_autofree char *w = names("New", "Quite another", 3, 5);
		names_are("A", w);
	}
	CASE("Three songs are moved away, and another comes") {
		is_said("Not all of the songs were changed");
		g_autofree char *w = names("New", NULL, 6, 8);
		names_are("A", w);
	}
	names_are("B", b);
	fflush(stdout);
	_exit(wrong ? 1 : 0);
}

int main(int argc, char **argv)
{
	which = argv[1];
	argv[1] = argv[0];
	g_timeout_add(1000, start, NULL);
	return music_main(argc - 1, argv + 1);
}
