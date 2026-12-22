/* SPDX-License-Identifier: GPL-2.0-or-later */
/* What a screen reader, a braille display or a dictation program sees of the editor: its text,
 * the cursor, the selection and where things are (ATK's text interface).
 *
 * ATK counts characters from the top of the file; the editor has lines and bytes. The way
 * between them is remembered for the last line asked about, so reading on from there costs
 * a line, not the file. None of this exists until something asks for it. */
#include "edit.h"

#include <gtk/gtk-a11y.h>
#include <string.h>

typedef struct { GtkWidgetAccessible parent; int line, at, total; guint serial; int caret, sel_a, sel_z; } EditAccess;
typedef struct { GtkWidgetAccessibleClass parent; } EditAccessClass;

static void text_iface(AtkTextIface *i);
GType edit_access_get_type(void);
G_DEFINE_TYPE_WITH_CODE(EditAccess, edit_access, GTK_TYPE_WIDGET_ACCESSIBLE, G_IMPLEMENT_INTERFACE(ATK_TYPE_TEXT, text_iface))
#define ACCESS(o) G_TYPE_CHECK_INSTANCE_CAST(o, edit_access_get_type(), EditAccess)

static Edit *edit_of(EditAccess *x)
{
	GtkWidget *w = gtk_accessible_get_widget(GTK_ACCESSIBLE(x));
	return w && edit_buf(LATHE_EDIT(w)) ? LATHE_EDIT(w) : NULL;
}

static int chars(const char *s, int len) { return len > 0 ? (int)g_utf8_strlen(s, len) : 0; }
static int line_chars(Buf *b, int i) { Line *l = buf_line(b, i); return chars(l->s, l->len) + (i < b->n - 1); }

/* ---- Characters from the top, and places ---- */

static void fresh(EditAccess *x, Buf *b)
{
	if (x->serial == b->serial)
		return;
	x->serial = b->serial;
	x->line = x->at = 0;
	x->total = -1;
}

static int line_start(EditAccess *x, Buf *b, int line)
{
	fresh(x, b);
	if (line < x->line - line)      /* (nearer the top) */
		x->line = x->at = 0;
	while (x->line < line)
		x->at += line_chars(b, x->line++);
	while (x->line > line)
		x->at -= line_chars(b, --x->line);
	return x->at;
}

static int offset_of(EditAccess *x, Buf *b, Pos p)
{
	return line_start(x, b, p.line) + chars(buf_line(b, p.line)->s, p.col);
}

static int total(EditAccess *x, Buf *b)
{
	fresh(x, b);
	if (x->total < 0) {
		int n = x->at;
		for (int i = x->line; i < b->n; i++)
			n += line_chars(b, i);
		x->total = n;
	}
	return x->total;
}

static Pos place_of(EditAccess *x, Buf *b, int off)
{
	int all = total(x, b);
	if (off < 0 || off >= all)
		return buf_end_pos(b);        /* (-1 is the end) */
	if (off < x->at / 2)
		x->line = x->at = 0;
	while (off < x->at)
		x->at -= line_chars(b, --x->line);
	for (int n; off >= x->at + (n = line_chars(b, x->line)); x->line++)
		x->at += n;
	Line *l = buf_line(b, x->line);
	const char *p = l->s, *end = l->s + l->len;
	for (int k = off - x->at; k > 0 && p < end; k--)
		p = g_utf8_next_char(p);
	return (Pos){x->line, (int)(MIN(p, end) - l->s)};
}

/* ---- The text ---- */

static char *get_text(AtkText *t, int a, int z)
{
	EditAccess *x = ACCESS(t);
	Edit *e = edit_of(x);
	if (!e)
		return NULL;
	Buf *b = edit_buf(e);
	Pos pa = place_of(x, b, MAX(a, 0)), pz = place_of(x, b, z);
	return pos_cmp(pa, pz) < 0 ? buf_range(b, pa, pz, NULL) : g_strdup("");
}

static int get_count(AtkText *t)
{
	Edit *e = edit_of(ACCESS(t));
	return e ? total(ACCESS(t), edit_buf(e)) : 0;
}

static gunichar get_char(AtkText *t, int off)
{
	EditAccess *x = ACCESS(t);
	Edit *e = edit_of(x);
	if (!e || off < 0 || off >= total(x, edit_buf(e)))
		return 0;
	Pos p = place_of(x, edit_buf(e), off);
	Line *l = buf_line(edit_buf(e), p.line);
	return p.col < l->len ? g_utf8_get_char(l->s + p.col) : '\n';
}

static gboolean wordy(const char *p) { gunichar c = g_utf8_get_char(p); return c == '_' || g_unichar_isalnum(c); }

/* The piece round p: a character, a word (up to the next one's start, or its own end) or a line */
static void piece(Buf *b, Pos p, AtkTextBoundary how, Pos *a, Pos *z)
{
	Line *l = buf_line(b, p.line);
	const char *s = l->s, *end = s + l->len, *q = s + p.col;
	*a = *z = p;
	Pos next = p.line < b->n - 1 ? (Pos){p.line + 1, 0} : (Pos){p.line, l->len};
	if (how == ATK_TEXT_BOUNDARY_CHAR) {
		*z = q < end ? (Pos){p.line, (int)(g_utf8_next_char(q) - s)} : next;
	} else if (how == ATK_TEXT_BOUNDARY_WORD_START || how == ATK_TEXT_BOUNDARY_WORD_END) {
		/* the starts (or ends) of words on this line, and the line's own two ends */
		gboolean ends = how == ATK_TEXT_BOUNDARY_WORD_END, was = FALSE;
		a->col = 0;
		*z = next;
		for (const char *c = s; c <= end; c = c < end ? g_utf8_next_char(c) : c + 1) {
			gboolean in = c < end && wordy(c);
			if (in != was && in != ends) {
				if (c <= q) {
					a->col = (int)(c - s);
				} else {
					*z = (Pos){p.line, (int)(c - s)};
					break;
				}
			}
			was = in;
		}
	} else {
		a->col = 0;
		*z = next;
		if (how == ATK_TEXT_BOUNDARY_LINE_END) {        /* (from the end of the line before) */
			if (q == end && p.line < b->n - 1) {
				*a = p;
				*z = (Pos){p.line + 1, buf_line(b, p.line + 1)->len};
			} else {
				if (p.line)
					*a = (Pos){p.line - 1, buf_line(b, p.line - 1)->len};
				*z = (Pos){p.line, l->len};
			}
		}
	}
}

/* which: -1 the piece before, 0 the one at the offset, 1 the one after */
static char *get_piece(AtkText *t, int off, AtkTextBoundary how, int which, int *start, int *end)
{
	EditAccess *x = ACCESS(t);
	Edit *e = edit_of(x);
	*start = *end = 0;
	if (!e)
		return NULL;
	Buf *b = edit_buf(e);
	if (off < -1 || off > total(x, b))
		return NULL;
	if (off == -1)
		off = total(x, b);
	Pos a, z;
	piece(b, place_of(x, b, off), how, &a, &z);
	int oa = offset_of(x, b, a), oz = offset_of(x, b, z);
	if (which) {
		if (which < 0 ? !oa : oz >= total(x, b)) {
			*start = *end = which < 0 ? 0 : oz;
			return g_strdup("");
		}
		piece(b, place_of(x, b, which < 0 ? oa - 1 : oz), how, &a, &z);
		oa = offset_of(x, b, a);
		oz = offset_of(x, b, z);
	}
	*start = oa;
	*end = oz;
	return buf_range(b, a, z, NULL);
}

static char *get_at(AtkText *t, int off, AtkTextBoundary how, int *a, int *z) { return get_piece(t, off, how, 0, a, z); }
static char *get_before(AtkText *t, int off, AtkTextBoundary how, int *a, int *z) { return get_piece(t, off, how, -1, a, z); }
static char *get_after(AtkText *t, int off, AtkTextBoundary how, int *a, int *z) { return get_piece(t, off, how, 1, a, z); }

static char *get_string(AtkText *t, int off, AtkTextGranularity g, int *a, int *z)
{
	return get_piece(t, off, g == ATK_TEXT_GRANULARITY_CHAR ? ATK_TEXT_BOUNDARY_CHAR :
		g == ATK_TEXT_GRANULARITY_WORD ? ATK_TEXT_BOUNDARY_WORD_START : ATK_TEXT_BOUNDARY_LINE_START, 0, a, z);
}

/* ---- The cursor and the selection (the one last placed, when there are several) ---- */

static int get_caret(AtkText *t)
{
	EditAccess *x = ACCESS(t);
	Edit *e = edit_of(x);
	return e ? offset_of(x, edit_buf(e), edit_cursor(e).at) : 0;
}

static gboolean select_range(AtkText *t, int a, int z)
{
	EditAccess *x = ACCESS(t);
	Edit *e = edit_of(x);
	if (!e || a < 0 || z < 0 || MAX(a, z) > total(x, edit_buf(e)))
		return FALSE;
	Pos pa = place_of(x, edit_buf(e), a);
	edit_select(e, pa, place_of(x, edit_buf(e), z));
	return TRUE;
}

static gboolean set_caret(AtkText *t, int off) { return select_range(t, off, off); }

static int get_n_sel(AtkText *t)
{
	Edit *e = edit_of(ACCESS(t));
	if (!e)
		return 0;
	Caret c = edit_cursor(e);
	return pos_cmp(c.at, c.anchor) != 0;
}

static char *get_sel(AtkText *t, int n, int *a, int *z)
{
	EditAccess *x = ACCESS(t);
	*a = *z = 0;
	if (n || !get_n_sel(t))
		return NULL;
	Edit *e = edit_of(x);
	Caret c = edit_cursor(e);
	*a = offset_of(x, edit_buf(e), pos_min(c.at, c.anchor));
	*z = offset_of(x, edit_buf(e), pos_max(c.at, c.anchor));
	return edit_selection(e);
}

static gboolean add_sel(AtkText *t, int a, int z) { return !get_n_sel(t) && select_range(t, a, z); }
static gboolean remove_sel(AtkText *t, int n) { return !n && get_n_sel(t) && set_caret(t, get_caret(t)); }
static gboolean set_sel(AtkText *t, int n, int a, int z) { return !n && select_range(t, a, z); }

/* ---- Where it is on the screen ---- */

static void origin(Edit *e, AtkCoordType how, int *x, int *y)
{
	GdkWindow *w = gtk_widget_get_window(GTK_WIDGET(e));
	*x = *y = 0;
	if (!w)
		return;
	gdk_window_get_origin(w, x, y);
	if (how == ATK_XY_WINDOW) {
		int tx, ty;
		gdk_window_get_origin(gdk_window_get_toplevel(w), &tx, &ty);
		*x -= tx;
		*y -= ty;
	}
}

static void get_extents(AtkText *t, int off, int *x, int *y, int *w, int *h, AtkCoordType how)
{
	EditAccess *me = ACCESS(t);
	Edit *e = edit_of(me);
	*x = *y = *w = *h = 0;
	if (!e || !gtk_widget_get_realized(GTK_WIDGET(e)))
		return;
	GdkRectangle r;
	int ox, oy;
	edit_rect_at(e, place_of(me, edit_buf(e), off), &r);
	origin(e, how, &ox, &oy);
	*x = ox + r.x;
	*y = oy + r.y;
	*w = r.width;
	*h = r.height;
}

static int get_offset_at(AtkText *t, int x, int y, AtkCoordType how)
{
	EditAccess *me = ACCESS(t);
	Edit *e = edit_of(me);
	if (!e || !gtk_widget_get_realized(GTK_WIDGET(e)))
		return -1;
	int ox, oy;
	origin(e, how, &ox, &oy);
	return offset_of(me, edit_buf(e), edit_pos_at(e, x - ox, y - oy));
}

static void text_iface(AtkTextIface *i)
{
	i->get_text = get_text;
	i->get_character_count = get_count;
	i->get_character_at_offset = get_char;
	i->get_text_at_offset = get_at;
	i->get_text_before_offset = get_before;
	i->get_text_after_offset = get_after;
	i->get_string_at_offset = get_string;
	i->get_caret_offset = get_caret;
	i->set_caret_offset = set_caret;
	i->get_n_selections = get_n_sel;
	i->get_selection = get_sel;
	i->add_selection = add_sel;
	i->remove_selection = remove_sel;
	i->set_selection = set_sel;
	i->get_character_extents = get_extents;
	i->get_offset_at_point = get_offset_at;
}

/* ---- Telling of changes (edit.c calls these once there's an EditAccess) ---- */

void edit_access_changed(AtkObject *o, Pos a, const char *gone, int gone_len, const char *text, int len)
{
	EditAccess *x = ACCESS(o);
	Edit *e = edit_of(x);
	if (!e)
		return;
	Buf *b = edit_buf(e);
	int was = chars(gone, gone_len), now = chars(text, len);
	/* the lines above the change are as they were, so what's known of them still holds */
	if (x->line > a.line || x->serial + 1 != b->serial)
		x->line = x->at = 0;
	x->total = x->serial + 1 == b->serial && x->total >= 0 ? x->total - was + now : -1;
	x->serial = b->serial;
	int off = offset_of(x, b, a);
	if (was) {
		g_autofree char *s = g_strndup(gone, (gsize)gone_len);
		g_signal_emit_by_name(o, "text-remove", off, was, s);
	}
	if (now) {
		g_autofree char *s = g_strndup(text, (gsize)len);
		g_signal_emit_by_name(o, "text-insert", off, now, s);
	}
}

void edit_access_moved(AtkObject *o)
{
	EditAccess *x = ACCESS(o);
	Edit *e = edit_of(x);
	if (!e)
		return;
	Caret c = edit_cursor(e);
	int at = offset_of(x, edit_buf(e), c.at), other = offset_of(x, edit_buf(e), c.anchor), a = MIN(at, other), z = MAX(at, other);
	if (a == z)
		a = z = -1;
	gboolean sel = a != x->sel_a || z != x->sel_z;
	x->sel_a = a;
	x->sel_z = z;
	if (at != x->caret) {
		x->caret = at;
		g_signal_emit_by_name(o, "text-caret-moved", at);
	}
	if (sel)
		g_signal_emit_by_name(o, "text-selection-changed");
}

static AtkStateSet *ref_states(AtkObject *o)
{
	AtkStateSet *s = ATK_OBJECT_CLASS(edit_access_parent_class)->ref_state_set(o);
	Edit *e = edit_of(ACCESS(o));
	if (e) {
		atk_state_set_add_state(s, ATK_STATE_MULTI_LINE);
		atk_state_set_add_state(s, ATK_STATE_SELECTABLE_TEXT);
		atk_state_set_add_state(s, edit_buf(e)->readonly ? ATK_STATE_READ_ONLY : ATK_STATE_EDITABLE);
	}
	return s;
}

static void initialize(AtkObject *o, gpointer data)
{
	ATK_OBJECT_CLASS(edit_access_parent_class)->initialize(o, data);
	atk_object_set_role(o, ATK_ROLE_TEXT);
	EditAccess *x = ACCESS(o);
	x->total = x->caret = x->sel_a = x->sel_z = -1;
	x->serial = edit_buf(LATHE_EDIT(data)) ? edit_buf(LATHE_EDIT(data))->serial : 0;
	edit_set_access(LATHE_EDIT(data), o);
}

static void edit_access_class_init(EditAccessClass *k)
{
	ATK_OBJECT_CLASS(k)->initialize = initialize;
	ATK_OBJECT_CLASS(k)->ref_state_set = ref_states;
}

static void edit_access_init(EditAccess *x) { (void)x; }
