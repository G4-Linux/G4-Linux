/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Music: a playlist file from elsewhere (.m3u or .pls), and its own playlists' JSON. */
#include "library.c"

GKeyFile *settings;
GtkWidget *app_window;
void ui_show_error(const char *t, const char *d) { (void)t; (void)d; }
char *library_override;
void ui_library_changed(void) { }
void ui_status(const char *t) { (void)t; }
void ui_refresh_rows(void) { }
void ui_set_cover_for_album(Album *a) { (void)a; }
void player_library_changed(void) { }
void online_want_cover(Album *a) { (void)a; }

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	static int once;
	if (!once++) {
		lib_playlists = g_ptr_array_new();
		by_path = g_hash_table_new(g_str_hash, g_str_equal);
	}
	if (!size)
		return 0;
	g_autofree char *s = g_strndup((const char *)data + 1, size - 1);
	if (data[0] & 1) {
		g_autofree char *f = g_strdup_printf("%s/fuzz-%d.%s", g_get_tmp_dir(), (int)getpid(), data[0] & 2 ? "pls" : "m3u");
		g_file_set_contents(f, s, -1, NULL);
		int missing;
		Playlist *p = playlist_from_file(f, &missing);
		g_assert(!p);          /* (none of its songs are here) */
		unlink(f);
	} else {
		g_autofree char *ok = mend(s, strlen(s));
		g_assert(g_utf8_validate(ok, -1, NULL) || !g_utf8_validate(s, -1, NULL));
		lib_playlists_from_text(ok);
		g_free(lib_playlists_text());
		g_autofree char *n = lib_json_name(s), *b = lib_json_name_back(n);
	}
	return 0;
}
