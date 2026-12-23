/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A result as a page, and two compared as another. The numbers and the judgement are g4-bench's; only the words are the window's. */
#include "app.h"
#include "g4tr.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* The columns, in characters: a page has to fit the 12-inch's screen (1024x768) with room beside it. What's cut short is in the tooltip. */
#define NAME_W 27
#define VALUE_W 11
#define SPEED_W 14
#define VERDICT_W 17

#define TWICE 2.0		/* a full bar: twice the reference. Its line is in the middle. */

void add_class(GtkWidget *w, const char *cls) { gtk_style_context_add_class(gtk_widget_get_style_context(w), cls); }

GtkWidget *label(const char *text, const char *cls, gboolean wrap)
{
	GtkWidget *l = gtk_label_new(text);
	gtk_label_set_xalign(GTK_LABEL(l), 0);
	if (cls) add_class(l, cls);
	if (wrap) {
		/* (as narrow as it may get: without it GTK keeps the height it would need at one word a line) */
		gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
		gtk_label_set_width_chars(GTK_LABEL(l), cls && !strcmp(cls, "bm-head") ? 22 : 44);	/* (large letters) */
		gtk_label_set_max_width_chars(GTK_LABEL(l), 70);
	}
	return l;
}

/* ---- What a result says about itself ---- */

static const struct json *tests_of(const struct json *j)
{
	const struct json *t = json_get(j, "tests");
	return t && t->type == JARR ? t->child : NULL;
}

static const struct json *test_of(const struct json *j, const char *name)
{
	const struct json *t = tests_of(j);
	while (t && strcmp(json_str(t, "name", ""), name)) t = t->next;
	return t;
}

static gboolean ok(const struct json *t) { return t && !strcmp(json_str(t, "state", ""), "ok") && json_num(t, "median", 0) > 0; }

gboolean result_is(const struct json *j)
{
	return j && !strcmp(json_str(j, "format", ""), "g4-bench") && json_num(j, "version", 0) == 1 && tests_of(j) && result_time(j) > 0;
}

gboolean result_full(const struct json *j) { return !strcmp(json_str(json_get(j, "run"), "mode", ""), "full"); }

gint64 result_time(const struct json *j)
{
	g_autoptr(GDateTime) t = g_date_time_new_from_iso8601(json_str(j, "date", ""), NULL);
	return t ? g_date_time_to_unix(t) : 0;
}

/* "PowerBook6,2|powerbook-g4-12|PowerBook G4|12-inch, Late 2003" */
static char *model_name(const char *id)
{
	const char *file = g_getenv("G4_BENCHMARK_MODELS");
	g_autofree char *all = NULL;
	if (g_file_get_contents(file ? file : "/usr/share/g4linux/models.txt", &all, NULL, NULL)) {
		g_auto(GStrv) l = g_strsplit(all, "\n", -1);
		for (int i = 0; l[i]; i++) {
			g_auto(GStrv) f = g_strsplit(l[i], "|", 4);
			if (g_strv_length(f) == 4 && !strcmp(f[0], id)) return g_strdup_printf("%s (%s)", f[2], g_strstrip(f[3]));
		}
	}
	return g_strdup(id);
}

static char *clock_words(double mhz)
{
	double v;
	int digits;
	const char *unit = clock_unit(mhz, &v, &digits);
	g_autofree char *n = g4_num(v, digits);
	return g_strdup_printf("%s %s", n, unit);
}

char *result_mac(const struct json *j)
{
	const struct json *m = json_get(j, "mac");
	g_autofree char *name = model_name(json_str(m, "model", _("This Mac")));
	if (!(mac_clock(m) > 0)) return g_strdup(name);
	g_autofree char *clock = clock_words(mac_clock(m));
	/* a Mac's name and its processor's clock: "PowerBook G4 (12-inch, Late 2003), 1 GHz" */
	return g_strdup_printf(_("%1$s, %2$s"), name, clock);
}

char *result_when(const struct json *j)
{
	g_autoptr(GDateTime) u = g_date_time_new_from_unix_local(result_time(j));
	g_autofree char *d = g4_date(u, G4_DAY_YEAR), *t = g4_date(u, G4_TIME);
	return g_strdup_printf(result_full(j) ? _("Full test, %1$s, %2$s") : _("Quick test, %1$s, %2$s"), d, t);
}

/* ---- Words for numbers ---- */

static char *value_words(double v, const char *unit)
{
	int digits = v >= 100 ? 0 : v >= 10 ? 1 : 2;
	g_autofree char *n = g4_num(v, digits);
	if (!strcmp(unit, "Mop/s")) return g_strdup_printf(_("%s million/s"), n);
	return g_strdup_printf("%s %s", n, !strcmp(unit, "us") ? "µs" : unit);
}

/* How fast, against something that is 1. Under 3% isn't worth a word: two runs of one Mac differ by as much. */
static char *speed_words(double s)
{
	if (fabs(s - 1) < 0.03) return g_strdup(_("about the same"));
	if (s >= 1.995) {
		g_autofree char *n = g4_num(s, s < 10 ? 1 : 0);
		return g_strdup_printf(_("%s times as fast"), n);
	}
	return g_strdup_printf(s > 1 ? _("%d%% faster") : _("%d%% slower"), (int)lround(fabs(s - 1) * 100));
}

/* ---- The bar ---- */

static gboolean on_bar(GtkWidget *w, cairo_t *cr, gpointer u)
{
	double s = *(double *)g_object_get_data(G_OBJECT(w), "speed"), W = gtk_widget_get_allocated_width(w), H = gtk_widget_get_allocated_height(w), h = 8, y = floor((H - h) / 2);
	GtkStyleContext *c = gtk_widget_get_style_context(w);
	GdkRGBA line = { .7, .7, .7, 1 }, fill = { 0, .44, .92, 1 }, mark = { .1, .1, .1, 1 };
	gtk_style_context_lookup_color(c, "g4_separator", &line);
	gtk_style_context_lookup_color(c, "g4_accent", &fill);
	gtk_style_context_lookup_color(c, "g4_text", &mark);
	double r = h / 2, x[2] = { W, CLAMP(s / TWICE, 0, 1) * W };
	(void)u;
	for (int i = 0; i < 2; i++) {
		gdk_cairo_set_source_rgba(cr, i ? &fill : &line);
		if (x[i] < h) x[i] = h;
		cairo_new_sub_path(cr);
		cairo_arc(cr, r, y + r, r, G_PI / 2, 3 * G_PI / 2);
		cairo_arc(cr, x[i] - r, y + r, r, -G_PI / 2, G_PI / 2);
		cairo_close_path(cr);
		cairo_fill(cr);
	}
	gdk_cairo_set_source_rgba(cr, &mark);
	cairo_rectangle(cr, floor(W / TWICE) - 1, y - 3, 2, h + 6);
	cairo_fill(cr);
	return FALSE;
}

static GtkWidget *bar_new(double speed, const char *words)
{
	GtkWidget *b = gtk_drawing_area_new();
	double *s = g_new(double, 1);
	*s = speed;
	g_object_set_data_full(G_OBJECT(b), "speed", s, g_free);
	gtk_widget_set_size_request(b, 140, 16);
	gtk_widget_set_hexpand(b, TRUE);
	gtk_widget_set_valign(b, GTK_ALIGN_CENTER);
	g_signal_connect(b, "draw", G_CALLBACK(on_bar), NULL);
	atk_object_set_name(gtk_widget_get_accessible(b), words);
	return b;
}

/* ---- Pages ---- */

static GtkWidget *page_new(GtkWidget **box)
{
	GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
	*box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
	add_class(*box, "bm-page");
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_container_add(GTK_CONTAINER(sw), *box);
	return sw;
}

/* A group: its name, and a card with a grid in it */
static GtkWidget *group_new(GtkWidget *page, const char *name)
{
	GtkWidget *b = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5), *g = gtk_grid_new();
	add_class(g, "bm-card");
	gtk_grid_set_column_spacing(GTK_GRID(g), 14);
	gtk_grid_set_row_spacing(GTK_GRID(g), 7);
	gtk_box_pack_start(GTK_BOX(b), label(name, "bm-group", FALSE), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(b), g, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(page), b, FALSE, FALSE, 0);
	return g;
}

static GtkWidget *cell(GtkWidget *grid, GtkWidget *w, int column, int row, int width, int chars, double align)
{
	if (GTK_IS_LABEL(w)) {
		gtk_label_set_xalign(GTK_LABEL(w), (float)align);
		if (chars) {
			gtk_label_set_width_chars(GTK_LABEL(w), chars);
			gtk_label_set_max_width_chars(GTK_LABEL(w), chars);
			gtk_label_set_ellipsize(GTK_LABEL(w), PANGO_ELLIPSIZE_END);
		}
	}
	gtk_grid_attach(GTK_GRID(grid), w, column, row, width, 1);
	return w;
}

static void note_add(GtkWidget *page, const char *text)
{
	GtkWidget *b = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	add_class(b, "bm-note");
	gtk_box_pack_start(GTK_BOX(b), label(text, NULL, TRUE), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(page), b, FALSE, FALSE, 0);
}

/* What spoilt some of it. A round or two that somebody disturbed are left out by the middle of the rest; one in twenty is worth a word. */
static void notes(GtkWidget *page, const struct json *j)
{
	int all = 0, load = 0, slow = 0, failed = 0;
	/* (a Mac that saves power runs slower all the time: against the fastest it ran, nothing would show) */
	double top = json_num(json_get(j, "mac"), "clock_top_mhz", 0), most = top > 0 ? top : json_num(json_get(j, "mac"), "clock_measured_mhz", 0);
	for (const struct json *t = tests_of(j); t; t = t->next) {
		const struct json *r = json_get(t, "rounds");
		failed += !strcmp(json_str(t, "state", ""), "failed");
		for (r = r ? r->child : NULL; r; r = r->next) {
			const struct json *m = json_get(r, "mhz");
			gboolean s = FALSE;
			for (m = m ? m->child : NULL; m; m = m->next) s |= m->type == JNUM && m->num < 0.97 * most;
			all++; slow += s; load += json_num(r, "other", 0) > 0.2;
		}
	}
	if (load * 20 > all) note_add(page, _("Other programs were busy while this was measured, so some numbers may be too low. Quit them, and measure again."));
	if (slow * 20 > all) note_add(page, _("The processor didn’t run at its full speed all the time, so some numbers may be too low. Heat or the battery can be the reason."));
	if (!strcmp(json_str(json_get(j, "conditions"), "power", ""), "battery")) note_add(page, _("This was measured on battery power. Some Macs are slower then."));
	if (failed) {
		g_autofree char *s = g_strdup_printf(P_("%d test went wrong and isn’t counted.", "%d tests went wrong and aren’t counted.", (unsigned long)failed), failed);
		note_add(page, s);
	}
}

static double speed_of(const struct json *t, double than)
{
	double v = json_num(t, "median", 0);
	return !(than > 0) || !(v > 0) ? NAN : strcmp(json_str(t, "better", ""), "lower") ? v / than : than / v;
}

static void row_add(GtkWidget *grid, int row, const struct json *j, const struct json *t, const struct plain *p)
{
	const char *name = json_str(t, "name", ""), *unit = json_str(t, "unit", ""), *title = p ? _(p->title) : json_str(t, "title", name);
	g_autofree char *tip = p ? g_strdup_printf("%s (%s)", json_str(t, "title", ""), name) : g_strdup(name);
	GtkWidget *l = cell(grid, label(title, NULL, FALSE), 0, row, 1, NAME_W, 0);
	gtk_widget_set_hexpand(l, TRUE);
	gtk_widget_set_tooltip_text(l, tip);
	if (!ok(t)) {
		cell(grid, label(!strcmp(json_str(t, "state", ""), "skipped") ? _("not measured") : _("went wrong"), "bm-dim", FALSE), 1, row, 3, 0, 0);
		gtk_widget_set_tooltip_text(l, json_str(t, "why", name));
		return;
	}
	double s = speed_of(t, reference_of(name, result_full(j)));
	g_autofree char *v = value_words(json_num(t, "median", 0), unit), *how = isnan(s) ? NULL : speed_words(s);
	if (how) cell(grid, bar_new(s, how), 1, row, 1, 0, 0);
	cell(grid, label(v, NULL, FALSE), 2, row, 1, VALUE_W, 1);
	cell(grid, label(how ? how : "", "bm-dim", FALSE), 3, row, 1, SPEED_W, 0);
}

GtkWidget *result_page(const struct json *j, gboolean every)
{
	GtkWidget *page, *sw = page_new(&page), *top = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);
	g_autofree char *mac = result_mac(j), *when = result_when(j);
	/* the Mac whose numbers are the line in the bars */
	g_autofree char *line = g_strdup_printf(_("The line in the middle of each bar is our %s, measured with the same test. A longer bar is faster."), _(reference_name));
	gtk_box_pack_start(GTK_BOX(top), label(mac, "bm-head", TRUE), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(top), label(when, "bm-dim", FALSE), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(page), top, FALSE, FALSE, 0);
	notes(page, j);
	gtk_box_pack_start(GTK_BOX(page), label(line, "bm-dim", TRUE), FALSE, FALSE, 0);
	for (int g = 0; g < GROUPS; g++) {
		GtkWidget *grid = NULL;
		int row = 0;
		if (every) {
			for (const struct json *t = tests_of(j); t; t = t->next) {
				if (group_of(json_str(t, "name", "")) != g) continue;
				if (!grid) grid = group_new(page, _(group_names[g]));
				row_add(grid, row++, j, t, NULL);
			}
			continue;
		}
		for (const struct plain *p = plain; p->test; p++) {
			const struct json *t = test_of(j, p->test), *w = p->against ? test_of(j, p->against) : NULL;
			if (p->group != (enum group)g || !t) continue;
			if (!grid) grid = group_new(page, _(group_names[g]));
			row_add(grid, row++, j, t, p);
			if (!ok(t) || !ok(w)) continue;
			g_autofree char *n = g4_num(speed_of(t, json_num(w, "median", 0)), 1), *s = g_strdup_printf(_("%s times as fast as without AltiVec"), n);
			cell(grid, label(s, "bm-small", FALSE), 0, row++, 4, 0, 0);
		}
	}
	return sw;
}

/* ---- Two compared ---- */

static char *verdict_words(const struct json *t, const char **cls)
{
	const char *v = json_str(t, "verdict", "");
	double s = json_num(t, "speed", NAN);
	if (!strcmp(v, "faster") || !strcmp(v, "slower")) {
		*cls = !strcmp(v, "faster") ? "bm-faster" : "bm-slower";
		if (s >= 1.995) return speed_words(s);
		g_autofree char *n = g4_num(fabs(s - 1) * 100, fabs(s - 1) < 0.1 ? 1 : 0);
		return g_strdup_printf(s > 1 ? _("%s%% faster") : _("%s%% slower"), n);
	}
	*cls = "bm-dim";
	return g_strdup(!strcmp(v, "same") ? _("no real difference") : !strcmp(v, "unsure") ? _("varies too much to say") : _("can’t be judged"));
}

GtkWidget *compare_page(const struct json *c, const struct json *before, const struct json *after, gboolean every)
{
	GtkWidget *page, *sw = page_new(&page), *top = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);
	int faster = (int)json_num(c, "faster", 0), slower = (int)json_num(c, "slower", 0), same = (int)json_num(c, "same", 0), unsure = (int)json_num(c, "unsure", 0), not = (int)json_num(c, "not_judged", 0);
	g_autofree char *wa = result_when(before), *wb = result_when(after), *ma = result_mac(before), *mb = result_mac(after);
	g_autofree char *a = g_strdup_printf(_("Before: %1$s. %2$s"), wa, ma), *b = g_strdup_printf(_("After: %1$s. %2$s"), wb, mb);
	g_autofree char *head = faster || slower ? g_strdup_printf(_("%1$d faster, %2$d slower"), faster, slower) : g_strdup(_("No real difference"));
	g_autoptr(GString) rest = g_string_new(NULL);
	if (same) g_string_append_printf(rest, P_("%d shows no real difference. ", "%d show no real difference. ", (unsigned long)same), same);
	if (unsure) g_string_append_printf(rest, P_("%d varies too much to say. ", "%d vary too much to say. ", (unsigned long)unsure), unsure);
	if (not) g_string_append_printf(rest, P_("%d can’t be judged. ", "%d can’t be judged. ", (unsigned long)not), not);
	g_strchomp(rest->str);
	gtk_box_pack_start(GTK_BOX(top), label(head, "bm-head", TRUE), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(top), label(rest->str, NULL, TRUE), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(top), label(a, "bm-dim", TRUE), FALSE, FALSE, 6);
	gtk_box_pack_start(GTK_BOX(top), label(b, "bm-dim", TRUE), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(page), top, FALSE, FALSE, 0);
	if (strcmp(json_str(json_get(before, "mac"), "model", ""), json_str(json_get(after, "mac"), "model", ""))) note_add(page, _("These are two different Macs."));
	else {
		double ca = mac_clock_measured(json_get(before, "mac")), cb = mac_clock_measured(json_get(after, "mac"));
		if (ca > 0 && cb > 0 && fabs(ca / cb - 1) > 0.02) {	/* as g4-bench compare has it */
			g_autofree char *wa = clock_words(ca), *wb = clock_words(cb), *s = g_strdup_printf(_("The processor ran at %1$s before, and at %2$s after. That alone changes the numbers."), wa, wb);
			note_add(page, s);
		}
	}
	if ((faster + slower + same + unsure) < not) note_add(page, _("Most tests can’t be judged, because other programs were busy. Quit them, and measure again."));
	for (int g = 0; g < GROUPS; g++) {
		GtkWidget *grid = NULL;
		int row = 0;
		for (const struct json *t = tests_of(c); t; t = t->next) {
			const char *name = json_str(t, "name", ""), *v = json_str(t, "verdict", ""), *cls, *unit = json_str(t, "unit", "");
			if (group_of(name) != g || (!every && strcmp(v, "faster") && strcmp(v, "slower"))) continue;
			const struct plain *p = plain_of(name);
			if (!grid) grid = group_new(page, _(group_names[g]));
			g_autofree char *how = verdict_words(t, &cls), *was = value_words(json_num(t, "first", 0), unit), *is = value_words(json_num(t, "second", 0), unit);
			g_autofree char *tip = g_strdup_printf("%s (%s)", json_str(t, "title", ""), name);
			GtkWidget *l = cell(grid, label(p ? _(p->title) : json_str(t, "title", name), NULL, FALSE), 0, row, 1, NAME_W, 0);
			gtk_widget_set_hexpand(l, TRUE);
			gtk_widget_set_tooltip_text(l, tip);
			cell(grid, label(was, "bm-dim", FALSE), 1, row, 1, VALUE_W, 1);
			cell(grid, label("→", "bm-dim", FALSE), 2, row, 1, 0, .5);
			cell(grid, label(is, NULL, FALSE), 3, row, 1, VALUE_W, 1);
			cell(grid, label(how, cls, FALSE), 4, row++, 1, VERDICT_W, 0);
		}
	}
	gtk_box_pack_start(GTK_BOX(page), label(_("A difference counts when it’s over 2% and chance alone would hardly ever show one like it. How fast some things are changes a little each time a Mac starts: "
		"to be sure of a small difference, measure more than once."), "bm-small", TRUE), FALSE, FALSE, 0);
	return sw;
}
