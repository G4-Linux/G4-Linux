/* SPDX-License-Identifier: GPL-2.0-or-later */
/* For label-sizes.sh: GTK's labels, which remember what they measured, and Pango's layouts, which keep their lines at a new width that changes none.
 *   label-sizes layouts SEED NUMBER [spacing]   layouts of all kinds, each given one width after another: "NUMBER/WIDTHS SUM" of all that can be asked
 *   label-sizes labels SEED STEPS [spacing]     labels to which things happen by chance: "STEP PICTURE what", and for each label "STEP.LABEL SIZES TWIN APART", the sums of all sizes that it
 *                                               asks for and that its twin asks for, and by how much one is another at most: a new one with the same text and settings, made after each step, which has no past
 *   label-sizes window ROWS                     how often a text is broken into lines until a window with that many rows of three labels is there
 * SPACING: with letter spacing too. A line with it that just fits may be broken by Pango all the same, so more sizes hang on a label's past then;
 * at an angle they do so with and without our patches, and each time another way: so there are no labels at an angle then.
 * AT=STEP: that step's sizes, the labels' and the twins', and what the labels are; PICTURE=FILE: and its picture. */
#include <gtk/gtk.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define LABELS 12

static GRand *chance;
static GtkWidget *win, *label[2][LABELS];       /* the labels, and their twins in a window that isn't shown */
static struct { PangoLayout *layout; int spacing; } given[LABELS];     /* a label's layout that was changed behind its back, as long as it's there */
static gboolean spacing;
static int draws, shaped;

static int R(int n) { return n > 0 ? g_rand_int_range(chance, 0, n) : 0; }

static const char *words[] = {"a", "the ", "word ", "letters ", " ", "  ", "i", "W", ". ", "a longer piece of text that goes on for a while ", "\t",
	"\u05e9\u05dc\u05d5\u05dd ", "\u0633\u0644\u0627\u0645 ", "\u65e5\u672c\u8a9e", "e\u0301\u0327", "\n", "\u2029", "\r\n", "123 ",
	"unbreakableunbreakableunbreakable", "fi ffl ", "co\u00adop\u00ader\u00adate ", "\U0001f600", "\u2028", "-", "\u00a0"};
static const char *word(void) { return words[R(3) ? R(10) : R(G_N_ELEMENTS(words))]; }

/* Every piece of text that's shaped goes through here */
void hb_shape(hb_font_t *font, hb_buffer_t *buffer, const hb_feature_t *features, unsigned n)
{
	static void (*real)(hb_font_t *, hb_buffer_t *, const hb_feature_t *, unsigned);
	if (!real) *(void **)&real = dlsym(RTLD_NEXT, "hb_shape");
	shaped++;
	real(font, buffer, features, n);
}

/* Where a letter begins, at I or before it */
static guint letter(const char *t, guint i)
{
	guint n = strlen(t);
	if (i >= n) return n;
	while (i > 0 && (t[i] & 0xc0) == 0x80) i--;
	return i;
}

static void looks(PangoLayout *l)
{
	const char *t = pango_layout_get_text(l);
	int n = strlen(t);
	PangoAttrList *list = pango_attr_list_new();
	for (int k = R(3) ? 0 : 1 + R(4); k; k--) {
		PangoRectangle q = {0, -10 * PANGO_SCALE, 20 * PANGO_SCALE, 14 * PANGO_SCALE};
		PangoAttribute *a;
		switch (R(12)) {
		case 0: a = pango_attr_weight_new(PANGO_WEIGHT_BOLD); break;
		case 1: a = pango_attr_size_new((8 + R(12)) * PANGO_SCALE); break;
		case 2: { int s = R(5000) - 1000; a = spacing ? pango_attr_letter_spacing_new(s) : pango_attr_style_new(PANGO_STYLE_ITALIC); break; }
		case 3: a = pango_attr_rise_new(R(8000) - 4000); break;
		case 4: a = pango_attr_underline_new(PANGO_UNDERLINE_LOW); break;
		case 5: a = pango_attr_foreground_new(1, 2, 3); break;
		case 6: a = pango_attr_shape_new(&q, &q); break;
		case 7: a = pango_attr_scale_new(.7 + R(10) / 10.); break;
		case 8: a = pango_attr_insert_hyphens_new(R(2)); break;
		case 9: a = pango_attr_allow_breaks_new(FALSE); break;
		case 10: a = pango_attr_line_height_new(.8 + R(10) / 10.); break;
		default: a = pango_attr_text_transform_new(PANGO_TEXT_TRANSFORM_UPPERCASE);
		}
		a->start_index = R(3) ? letter(t, R(n + 1)) : 0;
		a->end_index = R(3) ? letter(t, a->start_index + R(n + 1)) : G_MAXUINT;
		pango_attr_list_insert(list, a);
	}
	pango_layout_set_attributes(l, list);
	pango_attr_list_unref(list);
}

/* All that a program can ask a layout for */
static void all_of(GString *o, PangoLayout *l)
{
	PangoRectangle i, g;
	int n = strlen(pango_layout_get_text(l));
	pango_layout_get_extents(l, &i, &g);
	g_string_append_printf(o, "%d %d %d %d/%d %d %d %d base %d lines %d wrapped %d cut %d unknown %d\n", i.x, i.y, i.width, i.height, g.x, g.y, g.width, g.height, pango_layout_get_baseline(l),
		pango_layout_get_line_count(l), pango_layout_is_wrapped(l), pango_layout_is_ellipsized(l), pango_layout_get_unknown_glyphs_count(l));
	PangoLayoutIter *t = pango_layout_get_iter(l);
	do {
		PangoLayoutLine *line = pango_layout_iter_get_line_readonly(t);
		int top, bottom;
		pango_layout_iter_get_line_extents(t, &i, &g);
		pango_layout_iter_get_line_yrange(t, &top, &bottom);
		g_string_append_printf(o, "line %d+%d dir %d start %d: %d %d %d %d/%d %d %d %d, %d-%d, base %d:", pango_layout_line_get_start_index(line), pango_layout_line_get_length(line),
			pango_layout_line_get_resolved_direction(line), pango_layout_line_is_paragraph_start(line), i.x, i.y, i.width, i.height, g.x, g.y, g.width, g.height, top, bottom, pango_layout_iter_get_baseline(t));
		for (GSList *s = line->runs; s; s = s->next) {
			PangoLayoutRun *r = s->data;
			PangoFontDescription *d = r->item->analysis.font ? pango_font_describe(r->item->analysis.font) : NULL;
			char *f = d ? pango_font_description_to_string(d) : g_strdup("none");
			g_string_append_printf(o, " [%d+%d %s %d %d,%d,%d", r->item->offset, r->item->length, f, r->item->analysis.flags, r->y_offset, r->start_x_offset, r->end_x_offset);
			for (int k = 0; k < r->glyphs->num_glyphs; k++) {
				PangoGlyphInfo *x = r->glyphs->glyphs + k;
				g_string_append_printf(o, " %x:%d:%d:%d", x->glyph, x->geometry.width, x->geometry.x_offset, x->geometry.y_offset);
			}
			g_string_append_c(o, ']');
			g_free(f);
			if (d) pango_font_description_free(d);
		}
		g_string_append_c(o, '\n');
	} while (pango_layout_iter_next_line(t));
	pango_layout_iter_free(t);
	for (int k = 0; k <= n; k += 1 + n / 40) {
		PangoRectangle p, s, w;
		int at, x;
		pango_layout_index_to_pos(l, k, &p);
		pango_layout_get_cursor_pos(l, k, &s, &w);
		pango_layout_index_to_line_x(l, k, 0, &at, &x);
		g_string_append_printf(o, "(%d %d %d %d|%d %d|%d %d)", p.x, p.y, p.width, p.height, s.x, w.x, at, x);
	}
}

static void layouts(int n)
{
	PangoContext *c = pango_font_map_create_context(pango_cairo_font_map_get_default());
	PangoFontDescription *font[2] = {pango_font_description_from_string("Inter 11"), pango_font_description_from_string("DejaVu Sans Mono 9")};
	int asked = 0;
	for (int k = 0; k < n; k++) {
		GString *t = g_string_new(NULL);
		for (int w = R(R(4) ? 6 : 30); w >= 0; w--) g_string_append(t, word());
		PangoLayout *l = pango_layout_new(c);
		pango_layout_set_font_description(l, font[!R(4)]);
		pango_layout_set_text(l, t->str, -1);
		looks(l);
		pango_layout_set_wrap(l, R(4));
		pango_layout_set_ellipsize(l, R(2) ? 0 : R(4));
		if (!R(4)) pango_layout_set_height(l, R(2) ? -1 - R(3) : R(80) * PANGO_SCALE);
		if (!R(6)) pango_layout_set_indent(l, (R(60) - 30) * PANGO_SCALE);
		if (!R(6)) pango_layout_set_justify(l, TRUE);
		if (!R(6)) pango_layout_set_justify_last_line(l, TRUE);
		if (!R(3)) pango_layout_set_alignment(l, R(3));
		if (!R(6)) pango_layout_set_spacing(l, R(4000));
		if (!R(6)) pango_layout_set_line_spacing(l, R(3) * .7);
		if (!R(8)) pango_layout_set_single_paragraph_mode(l, TRUE);
		if (!R(8)) pango_layout_set_auto_dir(l, FALSE);
		if (!R(8)) {
			PangoTabArray *a = pango_tab_array_new_with_positions(1, TRUE, R(2) ? PANGO_TAB_LEFT : PANGO_TAB_RIGHT, 20 + R(90));
			pango_layout_set_tabs(l, a);
			pango_tab_array_free(a);
		}
		int natural = 0;
		GString *widths = g_string_new(NULL);
		for (int s = 0; s < 6; s++) {
			int w;
			switch (R(8)) {
			case 0: w = -1; break;
			case 1: w = 0; break;
			case 2: w = natural; break;
			case 3: w = MAX(0, natural - 1); break;
			case 4: w = natural + 1; break;
			case 5: w = natural + R(50000); break;
			default: w = R(500) * PANGO_SCALE;
			}
			if (s == 0 && R(2)) w = -1;
			pango_layout_set_width(l, w);
			g_string_append_printf(widths, " %d", w);
			/* Now and then somebody else holds a line; and not every width is asked for anything */
			PangoLayoutLine *held = R(12) ? NULL : pango_layout_line_ref(pango_layout_get_line(l, 0));
			if (R(4)) { int h; if (R(2)) pango_layout_get_size(l, w < 0 ? &natural : NULL, &h); else (void)pango_layout_get_line_count(l); }
			if (R(3)) {
				GString *o = g_string_new(NULL);
				all_of(o, l);
				printf("%d/%d %08x%s\n", k, s, g_str_hash(o->str), widths->str);
				asked++;
				g_string_free(o, TRUE);
			}
			if (held) pango_layout_line_unref(held);
		}
		g_string_free(widths, TRUE);
		g_string_free(t, TRUE);
		g_object_unref(l);
	}
	printf("end: %d layouts, asked %d times\n", n, asked);
}

static gboolean on_draw(GtkWidget *w, cairo_t *c, gpointer u) { (void)w; (void)c; (void)u; draws++; return FALSE; }

/* Until nothing has been drawn for 45 ms */
static void settle(void)
{
	gint64 since = g_get_monotonic_time(), stop = since + 3000000;
	for (int seen = draws;;) {
		while (g_main_context_iteration(NULL, FALSE)) ;
		gint64 now = g_get_monotonic_time();
		if (draws != seen) { seen = draws; since = now; }
		if (now - since > 45000 || now > stop) return;
		g_usleep(3000);
	}
}

static guint picture(const char *file)
{
	GdkWindow *w = gtk_widget_get_window(win);
	gdk_display_sync(gdk_display_get_default());
	GdkPixbuf *p = gdk_pixbuf_get_from_window(w, 0, 0, gdk_window_get_width(w), gdk_window_get_height(w));
	const guchar *d = gdk_pixbuf_read_pixels(p);
	int s = gdk_pixbuf_get_rowstride(p), k = gdk_pixbuf_get_width(p) * gdk_pixbuf_get_n_channels(p);
	guint h = 5381;
	for (int y = 0; y < gdk_pixbuf_get_height(p); y++)
		for (int x = 0; x < k; x++) h = h * 33 + d[y * s + x];
	if (file) gdk_pixbuf_save(p, file, "png", NULL, NULL);
	g_object_unref(p);
	return h;
}

static char *text(gboolean markup)
{
	static const char *look[] = {"<b>%s</b>", "<small>%s</small>", "<span size='x-large'>%s</span>", "<a href='x'>%s</a>", "<i>%s</i>", "<u>%s</u>", "<tt>%s</tt>", "<span letter_spacing='3000'>%s</span>"};
	GString *t = g_string_new(NULL);
	for (int w = R(R(4) ? 7 : 25); w > 0; w--) {
		const char *q = word();
		if (markup && !R(3)) g_string_append_printf(t, look[R(spacing ? 8 : 7)], q);
		else g_string_append(t, q);
	}
	return g_string_free(t, FALSE);
}

/* All the sizes a label can be asked for */
static void sizes(GString *o, GtkWidget *w)
{
	static const int at[] = {1, 40, 90, 160, 300};
	int m, n, a, b, least;
	gtk_widget_get_preferred_width(w, &least, &n);
	g_string_append_printf(o, "%d-%d", least, n);
	gtk_widget_get_preferred_height(w, &m, &n);
	g_string_append_printf(o, " %d-%d", m, n);
	gtk_widget_get_preferred_height_and_baseline_for_width(w, -1, &m, &n, &a, &b);
	g_string_append_printf(o, " %d-%d:%d:%d", m, n, a, b);
	for (guint i = 0; i < G_N_ELEMENTS(at); i++) {
		gtk_widget_get_preferred_height_and_baseline_for_width(w, MAX(least, at[i]), &m, &n, &a, &b);
		g_string_append_printf(o, " %d-%d:%d:%d", m, n, a, b);
		gtk_widget_get_preferred_width_for_height(w, at[i], &m, &n);
		g_string_append_printf(o, "/%d-%d", m, n);
	}
	g_string_append_c(o, '\n');
}

/* One thing that a program does with a label, or somebody with the window */
static const char *step(void)
{
	static char s[60];
	int k = R(LABELS), what = R(26), a = R(2), b = R(5), c = R(40);
	char *t = what < 3 ? text(FALSE) : what < 5 ? text(TRUE) : NULL;
	if (what == 20) {               /* (what comes next waits until it has that size) */
		int w = 250 + R(450), h = 200 + R(400);
		gtk_window_resize(GTK_WINDOW(win), w, h);
		for (gint64 end = g_get_monotonic_time() + 2000000; g_get_monotonic_time() < end; g_usleep(1000)) {
			while (g_main_context_iteration(NULL, FALSE)) ;
			if (gtk_widget_get_allocated_width(win) == w && gtk_widget_get_allocated_height(win) == h) break;
		}
	}
	GtkWidget *w = label[0][k];
	GtkLabel *q = GTK_LABEL(w);
	GtkStyleContext *style = gtk_widget_get_style_context(w);
	switch (what) {
	case 0: case 1: case 2: gtk_label_set_text(q, t); break;
	case 3: case 4: gtk_label_set_markup(q, t); break;
	case 5: case 6: gtk_label_set_line_wrap(q, a); break;
	case 7: gtk_label_set_line_wrap_mode(q, b % 3); break;
	case 8: case 9: gtk_label_set_ellipsize(q, c % 4); break;
	case 10: gtk_label_set_width_chars(q, a ? -1 : c % 30); break;
	case 11: gtk_label_set_max_width_chars(q, a ? -1 : c); break;
	case 12: gtk_label_set_lines(q, a ? -1 : 1 + b % 3); break;
	case 13: gtk_label_set_justify(q, c % 4); break;
	case 14: gtk_label_set_xalign(q, b % 3 * .5); gtk_label_set_yalign(q, c % 3 * .5); break;
	case 15: if (!spacing) gtk_label_set_angle(q, b < 3 ? 0 : c % 4 * 90 + a * 30); break;
	case 16: gtk_label_set_single_line_mode(q, a); break;
	case 17: gtk_label_set_selectable(q, a); break;
	case 18: if (gtk_style_context_has_class(style, "big")) gtk_style_context_remove_class(style, "big"); else gtk_style_context_add_class(style, "big"); break;
	case 19: {
		PangoAttrList *l = pango_attr_list_new();
		pango_attr_list_insert(l, a ? pango_attr_scale_new(1.4) : spacing ? pango_attr_letter_spacing_new(2000) : pango_attr_rise_new(2000));
		gtk_label_set_attributes(q, b < 3 ? l : NULL);
		pango_attr_list_unref(l);
		break;
	}
	case 21: gtk_widget_set_margin_start(w, c % 20); g_object_set(w, "xpad", c % 12, "ypad", b, NULL); break;
	case 22: gtk_widget_set_hexpand(w, a); break;
	case 23: {                      /* behind the label's back */
		PangoLayout *l = gtk_label_get_layout(q);
		if (!a) break;
		pango_layout_set_spacing(l, c * 75);
		given[k].spacing = c * 75;
		if (given[k].layout) g_object_remove_weak_pointer(G_OBJECT(given[k].layout), (gpointer *)&given[k].layout);
		given[k].layout = l;
		g_object_add_weak_pointer(G_OBJECT(l), (gpointer *)&given[k].layout);
		break;
	}
	case 24: gtk_widget_set_direction(w, a ? GTK_TEXT_DIR_RTL : GTK_TEXT_DIR_LTR); break;
	case 25: gtk_widget_set_visible(w, b); break;
	}
	g_free(t);
	g_snprintf(s, sizeof s, "label %d, %d", k, what);
	return s;
}

/* A window with the labels in a grid, a list, a button and boxes */
static GtkWidget *with_labels(GtkWidget **l, char **t)
{
	GtkWidget *w = gtk_window_new(GTK_WINDOW_TOPLEVEL), *sw = gtk_scrolled_window_new(NULL, NULL), *grid = gtk_grid_new(), *list = gtk_list_box_new(), *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	gtk_window_set_default_size(GTK_WINDOW(w), 420, 380);
	gtk_scrolled_window_set_overlay_scrolling(GTK_SCROLLED_WINDOW(sw), FALSE);
	gtk_container_add(GTK_CONTAINER(w), sw);
	gtk_container_add(GTK_CONTAINER(sw), grid);
	for (int i = 0; i < LABELS; i++) {
		l[i] = gtk_label_new(t[i]);
		if (i < 6) gtk_grid_attach(GTK_GRID(grid), l[i], i % 2, i / 2, 1, 1);
		else if (i < 9) gtk_container_add(GTK_CONTAINER(list), l[i]);
		else {
			GtkWidget *b = i == 10 ? gtk_button_new() : gtk_event_box_new();
			gtk_container_add(GTK_CONTAINER(b), l[i]);
			gtk_box_pack_start(GTK_BOX(row), b, i == 11, TRUE, 0);
		}
	}
	gtk_grid_attach(GTK_GRID(grid), list, 0, 3, 2, 1);
	gtk_grid_attach(GTK_GRID(grid), row, 0, 4, 2, 1);
	g_signal_connect_after(grid, "draw", G_CALLBACK(on_draw), NULL);
	gtk_widget_show_all(sw);
	return w;
}

/* A new label for each, as the label is now */
static GtkWidget *twins(void)
{
	static const char *of_label[] = {"use-markup", "label", "attributes", "wrap", "wrap-mode", "ellipsize", "width-chars", "max-width-chars", "lines", "justify", "xalign", "yalign", "angle", "single-line-mode", "selectable",
		"margin-left", "margin-right", "xpad", "ypad"};      /* (GTK keeps the margin at the start as the one on that side) */
	char *t[LABELS] = {NULL};
	GtkWidget *w = with_labels(label[1], t);
	for (int i = 0; i < LABELS; i++) {
		for (guint k = 0; k < G_N_ELEMENTS(of_label); k++) {
			GValue v = G_VALUE_INIT;
			g_object_get_property(G_OBJECT(label[0][i]), of_label[k], &v);
			g_object_set_property(G_OBJECT(label[1][i]), of_label[k], &v);
			g_value_unset(&v);
		}
		gtk_widget_set_direction(label[1][i], gtk_widget_get_direction(label[0][i]));
		if (gtk_style_context_has_class(gtk_widget_get_style_context(label[0][i]), "big")) gtk_style_context_add_class(gtk_widget_get_style_context(label[1][i]), "big");
		if (given[i].layout) pango_layout_set_spacing(gtk_label_get_layout(GTK_LABEL(label[1][i])), given[i].spacing);
	}
	return w;
}

/* By how much a number in one is another than in the other, at most */
static int apart(const char *a, const char *b)
{
	int most = 0;
	while (*a && *b) {
		char *c, *d;
		long x = strtol(a, &c, 10), y = strtol(b, &d, 10);
		if (c == a || d == b) { if (*a++ != *b++) return 9999; continue; }
		most = MAX(most, (int)labs(x - y));
		a = c;
		b = d;
	}
	return *a || *b ? 9999 : most;
}

static void labels(int n)
{
	GtkCssProvider *p = gtk_css_provider_new();
	char *t[LABELS];
	gtk_css_provider_load_from_data(p, "label.big { font-size: 17pt; }", -1, NULL);
	gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(p), 700);
	for (int i = 0; i < LABELS; i++) t[i] = text(FALSE);
	win = with_labels(label[0], t);
	gtk_widget_show(win);
	settle();
	settle();
	for (int k = 1; k <= n; k++) {
		char all[200];
		g_strlcpy(all, step(), sizeof all);
		if (!R(5)) {            /* two at once, and between them a label is asked */
			GString *o = g_string_new(NULL);
			sizes(o, label[0][R(LABELS)]);
			g_string_free(o, TRUE);
			g_strlcat(all, "; ", sizeof all);
			g_strlcat(all, step(), sizeof all);
		}
		settle();
		printf("%d %08x %s\n", k, picture(getenv("AT") && atoi(getenv("AT")) == k ? getenv("PICTURE") : NULL), all);
		GtkWidget *other = twins();
		for (int i = 0; i < LABELS; i++) if (gtk_widget_get_visible(label[0][i])) {
			GString *o = g_string_new(NULL), *q = g_string_new(NULL);
			sizes(o, label[0][i]);
			sizes(q, label[1][i]);
			printf("%d.%d %08x %08x %d\n", k, i, g_str_hash(o->str), g_str_hash(q->str), apart(o->str, q->str));
			if (getenv("AT") && atoi(getenv("AT")) == k) {
				GtkLabel *l = GTK_LABEL(label[1][i]);
				char *t = g_strescape(gtk_label_get_text(l), NULL);
				printf("%s%s  wrap %d/%d, ellipsis %d, lines %d, letters %d to %d, angle %.0f, given %d: \"%s\"\n", o->str, q->str, gtk_label_get_line_wrap(l), gtk_label_get_line_wrap_mode(l), gtk_label_get_ellipsize(l),
					gtk_label_get_lines(l), gtk_label_get_width_chars(l), gtk_label_get_max_width_chars(l), gtk_label_get_angle(l), gtk_widget_get_allocated_width(label[0][i]), t);
				g_free(t);
			}
			g_string_free(o, TRUE);
			g_string_free(q, TRUE);
		}
		gtk_widget_destroy(other);
	}
	printf("end: %d steps\n", n);
}

static void window(int rows)
{
	GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL), *list = gtk_list_box_new();
	win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	gtk_window_set_default_size(GTK_WINDOW(win), 300, 500);
	gtk_container_add(GTK_CONTAINER(win), sw);
	gtk_container_add(GTK_CONTAINER(sw), list);
	for (int i = 0; i < rows; i++) {
		GtkWidget *b = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
		for (int k = 0; k < 3; k++) {
			char *t = g_strdup_printf(k == 0 ? "Row %d" : k == 1 ? "What's in row %d, which is a little longer than the window is wide" : "%d", i);
			GtkWidget *l = gtk_label_new(t);
			gtk_label_set_xalign(GTK_LABEL(l), 0);
			if (k < 2) gtk_label_set_ellipsize(GTK_LABEL(l), PANGO_ELLIPSIZE_END);
			gtk_container_add(GTK_CONTAINER(b), l);
			g_free(t);
		}
		gtk_container_add(GTK_CONTAINER(list), b);
	}
	g_signal_connect_after(list, "draw", G_CALLBACK(on_draw), NULL);
	gtk_widget_show_all(win);
	settle();
	printf("end: %d rows, %.2f times for each label\n", rows, shaped / (3. * rows));
}

int main(int c, char **v)
{
	if (c < 3) return 2;
	chance = g_rand_new_with_seed(atoi(v[2]));
	spacing = c > 4 && !strcmp(v[4], "spacing");
	if (!strcmp(v[1], "layouts") && c > 3) { layouts(atoi(v[3])); return 0; }
	gtk_init(&c, &v);
	g_object_set(gtk_settings_get_default(), "gtk-enable-animations", FALSE, NULL);
	if (!strcmp(v[1], "labels") && c > 3) labels(atoi(v[3]));
	else if (!strcmp(v[1], "window")) window(atoi(v[2]));
	else return 2;
	return 0;
}
