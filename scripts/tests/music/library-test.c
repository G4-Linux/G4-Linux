/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Music's library (apps/music/library.c) without its window: a folder of songs whose names aren't all UTF-8,
 * playlists and play counts kept, read again, and following songs that are moved. Run by music-library.sh. */
#include "music.h"
#include <glib/gstdio.h>
#include <stdio.h>
#include <unistd.h>

GtkWidget *app_window;
GKeyFile *settings;
char *library_override;
static GMainLoop *loop;
static int failed, passed;

void ui_library_changed(void) {}
void ui_status(const char *t) { if (!t && loop) g_main_loop_quit(loop); }     /* (NULL: the scan is done) */
void ui_show_error(const char *a, const char *b) { g_print("error shown: %s: %s\n", a, b); }
void ui_refresh_rows(void) {}
void ui_set_cover_for_album(Album *a) { (void)a; }
void player_library_changed(void) {}
void online_want_cover(Album *a) { (void)a; }

static void check(const char *what, gboolean ok)
{
	g_print("%s  %s\n", ok ? "PASS" : "FAIL", what);
	if (ok) passed++; else failed++;
}

static void scan(void)
{
	loop = g_main_loop_new(NULL, FALSE);
	g_main_loop_run(loop);
	g_clear_pointer(&loop, g_main_loop_unref);
}

static char *read_all(const char *f)
{
	char *d = NULL;
	g_file_get_contents(f, &d, NULL, NULL);
	return d ? d : g_strdup("");
}

/* argv: STEP MUSICDIR; the steps run as separate programs, as Music's starts are. */
int main(int argc, char **argv)
{
	if (argc < 3)
		return 2;
	gst_init(NULL, NULL);
	settings = g_key_file_new();
	const char *dir = argv[2];
	g_autofree char *odd = g_strconcat(dir, "/Old Mac/Caf\xe9.ogg", NULL), *plain = g_strconcat(dir, "/A/1.ogg", NULL);
	g_autofree char *data = lib_data_dir(), *lists = g_build_filename(data, "playlists.json", NULL);
	g_autofree char *cache = lib_cache_dir(), *index = g_build_filename(cache, "library.json", NULL);
	lib_init();
	scan();
	if (!strcmp(argv[1], "make")) {
		check("every song is found, the oddly named too", lib_tracks->len == 4 && lib_find(odd) && lib_find(plain));
		check("its name reads as words", lib_find(odd) && !strcmp(lib_find(odd)->title, "Caf\xc3\xa9"));
		Playlist *a = playlist_new("Road Trip"), *b = playlist_new("Old \"Songs\"");
		playlist_add(a, lib_find(plain));
		playlist_add(b, lib_find(odd));
		playlist_add(b, lib_find(plain));
		lib_save_playlists();
		lib_played(lib_find(odd));
		lib_played(lib_find(odd));
		lib_save_stats();
		g_autofree char *t = read_all(lists), *i = read_all(index);
		check("what's written is UTF-8", g_utf8_validate(t, -1, NULL) && g_utf8_validate(i, -1, NULL) && *t && *i);
	} else if (!strcmp(argv[1], "spin")) {
		/* a playlist changed for ever, until it's killed; 40 songs more, then none */
		Playlist *p = lib_playlists->pdata[0];
		for (int i = 0;; i++) {
			playlist_add(p, lib_find(plain));
			if (i % 40 == 39)
				g_ptr_array_set_size(p->paths, 1);
			lib_save_playlists();
		}
	} else if (!strcmp(argv[1], "full")) {
		playlist_new("One too many");
		lib_save_playlists();
		g_print("saved: %s\n", strstr(read_all(lists), "One too many") ? "yes" : "no");
		return 0;
	} else if (!strcmp(argv[1], "again")) {
		check("both playlists are back", lib_playlists->len == 2);
		Playlist *b = lib_playlists->len == 2 ? lib_playlists->pdata[1] : NULL;
		check("...with the oddly named song", b && b->paths->len == 2 && !strcmp(b->paths->pdata[0], odd));
		check("...and its play count", lib_find(odd) && lib_find(odd)->plays == 2);
		/* Export, then import: .m3u8 as we write it, and one another program wrote */
		g_autofree char *m3u = g_strconcat(dir, "/Trip.m3u8", NULL), *text = playlist_as_m3u(b), *was = lib_playlists_text();
		g_file_set_contents(m3u, text, -1, NULL);
		int missing = -1;
		Playlist *c = playlist_from_file(m3u, &missing);
		check("a playlist exported and imported is the same", c && missing == 0 && !strcmp(c->name, "Trip") &&
		      c->paths->len == 2 && !strcmp(c->paths->pdata[0], odd) && !strcmp(c->paths->pdata[1], plain));
		g_file_set_contents(m3u, "#EXTM3U\r\n#EXTINF:1,X\r\nA\\1.ogg\r\nA/not here.ogg\r\n", -1, NULL);
		c = playlist_from_file(m3u, &missing);
		check("one with relative names, back-slashes and CR LF", c && c->paths->len == 1 && missing == 1 && !strcmp(c->paths->pdata[0], plain));
		g_autofree char *pls = g_strconcat(dir, "/P.pls", NULL);
		g_autofree char *pt = g_strdup_printf("[playlist]\nFile1=%s\nTitle1=One\nLength1=1\nNumberOfEntries=1\nVersion=2\n", plain);
		g_file_set_contents(pls, pt, -1, NULL);
		c = playlist_from_file(pls, &missing);
		check("a .pls", c && c->paths->len == 1 && missing == 0);
		lib_playlists_from_text(was);
		g_autofree char *now = lib_playlists_text();
		check("Undo puts the playlists back exactly", !strcmp(was, now) && lib_playlists->len == 2);
	} else if (!strcmp(argv[1], "legacy")) {
		/* (playlists.json as Music wrote it before, with the raw byte in it) */
		check("a playlists file from before is mended, not lost", lib_playlists->len == 2);
		Playlist *b = lib_playlists->len == 2 ? lib_playlists->pdata[1] : NULL;
		check("...the odd name as it was", b && b->paths->len == 1 && !strcmp(b->paths->pdata[0], odd));
	} else if (!strcmp(argv[1], "damaged")) {
		playlist_new("Fresh");
		lib_save_playlists();
		gboolean kept = FALSE;
		g_autoptr(GDir) d = g_dir_open(data, 0, NULL);
		const char *n;
		while ((n = g_dir_read_name(d)))
			if (g_str_has_prefix(n, "playlists.json.unreadable-")) {
				g_autofree char *f = g_build_filename(data, n, NULL), *t = read_all(f);
				kept = strstr(t, "Precious") != NULL;
			}
		check("a playlists file that can't be read is kept, not written over", kept);
	} else if (!strcmp(argv[1], "moved")) {
		/* (the script moved A/1.ogg to B/one.ogg and Caf\xe9.ogg to Cafe.ogg) */
		g_autofree char *to = g_strconcat(dir, "/B/one.ogg", NULL), *cafe = g_strconcat(dir, "/Old Mac/Cafe.ogg", NULL);
		Playlist *a = lib_playlists->len ? lib_playlists->pdata[0] : NULL;
		check("a song moved to another folder stays in its playlist",
		      a && a->paths->len == 1 && !strcmp(a->paths->pdata[0], to) && lib_find(to));
		check("a song renamed keeps its play count", lib_find(cafe) && lib_find(cafe)->plays == 2);
		check("the old names are gone", !lib_find(plain) && !lib_find(odd) && lib_tracks->len == 4);
	}
	g_print("%s: %d passed, %d failed\n", argv[1], passed, failed);
	return failed != 0;
}
