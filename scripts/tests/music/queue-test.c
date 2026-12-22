/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Music's Up Next: songs put next or later, moved, taken out (apps/music/player.c). Run by music-library.sh. */
#include "../../../apps/music/player.c"

GPtrArray *lib_tracks;
GKeyFile *settings;
SoupSession *online_session(void) { return NULL; }
void mpris_seeked(double t) { (void)t; }
static int failed, passed;
Track *track_ref(Track *t) { return t; }
void track_unref(Track *t) { (void)t; }
Track *lib_find(const char *p) { (void)p; return NULL; }
void lib_played(Track *t) { (void)t; }
void mpris_changed(void) {}
void visual_prepare(GstElement *bin) { (void)bin; }
void ui_now_playing_changed(void) {}
void ui_state_changed(void) {}
void ui_status(const char *s) { (void)s; }
void ui_show_error(const char *a, const char *b) { (void)a; (void)b; }

static void check(const char *what, gboolean ok, const char *got)
{
	g_print("%s  %s%s%s\n", ok ? "PASS" : "FAIL", what, ok ? "" : ": ", ok ? "" : got);
	if (ok) passed++; else failed++;
}

static void is(const char *what, const char *want)
{
	g_autoptr(GPtrArray) n = player_up_next(100);
	g_autoptr(GString) s = g_string_new(NULL);
	for (guint i = 0; i < n->len; i++)
		g_string_append(s, ((Track *)n->pdata[i])->title);
	check(what, !strcmp(s->str, want), s->str);
}

int main(int argc, char **argv)
{
	gst_init(&argc, &argv);
	static Track t[8];
	static const char *const names[] = {"a", "b", "c", "d", "e", "x", "y", "z"};
	g_autoptr(GPtrArray) five = g_ptr_array_new(), two = g_ptr_array_new(), one = g_ptr_array_new();
	for (int i = 0; i < 8; i++) {
		t[i].title = (char *)names[i];
		t[i].path = g_strdup_printf("/nowhere/%s", names[i]);
		g_ptr_array_add(i < 5 ? five : i < 7 ? two : one, &t[i]);
	}
	settings = g_key_file_new();
	player_init();
	player_play_list(five, 1);
	is("what follows", "cde");
	player_queue_add(two, TRUE);
	is("two put next, in their order", "xycde");
	player_queue_add(one, FALSE);
	is("one put last", "xycdez");
	player_queue_move(0, 2);
	is("the first moved to third", "ycxdez");
	player_queue_move(5, 0);
	is("the last moved to first", "zycxde");
	player_queue_remove(1);
	is("the second taken out", "zcxde");
	player_queue_jump(2);
	is("the third played: what follows it", "de");
	player_queue_clear();
	is("cleared", "");
	player_queue_add(two, FALSE);
	is("added after a clear", "xy");
	player_play_list(five, 0);
	player_set_shuffle(TRUE);
	player_queue_add(one, TRUE);
	g_autoptr(GPtrArray) n = player_up_next(1);
	check("shuffled: Play Next is next", n->len && n->pdata[0] == &t[7], "another");
	g_print("queue: %d passed, %d failed\n", passed, failed);
	return failed != 0;
}
