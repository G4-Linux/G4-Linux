/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * The episodes, and what's written about the one chosen. The list is a tree view of rows all of one height, each
 * drawn from the episode only when it's in sight, so a show with two thousand is as quick as one with ten. A dot
 * marks an episode not yet played, half a dot one begun; those played are faint.
 *
 * The notes are plain words with marks (notes.c), in a text view: nothing in them can run, and nothing is
 * fetched for them. If they have pictures, a line says so, and from where, and asks. A time in them ("12:34")
 * plays the episode from there; so do its chapters, listed first.
 */
#include "podcasts.h"
#include "g4transport.h"
#include "g4tr.h"

#define ROW 50
#define MAX_PICTURE (4 * 1024 * 1024)

static ListKind kind = LIST_LATEST;
static gint64 show_id;
static char *searching;
static GPtrArray *rows;                  /* Episode* */
static GtkListStore *model;              /* the row's number in rows */
static GtkWidget *tree, *head, *left, *nothing, *nothing_title, *nothing_sub;
static GtkTreeViewColumn *art_col;
static gboolean loading;

/* the notes' side */
static GtkWidget *side, *title, *sub, *play, *get, *queue, *text, *ask, *ask_label, *side_stack;
static GtkTextBuffer *buf;
static GArray *links;                    /* Mark, by characters: LINK and TIME */
static GPtrArray *pictures;              /* Picture* */
static gint64 noted;                     /* whose notes these are */
static gboolean noted_chapters;          /* ...and they began with its chapters */
static int notes_serial;
static guint refill_id;

typedef struct {
	char *url;
	GtkTextMark *at, *end;
} Picture;

typedef struct {
	int serial;
	guint i;
} PictureJob;

static void picture_free(Picture *p)
{
	g_free(p->url);
	g_object_unref(p->at);
	g_object_unref(p->end);
	g_free(p);
}

/* ---- Words ---- */

char *when_text(gint64 t)
{
	if (!t)
		return g_strdup("");
	g_autoptr(GDateTime) d = g_date_time_new_from_unix_local(t), n = g_date_time_new_now_local();
	if (!d)
		return g_strdup("");
	g_autoptr(GDateTime) day = g_date_time_new_local(g_date_time_get_year(d), g_date_time_get_month(d), g_date_time_get_day_of_month(d), 12, 0, 0);
	g_autoptr(GDateTime) now = g_date_time_new_local(g_date_time_get_year(n), g_date_time_get_month(n), g_date_time_get_day_of_month(n), 12, 0, 0);
	int days = (int)((g_date_time_difference(now, day) + G_TIME_SPAN_HOUR * 6) / G_TIME_SPAN_DAY);
	if (days == 0)
		return g_strdup(_("Today"));
	if (days == 1)
		return g_strdup(_("Yesterday"));
	if (days > 1 && days < 7)
		return g_date_time_format(d, "%A");
	return g4_date(d, g_date_time_get_year(d) == g_date_time_get_year(n) ? G4_DAY : G4_DAY_SHORT);
}

char *length_text(double secs)
{
	int m = (int)(secs / 60 + 0.5);
	/* TR: how long an episode is, in seconds, minutes and hours; as short as can be */
	if (secs < 60)
		return g_strdup_printf(_("%d s"), (int)secs);
	if (m < 60)
		return g_strdup_printf(_("%d min"), m);
	return m % 60 ? g_strdup_printf(_("%d h %d min"), m / 60, m % 60) : g_strdup_printf(_("%d h"), m / 60);
}

char *size_text(gint64 bytes)
{
	double mb = bytes / 1e6;
	g_autofree char *n = mb >= 1000 ? g4_num(mb / 1000, 1) : g4_num(mb, mb < 10);
	return g_strdup_printf(mb >= 1000 ? _("%s GB") : _("%s MB"), n);
}

static void put_part(GString *s, const char *part)
{
	g_string_append_printf(s, "%s%s", s->len ? "  ·  " : "", part);
}

static char *row_line(Episode *e)
{
	GString *s = g_string_new(NULL);
	g_autofree char *when = when_text(e->published);
	g_string_append(s, when);
	if (kind != LIST_SHOW)
		put_part(s, e->show_title);
	if (e->state == EP_PARTLY && e->duration > e->pos) {
		g_autofree char *l = length_text(e->duration - e->pos);
		/* TR: %s is a length, "12 min": how much of an episode is still to be heard */
		g_autofree char *left_ = g_strdup_printf(_("%s left"), l);
		put_part(s, left_);
	} else if (e->duration) {
		g_autofree char *l = length_text(e->duration);
		put_part(s, l);
	}
	double p = net_download_progress(e->id);
	if (p > 0) {
		g_autofree char *d = g_strdup_printf(_("Downloading, %d%%"), (int)(p * 100));
		put_part(s, d);
	} else if (p == 0) {
		put_part(s, _("Waiting to download"));
	}
	return g_string_free(s, FALSE);
}

/* ---- The marks at a row's ends ---- */

enum { M_NONE, M_NEW, M_PARTLY, M_NOW, M_HERE, M_COUNT };
static cairo_surface_t *marks[2][M_COUNT];       /* [1]: on the row that's chosen, in its words' colour */
static GdkRGBA chosen_ink;

void list_theme_changed(void)
{
	for (int i = 0; i < 2 * M_COUNT; i++)
		g_clear_pointer(&marks[i / M_COUNT][i % M_COUNT], cairo_surface_destroy);
	if (tree)
		gtk_widget_queue_draw(tree);
}

static cairo_surface_t *mark_of(int m, GtkTreeIter *it)
{
	GdkRGBA accent, grey, ink;
	int on = gtk_tree_selection_iter_is_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(tree)), it);
	if (on) {
		/* (which differs while another window has the keys) */
		GtkStyleContext *sc = gtk_widget_get_style_context(tree);
		gtk_style_context_save(sc);
		gtk_style_context_set_state(sc, gtk_widget_get_state_flags(tree) | GTK_STATE_FLAG_SELECTED);
		gtk_style_context_get_color(sc, gtk_style_context_get_state(sc), &ink);
		gtk_style_context_restore(sc);
		if (!gdk_rgba_equal(&ink, &chosen_ink))
			for (int i = 0; i < M_COUNT; i++)
				g_clear_pointer(&marks[1][i], cairo_surface_destroy);
		chosen_ink = ink;
	}
	if (marks[on][m])
		return marks[on][m];
	g4_colour(tree, "g4_accent", &accent, 0x007aff);
	g4_colour(tree, "g4_text_tertiary", &grey, 0xa5a5aa);
	if (on)
		accent = grey = ink;
	cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 14, 14);
	cairo_t *cr = cairo_create(s);
	g4_ink(cr, &accent, 1);
	if (m == M_NEW) {
		cairo_arc(cr, 7, 7, 4, 0, 2 * G_PI);
		cairo_fill(cr);
	} else if (m == M_PARTLY) {
		cairo_arc(cr, 7, 7, 4, G_PI / 2, 3 * G_PI / 2);
		cairo_fill(cr);
		cairo_set_line_width(cr, 1);
		cairo_arc(cr, 7, 7, 3.5, 0, 2 * G_PI);
		cairo_stroke(cr);
	} else if (m == M_NOW) {
		g4_glyph_draw(cr, "play", 7, 7, 11);
	} else if (m == M_HERE) {
		g4_ink(cr, &grey, 1);
		cairo_set_line_width(cr, 1.5);
		cairo_move_to(cr, 7, 2);
		cairo_line_to(cr, 7, 8.5);
		cairo_move_to(cr, 2.5, 12);
		cairo_line_to(cr, 11.5, 12);
		cairo_stroke(cr);
		cairo_move_to(cr, 3.6, 6);
		cairo_line_to(cr, 10.4, 6);
		cairo_line_to(cr, 7, 10.2);
		cairo_close_path(cr);
		cairo_fill(cr);
	}
	cairo_destroy(cr);
	return marks[on][m] = s;
}

static Episode *at_iter(GtkTreeIter *it)
{
	int i;
	gtk_tree_model_get(GTK_TREE_MODEL(model), it, 0, &i, -1);
	return rows && i >= 0 && (guint)i < rows->len ? rows->pdata[i] : NULL;
}

static void state_cell(GtkTreeViewColumn *c, GtkCellRenderer *r, GtkTreeModel *m, GtkTreeIter *it, gpointer u)
{
	(void)c; (void)m; (void)u;
	Episode *e = at_iter(it);
	int k = !e ? M_NONE : playing && playing->id == e->id ? M_NOW : e->state == EP_NEW ? M_NEW : e->state == EP_PARTLY ? M_PARTLY : M_NONE;
	g_object_set(r, "surface", mark_of(k, it), NULL);
}

static void here_cell(GtkTreeViewColumn *c, GtkCellRenderer *r, GtkTreeModel *m, GtkTreeIter *it, gpointer u)
{
	(void)c; (void)m; (void)u;
	Episode *e = at_iter(it);
	g_object_set(r, "surface", mark_of(e && e->file ? M_HERE : M_NONE, it), NULL);
}

static void art_cell(GtkTreeViewColumn *c, GtkCellRenderer *r, GtkTreeModel *m, GtkTreeIter *it, gpointer u)
{
	(void)c; (void)m; (void)u;
	static cairo_surface_t *none;
	Episode *e = at_iter(it);
	g_autofree char *key = e ? art_key(e->show) : NULL;
	cairo_surface_t *s = key ? art_get(key, ART_PANEL) : NULL;
	if (!s) {
		if (!none)
			none = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, ART_PANEL, ART_PANEL);
		cairo_t *cr = cairo_create(none);
		art_placeholder(cr, tree, 0, 0, ART_PANEL);
		cairo_destroy(cr);
		s = none;
	}
	g_object_set(r, "surface", s, NULL);
}

static void words_cell(GtkTreeViewColumn *c, GtkCellRenderer *r, GtkTreeModel *m, GtkTreeIter *it, gpointer u)
{
	(void)c; (void)m; (void)u;
	Episode *e = at_iter(it);
	if (!e)
		return;
	g_autofree char *line = row_line(e);
	g_autofree char *mk = g_markup_printf_escaped("<span weight=\"%s\" alpha=\"%s\">%s</span>\n<span size=\"smaller\" alpha=\"62%%\">%s</span>",
						      e->state == EP_PLAYED ? "normal" : "medium",
						      e->state == EP_PLAYED ? "58%" : "100%", e->title, line);
	g_object_set(r, "markup", mk, NULL);
}

/* ---- The notes ---- */

static void put_notes(Episode *e);

static GtkTextTag *tag(const char *name)
{
	return gtk_text_tag_table_lookup(gtk_text_buffer_get_tag_table(buf), name);
}

static void colour_tags(void)
{
	GdkRGBA link, grey;
	g4_colour(text, "g4_link", &link, 0x0068da);
	g4_colour(text, "g4_text_secondary", &grey, 0x6e6e73);
	g_object_set(tag("link"), "foreground-rgba", &link, NULL);
	g_object_set(tag("time"), "foreground-rgba", &link, NULL);
	g_object_set(tag("quote"), "foreground-rgba", &grey, NULL);
	g_object_set(tag("picture"), "foreground-rgba", &grey, NULL);
}

static Mark *link_at(int x, int y)
{
	int bx, by;
	GtkTextIter it;
	gtk_text_view_window_to_buffer_coords(GTK_TEXT_VIEW(text), GTK_TEXT_WINDOW_WIDGET, x, y, &bx, &by);
	if (!gtk_text_view_get_iter_at_location(GTK_TEXT_VIEW(text), &it, bx, by))
		return NULL;
	int at = gtk_text_iter_get_offset(&it);
	for (guint i = 0; links && i < links->len; i++) {
		Mark *m = &g_array_index(links, Mark, i);
		if (at >= m->start && at < m->end)
			return m;
	}
	return NULL;
}

static gboolean on_text_release(GtkWidget *w, GdkEventButton *e, gpointer u)
{
	(void)w; (void)u;
	if (e->button != 1 || gtk_text_buffer_get_has_selection(buf))
		return FALSE;
	Mark *m = link_at((int)e->x, (int)e->y);
	if (!m)
		return FALSE;
	if (m->kind == MARK_TIME)
		player_play(noted, m->seconds);
	else if (m->href)
		gtk_show_uri_on_window(GTK_WINDOW(app_window), m->href, e->time, NULL);
	return FALSE;
}

static gboolean on_text_motion(GtkWidget *w, GdkEventMotion *e, gpointer u)
{
	(void)u;
	static int over = -1;
	int now = link_at((int)e->x, (int)e->y) != NULL;
	if (now != over) {
		over = now;
		g_autoptr(GdkCursor) c = gdk_cursor_new_from_name(gtk_widget_get_display(w), now ? "pointer" : "text");
		gdk_window_set_cursor(gtk_text_view_get_window(GTK_TEXT_VIEW(w), GTK_TEXT_WINDOW_TEXT), c);
	}
	return FALSE;
}

/* (where a link really leads, before it's followed) */
static gboolean on_text_tip(GtkWidget *w, int x, int y, gboolean kb, GtkTooltip *t, gpointer u)
{
	(void)w; (void)u;
	Mark *m = kb ? NULL : link_at(x, y);
	if (!m)
		return FALSE;
	if (m->kind == MARK_TIME) {
		gtk_tooltip_set_text(t, _("Play from here"));
	} else {
		g_autofree char *s = g_utf8_strlen(m->href, -1) > 90 ? g_utf8_substring(m->href, 0, 90) : g_strdup(m->href);
		gtk_tooltip_set_text(t, s);
	}
	return TRUE;
}

static void on_picture(GBytes *b, gpointer u)
{
	PictureJob *j = u;
	Picture *p = j->serial == notes_serial && pictures && j->i < pictures->len ? pictures->pdata[j->i] : NULL;
	g_free(j);
	if (!p || !b)
		return;
	gsize n;
	const guchar *d = g_bytes_get_data(b, &n);
	int w = gtk_widget_get_allocated_width(text) - 40;
	cairo_surface_t *s = art_decode(d, n, CLAMP(w, 120, 480), 600, FALSE);
	if (!s)
		return;
	g_autoptr(GdkPixbuf) px = gdk_pixbuf_get_from_surface(s, 0, 0, cairo_image_surface_get_width(s), cairo_image_surface_get_height(s));
	cairo_surface_destroy(s);
	GtkTextIter a, z;
	gtk_text_buffer_get_iter_at_mark(buf, &a, p->at);
	gtk_text_buffer_get_iter_at_mark(buf, &z, p->end);
	int was = gtk_text_iter_get_offset(&z) - gtk_text_iter_get_offset(&a), from = gtk_text_iter_get_offset(&a);
	gtk_text_buffer_delete(buf, &a, &z);
	if (px)
		gtk_text_buffer_insert_pixbuf(buf, &a, px);
	/* (the links after it have moved) */
	for (guint i = 0; i < links->len; i++) {
		Mark *m = &g_array_index(links, Mark, i);
		if (m->start > from)
			m->start -= was - 1;
		if (m->end > from)
			m->end -= was - 1;
	}
}

static void on_load_pictures(GtkButton *b, gpointer u)
{
	(void)b; (void)u;
	gtk_widget_hide(ask);
	for (guint i = 0; pictures && i < pictures->len; i++) {
		PictureJob *j = g_new(PictureJob, 1);
		j->serial = notes_serial;
		j->i = i;
		net_get(((Picture *)pictures->pdata[i])->url, MAX_PICTURE, on_picture, j);
	}
}

static void put_text(const char *s, const char *tag_name)
{
	GtkTextIter end;
	gtk_text_buffer_get_end_iter(buf, &end);
	gtk_text_buffer_insert_with_tags_by_name(buf, &end, s, -1, tag_name, NULL);
}

static void links_clear(void)
{
	for (guint i = 0; links && i < links->len; i++)
		g_free(g_array_index(links, Mark, i).href);
	if (links)
		g_array_set_size(links, 0);
	else
		links = g_array_new(FALSE, FALSE, sizeof(Mark));
	g_clear_pointer(&pictures, g_ptr_array_unref);
	pictures = g_ptr_array_new_with_free_func((GDestroyNotify)picture_free);
}

/* The host names the pictures are on: "example.com and 2 others" */
static char *hosts_of(void)
{
	g_autoptr(GHashTable) seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	g_autofree char *first = NULL;
	for (guint i = 0; i < pictures->len; i++) {
		g_autoptr(GUri) u = g_uri_parse(((Picture *)pictures->pdata[i])->url, G_URI_FLAGS_PARSE_RELAXED, NULL);
		const char *h = u ? g_uri_get_host(u) : NULL;
		if (h) {
			g_hash_table_add(seen, g_strdup(h));
			if (!first)
				first = g_strdup(h);
		}
	}
	guint n = g_hash_table_size(seen);
	return n < 2 ? g_strdup(first ? first : "") : g_strdup_printf(P_("%s and %u other", "%s and %u others", n - 1), first, n - 1);
}

static void put_notes(Episode *e)
{
	notes_serial++;
	links_clear();
	noted = e->id;
	gtk_text_buffer_set_text(buf, "", 0);
	g_autofree char *html = store_notes(db, e->id), *ch = NULL, *ch_url = NULL;
	store_chapters(db, e->id, &ch, &ch_url);
	g_autoptr(GPtrArray) cs = chapters_from_text(ch);
	noted_chapters = cs->len > 0;
	if (cs->len) {
		put_text(_("Chapters"), "heading");
		put_text("\n", "plain");
		for (guint i = 0; i < cs->len; i++) {
			Chapter *c = cs->pdata[i];
			g_autofree char *t = g4_clock_text(c->at, FALSE);
			Mark m = {MARK_TIME, gtk_text_buffer_get_char_count(buf), 0, NULL, (int)c->at};
			put_text(t, "time");
			m.end = gtk_text_buffer_get_char_count(buf);
			g_array_append_val(links, m);
			put_text("  ", "plain");
			put_text(c->title, "plain");
			put_text("\n", "plain");
		}
		put_text("\n", "plain");
	}
	Notes *n = notes_read(html, e->link);
	int base = gtk_text_buffer_get_char_count(buf);
	if (*n->text) {
		put_text(n->text, "plain");
	} else if (!cs->len) {
		put_text(_("This episode has no notes."), "quote");
	}
	/* Marks count bytes, the buffer characters */
	gsize len = strlen(n->text);
	g_autofree int *chars = g_new(int, len + 1);
	int c = -1;
	for (gsize i = 0; i <= len; i++) {
		if (((guchar)n->text[i] & 0xc0) != 0x80)
			c++;
		chars[i] = c;
	}
	static const char *const names[] = {[MARK_BOLD] = "bold", [MARK_ITALIC] = "italic", [MARK_HEADING] = "heading",
					    [MARK_QUOTE] = "quote", [MARK_CODE] = "code", [MARK_LINK] = "link", [MARK_TIME] = "time",
					    [MARK_PICTURE] = "picture"};
	for (guint i = 0; i < n->marks->len; i++) {
		Mark m = g_array_index(n->marks, Mark, i);
		m.start = base + chars[m.start];
		m.end = base + chars[m.end];
		if (m.end <= m.start)
			continue;
		GtkTextIter a, z;
		gtk_text_buffer_get_iter_at_offset(buf, &a, m.start);
		gtk_text_buffer_get_iter_at_offset(buf, &z, m.end);
		gtk_text_buffer_apply_tag_by_name(buf, names[m.kind], &a, &z);
		if (m.kind == MARK_PICTURE) {
			Picture *p = g_new0(Picture, 1);
			p->url = g_strdup(m.href);
			p->at = g_object_ref(gtk_text_buffer_create_mark(buf, NULL, &a, TRUE));
			p->end = g_object_ref(gtk_text_buffer_create_mark(buf, NULL, &z, FALSE));
			g_ptr_array_add(pictures, p);
		} else if (m.kind == MARK_LINK || m.kind == MARK_TIME) {
			m.href = g_strdup(m.href);
			g_array_append_val(links, m);
		}
	}
	notes_free(n);
	if (pictures->len) {
		g_autofree char *h = hosts_of();
		/* TR: %u how many, %s the server they're on */
		g_autofree char *t = g_strdup_printf(P_("These notes have %u picture, on %s.", "These notes have %u pictures, on %s.", pictures->len),
						     pictures->len, h);
		gtk_label_set_text(GTK_LABEL(ask_label), t);
	}
	gtk_widget_set_visible(ask, pictures->len > 0);
	GtkTextIter top;
	gtk_text_buffer_get_start_iter(buf, &top);
	gtk_text_buffer_place_cursor(buf, &top);
	gtk_adjustment_set_value(gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(text)), 0);
}

/* The buttons and words over the notes, for how the episode is now */
static void show_side(Episode *e)
{
	gtk_stack_set_visible_child_name(GTK_STACK(side_stack), e ? "notes" : "none");
	if (!e)
		return;
	gtk_label_set_text(GTK_LABEL(title), e->title);
	g_autofree char *when = when_text(e->published), *l = e->duration ? length_text(e->duration) : NULL;
	g_autofree char *mb = e->size > 65536 ? size_text(e->size) : NULL;
	g_autofree char *s = g_strdup_printf("%s\n%s%s%s%s%s", e->show_title, when, l ? "  ·  " : "", l ? l : "", mb ? "  ·  " : "", mb ? mb : "");
	gtk_label_set_text(GTK_LABEL(sub), s);
	gboolean now = playing && playing->id == e->id && player_on && !player_paused;
	gtk_button_set_label(GTK_BUTTON(play), now ? _("Pause") : e->state == EP_PARTLY || (playing && playing->id == e->id) ? _("Resume") : _("Play"));
	double p = net_download_progress(e->id);
	gtk_button_set_label(GTK_BUTTON(get), p >= 0 ? _("Stop Download") : e->file ? _("Remove Download") : _("Download"));
	gtk_button_set_label(GTK_BUTTON(queue), e->queued ? _("Unqueue") : _("Play Later"));
	gtk_widget_set_sensitive(queue, e->queued || !playing || playing->id != e->id);
}

static Episode *chosen(void)
{
	GtkTreeIter it;
	return tree && gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(tree)), NULL, &it) ? at_iter(&it) : NULL;
}

static void on_chosen(GtkTreeSelection *s, gpointer u)
{
	(void)s; (void)u;
	if (loading)
		return;
	Episode *e = chosen();
	show_side(e);
	if (e && e->id != noted)
		put_notes(e);
}

/* ---- What's done with one ---- */

void do_play(gint64 id)
{
	if (playing && playing->id == id && player_on)
		player_toggle();
	else
		player_play(id, -1);
}

void do_download(gint64 id)
{
	Episode *e = store_episode(db, id);
	if (e && net_download_progress(id) >= 0)
		net_download_cancel(id);
	else if (e && !e->file)
		net_download(id, TRUE);
	episode_free_(e);
	list_changed(id);
}

void do_remove_download(gint64 id)
{
	if (playing && playing->id == id && player_on)
		player_stop();
	store_undownload(db, id);
	player_library_changed();
	if (kind == LIST_DOWNLOADED)
		list_reload();
	else
		list_changed(id);
	window_shows_changed();
}

void do_queue(gint64 id, gboolean first)
{
	if (playing && playing->id == id)
		return;                          /* (after itself: no) */
	store_queue_add(db, id, first);
	if (kind == LIST_QUEUE)
		list_reload();
	else
		list_changed(id);
	window_shows_changed();
}

void do_unqueue(gint64 id)
{
	store_queue_remove(db, id);
	if (kind == LIST_QUEUE)
		list_reload();
	else
		list_changed(id);
	window_shows_changed();
}

void do_played(gint64 id)
{
	Episode *e = store_episode(db, id);
	if (e) {
		gboolean on = e->state != EP_PLAYED;
		if (on && playing && playing->id == id)
			player_stop();
		store_set_played(db, id, on);
	}
	episode_free_(e);
	list_changed(id);
	window_shows_changed();
}

static void on_play_clicked(GtkButton *b, gpointer u) { (void)b; (void)u; Episode *e = chosen(); if (e) do_play(e->id); }
static void on_get_clicked(GtkButton *b, gpointer u)
{
	(void)b; (void)u;
	Episode *e = chosen();
	if (e && e->file)
		do_remove_download(e->id);
	else if (e)
		do_download(e->id);
}
static void on_queue_clicked(GtkButton *b, gpointer u)
{
	(void)b; (void)u;
	Episode *e = chosen();
	if (e && e->queued)
		do_unqueue(e->id);
	else if (e)
		do_queue(e->id, FALSE);
}

/* ---- The menu ---- */

static gint64 menu_id;
#define ITEM(name, ...) static void m_##name(GtkMenuItem *i, gpointer u) { (void)i; (void)u; __VA_ARGS__; }
ITEM(play, do_play(menu_id))
ITEM(start, player_play(menu_id, 0))
ITEM(next, do_queue(menu_id, TRUE))
ITEM(later, do_queue(menu_id, FALSE))
ITEM(unqueue, do_unqueue(menu_id))
ITEM(download, do_download(menu_id))
ITEM(remove, do_remove_download(menu_id))
ITEM(played, do_played(menu_id))
ITEM(show, Episode *e = store_episode(db, menu_id); if (e) window_open_show(e->show); episode_free_(e))
ITEM(web, Episode *e = store_episode(db, menu_id);
     if (e && e->link) gtk_show_uri_on_window(GTK_WINDOW(app_window), e->link, GDK_CURRENT_TIME, NULL); episode_free_(e))

static void item(GtkWidget *m, const char *label, GCallback cb)
{
	GtkWidget *i = label ? gtk_menu_item_new_with_label(label) : gtk_separator_menu_item_new();
	if (cb)
		g_signal_connect(i, "activate", cb, NULL);
	gtk_menu_shell_append(GTK_MENU_SHELL(m), i);
}

void list_menu_for(gint64 id, GdkEvent *ev)
{
	Episode *e = store_episode(db, id);
	if (!e)
		return;
	menu_id = id;
	GtkWidget *m = gtk_menu_new();
	gtk_menu_attach_to_widget(GTK_MENU(m), tree, NULL);
	gboolean now = playing && playing->id == id && player_on && !player_paused;
	item(m, now ? _("Pause") : e->state == EP_PARTLY ? _("Resume") : _("Play"), G_CALLBACK(m_play));
	if (e->state == EP_PARTLY)
		item(m, _("Play from the Beginning"), G_CALLBACK(m_start));
	item(m, _("Play Next"), G_CALLBACK(m_next));
	item(m, _("Play Later"), G_CALLBACK(m_later));
	if (e->queued)
		item(m, _("Remove from Up Next"), G_CALLBACK(m_unqueue));
	item(m, NULL, NULL);
	item(m, e->file ? _("Remove Download") : net_download_progress(id) >= 0 ? _("Stop Download") : _("Download"),
	     e->file ? G_CALLBACK(m_remove) : G_CALLBACK(m_download));
	item(m, e->state == EP_PLAYED ? _("Mark as Not Played") : _("Mark as Played"), G_CALLBACK(m_played));
	item(m, NULL, NULL);
	if (kind != LIST_SHOW)
		item(m, _("Go to Show"), G_CALLBACK(m_show));
	if (e->link)
		item(m, _("Open Its Web Page"), G_CALLBACK(m_web));
	episode_free_(e);
	gtk_widget_show_all(m);
	g_signal_connect(m, "selection-done", G_CALLBACK(gtk_widget_destroy), NULL);
	gtk_menu_popup_at_pointer(GTK_MENU(m), ev);
}

static gboolean on_tree_press(GtkWidget *w, GdkEventButton *e, gpointer u)
{
	(void)u;
	GtkTreePath *p = NULL;
	if (e->type != GDK_BUTTON_PRESS || e->button != 3 || e->window != gtk_tree_view_get_bin_window(GTK_TREE_VIEW(w)) ||
	    !gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(w), (int)e->x, (int)e->y, &p, NULL, NULL, NULL))
		return FALSE;
	gtk_tree_selection_select_path(gtk_tree_view_get_selection(GTK_TREE_VIEW(w)), p);
	gtk_tree_path_free(p);
	Episode *ep = chosen();
	if (ep)
		list_menu_for(ep->id, (GdkEvent *)e);
	return TRUE;
}

static gboolean on_tree_menu_key(GtkWidget *w, gpointer u)
{
	(void)w; (void)u;
	Episode *e = chosen();
	if (e)
		list_menu_for(e->id, NULL);
	return e != NULL;
}

static void on_row(GtkTreeView *t, GtkTreePath *p, GtkTreeViewColumn *c, gpointer u)
{
	(void)c; (void)u;
	GtkTreeIter it;
	Episode *e = gtk_tree_model_get_iter(gtk_tree_view_get_model(t), &it, p) ? at_iter(&it) : NULL;
	if (e)
		do_play(e->id);
}

/* ---- Up Next's order: rows dragged, or moved with Option and the arrows ---- */

static void save_order(void)
{
	g_autoptr(GArray) ids = g_array_new(FALSE, FALSE, sizeof(gint64));
	GtkTreeIter it;
	for (gboolean ok = gtk_tree_model_get_iter_first(GTK_TREE_MODEL(model), &it); ok;
	     ok = gtk_tree_model_iter_next(GTK_TREE_MODEL(model), &it)) {
		Episode *e = at_iter(&it);
		if (e)
			g_array_append_val(ids, e->id);
	}
	store_queue_order(db, ids);
}

static void on_row_moved(GtkTreeModel *m, GtkTreePath *p, gpointer u)
{
	(void)m; (void)p; (void)u;
	if (!loading && kind == LIST_QUEUE)
		save_order();
}

static gboolean on_tree_key(GtkWidget *w, GdkEventKey *e, gpointer u)
{
	(void)w; (void)u;
	GtkTreeIter it, other;
	guint mods = e->state & gtk_accelerator_get_default_mod_mask();
	Episode *ep = chosen();
	if (!ep || kind != LIST_QUEUE)
		return FALSE;
	if (mods == GDK_MOD1_MASK && (e->keyval == GDK_KEY_Up || e->keyval == GDK_KEY_Down) && !searching) {
		gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(tree)), NULL, &it);
		other = it;
		if (e->keyval == GDK_KEY_Up ? gtk_tree_model_iter_previous(GTK_TREE_MODEL(model), &other)
					    : gtk_tree_model_iter_next(GTK_TREE_MODEL(model), &other)) {
			gtk_list_store_swap(model, &it, &other);
			save_order();
		}
		return TRUE;
	}
	if (!mods && (e->keyval == GDK_KEY_Delete || e->keyval == GDK_KEY_BackSpace)) {
		do_unqueue(ep->id);
		return TRUE;
	}
	return FALSE;
}

/* ---- Filling ---- */

static void say_nothing(void)
{
	static const struct { const char *title, *sub; } words[] = {
		[LIST_SHOW] = {N_("No Episodes"), N_("Nothing has come from this show yet.")},
		[LIST_LATEST] = {N_("No Episodes Yet"), N_("Add a show, and its newest episodes appear here.")},
		[LIST_DOWNLOADED] = {N_("No Downloads"), N_("Episodes you download play without the internet.")},
		[LIST_QUEUE] = {N_("Nothing Up Next"), N_("Choose Play Next or Play Later for an episode to line it up here.")},
	};
	gboolean none = !rows->len;
	gtk_label_set_text(GTK_LABEL(nothing_title), searching ? _("Nothing Found") : _(words[kind].title));
	gtk_label_set_text(GTK_LABEL(nothing_sub), searching ? _("No episode has that in its name.") : _(words[kind].sub));
	gtk_stack_set_visible_child_name(GTK_STACK(left), none ? "nothing" : "list");
}

static void fill(gint64 choose, double scroll)
{
	loading = TRUE;
	if (rows)
		g_ptr_array_unref(rows);
	rows = store_episodes(db, kind, show_id, searching);
	gtk_tree_view_set_model(GTK_TREE_VIEW(tree), NULL);
	gtk_list_store_clear(model);
	int at = -1;
	for (guint i = 0; i < rows->len; i++) {
		gtk_list_store_insert_with_values(model, NULL, -1, 0, (int)i, -1);
		if (((Episode *)rows->pdata[i])->id == choose)
			at = (int)i;
	}
	gtk_tree_view_column_set_visible(art_col, kind != LIST_SHOW);
	gtk_tree_view_set_model(GTK_TREE_VIEW(tree), GTK_TREE_MODEL(model));
	gtk_tree_view_set_reorderable(GTK_TREE_VIEW(tree), kind == LIST_QUEUE && !searching);
	if (at < 0 && rows->len)
		at = 0;
	if (at >= 0) {
		GtkTreePath *p = gtk_tree_path_new_from_indices(at, -1);
		gtk_tree_view_set_cursor(GTK_TREE_VIEW(tree), p, NULL, FALSE);
		gtk_tree_path_free(p);
	}
	loading = FALSE;
	say_nothing();
	if (scroll >= 0)
		gtk_adjustment_set_value(gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(tree)), scroll);
	on_chosen(NULL, NULL);
}

void list_set(ListKind k, gint64 show, const char *search)
{
	gboolean same = k == kind && show == show_id && !g_strcmp0(search && *search ? search : NULL, searching) && rows;
	gint64 was = same ? list_selected() : 0;
	kind = k;
	show_id = show;
	char *s = search && *search ? g_strdup(search) : NULL;
	g_free(searching);
	searching = s;
	fill(was, same ? gtk_adjustment_get_value(gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(tree))) : -1);
}

void list_reload(void)
{
	if (rows)
		fill(list_selected(), gtk_adjustment_get_value(gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(tree))));
}

void list_changed(gint64 id)
{
	for (guint i = 0; rows && i < rows->len; i++) {
		Episode *e = rows->pdata[i];
		if (e->id != id)
			continue;
		if (kind == LIST_QUEUE && playing && playing->id == id && !searching) {
			list_reload();           /* (it plays, so it's no longer next) */
			return;
		}
		Episode *n = store_episode(db, id);
		if (!n)
			return;
		episode_free_(e);
		rows->pdata[i] = n;
		gtk_widget_queue_draw(tree);
		if (chosen() == n) {
			show_side(n);
			g_autofree char *t = NULL, *url = NULL;
			store_chapters(db, id, &t, &url);
			if (t && *t && noted == id && !noted_chapters)
				put_notes(n);    /* (its chapters came since its notes were shown) */
		}
		return;
	}
}

gint64 list_selected(void)
{
	Episode *e = chosen();
	return e ? e->id : 0;
}

void list_select(gint64 id)
{
	for (guint i = 0; rows && i < rows->len; i++)
		if (((Episode *)rows->pdata[i])->id == id) {
			GtkTreePath *p = gtk_tree_path_new_from_indices((int)i, -1);
			gtk_tree_view_set_cursor(GTK_TREE_VIEW(tree), p, NULL, FALSE);
			gtk_tree_view_scroll_to_cell(GTK_TREE_VIEW(tree), p, NULL, TRUE, 0.3f, 0);
			gtk_tree_path_free(p);
			return;
		}
}

void list_focus(void)
{
	gtk_widget_grab_focus(tree);
}

void list_place_header(GtkWidget *w)
{
	GList *c = gtk_container_get_children(GTK_CONTAINER(head));
	for (GList *l = c; l; l = l->next)
		if (l->data != w)
			gtk_container_remove(GTK_CONTAINER(head), l->data);
	if (w && (!c || c->data != w))
		gtk_box_pack_start(GTK_BOX(head), w, FALSE, FALSE, 0);
	g_list_free(c);
}

/* ---- Making it ---- */

static GtkWidget *label(const char *cls, gboolean wrap)
{
	GtkWidget *l = gtk_label_new("");
	gtk_label_set_xalign(GTK_LABEL(l), 0);
	add_class(l, cls);
	if (wrap) {
		gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
		gtk_label_set_line_wrap_mode(GTK_LABEL(l), PANGO_WRAP_WORD_CHAR);
		gtk_label_set_max_width_chars(GTK_LABEL(l), 20);
	} else {
		gtk_label_set_ellipsize(GTK_LABEL(l), PANGO_ELLIPSIZE_END);
	}
	return l;
}

static GtkWidget *button(const char *name, const char *cls, GCallback cb)
{
	GtkWidget *b = gtk_button_new_with_label(name);
	add_class(b, cls);
	g_signal_connect(b, "clicked", cb, NULL);
	return b;
}

static GtkTreeViewColumn *column(GtkCellRenderer *r, GtkTreeCellDataFunc f, int width, gboolean expand)
{
	GtkTreeViewColumn *c = gtk_tree_view_column_new();
	gtk_tree_view_column_pack_start(c, r, TRUE);
	gtk_tree_view_column_set_cell_data_func(c, r, f, NULL, NULL);
	gtk_tree_view_column_set_sizing(c, GTK_TREE_VIEW_COLUMN_FIXED);
	gtk_tree_view_column_set_fixed_width(c, width);
	gtk_tree_view_column_set_expand(c, expand);
	gtk_cell_renderer_set_fixed_size(r, -1, ROW);
	gtk_tree_view_append_column(GTK_TREE_VIEW(tree), c);
	return c;
}

static GtkWidget *scrolled(GtkWidget *w)
{
	GtkWidget *s = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(s), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_container_add(GTK_CONTAINER(s), w);
	return s;
}

static GtkWidget *make_side(void)
{
	side = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	GtkWidget *top = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
	add_class(top, "episode-head");
	title = label("episode-title", TRUE);
	gtk_label_set_selectable(GTK_LABEL(title), TRUE);
	gtk_widget_set_can_focus(title, FALSE);
	sub = label("g4-subtitle", TRUE);
	gtk_box_pack_start(GTK_BOX(top), title, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(top), sub, FALSE, FALSE, 0);
	GtkWidget *bs = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	gtk_widget_set_margin_top(bs, 4);
	play = button(_("Play"), "pill", G_CALLBACK(on_play_clicked));
	get = button(_("Download"), "pill", G_CALLBACK(on_get_clicked));
	queue = button(_("Play Later"), "pill", G_CALLBACK(on_queue_clicked));
	gtk_box_pack_start(GTK_BOX(bs), play, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(bs), queue, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(bs), get, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(top), bs, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(side), top, FALSE, FALSE, 0);

	ask = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	add_class(ask, "ask");
	ask_label = label("g4-subtitle", TRUE);
	gtk_box_pack_start(GTK_BOX(ask), ask_label, TRUE, TRUE, 0);
	GtkWidget *load = gtk_button_new_with_label(_("Load Pictures"));
	gtk_widget_set_valign(load, GTK_ALIGN_CENTER);
	g_signal_connect(load, "clicked", G_CALLBACK(on_load_pictures), NULL);
	gtk_box_pack_start(GTK_BOX(ask), load, FALSE, FALSE, 0);
	gtk_widget_show_all(ask);
	gtk_widget_hide(ask);
	gtk_widget_set_no_show_all(ask, TRUE);
	gtk_box_pack_start(GTK_BOX(side), ask, FALSE, FALSE, 0);

	text = gtk_text_view_new();
	buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(text));
	gtk_text_view_set_editable(GTK_TEXT_VIEW(text), FALSE);
	gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(text), FALSE);
	gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(text), GTK_WRAP_WORD_CHAR);
	gtk_text_view_set_left_margin(GTK_TEXT_VIEW(text), 20);
	gtk_text_view_set_right_margin(GTK_TEXT_VIEW(text), 18);
	gtk_text_view_set_top_margin(GTK_TEXT_VIEW(text), 12);
	gtk_text_view_set_bottom_margin(GTK_TEXT_VIEW(text), 20);
	gtk_text_view_set_pixels_inside_wrap(GTK_TEXT_VIEW(text), 2);
	gtk_text_view_set_pixels_above_lines(GTK_TEXT_VIEW(text), 2);
	gtk_text_buffer_create_tag(buf, "plain", NULL, NULL);
	gtk_text_buffer_create_tag(buf, "bold", "weight", PANGO_WEIGHT_BOLD, NULL);
	gtk_text_buffer_create_tag(buf, "italic", "style", PANGO_STYLE_ITALIC, NULL);
	gtk_text_buffer_create_tag(buf, "heading", "weight", PANGO_WEIGHT_BOLD, "scale", 1.1, NULL);
	gtk_text_buffer_create_tag(buf, "quote", "left-margin", 34, NULL);
	gtk_text_buffer_create_tag(buf, "code", "family", "monospace", NULL);
	gtk_text_buffer_create_tag(buf, "picture", NULL, NULL);
	gtk_text_buffer_create_tag(buf, "link", NULL, NULL);
	gtk_text_buffer_create_tag(buf, "time", NULL, NULL);
	gtk_widget_set_has_tooltip(text, TRUE);
	gtk_widget_add_events(text, GDK_POINTER_MOTION_MASK);
	g_signal_connect(text, "button-release-event", G_CALLBACK(on_text_release), NULL);
	g_signal_connect(text, "motion-notify-event", G_CALLBACK(on_text_motion), NULL);
	g_signal_connect(text, "query-tooltip", G_CALLBACK(on_text_tip), NULL);
	g_signal_connect(text, "style-updated", G_CALLBACK(colour_tags), NULL);
	gtk_box_pack_start(GTK_BOX(side), scrolled(text), TRUE, TRUE, 0);
	side_stack = gtk_stack_new();
	add_class(side_stack, "g4-content");
	add_class(side_stack, "notes");
	gtk_stack_add_named(GTK_STACK(side_stack), side, "notes");
	gtk_stack_add_named(GTK_STACK(side_stack), gtk_box_new(GTK_ORIENTATION_VERTICAL, 0), "none");
	return side_stack;
}

static gboolean on_progress(gpointer u)
{
	(void)u;
	Episode *e = chosen();
	gboolean any = FALSE;
	for (guint i = 0; rows && i < rows->len && !any; i++)
		any = net_download_progress(((Episode *)rows->pdata[i])->id) >= 0;
	if (!any || !window_seen()) {
		refill_id = 0;
		return G_SOURCE_REMOVE;
	}
	gtk_widget_queue_draw(tree);
	if (e)
		show_side(e);
	return G_SOURCE_CONTINUE;
}

/* (drawn: if a download is going on, the figures move; the timer ends with it) */
static gboolean on_tree_draw(GtkWidget *w, cairo_t *cr, gpointer u)
{
	(void)w; (void)cr; (void)u;
	if (!refill_id)
		for (guint i = 0; rows && i < rows->len; i++)
			if (net_download_progress(((Episode *)rows->pdata[i])->id) >= 0) {
				refill_id = g_timeout_add_seconds(1, on_progress, NULL);
				break;
			}
	return FALSE;
}

static void on_gone(GtkWidget *w, gpointer u)
{
	(void)w; (void)u;
	if (refill_id)
		g_source_remove(refill_id);
	refill_id = 0;
	loading = TRUE;
	tree = NULL;
	notes_serial++;
	links_clear();
	g_clear_pointer(&rows, g_ptr_array_unref);
	list_theme_changed();
}

GtkWidget *list_new(void)
{
	GtkWidget *pane = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
	GtkWidget *v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	add_class(v, "g4-content");
	head = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	gtk_box_pack_start(GTK_BOX(v), head, FALSE, FALSE, 0);
	model = gtk_list_store_new(1, G_TYPE_INT);
	g_signal_connect(model, "row-deleted", G_CALLBACK(on_row_moved), NULL);
	tree = gtk_tree_view_new_with_model(GTK_TREE_MODEL(model));
	gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(tree), FALSE);
	gtk_tree_view_set_enable_search(GTK_TREE_VIEW(tree), FALSE);
	add_class(tree, "episodes");
	column(gtk_cell_renderer_pixbuf_new(), state_cell, 26, FALSE);
	art_col = column(gtk_cell_renderer_pixbuf_new(), art_cell, ART_PANEL + 8, FALSE);
	GtkCellRenderer *r = gtk_cell_renderer_text_new();
	g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_END, "xpad", 4, NULL);
	column(r, words_cell, 200, TRUE);
	column(gtk_cell_renderer_pixbuf_new(), here_cell, 26, FALSE);
	gtk_tree_view_set_fixed_height_mode(GTK_TREE_VIEW(tree), TRUE);
	g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(tree)), "changed", G_CALLBACK(on_chosen), NULL);
	g_signal_connect(tree, "row-activated", G_CALLBACK(on_row), NULL);
	g_signal_connect(tree, "button-press-event", G_CALLBACK(on_tree_press), NULL);
	g_signal_connect(tree, "popup-menu", G_CALLBACK(on_tree_menu_key), NULL);
	g_signal_connect(tree, "key-press-event", G_CALLBACK(on_tree_key), NULL);
	g_signal_connect_after(tree, "draw", G_CALLBACK(on_tree_draw), NULL);
	g_signal_connect(tree, "destroy", G_CALLBACK(on_gone), NULL);
	left = gtk_stack_new();
	gtk_stack_add_named(GTK_STACK(left), scrolled(tree), "list");
	nothing = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
	gtk_widget_set_valign(nothing, GTK_ALIGN_CENTER);
	add_class(nothing, "empty");
	nothing_title = gtk_label_new("");
	add_class(nothing_title, "big");
	nothing_sub = gtk_label_new("");
	add_class(nothing_sub, "g4-subtitle");
	gtk_label_set_line_wrap(GTK_LABEL(nothing_sub), TRUE);
	gtk_label_set_justify(GTK_LABEL(nothing_sub), GTK_JUSTIFY_CENTER);
	gtk_label_set_max_width_chars(GTK_LABEL(nothing_sub), 34);
	gtk_box_pack_start(GTK_BOX(nothing), nothing_title, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(nothing), nothing_sub, FALSE, FALSE, 0);
	gtk_stack_add_named(GTK_STACK(left), nothing, "nothing");
	gtk_box_pack_start(GTK_BOX(v), left, TRUE, TRUE, 0);
	gtk_widget_set_size_request(v, 300, -1);
	gtk_paned_pack1(GTK_PANED(pane), v, TRUE, FALSE);
	GtkWidget *n = make_side();
	gtk_widget_set_size_request(n, 260, -1);
	gtk_paned_pack2(GTK_PANED(pane), n, TRUE, FALSE);
	gtk_paned_set_position(GTK_PANED(pane), 400);
	colour_tags();
	return pane;
}
