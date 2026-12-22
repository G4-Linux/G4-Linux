/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Music's changing of songs' details and artwork (apps/music/tags.c) on real files. Run by music-library.sh.
 *   tags-test DIR: s.ogg s.opus s.mp3 s.flac s.m4a s.wav in it, 3 s long; art.jpg */
#include "music.h"
#include <sys/stat.h>
#include <unistd.h>
#include <taglib/tag_c.h>

GtkWidget *app_window;
static int failed, passed;
void ui_status(const char *t) { (void)t; }
void ui_show_error(const char *a, const char *b) { (void)a; (void)b; }
void lib_read_again(GPtrArray *p) { (void)p; }
Track *track_ref(Track *t) { return t; }
void track_unref(Track *t) { (void)t; }
GdkPixbuf *lib_square(GdkPixbuf *p, int s) { (void)s; return g_object_ref(p); }
void art_placeholder(cairo_t *c, GtkWidget *w, double x, double y, double s) { (void)c; (void)w; (void)x; (void)y; (void)s; }
char *nice_length(gint64 s) { (void)s; return g_strdup(""); }

static void check(const char *what, const char *f, gboolean ok)
{
	g_print("%s  %s: %s\n", ok ? "PASS" : "FAIL", f, what);
	if (ok) passed++; else failed++;
}

static char *get(const char *path, const char *prop)
{
	TagLib_File *f = taglib_file_new(path);
	char **v = taglib_property_get(f, prop);
	char *r = g_strdup(v && v[0] ? v[0] : "");
	if (v)
		taglib_property_free(v);
	taglib_file_free(f);
	return r;
}

static gboolean is(const char *path, const char *prop, const char *want)
{
	g_autofree char *v = get(path, prop);
	return !strcmp(v, want);
}

static gsize art_size(const char *path)
{
	TagLib_File *f = taglib_file_new(path);
	TagLib_Complex_Property_Attribute ***p = taglib_complex_property_get(f, "PICTURE");
	TagLib_Complex_Property_Picture_Data pic = {0};
	if (p)
		taglib_picture_from_complex_property(p, &pic);
	gsize n = pic.data ? pic.size : 0;
	if (p)
		taglib_complex_property_free(p);
	taglib_file_free(f);
	return n;
}

static int files_in(const char *dir)
{
	int n = 0;
	g_autoptr(GDir) d = g_dir_open(dir, 0, NULL);
	while (g_dir_read_name(d))
		n++;
	return n;
}

int main(int argc, char **argv)
{
	if (argc < 2)
		return 2;
	taglib_set_string_management_enabled(0);
	const char *dir = argv[1];
	if (argc == 4) {
		/* tags-test FILE TITLE N: its title N times (killed part-way, or on a full disk); the title and length after */
		for (int i = 0; i < atoi(argv[3]); i++) {
			g_autofree char *t = g_strdup_printf("%s %d", argv[2], i);
			TagEdit *e = tag_edit_new(argv[1]);
			tag_edit_set(e, TAG_TITLE, t);
			g_autoptr(GError) err = NULL;
			if (!tags_write_one(e, &err)) {
				g_print("refused: %s\n", err ? err->message : "(no reason given)");
				return 3;
			}
			tag_edit_free(e);
		}
		return 0;
	}
	char *art = NULL;
	gsize an;
	g_autofree char *af = g_build_filename(dir, "art.jpg", NULL);
	g_assert(g_file_get_contents(af, &art, &an, NULL));
	g_autoptr(GBytes) ab = g_bytes_new_take(art, an);
	int before = files_in(dir);
	static const char *const files[] = {"s.ogg", "s.opus", "s.mp3", "s.flac", "s.m4a", "s.wav"};
	for (guint i = 0; i < G_N_ELEMENTS(files); i++) {
		g_autofree char *p = g_build_filename(dir, files[i], NULL);
		TagEdit *e = tag_edit_new(p);
		tag_edit_set(e, TAG_TITLE, "P\xc5\x8dkarekare Ana");
		tag_edit_set(e, TAG_ALBUM_ARTIST, "Various");
		tag_edit_set(e, TAG_YEAR, "1914");
		tag_edit_set(e, TAG_NUMBER, "4");
		e->art = g_bytes_ref(ab);
		g_autoptr(GError) err = NULL;
		gboolean ok = tags_write_one(e, &err);
		check(err ? err->message : "written", files[i], ok);
		check("the details are there, the rest as they were", files[i], is(p, "TITLE", "P\xc5\x8dkarekare Ana") &&
		      is(p, "ALBUMARTIST", "Various") && is(p, "ARTIST", "Someone") && is(p, "ALBUM", "First"));
		g_autofree char *num = get(p, "TRACKNUMBER"), *date = get(p, "DATE");
		check("track and year", files[i], g_str_has_prefix(num, "4") && g_str_has_prefix(date, "1914"));
		check("the artwork, byte for byte", files[i], art_size(p) == an);
		tag_edit_free(e);
		e = tag_edit_new(p);
		tag_edit_set(e, TAG_ALBUM, "");
		e->drop_art = TRUE;
		check("album and artwork taken away", files[i], tags_write_one(e, NULL) && is(p, "ALBUM", "") && !art_size(p) &&
		      is(p, "ARTIST", "Someone"));
		tag_edit_free(e);
	}
	/* Two changes to one song at the same moment: Song Info, while the names that were found for its album are written */
	g_application_set_default(g_application_new(NULL, G_APPLICATION_NON_UNIQUE));
	g_autofree char *both = g_build_filename(dir, "s.flac", NULL);
	int kept = 0;
	for (int i = 0; i < 10; i++) {
		g_autofree char *title = g_strdup_printf("Song %d", i), *artist = g_strdup_printf("Singer %d", i);
		for (int j = 0; j < 2; j++) {
			GPtrArray *edits = g_ptr_array_new_with_free_func((GDestroyNotify)tag_edit_free);
			TagEdit *one = tag_edit_new(both);
			tag_edit_set(one, j ? TAG_ARTIST : TAG_TITLE, j ? artist : title);
			g_ptr_array_add(edits, one);
			tags_write(edits, "");
		}
		while (tags_writing())
			g_main_context_iteration(NULL, TRUE);
		kept += is(both, "TITLE", title) && is(both, "ARTIST", artist);
	}
	check("two changes at the same moment, ten times: both stay", "s.flac", kept == 10);
	/* What can't be changed is left as it was */
	g_autofree char *no = g_build_filename(dir, "not a song.mp3", NULL), *was = NULL;
	TagEdit *e = tag_edit_new(no);
	tag_edit_set(e, TAG_TITLE, "X");
	g_autoptr(GError) err = NULL;
	gboolean ok = tags_write_one(e, &err);
	g_file_get_contents(no, &was, NULL, NULL);
	/* (TagLib takes any .mp3 for one: then the words must still be there, after the tag) */
	gsize wn = 0;
	g_autofree char *now = NULL;
	g_file_get_contents(no, &now, &wn, NULL);
	check(ok ? "a file that isn't a song: tagged, its words kept" : "a file that isn't a song: refused, untouched", "not a song.mp3",
	      wn >= 6 && (ok ? memmem(now, wn, "words\n", 6) != NULL : wn == 6 && !strcmp(was, "words\n")));
	tag_edit_free(e);
	check("nothing is left behind", "folder", files_in(dir) == before);
	g_print("tags: %d passed, %d failed\n", passed, failed);
	return failed != 0;
}
