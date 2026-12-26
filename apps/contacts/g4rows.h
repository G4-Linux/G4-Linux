/* SPDX-License-Identifier: GPL-2.0-or-later */
/* g4rows.h: a long list, of which only the rows that are seen are made. A GtkListBox or a GtkFlowBox wants a widget
 * for each of its rows. An empty one costs next to nothing, but what's in it, its labels, their styles and letters,
 * takes some 9 ms on a G4: with hundreds of rows, seconds before the window comes. With this each entry has its row at
 * once, empty and as high as it's going to be, so the list has its full length, and every row its place, from the
 * beginning. What's in a row is made when it comes near the window; one that never does stays empty.
 * A short list, G4_ROWS_FEW rows at most, has them all filled at once, and nothing of the rest is set up.
 * The same file in each program that has it.
 *
 *   g4_rows_start(rows, box, items, whose, fill, text, title, kind)
 *                               a row in the empty BOX for each of ITEMS (a GPtrArray, which it takes), in their
 *                               order. WHOSE notes on a new, empty one which item it's for; FILL puts in what it
 *                               shows; TEXT says that in words (to free), for a screen reader that asks about an empty
 *                               one. TITLE (or NULL) puts its title into a layout, as FILL does into the label that
 *                               it sets as the row's "g4-title". KIND (or NULL) says 0 or 1: those with a picture,
 *                               say, may be higher than the others. Those in sight are filled when it returns.
 *   g4_rows_forget(rows, item)  the item goes away before the list is made again
 *   g4_rows_stop(rows)          before the old rows go, and when the window does
 *   g4_rows_empty(rows)         how many are still empty (for the tests)
 * and for clicks that come while the list is made again:
 *   g4_click_watch(click, box, name, chosen)
 *                               once. NAME says (to free) who or what a row is about; CHOSEN is told that name when it
 *                               was clicked on, with the event if that was with the right button
 *   g4_click_again(click)       before the old rows go
 *
 * Filling one takes about as long as is left between two pictures. So while the list goes by quicker than anybody
 * reads, nothing is filled, and scrolling is as smooth as if all rows were there: an empty one shows its title, drawn
 * just as its label would show it, which takes a small part of that time. As soon as it stands still, all that's in
 * sight is filled. When it's scrolled as one reads, each row is filled before it comes into sight: those a window's
 * height above and below are filled when there's nothing else to do. A jump to the list's end shows the titles there at
 * once, whatever is in between, and the rest with the next picture.
 *
 * How high an empty one is going to be is known, not guessed: its lines are single ones, cut off where the list ends,
 * so those in sight tell it for each kind. Only letters that another font has to lend (Chinese ones, say) can make
 * a row a little higher; when such a one is filled above the window, what's in the window stays where it is. */
#pragma once

#include <gtk/gtk.h>
#include <gtk/gtk-a11y.h>

#include <math.h>

#define G4_ROWS_FEW 40
#define G4_ROWS_MS 8            /* so long at most with one picture while it moves: a row or two on a G4 */
#define G4_ROWS_STILL_MS 50     /* ...and while it doesn't: all that's in sight, or nearly */
#define G4_ROWS_READ 10         /* when more new ones than that come a second, nobody reads more than titles */
#define G4_ROWS_STILL 40        /* it stands still once it hasn't moved for so many ms */

/* How the title of an empty row is drawn: as in a filled one of its kind. */
typedef struct {
	PangoLayout *layout;
	int x, y;               /* its place in the row */
	GdkRGBA colour;
	GtkStateFlags state;    /* of the row that it's the colour in */
} G4RowsTitle;

typedef struct {
	GtkWidget *box;
	GPtrArray *items;       /* or NULL: no list, or a short one */
	void (*fill)(GtkWidget *row, gpointer item);
	char *(*text)(gpointer item);
	void (*title)(PangoLayout *layout, gpointer item);
	guint (*kind)(gpointer item);
	int wide[2], high[2];   /* a filled one's, of each kind */
	G4RowsTitle like[2];
	GQueue alone;           /* rows just filled (G4RowsAlone), each laid out by itself */
	int width;              /* the box's: the titles are cut off by it */
	GdkFrameClock *clock;
	guint id;               /* fills those above and below */
	guint later;            /* it stands still, if nothing moves before that */
	gboolean waited;        /* ...a second time */
	gboolean look;          /* scrolled, or laid out: are there empty ones in sight? */
	gboolean early;         /* ...and it's before GTK styles what's new for this picture */
	gboolean hidden;        /* set by the program: the list isn't shown now, so none are in sight at first */
	double was, step;       /* where it was at the last picture, and how far it had moved by then */
	int fast;               /* for how many pictures it's gone by quicker than one reads */
	gint64 moved;
	gint64 beside;          /* the picture after which one above or below was filled */
} G4Rows;

typedef struct {
	G4Rows *r;
	double at, from, to;    /* the window's top, and where rows are to be filled */
	gint64 until;
	gboolean end;           /* it's at the list's end, and stays there */
	gboolean one;           /* just one row */
	guint left;
	int shift;
} G4RowsLook;

/* Which item a row is for: it knows the place in the list. NULL if the item, or the whole list, has gone. */
static gpointer g4_rows_item(GtkWidget *row)
{
	G4Rows *r = g_object_get_data(G_OBJECT(row), "g4-rows");
	guint place = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(row), "g4-place"));
	return r && r->items && place && place <= r->items->len ? r->items->pdata[place - 1] : NULL;
}

static gboolean g4_rows_is_empty(GtkWidget *row)
{
	return !gtk_bin_get_child(GTK_BIN(row)) && g4_rows_item(row);
}

static guint g4_rows_kind(G4Rows *r, gpointer item)
{
	return r->kind && item && r->kind(item) ? 1 : 0;
}

static void g4_rows_fill_one(G4Rows *r, GtkWidget *row)
{
	r->fill(row, g4_rows_item(row));
	gtk_widget_set_size_request(row, -1, -1);
	g_object_set_data(G_OBJECT(row), "g4-said", NULL);
}

/* ---- What an empty row says and shows ---- */

/* A screen reader asks a row for its name. A filled one has none, as in every list: its labels speak for themselves.
 * An empty one has no labels, so it says what they would. No name is ever set or taken away: a reader is told of
 * that, and would say a row again that's filled while it has the focus. */
static const char *g4_rows_said(AtkObject *o)
{
	const char *name = ATK_OBJECT_CLASS(g_type_class_peek_parent(ATK_OBJECT_GET_CLASS(o)))->get_name(o);
	GtkWidget *row = gtk_accessible_get_widget(GTK_ACCESSIBLE(o));
	G4Rows *r = row ? g_object_get_data(G_OBJECT(row), "g4-rows") : NULL;
	if ((name && *name) || !r || !r->text || !g4_rows_is_empty(row))
		return name;
	if (!g_object_get_data(G_OBJECT(row), "g4-said"))
		g_object_set_data_full(G_OBJECT(row), "g4-said", r->text(g4_rows_item(row)), g_free);
	return g_object_get_data(G_OBJECT(row), "g4-said");
}

static void g4_rows_forget_titles(G4Rows *r)
{
	g_clear_object(&r->like[0].layout);
	g_clear_object(&r->like[1].layout);
}

typedef struct {
	G4Rows *r;
	guint kind;
	GtkWidget *row, *label;
} G4RowsFind;

static void g4_rows_find(GtkWidget *row, gpointer data)
{
	G4RowsFind *f = data;
	GtkWidget *label = f->label ? NULL : g_object_get_data(G_OBJECT(row), "g4-title");
	if (label && gtk_bin_get_child(GTK_BIN(row)) && gtk_widget_get_mapped(label) && gtk_widget_get_allocated_width(label) > 1 &&
	    !(gtk_widget_get_state_flags(row) & GTK_STATE_FLAG_SELECTED) && g4_rows_kind(f->r, g4_rows_item(row)) == f->kind) {
		f->row = row;
		f->label = label;
	}
}

/* How the title of this empty row is drawn, or NULL: there's no filled one like it (that isn't the chosen one, whose
 * letters have another colour). */
static G4RowsTitle *g4_rows_like(G4Rows *r, GtkWidget *row)
{
	guint k = g4_rows_kind(r, g4_rows_item(row));
	G4RowsTitle *t = &r->like[k];
	GtkStateFlags state = gtk_widget_get_state_flags(row);
	if (t->layout && t->state == state)
		return t;
	G4RowsFind f = { r, k, NULL, NULL };
	gtk_container_foreach(GTK_CONTAINER(r->box), g4_rows_find, &f);
	if (!f.label)
		return NULL;
	GtkAllocation a;
	int x, y, lx, ly;
	gtk_widget_get_allocation(f.label, &a);
	gtk_label_get_layout_offsets(GTK_LABEL(f.label), &lx, &ly);
	gtk_widget_translate_coordinates(f.label, f.row, 0, 0, &x, &y);
	t->x = x + lx - a.x;
	t->y = y + ly - a.y;
	g_clear_object(&t->layout);
	t->layout = pango_layout_copy(gtk_label_get_layout(GTK_LABEL(f.label)));
	GtkStyleContext *c = gtk_widget_get_style_context(state & GTK_STATE_FLAG_SELECTED ? row : f.label);
	gtk_style_context_save(c);
	gtk_style_context_set_state(c, state);
	gtk_style_context_get_color(c, state, &t->colour);
	gtk_style_context_restore(c);
	t->state = state;
	return t;
}

static gboolean g4_rows_draw(GtkWidget *row, cairo_t *cr)
{
	gboolean done = GTK_WIDGET_CLASS(g_type_class_peek_parent(GTK_WIDGET_GET_CLASS(row)))->draw(row, cr);
	G4Rows *r = g_object_get_data(G_OBJECT(row), "g4-rows");
	G4RowsTitle *t = r && r->title && g4_rows_is_empty(row) ? g4_rows_like(r, row) : NULL;
	if (t) {
		r->title(t->layout, g4_rows_item(row));
		gdk_cairo_set_source_rgba(cr, &t->colour);
		cairo_move_to(cr, t->x, t->y);
		pango_cairo_show_layout(cr, t->layout);
	}
	return done;
}

static void g4_rows_said_class(gpointer class, gpointer data)
{
	(void)data;
	ATK_OBJECT_CLASS(class)->get_name = g4_rows_said;
}

static void g4_rows_class(gpointer class, gpointer said)
{
	gtk_widget_class_set_accessible_type(class, GPOINTER_TO_SIZE(said));
	GTK_WIDGET_CLASS(class)->draw = g4_rows_draw;
}

static GType g4_rows_type(GType of, const char *name, GClassInitFunc init, gpointer data)
{
	GTypeQuery q;
	g_type_query(of, &q);
	GTypeInfo info = { .class_size = (guint16)q.class_size, .class_init = init, .class_data = data, .instance_size = (guint16)q.instance_size };
	return g_type_register_static(of, name, &info, 0);
}

static GtkWidget *g4_rows_new(GtkWidget *box)
{
	static GType types[2];
	int card = GTK_IS_FLOW_BOX(box);
	if (!types[card]) {
		GType said = g4_rows_type(card ? GTK_TYPE_FLOW_BOX_CHILD_ACCESSIBLE : GTK_TYPE_LIST_BOX_ROW_ACCESSIBLE,
					  card ? "G4RowsCardSaid" : "G4RowsRowSaid", g4_rows_said_class, NULL);
		types[card] = g4_rows_type(card ? GTK_TYPE_FLOW_BOX_CHILD : GTK_TYPE_LIST_BOX_ROW,
					   card ? "G4RowsCard" : "G4RowsRow", g4_rows_class, GSIZE_TO_POINTER(said));
	}
	return g_object_new(types[card], NULL);
}

/* A new row at the end, which isn't shown yet. If the list is on the screen and the row is shown already, GTK declares the styles
 * of all the others invalid and works them out again, for each new one: some 200,000 for 700 rows. If all are there before the
 * first is shown, it's 700. And a GtkContainer has each one counted among the others, to tell a screen reader: where none can ask
 * (NO_AT_BRIDGE=1, as our desktop sets it) it goes straight into the list. Where one may, all is as GTK does it, one after the
 * other. (It pays for rows as light as these. Where they're full when they're added, they are what takes the time.) */
static void g4_rows_add(GtkWidget *box, GtkWidget *row)
{
	if (g_strcmp0(g_getenv("NO_AT_BRIDGE"), "1")) {
		gtk_widget_show(row);
		gtk_container_add(GTK_CONTAINER(box), row);
	} else if (GTK_IS_FLOW_BOX(box)) {
		gtk_flow_box_insert(GTK_FLOW_BOX(box), row, -1);
	} else {
		gtk_list_box_insert(GTK_LIST_BOX(box), row, -1);
	}
}

/* Then all of them are shown, before anything is drawn. For each one GTK looks for the next that's shown already, so it goes from
 * the end up; and some at a time, because the first of them gets a heading that's thrown away when the one before it is shown. */
static void g4_rows_show(GtkWidget **rows, guint n)
{
	for (guint end = n; end; ) {
		guint from = end - MIN(end, 32);
		for (guint i = from; i < end; i++)
			gtk_widget_show(rows[i]);
		end = from;
	}
}

/* ---- Filling those that are seen ---- */

static GtkWidget *g4_rows_at(G4Rows *r, int i, GtkAllocation *a)
{
	GtkWidget *row = GTK_IS_LIST_BOX(r->box) ? GTK_WIDGET(gtk_list_box_get_row_at_index(GTK_LIST_BOX(r->box), i)) :
						   GTK_WIDGET(gtk_flow_box_get_child_at_index(GTK_FLOW_BOX(r->box), i));
	if (row)
		gtk_widget_get_allocation(row, a);
	return row;
}

/* A filled row is as high as it was while it was empty. So only that row is laid out, and not the whole list and window
 * once more for each few, which took longer than filling them. For that it's by itself (GTK_RESIZE_QUEUE) from before
 * it's filled until its labels have their styles. And it's laid out here, in g4_rows_settle(): GTK would do it before
 * the styles are there, and then once more. */
typedef struct {
	GtkWidget *row;
	gint64 styled, laid;    /* the pictures in which it gets its styles, and was laid out */
} G4RowsAlone;

static void g4_rows_alone_mode(GtkWidget *row, GtkResizeMode mode)
{
G_GNUC_BEGIN_IGNORE_DEPRECATIONS
	gtk_container_set_resize_mode(GTK_CONTAINER(row), mode);
G_GNUC_END_IGNORE_DEPRECATIONS
}

static void g4_rows_alone_free(gpointer data)
{
	G4RowsAlone *o = data;
	g_object_unref(o->row);
	g_free(o);
}

/* Lays out just this row, in its place; FALSE if it doesn't fit there. */
static gboolean g4_rows_lay_out(G4Rows *r, GtkWidget *row)
{
	GtkAllocation a;
	int wide, low, high;
	gtk_widget_get_allocation(row, &a);
	gtk_widget_get_preferred_width(row, &wide, NULL);
	gtk_widget_get_preferred_height_for_width(row, a.width, &low, &high);
	if (wide > a.width || (GTK_IS_LIST_BOX(r->box) ? low : high) != a.height)
		return FALSE;
	gtk_widget_size_allocate(row, &a);
	return TRUE;
}

/* With each picture, once GTK has laid out what it had to. */
static void g4_rows_settle(GdkFrameClock *clock, gpointer data)
{
	G4Rows *r = data;
	gint64 now = gdk_frame_clock_get_frame_counter(clock);
	gboolean more = FALSE;
	for (GList *l = r->alone.head, *next; l; l = next) {
		G4RowsAlone *o = l->data;
		next = l->next;
		gboolean here = gtk_widget_get_parent(o->row) == r->box;
		if (here && o->styled > now) {
			if (o->laid != now)
				g4_rows_lay_out(r, o->row);
			o->laid = now;
			more = TRUE;
			continue;
		}
		/* (going back to normal asks for a layout too, but a row that waits for one already doesn't pass that on) */
		gtk_widget_queue_resize(o->row);
		g4_rows_alone_mode(o->row, GTK_RESIZE_PARENT);
		if (here && !g4_rows_lay_out(r, o->row))
			gtk_widget_queue_resize(o->row);        /* (another font's letters: the whole list after all) */
		g_signal_handlers_unblock_matched(clock, G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL, o->row);
		g4_rows_alone_free(o);
		g_queue_delete_link(&r->alone, l);
	}
	if (more)
		gdk_frame_clock_request_phase(clock, GDK_FRAME_CLOCK_PHASE_UPDATE);
}

static void g4_rows_look_at(GtkWidget *row, G4RowsLook *l)
{
	GtkAllocation a;
	gtk_widget_get_allocation(row, &a);
	if (a.y < 0 || a.height <= 1 || !g4_rows_is_empty(row))
		return;
	if (g_get_monotonic_time() >= l->until) {
		l->left++;
		return;
	}
	if (l->one)
		l->until = 0;
	GdkFrameClock *clock = l->r->clock;
	G4RowsAlone *o = g_new0(G4RowsAlone, 1);
	o->row = g_object_ref(row);
	o->laid = -1;
	g4_rows_alone_mode(row, GTK_RESIZE_QUEUE);
	g4_rows_fill_one(l->r, row);
	g_signal_handlers_block_matched(clock, G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL, row);
	gdk_frame_clock_request_phase(clock, GDK_FRAME_CLOCK_PHASE_LAYOUT);
	/* (GTK styles what's new at a picture's "update": what only comes in the midst of that has to wait for the next) */
	o->styled = gdk_frame_clock_get_frame_counter(clock) + !l->r->early;
	g_queue_push_tail(&l->r->alone, o);
	if (a.y + a.height <= l->at || l->end) {
		/* Not as high as the others: what's in the window stays where it is. */
		int high;
		gtk_widget_get_preferred_height_for_width(row, a.width, NULL, &high);
		l->shift += high - a.height;
	}
}

/* Fills the empty rows from FROM to TO, for MS at most or just ONE; how many are left. */
static guint g4_rows_fill(G4Rows *r, GtkAdjustment *a, double from, double to, int ms, gboolean one)
{
	double at = gtk_adjustment_get_value(a), end = gtk_adjustment_get_upper(a);
	G4RowsLook l = { r, at, from, to, g_get_monotonic_time() + ms * 1000,
			 at > 0 && at + gtk_adjustment_get_page_size(a) >= end - 1, one, 0, 0 };
	/* (one is under the other: the first is looked up, or it's a walk past hundreds with each picture) */
	int i = 0, end_i = (int)r->items->len;
	GtkAllocation p;
	GtkWidget *row;
	while (i < end_i) {
		int half = (i + end_i) / 2;
		if (g4_rows_at(r, half, &p) && p.y + p.height <= from)
			i = half + 1;
		else
			end_i = half;
	}
	for (; (row = g4_rows_at(r, i, &p)) && p.y < to; i++)
		g4_rows_look_at(row, &l);
	if (l.shift && GTK_IS_LIST_BOX(r->box)) {
		if (l.shift > 0)        /* (as it's going to be once it's laid out, so that it isn't too far) */
			gtk_adjustment_set_upper(a, end + l.shift);
		gtk_adjustment_set_value(a, at + l.shift);
		r->was += l.shift;      /* (nobody scrolled) */
	}
	return l.left;
}

static GtkAdjustment *g4_rows_scroll(GtkWidget *box)
{
	GtkWidget *view = gtk_widget_get_parent(box);
	return GTK_IS_SCROLLABLE(view) ? gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(view)) : NULL;
}

static gboolean g4_rows_beside(gpointer data)
{
	G4Rows *r = data;
	GtkAdjustment *a = g4_rows_scroll(r->box);
	double at = gtk_adjustment_get_value(a), page = gtk_adjustment_get_page_size(a);
	gboolean moves = g_get_monotonic_time() - r->moved < G4_ROWS_STILL * 1000;
	if (moves) {
		/* One between two pictures: with more of them the next picture would come late. */
		gint64 now = gdk_frame_clock_get_frame_counter(r->clock);
		if (r->beside == now) {
			r->id = g_timeout_add_full(G_PRIORITY_LOW, 10, g4_rows_beside, r, NULL);
			return G_SOURCE_REMOVE;
		}
		r->beside = now;
	}
	if (g4_rows_fill(r, a, at - page, at + 2 * page, G4_ROWS_MS, moves))
		return G_SOURCE_CONTINUE;
	r->id = 0;
	return G_SOURCE_REMOVE;
}

static void g4_rows_look(G4Rows *r);

static gboolean g4_rows_still(gpointer data)
{
	G4Rows *r = data;
	gint64 still = (g_get_monotonic_time() - r->moved) / 1000;
	r->later = 0;
	if (still < G4_ROWS_STILL || (still > 2 * G4_ROWS_STILL && !r->waited)) {
		/* (That picture alone took so long: it may well go on moving with the next one.) */
		r->waited = still > 2 * G4_ROWS_STILL;
		r->later = g_timeout_add(G4_ROWS_STILL, g4_rows_still, r);
		return G_SOURCE_REMOVE;
	}
	r->fast = 0;
	g4_rows_look(r);
	return G_SOURCE_REMOVE;
}

/* With each picture, before it's laid out and drawn. */
static void g4_rows_see(GdkFrameClock *clock, gpointer data)
{
	G4Rows *r = data;
	if (!r->look || !r->items)
		return;
	GtkAdjustment *a = g4_rows_scroll(r->box);
	double at = gtk_adjustment_get_value(a), page = gtk_adjustment_get_page_size(a), far = fabs(at - r->was);
	r->look = FALSE;
	r->step = at - r->was;
	r->was = at;
	gint64 now = g_get_monotonic_time(), still = (now - r->moved) / 1000;
	int high = MAX(r->high[0] ? r->high[0] : r->high[1], 1);
	if (far > 0) {
		/* (the first of them may be a jump: that shows what's there) */
		gint64 ms = still > 60 ? still : CLAMP(still, 1, 25);           /* (it's no slower because a picture is late) */
		r->fast = still >= 500 ? 1 : far * 1000 > G4_ROWS_READ * high * ms ? r->fast + 1 : 0;
		r->moved = now;
	}
	guint left = 0;
	if (r->title && r->fast > 1) {
		if (r->id)
			g_source_remove(r->id);
		r->id = 0;
		if (far > 0 || !r->later) {
			if (r->later)
				g_source_remove(r->later);
			r->waited = FALSE;
			r->later = g_timeout_add(G4_ROWS_STILL, g4_rows_still, r);
		}
	} else {
		if (!(far > 0))
			r->fast = 0;
		left = g4_rows_fill(r, a, at, at + page, far > 0 ? G4_ROWS_MS : G4_ROWS_STILL_MS, FALSE);
		if (!left && !r->id)
			r->id = g_idle_add_full(G_PRIORITY_LOW, g4_rows_beside, r, NULL);
	}
	if (left) {
		r->look = TRUE;
		gdk_frame_clock_request_phase(clock, GDK_FRAME_CLOCK_PHASE_UPDATE);
	}
}

/* Before the picture starts, in time for the styles: the rows that come next while it scrolls (as far on as it moved the
 * last time), and what a wheel or a key has scrolled already. */
static void g4_rows_see_early(GdkFrameClock *clock, gpointer data)
{
	G4Rows *r = data;
	GtkAdjustment *a = r->items && r->step ? g4_rows_scroll(r->box) : NULL;
	r->early = TRUE;
	if (a && r->fast <= 1 && fabs(r->step) < gtk_adjustment_get_page_size(a)) {
		double at = gtk_adjustment_get_value(a), page = gtk_adjustment_get_page_size(a);
		g4_rows_fill(r, a, at + MIN(r->step, 0), at + page + MAX(r->step, 0), G4_ROWS_MS, FALSE);
	}
	r->step = 0;
	g4_rows_see(clock, r);
	r->early = FALSE;
}

/* Not from here: this may be in the middle of a layout. */
static void g4_rows_look(G4Rows *r)
{
	GdkFrameClock *clock = r->items && g4_rows_scroll(r->box) ? gtk_widget_get_frame_clock(r->box) : NULL;
	if (!clock)
		return;
	if (clock != r->clock) {
		if (r->clock)
			g_signal_handlers_disconnect_by_data(r->clock, r);
		g_set_object(&r->clock, clock);
		g_signal_connect(clock, "before-paint", G_CALLBACK(g4_rows_see_early), r);
		g_signal_connect_after(clock, "update", G_CALLBACK(g4_rows_see), r);
		g_signal_connect_after(clock, "layout", G_CALLBACK(g4_rows_settle), r);
	}
	r->look = TRUE;
	gdk_frame_clock_request_phase(clock, GDK_FRAME_CLOCK_PHASE_UPDATE);
}

static void g4_rows_scrolled(GtkAdjustment *a, gpointer data)
{
	(void)a;
	g4_rows_look(data);
}

static void g4_rows_laid_out(GtkWidget *box, GdkRectangle *place, gpointer data)
{
	G4Rows *r = data;
	(void)box;
	if (place->width != r->width)
		g4_rows_forget_titles(r);
	r->width = place->width;
	g4_rows_look(r);
}

/* (another theme, other letters, dark or light) */
static void g4_rows_restyled(GtkWidget *box, gpointer data)
{
	(void)box;
	g4_rows_forget_titles(data);
}

G_GNUC_UNUSED static void g4_rows_stop(G4Rows *r)
{
	if (r->id)
		g_source_remove(r->id);
	if (r->later)
		g_source_remove(r->later);
	r->id = r->later = 0;
	r->look = FALSE;
	r->fast = 0;
	if (r->clock)
		g_signal_handlers_disconnect_by_data(r->clock, r);
	g_clear_object(&r->clock);
	g4_rows_forget_titles(r);
	g_queue_clear_full(&r->alone, g4_rows_alone_free);
	g_clear_pointer(&r->items, g_ptr_array_unref);
}

G_GNUC_UNUSED static void g4_rows_forget(G4Rows *r, gpointer item)
{
	guint i;
	if (r->items && g_ptr_array_find(r->items, item, &i))
		r->items->pdata[i] = NULL;
}

static void g4_rows_count(GtkWidget *row, gpointer n)
{
	*(guint *)n += g4_rows_is_empty(row);
}

G_GNUC_UNUSED static guint g4_rows_empty(G4Rows *r)
{
	guint n = 0;
	if (r->items)
		gtk_container_foreach(GTK_CONTAINER(r->box), g4_rows_count, &n);
	return n;
}

/* ---- The list ---- */

/* How much of it is going to be in sight. (Not from gtk_window_get_size(): a window that isn't there yet is measured
 * by that, with all that's in it, and again when it comes.) */
static void g4_rows_window(GtkWidget *box, GtkAdjustment *a, int *width, int *height)
{
	GtkWidget *win = gtk_widget_get_toplevel(box);
	*width = gtk_widget_get_allocated_width(box);
	*height = a ? (int)gtk_adjustment_get_page_size(a) : 0;
	if ((*width <= 1 || *height <= 1) && GTK_IS_WINDOW(win)) {
		gtk_window_get_default_size(GTK_WINDOW(win), width, height);
		*width = MAX(*width, gtk_widget_get_allocated_width(win));
		*height = MAX(*height, gtk_widget_get_allocated_height(win));
	}
	if (*width <= 1)
		*width = 800;
	if (*height <= 1)
		*height = 600;
}

G_GNUC_UNUSED static void g4_rows_start(G4Rows *r, GtkWidget *box, GPtrArray *items, void (*whose)(GtkWidget *, gpointer),
					void (*fill)(GtkWidget *, gpointer), char *(*text)(gpointer),
					void (*title)(PangoLayout *, gpointer), guint (*kind)(gpointer))
{
	gboolean cards = GTK_IS_FLOW_BOX(box);
	g4_rows_stop(r);
	if (items->len <= G4_ROWS_FEW) {
		for (guint i = 0; i < items->len; i++) {
			GtkWidget *row = cards ? gtk_flow_box_child_new() : gtk_list_box_row_new();
			whose(row, items->pdata[i]);
			fill(row, items->pdata[i]);
			gtk_widget_show(row);
			gtk_container_add(GTK_CONTAINER(box), row);
		}
		g_ptr_array_unref(items);
		return;
	}

	GtkAdjustment *a = g4_rows_scroll(box);
	if (!g_object_get_data(G_OBJECT(box), "g4-rows")) {
		g_object_set_data(G_OBJECT(box), "g4-rows", r);
		g_signal_connect(box, "size-allocate", G_CALLBACK(g4_rows_laid_out), r);
		g_signal_connect(box, "style-updated", G_CALLBACK(g4_rows_restyled), r);
		if (a)
			g_signal_connect(a, "value-changed", G_CALLBACK(g4_rows_scrolled), r);
	}
	r->box = box;
	r->items = items;
	r->fill = fill;
	r->text = text;
	r->title = title;
	r->kind = kind;
	r->high[0] = r->high[1] = 0;
	r->wide[0] = r->wide[1] = -1;

	g_autofree GtkWidget **rows = g_new(GtkWidget *, items->len);
	for (guint i = 0; i < items->len; i++) {
		rows[i] = g4_rows_new(box);
		g_object_set_data(G_OBJECT(rows[i]), "g4-place", GUINT_TO_POINTER(i + 1));
		g_object_set_data(G_OBJECT(rows[i]), "g4-rows", r);
		whose(rows[i], items->pdata[i]);
		g4_rows_add(box, rows[i]);
	}
	g4_rows_show(rows, items->len);

	/* The new rows have no place yet, nor has a window that isn't there: which ones are going to be in sight? */
	int width, height;
	g4_rows_window(box, a, &width, &height);
	double at = a ? gtk_adjustment_get_value(a) : 0, y = 0;
	for (guint i = 0, beside = 0; i < items->len; i++) {
		guint k = g4_rows_kind(r, items->pdata[i]);
		if (!a || !r->high[k] || (!r->hidden && y + r->high[k] > at && y < at + height)) {
			int high, wide = -1;
			g4_rows_fill_one(r, rows[i]);
			gtk_widget_get_preferred_height(rows[i], NULL, &high);
			if (cards)
				gtk_widget_get_preferred_width(rows[i], NULL, &wide);
			/* (the lowest of those in sight: one with another font's letters is higher than most) */
			r->high[k] = MAX(r->high[k] ? MIN(r->high[k], high) : high, 1);
			r->wide[k] = MAX(r->wide[k], wide);
		}
		if (++beside >= (cards ? (guint)MAX(width / MAX(r->wide[k], 1), 1) : 1)) {
			y += r->high[k];
			beside = 0;
		}
	}
	for (guint i = 0; i < items->len; i++)
		if (g4_rows_is_empty(rows[i])) {
			guint k = g4_rows_kind(r, items->pdata[i]);
			gtk_widget_set_size_request(rows[i], r->wide[k], r->high[k]);
		}
	r->was = at;
	r->moved = 0;
	g4_rows_look(r);
}

/* ---- A click while the list is made again ---- */

/* That takes a G4 a while, and a click that comes meanwhile waits. Then the old rows have gone and the new ones have no
 * place yet, so it was nobody's. But whoever clicked saw the old list: it belongs to the row that was under the mouse
 * there, wherever that is now. The same if the button went down on an old row and comes up when it has gone. */
typedef struct {
	char *name;
	int y, high;            /* in the window that the list is scrolled in */
} G4ClickRow;

typedef struct {
	GtkWidget *box;         /* or NULL: it has gone with its window */
	char *(*name)(GtkWidget *row);
	void (*chosen)(const char *name, GdkEvent *menu);
	GArray *seen;           /* the old rows in sight (G4ClickRow), until the new ones are on the screen; or NULL */
	gboolean down;          /* a button is, */
	double y;               /* and there it went down in the box, */
	G4ClickRow meant;       /* on this one, which has gone (or its name is NULL) */
} G4Click;

static void g4_click_row_clear(gpointer row) { g_free(((G4ClickRow *)row)->name); }

static void g4_click_forget(G4Click *c) { g_clear_pointer(&c->meant.name, g_free); }

static int g4_click_at(G4Click *c, double x, double y)
{
	int at = -1;
	gtk_widget_translate_coordinates(c->box, gtk_widget_get_parent(c->box), (int)x, (int)y, NULL, &at);
	return at;
}

static void g4_click_down(GtkGestureMultiPress *g, int n, double x, double y, gpointer data)
{
	G4Click *c = data;
	(void)n;
	g4_click_forget(c);
	c->down = TRUE;
	c->y = y;
	if (!c->seen)
		return;
	gtk_gesture_set_state(GTK_GESTURE(g), GTK_EVENT_SEQUENCE_CLAIMED);      /* (nothing to find for the list itself) */
	int at = g4_click_at(c, x, y);
	for (guint i = 0; i < c->seen->len && !c->meant.name; i++) {
		G4ClickRow *row = &g_array_index(c->seen, G4ClickRow, i);
		if (at >= row->y && at < row->y + row->high)
			c->meant = (G4ClickRow){ g_strdup(row->name), row->y, row->high };
	}
	if (gtk_gesture_single_get_current_button(GTK_GESTURE_SINGLE(g)) != GDK_BUTTON_SECONDARY)
		return;
	g_autofree char *name = g_steal_pointer(&c->meant.name);
	GdkEvent *e = gtk_get_current_event();
	if (name && e)
		c->chosen(name, e);
	if (e)
		gdk_event_free(e);
}

static void g4_click_up(GtkGestureMultiPress *g, int n, double x, double y, gpointer data)
{
	G4Click *c = data;
	(void)n;
	g_autofree char *name = g_steal_pointer(&c->meant.name);
	int at = g4_click_at(c, x, y);
	c->down = FALSE;
	/* (as the list itself has it: whoever pulls the mouse off the row before letting go doesn't mean it) */
	if (name && at >= c->meant.y && at < c->meant.y + c->meant.high && gtk_gesture_single_get_current_button(GTK_GESTURE_SINGLE(g)) == GDK_BUTTON_PRIMARY)
		c->chosen(name, NULL);
}

/* (it became a drag) */
static void g4_click_not(GtkGesture *g, GdkEventSequence *s, gpointer data)
{
	G4Click *c = data;
	(void)g; (void)s;
	c->down = FALSE;
	g4_click_forget(c);
}

/* The new rows are on the screen. */
static gboolean g4_click_drawn(GtkWidget *box, cairo_t *cr, gpointer data)
{
	(void)box; (void)cr;
	g_clear_pointer(&((G4Click *)data)->seen, g_array_unref);
	return FALSE;
}

G_GNUC_UNUSED static void g4_click_watch(G4Click *c, GtkWidget *box, char *(*name)(GtkWidget *), void (*chosen)(const char *, GdkEvent *))
{
	g4_click_forget(c);
	g_clear_pointer(&c->seen, g_array_unref);       /* (another window's) */
	c->down = FALSE;
	g_set_weak_pointer(&c->box, box);
	c->name = name;
	c->chosen = chosen;
	GtkGesture *g = gtk_gesture_multi_press_new(box);
	gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(g), 0);
	gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(g), GTK_PHASE_CAPTURE);
	g_signal_connect(g, "pressed", G_CALLBACK(g4_click_down), c);
	g_signal_connect(g, "released", G_CALLBACK(g4_click_up), c);
	g_signal_connect(g, "cancel", G_CALLBACK(g4_click_not), c);
	g_object_set_data_full(G_OBJECT(box), "g4-click", g, g_object_unref);
	g_signal_connect(box, "draw", G_CALLBACK(g4_click_drawn), c);
}

/* ROW as it's on the screen; without a name if it isn't. */
static G4ClickRow g4_click_row(G4Click *c, GtkWidget *row)
{
	GtkWidget *view = gtk_widget_get_parent(c->box);
	G4ClickRow one = { NULL, 0, gtk_widget_get_allocated_height(row) };
	if (one.high > 1 && gtk_widget_get_mapped(row) && gtk_widget_translate_coordinates(row, view, 0, 0, NULL, &one.y) &&
	    one.y + one.high > 0 && one.y < gtk_widget_get_allocated_height(view))
		one.name = c->name(row);
	return one;
}

static void g4_click_note(GtkWidget *row, gpointer data)
{
	G4Click *c = data;
	G4ClickRow one = g4_click_row(c, row);
	if (one.name)
		g_array_append_val(c->seen, one);
}

G_GNUC_UNUSED static void g4_click_again(G4Click *c)
{
	if (c->box && c->down && !c->meant.name && !c->seen) {
		GtkListBoxRow *row = gtk_list_box_get_row_at_y(GTK_LIST_BOX(c->box), (int)c->y);
		if (row)
			c->meant = g4_click_row(c, GTK_WIDGET(row));
	}
	if (c->box && !gtk_widget_get_mapped(c->box))
		g_clear_pointer(&c->seen, g_array_unref);       /* (nothing of it is to be seen: another page is in its place) */
	else if (c->box && !c->seen) {          /* (else it's made again before it was on the screen: they see what they saw) */
		c->seen = g_array_new(FALSE, FALSE, sizeof(G4ClickRow));
		g_array_set_clear_func(c->seen, g4_click_row_clear);
		gtk_container_foreach(GTK_CONTAINER(c->box), g4_click_note, c);
	}
}
