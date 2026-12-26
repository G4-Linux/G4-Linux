/* SPDX-License-Identifier: GPL-2.0-or-later */
/* For notes-typing.sh: loaded into Notes (LD_PRELOAD and GTK_MODULES), does what TY_STEPS says to its text, and after each step, once all
 * is drawn, writes a line with a sum over the text's pixels, one over its words, how many times Notes asked where a letter stands (GTK lays the
 * letter's paragraph out for that), and whether the same is there when all of it is drawn again. TY_PICS: a folder for the pictures of "shot". */
#define _GNU_SOURCE
#include <sys/auxv.h>
#include <dlfcn.h>
#include <gtk/gtk.h>
#include <gdk/gdkkeysyms.h>
#include <stdlib.h>
#include <string.h>

static GtkWidget *tv, *win;
static GtkTextBuffer *b;
static char **steps;
static int ink, wide, high, at, asked, asked_then, draws, seen, calm_ms, wrong;
static gboolean clock_asked;
static gint64 since, notes_time = 1000000000;
static gboolean again, keep;
static guint sum_then, bare, bare_then;
static guint32 rnd;
static char *text_left, name[200];

void gtk_text_view_get_iter_location(GtkTextView *v, const GtkTextIter *it, GdkRectangle *r)
{
	static void (*real)(GtkTextView *, const GtkTextIter *, GdkRectangle *);
	if (!real)
		*(void **)&real = dlsym(RTLD_NEXT, "gtk_text_view_get_iter_location");
	asked++;
	real(v, it, r);
}

/* Notes' own clock goes on a tenth of a second with each step: one undo takes back what was typed within a moment, and how fast this
 * computer is mustn't matter. */
gint64 g_get_monotonic_time(void)
{
	static gint64 (*real)(void);
	static const void *notes;
	Dl_info i;
	if (!real) {
		*(void **)&real = dlsym(RTLD_NEXT, "g_get_monotonic_time");
		if (dladdr((void *)getauxval(AT_ENTRY), &i))    /* (its "main" can't be asked for by name) */
			notes = i.dli_fbase;
	}
	if (notes && dladdr(__builtin_return_address(0), &i) && i.dli_fbase == notes) {
		clock_asked = TRUE;
		return notes_time;
	}
	return real();
}

static void find(GtkWidget *w, gpointer u)
{
	(void)u;
	if (tv || !gtk_widget_get_mapped(w))
		return;
	if (GTK_IS_TEXT_VIEW(w))
		tv = w;
	else if (GTK_IS_CONTAINER(w))
		gtk_container_forall(GTK_CONTAINER(w), find, NULL);
}

static gboolean on_draw(GtkWidget *w, cairo_t *cr, gpointer u) { (void)w; (void)cr; (void)u; draws++; return FALSE; }
static guint add(guint h, const void *p, gsize n) { const guchar *c = p; while (n--) h = (h ^ *c++) * 16777619u; return h; }

static guint sum(const char *save)
{
	GtkAllocation a;
	int x, y;
	gtk_widget_get_allocation(tv, &a);
	gtk_widget_translate_coordinates(tv, win, 0, 0, &x, &y);
	GdkPixbuf *p = gdk_pixbuf_get_from_window(gtk_widget_get_window(win), x, y, a.width, a.height);
	guint h = 2166136261u;
	int n = gdk_pixbuf_get_n_channels(p), cx[2], cy[2], ch[2];
	/* "bare": the same without the text cursor. After a jump GTK sometimes leaves a row of it undrawn until the next full redraw. */
	GdkRectangle c[2];
	gtk_text_view_get_cursor_locations(GTK_TEXT_VIEW(tv), NULL, &c[0], &c[1]);
	for (int k = 0; k < 2; k++) {
		gtk_text_view_buffer_to_window_coords(GTK_TEXT_VIEW(tv), GTK_TEXT_WINDOW_WIDGET, c[k].x, c[k].y, &cx[k], &cy[k]);
		ch[k] = c[k].height;
	}
	bare = h;
	ink = 0;                               /* (points that aren't like the paper: is there anything to be seen?) */
	for (int i = 0; i < a.height; i++) {
		const guchar *row = gdk_pixbuf_get_pixels(p) + i * gdk_pixbuf_get_rowstride(p), *paper = gdk_pixbuf_get_pixels(p);
		h = add(h, row, a.width * n);
		for (int j = 0; j < a.width; j++) {
			ink += ABS(row[j * n + 1] - paper[1]) > 90;
			gboolean cursor = FALSE;
			for (int k = 0; k < 2; k++)
				cursor |= ABS(j - cx[k]) <= 1 && i >= cy[k] && i < cy[k] + ch[k];
			if (!cursor)
				bare = add(bare, row + j * n, n);
		}
	}
	const char *dir = g_getenv("TY_PICS");
	if (save && dir && !(keep && (!strcmp(save, "piece") || !strcmp(save, "whole")))) {
		char *f = g_strdup_printf("%s/%s.png", dir, save);
		gdk_pixbuf_save(p, f, "png", NULL, NULL);
		g_free(f);
	}
	g_object_unref(p);
	return h;
}

/* (a new note is empty at first; and somebody can scroll to where nothing is) */
static gboolean blank_is_right(const char *words) { return strlen(words) < 40 || !g_str_has_prefix(name, "shot "); }

/* Has each line of a list in sight something drawn before its first row, and no other line? The lines where that's wrong. */
static int marks(void)
{
	GtkAllocation a;
	GtkTextIter i;
	GdkRectangle v, r;
	int x, y, bad = 0;
	gtk_widget_get_allocation(tv, &a);
	gtk_widget_translate_coordinates(tv, win, 0, 0, &x, &y);
	GdkPixbuf *p = gdk_pixbuf_get_from_window(gtk_widget_get_window(win), x, y, a.width, a.height);
	const guchar *all = gdk_pixbuf_get_pixels(p);
	int n = gdk_pixbuf_get_n_channels(p), bpl = gdk_pixbuf_get_rowstride(p);
	gtk_text_view_get_visible_rect(GTK_TEXT_VIEW(tv), &v);
	gtk_text_view_get_line_at_y(GTK_TEXT_VIEW(tv), &i, v.y, NULL);
	do {
		gtk_text_view_get_iter_location(GTK_TEXT_VIEW(tv), &i, &r);
		if (r.y > v.y + v.height)
			break;
		gboolean list = FALSE;
		GSList *tags = gtk_text_iter_get_tags(&i);
		for (GSList *t = tags; t; t = t->next) {
			char *tag;
			g_object_get(t->data, "name", &tag, NULL);
			list |= tag && (!strcmp(tag, "p-bullet") || !strcmp(tag, "p-dash") || !strcmp(tag, "p-number") || !strcmp(tag, "p-check"));
			g_free(tag);
		}
		g_slist_free(tags);
		GtkTextAttributes *at = gtk_text_view_get_default_attributes(GTK_TEXT_VIEW(tv));
		gtk_text_iter_get_attributes(&i, at);
		int left = at->left_margin, wx, wy, drawn = 0;
		gtk_text_attributes_unref(at);
		gtk_text_view_buffer_to_window_coords(GTK_TEXT_VIEW(tv), GTK_TEXT_WINDOW_WIDGET, left, r.y, &wx, &wy);
		if (wy < 0 || wy + r.height > a.height || gtk_text_iter_is_end(&i))
			continue;              /* (only what's wholly in sight; an empty last line has no tag that says what it is) */
		for (int k = wy; k < wy + r.height; k++)
			for (int j = MAX(wx - 22, 0); j < wx - 3; j++)
				drawn += ABS(all[k * bpl + j * n + 1] - all[1]) > 40;
		if (list != (drawn > 3)) {
			bad++;
			g_print("line %d: %s\n", gtk_text_iter_get_line(&i), list ? "NO MARK" : "A MARK where none belongs");
		}
	} while (gtk_text_iter_forward_line(&i));
	g_object_unref(p);
	return bad;
}

static void key(guint val, GdkModifierType mods)
{
	GdkEvent *e = gdk_event_new(GDK_KEY_PRESS);
	e->key.window = g_object_ref(gtk_widget_get_window(tv));
	e->key.keyval = val;
	e->key.state = mods;
	gtk_widget_event(tv, e);
	gdk_event_free(e);
}

static void press(int x, int y)        /* a click there, in the text's window */
{
	GdkWindow *tw = gtk_text_view_get_window(GTK_TEXT_VIEW(tv), GTK_TEXT_WINDOW_TEXT);
	for (int up = 0; up < 2; up++) {
		GdkEvent *e = gdk_event_new(up ? GDK_BUTTON_RELEASE : GDK_BUTTON_PRESS);
		e->button.window = g_object_ref(tw);
		e->button.button = 1;
		e->button.x = x;
		e->button.y = y;
		e->button.time = (guint32)(g_get_monotonic_time() / 1000);
		gdk_event_set_device(e, gdk_seat_get_pointer(gdk_display_get_default_seat(gdk_display_get_default())));
		gtk_widget_event(tv, e);
		gdk_event_free(e);
	}
}

static void iter(GtkTextIter *i, int line, int col)
{
	gtk_text_buffer_get_iter_at_line(b, i, CLAMP(line, 0, gtk_text_buffer_get_line_count(b) - 1));
	for (int k = 0; k < col && !gtk_text_iter_ends_line(i); k++)
		gtk_text_iter_forward_char(i);
}

static void act(const char *a) { g_action_group_activate_action(G_ACTION_GROUP(g_application_get_default()), a, NULL); }
static void insert(const char *t) { g_signal_emit_by_name(tv, "insert-at-cursor", t); }
static int any(int n) { rnd = rnd * 1103515245u + 12345u; return (int)((rnd >> 8) % (guint)n); }

/* something that somebody could do, by chance (the same for the same seed) */
static void by_chance(void)
{
	static const char *const styles[] = {"title", "heading", "subheading", "body", "monostyled", "bulleted-list", "dashed-list", "numbered-list",
					     "checklist", "mark-checked", "indent", "indent", "outdent", "bold", "strikethrough"};
	static const char *const words[] = {"a", "e", " ", "word ", "Wide ", "\xd7\xa9\xd7\x9c\xd7\x95\xd7\x9d ", "\xc3\xa9", ". ", "fi", "g"};
	GtkAdjustment *v = gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(tv));
	int lines = gtk_text_buffer_get_line_count(b), n = any(100);
	GtkTextIter i, j;
	if (n < 40) { const char *t = words[any(G_N_ELEMENTS(words))]; g_snprintf(name, sizeof name, "type '%s'", t); insert(t); }
	else if (n < 47) { strcpy(name, "Return"); key(GDK_KEY_Return, 0); }
	else if (n < 53) { strcpy(name, "Backspace"); g_signal_emit_by_name(tv, "backspace"); }
	else if (n < 65) { int l = any(lines), c = any(120); g_snprintf(name, sizeof name, "go to %d, %d", l, c); iter(&i, l, c); gtk_text_buffer_place_cursor(b, &i); gtk_text_view_scroll_mark_onscreen(GTK_TEXT_VIEW(tv), gtk_text_buffer_get_insert(b)); }
	else if (n < 75) { int by = any(260) - 130; g_snprintf(name, sizeof name, "scroll by %d", by); gtk_adjustment_set_value(v, gtk_adjustment_get_value(v) + by); }
	else if (n < 80) { int l = any(lines); iter(&i, l, any(60)); iter(&j, l + any(3), any(60)); g_snprintf(name, sizeof name, "select from line %d", l); gtk_text_buffer_select_range(b, &i, &j); }
	else if (n < 90) { const char *a = styles[any(G_N_ELEMENTS(styles))]; g_snprintf(name, sizeof name, "%s", a); act(a); }
	else if (n < 95) { int x = 12 + any(90), y = any(gtk_widget_get_allocated_height(tv)); g_snprintf(name, sizeof name, "click at %d, %d", x, y); press(x, y); }
	else if (n < 98) { strcpy(name, "undo"); act("undo"); }
	else { strcpy(name, "redo"); act("redo"); }
}

static gboolean step(gpointer u)
{
	(void)u;
	if (draws != seen || !since) {
		seen = draws;
		since = g_get_monotonic_time();
		return TRUE;
	}
	if (g_get_monotonic_time() - since < calm_ms * 1000)
		return TRUE;
	since = 0;
	if (*name && again && (wide != gtk_widget_get_allocated_width(tv) || high != gtk_widget_get_allocated_height(tv)))
		again = FALSE;                 /* (the text has got another size meanwhile: from the start) */
	if (*name && !again) {                 /* (what was drawn piece by piece; now all of it at once) */
		sum_then = sum(g_str_has_prefix(name, "shot ") ? name + 5 : "piece");
		bare_then = bare;
		asked_then = asked;
		wide = gtk_widget_get_allocated_width(tv);
		high = gtk_widget_get_allocated_height(tv);
		again = TRUE;
		gtk_widget_queue_draw(tv);
		draws++;
		return TRUE;
	}
	if (*name) {
		GtkTextIter i, j;
		gtk_text_buffer_get_bounds(b, &i, &j);
		char *t = gtk_text_buffer_get_slice(b, &i, &j, TRUE);
		sum("whole");
		g_print("%s: words %08x picture %08x%s", name, add(2166136261u, t, strlen(t)), sum_then, bare == bare_then ? "" : " ANOTHER when all is drawn again");
		g_print(g_getenv("TY_ASKED") ? ", asked %d\n" : "\n", asked_then);
		if (marks())
			wrong++;
		if (bare != bare_then && !wrong++) {      /* (the first such pair stays) */
			keep = TRUE;
		}
		if (ink < 300 && !blank_is_right(t)) {
			g_print("NOTHING TO SEE: %d points\n", ink);
			_exit(7);
		}
		g_free(t);
		*name = 0;
		again = FALSE;
	}
	asked = 0;
	notes_time += 100000;
	const char *s;
	if (text_left && *text_left) {
		char one[8] = {0};
		memcpy(one, text_left, g_utf8_next_char(text_left) - text_left);
		memmove(text_left, text_left + strlen(one), strlen(text_left + strlen(one)) + 1);
		g_snprintf(name, sizeof name, "letter '%s'", one);
		insert(one);
		return TRUE;
	}
	if (!(s = steps[at])) {
		if (!clock_asked) {
			g_print("NOTES HAD THE REAL CLOCK\n");
			_exit(8);
		}
		g_print("end\n");
		_exit(wrong ? 4 : 0);
	}
	int x = 0, y = 0, x2 = 0, y2 = 0;
	GtkTextIter i, j;
	if (g_str_has_prefix(s, "chance ")) {  /* chance SEED TIMES */
		static int left = -1;
		sscanf(s, "chance %d %d", &x, &y);
		if (left < 0) { left = y; rnd = (guint32)x; }
		if (left-- == 0) { left = -1; at++; return TRUE; }
		by_chance();
		return TRUE;
	}
	at++;
	g_strlcpy(name, s, sizeof name);
	if (g_str_has_prefix(s, "type ")) { g_free(text_left); text_left = g_strdup(s + 5); *name = 0; }
	else if (sscanf(s, "at %d %d", &x, &y) == 2) { iter(&i, x, y); gtk_text_buffer_place_cursor(b, &i); gtk_text_view_scroll_mark_onscreen(GTK_TEXT_VIEW(tv), gtk_text_buffer_get_insert(b)); }
	else if (sscanf(s, "scroll %d", &x) == 1) gtk_adjustment_set_value(gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(tv)), x);
	else if (sscanf(s, "select %d %d %d %d", &x, &y, &x2, &y2) == 4) { iter(&i, x, y); iter(&j, x2, y2); gtk_text_buffer_select_range(b, &i, &j); }
	else if (sscanf(s, "size %d %d", &x, &y) == 2) gtk_window_resize(GTK_WINDOW(win), x, y);
	else if (sscanf(s, "tick %d", &x) == 1) {       /* on the circle before that line */
		GdkRectangle r;
		iter(&i, x, 0);
		gtk_text_view_get_iter_location(GTK_TEXT_VIEW(tv), &i, &r);
		gtk_text_view_buffer_to_window_coords(GTK_TEXT_VIEW(tv), GTK_TEXT_WINDOW_TEXT, r.x - 12, r.y + 9, &x, &y);
		press(x, y);
	}
	else if (!strcmp(s, "return")) key(GDK_KEY_Return, 0);
	else if (!strcmp(s, "back")) g_signal_emit_by_name(tv, "backspace");
	else if (!strcmp(s, "nothing") || g_str_has_prefix(s, "shot ")) ;
	else if (g_action_group_has_action(G_ACTION_GROUP(g_application_get_default()), s)) act(s);
	else { g_print("no such step: %s\n", s); _exit(5); }
	return TRUE;
}

static gboolean begin(gpointer u)
{
	static int tries;
	(void)u;
	GList *l = gtk_window_list_toplevels();
	for (GList *i = l; i && !tv; i = i->next)
		find(i->data, NULL);
	g_list_free(l);
	if (!tv) {
		if (++tries < 600)
			return TRUE;
		g_print("there's no text\n");
		_exit(6);
	}
	win = gtk_widget_get_toplevel(tv);
	b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv));
	gdk_window_focus(gtk_widget_get_window(win), GDK_CURRENT_TIME);
	gtk_widget_grab_focus(tv);
	g_signal_connect(tv, "draw", G_CALLBACK(on_draw), NULL);
	g_timeout_add_full(G_PRIORITY_LOW, 20, step, NULL, NULL);       /* (after everything that waits to be drawn) */
	return FALSE;
}

G_MODULE_EXPORT void gtk_module_init(gint *c, gchar ***v)
{
	(void)c; (void)v;
	const char *t = g_getenv("TY_STEPS"), *d = g_getenv("TY_DPI");
	if (!t)
		return;
	steps = g_strsplit(t, ";", -1);
	calm_ms = g_getenv("TY_CALM") ? atoi(g_getenv("TY_CALM")) : 400;
	g_object_set(gtk_settings_get_default(), "gtk-cursor-blink", FALSE, "gtk-enable-animations", FALSE, "gtk-overlay-scrolling", FALSE, NULL);
	if (d)
		g_object_set(gtk_settings_get_default(), "gtk-xft-dpi", atoi(d) * 1024, NULL);
	g_timeout_add(500, begin, NULL);
}
