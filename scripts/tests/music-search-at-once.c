// SPDX-License-Identifier: GPL-2.0-or-later
// Music: what's done right after a search's last letter isn't done to a song or an album chosen before it. The whole program runs, with four songs and a
// playlist of its own. One case for each run. By search-at-once.sh.
#define main music_main
#include "main.c"
#undef main
#include "find-hands.h"

static char *info;               /* what's in the fields of the Song Info that came, if one did */

static void titles_in(GtkWidget *w, gpointer u)
{
	(void)u;
	if (GTK_IS_ENTRY(w)) {
		char *was = info;
		info = g_strdup_printf("%s%s, ", was ? was : "", gtk_entry_get_text(GTK_ENTRY(w)));
		g_free(was);
	}
	if (GTK_IS_CONTAINER(w))
		gtk_container_forall(GTK_CONTAINER(w), titles_in, u);
}

static gboolean on_info(gpointer u)
{
	(void)u;
	g_autoptr(GList) tops = gtk_window_list_toplevels();
	for (GList *l = tops; l; l = l->next)
		if (GTK_IS_DIALOG(l->data) && gtk_widget_get_mapped(l->data) && !info) {
			titles_in(l->data, NULL);
			gtk_dialog_response(l->data, GTK_RESPONSE_CANCEL);
			break;
		}
	return G_SOURCE_CONTINUE;
}

static void is_about(const char *want)
{
	wait_ms(500);
	g_autofree char *what = g_strdup_printf("Song Info is to be about %s, is about", want ? want : "nothing");
	check(want ? info && strstr(info, want) : !info, what, info);
}

static void choose(GtkWidget *list, const char *title)
{
	GtkTreeModel *m = gtk_tree_view_get_model(GTK_TREE_VIEW(list));
	GtkTreeSelection *s = gtk_tree_view_get_selection(GTK_TREE_VIEW(list));
	GtkTreeIter it;
	gboolean did = FALSE;
	gtk_tree_selection_unselect_all(s);
	for (gboolean on = gtk_tree_model_get_iter_first(m, &it); on; on = gtk_tree_model_iter_next(m, &it)) {
		Track *t;
		gtk_tree_model_get(m, &it, 0, &t, -1);
		if (!strcmp(t->title, title))
			gtk_tree_selection_select_iter(s, &it), did = TRUE;
	}
	check(did, "to begin with it's to be chosen", title);
}

static void playlist_is(Playlist *p, const char *want)
{
	wait_ms(300);
	GString *s = g_string_new(NULL);
	for (guint i = 0; i < p->paths->len; i++) {
		Track *t = lib_find(p->paths->pdata[i]);
		g_string_append_printf(s, "%s%s", s->len ? ", " : "", t ? t->title : "?");
	}
	check(!strcmp(s->str, want), "the playlist's songs", s->str);
}

static void up_next_is(const char *want)
{
	wait_ms(300);
	check(!player_track, "nothing is to play, does", player_track ? player_track->title : NULL);
	g_autoptr(GPtrArray) a = player_up_next(10);
	GString *s = g_string_new(NULL);
	for (guint i = 0; i < a->len; i++)
		g_string_append_printf(s, "%s%s", s->len ? ", " : "", ((Track *)a->pdata[i])->title);
	check(!strcmp(s->str, want), "Up Next's songs", s->str);
}

/* A playlist of three, on show */
static Playlist *three(void)
{
	Playlist *p = playlist_new("Three");
	static const char *const songs3[] = {"Alpha", "Bravo", "Charlie"};
	for (int i = 0; i < 3; i++)
		for (guint k = 0; k < lib_tracks->len; k++)
			if (!strcmp(((Track *)lib_tracks->pdata[k])->title, songs3[i]))
				playlist_add(p, lib_tracks->pdata[k]);
	g_ptr_array_add(lib_playlists, p);
	go(P_PLAYLIST, p);
	wait_ms(300);
	return p;
}

#define ACT(name) g_action_group_activate_action(G_ACTION_GROUP(app), name, NULL)
static void go_on(void)
{
	go(P_SONGS, NULL);
	wait_ms(300);
	CASE("Music: Song Info, another one searched for") {
		choose(songs, "Alpha");
		key(GDK_KEY_f, GDK_CONTROL_MASK);
		letters("bravo");
		key(GDK_KEY_i, GDK_CONTROL_MASK);
		is_about(NULL);
	}
	CASE("Music: Song Info, no search") {
		choose(songs, "Alpha");
		key(GDK_KEY_i, GDK_CONTROL_MASK);
		is_about("Alpha");
	}
	CASE("Music: Song Info, a song clicked right after the last letter") {
		choose(songs, "Alpha");
		key(GDK_KEY_f, GDK_CONTROL_MASK);
		letters("bravo");
		choose(songs, "Charlie");
		key(GDK_KEY_i, GDK_CONTROL_MASK);
		is_about("Charlie");
	}
	CASE("Music: Play Later, another one searched for") {
		choose(songs, "Alpha");
		key(GDK_KEY_f, GDK_CONTROL_MASK);
		letters("bravo");
		ACT("play-later");
		up_next_is("");
	}
	CASE("Music: Remove from Playlist, another one searched for") {
		Playlist *p = three();
		playlist_is(p, "Alpha, Bravo, Charlie");
		choose(plist, "Alpha");
		key(GDK_KEY_f, GDK_CONTROL_MASK);
		letters("bravo");
		ACT("remove");
		playlist_is(p, "Alpha, Bravo, Charlie");
	}
	CASE("Music: Remove from Playlist, the same song clicked again right after the last letter") {
		Playlist *p = three();
		choose(plist, "Alpha");
		key(GDK_KEY_f, GDK_CONTROL_MASK);
		letters("bravo");
		GdkRectangle r;
		g_autoptr(GtkTreePath) top = gtk_tree_path_new_first();
		gtk_tree_view_get_cell_area(GTK_TREE_VIEW(plist), top, gtk_tree_view_get_column(GTK_TREE_VIEW(plist), 1), &r);
		press_at(gtk_tree_view_get_bin_window(GTK_TREE_VIEW(plist)), r.x + 5, r.y + r.height / 2);
		check(ui_selected_track() && !strcmp(ui_selected_track()->title, "Alpha"), "still to be chosen", "Alpha");
		ACT("remove");
		playlist_is(p, "Bravo, Charlie");
	}
	CASE("Music: Remove from Playlist, no search") {
		Playlist *p = three();
		choose(plist, "Alpha");
		ACT("remove");
		playlist_is(p, "Bravo, Charlie");
	}
}

static gboolean start(gpointer u)
{
	(void)u;
	for (int i = 0; i < 3000 && (!lib_loaded || lib_scanning || lib_tracks->len < 4); i++)
		wait_ms(10);
	check(lib_tracks->len == 4, "the library", "it isn't there");
	hands_on = app_window;
	g_timeout_add(20, on_info, NULL);
	if (!wrong)
		go_on();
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
