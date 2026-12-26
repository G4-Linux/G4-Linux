/* SPDX-License-Identifier: GPL-2.0-or-later */
/* For text-view.sh: GTK's text view, whose paragraphs in sight stay laid out and of which only the lines that changed are drawn.
 *   text-view chance SEED STEPS [blink]   things that somebody might do, by chance. After each: "STEP SUM what", the sum of the picture when all
 *                                         of it is drawn again; and "STALE STEP ..." if what was on the screen before that was another
 *   text-view letters LENGTH end|middle   letters into a paragraph: how often one was laid out for each, and how much of the view was drawn
 *   text-view numbers                     the cursor goes from the third line of a paragraph to the third of another, and off and on
 *   text-view composing                   the cursor goes to another paragraph while an input method composes
 * SOURCE=c: in GtkSourceView's view with line numbers and the colours of C (SOURCE=plain: without colours), which says that it draws nothing that goes by paragraphs.
 * PICTURES=folder: both pictures of each step that's stale; AT=STEP: that step's picture; ANEW=STEP: with every paragraph laid out again. */
#include <gtk/gtk.h>
#include <gdk/gdkx.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static GtkWidget *win, *tv;
static GtkTextBuffer *b;
static GRand *chance;
static GPtrArray *tags;
static int draws, layouts, width = 420;
static double area;
static gboolean composing;

/* Each paragraph that's laid out is a layout of Pango's that gets its text (line numbers are short, and have layouts of their own) */
void pango_layout_set_text(PangoLayout *l, const char *t, int n)
{
	static void (*real)(PangoLayout *, const char *, int);
	if (!real) real = (void (*)(PangoLayout *, const char *, int))dlsym(RTLD_NEXT, "pango_layout_set_text");
	if ((n < 0 ? strlen(t) : (size_t)n) > 40) layouts++;
	real(l, t, n);
}

static gboolean on_draw(GtkWidget *w, cairo_t *cr, gpointer u)
{
	(void)w; (void)u;
	cairo_rectangle_list_t *l = cairo_copy_clip_rectangle_list(cr);
	for (int i = 0; i < l->num_rectangles; i++) area += l->rectangles[i].width * l->rectangles[i].height;
	cairo_rectangle_list_destroy(l);
	draws++;
	return FALSE;
}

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

static GdkPixbuf *picture(void)
{
	GdkWindow *w = gtk_widget_get_window(win);
	gdk_display_sync(gdk_display_get_default());
	return gdk_pixbuf_get_from_window(w, 0, 0, gdk_window_get_width(w), gdk_window_get_height(w));
}

static guint sum(GdkPixbuf *p)
{
	const guchar *d = gdk_pixbuf_read_pixels(p);
	int s = gdk_pixbuf_get_rowstride(p), w = gdk_pixbuf_get_width(p) * gdk_pixbuf_get_n_channels(p);
	guint h = 5381;
	for (int y = 0; y < gdk_pixbuf_get_height(p); y++)
		for (int x = 0; x < w; x++) h = h * 33 + d[y * s + x];
	return h;
}

/* How many points differ, and where */
static int differ(GdkPixbuf *a, GdkPixbuf *c, GdkRectangle *o)
{
	int w = gdk_pixbuf_get_width(a), h = gdk_pixbuf_get_height(a), k = gdk_pixbuf_get_n_channels(a), n = 0, x0 = w, y0 = h, x1 = 0, y1 = 0;
	const guchar *p = gdk_pixbuf_read_pixels(a), *q = gdk_pixbuf_read_pixels(c);
	int s = gdk_pixbuf_get_rowstride(a), t = gdk_pixbuf_get_rowstride(c);
	if (w != gdk_pixbuf_get_width(c) || h != gdk_pixbuf_get_height(c)) return -1;
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++)
			if (memcmp(p + y * s + x * k, q + y * t + x * k, 3)) {
				n++;
				x0 = MIN(x0, x); y0 = MIN(y0, y); x1 = MAX(x1, x); y1 = MAX(y1, y);
			}
	*o = (GdkRectangle){x0, y0, x1 - x0 + 1, y1 - y0 + 1};
	return n;
}

static void save(GdkPixbuf *p, int step, const char *what)
{
	if (!getenv("PICTURES")) return;
	char *f = g_strdup_printf("%s/%d-%s.png", getenv("PICTURES"), step, what);
	gdk_pixbuf_save(p, f, "png", NULL, NULL);
	g_free(f);
}

/* A key as the keyboard sends it, for the input method */
static void key(guint k, guint state)
{
	GdkDisplay *d = gdk_display_get_default();
	GdkKeymapKey *ks = NULL;
	int n = 0;
	gdk_keymap_get_entries_for_keyval(gdk_keymap_get_for_display(d), k, &ks, &n);
	for (int up = 0; up < 2; up++) {
		GdkEvent *e = gdk_event_new(up ? GDK_KEY_RELEASE : GDK_KEY_PRESS);
		e->key.window = g_object_ref(gtk_widget_get_window(tv));
		e->key.send_event = TRUE;
		e->key.time = GDK_CURRENT_TIME;
		e->key.state = state;
		e->key.keyval = k;
		e->key.hardware_keycode = n ? ks[0].keycode : 0;
		gdk_event_set_device(e, gdk_seat_get_keyboard(gdk_display_get_default_seat(d)));
		gtk_widget_event(tv, e);
		gdk_event_free(e);
	}
	g_free(ks);
}
static void compose(guint k) { key(k, GDK_CONTROL_MASK | GDK_SHIFT_MASK); }

static int R(int n) { return n > 0 ? g_rand_int_range(chance, 0, n) : 0; }
static void somewhere(GtkTextIter *i) { gtk_text_buffer_get_iter_at_offset(b, i, R(gtk_text_buffer_get_char_count(b) + 1)); }
static void nearby(GtkTextIter *i)
{
	gtk_text_buffer_get_iter_at_mark(b, i, gtk_text_buffer_get_insert(b));
	gtk_text_iter_forward_chars(i, R(400) - 200);
}
static void piece(GtkTextIter *i, GtkTextIter *j, int most) { nearby(i); *j = *i; gtk_text_iter_forward_chars(j, R(most)); }

static void tag(const char *p, ...)
{
	GtkTextTag *t = gtk_text_tag_new(NULL);
	va_list a;
	va_start(a, p);
	g_object_set_valist(G_OBJECT(t), p, a);
	va_end(a);
	gtk_text_tag_table_add(gtk_text_buffer_get_tag_table(b), t);
	g_ptr_array_add(tags, t);
}

static const char *words[] = {"a", "the ", "word ", "letters ", " ", "  ", "i", "W", ". ", "a longer piece of text that goes on for a while ", "\t",
	"\u05e9\u05dc\u05d5\u05dd ", "\u0633\u0644\u0627\u0645 ", "\u65e5\u672c\u8a9e", "e\u0301\u0327\u032d", "Z\u0301\u0302\u0303\u0304\u0323\u0324\u0325", "123 ",
	"unbreakableunbreakableunbreakableunbreakableunbreakableunbreakable", "fi ffl ", "- ", "\u00ad", "\U0001f600"};

/* One thing somebody might do; what it was */
static const char *step(void)
{
	static char s[90];
	GtkTextIter i, j;
	int k = R(100);

	/* It goes on composing, ends, or is left as it is while something else happens */
	if (composing && (k = R(3)) < 2) {
		if (k == 0) { composing = FALSE; key(GDK_KEY_space, 0); return "the input method ends"; }
		compose(GDK_KEY_4);
		return "the input method, one more";
	}
	k = R(100);
	if (k < 28) {
		const char *w = words[R(4) ? R(9) : R(G_N_ELEMENTS(words))];
		gtk_text_buffer_delete_selection(b, TRUE, TRUE);
		gtk_text_buffer_insert_interactive_at_cursor(b, w, -1, TRUE);
		g_snprintf(s, sizeof s, "types \"%.40s\"", w);
		return s;
	}
	if (k < 34) { g_signal_emit_by_name(tv, "delete-from-cursor", R(3) ? GTK_DELETE_CHARS : GTK_DELETE_WORD_ENDS, R(2) ? 1 : -1); return "deletes"; }
	if (k < 37) { g_signal_emit_by_name(tv, "backspace"); return "backspace"; }
	if (k < 40) { g_signal_emit_by_name(tv, "insert-at-cursor", "\n"); return "a new paragraph"; }
	if (k < 52) {
		static const GtkMovementStep m[] = {GTK_MOVEMENT_LOGICAL_POSITIONS, GTK_MOVEMENT_VISUAL_POSITIONS, GTK_MOVEMENT_WORDS, GTK_MOVEMENT_DISPLAY_LINES,
			GTK_MOVEMENT_DISPLAY_LINE_ENDS, GTK_MOVEMENT_PARAGRAPHS, GTK_MOVEMENT_PARAGRAPH_ENDS, GTK_MOVEMENT_PAGES};
		int q = R(G_N_ELEMENTS(m)), far = R(3) == 0;
		g_signal_emit_by_name(tv, "move-cursor", m[q], R(2) ? 1 : -1, far);
		g_snprintf(s, sizeof s, "moves the cursor (%d%s)", q, far ? ", selecting" : "");
		return s;
	}
	if (k < 56) { piece(&i, &j, R(2) ? 300 : 1); gtk_text_buffer_select_range(b, &i, &j); return "places the cursor, or selects"; }
	if (k < 58) {
		somewhere(&i);
		gtk_text_buffer_place_cursor(b, &i);
		gtk_text_view_scroll_mark_onscreen(GTK_TEXT_VIEW(tv), gtk_text_buffer_get_insert(b));
		return "goes elsewhere";
	}
	if (k < 61) { piece(&i, &j, 200); gtk_text_buffer_delete(b, &i, &j); return "deletes a piece"; }
	if (k < 63) { nearby(&i); gtk_text_buffer_insert(b, &i, R(2) ? "put in elsewhere " : "two\nparagraphs", -1); return "text comes in elsewhere"; }
	if (k < 73) {
		int t = R(tags->len);
		piece(&i, &j, 250);
		if (R(3)) gtk_text_buffer_apply_tag(b, tags->pdata[t], &i, &j);
		else gtk_text_buffer_remove_tag(b, tags->pdata[t], &i, &j);
		g_snprintf(s, sizeof s, "a tag (%d)", t);
		return s;
	}
	if (k < 74) {   /* (GTK tells nobody that a tag's priority has changed) */
		gtk_text_tag_set_priority(tags->pdata[R(tags->len)], R(tags->len));
		piece(&i, &j, 30);
		gtk_text_buffer_apply_tag(b, tags->pdata[0], &i, &j);
		gtk_widget_queue_draw(tv);
		return "a tag's priority";
	}
	if (k < 75) { static const char *c[] = {"red", "#22aa44", "purple"}; g_object_set(tags->pdata[1], "foreground", c[R(3)], NULL); return "a tag's colour"; }
	if (k < 76) { g_object_set(tags->pdata[2], "size-points", 9. + R(12), NULL); return "a tag's size"; }
	if (k < 78) {
		GdkPixbuf *p = gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, 8 + R(60), 8 + R(40));
		gdk_pixbuf_fill(p, 0x3070c0ff);
		nearby(&i);
		gtk_text_buffer_insert_pixbuf(b, &i, p);
		g_object_unref(p);
		return "a picture";
	}
	if (k < 79) {
		nearby(&i);
		GtkTextChildAnchor *a = gtk_text_buffer_create_child_anchor(b, &i);
		GtkWidget *w = R(2) ? gtk_label_new("a label") : gtk_button_new_with_label("a button");
		gtk_widget_show(w);
		gtk_text_view_add_child_at_anchor(GTK_TEXT_VIEW(tv), w, a);
		return "a widget";
	}
	if (k < 85) {
		GtkAdjustment *a = gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(tv));
		gtk_adjustment_set_value(a, gtk_adjustment_get_value(a) + R(400) - 200);
		return "scrolls";
	}
	if (k < 86) {
		static const GtkWrapMode m[] = {GTK_WRAP_WORD, GTK_WRAP_WORD_CHAR, GTK_WRAP_CHAR, GTK_WRAP_NONE, GTK_WRAP_WORD_CHAR};
		gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(tv), m[R(G_N_ELEMENTS(m))]);
		return "how lines are broken";
	}
	if (k < 87) {   /* (not before it's there: what comes next would be before it on one day and after it on another) */
		int height = 260 + R(120);
		width = 300 + R(300);
		gtk_window_resize(GTK_WINDOW(win), width, height);
		for (gint64 end = g_get_monotonic_time() + 2000000; g_get_monotonic_time() < end; g_usleep(1000)) {
			while (g_main_context_iteration(NULL, FALSE)) ;
			if (gdk_window_get_width(gtk_widget_get_window(win)) == width && gdk_window_get_height(gtk_widget_get_window(win)) == height &&
			    gtk_widget_get_allocated_width(win) == width && gtk_widget_get_allocated_height(win) == height) break;
		}
		return "another width";
	}
	if (k < 88) { gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(tv), !gtk_text_view_get_cursor_visible(GTK_TEXT_VIEW(tv))); return "the cursor on or off"; }
	if (k < 89) { g_signal_emit_by_name(tv, "toggle-overwrite"); return "overwrites, or not"; }
	if (k < 91) { nearby(&i); gtk_text_mark_set_visible(gtk_text_buffer_create_mark(b, NULL, &i, R(2)), TRUE); return "a mark that's seen"; }
	if (k < 95) {
		gtk_text_buffer_delete_selection(b, TRUE, TRUE);
		gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(tv), TRUE);
		compose(GDK_KEY_U);
		compose(GDK_KEY_2);
		composing = TRUE;
		return "the input method composes";
	}
	if (k < 96) { gtk_text_view_set_left_margin(GTK_TEXT_VIEW(tv), R(30)); return "a margin"; }
	if (k < 98) {
		piece(&i, &j, 6);
		char *t = gtk_text_buffer_get_text(b, &i, &j, TRUE);
		gtk_text_buffer_delete(b, &i, &j);
		gtk_text_buffer_insert(b, &i, t, -1);
		g_free(t);
		return "the same text again";
	}
	somewhere(&i);
	gtk_text_buffer_insert(b, &i, "\u05e9\u05dc\u05d5\u05dd \u05e2\u05d5\u05dc\u05dd\n123\n\n", -1);
	return "another direction";
}

/* What's on the screen now against all of it drawn again. ANEW: with every paragraph laid out again too */
static int stale(int k, const char *what, gboolean at_once, gboolean anew)
{
	GdkRectangle o;
	if (at_once) gdk_window_process_all_updates();  /* (what the last blink has ordered, and nothing more) */
	GdkPixbuf *p = picture(), *q;
	if (anew) gtk_widget_reset_style(tv);
	gtk_widget_queue_draw(tv);
	if (at_once) gdk_window_process_all_updates();  /* (a blinking cursor would be another one after a while) */
	else settle();
	q = picture();
	int d = differ(p, q, &o);
	/* (while the cursor blinks, GtkSourceView's line numbers are a step behind now and then, without our patches as with them: they get whole
	 * paragraphs to draw as before) */
	if (at_once && d > 0 && o.x + o.width <= gtk_text_view_get_border_window_size(GTK_TEXT_VIEW(tv), GTK_TEXT_WINDOW_LEFT)) d = 0;
	/* (what's composed where a paragraph begins has the look of the paragraph that was laid out last, without our patches: so it isn't compared) */
	GtkTextIter i;
	gtk_text_buffer_get_iter_at_mark(b, &i, gtk_text_buffer_get_insert(b));
	if (!at_once && composing && gtk_text_iter_starts_line(&i)) printf("%d composing where a paragraph begins, %s\n", k, what);
	else if (!at_once) printf("%d %08x %s\n", k, sum(q), what);
	if (d) {
		printf("STALE %d %d points, %dx%d+%d+%d%s, after: %s\n", k, d, o.width, o.height, o.x, o.y, anew ? " when laid out again" : "", what);
		save(p, k, "screen");
		save(q, k, "redrawn");
	}
	if (getenv("AT") && atoi(getenv("AT")) == k) save(q, k, "at");
	g_object_unref(p);
	g_object_unref(q);
	return d != 0;
}

static void by_chance(int seed, int n, gboolean blink)
{
	int bad = 0, blinks = 0, composed = 0, moved = 0;
	guint was = 0;
	chance = g_rand_new_with_seed(seed);
	GString *t = g_string_new(NULL);
	for (int p = 0; p < 24; p++) {
		for (int l = p % 5 == 0 ? 900 : p % 5 == 1 ? 0 : R(300); l > 0;) { const char *w = words[R(10)]; g_string_append(t, w); l -= strlen(w); }
		g_string_append_c(t, '\n');
	}
	gtk_text_buffer_set_text(b, t->str, -1);
	g_string_free(t, TRUE);
	GtkTextIter i;
	gtk_text_buffer_get_iter_at_offset(b, &i, 700);
	gtk_text_buffer_place_cursor(b, &i);
	settle();
	for (int k = 1; k <= n; k++) {
		char all[400] = "";
		/* Now and then some at once, before anything of it is drawn */
		for (int more = R(4) == 0 ? 2 + R(3) : 1; more; more--) {
			gboolean before = composing;
			const char *s = step();
			composed += composing;
			moved += before && composing && !strstr(s, "input method");
			g_strlcat(all, s, sizeof all);
			if (more > 1) { g_strlcat(all, "; ", sizeof all); if (R(2)) while (g_main_context_iteration(NULL, FALSE)) ; }
		}
		settle();
		if (!blink) { bad += stale(k, all, FALSE, k % 8 == 0 || (getenv("ANEW") && atoi(getenv("ANEW")) == k)); fflush(stdout); continue; }
		for (int z = 0; z < 4; z++) {           /* once at each time of its blinking, more or less */
			GdkPixbuf *p = picture();
			guint now = sum(p);
			blinks += z && now != was;
			was = now;
			g_object_unref(p);
			bad += stale(k, all, TRUE, FALSE);
			for (gint64 end = g_get_monotonic_time() + 45000; g_get_monotonic_time() < end; g_usleep(2000)) while (g_main_context_iteration(NULL, FALSE)) ;
		}
		fflush(stdout);
	}
	printf("end: %d steps, %d stale, %d while composing, %d of them something else", n, bad, composed, moved);
	if (blink) printf(", %d blinks", blinks);
	puts("");
}

static void letters(int length, gboolean end)
{
	const char *t = "A page of words, as a letter has them, so that a line is broken now and then. ";
	enum { N = 12 };
	GString *s = g_string_new(NULL);
	int bad = 0;
	GtkTextIter i;
	while (s->len < 4600) {
		for (int k = 0; k < length; k++) g_string_append_c(s, t[k % strlen(t)]);
		g_string_append_c(s, '\n');
	}
	gtk_text_buffer_set_text(b, s->str, -1);
	g_string_free(s, TRUE);
	gtk_window_resize(GTK_WINDOW(win), 700, 500);
	gtk_text_buffer_get_iter_at_line_offset(b, &i, 0, end ? length : length / 2);
	gtk_text_buffer_place_cursor(b, &i);
	settle();
	g_signal_emit_by_name(tv, "insert-at-cursor", "x");
	settle();
	layouts = 0;
	area = 0;
	for (int k = 0; k < N; k++) {
		char l[2] = {k % 6 == 5 ? ' ' : 'a' + k, 0};
		g_signal_emit_by_name(tv, "insert-at-cursor", l);
		settle();
	}
	printf("letters: %.1f layouts each, %.0f points drawn\n", layouts / (double)N, area / N);
	bad = stale(1, "letters", FALSE, TRUE);
	printf("end: %d stale\n", bad);
}

/* The cursor goes from the third paragraph into the second while the input method composes: the cursor there must be where it is without that */
static void other_paragraph(void)
{
	GdkPixbuf *p[2];
	GdkRectangle o;
	GtkTextIter i;
	int d;
	for (int with = 0; with < 2; with++) {
		gtk_text_buffer_set_text(b, "The first paragraph.\nThe second one is longer, so that it takes more than one line of the view, or even three of them.\nThe third.", -1);
		gtk_text_buffer_get_end_iter(b, &i);
		gtk_text_buffer_place_cursor(b, &i);
		settle();
		if (with) { compose(GDK_KEY_U); compose(GDK_KEY_2); compose(GDK_KEY_4); compose(GDK_KEY_6); settle(); }
		gtk_text_buffer_get_iter_at_line(b, &i, 1);
		gtk_text_iter_forward_to_line_end(&i);
		gtk_text_buffer_place_cursor(b, &i);
		settle();
		if (with) {     /* (whatever became of what was composed goes) */
			GtkTextIter j;
			gtk_text_buffer_get_iter_at_line_offset(b, &i, 2, strlen("The third."));
			gtk_text_buffer_get_end_iter(b, &j);
			gtk_text_buffer_delete(b, &i, &j);
			settle();
		}
		p[with] = picture();
		save(p[with], with, "composing");
	}
	d = differ(p[0], p[1], &o);
	printf("composing: %d points differ, %dx%d+%d+%d\nend: %d stale\n", d, d ? o.width : 0, d ? o.height : 0, d ? o.x : 0, d ? o.y : 0, d != 0);
}

/* The cursor goes from the third line of one paragraph to the third of another, and is switched off and on: a number beside the first line
 * may look another way where the cursor is */
static void numbers(void)
{
	GString *t = g_string_new(NULL);
	int bad = 0;
	for (int i = 0; i < 4; i++) g_string_append(t, "a paragraph of several lines, each of them as long as the window is wide or nearly, so that the cursor can be in the third one, "
		"or in the fourth, while the number stands beside the first; and a few more words\n");
	gtk_text_buffer_set_text(b, t->str, -1);
	g_string_free(t, TRUE);
	settle();
	for (int k = 0; k < 24; k++) {
		GtkTextIter i;
		const char *what = "the cursor to another paragraph";
		gtk_text_buffer_get_iter_at_line_offset(b, &i, k % 3, k % 5 < 3 ? 130 : 5);
		if (k % 6 < 4) gtk_text_buffer_place_cursor(b, &i);
		else { gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(tv), k % 6 == 5); what = k % 6 == 5 ? "the cursor on" : "the cursor off"; }
		settle();
		bad += stale(k, what, FALSE, FALSE);
	}
	printf("end: %d stale\n", bad);
}

/* The Text Editor's view (from the library, if there is one: nothing else needs it) */
static GtkWidget *source_view(void)
{
	void *l = dlopen("libgtksourceview-4.so.0", RTLD_NOW);
	if (!l) { puts("no GtkSourceView"); exit(3); }
	GtkWidget *(*new_view)(void) = (GtkWidget *(*)(void))dlsym(l, "gtk_source_view_new");
	gpointer (*languages)(void) = (gpointer (*)(void))dlsym(l, "gtk_source_language_manager_get_default");
	gpointer (*language)(gpointer, const char *) = (gpointer (*)(gpointer, const char *))dlsym(l, "gtk_source_language_manager_get_language");
	GtkWidget *v = new_view();
	g_object_set(v, "show-line-numbers", TRUE, NULL);
	g_object_set(gtk_text_view_get_buffer(GTK_TEXT_VIEW(v)), "language", !strcmp(getenv("SOURCE"), "plain") ? NULL : language(languages(), getenv("SOURCE")), "highlight-matching-brackets", FALSE, NULL);
	g_object_set_data(G_OBJECT(v), "gtk-text-view-draws-by-line", GINT_TO_POINTER(1));
	return v;
}

int main(int c, char **v)
{
	gtk_init(&c, &v);
	gboolean blink = c > 4 && !strcmp(v[4], "blink");
	if (c < 2) return 2;
	g_object_set(gtk_settings_get_default(), "gtk-cursor-blink", blink, "gtk-cursor-blink-time", 170, "gtk-cursor-blink-timeout", 100000, "gtk-enable-animations", FALSE, NULL);
	win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
	tv = getenv("SOURCE") ? source_view() : gtk_text_view_new();
	b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv));
	gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(tv), GTK_WRAP_WORD_CHAR);
	gtk_window_set_default_size(GTK_WINDOW(win), width, 320);
	gtk_scrolled_window_set_overlay_scrolling(GTK_SCROLLED_WINDOW(sw), FALSE);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_ALWAYS, GTK_POLICY_ALWAYS);
	gtk_container_add(GTK_CONTAINER(win), sw);
	gtk_container_add(GTK_CONTAINER(sw), tv);
	g_signal_connect_after(tv, "draw", G_CALLBACK(on_draw), NULL);
	tags = g_ptr_array_new();
	tag("weight", PANGO_WEIGHT_BOLD, NULL);
	tag("foreground", "red", NULL);
	tag("size-points", 17., NULL);
	tag("background", "yellow", NULL);
	tag("paragraph-background", "#ddeeff", NULL);
	tag("justification", GTK_JUSTIFY_CENTER, NULL);
	tag("justification", GTK_JUSTIFY_RIGHT, NULL);
	tag("justification", GTK_JUSTIFY_FILL, NULL);
	tag("underline", PANGO_UNDERLINE_SINGLE, NULL);
	tag("underline", PANGO_UNDERLINE_ERROR, NULL);
	tag("strikethrough", TRUE, NULL);
	tag("rise", 6 * PANGO_SCALE, NULL);
	tag("invisible", TRUE, NULL);
	tag("left-margin", 40, "right-margin", 20, NULL);
	tag("indent", 25, NULL);
	tag("pixels-above-lines", 9, "pixels-below-lines", 5, "pixels-inside-wrap", 4, NULL);
	tag("letter-spacing", 3 * PANGO_SCALE, NULL);
	tag("background", "#88ddaa", "background-full-height", TRUE, NULL);
	gtk_widget_show_all(win);
	gtk_widget_grab_focus(tv);
	settle();
	/* There's no window manager to give it the keyboard, and without it there's neither a cursor nor an input method */
	XSetInputFocus(GDK_DISPLAY_XDISPLAY(gdk_display_get_default()), GDK_WINDOW_XID(gtk_widget_get_window(win)), RevertToParent, CurrentTime);
	settle();
	settle();
	if (!gtk_widget_has_focus(tv)) { puts("no cursor"); return 3; }
	if (!strcmp(v[1], "chance") && c > 3) by_chance(atoi(v[2]), atoi(v[3]), blink);
	else if (!strcmp(v[1], "letters") && c > 3) letters(atoi(v[2]), !strcmp(v[3], "end"));
	else if (!strcmp(v[1], "composing")) other_paragraph();
	else if (!strcmp(v[1], "numbers")) numbers();
	else return 2;
	return 0;
}
