/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * The song tables: the Songs list (columns to sort by, rows striped in the theme's colours,
 * the song playing in bold with a speaker beside it), and an album's songs (on its page
 * and on the Artists page: number, name, the artist only when they differ, and time, the
 * numbers and times in grey, no headings).
 */
#include "music.h"

enum { C_NOW, C_NUM, C_NAME, C_TIME, C_ARTIST, C_ALBUM, C_GENRE, C_PLAYS, C_ORDER };
enum { M_TRACK, M_ORDER };         /* the model: the song, and its place in the playlist */

/* The rows' two colours: the theme's content and every-other-row colours (g4_content,
 * g4_row_alt), Light or Dark, read again whenever the theme changes. (Until then, Light's.) */
static GdkRGBA stripe_a = {1, 1, 1, 1}, stripe_b = {0xf4 / 255.0, 0xf5 / 255.0, 0xf5 / 255.0, 1};

static GdkPixbuf *speaker, *speaker_on;   /* in the accent colour, and to be read on it (the chosen row) */
static GdkPixbuf *make_speaker(const GdkRGBA *c);

static void on_songs_style(GtkWidget *v, gpointer u)
{
	(void)u;
	GtkStyleContext *sc = gtk_widget_get_style_context(v);
	GdkRGBA a, b;
	if (gtk_style_context_lookup_color(sc, "g4_content", &a) || gtk_style_context_lookup_color(sc, "theme_base_color", &a))
		stripe_a = a;
	if (gtk_style_context_lookup_color(sc, "g4_row_alt", &b))
		stripe_b = b;
	else {
		/* (another theme: a touch of its text colour over its base) */
		GdkRGBA fg;
		gtk_style_context_get_color(sc, GTK_STATE_FLAG_NORMAL, &fg);
		stripe_b = (GdkRGBA){stripe_a.red * .96 + fg.red * .04, stripe_a.green * .96 + fg.green * .04,
				     stripe_a.blue * .96 + fg.blue * .04, 1};
	}
	static GdkRGBA had, had_on;
	ui_colour(v, "g4_accent", &a, 0x0071eb);
	ui_colour(v, "g4_on_accent", &b, 0xffffff);
	if (!speaker || !gdk_rgba_equal(&a, &had) || !gdk_rgba_equal(&b, &had_on)) {
		g_clear_object(&speaker);
		g_clear_object(&speaker_on);
		speaker = make_speaker(&a);
		speaker_on = make_speaker(&b);
		had = a;
		had_on = b;
	}
	gtk_widget_queue_draw(v);
}
static PangoAttrList *grey;        /* numbers and times: the words' colour, fainter (white when chosen) */

static Track *row_track(GtkTreeModel *m, GtkTreeIter *it)
{
	Track *t = NULL;
	gtk_tree_model_get(m, it, 0, &t, -1);
	return t;
}

static gboolean is_playing(Track *t)
{
	return player_track && t && (player_track == t || !strcmp(player_track->path, t->path));
}

static void cell(GtkTreeViewColumn *col, GtkCellRenderer *r, GtkTreeModel *m, GtkTreeIter *it, gpointer data)
{
	int which = GPOINTER_TO_INT(data);
	Track *t = row_track(m, it);
	if (!t)
		return;
	GtkTreePath *p = gtk_tree_model_get_path(m, it);
	int row = gtk_tree_path_get_indices(p)[0];
	gtk_tree_path_free(p);
	g_object_set(r, "cell-background-rgba", row & 1 ? &stripe_b : &stripe_a, NULL);
	if (which == C_NOW) {
		GtkWidget *v = gtk_tree_view_column_get_tree_view(col);
		gboolean lit = gtk_tree_selection_iter_is_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(v)), it) &&
				!(gtk_widget_get_state_flags(v) & GTK_STATE_FLAG_BACKDROP);
		g_object_set(r, "pixbuf", !is_playing(t) ? NULL : lit ? speaker_on : speaker, NULL);
		return;
	}
	char buf[32];
	const char *s = NULL;
	switch (which) {
	case C_ORDER: {
		int at;
		gtk_tree_model_get(m, it, M_ORDER, &at, -1);
		g_snprintf(buf, sizeof buf, "%d", at + 1), s = buf;
		break;
	}
	case C_NUM:
		if (t->number)
			g_snprintf(buf, sizeof buf, "%d", t->number), s = buf;
		break;
	case C_NAME: s = t->title; break;
	case C_TIME:
		if (t->length > 0) {
			if (t->length >= 3600)
				g_snprintf(buf, sizeof buf, "%d:%02d:%02d", t->length / 3600, t->length / 60 % 60, t->length % 60);
			else
				g_snprintf(buf, sizeof buf, "%d:%02d", t->length / 60, t->length % 60);
			s = buf;
		}
		break;
	case C_ARTIST: s = t->artist; break;
	case C_ALBUM: s = t->album; break;
	case C_GENRE: s = t->genre; break;
	case C_PLAYS:
		if (t->plays)
			g_snprintf(buf, sizeof buf, "%d", t->plays), s = buf;
		break;
	}
	g_object_set(r, "text", s ? s : "", "weight", is_playing(t) ? 700 : 400, NULL);
	if (g_object_get_data(G_OBJECT(col), "grey"))
		g_object_set(r, "attributes", grey, NULL);
}

static int cmp_album_order(const Track *a, const Track *b)
{
	int c = strcmp(a->k_artist, b->k_artist);
	if (!c)
		c = strcmp(a->k_album, b->k_album);
	if (!c)
		c = a->disc - b->disc;
	if (!c)
		c = a->number - b->number;
	if (!c)
		c = strcmp(a->k_title, b->k_title);
	return c;
}

static int sort_fn(GtkTreeModel *m, GtkTreeIter *ia, GtkTreeIter *ib, gpointer data)
{
	Track *a = row_track(m, ia), *b = row_track(m, ib);
	if (!a || !b)
		return 0;
	int c = 0;
	switch (GPOINTER_TO_INT(data)) {
	case C_ORDER: {
		int pa, pb;
		gtk_tree_model_get(m, ia, M_ORDER, &pa, -1);
		gtk_tree_model_get(m, ib, M_ORDER, &pb, -1);
		return pa - pb;
	}
	case C_NUM: c = a->disc - b->disc; if (!c) c = a->number - b->number; break;
	case C_NAME: c = strcmp(a->k_title, b->k_title); break;
	case C_TIME: c = a->length - b->length; break;
	case C_ARTIST: return cmp_album_order(a, b);
	case C_ALBUM:
		c = strcmp(a->k_album, b->k_album);
		if (!c)
			c = a->disc - b->disc;
		if (!c)
			c = a->number - b->number;
		break;
	case C_GENRE: c = strcmp(a->k_genre, b->k_genre); break;
	case C_PLAYS: c = a->plays - b->plays; break;
	}
	return c ? c : cmp_album_order(a, b);
}

static void on_activated(GtkTreeView *v, GtkTreePath *path, GtkTreeViewColumn *col, gpointer u)
{
	(void)col; (void)u;
	g_autoptr(GPtrArray) all = songs_view_tracks(GTK_WIDGET(v));
	int i = gtk_tree_path_get_indices(path)[0];
	player_play_list(all, i);
}

static GtkTreeViewColumn *column(GtkWidget *view, const char *title, int which, int width, gboolean expand, float xalign)
{
	GtkCellRenderer *r;
	if (which == C_NOW) {
		r = gtk_cell_renderer_pixbuf_new();
	} else {
		r = gtk_cell_renderer_text_new();
		g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_END, "xalign", xalign, NULL);
		gtk_cell_renderer_set_padding(r, 4, 1);
	}
	GtkTreeViewColumn *c = gtk_tree_view_column_new();
	gtk_tree_view_column_set_title(c, title);
	gtk_tree_view_column_pack_start(c, r, TRUE);
	gtk_tree_view_column_set_cell_data_func(c, r, cell, GINT_TO_POINTER(which), NULL);
	gtk_tree_view_column_set_sizing(c, GTK_TREE_VIEW_COLUMN_FIXED);
	gtk_tree_view_column_set_fixed_width(c, width);
	gtk_tree_view_column_set_resizable(c, which != C_NOW);
	gtk_tree_view_column_set_expand(c, expand);
	gtk_tree_view_column_set_alignment(c, xalign);
	if (which != C_NOW) {
		gtk_tree_view_column_set_sort_column_id(c, which);
		gtk_tree_view_column_set_clickable(c, TRUE);
	}
	gtk_tree_view_append_column(GTK_TREE_VIEW(view), c);
	return c;
}

static GdkPixbuf *make_speaker(const GdkRGBA *c)
{
	cairo_surface_t *s = ui_icon("speaker", 14, c->red, c->green, c->blue);
	GdkPixbuf *p = gdk_pixbuf_get_from_surface(s, 0, 0, cairo_image_surface_get_width(s), cairo_image_surface_get_height(s));
	cairo_surface_destroy(s);
	return p;
}

/* ---- Dragging songs: onto a playlist in the sidebar, to another place in the playlist shown,
 * or out to a folder (their files) ---- */

GPtrArray *songs_dragged;                 /* Track*, a ref each, while a drag goes on */
static GtkWidget *drag_from;

GArray *songs_view_selected_places(GtkWidget *v)
{
	GArray *a = g_array_new(FALSE, FALSE, sizeof(int));
	GtkTreeModel *m;
	GList *rows = gtk_tree_selection_get_selected_rows(gtk_tree_view_get_selection(GTK_TREE_VIEW(v)), &m);
	for (GList *l = rows; l; l = l->next) {
		GtkTreeIter it;
		int at;
		if (gtk_tree_model_get_iter(m, &it, l->data)) {
			gtk_tree_model_get(m, &it, M_ORDER, &at, -1);
			g_array_append_val(a, at);
		}
	}
	g_list_free_full(rows, (GDestroyNotify)gtk_tree_path_free);
	return a;
}

static void on_drag_begin(GtkWidget *v, GdkDragContext *c, gpointer u)
{
	(void)u;
	g_clear_pointer(&songs_dragged, g_ptr_array_unref);
	songs_dragged = g_ptr_array_new_with_free_func((GDestroyNotify)track_unref);
	GtkTreeModel *m;
	GList *rows = gtk_tree_selection_get_selected_rows(gtk_tree_view_get_selection(GTK_TREE_VIEW(v)), &m);
	for (GList *l = rows; l; l = l->next) {
		GtkTreeIter it;
		if (gtk_tree_model_get_iter(m, &it, l->data))
			g_ptr_array_add(songs_dragged, track_ref(row_track(m, &it)));
	}
	g_list_free_full(rows, (GDestroyNotify)gtk_tree_path_free);
	drag_from = v;
	gtk_drag_set_icon_name(c, "audio-x-generic", 8, 8);
}

static void on_drag_end(GtkWidget *v, GdkDragContext *c, gpointer u)
{
	(void)v; (void)c; (void)u;
	g_clear_pointer(&songs_dragged, g_ptr_array_unref);
	drag_from = NULL;
}

static void on_drag_get(GtkWidget *v, GdkDragContext *c, GtkSelectionData *d, guint info, guint time, gpointer u)
{
	(void)v; (void)c; (void)time; (void)u;
	if (info == 0) {
		gtk_selection_data_set(d, gtk_selection_data_get_target(d), 8, (const guchar *)"songs", 5);
		return;
	}
	GPtrArray *uris = g_ptr_array_new_with_free_func(g_free);
	for (guint i = 0; songs_dragged && i < songs_dragged->len; i++) {
		Track *t = songs_dragged->pdata[i];
		char *uri = t->path[0] == '/' ? g_filename_to_uri(t->path, NULL, NULL) : NULL;
		if (uri)
			g_ptr_array_add(uris, uri);
	}
	g_ptr_array_add(uris, NULL);
	gtk_selection_data_set_uris(d, (char **)uris->pdata);
	g_ptr_array_unref(uris);
}

/* A press on one of several rows chosen would choose it alone before the drag began: so the choice waits for
 * the button to come up. */
static gboolean no_choosing(GtkTreeSelection *s, GtkTreeModel *m, GtkTreePath *p, gboolean on, gpointer u)
{
	(void)s; (void)m; (void)p; (void)on; (void)u;
	return FALSE;
}

static gboolean on_drag_press(GtkWidget *v, GdkEventButton *e, gpointer u)
{
	(void)u;
	GtkTreePath *p = NULL;
	GtkTreeSelection *s = gtk_tree_view_get_selection(GTK_TREE_VIEW(v));
	if (e->type == GDK_BUTTON_PRESS && e->button == 1 && !(e->state & gtk_accelerator_get_default_mod_mask()) &&
	    gtk_tree_selection_count_selected_rows(s) > 1 && e->window == gtk_tree_view_get_bin_window(GTK_TREE_VIEW(v)) &&
	    gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(v), e->x, e->y, &p, NULL, NULL, NULL)) {
		if (gtk_tree_selection_path_is_selected(s, p)) {
			gtk_tree_selection_set_select_function(s, no_choosing, NULL, NULL);
			g_object_set_data(G_OBJECT(v), "choose-later", GINT_TO_POINTER(1));
		}
		gtk_tree_path_free(p);
	}
	return FALSE;
}

static void choose_again(GtkWidget *v)
{
	gtk_tree_selection_set_select_function(gtk_tree_view_get_selection(GTK_TREE_VIEW(v)), NULL, NULL, NULL);
	g_object_set_data(G_OBJECT(v), "choose-later", NULL);
}

static gboolean on_drag_release(GtkWidget *v, GdkEventButton *e, gpointer u)
{
	(void)u;
	if (!g_object_get_data(G_OBJECT(v), "choose-later"))
		return FALSE;
	choose_again(v);
	GtkTreePath *p = NULL;
	if (!drag_from && gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(v), e->x, e->y, &p, NULL, NULL, NULL)) {
		GtkTreeSelection *s = gtk_tree_view_get_selection(GTK_TREE_VIEW(v));
		gtk_tree_selection_unselect_all(s);
		gtk_tree_selection_select_path(s, p);
		gtk_tree_path_free(p);
	}
	return FALSE;
}

static void on_drag_begun(GtkWidget *v, GdkDragContext *c, gpointer u)
{
	(void)c; (void)u;
	choose_again(v);
}

static gboolean in_order(GtkWidget *v)
{
	int id;
	GtkSortType o;
	GtkTreeSortable *s = GTK_TREE_SORTABLE(gtk_tree_view_get_model(GTK_TREE_VIEW(v)));
	return gtk_tree_sortable_get_sort_column_id(s, &id, &o) && id == C_ORDER && o == GTK_SORT_ASCENDING;
}

/* The row the songs would go before, and the line that shows it; -1: at the end. */
static int drop_row(GtkWidget *v, int x, int y, gboolean show)
{
	GtkTreePath *p = NULL;
	GtkTreeViewDropPosition at;
	GtkTreeView *tv = GTK_TREE_VIEW(v);
	if (!gtk_tree_view_get_dest_row_at_pos(tv, x, y, &p, &at)) {
		if (show)
			gtk_tree_view_set_drag_dest_row(tv, NULL, GTK_TREE_VIEW_DROP_BEFORE);
		return -1;
	}
	gboolean after = at == GTK_TREE_VIEW_DROP_AFTER || at == GTK_TREE_VIEW_DROP_INTO_OR_AFTER;
	if (show)
		gtk_tree_view_set_drag_dest_row(tv, p, after ? GTK_TREE_VIEW_DROP_AFTER : GTK_TREE_VIEW_DROP_BEFORE);
	int row = gtk_tree_path_get_indices(p)[0] + after;
	gtk_tree_path_free(p);
	return row;
}

static gboolean on_drag_motion(GtkWidget *v, GdkDragContext *c, int x, int y, guint time, gpointer u)
{
	(void)u;
	gboolean ok = drag_from == v && in_order(v) && g_object_get_data(G_OBJECT(v), "can-move");
	if (ok)
		drop_row(v, x, y, TRUE);
	gdk_drag_status(c, ok ? GDK_ACTION_MOVE : 0, time);
	return TRUE;
}

static void on_drag_leave(GtkWidget *v, GdkDragContext *c, guint time, gpointer u)
{
	(void)c; (void)time; (void)u;
	gtk_tree_view_set_drag_dest_row(GTK_TREE_VIEW(v), NULL, GTK_TREE_VIEW_DROP_BEFORE);
}

static gboolean on_drag_drop(GtkWidget *v, GdkDragContext *c, int x, int y, guint time, gpointer u)
{
	(void)u;
	gboolean ok = drag_from == v && in_order(v) && g_object_get_data(G_OBJECT(v), "can-move");
	if (ok) {
		int row = drop_row(v, x, y, FALSE), before = -1;
		GtkTreeModel *m = gtk_tree_view_get_model(GTK_TREE_VIEW(v));
		GtkTreeIter it;
		if (row >= 0 && gtk_tree_model_iter_nth_child(m, &it, NULL, row))
			gtk_tree_model_get(m, &it, M_ORDER, &before, -1);
		g_autoptr(GArray) places = songs_view_selected_places(v);
		ui_playlist_move(places, before);
	}
	gtk_drag_finish(c, ok, FALSE, time);
	return TRUE;
}

static void allow_dragging(GtkWidget *v, gboolean to_here)
{
	static const GtkTargetEntry out[] = {{(char *)SONGS_TARGET, GTK_TARGET_SAME_APP, 0}, {(char *)"text/uri-list", GTK_TARGET_OTHER_APP, 1}};
	gtk_drag_source_set(v, GDK_BUTTON1_MASK, out, 2, GDK_ACTION_COPY | GDK_ACTION_MOVE);
	g_signal_connect(v, "button-press-event", G_CALLBACK(on_drag_press), NULL);
	g_signal_connect(v, "button-release-event", G_CALLBACK(on_drag_release), NULL);
	g_signal_connect(v, "drag-begin", G_CALLBACK(on_drag_begin), NULL);
	g_signal_connect(v, "drag-begin", G_CALLBACK(on_drag_begun), NULL);
	g_signal_connect(v, "drag-end", G_CALLBACK(on_drag_end), NULL);
	g_signal_connect(v, "drag-data-get", G_CALLBACK(on_drag_get), NULL);
	if (!to_here)
		return;
	gtk_drag_dest_set(v, 0, out, 1, GDK_ACTION_MOVE);
	g_signal_connect(v, "drag-motion", G_CALLBACK(on_drag_motion), NULL);
	g_signal_connect(v, "drag-leave", G_CALLBACK(on_drag_leave), NULL);
	g_signal_connect(v, "drag-drop", G_CALLBACK(on_drag_drop), NULL);
}

void songs_view_can_drag(GtkWidget *v)
{
	allow_dragging(v, FALSE);
}

void songs_view_can_move(GtkWidget *v, gboolean on)
{
	g_object_set_data(G_OBJECT(v), "can-move", GINT_TO_POINTER(on));
}

/* A playlist's songs: in the playlist's own order until a heading is clicked; the first heading goes back to it. */
GtkWidget *songs_view_new_playlist(void)
{
	GtkWidget *v = songs_view_new(TRUE);
	GtkTreeViewColumn *n = column(v, "", C_ORDER, 40, FALSE, 1);
	gtk_tree_view_move_column_after(GTK_TREE_VIEW(v), n, gtk_tree_view_get_column(GTK_TREE_VIEW(v), 0));
	gtk_tree_sortable_set_sort_column_id(GTK_TREE_SORTABLE(gtk_tree_view_get_model(GTK_TREE_VIEW(v))), C_ORDER, GTK_SORT_ASCENDING);
	gtk_tree_view_column_set_fixed_width(gtk_tree_view_get_column(GTK_TREE_VIEW(v), 2), 150);   /* (Name gives it room) */
	allow_dragging(v, TRUE);
	return v;
}

GtkWidget *songs_view_new(gboolean full)
{
	if (!grey) {
		grey = pango_attr_list_new();
		pango_attr_list_insert(grey, pango_attr_foreground_alpha_new(0.55 * 65535));
	}
	GtkListStore *store = gtk_list_store_new(2, G_TYPE_POINTER, G_TYPE_INT);
	for (int i = C_NUM; i <= C_ORDER; i++)
		gtk_tree_sortable_set_sort_func(GTK_TREE_SORTABLE(store), i, sort_fn, GINT_TO_POINTER(i), NULL);
	GtkWidget *v = gtk_tree_view_new_with_model(GTK_TREE_MODEL(store));
	g_object_unref(store);
	gtk_style_context_add_class(gtk_widget_get_style_context(v), "songs");
	g_signal_connect(v, "realize", G_CALLBACK(on_songs_style), NULL);
	g_signal_connect(v, "style-updated", G_CALLBACK(on_songs_style), NULL);
	column(v, "", C_NOW, 24, FALSE, 0);
	if (full) {
		column(v, "Name", C_NAME, 200, TRUE, 0);
		column(v, "Time", C_TIME, 52, FALSE, 1);
		column(v, "Artist", C_ARTIST, 150, FALSE, 0);
		column(v, "Album", C_ALBUM, 150, FALSE, 0);
		column(v, "Genre", C_GENRE, 88, FALSE, 0);
		column(v, "Plays", C_PLAYS, 62, FALSE, 1);
		gtk_tree_sortable_set_sort_column_id(GTK_TREE_SORTABLE(store), C_ARTIST, GTK_SORT_ASCENDING);
	} else {
		column(v, "#", C_NUM, 34, FALSE, 1);
		column(v, "Name", C_NAME, 240, TRUE, 0);
		column(v, "Time", C_TIME, 52, FALSE, 1);
		column(v, "Artist", C_ARTIST, 170, FALSE, 0);
		column(v, "Plays", C_PLAYS, 62, FALSE, 1);
		gtk_tree_sortable_set_sort_column_id(GTK_TREE_SORTABLE(store), C_NUM, GTK_SORT_ASCENDING);
	}
	gtk_tree_view_set_fixed_height_mode(GTK_TREE_VIEW(v), TRUE);
	gtk_tree_view_set_enable_search(GTK_TREE_VIEW(v), FALSE);
	gtk_tree_selection_set_mode(gtk_tree_view_get_selection(GTK_TREE_VIEW(v)), GTK_SELECTION_MULTIPLE);
	g_signal_connect(v, "row-activated", G_CALLBACK(on_activated), NULL);
	return v;
}

/* What the list shows ("Songs", a playlist, a search): set again for the same, it stays where it was. */
void songs_view_page(GtkWidget *v, const char *page)
{
	g_object_set_data_full(G_OBJECT(v), "page", g_strdup(page), g_free);
}

void songs_view_set(GtkWidget *v, GPtrArray *tracks)
{
	songs_view_set_places(v, tracks, NULL);
}

/* (places: each song's place in the playlist, when the ones shown aren't all of it) */
void songs_view_set_places(GtkWidget *v, GPtrArray *tracks, GArray *places)
{
	GtkTreeView *tv = GTK_TREE_VIEW(v);
	GtkListStore *store = GTK_LIST_STORE(gtk_tree_view_get_model(tv));
	int id;
	GtkSortType order;
	gtk_tree_sortable_get_sort_column_id(GTK_TREE_SORTABLE(store), &id, &order);
	/* The same list read again (a song's details changed, one was added): what was chosen stays chosen, and
	 * the list where it was. The view keeps the songs it shows: the library may have let go of them. */
	GPtrArray *old = g_object_get_data(G_OBJECT(v), "tracks");
	g_autoptr(GHashTable) chosen = g_hash_table_new(g_str_hash, g_str_equal);
	const char *page = g_object_get_data(G_OBJECT(v), "page"), *before = g_object_get_data(G_OBJECT(v), "page-before");
	gboolean same = old && page && !g_strcmp0(page, before);
	g_object_set_data_full(G_OBJECT(v), "page-before", g_strdup(page), g_free);
	GList *rows = same ? gtk_tree_selection_get_selected_rows(gtk_tree_view_get_selection(tv), NULL) : NULL;
	/* The row to hold still: a chosen one in sight (it may sort elsewhere now: the list follows it), or the top one */
	g_autofree char *hold = NULL;
	double hold_at = 0;
	GtkTreePath *first = NULL, *last = NULL;
	gboolean seen = same && gtk_widget_get_realized(v) && gtk_tree_view_get_visible_range(tv, &first, &last);
	for (GList *l = rows; l; l = l->next) {
		GtkTreeIter it;
		if (!gtk_tree_model_get_iter(GTK_TREE_MODEL(store), &it, l->data))
			continue;
		Track *t = row_track(GTK_TREE_MODEL(store), &it);
		g_hash_table_add(chosen, t->path);
		if (seen && !hold && gtk_tree_path_compare(l->data, first) >= 0 && gtk_tree_path_compare(l->data, last) <= 0) {
			GdkRectangle row, all;
			gtk_tree_view_get_cell_area(tv, l->data, NULL, &row);
			gtk_tree_view_get_visible_rect(tv, &all);
			hold = g_strdup(t->path);
			hold_at = all.height > row.height ? CLAMP((double)row.y / (all.height - row.height), 0, 1) : 0;
		}
	}
	GtkTreeIter top;
	if (seen && !hold && gtk_tree_path_get_indices(first)[0] > 0 && gtk_tree_model_get_iter(GTK_TREE_MODEL(store), &top, first))
		hold = g_strdup(row_track(GTK_TREE_MODEL(store), &top)->path);
	gtk_tree_path_free(first);
	gtk_tree_path_free(last);
	g_list_free_full(rows, (GDestroyNotify)gtk_tree_path_free);
	GPtrArray *keep = g_ptr_array_new_with_free_func((GDestroyNotify)track_unref);
	for (guint i = 0; tracks && i < tracks->len; i++)
		g_ptr_array_add(keep, track_ref(tracks->pdata[i]));
	if (old)
		g_ptr_array_ref(old);
	g_object_set_data_full(G_OBJECT(v), "tracks", keep, (GDestroyNotify)g_ptr_array_unref);
	g_object_ref(store);
	gtk_tree_view_set_model(tv, NULL);
	gtk_tree_sortable_set_sort_column_id(GTK_TREE_SORTABLE(store), GTK_TREE_SORTABLE_UNSORTED_SORT_COLUMN_ID, order);
	gtk_list_store_clear(store);
	for (guint i = 0; tracks && i < tracks->len; i++)
		gtk_list_store_insert_with_values(store, NULL, -1, M_TRACK, tracks->pdata[i],
						  M_ORDER, places ? g_array_index(places, int, i) : (int)i, -1);
	if (id >= 0)
		gtk_tree_sortable_set_sort_column_id(GTK_TREE_SORTABLE(store), id, order);
	gtk_tree_view_set_model(tv, GTK_TREE_MODEL(store));
	if (hold || g_hash_table_size(chosen)) {
		GtkTreeIter it;
		GtkTreeModel *m = GTK_TREE_MODEL(store);
		for (gboolean ok = gtk_tree_model_get_iter_first(m, &it); ok; ok = gtk_tree_model_iter_next(m, &it)) {
			const char *path = row_track(m, &it)->path;
			if (g_hash_table_contains(chosen, path))
				gtk_tree_selection_select_iter(gtk_tree_view_get_selection(tv), &it);
			if (hold && !strcmp(path, hold)) {
				GtkTreePath *p = gtk_tree_model_get_path(m, &it);
				gtk_tree_view_scroll_to_cell(tv, p, NULL, TRUE, hold_at, 0);
				gtk_tree_path_free(p);
				g_clear_pointer(&hold, g_free);
			}
		}
	}
	if (old)
		g_ptr_array_unref(old);
	g_object_unref(store);
}

GPtrArray *songs_view_tracks(GtkWidget *v)
{
	GtkTreeModel *m = gtk_tree_view_get_model(GTK_TREE_VIEW(v));
	GPtrArray *a = g_ptr_array_new();
	GtkTreeIter it;
	for (gboolean ok = m && gtk_tree_model_get_iter_first(m, &it); ok; ok = gtk_tree_model_iter_next(m, &it))
		g_ptr_array_add(a, row_track(m, &it));
	return a;
}

void songs_view_select_track(GtkWidget *v, Track *t)
{
	GtkTreeModel *m = gtk_tree_view_get_model(GTK_TREE_VIEW(v));
	GtkTreeIter it;
	for (gboolean ok = m && gtk_tree_model_get_iter_first(m, &it); ok; ok = gtk_tree_model_iter_next(m, &it)) {
		Track *r = row_track(m, &it);
		if (r == t || (r && t && !strcmp(r->path, t->path))) {
			GtkTreePath *p = gtk_tree_model_get_path(m, &it);
			gtk_tree_selection_unselect_all(gtk_tree_view_get_selection(GTK_TREE_VIEW(v)));
			gtk_tree_selection_select_path(gtk_tree_view_get_selection(GTK_TREE_VIEW(v)), p);
			gtk_tree_view_scroll_to_cell(GTK_TREE_VIEW(v), p, NULL, TRUE, 0.4, 0);
			gtk_tree_path_free(p);
			return;
		}
	}
}

/* An album's songs: the speaker, number, name, artist (hidden unless the album's songs have
 * several), time; no headings, in album order. */
GtkWidget *songs_view_new_album(void)
{
	GtkWidget *v = songs_view_new(FALSE);
	GList *cols = gtk_tree_view_get_columns(GTK_TREE_VIEW(v));
	for (GList *c = cols; c; c = c->next)
		gtk_tree_view_remove_column(GTK_TREE_VIEW(v), c->data);
	g_list_free(cols);
	column(v, "", C_NOW, 22, FALSE, 0);
	GtkTreeViewColumn *n = column(v, "", C_NUM, 30, FALSE, 1);
	g_object_set_data(G_OBJECT(n), "grey", GINT_TO_POINTER(1));
	column(v, "", C_NAME, 110, TRUE, 0);
	GtkTreeViewColumn *a = column(v, "", C_ARTIST, 150, FALSE, 0);
	gtk_tree_view_column_set_visible(a, FALSE);
	g_object_set_data(G_OBJECT(v), "artist-column", a);
	GtkTreeViewColumn *t = column(v, "", C_TIME, 64, FALSE, 1);
	g_object_set_data(G_OBJECT(t), "grey", GINT_TO_POINTER(1));
	cols = gtk_tree_view_get_columns(GTK_TREE_VIEW(v));
	for (GList *l = cols; l; l = l->next) {
		gtk_tree_view_column_set_clickable(l->data, FALSE);
		gtk_tree_view_column_set_resizable(l->data, FALSE);
	}
	g_list_free(cols);
	gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(v), FALSE);
	gtk_style_context_add_class(gtk_widget_get_style_context(v), "album-songs");
	return v;
}

void songs_view_show_artist(GtkWidget *v, gboolean on)
{
	GtkTreeViewColumn *a = g_object_get_data(G_OBJECT(v), "artist-column");
	if (a)
		gtk_tree_view_column_set_visible(a, on);
}
