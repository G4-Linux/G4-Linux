/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A page in a text view: headings, words, lists, tables set with tabs, keys drawn as keys (the shapes behind the
 * letters, so the letters are still text, to be read out, found and copied), links. Up and Down in the page show
 * the caret, Tab goes from link to link and Return follows one; a click hides the caret again. */
#include "guide.h"

#include <math.h>
#include <string.h>
#include "g4tr.h"

#define WIDEST 720              /* the words' width, at most: longer lines are hard to read */
#define EDGE 30
#define NBSP "\xc2\xa0"         /* a space no line breaks at: a key's ends, and inside its name */
#define THIN "\xe2\x80\x89"     /* between two keys */

typedef struct {
	GtkTextView parent;
	void (*follow)(const char *link);
	Page *page;             /* (the book's) */
	const Book *book;
	double size;
	char *found;            /* the words looked for, marked in the page */
	GArray *at;             /* each block's place in the buffer */
	GPtrArray *tables;      /* the tables' own tags, for this page */
	int width;              /* the words' width it was set for */
	gboolean fitted;        /* a table had to be narrowed to it */
	guint again;
	gboolean waiting;       /* GOAL is for when the view has a size */
	guint settling;         /* on the way to GOAL: GTK is still measuring the page */
	int goal;
	gboolean caret;
} GuideView;
typedef struct { GtkTextViewClass parent; } GuideViewClass;
G_DEFINE_TYPE(GuideView, guide_view, GTK_TYPE_TEXT_VIEW)

static GtkTextBuffer *buf(GuideView *v) { return gtk_text_view_get_buffer(GTK_TEXT_VIEW(v)); }
static GtkTextTag *tag(GuideView *v, const char *name) { return gtk_text_tag_table_lookup(gtk_text_buffer_get_tag_table(buf(v)), name); }

static void colour(GuideView *v, const char *name, const char *other, GdkRGBA *c)
{
	if (!gtk_style_context_lookup_color(gtk_widget_get_style_context(GTK_WIDGET(v)), name, c))
		gdk_rgba_parse(c, other);
}

static void colours(GuideView *v)
{
	GdkRGBA quiet, link, high;
	if (!tag(v, "link"))
		return;
	colour(v, "g4_text_secondary", "#6e6e73", &quiet);
	colour(v, "g4_link", "#0068da", &link);
	colour(v, "g4_accent", "#007aff", &high);
	high.alpha = .28;
	g_object_set(tag(v, "link"), "foreground-rgba", &link, NULL);
	g_object_set(tag(v, "quiet"), "foreground-rgba", &quiet, NULL);
	g_object_set(tag(v, "rowhead"), "foreground-rgba", &quiet, NULL);
	g_object_set(tag(v, "found"), "background-rgba", &high, NULL);
}

static void style_updated(GtkWidget *w)
{
	GTK_WIDGET_CLASS(guide_view_parent_class)->style_updated(w);
	colours((GuideView *)w);
}

static void tags_make(GuideView *v)
{
	GtkTextBuffer *b = buf(v);
	gtk_text_buffer_create_tag(b, "words", "pixels-below-lines", 9, NULL);
	gtk_text_buffer_create_tag(b, "h1", "weight", 700, "pixels-above-lines", 22, "pixels-below-lines", 10, NULL);
	gtk_text_buffer_create_tag(b, "h2", "weight", 650, "pixels-above-lines", 18, "pixels-below-lines", 7, NULL);
	gtk_text_buffer_create_tag(b, "h3", "weight", 650, "pixels-above-lines", 10, "pixels-below-lines", 5, NULL);
	for (int i = 0; i < 3; i++) {
		char name[8];
		g_snprintf(name, sizeof name, "item%d", i);
		PangoTabArray *t = pango_tab_array_new_with_positions(1, TRUE, PANGO_TAB_LEFT, 22);
		gtk_text_buffer_create_tag(b, name, "indent", -22, "tabs", t, "pixels-below-lines", 5, NULL);
		pango_tab_array_free(t);
	}
	gtk_text_buffer_create_tag(b, "note", "pixels-below-lines", 14, "pixels-above-lines", 6, NULL);
	gtk_text_buffer_create_tag(b, "row", "pixels-below-lines", 6, "pixels-above-lines", 5, NULL);
	gtk_text_buffer_create_tag(b, "rowhead", "weight", 600, "scale", .9, NULL);
	gtk_text_buffer_create_tag(b, "line", NULL);       /* (a line is drawn under it) */
	gtk_text_buffer_create_tag(b, "last", "pixels-below-lines", 16, NULL);
	gtk_text_buffer_create_tag(b, "end", "pixels-below-lines", 10, NULL);     /* (a list's last line) */
	gtk_text_buffer_create_tag(b, "bold", "weight", 650, NULL);
	gtk_text_buffer_create_tag(b, "italic", "style", PANGO_STYLE_ITALIC, NULL);
	gtk_text_buffer_create_tag(b, "code", "family", "JetBrains Mono, monospace", "scale", .92, NULL);   /* no-tr */
	gtk_text_buffer_create_tag(b, "key", "scale", .9, NULL);
	gtk_text_buffer_create_tag(b, "quiet", NULL);
	gtk_text_buffer_create_tag(b, "link", NULL);
	gtk_text_buffer_create_tag(b, "found", NULL);
	colours(v);
}

/* ---- Setting the page ---- */

static void put(GuideView *v, const char *text, const char *para, GtkTextTag *own, const char *t1, const char *t2)
{
	GtkTextBuffer *b = buf(v);
	GtkTextIter s, e;
	gtk_text_buffer_get_end_iter(b, &e);
	int from = gtk_text_iter_get_offset(&e);
	gtk_text_buffer_insert(b, &e, text, -1);
	gtk_text_buffer_get_iter_at_offset(b, &s, from);
	const char *names[] = {para, t1, t2};
	for (int i = 0; i < 3; i++)
		if (names[i])
			gtk_text_buffer_apply_tag_by_name(b, names[i], &s, &e);
	if (own)
		gtk_text_buffer_apply_tag(b, own, &s, &e);
}

/* "Command-Shift-G" as [Command][Shift][G]; "Command--" ends in the key "-". */
static char **key_names(const char *s)
{
	GPtrArray *a = g_ptr_array_new();
	while (*s) {
		const char *z = strchr(s + 1, '-');
		if (z && !z[1])                 /* (a hyphen last is a key) */
			z = z > s + 1 && z[-1] == '-' ? z - 1 : NULL;
		g_ptr_array_add(a, z ? g_strndup(s, (gsize)(z - s)) : g_strdup(s));
		if (!z)
			break;
		s = z + 1;
	}
	g_ptr_array_add(a, NULL);
	return (char **)g_ptr_array_free(a, FALSE);
}

/* A key by the name on this language's keyboards. (Pages name it in English in every language.) */
static const char *key_name(const char *s)
{
	static const char *const known[] = {
		N_("Command"), N_("Option"), N_("Control"), N_("Shift"), N_("Return"), N_("Escape"), N_("Space"), N_("Tab"), N_("Delete"),
		N_("Home"), N_("End"), N_("Page Up"), N_("Page Down"), N_("Left Arrow"), N_("Right Arrow"), N_("Up Arrow"), N_("Down Arrow"),
		N_("Eject"), N_("Caps Lock"), N_("Enter"),
	};
	for (guint i = 0; i < G_N_ELEMENTS(known); i++)
		if (!strcmp(s, known[i]))
			return _(known[i]);
	return s;
}

static void keys_text(const char *s, void (*each)(const char *text, gboolean key, gpointer u), gpointer u)
{
	g_auto(GStrv) k = key_names(s);
	for (int i = 0; k[i]; i++) {
		g_auto(GStrv) parts = g_strsplit(key_name(k[i]), " ", -1);
		g_autofree char *whole = g_strjoinv(NBSP, parts), *t = g_strconcat(NBSP, whole, NBSP, NULL);
		if (i)
			each(THIN, FALSE, u);
		each(t, TRUE, u);
	}
}

typedef struct { GuideView *v; const char *para; GtkTextTag *own; const char *link; } Put;

static void put_key(const char *text, gboolean key, gpointer u)
{
	Put *p = u;
	put(p->v, text, p->para, p->own, key ? "key" : NULL, NULL);
}

static void put_cell(GuideView *v, GPtrArray *cell, const char *para, GtkTextTag *own)
{
	for (guint i = 0; i < cell->len; i++) {
		const Span *s = cell->pdata[i];
		GtkTextIter a, z;
		gtk_text_buffer_get_end_iter(buf(v), &a);
		int from = gtk_text_iter_get_offset(&a);
		if (s->style & KEYS) {
			Put p = {v, para, own, s->link};
			keys_text(s->text, put_key, &p);
		} else
			put(v, s->text, para, own, s->style & CODE ? "code" : s->style & ITALIC ? "italic" : NULL, s->style & BOLD ? "bold" : NULL);
		if (s->link) {      /* (a tag of its own for each: where it goes) */
			GtkTextTag *t = gtk_text_buffer_create_tag(buf(v), NULL, NULL);
			g_object_set_data_full(G_OBJECT(t), "link", g_strdup(s->link), g_free);
			g_ptr_array_add(v->tables, t);
			gtk_text_buffer_get_iter_at_offset(buf(v), &a, from);
			gtk_text_buffer_get_end_iter(buf(v), &z);
			gtk_text_buffer_apply_tag_by_name(buf(v), "link", &a, &z);
			gtk_text_buffer_apply_tag(buf(v), t, &a, &z);
		}
	}
}

static void add_key(const char *text, gboolean key, gpointer u)
{
	(void)key;
	g_string_append(u, text);
}

/* How wide a cell is on one line. */
static int cell_width(PangoLayout *l, GPtrArray *cell)
{
	GString *o = g_string_new(NULL);
	for (guint i = 0; i < cell->len; i++) {
		const Span *s = cell->pdata[i];
		if (s->style & KEYS)
			keys_text(s->text, add_key, o);
		else
			g_string_append(o, s->text);
	}
	int w;
	pango_layout_set_text(l, o->str, (int)o->len);
	pango_layout_get_pixel_size(l, &w, NULL);
	g_string_free(o, TRUE);
	return w + 2;
}

/* A table: its columns' places from its widest cells; the last column's words wrap in their own place. A row whose
 * cell is too wide for its column has the next one on a line of its own, in place. */
static void put_table(GuideView *v, guint *i, PangoLayout *l)
{
	Page *p = v->page;
	const int gap = 26;
	int number = ((Block *)p->blocks->pdata[*i])->number, wide[4] = {0}, cols = 1, at[4] = {0};
	guint end = *i;
	for (; end < p->blocks->len; end++) {
		Block *b = p->blocks->pdata[end];
		if (b->kind != B_ROW || b->number != number)
			break;
		cols = MAX(cols, (int)b->cells->len);
		for (guint c = 0; c < b->cells->len; c++)
			wide[c] = MAX(wide[c], cell_width(l, b->cells->pdata[c]));
	}
	int room = v->width - gap * (cols - 1), most = cols > 1 ? room * (cols == 2 ? 58 : 100 / cols + 5) / 100 : room;
	PangoTabArray *tabs = pango_tab_array_new(MAX(cols - 1, 1), TRUE);
	for (int c = 1; c < cols; c++) {
		if (wide[c - 1] > most) {
			wide[c - 1] = most;
			v->fitted = TRUE;
		}
		at[c] = at[c - 1] + wide[c - 1] + gap;
		pango_tab_array_set_tab(tabs, c - 1, PANGO_TAB_LEFT, at[c]);
	}
	int last = at[cols - 1];
	if (last + wide[cols - 1] > v->width)
		v->fitted = TRUE;
	GtkTextTag *own = gtk_text_buffer_create_tag(buf(v), NULL, "left-margin", EDGE, "indent", -last, "tabs", tabs, NULL);
	pango_tab_array_free(tabs);
	g_ptr_array_add(v->tables, own);
	for (; *i < end; (*i)++) {
		Block *b = p->blocks->pdata[*i];
		GtkTextIter z;
		gtk_text_buffer_get_end_iter(buf(v), &z);
		int from = gtk_text_iter_get_offset(&z);
		if (*i >= v->at->len)
			g_array_append_val(v->at, from);
		for (guint c = 0; c < b->cells->len; c++) {
			put_cell(v, b->cells->pdata[c], "row", own);
			if (c + 1 < b->cells->len) {
				gboolean over = cell_width(l, b->cells->pdata[c]) > wide[c];
				/* (too wide: the next on another line of the same row, which begins at the last column) */
				put(v, over ? "\xe2\x80\xa8" : "\t", "row", own, NULL, NULL);
			}
		}
		put(v, "\n", "row", own, *i + 1 == end ? "last" : "line", NULL);
		GtkTextIter a;
		gtk_text_buffer_get_iter_at_offset(buf(v), &a, from);
		gtk_text_buffer_get_end_iter(buf(v), &z);
		if (b->first)
			gtk_text_buffer_apply_tag_by_name(buf(v), "rowhead", &a, &z);
		if (*i + 1 == end)
			gtk_text_buffer_apply_tag_by_name(buf(v), "last", &a, &z);
	}
	(*i)--;
}

static void size_seen(GdkPixbufLoader *l, int w, int h, gpointer bad)
{
	(void)l;
	if (w < 1 || h < 1 || w > 1024 || h > 1024)
		*(gboolean *)bad = TRUE;
}

/* A small PNG, no larger than the page is wide; anything else isn't shown, only its words. */
static GdkPixbuf *picture(GuideView *v, const char *name)
{
	if (!v->book)
		return NULL;
	g_autofree char *rel = g_strconcat("pictures/", name, NULL), *file = book_file(v->book, rel);
	gsize n;
	g_autofree char *s = file_read(file, 512 * 1024, &n, NULL);
	if (!s || n < 24 || memcmp(s, "\x89PNG\r\n\x1a\n", 8))
		return NULL;
	GdkPixbufLoader *l = gdk_pixbuf_loader_new_with_type("png", NULL);
	gboolean bad = FALSE;
	if (!l)
		return NULL;
	g_signal_connect(l, "size-prepared", G_CALLBACK(size_seen), &bad);
	gboolean fine = gdk_pixbuf_loader_write(l, (const guchar *)s, 33 < n ? 33 : n, NULL);    /* (its size, first) */
	fine = fine && !bad && (n <= 33 || gdk_pixbuf_loader_write(l, (const guchar *)s + 33, n - 33, NULL));
	fine = gdk_pixbuf_loader_close(l, NULL) && fine && !bad;
	GdkPixbuf *p = fine ? gdk_pixbuf_loader_get_pixbuf(l) : NULL;
	if (p && gdk_pixbuf_get_width(p) > v->width)
		p = gdk_pixbuf_scale_simple(p, v->width, MAX(1, gdk_pixbuf_get_height(p) * v->width / gdk_pixbuf_get_width(p)), GDK_INTERP_BILINEAR);
	else if (p)
		g_object_ref(p);
	g_object_unref(l);
	return p;
}

/* What was looked for, marked. (fold keeps one character for one, so the places are the buffer's.) */
static void mark(GuideView *v)
{
	g_auto(GStrv) w = fold_words(v->found ? v->found : "");
	if (!w[0])
		return;
	GtkTextIter a, z;
	gtk_text_buffer_get_bounds(buf(v), &a, &z);
	g_autofree char *text = gtk_text_buffer_get_slice(buf(v), &a, &z, TRUE), *f = fold(text);
	for (int i = 0; w[i]; i++) {
		long n = g_utf8_strlen(w[i], -1), at = 0;
		const char *from = f;
		for (const char *p = f; (p = strstr(p, w[i])); p += strlen(w[i])) {
			if (n < 3 && p > f && g_unichar_isalnum(g_utf8_get_char(g_utf8_prev_char(p))))
				continue;
			at += g_utf8_pointer_to_offset(from, p);
			from = p;
			gtk_text_buffer_get_iter_at_offset(buf(v), &a, (int)at);
			gtk_text_buffer_get_iter_at_offset(buf(v), &z, (int)(at + n));
			gtk_text_buffer_apply_tag_by_name(buf(v), "found", &a, &z);
		}
	}
}

/* The view's width in a new window, so that a page set before it's on the screen needn't be set again (fit() puts it
 * right if it turns out another) */
#define FIRST_WIDTH 624

static int room(GuideView *v)
{
	int w = gtk_widget_get_allocated_width(GTK_WIDGET(v));
	return CLAMP((w > 100 ? w : FIRST_WIDTH) - 2 * EDGE, 200, WIDEST);
}

static void clear(GuideView *v)
{
	GtkTextTagTable *t = gtk_text_buffer_get_tag_table(buf(v));
	gtk_text_buffer_set_text(buf(v), "", 0);
	for (guint i = 0; i < v->tables->len; i++)
		gtk_text_tag_table_remove(t, v->tables->pdata[i]);
	g_ptr_array_set_size(v->tables, 0);
	g_array_set_size(v->at, 0);
	v->fitted = FALSE;
	if (!tag(v, "words"))
		tags_make(v);
	static const struct { const char *name; double by; } sizes[] = {{"h1", 1.9}, {"h2", 1.3}, {"h3", 1.1}};
	for (guint i = 0; i < G_N_ELEMENTS(sizes); i++)
		g_object_set(tag(v, sizes[i].name), "size-points", v->size * sizes[i].by, NULL);
	for (int i = 0; i < 3; i++) {
		char name[8];
		g_snprintf(name, sizeof name, "item%d", i);
		g_object_set(tag(v, name), "left-margin", EDGE + 6 + 22 * i, NULL);
	}
	g_object_set(tag(v, "note"), "left-margin", EDGE + 14, "right-margin", EDGE + 14, NULL);
	g_autofree char *css = g_strdup_printf("textview { font-size: %dpt; }", (int)v->size);
	GtkCssProvider *p = g_object_get_data(G_OBJECT(v), "size");
	if (!p) {
		p = gtk_css_provider_new();
		gtk_style_context_add_provider(gtk_widget_get_style_context(GTK_WIDGET(v)), GTK_STYLE_PROVIDER(p), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 1);
		g_object_set_data_full(G_OBJECT(v), "size", p, g_object_unref);
	}
	if (GPOINTER_TO_INT(g_object_get_data(G_OBJECT(v), "size-now")) != (int)v->size)
		gtk_css_provider_load_from_data(p, css, -1, NULL);
	g_object_set_data(G_OBJECT(v), "size-now", GINT_TO_POINTER((int)v->size));
}

static void set_page(GuideView *v)
{
	clear(v);
	v->width = room(v);
	int w = gtk_widget_get_allocated_width(GTK_WIDGET(v));
	gtk_text_view_set_right_margin(GTK_TEXT_VIEW(v), MAX(EDGE, w - EDGE - v->width));
	PangoLayout *l = gtk_widget_create_pango_layout(GTK_WIDGET(v), NULL);
	for (guint i = 0; i < v->page->blocks->len; i++) {
		Block *b = v->page->blocks->pdata[i];
		GPtrArray *c = b->cells->pdata[0];
		int from = gtk_text_buffer_get_char_count(buf(v));
		if (b->kind != B_ROW)
			g_array_append_val(v->at, from);
		char para[8], number[16];
		switch (b->kind) {
		case B_HEAD:
			g_snprintf(para, sizeof para, "h%d", CLAMP(b->level, 1, 3));
			put_cell(v, c, para, NULL);
			put(v, "\n", para, NULL, NULL, NULL);
			break;
		case B_ITEM:
		case B_NUMBER:
			g_snprintf(para, sizeof para, "item%d", b->level);
			g_snprintf(number, sizeof number, "%d.\t", b->number);
			put(v, b->kind == B_NUMBER ? number : b->level ? "\xe2\x80\x93\t" : "\xe2\x80\xa2\t", para, NULL, NULL, NULL);
			put_cell(v, c, para, NULL);
			put(v, "\n", para, NULL, NULL, NULL);
			if (i + 1 == v->page->blocks->len || (((Block *)v->page->blocks->pdata[i + 1])->kind != B_ITEM &&
							      ((Block *)v->page->blocks->pdata[i + 1])->kind != B_NUMBER)) {
				GtkTextIter a, z;
				gtk_text_buffer_get_iter_at_offset(buf(v), &a, from);
				gtk_text_buffer_get_end_iter(buf(v), &z);
				gtk_text_buffer_apply_tag_by_name(buf(v), "end", &a, &z);
			}
			break;
		case B_ROW:
			put_table(v, &i, l);
			break;
		case B_PICTURE: {
			GdkPixbuf *p = picture(v, b->name);
			if (p) {
				GtkTextIter e;
				gtk_text_buffer_get_end_iter(buf(v), &e);
				gtk_text_buffer_insert_pixbuf(buf(v), &e, p);
				put(v, "\n", "row", NULL, NULL, NULL);
				g_object_unref(p);
			}
			put_cell(v, c, "words", NULL);          /* (what it shows, for those who can't see it) */
			put(v, "\n", "words", NULL, NULL, NULL);
			GtkTextIter a, z;
			gtk_text_buffer_get_iter_at_offset(buf(v), &a, from);
			gtk_text_buffer_get_end_iter(buf(v), &z);
			gtk_text_buffer_apply_tag_by_name(buf(v), "quiet", &a, &z);
			break;
		}
		default:
			put_cell(v, c, b->kind == B_NOTE ? "note" : "words", NULL);
			put(v, "\n", b->kind == B_NOTE ? "note" : "words", NULL, NULL, NULL);
		}
	}
	g_object_unref(l);
	mark(v);
	GtkTextIter a;
	gtk_text_buffer_get_start_iter(buf(v), &a);
	gtk_text_buffer_place_cursor(buf(v), &a);
	AtkObject *acc = gtk_widget_get_accessible(GTK_WIDGET(v));
	if (acc)
		atk_object_set_name(acc, v->page->title);
}

void view_show(GtkWidget *w, Page *p, const Book *book, double size, const char *found)
{
	GuideView *v = (GuideView *)w;
	v->page = p;
	v->book = book;
	v->size = size;
	g_free(v->found);
	v->found = g_strdup(found);
	set_page(v);
	view_go_place(w, 0);
}

void view_message(GtkWidget *w, const char *title, const char *text, double size)
{
	GuideView *v = (GuideView *)w;
	v->page = NULL;
	v->size = size;
	clear(v);
	put(v, title, "h2", NULL, NULL, NULL);
	put(v, "\n", "h2", NULL, NULL, NULL);
	put(v, text, "words", NULL, NULL, NULL);
}

static void to_goal(GuideView *v)
{
	GtkTextIter it;
	int h = gtk_widget_get_allocated_height(GTK_WIDGET(v));
	gtk_text_buffer_get_iter_at_offset(buf(v), &it, v->goal);
	gtk_text_buffer_move_mark(buf(v), gtk_text_buffer_get_mark(buf(v), "goal"), &it);
	/* (a little below the top: a heading has room above it) */
	gtk_text_view_scroll_to_mark(GTK_TEXT_VIEW(v), gtk_text_buffer_get_mark(buf(v), "goal"), 0, TRUE, 0,
				     v->goal && h > 200 ? 14.0 / h : 0.04);
}

static gboolean settled(gpointer u)
{
	GuideView *v = u;
	v->settling = 0;
	to_goal(v);
	return G_SOURCE_REMOVE;
}

/* PLACE to the top: now, as near as GTK knows, and exactly once it has measured every line above it (which it does
 * when there's nothing else to do, just before our turn: GTK_TEXT_VIEW_PRIORITY_VALIDATE). */
void view_go_place(GtkWidget *w, int place)
{
	GuideView *v = (GuideView *)w;
	GtkTextIter it;
	v->goal = place;
	gtk_text_buffer_get_iter_at_offset(buf(v), &it, place);
	gtk_text_buffer_place_cursor(buf(v), &it);
	if ((v->waiting = gtk_widget_get_allocated_width(w) <= 1))
		return;         /* (not on the screen yet: GTK would measure every line at no width. fit() comes back.) */
	to_goal(v);
	if (place && !v->settling)
		v->settling = g_idle_add_full(GTK_TEXT_VIEW_PRIORITY_VALIDATE + 5, settled, v, NULL);
}

void view_go(GtkWidget *w, int block)
{
	GuideView *v = (GuideView *)w;
	if (block >= 0 && block < (int)v->at->len)
		view_go_place(w, block ? g_array_index(v->at, int, block) : 0);
}

int view_place(GtkWidget *w)
{
	GdkRectangle r;
	GtkTextIter it;
	if (((GuideView *)w)->settling || ((GuideView *)w)->waiting)
		return ((GuideView *)w)->goal;
	gtk_text_view_get_visible_rect(GTK_TEXT_VIEW(w), &r);
	gtk_text_view_get_line_at_y(GTK_TEXT_VIEW(w), &it, r.y + 18, NULL);     /* (view_go_place leaves 14 above) */
	return r.y < 8 ? 0 : gtk_text_iter_get_offset(&it);
}

/* A new width: the margins, and the tables again if they had to fit. */
static gboolean fit(gpointer u)
{
	GuideView *v = u;
	v->again = 0;
	int now = room(v), w = gtk_widget_get_allocated_width(GTK_WIDGET(v));
	gboolean waiting = v->waiting, set = FALSE;
	/* (words wrap by themselves: only a table's columns and a picture are made to the width) */
	for (guint i = 0; now != v->width && v->page && i < v->page->blocks->len && !set; i++) {
		int kind = ((Block *)v->page->blocks->pdata[i])->kind;
		set = kind == B_ROW || kind == B_PICTURE;
	}
	if (set) {
		int place = view_place(GTK_WIDGET(v));
		set_page(v);
		view_go_place(GTK_WIDGET(v), place);
	} else {
		v->width = now;
		gtk_text_view_set_right_margin(GTK_TEXT_VIEW(v), MAX(EDGE, w - EDGE - now));
		if (waiting)
			view_go_place(GTK_WIDGET(v), v->goal);
	}
	return G_SOURCE_REMOVE;
}

static void size_allocate(GtkWidget *w, GtkAllocation *a)
{
	GuideView *v = (GuideView *)w;
	int was = gtk_widget_get_allocated_width(w);
	GTK_WIDGET_CLASS(guide_view_parent_class)->size_allocate(w, a);
	if (a->width != was && !v->again)
		v->again = g_idle_add_full(GTK_PRIORITY_RESIZE + 5, fit, v, NULL);
}

/* ---- The shapes behind the words ---- */

static void rounded(cairo_t *cr, double x, double y, double w, double h, double r)
{
	cairo_new_sub_path(cr);
	cairo_arc(cr, x + w - r, y + r, r, -G_PI / 2, 0);
	cairo_arc(cr, x + w - r, y + h - r, r, 0, G_PI / 2);
	cairo_arc(cr, x + r, y + h - r, r, G_PI / 2, G_PI);
	cairo_arc(cr, x + r, y + r, r, G_PI, G_PI * 1.5);
	cairo_close_path(cr);
}

/* From A to Z on one line: the box round it. */
static void box_of(GtkTextView *t, const GtkTextIter *a, const GtkTextIter *z, GdkRectangle *r)
{
	GtkTextIter e = *z;
	GdkRectangle q;
	gtk_text_view_get_iter_location(t, a, r);
	gtk_text_iter_backward_char(&e);
	gtk_text_view_get_iter_location(t, &e, &q);
	int right = q.y == r->y ? q.x + q.width : r->x + r->width;
	r->width = right - r->x;
}

/* The link at the caret, if the caret is showing: its ends. */
static gboolean link_here(GuideView *v, const GtkTextIter *at, GtkTextIter *a, GtkTextIter *z, const char **to)
{
	GSList *l = gtk_text_iter_get_tags(at);
	const char *link = NULL;
	for (GSList *i = l; i && !link; i = i->next) {
		link = g_object_get_data(i->data, "link");
		if (link && a) {
			*a = *z = *at;
			if (!gtk_text_iter_starts_tag(a, i->data))
				gtk_text_iter_backward_to_tag_toggle(a, i->data);
			gtk_text_iter_forward_to_tag_toggle(z, i->data);
		}
	}
	g_slist_free(l);
	(void)v;
	if (to)
		*to = link;
	return link != NULL;
}

static void draw_layer(GtkTextView *t, GtkTextViewLayer layer, cairo_t *cr)
{
	GuideView *v = (GuideView *)t;
	if (layer != GTK_TEXT_VIEW_LAYER_BELOW_TEXT || !tag(v, "key"))
		return;
	GdkRGBA face, edge, line, info;
	colour(v, "g4_control", "#ffffff", &face);
	colour(v, "g4_border", "#cbcbd0", &edge);
	colour(v, "g4_separator", "#dcdce0", &line);
	colour(v, "g4_info_bg", "#e4f0fe", &info);
	GdkRectangle seen, r;
	GtkTextIter it, end, z;
	gtk_text_view_get_visible_rect(t, &seen);
	gtk_text_view_get_line_at_y(t, &it, seen.y, NULL);
	gtk_text_view_get_line_at_y(t, &end, seen.y + seen.height, NULL);
	gtk_text_iter_forward_line(&end);
	GtkTextTag *key = tag(v, "key"), *under = tag(v, "line"), *note = tag(v, "note");
	cairo_set_line_width(cr, 1);
	/* the lines between a table's rows, and the notes' panels */
	for (z = it; gtk_text_iter_compare(&z, &end) < 0;) {
		int y, h;
		GtkTextIter e = z;
		if (!gtk_text_iter_ends_line(&e))
			gtk_text_iter_forward_to_line_end(&e);
		gtk_text_view_get_line_yrange(t, &z, &y, &h);
		if (gtk_text_iter_has_tag(&e, under)) {
			cairo_move_to(cr, EDGE, y + h + .5);
			cairo_line_to(cr, EDGE + v->width, y + h + .5);
			gdk_cairo_set_source_rgba(cr, &line);
			cairo_stroke(cr);
		} else if (gtk_text_iter_has_tag(&e, note)) {
			rounded(cr, EDGE, y, v->width, h - 8, 7);
			gdk_cairo_set_source_rgba(cr, &info);
			cairo_fill(cr);
		}
		if (!gtk_text_iter_forward_line(&z))
			break;
	}
	/* the keys */
	while (gtk_text_iter_compare(&it, &end) < 0) {
		if (!gtk_text_iter_starts_tag(&it, key) && !gtk_text_iter_forward_to_tag_toggle(&it, key))
			break;
		if (!gtk_text_iter_starts_tag(&it, key))
			continue;
		z = it;
		gtk_text_iter_forward_to_tag_toggle(&z, key);
		box_of(t, &it, &z, &r);
		double h = r.height - 1, y = r.y;
		rounded(cr, r.x + .5, y + .5, r.width - 1, h - 1, 4);
		gdk_cairo_set_source_rgba(cr, &face);
		cairo_fill_preserve(cr);
		gdk_cairo_set_source_rgba(cr, &edge);
		cairo_stroke(cr);
		cairo_move_to(cr, r.x + 4, y + h);      /* (its lower edge, thicker: a key stands up) */
		cairo_line_to(cr, r.x + r.width - 4, y + h);
		cairo_stroke(cr);
		it = z;
	}
	/* the link the keyboard is on */
	if (v->caret && gtk_widget_has_focus(GTK_WIDGET(t))) {
		GtkTextIter a, c;
		gtk_text_buffer_get_iter_at_mark(buf(v), &c, gtk_text_buffer_get_insert(buf(v)));
		if (link_here(v, &c, &a, &z, NULL)) {
			colour(v, "g4_accent", "#007aff", &edge);
			box_of(t, &a, &z, &r);
			rounded(cr, r.x - 2.5, r.y + .5, r.width + 5, r.height - 1, 4);
			gdk_cairo_set_source_rgba(cr, &edge);
			cairo_set_line_width(cr, 2);
			cairo_stroke(cr);
		}
	}
}

/* ---- The mouse and the keyboard ---- */

static void caret(GuideView *v, gboolean on)
{
	if (v->caret == on)
		return;
	v->caret = on;
	gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(v), on);
	gtk_widget_queue_draw(GTK_WIDGET(v));
}

static const char *link_at(GuideView *v, double x, double y)
{
	int bx, by;
	GtkTextIter it;
	const char *to = NULL;
	gtk_text_view_window_to_buffer_coords(GTK_TEXT_VIEW(v), GTK_TEXT_WINDOW_TEXT, (int)x, (int)y, &bx, &by);
	if (gtk_text_view_get_iter_at_location(GTK_TEXT_VIEW(v), &it, bx, by))
		link_here(v, &it, NULL, NULL, &to);
	return to;
}

static gboolean button_press(GtkWidget *w, GdkEventButton *e)
{
	caret((GuideView *)w, FALSE);
	return GTK_WIDGET_CLASS(guide_view_parent_class)->button_press_event(w, e);
}

static gboolean button_release(GtkWidget *w, GdkEventButton *e)
{
	GuideView *v = (GuideView *)w;
	gboolean r = GTK_WIDGET_CLASS(guide_view_parent_class)->button_release_event(w, e);
	/* (not after a drag that chose some words) */
	g_autofree char *to = e->button == 1 && !gtk_text_buffer_get_has_selection(buf(v)) ? g_strdup(link_at(v, e->x, e->y)) : NULL;
	if (to)
		v->follow(to);
	return r;
}

static gboolean motion(GtkWidget *w, GdkEventMotion *e)
{
	static GdkCursor *hand, *text;
	if (!hand) {
		hand = gdk_cursor_new_from_name(gtk_widget_get_display(w), "pointer");
		text = gdk_cursor_new_from_name(gtk_widget_get_display(w), "text");
	}
	gboolean r = GTK_WIDGET_CLASS(guide_view_parent_class)->motion_notify_event(w, e);
	const char *to = link_at((GuideView *)w, e->x, e->y);
	GdkWindow *win = gtk_text_view_get_window(GTK_TEXT_VIEW(w), GTK_TEXT_WINDOW_TEXT);
	GdkCursor *want = to ? hand : text;
	if (gdk_window_get_cursor(win) != want)
		gdk_window_set_cursor(win, want);
	/* (where a link out of the guide goes) */
	gboolean out = to && g_str_has_prefix(to, "https://");
	g_autofree char *tip = gtk_widget_get_tooltip_text(w);
	if (g_strcmp0(tip, out ? to : NULL))
		gtk_widget_set_tooltip_text(w, out ? to : NULL);
	return r;
}

/* The next link, or the one before, from where the caret is (or from the top of what's seen). */
static gboolean next_link(GuideView *v, gboolean back)
{
	GtkTextTag *link = tag(v, "link");
	GtkTextIter it, a, z;
	if (!link)
		return FALSE;
	if (v->caret)
		gtk_text_buffer_get_iter_at_mark(buf(v), &it, gtk_text_buffer_get_insert(buf(v)));
	else
		gtk_text_buffer_get_iter_at_offset(buf(v), &it, view_place(GTK_WIDGET(v)));
	gboolean on = link_here(v, &it, &a, &z, NULL) && v->caret;
	if (on)
		it = back ? a : z;
	if (back) {
		do
			if (!gtk_text_iter_backward_char(&it))
				return FALSE;
		while (!gtk_text_iter_has_tag(&it, link));
		link_here(v, &it, &a, &z, NULL);
		it = a;
	} else if (!gtk_text_iter_has_tag(&it, link)) {
		if (!gtk_text_iter_forward_to_tag_toggle(&it, link) || !gtk_text_iter_has_tag(&it, link))
			return FALSE;
	}
	caret(v, TRUE);
	gtk_text_buffer_place_cursor(buf(v), &it);
	gtk_text_view_scroll_to_mark(GTK_TEXT_VIEW(v), gtk_text_buffer_get_insert(buf(v)), .08, FALSE, 0, 0);
	gtk_widget_queue_draw(GTK_WIDGET(v));
	return TRUE;
}

static gboolean key_press(GtkWidget *w, GdkEventKey *e)
{
	GuideView *v = (GuideView *)w;
	gboolean plain = !(e->state & (GDK_CONTROL_MASK | GDK_MOD1_MASK | GDK_MOD4_MASK | GDK_SUPER_MASK));
	GtkTextIter it;
	const char *to = NULL;
	switch (e->keyval) {
	case GDK_KEY_Tab:
	case GDK_KEY_ISO_Left_Tab:
	case GDK_KEY_KP_Tab:
		if (plain && next_link(v, e->keyval == GDK_KEY_ISO_Left_Tab || (e->state & GDK_SHIFT_MASK)))
			return TRUE;
		break;                  /* (no more links: on to the rest of the window) */
	case GDK_KEY_Return:
	case GDK_KEY_KP_Enter:
		gtk_text_buffer_get_iter_at_mark(buf(v), &it, gtk_text_buffer_get_insert(buf(v)));
		if (v->caret && link_here(v, &it, NULL, NULL, &to)) {
			g_autofree char *go = g_strdup(to);
			v->follow(go);
			return TRUE;
		}
		break;
	case GDK_KEY_space:
		if (plain) {
			GtkAdjustment *a = gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(w));
			double by = gtk_adjustment_get_page_size(a) * .9;
			gtk_adjustment_set_value(a, gtk_adjustment_get_value(a) + (e->state & GDK_SHIFT_MASK ? -by : by));
			return TRUE;
		}
		break;
	case GDK_KEY_Up: case GDK_KEY_Down: case GDK_KEY_Left: case GDK_KEY_Right:
		if (!v->caret && plain) {       /* (the caret, at the first line that's seen) */
			gtk_text_buffer_get_iter_at_offset(buf(v), &it, view_place(w));
			gtk_text_buffer_place_cursor(buf(v), &it);
			caret(v, TRUE);
			return TRUE;
		}
		break;
	}
	gboolean r = GTK_WIDGET_CLASS(guide_view_parent_class)->key_press_event(w, e);
	if (v->caret)
		gtk_widget_queue_draw(w);       /* (the ring round a link it came to, or left) */
	return r;
}

static void destroy(GtkWidget *w)
{
	GuideView *v = (GuideView *)w;
	if (v->again)
		g_source_remove(v->again);
	if (v->settling)
		g_source_remove(v->settling);
	v->again = v->settling = 0;
	GTK_WIDGET_CLASS(guide_view_parent_class)->destroy(w);
}

static void finalize(GObject *o)
{
	GuideView *v = (GuideView *)o;
	g_free(v->found);
	g_array_unref(v->at);
	g_ptr_array_unref(v->tables);
	G_OBJECT_CLASS(guide_view_parent_class)->finalize(o);
}

static void guide_view_class_init(GuideViewClass *k)
{
	GtkWidgetClass *w = GTK_WIDGET_CLASS(k);
	G_OBJECT_CLASS(k)->finalize = finalize;
	GTK_TEXT_VIEW_CLASS(k)->draw_layer = draw_layer;
	w->destroy = destroy;
	w->style_updated = style_updated;
	w->size_allocate = size_allocate;
	w->button_press_event = button_press;
	w->button_release_event = button_release;
	w->motion_notify_event = motion;
	w->key_press_event = key_press;
}

static void guide_view_init(GuideView *v)
{
	v->at = g_array_new(FALSE, FALSE, sizeof(int));
	v->tables = g_ptr_array_new();
	v->size = SIZE_NORMAL;
	GtkTextIter a;
	gtk_text_buffer_get_start_iter(buf(v), &a);
	gtk_text_buffer_create_mark(buf(v), "goal", &a, TRUE);
}

GtkWidget *view_new(void (*follow)(const char *link))
{
	GuideView *v = g_object_new(guide_view_get_type(), "editable", FALSE, "cursor-visible", FALSE, "wrap-mode", GTK_WRAP_WORD_CHAR,
				    "left-margin", EDGE, "right-margin", EDGE, "bottom-margin", 30, "accepts-tab", FALSE, NULL);
	v->follow = follow;
	gtk_widget_add_events(GTK_WIDGET(v), GDK_POINTER_MOTION_MASK);
	return GTK_WIDGET(v);
}
