/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Importing CDs (apps/music/cd.c) without a drive or a window: a tone stands for each disc, everything else is Music's own
 * (names, folders, tags, the library). A CD imported never takes the place of songs that are there. Run by music-cd.sh. */
#include <errno.h>
#include <gst/gst.h>
#include <gtk/gtk.h>
#include <string.h>

static int tone;
static GstElement *made_up_drive(const char *desc, GError **e)
{
	const char *from = "cdparanoiasrc name=cd", *rest = strstr(desc, from);
	g_autofree char *d = g_strdup_printf("audiotestsrc name=cd num-buffers=30 freq=%d%s", tone, rest ? rest + strlen(from) : desc);
	return gst_parse_launch(d, e);
}
/* A disk with room for so many songs more; -1: for all */
static int room = -1;
static int made_up_disk(const char *from, const char *to)
{
	if (!room) {
		errno = ENOSPC;
		return -1;
	}
	room -= room > 0;
	return rename(from, to);
}
#define gst_parse_launch made_up_drive
#define rename made_up_disk
#define gtk_progress_bar_set_fraction(w, f) ((void)(w), (void)(f))
#define gtk_label_set_text(w, s) ((void)(w), (void)(s))
#include "cd.c"

GtkWidget *app_window;
GKeyFile *settings;
char *library_override;
Track *player_track;
static char *said;
static int failed, passed;

void ui_library_changed(void) {}
void ui_status(const char *t)
{
	if (t && g_str_has_prefix(t, "Importing “"))
		return;                 /* (how far it is) */
	g_free(said);
	said = g_strdup(t);
}
void ui_show_error(const char *a, const char *b) { g_print("error shown: %s: %s\n", a, b); }
void ui_refresh_rows(void) {}
void ui_cd_changed(void) {}
void ui_set_cover_for_album(Album *a) { (void)a; }
void player_library_changed(void) {}
void player_stop(void) {}
gboolean player_have(const char *n) { (void)n; return TRUE; }
void online_want_cover(Album *a) { (void)a; }
void online_cd_lookup(const char *d, int n) { (void)d; (void)n; }
GtkWidget *songs_view_new(gboolean a) { (void)a; return NULL; }
void songs_view_set(GtkWidget *w, GPtrArray *t) { (void)w; (void)t; }
cairo_surface_t *ui_icon(const char *n, int s, double r, double g, double b) { (void)n; (void)s; (void)r; (void)g; (void)b; return NULL; }

static void check(const char *what, gboolean ok)
{
	g_print("%s  %s\n", ok ? "PASS" : "FAIL", what);
	if (ok) passed++; else failed++;
}

/* (audiotestsrc has no "device" and "track") */
static void quiet(const char *d, GLogLevelFlags l, const char *m, gpointer u)
{
	if (!strstr(m, "has no property named"))
		g_log_default_handler(d, l, m, u);
}

static void turn(int hundredths)
{
	for (int n = 0; n < hundredths; n++) {
		while (g_main_context_iteration(NULL, FALSE));
		g_usleep(10000);
	}
}

/* The disc ID, TITLE and ARTIST (NULL: nobody knows them) with 3 songs, as read_disc() and apply() make one; then Import CD.
 * SAID is what the panel still says when the library has been looked through again. */
static void import(const char *id, int hz, const char *title, const char *artist)
{
	static char *names[] = {"One", "Two", "Three", NULL};
	AudioCD *c = g_new0(AudioCD, 1);
	c->discid = g_strdup(id);
	c->first = 1;
	c->ntracks = 3;
	c->tracks = g_ptr_array_new_with_free_func((GDestroyNotify)track_unref);
	for (int t = 1; t <= 3; t++) {
		Track *tr = g_new0(Track, 1);
		tr->ref = 1;
		tr->path = g_strdup_printf("cdda://%d", t);
		tr->title = g_strdup_printf("Track %d", t);
		tr->number = t;
		tr->length = 1;
		tr->k_genre = g_strdup("");
		tr->hay = g_strdup("");
		tr->akey = g_strconcat("cd:", id, NULL);
		g_ptr_array_add(c->tracks, tr);
	}
	apply(c, title, artist, 0, title ? names : NULL);
	cd_free(cd_now);
	cd_now = c;
	tone = hz;
	g_clear_pointer(&said, g_free);
	cd_import();
	for (int n = 0; cd_importing() && n < 6000; n++)
		turn(1);
	for (int n = 0; lib_scanning && n < 3000; n++)
		turn(1);
}

static char *sum(const char *file)
{
	g_autofree char *d = NULL;
	gsize n = 0;
	return g_file_get_contents(file, &d, &n, NULL) ? g_compute_checksum_for_data(G_CHECKSUM_MD5, (guchar *)d, n) : g_strdup("none");
}

/* Every song under DIR: its name and checksum, a line each */
static int all(const char *dir, const char *under, GString *to)
{
	g_autoptr(GDir) d = g_dir_open(dir, 0, NULL);
	g_autoptr(GPtrArray) names = g_ptr_array_new_with_free_func(g_free);
	const char *n;
	int k = 0;
	while (d && (n = g_dir_read_name(d)))
		g_ptr_array_add(names, g_strdup(n));
	g_ptr_array_sort_values(names, (GCompareFunc)strcmp);
	for (guint i = 0; i < names->len; i++) {
		g_autofree char *p = g_build_filename(dir, names->pdata[i], NULL), *name = g_strconcat(under, "/", names->pdata[i], NULL);
		if (g_file_test(p, G_FILE_TEST_IS_DIR)) {
			k += all(p, name, to);
			continue;
		}
		g_autofree char *s = sum(p);
		g_string_append_printf(to, "%s %s\n", s, name);
		k++;
	}
	return k;
}

static char *album_of(const char *file)
{
	TagLib_File *f = taglib_file_new(file);
	char *a = f && taglib_file_is_valid(f) ? taglib_tag_album(taglib_file_tag(f)) : NULL, *mine = g_strdup(a ? a : "none");
	taglib_free(a);
	if (f)
		taglib_file_free(f);
	return mine;
}

/* argv: MUSICDIR FORMAT */
int main(int argc, char **argv)
{
	if (argc < 3)
		return 2;
	gst_init(NULL, NULL);
	g_log_set_default_handler(quiet, NULL);
	settings = g_key_file_new();
	g_key_file_set_string(settings, "Import", "format", argv[2]);
	const char *dir = argv[1], *ext;
	pipeline_for(argv[2], &ext);
	library_override = argv[1];
	lib_init();
	turn(50);
	g_autofree char *cd = g_build_filename(dir, "Unknown Artist", "Audio CD", NULL);
	g_autofree char *one = g_strdup_printf("%s/01 Track 1.%s", cd, ext), *two = g_strdup_printf("%s/02 Track 2.%s", cd, ext);
	g_autofree char *other = g_strdup_printf("%s 2/01 Track 1.%s", cd, ext);
	g_autoptr(GString) was = g_string_new(NULL), now = g_string_new(NULL);

	import("DiscA", 330, NULL, NULL);
	check("a CD nobody knows the names of: its 3 songs", all(dir, "", was) == 3 && g_file_test(one, G_FILE_TEST_EXISTS));
	/* (somebody types in what the song is, as Song Info does) */
	TagLib_File *f = taglib_file_new(one);
	taglib_tag_set_title(taglib_file_tag(f), "Blue Train");
	taglib_file_save(f);
	taglib_file_free(f);
	g_string_truncate(was, 0);
	all(dir, "", was);

	import("DiscB", 880, NULL, NULL);
	g_autofree char *a1 = sum(one), *b1 = sum(other), *al = album_of(other);
	int k = all(dir, "", now);
	check("another such CD: 3 songs more", k == 6);
	check("...and the first one's are as they were", g_str_has_prefix(now->str, was->str));
	check("...in an album of its own", strcmp(a1, b1) && !strcmp(al, "Audio CD 2"));
	g_string_assign(was, now->str);

	import("DiscA", 330, NULL, NULL);
	g_string_truncate(now, 0);
	k = all(dir, "", now);
	check("the first CD again: nothing changes, and it's said", k == 6 && !strcmp(was->str, now->str) &&
	      said && !strcmp(said, "The songs of “Audio CD” are in your library already."));
	import("DiscB", 880, NULL, NULL);
	g_string_truncate(now, 0);
	k = all(dir, "", now);
	check("the second again: nor then", k == 6 && !strcmp(was->str, now->str));

	unlink(two);
	import("DiscA", 330, NULL, NULL);
	g_autofree char *a = sum(one);
	g_string_truncate(now, 0);
	check("a song of it was deleted: only that one comes again", all(dir, "", now) == 6 && !strcmp(a, a1) && said &&
	      !strcmp(said, "Imported 1 song from “Audio CD”. The others are in your library already."));

	g_autofree char *hits = g_strdup_printf("%s/Someone/Hits/02 Two.%s", dir, ext), *hits2 = g_strdup_printf("%s/Someone/Hits 2/02 Two.%s", dir, ext);
	import("DiscC", 440, "Hits", "Someone");
	g_autofree char *c1 = sum(hits), *plain = g_strdup(said);
	import("DiscD", 660, "Hits", "Someone");
	g_autofree char *c2 = sum(hits), *d1 = sum(hits2), *dl = album_of(hits2);
	check("a CD with names", strcmp(c1, "none") && plain && !strcmp(plain, "Imported 3 songs from “Hits”."));
	check("another by the same name, its songs named the same: both are here", !strcmp(c1, c2) && strcmp(d1, "none") && strcmp(d1, c1) &&
	      !strcmp(dl, "Hits"));
	g_string_truncate(now, 0);
	k = all(dir, "", now);
	check("nothing half done is left behind", k == 12 && !strstr(now->str, ".part"));
	g_autoptr(GString) name = g_string_new(NULL);
	for (int i = 0; i < 100; i++)
		g_string_append(name, "\xe9\x9f\xb3");
	import("DiscE", 550, name->str, "Someone");
	check("a CD whose name is a hundred Japanese letters", all(dir, "", now) == 15);
	room = 1;
	import("DiscF", 770, "Short", "Someone");
	g_string_truncate(now, 0);
	check("the disk is full after one song: that's said, and stays to be read", all(dir, "", now) == 16 && !strstr(now->str, ".part") &&
	      said && !strcmp(said, "Importing stopped: No space left on device"));
	g_print("%s: %d passed, %d failed\n", argv[2], passed, failed);
	return failed != 0;
}
