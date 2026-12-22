/* SPDX-License-Identifier: GPL-2.0-or-later */
/* g4transport.h: a player's toolbar, as Music has it: the flat glyph buttons (previous, play, next, skip) and
 * the now-playing panel in the middle. The same file in each program that has it (the first copy is
 * shell/g4transport.h). In the theme's colours, by name, so Light and Dark both.
 *
 *   g4_glyph_button("play", 20, on_play), g4_glyph_button_set(button, "pause")
 *   g4_glyph_draw(cr, "next", cx, cy, size)      play pause stop next prev back forward shuffle repeat repeat-one;
 *                                                any other goes to g4_glyph_more, if the program set it
 *   g4_panel_new(&how)                           the panel: the artwork; a name and a line under it; the time
 *                                                gone and the time left; a bar along the foot, to click or drag;
 *                                                perhaps a small glyph in each top corner
 *   gtk_widget_queue_draw(panel)                 whenever that changes: the panel asks how->now for all of it,
 *                                                and has no timer of its own
 *
 * It's one widget drawn with cairo: a tick of the time draws a few words again, and lays out nothing else. */
#ifndef G4TRANSPORT_H
#define G4TRANSPORT_H
#include <gtk/gtk.h>
#include <math.h>
#include <string.h>

/* ---- Colours: the theme's, by name ---- */

G_GNUC_UNUSED static void g4_colour(GtkWidget *w, const char *name, GdkRGBA *out, guint32 fallback)
{
	if (!gtk_style_context_lookup_color(gtk_widget_get_style_context(w), name, out))
		*out = (GdkRGBA){((fallback >> 16) & 255) / 255.0, ((fallback >> 8) & 255) / 255.0, (fallback & 255) / 255.0, 1};
}

G_GNUC_UNUSED static gboolean g4_dark(GtkWidget *w)
{
	GdkRGBA c;
	g4_colour(w, "g4_window", &c, 0xececec);
	return 0.2126 * c.red + 0.7152 * c.green + 0.0722 * c.blue < 0.5;
}

static void g4_ink(cairo_t *cr, const GdkRGBA *c, double alpha)
{
	cairo_set_source_rgba(cr, c->red, c->green, c->blue, c->alpha * alpha);
}

static void g4_rounded(cairo_t *cr, double x, double y, double w, double h, double r)
{
	cairo_new_sub_path(cr);
	cairo_arc(cr, x + w - r, y + r, r, -G_PI / 2, 0);
	cairo_arc(cr, x + w - r, y + h - r, r, 0, G_PI / 2);
	cairo_arc(cr, x + r, y + h - r, r, G_PI / 2, G_PI);
	cairo_arc(cr, x + r, y + r, r, G_PI, 3 * G_PI / 2);
	cairo_close_path(cr);
}

/* Words in Inter, from x (align 0), centred on x (1) or ending at x (2), their top at y; returns the width. */
static double g4_words(cairo_t *cr, const char *s, double x, double y, double max_w, double px, int weight, int align)
{
	PangoLayout *l = pango_cairo_create_layout(cr);
	PangoFontDescription *d = pango_font_description_from_string("Inter");
	pango_font_description_set_absolute_size(d, px * PANGO_SCALE);
	pango_font_description_set_weight(d, weight);
	pango_layout_set_font_description(l, d);
	pango_font_description_free(d);
	pango_layout_set_text(l, s ? s : "", -1);
	pango_layout_set_ellipsize(l, PANGO_ELLIPSIZE_END);
	pango_layout_set_width(l, (int)(MAX(1, max_w) * PANGO_SCALE));
	pango_layout_set_single_paragraph_mode(l, TRUE);
	int w, h;
	pango_layout_get_pixel_size(l, &w, &h);
	cairo_move_to(cr, align == 1 ? x - w / 2.0 : align == 2 ? x - w : x, y);
	pango_cairo_show_layout(cr, l);
	g_object_unref(l);
	return w;
}

G_GNUC_UNUSED static char *g4_clock_text(double s, gboolean minus)
{
	int t = (int)floor(fabs(s) + (minus ? 0.999 : 0));
	if (t >= 3600)
		return g_strdup_printf("%s%d:%02d:%02d", minus ? "-" : "", t / 3600, t / 60 % 60, t % 60);
	return g_strdup_printf("%s%d:%02d", minus ? "-" : "", t / 60, t % 60);
}

/* The program's own glyphs, by name (a note, a microphone), if it has any */
static void (*g4_glyph_more)(cairo_t *cr, const char *g, double cx, double cy, double s);

static void g4_glyph_draw(cairo_t *cr, const char *g, double cx, double cy, double s)
{
	if (!strcmp(g, "play")) {
		cairo_move_to(cr, cx - s * 0.30, cy - s * 0.42);
		cairo_line_to(cr, cx + s * 0.44, cy);
		cairo_line_to(cr, cx - s * 0.30, cy + s * 0.42);
		cairo_close_path(cr);
		cairo_fill(cr);
	} else if (!strcmp(g, "pause")) {
		cairo_rectangle(cr, cx - s * 0.30, cy - s * 0.40, s * 0.20, s * 0.80);
		cairo_rectangle(cr, cx + s * 0.10, cy - s * 0.40, s * 0.20, s * 0.80);
		cairo_fill(cr);
	} else if (!strcmp(g, "stop")) {
		cairo_rectangle(cr, cx - s * 0.30, cy - s * 0.30, s * 0.60, s * 0.60);
		cairo_fill(cr);
	} else if (!strcmp(g, "next") || !strcmp(g, "prev")) {
		double d = !strcmp(g, "next") ? 1 : -1;
		for (int i = 0; i < 2; i++) {
			double x0 = cx + d * (-s * 0.46 + i * s * 0.46);
			cairo_move_to(cr, x0, cy - s * 0.30);
			cairo_line_to(cr, x0 + d * s * 0.46, cy);
			cairo_line_to(cr, x0, cy + s * 0.30);
			cairo_close_path(cr);
		}
		cairo_fill(cr);
	} else if (!strcmp(g, "shuffle")) {
		cairo_set_line_width(cr, MAX(1.1, s * 0.1));
		cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
		double x0 = cx - s * 0.45, x1 = cx + s * 0.30, y0 = cy - s * 0.25, y1 = cy + s * 0.25;
		cairo_move_to(cr, x0, y0);
		cairo_curve_to(cr, cx, y0, cx - s * 0.1, y1, x1, y1);
		cairo_move_to(cr, x0, y1);
		cairo_curve_to(cr, cx, y1, cx - s * 0.1, y0, x1, y0);
		cairo_stroke(cr);
		for (int i = 0; i < 2; i++) {
			double y = i ? y1 : y0;
			cairo_move_to(cr, x1 + s * 0.17, y);
			cairo_line_to(cr, x1 - s * 0.02, y - s * 0.15);
			cairo_line_to(cr, x1 - s * 0.02, y + s * 0.15);
			cairo_close_path(cr);
		}
		cairo_fill(cr);
	} else if (g_str_has_prefix(g, "repeat")) {
		cairo_set_line_width(cr, MAX(1.1, s * 0.1));
		double x0 = cx - s * 0.42, x1 = cx + s * 0.42, y0 = cy - s * 0.24, y1 = cy + s * 0.24, r = s * 0.14;
		cairo_move_to(cr, cx - s * 0.18, y0);
		cairo_line_to(cr, x1 - r, y0);
		cairo_arc(cr, x1 - r, y0 + r, r, -G_PI / 2, 0);
		cairo_line_to(cr, x1, y1 - r * 0.5);
		cairo_move_to(cr, cx + s * 0.18, y1);
		cairo_line_to(cr, x0 + r, y1);
		cairo_arc(cr, x0 + r, y1 - r, r, G_PI / 2, G_PI);
		cairo_line_to(cr, x0, y0 + r * 0.5);
		cairo_stroke(cr);
		cairo_move_to(cr, cx - s * 0.18, y0 - s * 0.15);
		cairo_line_to(cr, cx - s * 0.02, y0);
		cairo_line_to(cr, cx - s * 0.18, y0 + s * 0.15);
		cairo_close_path(cr);
		cairo_move_to(cr, cx + s * 0.18, y1 - s * 0.15);
		cairo_line_to(cr, cx + s * 0.02, y1);
		cairo_line_to(cr, cx + s * 0.18, y1 + s * 0.15);
		cairo_close_path(cr);
		cairo_fill(cr);
		if (!strcmp(g, "repeat-one")) {
			cairo_set_line_width(cr, MAX(1, s * 0.09));
			cairo_move_to(cr, cx - s * 0.06, cy - s * 0.04);
			cairo_line_to(cr, cx + s * 0.03, cy - s * 0.10);
			cairo_line_to(cr, cx + s * 0.03, cy + s * 0.12);
			cairo_stroke(cr);
		}
	} else if (!strcmp(g, "back") || !strcmp(g, "forward")) {
		/* Skip back and forward: an arrow most of the way round (the seconds, if any, are the program's words) */
		double d = !strcmp(g, "forward") ? 1 : -1, r = s * 0.44;
		cairo_save(cr);
		cairo_translate(cr, cx, cy);
		cairo_scale(cr, d, 1);
		cairo_set_line_width(cr, MAX(1.3, s * 0.085));
		cairo_new_sub_path(cr);
		cairo_arc(cr, 0, s * 0.04, r, -G_PI * 0.30, G_PI * 1.42);
		cairo_stroke(cr);
		double a = -G_PI * 0.30, ax = r * cos(a), ay = s * 0.04 + r * sin(a);
		cairo_move_to(cr, ax + s * 0.17, ay + s * 0.08);
		cairo_line_to(cr, ax - s * 0.14, ay + s * 0.13);
		cairo_line_to(cr, ax + s * 0.06, ay - s * 0.19);
		cairo_close_path(cr);
		cairo_fill(cr);
		cairo_restore(cr);
	} else if (g4_glyph_more) {
		g4_glyph_more(cr, g, cx, cy, s);
	}
}

/* ---- The panel ---- */

typedef struct {
	cairo_surface_t *art;            /* at the size asked for, kept by the program; NULL: how->placeholder */
	char *title, *line;              /* (freed by the panel) */
	char *left, *right;              /* the times (freed by the panel) */
	double frac;                     /* how far along, 0..1; less than 0: no bar */
	const char *corner[2];           /* glyphs in the top corners, or NULL */
	gboolean on[2];                  /* ...in the accent */
} G4Now;

typedef struct {
	int width, height;
	/* Fill it in; FALSE: nothing plays (then only line, if set, or the empty glyph). drag: where the bar is
	 * being dragged to, 0..1, or -1. */
	gboolean (*now)(G4Now *n, int art, double drag);
	void (*go)(double frac);                 /* the bar was let go there */
	void (*corner)(int which);               /* a corner's glyph was clicked */
	const char *(*tip)(int which);           /* its tooltip */
	void (*placeholder)(cairo_t *cr, GtkWidget *w, double x, double y, double size);
	const char *empty;                       /* the glyph when nothing plays */
} G4Panel;

static struct {
	gboolean dragging;
	double frac;
	gboolean corner[2], bar;                 /* what was drawn last: what a press can land on */
} g4_panel_state;

static void g4_panel_inside(GtkWidget *wd, cairo_t *cr, int w, int h, const G4Panel *p)
{
	GdkRGBA edge, ink, ink2, ink3, accent;
	g4_colour(wd, "g4_panel_border", &edge, 0xcdcdd1);
	g4_colour(wd, "g4_text", &ink, 0x1d1d1f);
	g4_colour(wd, "g4_text_secondary", &ink2, 0x6e6e73);
	g4_colour(wd, "g4_text_tertiary", &ink3, 0xa5a5aa);
	g4_colour(wd, "g4_accent", &accent, 0x0071eb);
	int art = h - 2;
	double x0 = h + 8, x1 = w - 9, tw = x1 - x0, cx = (x0 + x1) / 2, inner = tw - 44;
	G4Now n = {.frac = -1};
	gboolean playing = p->now(&n, art, g4_panel_state.dragging ? g4_panel_state.frac : -1);
	if (n.art) {
		cairo_set_source_surface(cr, n.art, 1, 1);
		cairo_rectangle(cr, 1, 1, art, art);
		cairo_fill(cr);
	} else {
		p->placeholder(cr, wd, 1, 1, art);
	}
	g4_ink(cr, &edge, 1);
	cairo_rectangle(cr, art + 1, 1, 1, h - 2);
	cairo_fill(cr);
	for (int i = 0; i < 2; i++)
		g4_panel_state.corner[i] = playing && n.corner[i];
	g4_panel_state.bar = playing && n.frac >= 0;
	if (!playing) {
		if (n.line) {
			g4_ink(cr, &ink2, 1);
			g4_words(cr, n.line, cx, h / 2.0 - 8, tw, 12, 400, 1);
		} else if (p->empty) {
			g4_ink(cr, &ink3, 1);
			g4_glyph_draw(cr, p->empty, cx, h / 2.0, 20);
		}
	} else {
		for (int i = 0; i < 2; i++)
			if (n.corner[i]) {
				g4_ink(cr, n.on[i] ? &accent : &ink3, 1);
				g4_glyph_draw(cr, n.corner[i], i ? x1 - 6 : x0 + 6, 10, 11);
			}
		g4_ink(cr, &ink, 1);
		g4_words(cr, n.title, cx, 4, inner, 12.5, 500, 1);
		g4_ink(cr, &ink2, 1);
		g4_words(cr, n.line, cx, 21, inner - 70, 11.5, 400, 1);
		g4_ink(cr, &ink3, 1);
		if (n.left)
			g4_words(cr, n.left, x0, 22, 60, 10.5, 500, 0);
		if (n.right)
			g4_words(cr, n.right, x1, 22, 60, 10.5, 500, 2);
		if (n.frac >= 0) {
			double bx = art + 2, bw = w - bx;
			g4_ink(cr, &ink, 0.10);
			cairo_rectangle(cr, bx, h - 4, bw, 3);
			cairo_fill(cr);
			g4_ink(cr, &ink2, 1);
			cairo_rectangle(cr, bx, h - 4, bw * CLAMP(n.frac, 0, 1), 3);
			cairo_fill(cr);
		}
	}
	g_free(n.title);
	g_free(n.line);
	g_free(n.left);
	g_free(n.right);
}

static gboolean g4_panel_draw(GtkWidget *wd, cairo_t *cr, gpointer u)
{
	int w = gtk_widget_get_allocated_width(wd), h = gtk_widget_get_allocated_height(wd);
	GdkRGBA bg, edge;
	g4_colour(wd, "g4_panel", &bg, 0xfafafb);
	g4_colour(wd, "g4_panel_border", &edge, 0xcdcdd1);
	g4_rounded(cr, 0.5, 0.5, w - 1, h - 1, 4);
	g4_ink(cr, &bg, 1);
	cairo_fill_preserve(cr);
	cairo_save(cr);
	cairo_clip(cr);
	g4_panel_inside(wd, cr, w, h, u);
	cairo_restore(cr);
	g4_rounded(cr, 0.5, 0.5, w - 1, h - 1, 4);
	g4_ink(cr, &edge, 1);
	cairo_set_line_width(cr, 1);
	cairo_stroke(cr);
	return FALSE;
}

/* Where a press lands: 0 and 1 a corner, 2 the bar (and how far along), -1 nothing */
static int g4_panel_hit(GtkWidget *wd, double x, double y, double *frac)
{
	int w = gtk_widget_get_allocated_width(wd), h = gtk_widget_get_allocated_height(wd);
	double bx = h, bw = w - bx;
	if (frac)
		*frac = CLAMP((x - bx) / bw, 0, 1);
	if (g4_panel_state.bar && y >= h - 11 && x >= bx)
		return 2;
	if (g4_panel_state.corner[0] && y < 20 && x >= h + 6 && x <= h + 24)
		return 0;
	if (g4_panel_state.corner[1] && y < 20 && x >= w - 25 && x <= w - 5)
		return 1;
	return -1;
}

static gboolean g4_panel_press(GtkWidget *w, GdkEventButton *e, gpointer u)
{
	const G4Panel *p = u;
	if (e->button != 1 || e->type != GDK_BUTTON_PRESS)
		return FALSE;
	int hit = g4_panel_hit(w, e->x, e->y, &g4_panel_state.frac);
	if (hit == 2) {
		g4_panel_state.dragging = TRUE;
		gtk_widget_queue_draw(w);
	} else if (hit >= 0 && p->corner) {
		p->corner(hit);
	}
	return TRUE;
}

static gboolean g4_panel_motion(GtkWidget *w, GdkEventMotion *e, gpointer u)
{
	(void)u;
	if (g4_panel_state.dragging) {
		g4_panel_hit(w, e->x, e->y, &g4_panel_state.frac);
		gtk_widget_queue_draw(w);
	}
	return TRUE;
}

static gboolean g4_panel_release(GtkWidget *w, GdkEventButton *e, gpointer u)
{
	(void)e;
	const G4Panel *p = u;
	if (!g4_panel_state.dragging)
		return FALSE;
	g4_panel_state.dragging = FALSE;
	p->go(g4_panel_state.frac);
	gtk_widget_queue_draw(w);
	return TRUE;
}

static gboolean g4_panel_tooltip(GtkWidget *w, int x, int y, gboolean kb, GtkTooltip *tip, gpointer u)
{
	(void)kb;
	const G4Panel *p = u;
	int hit = g4_panel_hit(w, x, y, NULL);
	const char *t = (hit == 0 || hit == 1) && p->tip ? p->tip(hit) : NULL;
	if (t)
		gtk_tooltip_set_text(tip, t);
	return t != NULL;
}

G_GNUC_UNUSED static GtkWidget *g4_panel_new(const G4Panel *p)
{
	GtkWidget *d = gtk_drawing_area_new();
	gtk_widget_set_size_request(d, p->width, p->height);
	gtk_widget_set_valign(d, GTK_ALIGN_CENTER);
	gtk_widget_add_events(d, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK | GDK_POINTER_MOTION_MASK);
	gtk_widget_set_has_tooltip(d, TRUE);
	g_signal_connect(d, "draw", G_CALLBACK(g4_panel_draw), (gpointer)p);
	g_signal_connect(d, "button-press-event", G_CALLBACK(g4_panel_press), (gpointer)p);
	g_signal_connect(d, "motion-notify-event", G_CALLBACK(g4_panel_motion), (gpointer)p);
	g_signal_connect(d, "button-release-event", G_CALLBACK(g4_panel_release), (gpointer)p);
	g_signal_connect(d, "query-tooltip", G_CALLBACK(g4_panel_tooltip), (gpointer)p);
	return d;
}

/* ---- Glyph buttons ---- */

typedef struct {
	char *glyph;
	int size;
	void (*clicked)(void);
} G4Glyph;

static gboolean g4_glyph_on_draw(GtkWidget *w, cairo_t *cr, G4Glyph *g)
{
	GtkWidget *b = gtk_widget_get_parent(w);
	GtkStyleContext *sc = gtk_widget_get_style_context(b);
	GdkRGBA c;
	gtk_style_context_get_color(sc, gtk_style_context_get_state(sc), &c);
	gdk_cairo_set_source_rgba(cr, &c);
	int W = gtk_widget_get_allocated_width(w), H = gtk_widget_get_allocated_height(w);
	g4_glyph_draw(cr, g->glyph, W / 2.0 + (!strcmp(g->glyph, "play") ? 1 : 0), H / 2.0, g->size);
	return FALSE;
}

static void g4_glyph_on_clicked(GtkButton *b, G4Glyph *g)
{
	(void)b;
	if (g->clicked)
		g->clicked();
}

static void g4_glyph_free(G4Glyph *g)
{
	g_free(g->glyph);
	g_free(g);
}

G_GNUC_UNUSED static GtkWidget *g4_glyph_button(const char *glyph, int size, void (*clicked)(void))
{
	G4Glyph *g = g_new0(G4Glyph, 1);
	g->glyph = g_strdup(glyph);
	g->size = size;
	g->clicked = clicked;
	GtkWidget *b = gtk_button_new();
	gtk_style_context_add_class(gtk_widget_get_style_context(b), "g4-glyph-button");
	gtk_style_context_add_class(gtk_widget_get_style_context(b), "transport");
	gtk_widget_set_can_focus(b, FALSE);
	gtk_widget_set_valign(b, GTK_ALIGN_CENTER);
	GtkWidget *d = gtk_drawing_area_new();
	gtk_widget_set_size_request(d, size + 8, size + 4);
	g_signal_connect(d, "draw", G_CALLBACK(g4_glyph_on_draw), g);
	gtk_container_add(GTK_CONTAINER(b), d);
	g_object_set_data_full(G_OBJECT(b), "glyph", g, (GDestroyNotify)g4_glyph_free);
	g_signal_connect(b, "clicked", G_CALLBACK(g4_glyph_on_clicked), g);
	return b;
}

G_GNUC_UNUSED static void g4_glyph_button_set(GtkWidget *b, const char *glyph)
{
	G4Glyph *g = g_object_get_data(G_OBJECT(b), "glyph");
	if (g && strcmp(g->glyph, glyph)) {
		g_free(g->glyph);
		g->glyph = g_strdup(glyph);
		gtk_widget_queue_draw(b);
	}
}
#endif
