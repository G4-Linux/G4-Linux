/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The road to the graphics chip: a page that draws it, with the clocks along it (g4road.h), and measures it when it's asked to.
 *
 * g4-benchmark --road does the measuring (road-run.c). It says a line and waits for one back. The page draws between the two, so its
 * drawing never falls into a sample, and it answers only while its window is in front: behind another it waits. A sample takes a fifth of
 * a second, so there are at most five drawings a second, and only of the bar, its figure and the road.
 *
 * What it measures isn't part of any result, and isn't kept or sent. */
#include "app.h"
#include "g4tr.h"
#include "g4road.h"

#include <gio/gio.h>
#include <math.h>
#include <string.h>

#define SETTLE 60		/* ms after its picture is done, for the desktop to put it on the screen (as app.c) */

enum { UP, BACK, CHIP, ROADS };
static const char *const names[ROADS] = { "up", "back", "chip" };

static struct g4_road facts;
static char *chip_name;
static GtkWidget *page, *map, *bars[ROADS], *figures[ROADS], *measured, *view, *intro, *why, *status, *b_back, *b_start, *b_stop;
static double values[ROADS];		/* MB/s; 0: not measured */
static void (*changed)(void);

static GSubprocess *work;
static GDataInputStream *says;
static gboolean shown, owed, waits, came_to_its_end;
static int on_road = -1, samples;
static guint reply_id, clock_id;
static gulong painted_id;

static const char *root(void) { const char *r = g_getenv("G4_ROAD_ROOT"); return r ? r : ""; }		/* (tests: a made-up /proc, /sys, /run and /var/log) */

gboolean road_busy(void) { return work != NULL; }
gboolean road_can(void) { return facts.there && (facts.draws == G4_DRAWS_NOUVEAU || facts.draws == G4_DRAWS_RADEON); }
int road_samples(void) { return samples; }

/* ---- Words ---- */

static char *speed_words(double v)
{
	/* (cut, not rounded: 66.7 MHz times 4 bytes is known as 266 MB/s, and AGP 4x as 1,066) */
	g_autofree char *n = v < 10 ? g4_num(v, 1) : g4_count((long long)v);
	return g_strdup_printf(_("%s MB/s"), n);
}

/* "GeForce FX Go5200", from pci.ids: what's in brackets there is the name it's sold under */
static char *name_of(unsigned vendor, unsigned device)
{
	static const char *const files[] = { "/usr/share/hwdata/pci.ids", "/usr/share/misc/pci.ids" };
	char l[400], v[16], dv[16];
	snprintf(v, sizeof v, "%04x  ", vendor & 0xffff);
	snprintf(dv, sizeof dv, "\t%04x  ", device & 0xffff);
	for (gsize i = 0; i < G_N_ELEMENTS(files); i++) {
		FILE *f = fopen(files[i], "r");
		char *name = NULL;
		gboolean in = FALSE;
		while (f && !name && fgets(l, sizeof l, f)) {
			if (l[0] != '\t' && l[0] != '#' && l[0] != '\n') {
				if (in) break;
				in = !strncmp(l, v, 6);
			} else if (in && !strncmp(l, dv, 7)) {
				char *a = strchr(l, '['), *b = a ? strchr(a, ']') : NULL;
				name = b ? g_strndup(a + 1, (gsize)(b - a - 1)) : g_strstrip(g_strdup(l + 7));
			}
		}
		if (f) fclose(f);
		if (name && g_utf8_validate(name, -1, NULL)) return name;
		g_free(name);
	}
	return g_strdup_printf("%04x:%04x", vendor, device);
}

/* The road's two lines: what it is, and what it can carry */
static void road_words(char **what, char **most)
{
	g_autofree char *up = speed_words(facts.up_most), *back = speed_words(facts.back_most), *mhz = g4_num(floor(facts.pci_mhz), 0);
	*what = *most = NULL;
	switch (facts.kind) {
	case G4_ROAD_UNKNOWN:
		break;
	case G4_ROAD_PCI:
		*what = facts.pci_mhz > 0 ? g_strdup_printf(_("PCI at %s MHz"), mhz) : g_strdup(_("PCI"));
		*most = facts.pci_mhz > 0 ? g_strdup_printf(_("%s at most, each way"), back) : g_strdup(_("Its clock isn’t known"));
		break;
	case G4_ROAD_AGP_AS_PCI:
		*what = g_strdup_printf(_("AGP, used as PCI at %s MHz"), mhz);
		*most = g_strdup_printf(_("%s at most, each way"), back);
		break;
	case G4_ROAD_AGP_UP:
		/* AGP 4x: its name, for the rate at which it runs */
		*what = facts.rate ? g_strdup_printf(_("AGP %1$dx to the chip, %2$s at most"), facts.rate, up) : g_strdup(_("AGP to the chip, at a rate that isn’t known"));
		*most = g_strdup_printf(_("Back as PCI at %1$s MHz, %2$s at most"), mhz, back);
		break;
	case G4_ROAD_AGP:
		*what = g_strdup_printf(_("AGP %dx, as its driver was told"), facts.rate);
		*most = g_strdup_printf(_("%s at most, each way"), up);
		break;
	}
}

/* ---- The drawing ---- */

enum { PROCESSOR_BOX, CONTROLLER, MEMORY_BOX, CHIP_BOX, VRAM, BOXES };
enum { PAD = 9, LINES = 3 };
/*	processor ---- controller ---- memory
 *	                   |
 *	                  chip ------- its memory	*/
static const struct { int column, row; } places[BOXES] = { { 0, 0 }, { 1, 0 }, { 2, 0 }, { 1, 1 }, { 2, 1 } };
static struct { char *text[LINES + 1]; double x, y, w, h; } boxes[BOXES];
static char *road_text[2], *bus_text;
static struct { double x1, y1, x2, y2; } links[4];		/* bus; memory to controller; controller to chip; chip to its memory */
static int map_width, map_height;

static PangoLayout *layout_of(const char *text, double width, gboolean bold)
{
	PangoLayout *l = gtk_widget_create_pango_layout(map, text);
	pango_layout_set_width(l, (int)(width * PANGO_SCALE));
	pango_layout_set_wrap(l, PANGO_WRAP_WORD_CHAR);
	if (bold) {
		PangoAttrList *a = pango_attr_list_new();
		pango_attr_list_insert(a, pango_attr_weight_new(PANGO_WEIGHT_SEMIBOLD));
		pango_layout_set_attributes(l, a);
		pango_attr_list_unref(a);
	}
	return l;
}

static int text_size(const char *text, double width, gboolean bold, int *h)
{
	int w;
	PangoLayout *l = layout_of(text, width, bold);
	pango_layout_get_pixel_size(l, &w, h);
	g_object_unref(l);
	return w;
}

static void put(cairo_t *cr, const char *text, double x, double y, double width, gboolean bold, gboolean middle, const GdkRGBA *c, int *h)
{
	PangoLayout *l = layout_of(text, width, bold);
	if (middle) pango_layout_set_alignment(l, PANGO_ALIGN_CENTER);
	gdk_cairo_set_source_rgba(cr, c);
	cairo_move_to(cr, x, y);
	pango_cairo_show_layout(cr, l);
	if (h) pango_layout_get_pixel_size(l, NULL, h);
	g_object_unref(l);
}

/* Where everything goes at this width. The words may be larger or longer than here (text size, languages): they wrap, and the drawing grows. */
static void lay_out(int W)
{
	int h, bus_h = 0, bus_w = text_size(bus_text ? bus_text : "", 1000, FALSE, &bus_h);
	double gap = CLAMP(bus_w + 20, 60, W / 5.0), w = floor((W - 2 * gap) / 3), top[2] = { 1, 0 }, high[2] = { 0, 0 };
	if (w < 40) return;
	for (int i = 0; i < BOXES; i++) {
		double need = 2 * PAD;
		for (int k = 0; k <= LINES; k++) if (boxes[i].text[k]) { text_size(boxes[i].text[k], w - 2 * PAD, !k, &h); need += h + (k ? 1 : 0); }
		high[places[i].row] = MAX(high[places[i].row], need);
	}
	double between = 16;
	for (int k = 0; k < 2; k++) if (road_text[k]) { text_size(road_text[k], W / 2.0 - 26, !k, &h); between += h + 2; }
	top[1] = top[0] + high[0] + MAX(between, 44);
	for (int i = 0; i < BOXES; i++) {
		boxes[i].x = floor(places[i].column * (w + gap));
		boxes[i].y = top[places[i].row];
		boxes[i].w = w;
		boxes[i].h = high[places[i].row];
	}
	static const int ends[4][2] = { { PROCESSOR_BOX, CONTROLLER }, { MEMORY_BOX, CONTROLLER }, { CONTROLLER, CHIP_BOX }, { CHIP_BOX, VRAM } };
	for (int i = 0; i < 4; i++) {
		int a = ends[i][0], b = ends[i][1];
		gboolean down = boxes[a].x == boxes[b].x, left_first = boxes[a].x < boxes[b].x;
		links[i].x1 = down ? boxes[a].x + w / 2 : left_first ? boxes[a].x + w : boxes[a].x;
		links[i].x2 = down ? links[i].x1 : left_first ? boxes[b].x : boxes[b].x + w;
		links[i].y1 = down ? boxes[a].y + boxes[a].h : boxes[a].y + boxes[a].h / 2;
		links[i].y2 = down ? boxes[b].y : links[i].y1;
	}
	map_width = W;
	map_height = (int)(top[1] + high[1]) + 1;
}

static double thick(double most) { return CLAMP(5 + most / 118, 5, 14); }	/* a road that carries more is wider: PCI 6, AGP 4x 14 */

/* A road; with dots going from its first end to its second (1), back (-1), or none (0) */
static void draw_link(cairo_t *cr, int i, double wide, int way, const GdkRGBA *line, const GdkRGBA *lit, const GdkRGBA *dot)
{
	double x1 = links[i].x1, y1 = links[i].y1, x2 = links[i].x2, y2 = links[i].y2, length = hypot(x2 - x1, y2 - y1);
	if (!(length > 0)) return;
	gdk_cairo_set_source_rgba(cr, way ? lit : line);
	cairo_set_line_width(cr, wide);
	cairo_move_to(cr, x1, y1);
	cairo_line_to(cr, x2, y2);
	cairo_stroke(cr);
	if (!way) return;
	gdk_cairo_set_source_rgba(cr, dot);
	for (double at = 3 + samples * 5 % 14; at < length - 1; at += 14) {
		double t = (way > 0 ? at : length - at) / length;
		cairo_arc(cr, x1 + (x2 - x1) * t, y1 + (y2 - y1) * t, MIN(2.2, wide / 3), 0, 2 * G_PI);
		cairo_fill(cr);
	}
}

static void colour(GtkWidget *w, const char *name, double grey, GdkRGBA *c)
{
	*c = (GdkRGBA){ grey, grey, grey, 1 };
	gtk_style_context_lookup_color(gtk_widget_get_style_context(w), name, c);
}

static gboolean on_map(GtkWidget *w, cairo_t *cr, gpointer u)
{
	GdkRectangle clip;
	GdkRGBA text, dim, line, lit, dot, inside;
	int W = gtk_widget_get_allocated_width(w), h;
	(void)u;
	if (W != map_width) lay_out(W);
	if (!gdk_cairo_get_clip_rectangle(cr, &clip)) return FALSE;
	colour(w, "g4_text", .1, &text);
	colour(w, "g4_text_secondary", .4, &dim);
	colour(w, "g4_separator", .8, &line);
	colour(w, "g4_accent", .3, &lit);
	colour(w, "g4_on_accent", 1, &dot);
	colour(w, "g4_window", .93, &inside);
	/* which way: memory to the chip's memory, back, or the last piece only */
	int way = on_road == UP ? 1 : on_road == BACK ? -1 : 0;
	draw_link(cr, 0, 5, 0, &line, &lit, &dot);
	draw_link(cr, 1, 5, way, &line, &lit, &dot);
	draw_link(cr, 2, thick(facts.up_most), way, &line, &lit, &dot);
	draw_link(cr, 3, 9, on_road == CHIP ? 1 : way, &line, &lit, &dot);
	/* (words take longer than lines: only those in what's drawn again, which is none of them while a road is lit) */
	if (bus_text && clip.x < links[0].x2 && clip.x + clip.width > links[0].x1) {
		text_size(bus_text, links[0].x2 - links[0].x1, FALSE, &h);
		put(cr, bus_text, links[0].x1, links[0].y1 - h - 5, links[0].x2 - links[0].x1, FALSE, TRUE, &text, NULL);
	}
	double y = links[2].y1 + 9;
	for (int k = 0; k < 2; k++) if (road_text[k] && clip.x + clip.width > links[2].x1 + 16 && clip.y < links[2].y2 && clip.y + clip.height > links[2].y1) { put(cr, road_text[k], links[2].x1 + 16, y, W / 2.0 - 26, !k, FALSE, k ? &dim : &text, &h); y += h + 2; }
	for (int i = 0; i < BOXES; i++) {
		if (clip.x >= boxes[i].x + boxes[i].w || clip.x + clip.width <= boxes[i].x || clip.y >= boxes[i].y + boxes[i].h || clip.y + clip.height <= boxes[i].y) continue;
		double r = 6, x0 = boxes[i].x + .5, y0 = boxes[i].y + .5, x1 = x0 + boxes[i].w - 1, y1 = y0 + boxes[i].h - 1;
		cairo_new_sub_path(cr);
		cairo_arc(cr, x1 - r, y0 + r, r, -G_PI / 2, 0);
		cairo_arc(cr, x1 - r, y1 - r, r, 0, G_PI / 2);
		cairo_arc(cr, x0 + r, y1 - r, r, G_PI / 2, G_PI);
		cairo_arc(cr, x0 + r, y0 + r, r, G_PI, 3 * G_PI / 2);
		cairo_close_path(cr);
		gdk_cairo_set_source_rgba(cr, &inside);
		cairo_fill_preserve(cr);
		gdk_cairo_set_source_rgba(cr, &line);
		cairo_set_line_width(cr, 1);
		cairo_stroke(cr);
		y = boxes[i].y + PAD;
		for (int k = 0; k <= LINES; k++) if (boxes[i].text[k]) { put(cr, boxes[i].text[k], boxes[i].x + PAD, y, boxes[i].w - 2 * PAD, !k, FALSE, k ? &dim : &text, &h); y += h + 1; }
	}
	return FALSE;
}

static gboolean grow(gpointer u)
{
	(void)u;
	if (map) gtk_widget_set_size_request(map, 440, map_height);
	return G_SOURCE_REMOVE;
}

static void on_map_size(GtkWidget *w, GdkRectangle *a, gpointer u)
{
	int was = map_height;
	(void)w; (void)u;
	if (a->width == map_width) return;
	lay_out(a->width);
	if (map_height != was) g_idle_add(grow, NULL);
}

/* Another text size, or another theme's letters */
static void on_map_style(GtkWidget *w, gpointer u)
{
	(void)u;
	int W = gtk_widget_get_allocated_width(w), was = map_height;
	if (W < 100 || !map_width) return;
	lay_out(W);
	if (map_height != was) g_idle_add(grow, NULL);
}

static gboolean differs(char **have, char *want)		/* takes WANT */
{
	if (!g_strcmp0(*have, want)) { g_free(want); return FALSE; }
	g_free(*have);
	*have = want;
	return TRUE;
}

static char *worded(const char *fmt, double mhz) G_GNUC_FORMAT(1);
static char *worded(const char *fmt, double mhz)		/* NULL for a clock that isn't known */
{
	if (!(mhz > 0)) return NULL;
	g_autofree char *c = clock_words(mhz);
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-nonliteral"
	return g_strdup_printf(fmt, c);
#pragma GCC diagnostic pop
}

/* The clocks as they are now: whether any of what's drawn is another */
static void clocks(void)
{
	gboolean other = FALSE;
	g4_road_clocks(&facts, root());
	const char *now = _("%s now"), *most = _("%s at most"), *set = _("%s, set by the firmware"), *none = _("clock not known");
	other |= differs(&boxes[PROCESSOR_BOX].text[1], worded(now, facts.cpu));
	other |= differs(&boxes[PROCESSOR_BOX].text[2], worded(most, facts.cpu_most));
	other |= differs(&bus_text, worded("%s", facts.bus));
	char *core = worded(now, facts.core), *vram = worded(now, facts.vram);
	other |= differs(&boxes[CHIP_BOX].text[2], core ? core : facts.core_set > 0 ? worded(set, facts.core_set) : g_strdup(none));
	other |= differs(&boxes[CHIP_BOX].text[3], worded(most, facts.core_most));
	other |= differs(&boxes[VRAM].text[1], vram ? vram : facts.vram_set > 0 ? worded(set, facts.vram_set) : g_strdup(none));
	if (!other) return;
	/* the whole of it in words, for who hears it */
	GString *s = g_string_new(NULL);
	for (int i = 0; i < BOXES; i++) for (int k = 0; k <= LINES; k++) if (boxes[i].text[k]) g_string_append_printf(s, "%s%s", s->len ? k ? ", " : ". " : "", boxes[i].text[k]);
	if (bus_text) g_string_append_printf(s, ". %s: %s", _("Bus"), bus_text);
	for (int k = 0; k < 2; k++) if (road_text[k]) g_string_append_printf(s, ". %s", road_text[k]);
	atk_object_set_description(gtk_widget_get_accessible(map), s->str);
	g_string_free(s, TRUE);
	on_map_style(map, NULL);
	gtk_widget_queue_draw(map);
}

static void road_redraw(void)		/* only the roads that light up, from one box to the next */
{
	for (int i = 1; i < 4; i++) {
		int x = (int)ceil(MIN(links[i].x1, links[i].x2)), y = (int)ceil(links[i].y1), wide = (int)fabs(links[i].x2 - links[i].x1), high = (int)(links[i].y2 - links[i].y1);
		if (wide) gtk_widget_queue_draw_area(map, x, y - 8, wide, 16);
		else gtk_widget_queue_draw_area(map, x - 8, y, 16, high);
	}
}

/* ---- The bars ---- */

static double most_of(int road) { return road == UP ? facts.up_most : road == BACK ? facts.back_most : 0; }

/* One scale for all three: the widest road, or what was measured if that's more */
static double scale(void)
{
	double s = MAX(MAX(facts.up_most, facts.back_most), 100);
	for (int i = 0; i < ROADS; i++) s = MAX(s, values[i]);
	return s * 1.03;
}

static gboolean on_bar(GtkWidget *w, cairo_t *cr, gpointer u)
{
	int road = GPOINTER_TO_INT(u);
	double W = gtk_widget_get_allocated_width(w), H = gtk_widget_get_allocated_height(w), h = 10, y = floor((H - h) / 2), r = h / 2, x[2] = { W, values[road] / scale() * W }, most = most_of(road);
	GdkRGBA line, fill, mark;
	colour(w, "g4_separator", .8, &line);
	colour(w, "g4_accent", .3, &fill);
	colour(w, "g4_text", .1, &mark);
	for (int i = 0; i < (values[road] > 0 ? 2 : 1); i++) {
		gdk_cairo_set_source_rgba(cr, i ? &fill : &line);
		x[i] = CLAMP(x[i], h, W);
		cairo_new_sub_path(cr);
		cairo_arc(cr, r, y + r, r, G_PI / 2, 3 * G_PI / 2);
		cairo_arc(cr, x[i] - r, y + r, r, -G_PI / 2, G_PI / 2);
		cairo_close_path(cr);
		cairo_fill(cr);
	}
	if (most > 0) {
		gdk_cairo_set_source_rgba(cr, &mark);
		cairo_rectangle(cr, floor(most / scale() * W) - 1, y - 3, 2, h + 6);
		cairo_fill(cr);
	}
	return FALSE;
}

static void set_value(int road, double v)
{
	double before = scale();
	g_autofree char *s = v > 0 ? speed_words(v) : g_strdup("—");
	values[road] = v;
	gtk_label_set_text(GTK_LABEL(figures[road]), s);
	atk_object_set_description(gtk_widget_get_accessible(bars[road]), s);
	for (int i = 0; i < ROADS; i++) if (i == road || before < scale() || before > scale()) gtk_widget_queue_draw(bars[i]);
}

/* ---- Measuring ---- */

static gboolean in_front(void)
{
	GtkWidget *t = gtk_widget_get_toplevel(page);
	GdkWindow *w = gtk_widget_get_window(t);
	return shown && GTK_IS_WINDOW(t) && gtk_window_is_active(GTK_WINDOW(t)) && w && !(gdk_window_get_state(w) & GDK_WINDOW_STATE_ICONIFIED);
}

static void words_now(void)
{
	static const char *const on[ROADS] = { N_("Measuring: to the chip"), N_("Measuring: back to memory"), N_("Measuring: within the chip") };
	const char *s = !work ? came_to_its_end ? _("Done") : "" : waits ? _("Waiting until this window is in front") : on_road < 0 ? _("Getting ready") : _(on[on_road]);
	if (strcmp(gtk_label_get_text(GTK_LABEL(status)), s)) gtk_label_set_text(GTK_LABEL(status), s);
}

static gboolean reply(gpointer u)
{
	(void)u;
	reply_id = 0;
	GdkFrameClock *c = page ? gtk_widget_get_frame_clock(page) : NULL;
	if (painted_id && c) g_signal_handler_disconnect(c, painted_id);
	painted_id = 0;
	if (!work || !owed || waits) return G_SOURCE_REMOVE;
	owed = FALSE;
	g_output_stream_write_all(g_subprocess_get_stdin_pipe(work), "\n", 1, NULL, NULL, NULL);
	return G_SOURCE_REMOVE;
}

static void on_painted(GdkFrameClock *c, gpointer u)
{
	(void)c; (void)u;
	if (reply_id) g_source_remove(reply_id);
	reply_id = g_timeout_add(SETTLE, reply, NULL);
}

/* It goes on once what's new is on the screen, and if the window is in front. */
static void go_on(void)
{
	GdkFrameClock *c = gtk_widget_get_frame_clock(page);
	waits = !in_front();
	words_now();
	if (waits || !owed || reply_id) return;
	reply_id = g_timeout_add(500, reply, NULL);		/* (if no picture comes) */
	if (!c) return;
	painted_id = g_signal_connect(c, "after-paint", G_CALLBACK(on_painted), NULL);
	gdk_frame_clock_request_phase(c, GDK_FRAME_CLOCK_PHASE_PAINT);
}

void road_front(void) { if (page && work && (waits || !in_front())) go_on(); }

static void buttons(void)
{
	gboolean had = gtk_widget_has_focus(b_start) || gtk_widget_has_focus(b_stop);
	gtk_widget_set_sensitive(b_start, road_can());
	gtk_widget_set_visible(b_start, !work);
	gtk_widget_set_visible(b_stop, work != NULL);
	if (had) gtk_widget_grab_focus(work ? b_stop : b_start);
	if (changed) changed();
}

/* It has ended, or is to */
static void end(const char *said)
{
	if (reply_id) g_source_remove(reply_id);
	reply_id = 0;
	owed = FALSE;
	reply(NULL);
	if (work) g_subprocess_force_exit(work);
	g_clear_object(&says);
	g_clear_object(&work);
	waits = FALSE;
	on_road = -1;
	if (!page) return;
	words_now();
	if (said) gtk_label_set_text(GTK_LABEL(status), said);
	road_redraw();
	buttons();
}

static void on_line(GObject *o, GAsyncResult *r, gpointer u)
{
	gsize n;
	g_autofree char *l = g_data_input_stream_read_line_finish(G_DATA_INPUT_STREAM(o), r, &n, NULL);
	(void)u;
	if (!work || !page || G_DATA_INPUT_STREAM(o) != says) return;
	if (!l || g_str_has_prefix(l, "sorry") || !strcmp(l, "end")) {
		came_to_its_end = l && !strcmp(l, "end");
		if (l && !came_to_its_end) g_printerr("The road to the graphics chip: %s\n", l);
		end(came_to_its_end ? NULL : _("It couldn’t be measured on this screen."));
		return;
	}
	g_auto(GStrv) f = g_strsplit(l, " ", 3);
	for (int i = 0; i < ROADS; i++) if (g_strv_length(f) == 3 && !strcmp(f[0], names[i])) {
		on_road = i;
		samples++;
		set_value(i, g_ascii_strtod(f[2], NULL));
		clocks();
		road_redraw();
	}
	owed = TRUE;
	go_on();
	g_data_input_stream_read_line_async(says, G_PRIORITY_DEFAULT, NULL, on_line, NULL);
}

/* With large text the bars may be below the window's edge: they're what one wants to see now. */
static void show_bars(void)
{
	GtkAdjustment *a = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(view));
	int y, over;
	if (!gtk_widget_translate_coordinates(measured, view, 0, gtk_widget_get_allocated_height(measured), NULL, &y)) return;
	over = y - gtk_widget_get_allocated_height(view);
	if (over > 0) gtk_adjustment_set_value(a, gtk_adjustment_get_value(a) + over + 10);
}

void road_start(void)
{
	const char *test = g_getenv("G4_BENCHMARK_ROAD");		/* (tests: a stand-in that measures nothing) */
	g_autoptr(GError) e = NULL;
	if (work || !page || !shown || !road_can()) return;
	for (int i = 0; i < ROADS; i++) set_value(i, 0);
	samples = 0;
	on_road = -1;
	came_to_its_end = FALSE;
	work = g_subprocess_new(G_SUBPROCESS_FLAGS_STDIN_PIPE | G_SUBPROCESS_FLAGS_STDOUT_PIPE, &e, test ? test : "/proc/self/exe", "--road", NULL);
	if (!work) {
		gtk_label_set_text(GTK_LABEL(status), e->message);
		return;
	}
	says = g_data_input_stream_new(g_subprocess_get_stdout_pipe(work));
	g_data_input_stream_read_line_async(says, G_PRIORITY_DEFAULT, NULL, on_line, NULL);
	words_now();
	buttons();
	show_bars();
}

void road_stop(void) { if (work) end(_("Stopped")); }

/* ---- The page ---- */

static gboolean tick(gpointer u)
{
	(void)u;
	if (!work && in_front()) clocks();		/* (while it measures, they're read between two samples) */
	return G_SOURCE_CONTINUE;
}

void road_shown(gboolean on)
{
	if (!page || on == shown) return;
	shown = on;
	if (!on) {
		road_stop();
		if (clock_id) g_source_remove(clock_id);
		clock_id = 0;
		return;
	}
	g4_road_read(&facts, root());
	if (!chip_name && facts.there) chip_name = name_of(facts.vendor, facts.device);
	differs(&boxes[MEMORY_BOX].text[1], g_strdup(facts.memory[0] ? facts.memory : NULL));
	differs(&boxes[MEMORY_BOX].text[2], g_strdup(facts.memory_speed[0] ? facts.memory_speed : NULL));
	differs(&boxes[CHIP_BOX].text[1], g_strdup(chip_name));
	char *what, *most;
	road_words(&what, &most);
	differs(&road_text[0], what);
	differs(&road_text[1], most);
	differs(&boxes[PROCESSOR_BOX].text[1], NULL);		/* (so that it's all put into words again) */
	clocks();
	const char *s = road_can() ? NULL : !facts.there ? _("This Mac doesn’t say which graphics chip it has, so its road can’t be measured.")
		: facts.draws == G4_DRAWS_PROCESSOR ? _("The graphics chip’s own driver isn’t in use here (Safe graphics, for one). The processor draws everything, so there’s no road to measure. The clocks above don’t depend on that.")
		: _("Only the roads to Radeon chips and to chips from NVIDIA can be measured. The clocks above don’t depend on that.");
	gtk_label_set_text(GTK_LABEL(why), s ? s : "");
	gtk_widget_set_visible(gtk_widget_get_parent(why), s != NULL);
	gtk_widget_set_visible(measured, !s);
	gtk_label_set_text(GTK_LABEL(intro), s ? _("This is how pictures get from memory to the screen.") : _("This is how pictures get from memory to the screen. Click Start to see how fast. It takes about 20 seconds."));
	for (int i = 0; i < ROADS; i++) gtk_widget_queue_draw(bars[i]);
	came_to_its_end = FALSE;
	gtk_label_set_text(GTK_LABEL(status), "");
	buttons();
	gtk_widget_grab_focus(road_can() ? b_start : b_back);
	clock_id = g_timeout_add_seconds(1, tick, NULL);
}

static void on_destroyed(GtkWidget *w, gpointer u)
{
	(void)w; (void)u;
	if (clock_id) g_source_remove(clock_id);
	clock_id = 0;
	shown = FALSE;
	page = map = NULL;
	painted_id = 0;
	end(NULL);
}

GtkWidget *road_new(GtkWidget *back, void (*on_change)(void))
{
	static const struct { const char *name, *about; } rows[ROADS] = {
		{ N_("To the chip"), N_("A picture from memory, such as a web page’s") },
		{ N_("Back to memory"), N_("The same picture read back, as for a screenshot") },
		{ N_("Within the chip"), N_("The chip moves its own picture, as for scrolling") },
	};
	GtkWidget *sw = view = gtk_scrolled_window_new(NULL, NULL), *v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10), *top = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3), *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0), *g = measured = gtk_grid_new(), *note = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0), *foot = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	changed = on_change;
	b_back = back;
	page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	g_signal_connect(page, "destroy", G_CALLBACK(on_destroyed), NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	add_class(v, "bm-page");
	intro = label("", "bm-dim", TRUE);
	gtk_box_pack_start(GTK_BOX(top), label(_("The road to the graphics chip"), "bm-head", TRUE), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(top), intro, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(v), top, FALSE, FALSE, 0);

	map = gtk_drawing_area_new();
	gtk_widget_set_size_request(map, 440, 180);
	g_signal_connect(map, "draw", G_CALLBACK(on_map), NULL);
	g_signal_connect(map, "size-allocate", G_CALLBACK(on_map_size), NULL);
	g_signal_connect(map, "style-updated", G_CALLBACK(on_map_style), NULL);
	atk_object_set_name(gtk_widget_get_accessible(map), _("The road, and the clocks along it"));
	atk_object_set_role(gtk_widget_get_accessible(map), ATK_ROLE_IMAGE);
	static const char *const titles[BOXES] = { N_("Processor"), N_("Memory controller"), N_("Memory"), N_("Graphics chip"), N_("Its own memory") };
	for (int i = 0; i < BOXES; i++) differs(&boxes[i].text[0], g_strdup(_(titles[i])));
	add_class(card, "bm-card");
	gtk_box_pack_start(GTK_BOX(card), map, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(v), card, FALSE, FALSE, 0);

	why = label("", NULL, TRUE);
	add_class(note, "bm-note");
	gtk_box_pack_start(GTK_BOX(note), why, FALSE, FALSE, 0);
	gtk_widget_show(why);
	gtk_widget_set_no_show_all(note, TRUE);
	gtk_box_pack_start(GTK_BOX(v), note, FALSE, FALSE, 0);

	add_class(g, "bm-card");
	gtk_grid_set_column_spacing(GTK_GRID(g), 14);
	gtk_grid_set_row_spacing(GTK_GRID(g), 5);
	for (int i = 0; i < ROADS; i++) {
		GtkWidget *b = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0), *about = label(_(rows[i].about), "bm-small", TRUE);
		gtk_label_set_width_chars(GTK_LABEL(about), 40);
		gtk_label_set_max_width_chars(GTK_LABEL(about), 46);
		gtk_box_pack_start(GTK_BOX(b), label(_(rows[i].name), "bm-group", FALSE), FALSE, FALSE, 0);
		gtk_box_pack_start(GTK_BOX(b), about, FALSE, FALSE, 0);
		bars[i] = gtk_drawing_area_new();
		gtk_widget_set_size_request(bars[i], 140, 18);
		gtk_widget_set_hexpand(bars[i], TRUE);
		gtk_widget_set_valign(bars[i], GTK_ALIGN_CENTER);
		g_signal_connect(bars[i], "draw", G_CALLBACK(on_bar), GINT_TO_POINTER(i));
		atk_object_set_name(gtk_widget_get_accessible(bars[i]), _(rows[i].name));
		atk_object_set_role(gtk_widget_get_accessible(bars[i]), ATK_ROLE_IMAGE);
		figures[i] = label("—", "bm-group", FALSE);
		gtk_label_set_xalign(GTK_LABEL(figures[i]), 1);
		gtk_label_set_width_chars(GTK_LABEL(figures[i]), 11);		/* (it stays as wide, whatever it says: nothing else has to move) */
		gtk_grid_attach(GTK_GRID(g), b, 0, i, 1, 1);
		gtk_grid_attach(GTK_GRID(g), bars[i], 1, i, 1, 1);
		gtk_grid_attach(GTK_GRID(g), figures[i], 2, i, 1, 1);
	}
	gtk_grid_attach(GTK_GRID(g), label(_("The line in a bar is the most that road can carry."), "bm-small", TRUE), 0, ROADS, 3, 1);
	gtk_box_pack_start(GTK_BOX(v), g, FALSE, FALSE, 0);

	add_class(foot, "bm-foot");
	status = label("", "bm-dim", FALSE);
	gtk_label_set_ellipsize(GTK_LABEL(status), PANGO_ELLIPSIZE_END);
	b_start = gtk_button_new_with_label(_("Start"));
	b_stop = gtk_button_new_with_label(_("Stop"));
	gtk_actionable_set_action_name(GTK_ACTIONABLE(b_stop), "app.stop");
	add_class(b_start, "suggested-action");
	g_signal_connect(b_start, "clicked", G_CALLBACK(road_start), NULL);
	gtk_box_pack_start(GTK_BOX(foot), back, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(foot), status, TRUE, TRUE, 6);
	gtk_box_pack_end(GTK_BOX(foot), b_start, FALSE, FALSE, 0);
	gtk_box_pack_end(GTK_BOX(foot), b_stop, FALSE, FALSE, 0);
	gtk_widget_set_no_show_all(b_stop, TRUE);
	gtk_container_add(GTK_CONTAINER(sw), v);
	gtk_box_pack_start(GTK_BOX(page), sw, TRUE, TRUE, 0);
	gtk_box_pack_end(GTK_BOX(page), foot, FALSE, FALSE, 0);
	return page;
}
