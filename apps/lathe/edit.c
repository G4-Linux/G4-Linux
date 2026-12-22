/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The editor widget (edit.h).
 *
 * GtkTextView measures and lays out every line of a file, and restyles through tags; on a
 * 50,000-line file that is seconds of a G4's time, and so is each long jump. Here a line's
 * place is its number times the line height, a character's is its column times the width
 * of one, and nothing is worked out for a line that isn't on screen but the highlighter's
 * state (syntax.h). Folding is a short list of hidden runs. Characters the font hasn't got
 * (and only those) go through Pango. */
#include "edit.h"

#include <math.h>
#include <string.h>

#define PAD 6                   /* between the gutter and the text */
#define STATES_NOW 6000         /* lines whose state is worked out while drawing; past that, in idle time */
#define MAX_CURSORS 2000
#define CARET_FOR 10            /* seconds the caret blinks after a key, then stays lit: no wake-ups after */

typedef struct { int a, z; } Fold;      /* line a shows, a+1..z don't */
typedef struct { int line, extra, before; } Wrap;       /* a line that takes 1 + extra rows; `before`: the extras above it */
typedef struct { int col, cell; } Brk;  /* where a row of a wrapped line starts */

struct _Edit {
	GtkWidget parent;
	Buf *b;
	GtkAdjustment *adj[2];          /* across, down */
	guint policy[2];
	int x, y;                       /* the scrolled offset, whole pixels */
	GArray *cur;                    /* of Caret, in order; never empty */
	int main;                       /* the one last placed */
	GArray *folds;
	/* soft wrap: only the lines that don't fit are listed, and none that a fold hides */
	GArray *wraps;
	int top;                        /* (while the font changes: the line at the top) */
	int room;                       /* cells across; 0: lines aren't wrapped */
	guint wrapped;                  /* the text's serial the list goes with */
	int indent;
	int gw;                         /* the gutter's width */
	int later, later_top;           /* a place to scroll to once there's a size: 1 in sight, 2 in the middle */
	const Find *find;
	GArray *problems, *diff, *changes;
	GtkIMContext *im;
	guint blink, idle, drag_timer;
	gboolean lit;
	gint64 blink_until;
	int drag;                       /* 1 letters, 2 words, 3 lines */
	Pos drag_a, drag_z;             /* the word or line the drag began on */
	double mx, my;
	Pos pair[2];                    /* the brackets marked */
	gboolean paired;
	gboolean moving;                /* changing text ourselves: "moved" is told once, after */
	int shown_line;                 /* the line drawn as the current one */
	AtkObject *access;              /* once something has asked for it (access.c); not ours to free */
};

enum { MOVED, TYPED, DEFINITION, CONTEXT, N_SIGNALS };
static guint signals[N_SIGNALS];
enum { P_0, P_HADJ, P_VADJ, P_HPOL, P_VPOL };

static void edit_scrollable(GtkScrollableInterface *i) { (void)i; }
G_DEFINE_TYPE_WITH_CODE(Edit, edit, GTK_TYPE_WIDGET, G_IMPLEMENT_INTERFACE(GTK_TYPE_SCROLLABLE, edit_scrollable))

EditLook edit_look = {NULL, 12, 4, TRUE, TRUE, TRUE, FALSE, TRUE};
guint edit_frames, edit_lines_drawn;
static GSList *all;             /* every Edit */

/* ---- The font: one for all ---- */

static struct {
	PangoFontDescription *desc;
	cairo_scaled_font_t *font[2];   /* plain, bold */
	guint32 ascii[2][128];
	GHashTable *others[2];          /* gunichar -> glyph + 1; 1: the font hasn't it */
	int cw, lh, ascent;
	double dpi;
} F;

static void font_drop(void)
{
	for (int k = 0; k < 2; k++) {
		if (F.font[k])
			cairo_scaled_font_destroy(F.font[k]);
		if (F.others[k])
			g_hash_table_destroy(F.others[k]);
		F.font[k] = NULL;
		F.others[k] = NULL;
	}
	if (F.desc)
		pango_font_description_free(F.desc);
	F.desc = NULL;
}

static guint32 glyph_of(int bold, gunichar c)
{
	char s[8];
	int n = g_unichar_to_utf8(c, s), k = 0;
	cairo_glyph_t *g = NULL;
	guint32 out = 0;
	if (cairo_scaled_font_text_to_glyphs(F.font[bold], 0, 0, s, n, &g, &k, NULL, NULL, NULL) == CAIRO_STATUS_SUCCESS && k == 1)
		out = (guint32)g[0].index;
	cairo_glyph_free(g);
	return out;
}

static void font_need(GtkWidget *w)
{
	if (F.font[0])
		return;
	F.desc = pango_font_description_new();
	g_autofree char *family = g_strconcat(edit_look.font && *edit_look.font ? edit_look.font : "JetBrains Mono", ",monospace", NULL);
	pango_font_description_set_family(F.desc, family);
	pango_font_description_set_size(F.desc, edit_look.size * PANGO_SCALE);
	PangoContext *pc = gtk_widget_get_pango_context(w);
	F.dpi = pango_cairo_context_get_resolution(pc);
	for (int k = 0; k < 2; k++) {
		PangoFontDescription *d = pango_font_description_copy(F.desc);
		if (k)
			pango_font_description_set_weight(d, PANGO_WEIGHT_BOLD);
		PangoFont *f = pango_context_load_font(pc, d);
		F.font[k] = cairo_scaled_font_reference(pango_cairo_font_get_scaled_font(PANGO_CAIRO_FONT(f)));
		if (!k) {
			PangoFontMetrics *m = pango_font_get_metrics(f, NULL);
			F.cw = MAX(1, PANGO_PIXELS(pango_font_metrics_get_approximate_digit_width(m)));
			F.ascent = PANGO_PIXELS_CEIL(pango_font_metrics_get_ascent(m));
			F.lh = F.ascent + PANGO_PIXELS_CEIL(pango_font_metrics_get_descent(m));
			pango_font_metrics_unref(m);
		}
		g_object_unref(f);
		pango_font_description_free(d);
		F.others[k] = g_hash_table_new(NULL, NULL);
		for (gunichar c = 33; c < 127; c++)
			F.ascii[k][c] = glyph_of(k, c);
	}
}

/* ---- Colours: the theme's, and the code's own in Light and Dark (as Text's) ---- */

typedef struct { double r, g, b; gboolean bold; } Ink;

static struct {
	gboolean ready, dark;
	Ink style[S_COUNT];
	GdkRGBA bg, line, sel, sel_away, gutter, gutter_on, find, pair, fold, caret, add, del, hunk, change[3], problem[3];
} C;

static const struct { const char *light, *dark; gboolean bold; } inks[S_COUNT] = {
	[S_TEXT] = {"#1d1d1f", "#e5e5e7", 0}, [S_KEYWORD] = {"#9b2393", "#ff7ab2", 1}, [S_TYPE] = {"#5c2699", "#6bdfff", 0},
	[S_BUILTIN] = {"#5c2699", "#b281eb", 0}, [S_STRING] = {"#c41a16", "#fc6a5d", 0}, [S_ESCAPE] = {"#5c2699", "#b98cf0", 0},
	[S_NUMBER] = {"#1c00cf", "#d0bf69", 0}, [S_COMMENT] = {"#4f7a4a", "#7f8c98", 0}, [S_PREPROC] = {"#643820", "#fd8f3f", 0},
	[S_FUNCTION] = {"#1f6a72", "#67b7a4", 0}, [S_VARIABLE] = {"#1f6a72", "#67b7a4", 0}, [S_TAG] = {"#9b2393", "#ff7ab2", 0},
	[S_ATTR] = {"#643820", "#fd8f3f", 0}, [S_HEADING] = {"#1f6a72", "#6bdfff", 1}, [S_EMPH] = {"#643820", "#fd8f3f", 0},
	[S_STRONG] = {"#1d1d1f", "#ffffff", 1}, [S_CODE] = {"#c41a16", "#fc6a5d", 0}, [S_LINK] = {"#1f6a72", "#6bdfff", 0},
	[S_ADDED] = {"#2d7d1f", "#7ac77a", 0}, [S_REMOVED] = {"#c41a16", "#fc6a5d", 0}, [S_HUNK] = {"#5c2699", "#b98cf0", 1},
};

static GdkRGBA named(GtkStyleContext *c, const char *name, const char *dflt)
{
	GdkRGBA v;
	if (!gtk_style_context_lookup_color(c, name, &v))
		gdk_rgba_parse(&v, dflt);
	return v;
}

static GdkRGBA pick(const char *light, const char *dark)
{
	GdkRGBA v;
	gdk_rgba_parse(&v, C.dark ? dark : light);
	return v;
}

static GdkRGBA mixed(GdkRGBA a, GdkRGBA b, double k)
{
	return (GdkRGBA){a.red + (b.red - a.red) * k, a.green + (b.green - a.green) * k, a.blue + (b.blue - a.blue) * k, 1};
}

static void colours_need(GtkWidget *w)
{
	if (C.ready)
		return;
	C.ready = TRUE;
	GtkStyleContext *c = gtk_widget_get_style_context(w);
	C.bg = named(c, "g4_content", "#ffffff");
	C.dark = C.bg.red + C.bg.green + C.bg.blue < 1.5;
	GdkRGBA accent = named(c, "g4_accent", "#0071eb");
	for (int i = 0; i < S_COUNT; i++) {
		GdkRGBA v = pick(inks[i].light, inks[i].dark);
		C.style[i] = (Ink){v.red, v.green, v.blue, inks[i].bold};
	}
	C.line = pick("#f1f4f9", "#29292d");
	C.sel = mixed(C.bg, accent, C.dark ? .42 : .28);
	C.sel_away = named(c, "g4_unfocused_selection", "#dcdcdf");
	C.gutter = named(c, "g4_text_tertiary", "#a5a5aa");
	C.gutter_on = named(c, "g4_text_secondary", "#6e6e73");
	C.find = pick("#fde66c", "#6b5a10");
	C.pair = pick("#d5dbe4", "#55565c");
	C.fold = pick("#e4e6ec", "#46464c");
	C.caret = accent;
	C.add = pick("#e2f5df", "#1e3a22");
	C.del = pick("#fde6e4", "#472524");
	C.hunk = pick("#eceaf6", "#2d2b3a");
	C.change[0] = pick("#5bb450", "#5aa352");
	C.change[1] = pick("#e3a21a", "#c8922a");
	C.change[2] = pick("#e0524a", "#e0615a");
	C.problem[0] = named(c, "g4_destructive", "#d9251c");
	C.problem[1] = pick("#d98e04", "#e5a93b");
	C.problem[2] = accent;
}

gboolean edit_dark(void) { return C.dark; }

static inline void ink(cairo_t *cr, const GdkRGBA *c) { cairo_set_source_rgb(cr, c->red, c->green, c->blue); }

/* ---- Where things are ---- */

static inline Caret *nth(Edit *e, int i) { return &g_array_index(e->cur, Caret, i); }
static inline Caret *cur_main(Edit *e) { return nth(e, CLAMP(e->main, 0, (int)e->cur->len - 1)); }
static inline Pos cur_a(const Caret *c) { return pos_min(c->at, c->anchor); }
static inline Pos cur_z(const Caret *c) { return pos_max(c->at, c->anchor); }
static inline gboolean has_sel(const Caret *c) { return pos_cmp(c->at, c->anchor) != 0; }
static inline Fold *fold_nth(Edit *e, guint i) { return &g_array_index(e->folds, Fold, i); }

static int fold_row(Edit *e, int line)          /* its row if none were wrapped */
{
	int hidden = 0, upto = -1;
	for (guint i = 0; i < e->folds->len; i++) {
		Fold *f = fold_nth(e, i);
		if (f->a <= upto)       /* (inside one already counted) */
			continue;
		if (f->a >= line)
			break;
		if (line <= f->z)
			return f->a - hidden;
		hidden += f->z - f->a;
		upto = f->z;
	}
	return line - hidden;
}

static int fold_line(Edit *e, int row)
{
	int upto = -1;
	for (guint i = 0; i < e->folds->len; i++) {
		Fold *f = fold_nth(e, i);
		if (f->a <= upto)
			continue;
		if (row <= f->a)
			break;
		row += f->z - f->a;
		upto = f->z;
	}
	return row;
}

/* The fold line a begins, if it's folded */
static Fold *fold_at(Edit *e, int a)
{
	for (guint i = 0; i < e->folds->len; i++)
		if (fold_nth(e, i)->a == a)
			return fold_nth(e, i);
	return NULL;
}

/* How many cells a character takes: wide ones (Chinese, emoji) two, marks none */
static inline int cells_of(gunichar c)
{
	if (c < 0x300)
		return 1;
	return g_unichar_iszerowidth(c) ? 0 : g_unichar_iswide(c) ? 2 : 1;
}

static int cell_at(const Line *l, int col)
{
	int x = 0, tab = edit_look.tab;
	for (int i = 0; i < col && i < l->len;) {
		guchar c = (guchar)l->s[i];
		if (c == '\t') {
			x += tab - x % tab;
			i++;
		} else if (c < 0x80) {
			x++;
			i++;
		} else {
			x += cells_of(g_utf8_get_char(l->s + i));
			i = (int)(g_utf8_next_char(l->s + i) - l->s);
		}
	}
	return x;
}

/* The column nearest to a place across, in cells */
static int col_at(const Line *l, double cell)
{
	int x = 0, tab = edit_look.tab, i = 0;
	while (i < l->len) {
		guchar c = (guchar)l->s[i];
		int w = c == '\t' ? tab - x % tab : c < 0x80 ? 1 : cells_of(g_utf8_get_char(l->s + i));
		if (cell < x + w / 2.0)
			break;
		x += w;
		i = c < 0x80 ? i + 1 : (int)(g_utf8_next_char(l->s + i) - l->s);
	}
	while (i < l->len && (guchar)l->s[i] >= 0x80 && !cells_of(g_utf8_get_char(l->s + i)))
		i = (int)(g_utf8_next_char(l->s + i) - l->s);
	return i;
}

/* ---- Soft wrap: a line too long for the window goes on below, set in under its own start ---- */

/* Where the rows of a line start (one entry if it fits), and how far in the later ones are.
 * The last line asked about is kept: drawing and moving ask again and again. */
static struct { const Edit *e; const char *s; int line, len, room, tab, hang; guint serial; GArray *v; } B;

static const Brk *breaks(Edit *e, int line, int *n, int *hang)
{
	Line *l = buf_line(e->b, line);
	if (!B.v)
		B.v = g_array_new(FALSE, FALSE, sizeof(Brk));
	if (B.e != e || B.line != line || B.serial != e->b->serial || B.room != e->room || B.tab != edit_look.tab || B.s != l->s || B.len != l->len) {
		int tab = edit_look.tab, room = e->room, x = 0, in = 0;
		B.e = e;
		B.s = l->s;
		B.len = l->len;
		B.line = line;
		B.serial = e->b->serial;
		B.room = room;
		B.tab = tab;
		g_array_set_size(B.v, 0);
		Brk at = {0, 0}, can = {0, 0};
		g_array_append_val(B.v, at);
		for (; in < l->len && (l->s[in] == ' ' || l->s[in] == '\t'); in++)
			x += l->s[in] == '\t' ? tab - x % tab : 1;
		B.hang = MIN(x + 2, room / 2);
		x = 0;
		for (int i = 0; room && i < l->len;) {
			guchar c = (guchar)l->s[i];
			gboolean blank = c == ' ' || c == '\t';
			int w = c == '\t' ? tab - x % tab : c < 0x80 ? 1 : cells_of(g_utf8_get_char(l->s + i));
			if (!blank && x + w - at.cell > room - (B.v->len > 1 ? B.hang : 0) && i > at.col) {     /* (blanks may run over the edge) */
				at = can.col > at.col ? can : (Brk){i, x};
				g_array_append_val(B.v, at);
				continue;
			}
			x += w;
			i = c < 0x80 ? i + 1 : (int)(g_utf8_next_char(l->s + i) - l->s);
			if (blank && i > in)
				can = (Brk){i, x};
		}
	}
	*n = (int)B.v->len;
	*hang = B.hang;
	return &g_array_index(B.v, Brk, 0);
}

/* The rows a line needs over its first; most are seen to fit without counting */
static int extra_of(Edit *e, int line)
{
	Line *l = buf_line(e->b, line);
	if (l->len <= e->room) {
		int tabs = 0;
		for (int i = 0; i < l->len; i++)
			tabs += l->s[i] == '\t';
		if (l->len + tabs * (edit_look.tab - 1) <= e->room)
			return 0;
	}
	int n, hang;
	breaks(e, line, &n, &hang);
	return n - 1;
}

static void wrap_sums(Edit *e)
{
	int sum = 0;
	for (guint i = 0; i < e->wraps->len; i++) {
		Wrap *w = &g_array_index(e->wraps, Wrap, i);
		w->before = sum;
		sum += w->extra;
	}
}

static void wrap_add(Edit *e, GArray *to, int a, int z)
{
	for (int row = fold_row(e, a), i = a; i <= z; i++) {
		if (e->folds->len) {            /* (over what's folded) */
			if (i > a && fold_row(e, i) == row)
				continue;
			row = fold_row(e, i);
		}
		Wrap w = {i, extra_of(e, i), 0};
		if (w.extra)
			g_array_append_val(to, w);
	}
}

static void wrap_need(Edit *e)
{
	if (!e->room || e->wrapped == e->b->serial)
		return;
	e->wrapped = e->b->serial;
	g_array_set_size(e->wraps, 0);
	wrap_add(e, e->wraps, 0, e->b->n - 1);
	wrap_sums(e);
}

static void wrap_again(Edit *e) { e->wrapped = e->b ? e->b->serial - 1 : 0; }

/* The first entry for this line or a later one */
static guint wrap_from(Edit *e, int line)
{
	guint lo = 0, hi = e->wraps->len;
	while (lo < hi) {
		guint m = (lo + hi) / 2;
		if (g_array_index(e->wraps, Wrap, m).line < line)
			lo = m + 1;
		else
			hi = m;
	}
	return lo;
}

/* The lines a..old became a..now */
static void wrap_changed(Edit *e, int a, int old, int now)
{
	if (!e->room)
		return;
	if (e->wrapped + 1 != e->b->serial || e->folds->len) {
		wrap_again(e);
		return;
	}
	e->wrapped = e->b->serial;
	guint i = wrap_from(e, a), k = wrap_from(e, old + 1);
	if (k > i)
		g_array_remove_range(e->wraps, i, k - i);
	for (guint j = i; now != old && j < e->wraps->len; j++)
		g_array_index(e->wraps, Wrap, j).line += now - old;
	g_autoptr(GArray) in = g_array_new(FALSE, FALSE, sizeof(Wrap));
	wrap_add(e, in, a, now);
	if (in->len)
		g_array_insert_vals(e->wraps, i, in->data, in->len);
	wrap_sums(e);
}

/* ---- Rows on the screen ---- */

/* The (first) row of a line */
static int row_of(Edit *e, int line)
{
	int row = fold_row(e, line);
	wrap_need(e);
	if (!e->room || !e->wraps->len)
		return row;
	guint i = wrap_from(e, line);
	if (i < e->wraps->len)
		return row + g_array_index(e->wraps, Wrap, i).before;
	Wrap *w = &g_array_index(e->wraps, Wrap, e->wraps->len - 1);
	return row + w->before + w->extra;
}

/* How many rows it takes */
static int rows_in(Edit *e, int line)
{
	wrap_need(e);
	if (!e->room)
		return 1;
	guint i = wrap_from(e, line);
	return i < e->wraps->len && g_array_index(e->wraps, Wrap, i).line == line ? 1 + g_array_index(e->wraps, Wrap, i).extra : 1;
}

/* The line a row is of */
static int line_of(Edit *e, int row)
{
	wrap_need(e);
	if (!e->room || !e->wraps->len)
		return fold_line(e, row);
	guint lo = 0, hi = e->wraps->len;       /* the last wrapped line that starts at or above it */
	while (lo < hi) {
		guint m = (lo + hi) / 2;
		Wrap *w = &g_array_index(e->wraps, Wrap, m);
		if (fold_row(e, w->line) + w->before <= row)
			lo = m + 1;
		else
			hi = m;
	}
	if (!lo)
		return fold_line(e, row);
	Wrap *w = &g_array_index(e->wraps, Wrap, lo - 1);
	int in = row - fold_row(e, w->line) - w->before;
	return in <= w->extra ? w->line : fold_line(e, row - w->before - w->extra);
}

static int n_rows(Edit *e) { return row_of(e, e->b->n - 1) + rows_in(e, e->b->n - 1); }

/* A place's cell across, and which of its line's rows it's on */
static int cell_in(Edit *e, Pos p, int *sub)
{
	int x = cell_at(buf_line(e->b, p.line), p.col), k = 0;
	if (rows_in(e, p.line) > 1) {
		int n, hang;
		const Brk *v = breaks(e, p.line, &n, &hang);
		while (k + 1 < n && v[k + 1].col <= p.col)
			k++;
		if (k)
			x += hang - v[k].cell;
	}
	if (e->room)
		x = MIN(x, e->room);            /* (blanks run over the edge) */
	if (sub)
		*sub = k;
	return x;
}

static int row_at(Edit *e, Pos p)
{
	int k;
	cell_in(e, p, &k);
	return row_of(e, p.line) + k;
}

/* The place nearest to a cell on a row */
static Pos pos_on(Edit *e, int row, double cell)
{
	int line = MIN(line_of(e, row), e->b->n - 1);
	Line *l = buf_line(e->b, line);
	if (rows_in(e, line) == 1)
		return (Pos){line, col_at(l, cell)};
	int n, hang, k = row - row_of(e, line);
	const Brk *v = breaks(e, line, &n, &hang);
	k = CLAMP(k, 0, n - 1);
	int col = MAX(v[k].col, col_at(l, MAX(0, cell - (k ? hang : 0)) + v[k].cell));
	if (k + 1 < n && col >= v[k + 1].col)   /* (that's the next row's start) */
		col = (int)(g_utf8_prev_char(l->s + v[k + 1].col) - l->s);
	return (Pos){line, col};
}

static int height(Edit *e) { return gtk_widget_get_allocated_height(GTK_WIDGET(e)); }
static int width(Edit *e) { return gtk_widget_get_allocated_width(GTK_WIDGET(e)); }

static Pos pos_at(Edit *e, double x, double y)
{
	int row = (int)floor((y + e->y) / F.lh);
	if (row < 0)
		return (Pos){0, 0};
	if (row >= n_rows(e))
		return buf_end_pos(e->b);
	return pos_on(e, row, (x + e->x - e->gw - PAD) / F.cw);
}

Pos edit_pos_at(Edit *e, double x, double y) { font_need(GTK_WIDGET(e)); return pos_at(e, x, y); }
void edit_set_access(Edit *e, AtkObject *o) { e->access = o; }

gboolean edit_rect_at(Edit *e, Pos p, GdkRectangle *r)
{
	font_need(GTK_WIDGET(e));
	p = buf_clamp(e->b, p);
	int sub, x = cell_in(e, p, &sub);
	r->x = e->gw + PAD + x * F.cw - e->x;
	r->y = (row_of(e, p.line) + sub) * F.lh - e->y;
	r->width = F.cw;
	r->height = F.lh;
	return r->y + r->height > 0 && r->y < height(e) && r->x >= e->gw;
}

static void redraw_lines(Edit *e, int a, int z)
{
	int y = row_of(e, a) * F.lh - e->y, y2 = z >= e->b->n - 1 ? height(e) : (row_of(e, z) + rows_in(e, z)) * F.lh - e->y;
	y = MAX(y, 0);
	y2 = MIN(y2, height(e));
	if (y2 > y)
		gtk_widget_queue_draw_area(GTK_WIDGET(e), 0, y, width(e), y2 - y);
}

static int gutter_width(Edit *e)
{
	int digits = 1;
	for (int n = e->b->n; n >= 10; n /= 10)
		digits++;
	digits = MAX(digits, 3);
	if (e->diff)
		return (digits * 2 + 1) * F.cw + 14;
	return (edit_look.numbers ? digits * F.cw + 8 : 4) + (edit_look.folding ? 14 : 6);
}

/* ---- Scrolling ---- */

static void adjust(Edit *e)
{
	if (!e->b || !e->adj[0] || !e->adj[1] || !F.lh)
		return;
	e->gw = gutter_width(e);
	int w = width(e), h = height(e), room = edit_look.wrap && w >= 50 ? MAX(20, (w - e->gw - PAD) / F.cw - 1) : 0;
	if (room != e->room) {          /* the same line stays at the top */
		int top = e->y > 0 ? edit_top(e) : 0, was = e->room;
		e->room = room;
		wrap_again(e);
		if (top && (was || edit_look.wrap)) {
			e->y = row_of(e, top) * F.lh;
			gtk_adjustment_set_upper(e->adj[1], MAX(gtk_adjustment_get_upper(e->adj[1]), (double)n_rows(e) * F.lh + h));
			gtk_adjustment_set_value(e->adj[1], e->y);
		}
		gtk_widget_queue_draw(GTK_WIDGET(e));
	}
	/* room for the longest line, and to bring the last line up from the bottom */
	double W = room ? w : MAX(w, e->gw + PAD + (double)(MIN(e->b->longest, 100000) + 4) * F.cw);
	double H = MAX(h, (double)n_rows(e) * F.lh + MAX(0, h - 6 * F.lh));
	if (n_rows(e) * F.lh <= h)
		H = h;
	gtk_adjustment_configure(e->adj[0], CLAMP(gtk_adjustment_get_value(e->adj[0]), 0, W - w), 0, W, F.cw * 4, w * .9, w);
	gtk_adjustment_configure(e->adj[1], CLAMP(gtk_adjustment_get_value(e->adj[1]), 0, H - h), 0, H, F.lh * 3, MAX(h - 2 * F.lh, F.lh), h);
}

static void on_scrolled(GtkAdjustment *a, Edit *e)
{
	(void)a;
	int x = (int)lrint(gtk_adjustment_get_value(e->adj[0])), y = (int)lrint(gtk_adjustment_get_value(e->adj[1]));
	int dy = e->y - y;
	gboolean across = x != e->x;
	if (!dy && !across)
		return;
	e->x = x;
	e->y = y;
	GdkWindow *w = gtk_widget_get_window(GTK_WIDGET(e));
	if (!w)
		return;
	if (across || ABS(dy) >= height(e))
		gtk_widget_queue_draw(GTK_WIDGET(e));
	else
		gdk_window_scroll(w, 0, dy);    /* what stays is copied; the strip that comes is drawn */
}

static void scroll_to(Edit *e, Pos p, gboolean middle)
{
	if (!e->adj[1] || !F.lh)
		return;
	int h = height(e), w = width(e);
	if (w < 50 || h < F.lh) {       /* not laid out yet: edit_allocate does it */
		e->later = middle ? 2 : 1;
		return;
	}
	double y = row_at(e, p) * (double)F.lh, v = gtk_adjustment_get_value(e->adj[1]);
	int margin = h > 8 * F.lh ? 2 * F.lh : 0;
	if (middle && (y < v + margin || y + F.lh > v + h - margin))
		v = y - h / 2.0;
	else if (y < v + margin)
		v = y - margin;
	else if (y + F.lh > v + h - margin)
		v = y + F.lh + margin - h;
	double x = cell_in(e, p, NULL) * (double)F.cw, u = gtk_adjustment_get_value(e->adj[0]);
	double room = w - e->gw - PAD - 3 * F.cw;
	if (e->room)
		u = 0;
	else if (x < u)
		u = MAX(0, x - 8 * F.cw);
	else if (x > u + room)
		u = x - room + 8 * F.cw;
	gtk_adjustment_set_value(e->adj[1], CLAMP(v, 0, gtk_adjustment_get_upper(e->adj[1]) - h));
	gtk_adjustment_set_value(e->adj[0], u);
}

int edit_top(Edit *e) { return F.lh ? line_of(e, (e->y + F.lh / 2) / F.lh) : 0; }

void edit_set_top(Edit *e, int line)
{
	font_need(GTK_WIDGET(e));
	if (width(e) < 50 || height(e) < F.lh) {
		e->later = 1;
		e->later_top = line;
		return;
	}
	adjust(e);
	if (e->adj[1])
		gtk_adjustment_set_value(e->adj[1], row_of(e, line) * (double)F.lh);
}

/* ---- Folding, by how lines are indented: what's further in belongs to the line above ---- */

/* A line's indent in cells; -1: nothing on it to go by */
static int depth_of(Edit *e, int line)
{
	Line *l = buf_line(e->b, line);
	int x = 0, i = 0;
	for (; i < l->len && (l->s[i] == ' ' || l->s[i] == '\t'); i++)
		x += l->s[i] == '\t' ? edit_look.tab - x % edit_look.tab : 1;
	if (i == l->len)
		return -1;
	/* (#ifdefs and labels at the edge aren't the end of anything in C) */
	if (!i && l->s[0] == '#' && e->b->lang && e->b->lang->line_comment && !strcmp(e->b->lang->line_comment, "//"))
		return -1;
	if (!i && l->s[l->len - 1] == ':' && !memchr(l->s, ' ', (gsize)l->len) && e->b->lang && g_str_has_prefix(e->b->lang->id, "c"))
		return -1;
	return x;
}

static gboolean foldable(Edit *e, int line)
{
	if (e->diff)
		return FALSE;
	int d = depth_of(e, line);
	if (d < 0)
		return FALSE;
	for (int i = line + 1; i < e->b->n && i < line + 40; i++) {
		int k = depth_of(e, i);
		if (k >= 0)
			return k > d;
	}
	return FALSE;
}

static int fold_end(Edit *e, int line)
{
	int d = depth_of(e, line), z = line;
	for (int i = line + 1; i < e->b->n; i++) {
		int k = depth_of(e, i);
		if (k < 0)
			continue;
		if (k <= d)
			break;
		z = i;
	}
	return z;
}

static void after_fold(Edit *e)
{
	wrap_again(e);
	adjust(e);
	gtk_widget_queue_draw(GTK_WIDGET(e));
}

static void unfold(Edit *e, int a)
{
	for (guint i = 0; i < e->folds->len; i++)
		if (fold_nth(e, i)->a == a) {
			g_array_remove_index(e->folds, i);
			after_fold(e);
			return;
		}
}

void edit_fold_line(Edit *e, int line)
{
	if (line < 0 || line >= e->b->n || fold_at(e, line) || !foldable(e, line))
		return;
	Fold f = {line, fold_end(e, line)};
	if (f.z <= f.a)
		return;
	guint i = 0;
	while (i < e->folds->len && fold_nth(e, i)->a < line)
		i++;
	g_array_insert_val(e->folds, i, f);
	for (guint k = 0; k < e->cur->len; k++) {       /* (a cursor can't be where nothing shows) */
		Caret *c = nth(e, (int)k);
		if ((c->at.line > f.a && c->at.line <= f.z) || (c->anchor.line > f.a && c->anchor.line <= f.z))
			c->at = c->anchor = (Pos){f.a, buf_line(e->b, f.a)->len};
	}
	after_fold(e);
}

GArray *edit_folds(Edit *e)
{
	GArray *a = g_array_new(FALSE, FALSE, sizeof(int));
	for (guint i = 0; i < e->folds->len; i++)
		g_array_append_val(a, fold_nth(e, i)->a);
	return a;
}

/* Open whatever hides a line */
static void reveal(Edit *e, int line)
{
	for (guint i = 0; i < e->folds->len;) {
		Fold *f = fold_nth(e, i);
		if (line > f->a && line <= f->z) {
			g_array_remove_index(e->folds, i);
			after_fold(e);
		} else {
			i++;
		}
	}
}

/* ---- Cursors ---- */

static int by_place(gconstpointer a, gconstpointer b) { return pos_cmp(cur_a(a), cur_a(b)); }

/* In order, and none on top of another */
static void tidy(Edit *e)
{
	Caret m = *cur_main(e);
	if (e->cur->len > 1) {
		g_array_sort(e->cur, by_place);
		guint w = 0;
		for (guint i = 1; i < e->cur->len; i++) {
			Caret *p = nth(e, (int)w), *c = nth(e, (int)i);
			Pos pz = cur_z(p), a = cur_a(c);
			if (pos_cmp(a, pz) < 0 || (!pos_cmp(a, pz) && (!has_sel(c) || !has_sel(p)))) {
				Pos lo = cur_a(p), hi = pos_max(pz, cur_z(c));
				gboolean back = has_sel(c) ? pos_cmp(c->at, c->anchor) < 0 : pos_cmp(p->at, p->anchor) < 0;
				p->at = back ? lo : hi;
				p->anchor = back ? hi : lo;
				p->want = -1;
			} else {
				*nth(e, (int)++w) = *c;
			}
		}
		g_array_set_size(e->cur, w + 1);
	}
	e->main = 0;
	for (guint i = 0; i < e->cur->len; i++)
		if (pos_cmp(cur_a(nth(e, (int)i)), m.at) <= 0)
			e->main = (int)i;
}

static void blink_on(Edit *e);

/* The class of the byte at p (a bracket in a string or a comment isn't code) */
static int class_at(Edit *e, Pos p)
{
	Line *l = buf_line(e->b, p.line);
	if (l->len > LONG_LINE || !buf_states(e->b, p.line, STATES_NOW))
		return S_TEXT;
	g_autofree guint8 *k = g_malloc((gsize)l->len + 1);
	lang_line(e->b->lang, l->state, l->s, l->len, k);
	return k[p.col];
}

static gboolean quoted(int class) { return class == S_STRING || class == S_COMMENT || class == S_ESCAPE; }

/* The bracket that goes with the one at p; looks at no more than 3,000 lines */
static gboolean find_pair(Edit *e, Pos p, Pos *out)
{
	static const char open[] = "([{", close[] = ")]}";
	Line *l = buf_line(e->b, p.line);
	if (p.col >= l->len || l->len > LONG_LINE)
		return FALSE;
	char c = l->s[p.col];
	const char *o = strchr(open, c), *k = strchr(close, c);
	if (!c || (!o && !k) || quoted(class_at(e, p)))
		return FALSE;
	char other = o ? close[o - open] : open[k - close];
	int step = o ? 1 : -1, depth = 0;
	g_autoptr(GByteArray) kinds = g_byte_array_new();
	for (int line = p.line, n = 0; line >= 0 && line < e->b->n && n < 3000; line += step, n++) {
		l = buf_line(e->b, line);
		if (l->len > LONG_LINE || !l->len || (!memchr(l->s, c, (gsize)l->len) && !memchr(l->s, other, (gsize)l->len)))
			continue;
		if (!buf_states(e->b, line, STATES_NOW))
			return FALSE;
		g_byte_array_set_size(kinds, (guint)l->len + 1);
		lang_line(e->b->lang, l->state, l->s, l->len, kinds->data);
		for (int i = line == p.line ? p.col : o ? 0 : l->len - 1; i >= 0 && i < l->len; i += step) {
			if ((l->s[i] != c && l->s[i] != other) || quoted(kinds->data[i]))
				continue;
			depth += l->s[i] == c ? 1 : -1;
			if (!depth) {
				*out = (Pos){line, i};
				return TRUE;
			}
		}
	}
	return FALSE;
}

static void redraw_cursors(Edit *e)
{
	for (guint i = 0; i < e->cur->len; i++)
		redraw_lines(e, cur_a(nth(e, (int)i)).line, cur_z(nth(e, (int)i)).line);
}

static void moved(Edit *e, gboolean scroll)
{
	tidy(e);
	for (guint i = 0; i < e->cur->len; i++)
		reveal(e, nth(e, (int)i)->at.line);
	if (e->paired) {
		redraw_lines(e, e->pair[0].line, e->pair[0].line);
		redraw_lines(e, e->pair[1].line, e->pair[1].line);
	}
	e->paired = FALSE;
	Caret *c = cur_main(e);
	if (e->cur->len == 1 && !has_sel(c)) {
		Pos p = c->at;
		if (find_pair(e, p, &e->pair[1]) || (p.col > 0 && (p.col--, find_pair(e, p, &e->pair[1])))) {
			e->pair[0] = p;
			e->paired = TRUE;
			redraw_lines(e, e->pair[0].line, e->pair[0].line);
			redraw_lines(e, e->pair[1].line, e->pair[1].line);
		}
	}
	redraw_cursors(e);
	if (scroll)
		scroll_to(e, c->at, FALSE);
	blink_on(e);
	GdkRectangle r;
	if (gtk_widget_has_focus(GTK_WIDGET(e)) && edit_rect_at(e, c->at, &r))           /* (an input method's list opens there) */
		gtk_im_context_set_cursor_location(e->im, &r);
	if (e->access)
		edit_access_moved(e->access);
	g_signal_emit(e, signals[MOVED], 0);
}

static void one_cursor(Edit *e, Pos at, Pos anchor)
{
	redraw_cursors(e);
	g_array_set_size(e->cur, 0);
	Caret c = {at, anchor, -1};
	g_array_append_val(e->cur, c);
	e->main = 0;
}

static gboolean add_cursor(Edit *e, Pos at, Pos anchor)
{
	if (e->cur->len >= MAX_CURSORS)
		return FALSE;
	Caret c = {at, anchor, -1};
	g_array_append_val(e->cur, c);
	e->main = (int)e->cur->len - 1;
	return TRUE;
}

void edit_select(Edit *e, Pos a, Pos z)
{
	one_cursor(e, buf_clamp(e->b, z), buf_clamp(e->b, a));
	buf_seal(e->b);
	moved(e, TRUE);
}

void edit_goto(Edit *e, int line, int col, int end_col)
{
	Pos a = buf_clamp(e->b, (Pos){line, col}), z = end_col < 0 ? a : buf_clamp(e->b, (Pos){line, end_col});
	font_need(GTK_WIDGET(e));
	reveal(e, a.line);
	adjust(e);
	one_cursor(e, z, a);
	buf_seal(e->b);
	scroll_to(e, a, TRUE);
	moved(e, TRUE);
}

Caret edit_cursor(Edit *e) { return *cur_main(e); }
int edit_cursors(Edit *e) { return (int)e->cur->len; }

char *edit_selection(Edit *e)
{
	Caret *c = cur_main(e);
	return has_sel(c) ? buf_range(e->b, cur_a(c), cur_z(c), NULL) : NULL;
}

/* ---- The text changed (here, or in another view of it) ---- */

static void on_changed(Buf *b, Pos a, Pos old_end, Pos new_end, const char *text, int len, gpointer data)
{
	Edit *e = data;
	int d = new_end.line - old_end.line, extra;
	guint folds = e->folds->len;
	if (e->wraps->len) {            /* (the extra rows there were) */
		Wrap *w = &g_array_index(e->wraps, Wrap, e->wraps->len - 1);
		extra = w->before + w->extra;
	} else {
		extra = 0;
	}
	for (guint i = 0; i < e->cur->len; i++) {
		Caret *c = nth(e, (int)i);
		c->at = pos_shift(c->at, a, old_end, new_end, !e->moving && !gtk_widget_has_focus(GTK_WIDGET(e)));
		c->anchor = pos_shift(c->anchor, a, old_end, new_end, !e->moving && !gtk_widget_has_focus(GTK_WIDGET(e)));
		c->want = -1;
	}
	for (guint i = 0; i < e->folds->len;) {
		Fold *f = fold_nth(e, i);
		if (f->z < a.line || (f->z == a.line && !d)) {
			i++;
		} else if (f->a > old_end.line || (f->a == old_end.line && a.line == old_end.line && !d)) {
			f->a += d;
			f->z += d;
			i++;
		} else {
			g_array_remove_index(e->folds, i);      /* (changed inside: it opens) */
		}
	}
	wrap_changed(e, a.line, old_end.line, new_end.line);
	wrap_need(e);
	if (e->wraps->len) {
		Wrap *w = &g_array_index(e->wraps, Wrap, e->wraps->len - 1);
		extra -= w->before + w->extra;
	}
	e->paired = FALSE;
	if (e->access)
		edit_access_changed(e->access, a, b->gone, b->gone_len, text, len);
	if (!F.lh)
		return;
	if (d || extra || folds != e->folds->len || b->below)
		redraw_lines(e, a.line, b->n - 1);
	else
		redraw_lines(e, a.line, new_end.line);
	if (d || extra || b->longest * F.cw > gtk_adjustment_get_upper(e->adj[0]) - e->gw - PAD - 4 * F.cw)
		adjust(e);
	if (gutter_width(e) != e->gw) {
		e->gw = gutter_width(e);
		gtk_widget_queue_draw(GTK_WIDGET(e));
	}
}

/* ---- Drawing ---- */

typedef struct { cairo_glyph_t *g; int n, size; } Run;
static Run runs[S_COUNT + 2];           /* + line numbers, and the current line's */

static inline void run_add(int class, guint32 glyph, double x, double y)
{
	Run *r = &runs[class];
	if (r->n == r->size) {
		r->size = r->size ? r->size * 2 : 512;
		r->g = g_renew(cairo_glyph_t, r->g, r->size);
	}
	r->g[r->n++] = (cairo_glyph_t){glyph, x, y};
}

typedef struct { gunichar c; int class; double x, y; } Odd;    /* a character for Pango */

static gboolean on_idle_states(gpointer data)
{
	Edit *e = data;
	if (!buf_states(e->b, line_of(e, (e->y + height(e)) / F.lh + 1), 2500))
		return G_SOURCE_CONTINUE;
	e->idle = 0;
	gtk_widget_queue_draw(GTK_WIDGET(e));
	return G_SOURCE_REMOVE;
}

static void number(char *out, int size, int n) { g_snprintf(out, (gulong)size, "%d", n); }

static void put_number(int n, int right, int base, int class)
{
	char s[16];
	number(s, sizeof s, n);
	int len = (int)strlen(s);
	for (int i = 0; i < len; i++)
		run_add(class, F.ascii[0][(guchar)s[i]], right - (len - i) * F.cw, base);
}

static void squiggle(cairo_t *cr, double x, double y, double w)
{
	double s = 2;
	cairo_move_to(cr, x, y);
	for (double k = s; k <= w; k += s)
		cairo_line_to(cr, x + k, y - ((int)(k / s) % 2 ? 2 : 0));
	cairo_set_line_width(cr, 1);
	cairo_stroke(cr);
}

/* Colour behind columns a..z of a line whose first row is at y; `more` cells past its end */
static void fill_cells(Edit *e, cairo_t *cr, int line, int a, int z, int more, int y)
{
	Line *l = buf_line(e->b, line);
	int left = e->gw + PAD - e->x, n = 1, hang = 0;
	const Brk *v = rows_in(e, line) > 1 ? breaks(e, line, &n, &hang) : NULL;
	int x0 = cell_at(l, a), x1 = cell_at(l, z) + more;
	for (int k = 0; k < n; k++) {
		int from = k ? v[k].cell : 0, to = k + 1 < n ? v[k + 1].cell : G_MAXINT, in = (k ? hang : 0) - from;
		if (x1 <= from || x0 >= to)
			continue;
		int p = MAX(x0, from) + in, q = MIN(x1, to) + in;
		cairo_rectangle(cr, left + p * F.cw, y + k * F.lh, MAX(1, q - p) * F.cw, F.lh);
	}
	cairo_fill(cr);
}

static void draw_lines(Edit *e, cairo_t *cr, const GdkRectangle *clip)
{
	Buf *b = e->b;
	int w = width(e), left = e->gw + PAD - e->x;
	int r0 = (clip->y + e->y) / F.lh, r1 = MIN((clip->y + clip->height - 1 + e->y) / F.lh, n_rows(e) - 1);
	gboolean focus = gtk_widget_has_focus(GTK_WIDGET(e));
	Caret *mc = cur_main(e);
	static guint8 *kinds;
	static int kinds_size;
	g_autoptr(GArray) odds = g_array_new(FALSE, FALSE, sizeof(Odd));
	guint ci = 0;

	ink(cr, &C.bg);
	cairo_paint(cr);
	int last = r1 >= r0 ? line_of(e, r1) : 0;
	gboolean states = buf_states(b, last, STATES_NOW);
	if (!states && !e->idle)
		e->idle = g_idle_add_full(G_PRIORITY_LOW, on_idle_states, e, NULL);

	int c0 = MAX(0, (clip->x - left) / F.cw - 1), c1 = (clip->x + clip->width - left) / F.cw + 1;
	for (int r = 0; r < S_COUNT + 2; r++)
		runs[r].n = 0;

	/* What's under the words */
	for (int line = r1 >= r0 ? line_of(e, r0) : 0, row = r1 >= r0 ? row_of(e, line) : 1; row <= r1;) {
		Line *l = buf_line(b, line);
		int y = row * F.lh - e->y, tall = rows_in(e, line), hang = 0;
		edit_lines_drawn++;
		DiffLine *dl = e->diff && line < (int)e->diff->len ? &g_array_index(e->diff, DiffLine, line) : NULL;
		if (dl && dl->kind != ' ') {
			ink(cr, dl->kind == '+' ? &C.add : dl->kind == '-' ? &C.del : &C.hunk);
			cairo_rectangle(cr, 0, y, w, tall * F.lh);
			cairo_fill(cr);
		} else if (line == mc->at.line && e->cur->len == 1 && !has_sel(mc) && !dl) {
			ink(cr, &C.line);
			cairo_rectangle(cr, 0, y, w, tall * F.lh);
			cairo_fill(cr);
		}
		int s, z;
		if (e->find && l->len <= LONG_LINE)
			for (int at = 0, n = 0; n < 500 && find_in(e->find, l->s, l->len, at, &s, &z); at = MAX(z, at + 1), n++) {
				ink(cr, &C.find);
				fill_cells(e, cr, line, s, z, z == s, y);
			}
		while (ci < e->cur->len && cur_z(nth(e, (int)ci)).line < line)
			ci++;
		for (guint k = ci; k < e->cur->len && cur_a(nth(e, (int)k)).line <= line; k++) {
			Caret *c = nth(e, (int)k);
			if (!has_sel(c))
				continue;
			Pos a = cur_a(c), q = cur_z(c);
			if (q.line == line && !q.col)
				continue;
			ink(cr, focus ? &C.sel : &C.sel_away);
			fill_cells(e, cr, line, a.line == line ? a.col : 0, q.line == line ? q.col : l->len, q.line != line, y);
		}
		for (int k = 0; e->paired && k < 2; k++)
			if (e->pair[k].line == line) {
				ink(cr, &C.pair);
				fill_cells(e, cr, line, e->pair[k].col, e->pair[k].col, 1, y);
			}

		/* The words, gathered by colour */
		int base = y + F.ascent;
		if (l->len > kinds_size) {
			kinds_size = l->len + 256;
			kinds = g_realloc(kinds, (gsize)kinds_size);
		}
		gboolean plain = l->len > LONG_LINE;
		if (l->len && !plain)
			lang_line(b->lang, states || line <= b->hl_ok ? l->state : 0, l->s, l->len, kinds);
		int x = 0, tab = edit_look.tab, i = 0, n = 1, k = 0, from = c0, upto = c1, x0 = left;
		const Brk *v = tall > 1 ? breaks(e, line, &n, &hang) : NULL;
		if (v) {                /* from its first row that's wanted */
			k = CLAMP(r0 - row, 0, n - 1);
			i = v[k].col;
			x = v[k].cell;
			base += k * F.lh;
			x0 = left + (k ? hang - x : 0) * F.cw;
			from = 0;
			upto = G_MAXINT;
		}
		while (i < l->len && x <= upto) {
			if (k + 1 < n && i >= v[k + 1].col) {
				if (row + ++k > r1)
					break;
				base += F.lh;
				x0 = left + (hang - v[k].cell) * F.cw;
			}
			guchar c = (guchar)l->s[i];
			int class = plain ? S_TEXT : kinds[i];
			if (c == ' ') {
				x++;
				i++;
			} else if (c == '\t') {
				x += tab - x % tab;
				i++;
			} else if (c < 0x80) {
				if (x >= from)
					run_add(class, c > 32 && c < 127 ? F.ascii[C.style[class].bold][c] : F.ascii[0]['?'], x0 + x * F.cw, base);
				x++;
				i++;
			} else {
				gunichar u = g_utf8_get_char(l->s + i);
				int cells = cells_of(u), bold = C.style[class].bold;
				if (x + cells >= from && !g_unichar_isspace(u)) {
					guint32 g = GPOINTER_TO_UINT(g_hash_table_lookup(F.others[bold], GUINT_TO_POINTER(u)));
					if (!g) {
						g = glyph_of(bold, u) + 1;
						g_hash_table_insert(F.others[bold], GUINT_TO_POINTER(u), GUINT_TO_POINTER(g));
					}
					if (g > 1 && cells == 1) {
						run_add(class, g - 1, x0 + x * F.cw, base);
					} else {
						Odd o = {u, class, x0 + (x - (cells ? 0 : 1)) * F.cw, base - F.ascent};
						g_array_append_val(odds, o);
					}
				}
				x += cells;
				i = (int)(g_utf8_next_char(l->s + i) - l->s);
			}
		}

		Fold *f = fold_at(e, line);
		if (f) {        /* …, where what's folded was */
			int sub, fx = left + (cell_in(e, (Pos){line, l->len}, &sub) + 1) * F.cw, fy = y + sub * F.lh;
			ink(cr, &C.fold);
			cairo_rectangle(cr, fx, fy + 2, 3 * F.cw, F.lh - 4);
			cairo_fill(cr);
			ink(cr, &C.gutter_on);
			for (int k = 0; k < 3; k++)
				cairo_rectangle(cr, fx + (k + .5) * F.cw - 1, fy + F.lh / 2, 2, 2);
			cairo_fill(cr);
		}
		row += tall;
		line = f ? f->z + 1 : line + 1;
	}

	for (int k = 0; k < S_COUNT; k++)
		if (runs[k].n) {
			cairo_set_scaled_font(cr, F.font[C.style[k].bold]);
			cairo_set_source_rgb(cr, C.style[k].r, C.style[k].g, C.style[k].b);
			cairo_show_glyphs(cr, runs[k].g, runs[k].n);
		}
	if (odds->len) {
		PangoLayout *pl = gtk_widget_create_pango_layout(GTK_WIDGET(e), NULL);
		pango_layout_set_font_description(pl, F.desc);
		for (guint i = 0; i < odds->len; i++) {
			Odd *o = &g_array_index(odds, Odd, i);
			char s[8];
			pango_layout_set_text(pl, s, g_unichar_to_utf8(o->c, s));
			cairo_set_source_rgb(cr, C.style[o->class].r, C.style[o->class].g, C.style[o->class].b);
			cairo_move_to(cr, o->x, o->y + F.ascent - PANGO_PIXELS(pango_layout_get_baseline(pl)));
			pango_cairo_show_layout(cr, pl);
		}
		g_object_unref(pl);
	}

	/* Problems, underlined */
	for (guint i = 0; e->problems && i < e->problems->len; i++) {
		Problem *p = &g_array_index(e->problems, Problem, i);
		if (p->a.line >= b->n || p->z.line < line_of(e, r0) || p->a.line > last || row_of(e, p->a.line) * F.lh - e->y > clip->y + clip->height)
			continue;
		Line *l = buf_line(b, p->a.line);
		int end = p->z.line > p->a.line ? l->len : MIN(p->z.col, l->len), sub, sub2;
		int x0 = cell_in(e, p->a, &sub), x1 = cell_in(e, (Pos){p->a.line, end}, &sub2);
		int y = (row_of(e, p->a.line) + sub + 1) * F.lh - e->y - 1;
		ink(cr, &C.problem[CLAMP(p->severity, 1, 3) - 1]);
		squiggle(cr, left + x0 * F.cw, y, MAX(1, (sub2 > sub ? e->room : x1) - x0) * F.cw);
	}

	/* The carets */
	if (focus && e->lit) {
		ink(cr, &C.caret);
		for (guint k = 0; k < e->cur->len; k++) {
			Pos p = nth(e, (int)k)->at;
			int sub, x = cell_in(e, p, &sub);
			cairo_rectangle(cr, left + x * F.cw - 1, (row_of(e, p.line) + sub) * F.lh - e->y, 2, F.lh);
		}
		cairo_fill(cr);
	}
}

static void draw_gutter(Edit *e, cairo_t *cr, const GdkRectangle *clip)
{
	int r0 = (clip->y + e->y) / F.lh, r1 = MIN((clip->y + clip->height - 1 + e->y) / F.lh, n_rows(e) - 1);
	int right = e->gw - (edit_look.folding ? 14 : 6), here = cur_main(e)->at.line;
	if (e->x) {     /* (words scrolled under it) */
		ink(cr, &C.bg);
		cairo_rectangle(cr, 0, clip->y, e->gw, clip->height);
		cairo_fill(cr);
	}
	runs[S_COUNT].n = runs[S_COUNT + 1].n = 0;
	for (int line = r1 >= r0 ? line_of(e, r0) : 0, row = r1 >= r0 ? row_of(e, line) : 1; row <= r1;) {
		int y = row * F.lh - e->y, base = y + F.ascent;
		Fold *f = fold_at(e, line);
		if (e->diff) {
			if (line < (int)e->diff->len) {
				DiffLine *d = &g_array_index(e->diff, DiffLine, line);
				int half = (e->gw - 14 - F.cw) / 2;
				if (e->x && d->kind != ' ') {
					ink(cr, d->kind == '+' ? &C.add : d->kind == '-' ? &C.del : &C.hunk);
					cairo_rectangle(cr, 0, y, e->gw, rows_in(e, line) * F.lh);
					cairo_fill(cr);
				}
				if (d->was)
					put_number(d->was, half + 4, base, S_COUNT);
				if (d->now)
					put_number(d->now, 2 * half + F.cw + 4, base, S_COUNT);
			}
		} else {
			if (edit_look.numbers)
				put_number(line + 1, right, base, S_COUNT + (line == here));
			if (edit_look.folding && (f || foldable(e, line))) {
				double x = e->gw - 9, m = y + F.lh / 2;
				ink(cr, f ? &C.gutter_on : &C.gutter);
				cairo_set_line_width(cr, 1.3);
				if (f) {
					cairo_move_to(cr, x, m - 3.5);
					cairo_line_to(cr, x + 3.5, m);
					cairo_line_to(cr, x, m + 3.5);
				} else {
					cairo_move_to(cr, x - 1.5, m - 1.75);
					cairo_line_to(cr, x + 2, m + 1.75);
					cairo_line_to(cr, x + 5.5, m - 1.75);
				}
				cairo_stroke(cr);
			}
		}
		row += rows_in(e, line);
		line = f ? f->z + 1 : line + 1;
	}
	for (int k = 0; k < 2; k++)
		if (runs[S_COUNT + k].n) {
			cairo_set_scaled_font(cr, F.font[0]);
			ink(cr, k ? &C.gutter_on : &C.gutter);
			cairo_show_glyphs(cr, runs[S_COUNT + k].g, runs[S_COUNT + k].n);
		}
	int top = r1 >= r0 ? line_of(e, r0) : 0, bottom = r1 >= r0 ? line_of(e, r1) : -1;
	for (guint i = 0; e->changes && i < e->changes->len; i++) {
		DiffLine *d = &g_array_index(e->changes, DiffLine, i);
		if (d->now < top || d->now > bottom)
			continue;
		int y = row_of(e, d->now) * F.lh - e->y;
		ink(cr, &C.change[d->kind == '+' ? 0 : d->kind == '~' ? 1 : 2]);
		cairo_rectangle(cr, 0, d->kind == '-' ? y - 1 : y, 3, d->kind == '-' ? 3 : rows_in(e, d->now) * F.lh);
		cairo_fill(cr);
	}
	for (guint i = 0; e->problems && i < e->problems->len; i++) {
		Problem *p = &g_array_index(e->problems, Problem, i);
		if (p->a.line < top || p->a.line > bottom)
			continue;
		ink(cr, &C.problem[CLAMP(p->severity, 1, 3) - 1]);
		cairo_arc(cr, 7, row_of(e, p->a.line) * F.lh - e->y + F.lh / 2.0, 3.5, 0, 2 * G_PI);
		cairo_fill(cr);
	}
}

static gboolean edit_draw(GtkWidget *wd, cairo_t *cr)
{
	Edit *e = LATHE_EDIT(wd);
	GdkRectangle clip;
	if (!gdk_cairo_get_clip_rectangle(cr, &clip))
		return TRUE;
	font_need(wd);
	colours_need(wd);
	edit_frames++;
	draw_lines(e, cr, &clip);
	if (clip.x < e->gw)
		draw_gutter(e, cr, &clip);
	return TRUE;
}

/* ---- The caret's blinking: stops by itself ---- */

static gboolean on_blink(gpointer data)
{
	Edit *e = data;
	if (g_get_monotonic_time() > e->blink_until) {
		e->blink = 0;
		if (!e->lit) {
			e->lit = TRUE;
			redraw_cursors(e);
		}
		return G_SOURCE_REMOVE;
	}
	e->lit = !e->lit;
	for (guint i = 0; i < e->cur->len; i++) {
		GdkRectangle r;
		if (edit_rect_at(e, nth(e, (int)i)->at, &r))
			gtk_widget_queue_draw_area(GTK_WIDGET(e), r.x - 1, r.y, 2, r.height);
	}
	return G_SOURCE_CONTINUE;
}

static void blink_on(Edit *e)
{
	e->lit = TRUE;
	if (e->blink)
		g_source_remove(e->blink);
	e->blink = 0;
	gboolean want = TRUE;
	g_object_get(gtk_widget_get_settings(GTK_WIDGET(e)), "gtk-cursor-blink", &want, NULL);
	if (!want || !gtk_widget_has_focus(GTK_WIDGET(e)))
		return;
	e->blink_until = g_get_monotonic_time() + CARET_FOR * G_USEC_PER_SEC;
	e->blink = g_timeout_add(600, on_blink, e);
}

/* ---- Moving ---- */

static int char_class(const Line *l, int col)
{
	if (col < 0 || col >= l->len)
		return 0;
	guchar c = (guchar)l->s[col];
	return c == ' ' || c == '\t' ? 1 : g_ascii_isalnum(c) || c == '_' || c >= 0x80 ? 2 : 3;
}

static int next_col(const Line *l, int col)
{
	return col >= l->len ? l->len : (int)(g_utf8_next_char(l->s + col) - l->s);
}

static int prev_col(const Line *l, int col)
{
	if (col <= 0)
		return 0;
	do
		col--;
	while (col > 0 && ((guchar)l->s[col] & 0xC0) == 0x80);
	return col;
}

/* The next line that shows, up or down; -1 at the end */
static int line_step(Edit *e, int line, int d)
{
	int row = fold_row(e, line) + d;
	return row < 0 || row > fold_row(e, e->b->n - 1) ? -1 : fold_line(e, row);
}

static Pos step_char(Edit *e, Pos p, int d)
{
	Line *l = buf_line(e->b, p.line);
	if (d > 0) {
		if (p.col < l->len) {
			p.col = next_col(l, p.col);
			while (p.col < l->len && (guchar)l->s[p.col] >= 0x80 && !cells_of(g_utf8_get_char(l->s + p.col)))
				p.col = next_col(l, p.col);
		} else if (line_step(e, p.line, 1) >= 0) {
			p = (Pos){line_step(e, p.line, 1), 0};
		}
	} else if (p.col > 0) {
		p.col = prev_col(l, p.col);
		while (p.col > 0 && (guchar)l->s[p.col] >= 0x80 && !cells_of(g_utf8_get_char(l->s + p.col)))
			p.col = prev_col(l, p.col);
	} else if (line_step(e, p.line, -1) >= 0) {
		p.line = line_step(e, p.line, -1);
		p.col = buf_line(e->b, p.line)->len;
	}
	return p;
}

static Pos step_word(Edit *e, Pos p, int d)
{
	Line *l = buf_line(e->b, p.line);
	if ((d > 0 && p.col >= l->len) || (d < 0 && p.col <= 0))
		return step_char(e, p, d);
	if (d > 0) {
		while (char_class(l, p.col) == 1)
			p.col++;
		int k = char_class(l, p.col);
		while (k && char_class(l, p.col) == k)
			p.col++;
	} else {
		while (p.col > 0 && char_class(l, p.col - 1) == 1)
			p.col--;
		int k = char_class(l, p.col - 1);
		while (k && p.col > 0 && char_class(l, p.col - 1) == k)
			p.col--;
	}
	return p;
}

static void word_at(Edit *e, Pos p, Pos *a, Pos *z)
{
	Line *l = buf_line(e->b, p.line);
	int k = char_class(l, p.col);
	if (p.col > 0 && (k < 2) && char_class(l, p.col - 1) >= 2)
		k = char_class(l, --p.col);
	*a = *z = p;
	while (a->col > 0 && k && char_class(l, a->col - 1) == k)
		a->col--;
	while (k && char_class(l, z->col) == k)
		z->col++;
}

Pos edit_word_start(Edit *e)
{
	Pos p = cur_main(e)->at;
	Line *l = buf_line(e->b, p.line);
	while (p.col > 0 && char_class(l, p.col - 1) == 2)
		p.col--;
	return p;
}

enum { M_CHAR, M_WORD, M_LINE, M_PAGE, M_ENDS, M_DOC };

static void move_all(Edit *e, int how, int d, gboolean extend)
{
	int page = MAX(1, height(e) / F.lh - 2);
	redraw_cursors(e);
	for (guint i = 0; i < e->cur->len; i++) {
		Caret *c = nth(e, (int)i);
		Pos p = c->at;
		int want = c->want;
		if (how == M_CHAR && !extend && has_sel(c)) {
			p = d < 0 ? cur_a(c) : cur_z(c);
			want = -1;
		} else if (how == M_CHAR || how == M_WORD) {
			p = how == M_CHAR ? step_char(e, p, d) : step_word(e, p, d);
			want = -1;
		} else if (how == M_LINE || how == M_PAGE) {
			if (!extend && has_sel(c) && how == M_LINE)
				p = d < 0 ? cur_a(c) : cur_z(c);
			if (want < 0)
				want = cell_in(e, p, NULL);
			int row = row_at(e, p) + d * (how == M_PAGE ? page : 1);
			if (row < 0)
				p = (Pos){0, 0};
			else if (row >= n_rows(e))
				p = buf_end_pos(e->b);
			else
				p = pos_on(e, row, want);
		} else if (how == M_ENDS) {
			Line *l = buf_line(e->b, p.line);
			int in = 0;
			while (in < l->len && char_class(l, in) == 1)
				in++;
			p.col = d > 0 ? l->len : p.col == in ? 0 : in;
			want = -1;
		} else {
			p = d > 0 ? buf_end_pos(e->b) : (Pos){0, 0};
			want = -1;
		}
		c->at = p;
		if (!extend)
			c->anchor = p;
		c->want = want;
	}
	buf_seal(e->b);
	moved(e, TRUE);
}

/* ---- Changing text, at every cursor ---- */

static void begin(Edit *e, gboolean typing)
{
	redraw_cursors(e);
	if (typing)
		buf_join(e->b);
	else
		buf_begin(e->b);
	e->moving = TRUE;
}

static void done(Edit *e)
{
	e->moving = FALSE;
	buf_end(e->b);
	moved(e, TRUE);
}

/* Each selection becomes text (or its part of parts); the cursors end up after it. */
static void put(Edit *e, const char *text, char **parts)
{
	for (guint i = 0; i < e->cur->len; i++) {
		const char *t = parts ? parts[i] : text;
		Caret *c = nth(e, (int)i);
		Pos end = buf_replace(e->b, cur_a(c), cur_z(c), t, -1);
		c = nth(e, (int)i);
		c->at = c->anchor = end;
	}
}

void edit_insert(Edit *e, const char *text)
{
	if (e->b->readonly)
		return;
	begin(e, FALSE);
	put(e, text, NULL);
	done(e);
}

void edit_replace(Edit *e, Pos a, Pos z, const char *text)
{
	if (e->b->readonly)
		return;
	begin(e, FALSE);
	Pos end = buf_replace(e->b, a, z, text, -1);
	one_cursor(e, end, end);
	done(e);
}

static char closer(char c) { return c == '(' ? ')' : c == '[' ? ']' : c == '{' ? '}' : c == '"' || c == '\'' || c == '`' ? c : 0; }

static char at_col(Edit *e, Pos p, int d)
{
	Line *l = buf_line(e->b, p.line);
	int i = d < 0 ? p.col - 1 : p.col;
	return i >= 0 && i < l->len ? l->s[i] : 0;
}

/* A closing bracket typed first on its line goes back a step, under the line that opened it */
static void outdent_closer(Edit *e, int i)
{
	Pos p = nth(e, i)->at, q;
	Line *l = buf_line(e->b, p.line);
	for (int k = 0; k < p.col - 1; k++)
		if (char_class(l, k) != 1)
			return;
	if (p.col < 2 || !find_pair(e, (Pos){p.line, p.col - 1}, &q) || q.line == p.line)
		return;
	Line *o = buf_line(e->b, q.line);
	int n = 0;
	while (n < o->len && char_class(o, n) == 1)
		n++;
	g_autofree char *in = g_strndup(o->s, (gsize)n);
	buf_replace(e->b, (Pos){p.line, 0}, (Pos){p.line, p.col - 1}, in, n);
}

static void type_char(Edit *e, const char *s)
{
	if (e->b->readonly || !*s)
		return;
	char c = s[1] ? 0 : s[0], k = edit_look.pairs ? closer(c) : 0;
	begin(e, !(c == ' ' && e->b->sealed));
	for (guint i = 0; i < e->cur->len; i++) {
		Caret *cu = nth(e, (int)i);
		char next = at_col(e, cu->at, 1), prev = at_col(e, cu->at, -1);
		if (has_sel(cu) && k) {         /* round what's selected */
			Pos a = cur_a(cu), z = cur_z(cu);
			char close[2] = {k, 0};
			buf_replace(e->b, z, z, close, 1);
			buf_replace(e->b, a, a, s, 1);
			cu = nth(e, (int)i);
			cu->anchor = (Pos){a.line, a.col + 1};
			cu->at = (Pos){z.line, z.col + (z.line == a.line)};
			continue;
		}
		if (!has_sel(cu) && edit_look.pairs && c && next == c && strchr(")]}\"'`", c) && (c != '\'' || prev != '\\')) {
			cu->at.col++;           /* over the one already there */
			cu->anchor = cu->at;
			continue;
		}
		gboolean quote = k == c && c;
		gboolean both = k && !has_sel(cu) && (!next || strchr(" \t)]};,", next)) &&
				(!quote || (!g_ascii_isalnum(prev) && prev != c && prev != '\\' && prev != '_'));
		if (both && e->b->lang && c == '\'' && !strcmp(e->b->lang->id, "text"))
			both = FALSE;
		char two[3] = {c, k, 0};
		Pos end = buf_replace(e->b, cur_a(cu), cur_z(cu), both ? two : s, -1);
		if (both)
			end.col--;
		cu = nth(e, (int)i);
		cu->at = cu->anchor = end;
		if (c == '}' || c == ')' || c == ']')
			outdent_closer(e, (int)i);
	}
	done(e);
	g_signal_emit(e, signals[TYPED], 0, (guint)g_utf8_get_char(s));
}

void edit_type(Edit *e, const char *s) { type_char(e, s); }

static char *indent_text(Edit *e) { return e->indent ? g_strnfill((gsize)e->indent, ' ') : g_strdup("\t"); }

static gboolean ends_with_word(const char *s, int n, const char *w)
{
	int k = (int)strlen(w);
	return n >= k && !strncmp(s + n - k, w, (gsize)k) && (n == k || !g_ascii_isalnum(s[n - k - 1]));
}

/* Return: the next line in as far as this one; further after what opens a block */
static void new_line(Edit *e)
{
	if (e->b->readonly)
		return;
	g_autofree char *step = indent_text(e);
	begin(e, FALSE);
	for (guint i = 0; i < e->cur->len; i++) {
		Caret *c = nth(e, (int)i);
		Pos a = cur_a(c), z = cur_z(c);
		Line *l = buf_line(e->b, a.line);
		int n = 0, t = a.col;
		while (n < a.col && char_class(l, n) == 1)
			n++;
		while (t > 0 && char_class(l, t - 1) == 1)
			t--;
		char last = t > 0 ? l->s[t - 1] : 0, next = at_col(e, z, 1);
		const char *id = e->b->lang ? e->b->lang->id : "";
		gboolean deeper = (last && strchr("{([", last)) || (last == ':' && (!strcmp(id, "python") || !strcmp(id, "conf"))) ||
				  (e->b->lang && e->b->lang->kind == lang_by_id("sh")->kind &&
				   (ends_with_word(l->s, t, "then") || ends_with_word(l->s, t, "do") || ends_with_word(l->s, t, "else"))) ||
				  (!strcmp(id, "make") && last == ':');
		g_autofree char *in = g_strndup(l->s, (gsize)n);
		g_autofree char *text = g_strconcat("\n", in, deeper ? step : "", NULL);
		gboolean split = deeper && next && closer(last) == next;        /* {|}: the closer goes on a line of its own */
		g_autofree char *rest = split ? g_strconcat("\n", in, NULL) : g_strdup("");
		g_autofree char *whole = g_strconcat(text, rest, NULL);
		Pos end = buf_replace(e->b, a, z, whole, -1);
		c = nth(e, (int)i);
		c->at = c->anchor = split ? (Pos){end.line - 1, (int)strlen(text) - 1} : end;
	}
	done(e);
}

static void erase(Edit *e, int how, int d)
{
	if (e->b->readonly)
		return;
	begin(e, how == M_CHAR);
	for (guint i = 0; i < e->cur->len; i++) {
		Caret *c = nth(e, (int)i);
		Pos a = cur_a(c), z = cur_z(c);
		if (!has_sel(c)) {
			Line *l = buf_line(e->b, a.line);
			Pos p = a;
			if (how == M_ENDS)
				p = d > 0 ? (Pos){a.line, l->len} : (Pos){a.line, 0};
			else if (how == M_WORD)
				p = step_word(e, a, d);
			else
				p = step_char(e, a, d);
			if (how == M_CHAR && d < 0) {
				/* back a whole step through an indent of spaces; both of a new pair */
				int n = 0;
				while (n < a.col && l->s[n] == ' ')
					n++;
				if (e->indent > 1 && n == a.col && n > 0)
					p.col = (n - 1) / e->indent * e->indent;
				char prev = at_col(e, a, -1);
				if (edit_look.pairs && prev && closer(prev) == at_col(e, a, 1) && at_col(e, a, 1))
					z.col++;
			}
			if (pos_cmp(p, a) < 0)
				a = p;
			else
				z = pos_max(z, p);
		}
		buf_replace(e->b, a, z, "", 0);
	}
	done(e);
}

/* f(line) for each line a cursor or a selection touches (a selection ending at a line's start leaves it out) */
static GArray *touched(Edit *e)
{
	GArray *out = g_array_new(FALSE, FALSE, sizeof(int));
	int last = -1;
	for (guint i = 0; i < e->cur->len; i++) {
		Caret *c = nth(e, (int)i);
		Pos a = cur_a(c), z = cur_z(c);
		int end = z.line > a.line && !z.col ? z.line - 1 : z.line;
		for (int l = MAX(a.line, last + 1); l <= end; l++) {
			g_array_append_val(out, l);
			last = l;
		}
	}
	return out;
}

static void indent_lines(Edit *e, int d)
{
	if (e->b->readonly)
		return;
	g_autoptr(GArray) ls = touched(e);
	g_autofree char *step = indent_text(e);
	begin(e, FALSE);
	for (guint i = 0; i < ls->len; i++) {
		int line = g_array_index(ls, int, i);
		Line *l = buf_line(e->b, line);
		if (d > 0) {
			if (l->len || ls->len == 1)
				buf_replace(e->b, (Pos){line, 0}, (Pos){line, 0}, step, -1);
		} else {
			int n = 0, w = e->indent ? e->indent : edit_look.tab;
			if (l->len && l->s[0] == '\t')
				n = 1;
			else
				while (n < l->len && n < w && l->s[n] == ' ')
					n++;
			buf_replace(e->b, (Pos){line, 0}, (Pos){line, n}, "", 0);
		}
	}
	done(e);
}

static void tab_key(Edit *e)
{
	gboolean lines = FALSE;
	for (guint i = 0; i < e->cur->len; i++)
		lines |= nth(e, (int)i)->at.line != nth(e, (int)i)->anchor.line;
	if (lines) {
		indent_lines(e, 1);
		return;
	}
	if (e->b->readonly)
		return;
	begin(e, FALSE);
	for (guint i = 0; i < e->cur->len; i++) {
		Caret *c = nth(e, (int)i);
		g_autofree char *t = !e->indent ? g_strdup("\t") :
			g_strnfill((gsize)(e->indent - cell_at(buf_line(e->b, cur_a(c).line), cur_a(c).col) % e->indent), ' ');
		Pos end = buf_replace(e->b, cur_a(c), cur_z(c), t, -1);
		c = nth(e, (int)i);
		c->at = c->anchor = end;
	}
	done(e);
}

static void comment(Edit *e)
{
	const Lang *g = e->b->lang;
	if (!g || e->b->readonly || (!g->line_comment && !g->block_open))
		return;
	g_autoptr(GArray) ls = touched(e);
	const char *open = g->line_comment ? g->line_comment : g->block_open, *close = g->line_comment ? "" : g->block_close;
	int no = (int)strlen(open), nc = (int)strlen(close), least = G_MAXINT;
	gboolean every = TRUE, any = FALSE;
	for (guint i = 0; i < ls->len; i++) {
		Line *l = buf_line(e->b, g_array_index(ls, int, i));
		int n = 0;
		while (n < l->len && char_class(l, n) == 1)
			n++;
		if (n == l->len)
			continue;
		any = TRUE;
		least = MIN(least, n);
		every = every && l->len - n >= no && !strncmp(l->s + n, open, (gsize)no);
	}
	if (!any)
		return;
	begin(e, FALSE);
	for (guint i = 0; i < ls->len; i++) {
		int line = g_array_index(ls, int, i), n = 0;
		Line *l = buf_line(e->b, line);
		while (n < l->len && char_class(l, n) == 1)
			n++;
		if (n == l->len)
			continue;
		if (every) {
			int end = l->len;
			while (end > n && l->s[end - 1] == ' ')
				end--;
			if (nc && end - nc >= n + no && !strncmp(l->s + end - nc, close, (gsize)nc)) {
				int s = end - nc;
				s -= s > n + no && l->s[s - 1] == ' ';
				buf_replace(e->b, (Pos){line, s}, (Pos){line, end}, "", 0);
				l = buf_line(e->b, line);
			}
			int z = n + no;
			z += z < l->len && l->s[z] == ' ';
			buf_replace(e->b, (Pos){line, n}, (Pos){line, z}, "", 0);
		} else {
			if (nc) {
				g_autofree char *c = g_strconcat(" ", close, NULL);
				buf_replace(e->b, (Pos){line, l->len}, (Pos){line, l->len}, c, -1);
			}
			g_autofree char *o = g_strconcat(open, " ", NULL);
			buf_replace(e->b, (Pos){line, least}, (Pos){line, least}, o, -1);
		}
	}
	done(e);
}

static void move_lines(Edit *e, int d)
{
	if (e->b->readonly || e->cur->len > 1)
		return;
	Caret c = *cur_main(e);
	Pos a = cur_a(&c), z = cur_z(&c);
	int end = z.line > a.line && !z.col ? z.line - 1 : z.line;
	if ((d < 0 && !a.line) || (d > 0 && end >= e->b->n - 1))
		return;
	begin(e, FALSE);
	int other = d < 0 ? a.line - 1 : end + 1;
	Line *l = buf_line(e->b, other);
	g_autofree char *t = g_strndup(l->s, (gsize)l->len);
	if (d < 0) {
		g_autofree char *s = g_strconcat("\n", t, NULL);
		buf_replace(e->b, (Pos){end, G_MAXINT}, (Pos){end, G_MAXINT}, s, -1);
		buf_replace(e->b, (Pos){other, 0}, (Pos){other + 1, 0}, "", 0);
	} else {
		g_autofree char *s = g_strconcat(t, "\n", NULL);
		buf_replace(e->b, (Pos){end, G_MAXINT}, (Pos){other, G_MAXINT}, "", 0);
		buf_replace(e->b, (Pos){a.line, 0}, (Pos){a.line, 0}, s, -1);
	}
	c.at.line += d;
	c.anchor.line += d;
	one_cursor(e, buf_clamp(e->b, c.at), buf_clamp(e->b, c.anchor));
	done(e);
}

static void duplicate(Edit *e)
{
	if (e->b->readonly)
		return;
	begin(e, FALSE);
	for (guint i = 0; i < e->cur->len; i++) {
		Caret c = *nth(e, (int)i);
		if (has_sel(&c)) {
			Pos z = cur_z(&c);
			g_autofree char *t = buf_range(e->b, cur_a(&c), z, NULL);
			Pos end = buf_replace(e->b, z, z, t, -1);
			nth(e, (int)i)->anchor = z;
			nth(e, (int)i)->at = end;
		} else {
			Line *l = buf_line(e->b, c.at.line);
			g_autofree char *t = g_strndup(l->s, (gsize)l->len);
			g_autofree char *s = g_strconcat("\n", t, NULL);
			buf_replace(e->b, (Pos){c.at.line, l->len}, (Pos){c.at.line, l->len}, s, -1);
			nth(e, (int)i)->at = nth(e, (int)i)->anchor = (Pos){c.at.line + 1, c.at.col};
		}
	}
	done(e);
}

static void delete_line(Edit *e)
{
	if (e->b->readonly)
		return;
	g_autoptr(GArray) ls = touched(e);
	begin(e, FALSE);
	for (int i = (int)ls->len - 1; i >= 0; i--) {
		int line = g_array_index(ls, int, i);
		if (line + 1 < e->b->n)
			buf_replace(e->b, (Pos){line, 0}, (Pos){line + 1, 0}, "", 0);
		else
			buf_replace(e->b, line ? (Pos){line - 1, G_MAXINT} : (Pos){0, 0}, (Pos){line, G_MAXINT}, "", 0);
	}
	done(e);
}

/* Add the next place the selected words are (first, the word under the cursor is selected) */
static void next_same(Edit *e, gboolean every)
{
	Caret *c = cur_main(e);
	if (!has_sel(c)) {
		Pos a, z;
		word_at(e, c->at, &a, &z);
		Line *l = buf_line(e->b, a.line);
		if (pos_cmp(a, z) && !g_ascii_isalnum(l->s[a.col]) && l->s[a.col] != '_' && !(l->s[a.col] & 0x80))
			return;         /* (a bracket or a quote: no one wants all of those) */
		c->anchor = a;
		c->at = z;
		if (!every || !pos_cmp(a, z)) {
			moved(e, FALSE);
			return;
		}
	}
	c = cur_main(e);
	if (cur_a(c).line != cur_z(c).line)
		return;
	g_autofree char *t = buf_range(e->b, cur_a(c), cur_z(c), NULL);
	Find *f = find_new(t, FALSE, TRUE, FALSE);
	Pos from = cur_z(c), a, z;
	for (int n = 0; n < (every ? MAX_CURSORS : 1) && buf_find(e->b, f, from, FALSE, &a, &z); n++) {
		gboolean have = FALSE;
		for (guint i = 0; i < e->cur->len && !have; i++)
			have = !pos_cmp(cur_a(nth(e, (int)i)), a);
		if (have || !add_cursor(e, z, a))
			break;
		from = z;
	}
	find_free(f);
	moved(e, !every);
}

static void cursor_beside(Edit *e, int d)
{
	Caret *c = nth(e, d < 0 ? 0 : (int)e->cur->len - 1);
	int want = c->want >= 0 ? c->want : cell_at(buf_line(e->b, c->at.line), c->at.col);
	int line = line_step(e, c->at.line, d);
	if (line < 0)
		return;
	Pos p = {line, col_at(buf_line(e->b, line), want)};
	if (add_cursor(e, p, p))
		nth(e, (int)e->cur->len - 1)->want = want;
	moved(e, TRUE);
}

/* ---- The clipboard ---- */

static char **clip_parts;       /* what several cursors copied, to be pasted at as many */
static char *clip_whole;
static gboolean clip_line;      /* a whole line, copied with nothing selected */

static void copy(Edit *e, gboolean cut)
{
	GPtrArray *parts = g_ptr_array_new();
	gboolean any = FALSE;
	for (guint i = 0; i < e->cur->len; i++)
		any |= has_sel(nth(e, (int)i));
	if (any) {
		for (guint i = 0; i < e->cur->len; i++)
			g_ptr_array_add(parts, buf_range(e->b, cur_a(nth(e, (int)i)), cur_z(nth(e, (int)i)), NULL));
	} else {
		Line *l = buf_line(e->b, cur_main(e)->at.line);
		g_autofree char *t = g_strndup(l->s, (gsize)l->len);
		g_ptr_array_add(parts, g_strconcat(t, "\n", NULL));
	}
	g_ptr_array_add(parts, NULL);
	g_strfreev(clip_parts);
	g_free(clip_whole);
	clip_line = !any;
	clip_parts = (char **)g_ptr_array_free(parts, FALSE);
	clip_whole = g_strjoinv("\n", clip_parts);
	gtk_clipboard_set_text(gtk_widget_get_clipboard(GTK_WIDGET(e), GDK_SELECTION_CLIPBOARD), clip_whole, -1);
	if (!cut || e->b->readonly)
		return;
	if (any)
		edit_insert(e, "");
	else
		delete_line(e);
}

static void on_paste(GtkClipboard *cb, const char *text, gpointer data)
{
	(void)cb;
	g_autoptr(Edit) e = data;
	if (!text || e->b->readonly || !gtk_widget_get_realized(GTK_WIDGET(e)))
		return;
	g_autofree char *valid = g_utf8_make_valid(text, -1);
	g_auto(GStrv) crlf = g_strsplit(valid, "\r\n", -1);
	g_autofree char *t = g_strjoinv("\n", crlf);
	g_strdelimit(t, "\r", '\n');
	gboolean ours = clip_whole && !strcmp(t, clip_whole);
	begin(e, FALSE);
	if (ours && clip_line && !has_sel(cur_main(e)) && e->cur->len == 1) {
		int line = cur_main(e)->at.line;        /* (a line copied whole goes in above) */
		buf_replace(e->b, (Pos){line, 0}, (Pos){line, 0}, t, -1);
	} else {
		put(e, t, ours && e->cur->len > 1 && g_strv_length(clip_parts) == e->cur->len ? clip_parts : NULL);
	}
	done(e);
}

static void paste(Edit *e)
{
	gtk_clipboard_request_text(gtk_widget_get_clipboard(GTK_WIDGET(e), GDK_SELECTION_CLIPBOARD), on_paste, g_object_ref(e));
}

/* ---- Commands by name ---- */

static void set_undone(Edit *e, Pos p)
{
	one_cursor(e, p, p);
	moved(e, TRUE);
}

gboolean edit_command(Edit *e, const char *w)
{
	Pos p;
	font_need(GTK_WIDGET(e));
	Caret *c = cur_main(e);
	if (!strcmp(w, "undo")) {
		e->moving = TRUE;
		if (buf_undo(e->b, &p))
			set_undone(e, p);
		e->moving = FALSE;
	} else if (!strcmp(w, "redo")) {
		e->moving = TRUE;
		if (buf_redo(e->b, &p))
			set_undone(e, p);
		e->moving = FALSE;
	}
	else if (!strcmp(w, "cut")) copy(e, TRUE);
	else if (!strcmp(w, "copy")) copy(e, FALSE);
	else if (!strcmp(w, "paste")) paste(e);
	else if (!strcmp(w, "select-all")) {
		one_cursor(e, buf_end_pos(e->b), (Pos){0, 0});
		moved(e, FALSE);
		gtk_widget_queue_draw(GTK_WIDGET(e));
	}
	else if (!strcmp(w, "comment")) comment(e);
	else if (!strcmp(w, "indent")) indent_lines(e, 1);
	else if (!strcmp(w, "outdent")) indent_lines(e, -1);
	else if (!strcmp(w, "line-up")) move_lines(e, -1);
	else if (!strcmp(w, "line-down")) move_lines(e, 1);
	else if (!strcmp(w, "duplicate")) duplicate(e);
	else if (!strcmp(w, "delete-line")) delete_line(e);
	else if (!strcmp(w, "next-same")) next_same(e, FALSE);
	else if (!strcmp(w, "every-same")) next_same(e, TRUE);
	else if (!strcmp(w, "cursor-above")) cursor_beside(e, -1);
	else if (!strcmp(w, "cursor-below")) cursor_beside(e, 1);
	else if (!strcmp(w, "newline")) new_line(e);
	else if (!strcmp(w, "one-cursor")) {
		Caret k = *c;
		if (e->cur->len == 1)
			k.anchor = k.at;
		one_cursor(e, k.at, k.anchor);
		moved(e, FALSE);
	}
	else if (!strcmp(w, "select-line")) {
		Pos a = {cur_a(c).line, 0}, z = {cur_z(c).line + 1, 0};
		one_cursor(e, buf_clamp(e->b, z), a);
		moved(e, TRUE);
	}
	else if (!strcmp(w, "bracket")) {
		if (e->paired) {
			p = e->pair[1];
			one_cursor(e, p, p);
			moved(e, TRUE);
		}
	}
	else if (!strcmp(w, "fold")) {
		int line = c->at.line;
		while (line > 0 && !foldable(e, line))
			line--;
		edit_fold_line(e, line);
		moved(e, TRUE);
	}
	else if (!strcmp(w, "unfold")) unfold(e, c->at.line);
	else if (!strcmp(w, "fold-all")) {
		int edge = G_MAXINT;    /* what's furthest out, and each thing in it: the first two depths would hide too much */
		for (int i = 0; i < MIN(e->b->n, 5000); i++)
			if (foldable(e, i))
				edge = MIN(edge, depth_of(e, i));
		g_array_set_size(e->folds, 0);
		for (int i = 0; i < e->b->n; i++)
			if (depth_of(e, i) == edge && foldable(e, i)) {
				Fold f = {i, fold_end(e, i)};
				g_array_append_val(e->folds, f);
				i = f.z;
			}
		p = c->at;
		for (guint i = 0; i < e->folds->len; i++)
			if (p.line > fold_nth(e, i)->a && p.line <= fold_nth(e, i)->z)
				p = (Pos){fold_nth(e, i)->a, 0};
		one_cursor(e, p, p);
		after_fold(e);
		moved(e, TRUE);
	}
	else if (!strcmp(w, "unfold-all")) {
		g_array_set_size(e->folds, 0);
		after_fold(e);
		moved(e, TRUE);
	}
	else return FALSE;
	return TRUE;
}

/* ---- Keys ---- */

static gboolean edit_key_press(GtkWidget *wd, GdkEventKey *k)
{
	Edit *e = LATHE_EDIT(wd);
	gboolean shift = k->state & GDK_SHIFT_MASK, ctrl = k->state & GDK_CONTROL_MASK, alt = k->state & GDK_MOD1_MASK,
		 cmd = k->state & (GDK_SUPER_MASK | GDK_MOD4_MASK);
	int d = -1;
	font_need(wd);
	/* (first: with letters half put together, Return and the arrows are the input method's) */
	if (!cmd && gtk_im_context_filter_keypress(e->im, k))
		return TRUE;
	switch (k->keyval) {
	case GDK_KEY_Right: case GDK_KEY_KP_Right:
		d = 1;
		/* fall through */
	case GDK_KEY_Left: case GDK_KEY_KP_Left:
		move_all(e, cmd ? M_ENDS : ctrl || alt ? M_WORD : M_CHAR, d, shift);
		return TRUE;
	case GDK_KEY_Down: case GDK_KEY_KP_Down:
		d = 1;
		/* fall through */
	case GDK_KEY_Up: case GDK_KEY_KP_Up:
		if (alt && shift)
			cursor_beside(e, d);
		else if (alt)
			move_lines(e, d);
		else
			move_all(e, cmd ? M_DOC : M_LINE, d, shift);
		return TRUE;
	case GDK_KEY_End: case GDK_KEY_KP_End:
		d = 1;
		/* fall through */
	case GDK_KEY_Home: case GDK_KEY_KP_Home:
		move_all(e, ctrl || cmd ? M_DOC : M_ENDS, d, shift);
		return TRUE;
	case GDK_KEY_Page_Down: case GDK_KEY_KP_Page_Down:
		d = 1;
		/* fall through */
	case GDK_KEY_Page_Up: case GDK_KEY_KP_Page_Up:
		if (ctrl || cmd)
			return FALSE;
		move_all(e, M_PAGE, d, shift);
		return TRUE;
	case GDK_KEY_Delete: case GDK_KEY_KP_Delete:
		d = 1;
		/* fall through */
	case GDK_KEY_BackSpace:
		erase(e, cmd ? M_ENDS : ctrl || alt ? M_WORD : M_CHAR, d);
		return TRUE;
	case GDK_KEY_Return: case GDK_KEY_KP_Enter:
		if (ctrl || cmd) {      /* a new line under this one, wherever the cursor is in it */
			for (guint i = 0; i < e->cur->len; i++) {
				Caret *c = nth(e, (int)i);
				c->at.col = buf_line(e->b, c->at.line)->len;
				c->anchor = c->at;
			}
		}
		new_line(e);
		return TRUE;
	case GDK_KEY_Tab: case GDK_KEY_KP_Tab: case GDK_KEY_ISO_Left_Tab:
		if (ctrl || cmd)
			return FALSE;
		if (shift)
			indent_lines(e, -1);
		else
			tab_key(e);
		return TRUE;
	case GDK_KEY_Escape:
		if (e->cur->len == 1 && !has_sel(cur_main(e)))
			return FALSE;
		edit_command(e, "one-cursor");
		return TRUE;
	default:
		break;
	}
	if ((ctrl || cmd) && !alt) {
		static const struct { guint key; gboolean shift; const char *what; } keys[] = {
			{GDK_KEY_x, 0, "cut"}, {GDK_KEY_c, 0, "copy"}, {GDK_KEY_v, 0, "paste"}, {GDK_KEY_a, 0, "select-all"},
		};
		for (guint i = 0; i < G_N_ELEMENTS(keys); i++)
			if (gdk_keyval_to_lower(k->keyval) == keys[i].key && shift == keys[i].shift)
				return edit_command(e, keys[i].what);
		return FALSE;
	}
	return FALSE;
}

static gboolean edit_key_release(GtkWidget *wd, GdkEventKey *k) { return gtk_im_context_filter_keypress(LATHE_EDIT(wd)->im, k); }
static void on_commit(GtkIMContext *im, const char *s, Edit *e) { (void)im; type_char(e, s); }

static gboolean edit_focus(GtkWidget *wd, GdkEventFocus *f)
{
	Edit *e = LATHE_EDIT(wd);
	if (f->in)
		gtk_im_context_focus_in(e->im);
	else
		gtk_im_context_focus_out(e->im);
	blink_on(e);
	redraw_cursors(e);
	return FALSE;
}

/* ---- The mouse ---- */

static void drag_to(Edit *e, double x, double y)
{
	Pos p = pos_at(e, x, y);
	Caret *c = cur_main(e);
	redraw_lines(e, cur_a(c).line, cur_z(c).line);
	if (e->drag == 1) {
		c->at = p;
	} else {
		Pos a = {p.line, 0}, z = buf_clamp(e->b, (Pos){p.line + 1, 0});
		if (e->drag == 2)
			word_at(e, p, &a, &z);
		gboolean back = pos_cmp(a, e->drag_a) < 0;
		c->anchor = back ? e->drag_z : e->drag_a;
		c->at = back ? a : pos_max(z, e->drag_z);
	}
	c->want = -1;
	redraw_lines(e, cur_a(c).line, cur_z(c).line);
	e->lit = TRUE;
}

static gboolean on_drag_timer(gpointer data)
{
	Edit *e = data;
	int h = height(e);
	double over = e->my < 0 ? e->my : e->my > h ? e->my - h : 0;
	if (over)
		gtk_adjustment_set_value(e->adj[1], gtk_adjustment_get_value(e->adj[1]) + CLAMP(over, -60, 60));
	drag_to(e, e->mx, CLAMP(e->my, 0, h - 1));
	return G_SOURCE_CONTINUE;
}

static void drag_stop(Edit *e)
{
	if (e->drag_timer)
		g_source_remove(e->drag_timer);
	e->drag_timer = 0;
	e->drag = 0;
}

static gboolean edit_button(GtkWidget *wd, GdkEventButton *b)
{
	Edit *e = LATHE_EDIT(wd);
	if (b->type == GDK_BUTTON_RELEASE) {
		if (b->button != 1 || !e->drag)
			return FALSE;
		drag_stop(e);
		moved(e, FALSE);
		g_autofree char *s = edit_selection(e);
		if (s)
			gtk_clipboard_set_text(gtk_widget_get_clipboard(wd, GDK_SELECTION_PRIMARY), s, -1);
		return TRUE;
	}
	font_need(wd);
	gtk_im_context_reset(e->im);
	if (b->type == GDK_BUTTON_PRESS)
		gtk_widget_grab_focus(wd);
	Pos p = pos_at(e, b->x, b->y);
	gboolean shift = b->state & GDK_SHIFT_MASK, cmd = b->state & (GDK_SUPER_MASK | GDK_MOD4_MASK | GDK_CONTROL_MASK);
	buf_seal(e->b);
	if (gdk_event_triggers_context_menu((GdkEvent *)b)) {
		Caret *c = cur_main(e);
		if (!has_sel(c) || pos_cmp(p, cur_a(c)) < 0 || pos_cmp(p, cur_z(c)) > 0) {
			one_cursor(e, p, p);
			moved(e, FALSE);
		}
		g_signal_emit(e, signals[CONTEXT], 0, b);
		return TRUE;
	}
	if (b->button == 2 && b->type == GDK_BUTTON_PRESS) {
		one_cursor(e, p, p);
		moved(e, FALSE);
		gtk_clipboard_request_text(gtk_widget_get_clipboard(wd, GDK_SELECTION_PRIMARY), on_paste, g_object_ref(e));
		return TRUE;
	}
	if (b->button != 1)
		return FALSE;
	if (b->x < e->gw && b->type == GDK_BUTTON_PRESS) {
		if (edit_look.folding && b->x >= e->gw - 14 && !e->diff && (fold_at(e, p.line) || foldable(e, p.line))) {
			if (fold_at(e, p.line))
				unfold(e, p.line);
			else
				edit_fold_line(e, p.line);
			return TRUE;
		}
		e->drag_a = (Pos){p.line, 0};
		e->drag_z = buf_clamp(e->b, (Pos){p.line + 1, 0});
		one_cursor(e, e->drag_z, e->drag_a);
		e->drag = 3;
		moved(e, FALSE);
		return TRUE;
	}
	if (b->type == GDK_BUTTON_PRESS && b->x > e->gw) {      /* the … of a fold opens it */
		Fold *f = fold_at(e, p.line);
		GdkRectangle r;
		edit_rect_at(e, (Pos){p.line, buf_line(e->b, p.line)->len}, &r);
		double cell = (b->x - r.x) / F.cw;
		if (f && b->y >= r.y && b->y < r.y + r.height && cell > 1 && cell < 4) {
			unfold(e, p.line);
			return TRUE;
		}
	}
	if (b->type == GDK_2BUTTON_PRESS || b->type == GDK_3BUTTON_PRESS) {
		e->drag = b->type == GDK_2BUTTON_PRESS ? 2 : 3;
		if (e->drag == 2)
			word_at(e, p, &e->drag_a, &e->drag_z);
		else {
			e->drag_a = (Pos){p.line, 0};
			e->drag_z = buf_clamp(e->b, (Pos){p.line + 1, 0});
		}
		Caret *c = cur_main(e);
		c->anchor = e->drag_a;
		c->at = e->drag_z;
	} else if (cmd && shift) {
		one_cursor(e, p, p);
		moved(e, FALSE);
		g_signal_emit(e, signals[DEFINITION], 0);
		return TRUE;
	} else if (cmd) {
		add_cursor(e, p, p);
		e->drag = 1;
	} else if (shift) {
		Pos an = cur_main(e)->anchor;
		one_cursor(e, p, an);
		e->drag = 1;
	} else if (b->type == GDK_BUTTON_PRESS) {
		one_cursor(e, p, p);
		e->drag = 1;
	}
	if (e->drag != 1 || !cmd)
		moved(e, FALSE);
	else
		redraw_cursors(e);
	return TRUE;
}

static gboolean edit_motion(GtkWidget *wd, GdkEventMotion *m)
{
	Edit *e = LATHE_EDIT(wd);
	if (!e->drag) {
		static GdkCursor *arrow, *beam;
		if (!arrow) {
			arrow = gdk_cursor_new_from_name(gtk_widget_get_display(wd), "default");
			beam = gdk_cursor_new_from_name(gtk_widget_get_display(wd), "text");
		}
		gdk_window_set_cursor(gtk_widget_get_window(wd), m->x < e->gw ? arrow : beam);
		return FALSE;
	}
	e->mx = m->x;
	e->my = m->y;
	gboolean out = m->y < 0 || m->y > height(e);
	if (out && !e->drag_timer)
		e->drag_timer = g_timeout_add(50, on_drag_timer, e);
	if (!out && e->drag_timer) {
		g_source_remove(e->drag_timer);
		e->drag_timer = 0;
	}
	if (!out)
		drag_to(e, m->x, m->y);
	return TRUE;
}

static gboolean edit_tooltip(GtkWidget *wd, int x, int y, gboolean keyboard, GtkTooltip *t)
{
	Edit *e = LATHE_EDIT(wd);
	if (keyboard || !e->problems || !e->problems->len || !F.lh)
		return FALSE;
	Pos p = pos_at(e, x, y);
	GString *s = g_string_new(NULL);
	for (guint i = 0; i < e->problems->len; i++) {
		Problem *q = &g_array_index(e->problems, Problem, i);
		if (p.line < q->a.line || p.line > q->z.line || (x >= e->gw && p.line == q->a.line && p.col < q->a.col) ||
		    (x >= e->gw && p.line == q->z.line && p.col > q->z.col))
			continue;
		g_string_append_printf(s, "%s%s", s->len ? "\n" : "", q->text);
	}
	gboolean any = s->len > 0;
	if (any)
		gtk_tooltip_set_text(t, s->str);
	g_string_free(s, TRUE);
	return any;
}

/* ---- Being a widget ---- */

static void scroll_later(Edit *e)
{
	int how = e->later, top = e->later_top;
	if (!how || width(e) < 50 || height(e) < F.lh)
		return;
	e->later = e->later_top = 0;
	if (top > 0)
		edit_set_top(e, top);
	scroll_to(e, cur_main(e)->at, how == 2 && !top);
}

static void edit_realize(GtkWidget *w)
{
	gtk_widget_set_realized(w, TRUE);
	GtkAllocation a;
	gtk_widget_get_allocation(w, &a);
	GdkWindowAttr at = {.window_type = GDK_WINDOW_CHILD, .x = a.x, .y = a.y, .width = a.width, .height = a.height,
			    .wclass = GDK_INPUT_OUTPUT, .visual = gtk_widget_get_visual(w),
			    .event_mask = gtk_widget_get_events(w) | GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK | GDK_POINTER_MOTION_MASK |
					  GDK_KEY_PRESS_MASK | GDK_KEY_RELEASE_MASK | GDK_SCROLL_MASK | GDK_SMOOTH_SCROLL_MASK | GDK_FOCUS_CHANGE_MASK |
					  GDK_LEAVE_NOTIFY_MASK};
	GdkWindow *gw = gdk_window_new(gtk_widget_get_parent_window(w), &at, GDK_WA_X | GDK_WA_Y | GDK_WA_VISUAL);
	gtk_widget_set_window(w, gw);
	gtk_widget_register_window(w, gw);
	gtk_im_context_set_client_window(LATHE_EDIT(w)->im, gw);
	font_need(w);
	Edit *e = LATHE_EDIT(w);
	adjust(e);
	scroll_later(e);

}

static void edit_unrealize(GtkWidget *w)
{
	gtk_im_context_set_client_window(LATHE_EDIT(w)->im, NULL);
	GTK_WIDGET_CLASS(edit_parent_class)->unrealize(w);
}

static void edit_allocate(GtkWidget *w, GtkAllocation *a)
{
	GtkAllocation was;
	gtk_widget_get_allocation(w, &was);
	gtk_widget_set_allocation(w, a);
	/* (a scroll bar's slider has its window laid out again at every step: a move to the same place
	 * would have the whole editor drawn again) */
	if (gtk_widget_get_realized(w) && was.x == a->x && was.y == a->y && was.width == a->width && was.height == a->height)
		return;
	if (gtk_widget_get_realized(w))
		gdk_window_move_resize(gtk_widget_get_window(w), a->x, a->y, a->width, a->height);
	font_need(w);
	Edit *e = LATHE_EDIT(w);
	adjust(e);
	scroll_later(e);

}

/* The size of the whole text, which GtkScrolledWindow goes by to show its bars: without it, it lays
 * the editor out twice (with and without them) at every step. */
static void edit_want_width(GtkWidget *w, int *min, int *natural)
{
	Edit *e = LATHE_EDIT(w);
	font_need(w);
	*min = *natural = edit_look.wrap ? 50 : gutter_width(e) + PAD + (MIN(e->b->longest, 100000) + 4) * F.cw;
}

static void edit_want_height(GtkWidget *w, int *min, int *natural)
{
	font_need(w);
	*min = *natural = n_rows(LATHE_EDIT(w)) * F.lh;
}

static gboolean size_later(gpointer u) { (void)u; edit_look_changed(); return G_SOURCE_REMOVE; }

static void edit_style(GtkWidget *w)
{
	GTK_WIDGET_CLASS(edit_parent_class)->style_updated(w);
	C.ready = FALSE;
	double dpi = pango_cairo_context_get_resolution(gtk_widget_get_pango_context(w));
	if (F.font[0] && dpi != F.dpi) {        /* (the text size in Settings has changed) */
		F.dpi = dpi;
		g_idle_add(size_later, NULL);
	}
	gtk_widget_queue_draw(w);
}

/* For the tests: n random edits, folds, undos and widths; after each one the wrapped rows, which
 * are kept up to date a piece at a time, are the same as worked out afresh, and rows and
 * places go both ways. Returns what's wrong, or NULL. */
char *edit_wrap_test(Edit *e, int n)
{
	static const char *const bits[] = {"x", "a longer piece of text, with spaces in it, ", "\n", "\t\t", "\n\tindented\n\t\tfurther\n",
		"\350\252\236\350\252\236 ", "", "wordwithoutanyspacesinitwordwithoutanyspacesinitwordwithoutanyspacesinit"};
	GRand *r = g_rand_new_with_seed(27);
	char *bad = NULL;
	for (int i = 0; i < n && !bad; i++) {
		Pos a = {g_rand_int_range(r, 0, e->b->n), 0}, where;
		a.col = g_rand_int_range(r, 0, buf_line(e->b, a.line)->len + 1);
		int what = g_rand_int_range(r, 0, 12);
		if (what < 8) {
			for (Line *l = buf_line(e->b, a.line); a.col > 0 && a.col < l->len && ((guchar)l->s[a.col] & 0xc0) == 0x80;)
				a.col--;
			Pos z = {a.line + (what == 7 ? g_rand_int_range(r, 0, 4) : 0), a.col};
			z = z.line == a.line ? a : buf_clamp(e->b, (Pos){z.line, 0});
			buf_replace(e->b, a, z, bits[g_rand_int_range(r, 0, G_N_ELEMENTS(bits))], -1);
			buf_seal(e->b);
		} else if (what == 8) {
			edit_fold_line(e, a.line);
		} else if (what == 9) {
			if (e->folds->len)
				unfold(e, fold_nth(e, 0)->a);
		} else if (what == 10) {
			buf_undo(e->b, &where);
		} else {
			e->room = e->room ? g_rand_int_range(r, 20, 120) : 0;
			wrap_again(e);
		}
		wrap_need(e);
		g_autoptr(GArray) was = g_array_copy(e->wraps);
		wrap_again(e);
		wrap_need(e);
		if (was->len != e->wraps->len || (was->len && memcmp(was->data, e->wraps->data, was->len * sizeof(Wrap))))
			bad = g_strdup_printf("step %d (%d): the list isn't what it should be", i, what);
		for (int row = 0, all_rows = n_rows(e), line = -1; row < all_rows && !bad; row++) {
			int k = line_of(e, row);
			if (k < line || k >= e->b->n || row < row_of(e, k) || row >= row_of(e, k) + rows_in(e, k))
				bad = g_strdup_printf("step %d: row %d says line %d (rows %d+%d)", i, row, k, row_of(e, k), rows_in(e, k));
			line = k;
			for (int cell = 0; cell < 130 && !bad; cell += 7) {
				Pos p = pos_on(e, row, cell), q = buf_clamp(e->b, p);
				int sub, x = cell_in(e, p, &sub);
				if (pos_cmp(p, q) || row_of(e, k) + sub != row || (e->room && x > e->room))
					bad = g_strdup_printf("step %d: row %d cell %d says %d:%d, which is on row %d at %d", i, row, cell, p.line, p.col,
							      row_of(e, k) + sub, x);
			}
		}
	}
	g_rand_free(r);
	adjust(e);
	gtk_widget_queue_draw(GTK_WIDGET(e));
	return bad;
}

void edit_look_changed(void)
{
	for (GSList *l = all; l; l = l->next)
		((Edit *)l->data)->top = ((Edit *)l->data)->b ? edit_top(l->data) : 0;
	font_drop();
	for (GSList *l = all; l; l = l->next) {
		Edit *e = l->data;
		if (!e->b)
			continue;
		font_need(GTK_WIDGET(e));
		wrap_again(e);
		adjust(e);
		if (e->adj[1])
			gtk_adjustment_set_value(e->adj[1], row_of(e, e->top) * (double)F.lh);
		gtk_widget_queue_draw(GTK_WIDGET(e));
	}
}

static void set_adj(Edit *e, int k, GtkAdjustment *a)
{
	if (a && a == e->adj[k])
		return;
	if (e->adj[k]) {
		g_signal_handlers_disconnect_by_func(e->adj[k], on_scrolled, e);
		g_object_unref(e->adj[k]);
	}
	e->adj[k] = g_object_ref_sink(a ? a : gtk_adjustment_new(0, 0, 0, 0, 0, 0));
	g_signal_connect(e->adj[k], "value-changed", G_CALLBACK(on_scrolled), e);
	adjust(e);
}

static void edit_set_property(GObject *o, guint id, const GValue *v, GParamSpec *ps)
{
	(void)ps;
	Edit *e = LATHE_EDIT(o);
	if (id == P_HADJ || id == P_VADJ)
		set_adj(e, id - P_HADJ, g_value_get_object(v));
	else
		e->policy[id - P_HPOL] = (guint)g_value_get_enum(v);
}

static void edit_get_property(GObject *o, guint id, GValue *v, GParamSpec *ps)
{
	(void)ps;
	Edit *e = LATHE_EDIT(o);
	if (id == P_HADJ || id == P_VADJ)
		g_value_set_object(v, e->adj[id - P_HADJ]);
	else
		g_value_set_enum(v, (int)e->policy[id - P_HPOL]);
}

static void edit_dispose(GObject *o)
{
	Edit *e = LATHE_EDIT(o);
	all = g_slist_remove(all, e);
	if (e->b)
		buf_unlisten(e->b, on_changed, e);
	e->b = NULL;
	e->access = NULL;
	guint *t[] = {&e->blink, &e->idle, &e->drag_timer};
	for (guint i = 0; i < G_N_ELEMENTS(t); i++) {
		if (*t[i])
			g_source_remove(*t[i]);
		*t[i] = 0;
	}
	for (int k = 0; k < 2; k++)
		if (e->adj[k]) {
			g_signal_handlers_disconnect_by_func(e->adj[k], on_scrolled, e);
			g_clear_object(&e->adj[k]);
		}
	G_OBJECT_CLASS(edit_parent_class)->dispose(o);
}

static void edit_finalize(GObject *o)
{
	Edit *e = LATHE_EDIT(o);
	g_array_free(e->cur, TRUE);
	g_array_free(e->folds, TRUE);
	g_array_free(e->wraps, TRUE);
	if (B.e == e)
		B.e = NULL;
	g_object_unref(e->im);
	G_OBJECT_CLASS(edit_parent_class)->finalize(o);
}

static void edit_class_init(EditClass *k)
{
	GObjectClass *o = G_OBJECT_CLASS(k);
	GtkWidgetClass *w = GTK_WIDGET_CLASS(k);
	o->set_property = edit_set_property;
	o->get_property = edit_get_property;
	o->dispose = edit_dispose;
	o->finalize = edit_finalize;
	w->realize = edit_realize;
	w->unrealize = edit_unrealize;
	w->size_allocate = edit_allocate;
	w->get_preferred_width = edit_want_width;
	w->get_preferred_height = edit_want_height;
	w->style_updated = edit_style;
	w->draw = edit_draw;
	w->key_press_event = edit_key_press;
	w->key_release_event = edit_key_release;
	w->focus_in_event = w->focus_out_event = edit_focus;
	w->button_press_event = w->button_release_event = edit_button;
	w->motion_notify_event = edit_motion;
	w->query_tooltip = edit_tooltip;
	g_object_class_override_property(o, P_HADJ, "hadjustment");
	g_object_class_override_property(o, P_VADJ, "vadjustment");
	g_object_class_override_property(o, P_HPOL, "hscroll-policy");
	g_object_class_override_property(o, P_VPOL, "vscroll-policy");
	GType t = G_TYPE_FROM_CLASS(k);
	signals[MOVED] = g_signal_new("moved", t, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
	signals[TYPED] = g_signal_new("typed", t, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_UINT);
	signals[DEFINITION] = g_signal_new("definition", t, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
	signals[CONTEXT] = g_signal_new("context", t, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_POINTER);
	gtk_widget_class_set_css_name(w, "code-editor");
	gtk_widget_class_set_accessible_type(w, edit_access_get_type());
}

static void edit_init(Edit *e)
{
	gtk_widget_set_can_focus(GTK_WIDGET(e), TRUE);
	gtk_widget_set_has_window(GTK_WIDGET(e), TRUE);
	gtk_widget_set_has_tooltip(GTK_WIDGET(e), TRUE);
	e->cur = g_array_new(FALSE, FALSE, sizeof(Caret));
	Caret c = {{0, 0}, {0, 0}, -1};
	g_array_append_val(e->cur, c);
	e->folds = g_array_new(FALSE, FALSE, sizeof(Fold));
	e->wraps = g_array_new(FALSE, FALSE, sizeof(Wrap));
	e->lit = TRUE;
	e->im = gtk_im_multicontext_new();
	gtk_im_context_set_use_preedit(e->im, FALSE);
	g_signal_connect(e->im, "commit", G_CALLBACK(on_commit), e);
	all = g_slist_prepend(all, e);
}

GtkWidget *edit_new(Buf *b)
{
	Edit *e = g_object_new(EDIT_TYPE, NULL);
	e->b = b;
	e->indent = buf_indent(b, edit_look.spaces ? edit_look.tab : 0);
	buf_listen(b, on_changed, e);
	return GTK_WIDGET(e);
}

Buf *edit_buf(Edit *e) { return e->b; }
int edit_indent(Edit *e) { return e->indent; }
void edit_set_indent(Edit *e, int n) { e->indent = n; }

void edit_set_find(Edit *e, const Find *f)
{
	e->find = f;
	gtk_widget_queue_draw(GTK_WIDGET(e));
}

void edit_set_problems(Edit *e, GArray *p)
{
	e->problems = p;
	gtk_widget_queue_draw(GTK_WIDGET(e));
}

void edit_set_changes(Edit *e, GArray *c)
{
	e->changes = c;
	gtk_widget_queue_draw_area(GTK_WIDGET(e), 0, 0, 4, height(e));
}

void edit_set_diff(Edit *e, GArray *d)
{
	e->diff = d;
	adjust(e);
	gtk_widget_queue_draw(GTK_WIDGET(e));
}
