/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * The view the episodes are listed in: rows all of one height, drawn by list.c, one of them chosen.
 *
 * Made for a 1 GHz G4, where a GtkTreeView took 56 ms for each step of the wheel, asking for the style and laying
 * out the words of every cell again. Here a row is drawn once into a picture of its own, kept while it's near,
 * and a scroll moves what's already on the screen (a copy in the X server, as Music's albums do) and draws only the
 * strip that comes in: one new row, mostly. Two thousand rows cost no more than ten, as nothing goes through them all.
 */
#include "podcasts.h"
#include "g4transport.h"
#include <gdk/gdkx.h>
#include <math.h>
#include <time.h>

#define KEEP 60                          /* the pictures kept: about 5 MB. More than a tall screen shows */
#define EDGE 18                          /* a row dragged this near the end scrolls the list */

static const RowsOf *of;
static GtkWidget *area, *bar;
static GtkAdjustment *adj;
static GC gc;
static GHashTable *pics;                 /* the row's number -> cairo_surface_t*; never the chosen one's */
static GdkRGBA bg, ink;                  /* what they were drawn with */
static int pic_width, pic_day, count, at = -1, top;
static guint pic_art, size_idle;
static gboolean movable;
static struct { int row, to; double y0, y; gboolean on; guint timer; } drag = {.row = -1};

static int height(void) { return gtk_widget_get_allocated_height(area); }
static int row_at(double y) { int i = (int)floor((y + top) / of->height); return y + top >= 0 && i < count ? i : -1; }

static void draw_row(int i)
{
	if (area && i >= 0 && i < count)
		gtk_widget_queue_draw_area(area, 0, i * of->height - top, gtk_widget_get_allocated_width(area), of->height);
}

void rows_changed(int i)
{
	if (!area)
		return;
	if (i < 0) {
		g_hash_table_remove_all(pics);
		gtk_widget_queue_draw(area);
	} else {
		g_hash_table_remove(pics, GINT_TO_POINTER(i));
		draw_row(i);
	}
}

/* ---- Drawing ---- */

static cairo_surface_t *picture(int i, int w)
{
	cairo_surface_t *s = g_hash_table_lookup(pics, GINT_TO_POINTER(i));
	if (s)
		return s;
	if (g_hash_table_size(pics) >= KEEP) {   /* (those far from what shows go) */
		GHashTableIter it;
		gpointer k;
		int a = top / of->height - KEEP / 4, z = (top + height()) / of->height + KEEP / 4;
		g_hash_table_iter_init(&it, pics);
		while (g_hash_table_iter_next(&it, &k, NULL))
			if (GPOINTER_TO_INT(k) < a || GPOINTER_TO_INT(k) > z)
				g_hash_table_iter_remove(&it);
	}
	s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, w, of->height);
	cairo_t *cr = cairo_create(s);
	gdk_cairo_set_source_rgba(cr, &bg);
	cairo_paint(cr);
	of->paint(cr, i, w, &ink, FALSE);
	cairo_destroy(cr);
	g_hash_table_insert(pics, GINT_TO_POINTER(i), s);
	return s;
}

static gboolean on_draw(GtkWidget *w, cairo_t *cr, gpointer u)
{
	(void)u;
	GdkRectangle clip;
	GdkRGBA b, k, accent;
	int W = gtk_widget_get_allocated_width(w);
	if (!gdk_cairo_get_clip_rectangle(cr, &clip))
		return FALSE;
	g4_colour(w, "g4_content", &b, 0xffffff);
	g4_colour(w, "g4_text", &k, 0x1d1d1f);
	g4_colour(w, "g4_accent", &accent, 0x0071eb);
	/* (another look, width or day, or a show's artwork has come: each is drawn anew) */
	time_t t = time(NULL);
	struct tm now;
	localtime_r(&t, &now);
	if (W != pic_width || now.tm_yday != pic_day || art_changes != pic_art || !gdk_rgba_equal(&b, &bg) || !gdk_rgba_equal(&k, &ink))
		g_hash_table_remove_all(pics);
	pic_width = W;
	pic_day = now.tm_yday;
	pic_art = art_changes;
	bg = b;
	ink = k;
	gdk_cairo_set_source_rgba(cr, &bg);
	cairo_paint(cr);
	for (int i = MAX(0, (clip.y + top) / of->height); i < count && i * of->height - top < clip.y + clip.height; i++) {
		int y = i * of->height - top;
		cairo_save(cr);
		cairo_translate(cr, 0, y);
		cairo_rectangle(cr, 0, 0, W, of->height);
		if (i == at) {
			GdkRGBA on;
			g4_colour(w, "g4_on_accent", &on, 0xffffff);
			if (gtk_widget_get_state_flags(w) & GTK_STATE_FLAG_BACKDROP) {    /* (another window has the keys) */
				g4_colour(w, "g4_unfocused_selection", &accent, 0xdcdcdc);
				on = ink;
			}
			cairo_clip(cr);
			gdk_cairo_set_source_rgba(cr, &accent);
			cairo_paint(cr);
			of->paint(cr, i, W, &on, TRUE);
		} else {
			cairo_set_source_surface(cr, picture(i, W), 0, 0);
			cairo_fill(cr);
		}
		cairo_restore(cr);
	}
	if (drag.on) {                           /* where it would go */
		g4_colour(w, "g4_accent", &accent, 0x0071eb);
		gdk_cairo_set_source_rgba(cr, &accent);
		cairo_rectangle(cr, 0, CLAMP(drag.to * of->height - top - 1, 0, height() - 2), W, 2);
		cairo_fill(cr);
	}
	if (of->drawn)
		of->drawn();
	return FALSE;
}

/* ---- Scrolling ---- */

static void on_value(GtkAdjustment *a, gpointer u)
{
	(void)u;
	int now = (int)lrint(gtk_adjustment_get_value(a)), dy = now - top, x0, y0;
	top = now;
	GdkWindow *w = gtk_widget_get_window(area);
	if (!dy || !w)
		return;
	int W = gtk_widget_get_allocated_width(area), H = height(), n = ABS(dy);
	GdkWindow *whole = gdk_window_get_toplevel(w);
	gboolean can = n < H && !drag.on && gtk_widget_get_mapped(area) && GDK_IS_X11_WINDOW(whole) &&
		       gtk_widget_translate_coordinates(area, gtk_widget_get_toplevel(area), 0, 0, &x0, &y0);
	/* (not with anything of the window's own over it: that would be copied too) */
	for (GList *c = can ? gdk_window_peek_children(whole) : NULL; c && can; c = c->next) {
		GdkWindow *o = c->data;
		if (o == w || !gdk_window_is_visible(o) || gdk_window_get_window_type(o) == GDK_WINDOW_CHILD)
			continue;
		int ox, oy;
		gdk_window_get_position(o, &ox, &oy);
		GdkRectangle p = {x0, y0, W, H}, q = {ox, oy, gdk_window_get_width(o), gdk_window_get_height(o)};
		can = !gdk_rectangle_intersect(&p, &q, NULL);
	}
	if (!can) {
		gtk_widget_queue_draw(area);
		return;
	}
	/* What's waiting to be drawn is taken out first and put back moved, so nothing stale stays */
	cairo_region_t *pending = gdk_window_get_update_area(w);
	Display *d = GDK_WINDOW_XDISPLAY(whole);
	Window x = GDK_WINDOW_XID(whole);
	if (!gc) {
		XGCValues v = {.graphics_exposures = True};      /* (what was under another window comes back as exposes) */
		gc = XCreateGC(d, x, GCGraphicsExposures, &v);
	}
	XCopyArea(d, x, x, gc, x0, y0 + (dy > 0 ? n : 0), W, H - n, x0, y0 + (dy > 0 ? 0 : n));
	GdkRectangle strip = {0, dy > 0 ? H - n : 0, W, n};
	gdk_window_invalidate_rect(w, &strip, FALSE);
	if (pending) {
		cairo_region_translate(pending, 0, -dy);
		gdk_window_invalidate_region(w, pending, FALSE);
		cairo_region_destroy(pending);
	}
}

static gboolean size_now(gpointer u)
{
	(void)u;
	size_idle = 0;
	int H = count * of->height, h = height();
	gtk_adjustment_configure(adj, CLAMP(gtk_adjustment_get_value(adj), 0, MAX(0, H - h)), 0, MAX(H, h), of->height, MAX(1, h - of->height), h);
	gtk_widget_set_visible(bar, H > h);
	return G_SOURCE_REMOVE;
}

static void on_allocate(GtkWidget *w, GdkRectangle *a, gpointer u)
{
	(void)w; (void)a; (void)u;
	if (!size_idle)                          /* (not while GTK is laying the window out) */
		size_idle = g_idle_add_full(GDK_PRIORITY_REDRAW - 5, size_now, NULL, NULL);
}

static gboolean on_wheel(GtkWidget *w, GdkEventScroll *e, gpointer u)
{
	(void)w; (void)u;
	double page = gtk_adjustment_get_page_size(adj), unit = pow(MAX(page, 1), 2.0 / 3.0), dx, dy = 0;
	if (e->direction == GDK_SCROLL_SMOOTH)
		gdk_event_get_scroll_deltas((GdkEvent *)e, &dx, &dy);
	else if (e->direction == GDK_SCROLL_UP || e->direction == GDK_SCROLL_DOWN)
		dy = e->direction == GDK_SCROLL_UP ? -1 : 1;
	else
		return FALSE;
	gtk_adjustment_set_value(adj, gtk_adjustment_get_value(adj) + dy * unit);
	return TRUE;
}

double rows_scrolled(void) { return gtk_adjustment_get_value(adj); }

/* ---- The one chosen ---- */

int rows_at(void) { return at; }

void rows_choose(int i, gboolean middle)
{
	if (!area || i < 0 || i >= count)
		return;
	int y = i * of->height, h = height();
	if (middle)
		gtk_adjustment_set_value(adj, y - (h - of->height) * 0.3);
	else if (y < top)
		gtk_adjustment_set_value(adj, y);
	else if (y + of->height > top + h && h > of->height)
		gtk_adjustment_set_value(adj, y + of->height - h);
	if (i == at)
		return;
	draw_row(at);
	at = i;
	draw_row(at);
	/* (what a screen reader says: the list's name is the row chosen) */
	g_autofree char *s = of->name(i);
	atk_object_set_name(gtk_widget_get_accessible(area), s);
	of->chosen();
}

void rows_set(int n, int choose, double scroll, gboolean can_move)
{
	count = n;
	movable = can_move;
	at = -1;
	drag.row = -1;
	drag.on = FALSE;
	g_hash_table_remove_all(pics);
	size_now(NULL);
	gtk_adjustment_set_value(adj, scroll >= 0 ? scroll : 0);
	gtk_widget_queue_draw(area);
	if (choose >= 0 && choose < n) {
		if (scroll >= 0) {               /* (its place in sight is as it was, whichever is chosen) */
			at = choose;
			g_autofree char *s = of->name(at);
			atk_object_set_name(gtk_widget_get_accessible(area), s);
		} else {
			rows_choose(choose, FALSE);
		}
	}
}

/* ---- The mouse ---- */

static void drag_end(void)
{
	if (drag.timer)
		g_source_remove(drag.timer);
	drag.timer = 0;
	if (drag.on)
		gtk_widget_queue_draw(area);
	drag.on = FALSE;
	drag.row = -1;
}

static void drag_to(double y)
{
	drag.y = y;
	int to = CLAMP((int)floor((y + top) / of->height + 0.5), 0, count);
	if (to != drag.to)
		gtk_widget_queue_draw(area);
	drag.to = to;
}

static gboolean drag_scroll(gpointer u)
{
	(void)u;
	int by = drag.y < EDGE ? -12 : drag.y > height() - EDGE ? 12 : 0;
	if (by) {
		gtk_adjustment_set_value(adj, gtk_adjustment_get_value(adj) + by);
		drag_to(drag.y);
	}
	return G_SOURCE_CONTINUE;
}

static gboolean on_press(GtkWidget *w, GdkEventButton *e, gpointer u)
{
	(void)u;
	int i = row_at(e->y);
	if (e->button != 1 && e->button != 3)
		return FALSE;
	gtk_widget_grab_focus(w);
	if (i < 0)
		return TRUE;
	if (e->type == GDK_2BUTTON_PRESS && e->button == 1) {
		drag_end();
		of->open(i);
	} else if (e->type == GDK_BUTTON_PRESS) {
		rows_choose(i, FALSE);
		if (gdk_event_triggers_context_menu((GdkEvent *)e) || e->button == 3) {
			of->menu(i, (GdkEvent *)e);
		} else if (movable) {
			drag.row = i;
			drag.y0 = e->y;
		}
	}
	return TRUE;
}

static gboolean on_motion(GtkWidget *w, GdkEventMotion *e, gpointer u)
{
	(void)u;
	if (drag.row < 0 || !(e->state & GDK_BUTTON1_MASK))
		return FALSE;
	if (!drag.on && gtk_drag_check_threshold(w, 0, (int)drag.y0, 0, (int)e->y)) {
		drag.on = TRUE;
		drag.to = -1;
		drag.timer = g_timeout_add(40, drag_scroll, NULL);
	}
	if (drag.on)
		drag_to(e->y);
	return TRUE;
}

static gboolean on_release(GtkWidget *w, GdkEventButton *e, gpointer u)
{
	(void)w; (void)u;
	if (e->button != 1)
		return FALSE;
	int from = drag.row, to = drag.on ? drag.to : -1;
	drag_end();
	if (from >= 0 && to >= 0 && to != from && to != from + 1)
		rows_move(from, to > from ? to - 1 : to);
	return TRUE;
}

void rows_move(int from, int to)
{
	if (from < 0 || from >= count || to < 0 || to >= count || from == to)
		return;
	of->moved(from, to);
	at = -1;
	rows_changed(-1);
	rows_choose(to, FALSE);
}

/* ---- The keys ---- */

static gboolean on_key(GtkWidget *w, GdkEventKey *e, gpointer u)
{
	(void)w; (void)u;
	guint mods = e->state & gtk_accelerator_get_default_mod_mask();
	if (e->keyval == GDK_KEY_Escape && drag.on) {
		drag_end();
		return TRUE;
	}
	if (mods == GDK_MOD1_MASK && movable && at >= 0 && (e->keyval == GDK_KEY_Up || e->keyval == GDK_KEY_Down)) {
		rows_move(at, at + (e->keyval == GDK_KEY_Up ? -1 : 1));
		return TRUE;
	}
	if (mods || !count)
		return FALSE;
	int page = MAX(1, height() / of->height - 1), to;
	switch (e->keyval) {
	case GDK_KEY_Up: case GDK_KEY_KP_Up: to = at - 1; break;
	case GDK_KEY_Down: case GDK_KEY_KP_Down: to = at + 1; break;
	case GDK_KEY_Page_Up: case GDK_KEY_KP_Page_Up: to = at - page; break;
	case GDK_KEY_Page_Down: case GDK_KEY_KP_Page_Down: to = at + page; break;
	case GDK_KEY_Home: case GDK_KEY_KP_Home: to = 0; break;
	case GDK_KEY_End: case GDK_KEY_KP_End: to = count - 1; break;
	case GDK_KEY_Return: case GDK_KEY_KP_Enter:
		if (at >= 0)
			of->open(at);
		return at >= 0;
	case GDK_KEY_Delete: case GDK_KEY_BackSpace:
		return at >= 0 && of->remove(at);
	default:
		return FALSE;
	}
	rows_choose(CLAMP(to, 0, count - 1), FALSE);
	return TRUE;
}

static gboolean on_menu_key(GtkWidget *w, gpointer u)
{
	(void)w; (void)u;
	if (at >= 0)
		of->menu(at, NULL);
	return at >= 0;
}

/* ---- Making it ---- */

static void on_flags(GtkWidget *w, GtkStateFlags was, gpointer u)
{
	(void)u;
	if ((was ^ gtk_widget_get_state_flags(w)) & GTK_STATE_FLAG_BACKDROP)
		draw_row(at);
}

static void on_style(GtkWidget *w, gpointer u) { (void)w; (void)u; rows_changed(-1); }

static void on_bar(GtkWidget *w, gpointer u) { (void)u; gdk_window_ensure_native(gtk_widget_get_window(w)); }

static void on_gone(GtkWidget *w, gpointer u)
{
	(void)w; (void)u;
	drag_end();
	if (size_idle)
		g_source_remove(size_idle);
	size_idle = 0;
	if (gc)
		XFreeGC(GDK_DISPLAY_XDISPLAY(gdk_display_get_default()), gc);
	gc = NULL;
	area = bar = NULL;
	count = 0;
	at = -1;
	g_clear_pointer(&pics, g_hash_table_destroy);
	g_clear_object(&adj);
}

GtkWidget *rows_area(void) { return area; }

GtkWidget *rows_new(const RowsOf *o)
{
	of = o;
	pics = g_hash_table_new_full(NULL, NULL, NULL, (GDestroyNotify)cairo_surface_destroy);
	adj = g_object_ref_sink(gtk_adjustment_new(0, 0, 1, of->height, 100, 1));
	GtkWidget *b = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	area = gtk_drawing_area_new();
	gtk_widget_set_can_focus(area, TRUE);
	gtk_widget_add_events(area, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK | GDK_BUTTON1_MOTION_MASK | GDK_KEY_PRESS_MASK |
					    GDK_FOCUS_CHANGE_MASK | GDK_SCROLL_MASK | GDK_SMOOTH_SCROLL_MASK);
	atk_object_set_role(gtk_widget_get_accessible(area), ATK_ROLE_LIST);
	g_signal_connect(area, "draw", G_CALLBACK(on_draw), NULL);
	g_signal_connect(area, "size-allocate", G_CALLBACK(on_allocate), NULL);
	g_signal_connect(area, "scroll-event", G_CALLBACK(on_wheel), NULL);
	g_signal_connect(area, "button-press-event", G_CALLBACK(on_press), NULL);
	g_signal_connect(area, "button-release-event", G_CALLBACK(on_release), NULL);
	g_signal_connect(area, "motion-notify-event", G_CALLBACK(on_motion), NULL);
	g_signal_connect(area, "key-press-event", G_CALLBACK(on_key), NULL);
	g_signal_connect(area, "popup-menu", G_CALLBACK(on_menu_key), NULL);
	g_signal_connect(area, "state-flags-changed", G_CALLBACK(on_flags), NULL);
	g_signal_connect(area, "style-updated", G_CALLBACK(on_style), NULL);
	g_signal_connect(area, "destroy", G_CALLBACK(on_gone), NULL);
	g_signal_connect(adj, "value-changed", G_CALLBACK(on_value), NULL);
	/* The scroll bar has a window of its own: drawn in the list's, its slider would make each step's drawing as
	 * tall as the view (GTK draws the box round all that changed). And it's laid out by itself: GtkRange asks for
	 * that at each step, which would go up through the whole window */
	bar = gtk_event_box_new();
	g_object_set(bar, "resize-mode", GTK_RESIZE_QUEUE, NULL);
	GtkWidget *s = gtk_scrollbar_new(GTK_ORIENTATION_VERTICAL, adj);
	gtk_widget_show(s);
	gtk_container_add(GTK_CONTAINER(bar), s);
	g_signal_connect(bar, "realize", G_CALLBACK(on_bar), NULL);
	gtk_widget_set_no_show_all(bar, TRUE);
	gtk_box_pack_start(GTK_BOX(b), area, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(b), bar, FALSE, FALSE, 0);
	return b;
}
