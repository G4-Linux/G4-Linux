/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Scan's window: the scanners down the side, what's on the glass in the middle with a frame
 * to drag round the part wanted, and how to scan it on the right. Overview makes a quick look
 * at the whole glass; Scan makes the page. A feeder's pages come one after another into one
 * PDF. */
#include "scan.h"
#include "g4save.h"
#define G4MENU_OWN_KEYS         /* (on_key reads them: Command or Control) */
#include "g4menu.h"
#include "g4glass.h"
#include "g4frame.h"

#include <glib/gstdio.h>
#include <malloc.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define TOP_ROW 40

typedef struct {
	const char *name;
	int w, h;               /* 1/300 inch; 0: the part marked */
} Paper;
static const Paper papers[] = {
	{N_("Selected Area"), 0, 0}, {"A4", 2480, 3508}, {"A5", 1748, 2480}, {N_("Letter"), 2550, 3300}, {N_("Photo, 10 × 15 cm"), 1181, 1772},
};
static const char *const input_names[IN_COUNT] = {N_("Glass"), N_("Document Feeder"), N_("Document Feeder, Both Sides")};
static const char *const ink_names[INK_COUNT] = {N_("Colour"), N_("Greyscale"), N_("Black and White")};

static struct {
	GtkApplication *app;
	GtkWindow *win;
	GtkWidget *list, *none, *view, *stack, *msg_title, *msg_text, *msg_again, *side, *title, *status, *spin, *save;
	GtkWidget *input, *ink, *res, *paper, *format, *name, *folder, *overview, *scan, *more;
	GPtrArray *found;               /* find.c's: only read */
	GPtrArray *typed;               /* Scanner*: added by address */
	Scanner *now;                   /* the one chosen: a copy */
	Caps caps;
	gboolean ready, busy, preview, filling, no_avahi;
	GCancellable *stop;             /* the request under way */
	cairo_surface_t *look;          /* the overview */
	int look_w, look_h;             /* what of the glass it shows */
	double sx, sy, sw, sh;          /* the part marked, on the glass */
	double px, py, ox, oy, ow, oh;  /* a drag's start */
	int grip;                       /* which edges it moves: 1 left, 2 right, 4 top, 8 bottom, 15 all, 16 a new one */
	GPtrArray *pages;               /* Page*: this scan's */
	GPtrArray *doc;                 /* Page*: kept for a PDF of several */
	char *last;                     /* the file last saved */
	char *dir;                      /* where they go */
	Ask ask;
} w;

static void update(void);
static void choose(const Scanner *s);
static void add_class(GtkWidget *wd, const char *c) { gtk_style_context_add_class(gtk_widget_get_style_context(wd), c); }

/* ---- Settings: ~/.config/g4linux/scan.ini ---- */

static GKeyFile *ini;
static char *ini_path(void) { return g_build_filename(g_get_user_config_dir(), "g4linux", "scan.ini", NULL); }

static void settings_read(void)
{
	g_autofree char *p = ini_path();
	ini = g_key_file_new();
	g_key_file_load_from_file(ini, p, G_KEY_FILE_NONE, NULL);
	w.typed = g_ptr_array_new_with_free_func((GDestroyNotify)scanner_free);
	g_auto(GStrv) a = g_key_file_get_string_list(ini, "Scan", "addresses", NULL, NULL);
	for (char **s = a; s && *s; s++) {
		char *base = base_from_text(*s);
		if (!base)
			continue;
		Scanner *n = g_new0(Scanner, 1);
		g_autoptr(GUri) u = g_uri_parse(base, G_URI_FLAGS_NONE, NULL);
		*n = (Scanner){g_strdup(base), g_strdup(g_uri_get_host(u)), base};
		g_ptr_array_add(w.typed, n);
	}
}

static void settings_write(void)
{
	g_autofree char *p = ini_path(), *dir = g_path_get_dirname(p);
	g_autoptr(GPtrArray) a = g_ptr_array_new();
	for (guint i = 0; i < w.typed->len; i++)
		g_ptr_array_add(a, ((Scanner *)w.typed->pdata[i])->base);
	g_key_file_set_string_list(ini, "Scan", "addresses", (const char *const *)a->pdata, a->len);
	if (w.now)
		g_key_file_set_string(ini, "Scan", "scanner", w.now->id);
	g_mkdir_with_parents(dir, 0700);
	g_key_file_save_to_file(ini, p, NULL);
}

/* ---- Small things ---- */

/* A message's buttons at the right and at their own size (GTK's would fill its width) */
static void button_right(GtkWidget *m)
{
	GtkWidget *b = gtk_dialog_get_widget_for_response(GTK_DIALOG(m), GTK_RESPONSE_OK), *box = b ? gtk_widget_get_parent(b) : NULL;
	if (!GTK_IS_BUTTON_BOX(box))
		return;
	gtk_button_box_set_layout(GTK_BUTTON_BOX(box), GTK_BUTTONBOX_END);
	gtk_widget_set_size_request(b, 76, -1);
}

static void sheet(const char *what, const char *why)
{
	GtkWidget *m = gtk_message_dialog_new(w.win, GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
					      GTK_MESSAGE_WARNING, GTK_BUTTONS_OK, "%s", what);
	if (why)
		gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(m), "%s", why);
	add_class(m, "g4-sheet");
	gtk_window_set_title(GTK_WINDOW(m), _("Scan"));
	button_right(m);
	g_signal_connect(m, "response", G_CALLBACK(gtk_widget_destroy), NULL);
	gtk_widget_show(m);
}

static void message(const char *title, const char *text, gboolean again)
{
	gtk_label_set_text(GTK_LABEL(w.msg_title), title);
	gtk_label_set_text(GTK_LABEL(w.msg_text), text);
	gtk_widget_set_visible(w.msg_again, again);
	gtk_stack_set_visible_child_name(GTK_STACK(w.stack), "message");
}

static void say(const char *t) { gtk_label_set_text(GTK_LABEL(w.status), t ? t : ""); }

static int chosen(GtkWidget *combo, int otherwise)
{
	const char *id = gtk_combo_box_get_active_id(GTK_COMBO_BOX(combo));
	return id ? atoi(id) : otherwise;
}

static void option(GtkWidget *combo, int id, const char *text)
{
	char t[16];
	g_snprintf(t, sizeof t, "%d", id);
	gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(combo), t, text);
}

static void set_option(GtkWidget *combo, int id)
{
	char t[16];
	g_snprintf(t, sizeof t, "%d", id);
	if (!gtk_combo_box_set_active_id(GTK_COMBO_BOX(combo), t))
		gtk_combo_box_set_active(GTK_COMBO_BOX(combo), 0);
}

static const Input *input_now(void) { return &w.caps.in[CLAMP(chosen(w.input, 0), 0, IN_COUNT - 1)]; }

/* ---- The glass ---- */

/* Where the glass is in the view, and how many pixels one 1/300 inch is. */
static double glass(double *x, double *y)
{
	int W = gtk_widget_get_allocated_width(w.view), H = gtk_widget_get_allocated_height(w.view);
	double s = MIN((W - 36.0) / MAX(1, w.look_w), (H - 36.0) / MAX(1, w.look_h));
	*x = floor((W - w.look_w * s) / 2);
	*y = floor((H - w.look_h * s) / 2);
	return s;
}

static gboolean framed(void) { return w.ready && chosen(w.input, 0) == IN_GLASS; }

static void mark(double x, double y, double wd, double ht)
{
	const Input *in = input_now();
	w.sw = CLAMP(wd, MAX(60, in->min_w), w.look_w);
	w.sh = CLAMP(ht, MAX(60, in->min_h), w.look_h);
	w.sx = CLAMP(x, 0, w.look_w - w.sw);
	w.sy = CLAMP(y, 0, w.look_h - w.sh);
	gtk_widget_queue_draw(w.view);
}

static gboolean draw_glass(GtkWidget *da, cairo_t *cr, gpointer u)
{
	(void)u;
	if (!w.ready)
		return FALSE;
	double x, y, s = glass(&x, &y), gw = w.look_w * s, gh = w.look_h * s;
	cairo_set_source_rgba(cr, 0, 0, 0, .18);
	cairo_rectangle(cr, x - 1, y - 1, gw + 2, gh + 3);
	cairo_fill(cr);
	cairo_set_source_rgb(cr, 1, 1, 1);
	cairo_rectangle(cr, x, y, gw, gh);
	cairo_fill(cr);
	if (w.look) {
		cairo_save(cr);
		cairo_translate(cr, x, y);
		cairo_scale(cr, gw / cairo_image_surface_get_width(w.look), gh / cairo_image_surface_get_height(w.look));
		cairo_set_source_surface(cr, w.look, 0, 0);
		cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BILINEAR);
		cairo_paint(cr);
		cairo_restore(cr);
	} else {
		g_autoptr(PangoLayout) pl = gtk_widget_create_pango_layout(da,
			framed() ? _("Overview shows what’s on the glass.") : _("Put the pages in the feeder."));
		int tw, th;
		pango_layout_set_width(pl, (int)(gw * .8) * PANGO_SCALE);
		pango_layout_set_alignment(pl, PANGO_ALIGN_CENTER);
		pango_layout_get_pixel_size(pl, &tw, &th);
		cairo_set_source_rgb(cr, .5, .5, .52);
		cairo_move_to(cr, x + gw * .1, y + (gh - th) / 2);
		pango_cairo_show_layout(cr, pl);
	}
	if (framed() && !w.preview) {
		double fx = floor(x + w.sx * s) + .5, fy = floor(y + w.sy * s) + .5, fw = floor(w.sw * s), fh = floor(w.sh * s);
		cairo_set_source_rgba(cr, 0, 0, 0, .28);
		cairo_rectangle(cr, x, y, gw, gh);
		cairo_rectangle(cr, fx, fy, fw, fh);
		cairo_set_fill_rule(cr, CAIRO_FILL_RULE_EVEN_ODD);
		cairo_fill(cr);
		cairo_set_line_width(cr, 1);
		cairo_set_source_rgb(cr, .04, .52, 1);
		cairo_rectangle(cr, fx, fy, fw, fh);
		cairo_stroke(cr);
		for (int i = 0; i < 9; i++) {
			if (i == 4)
				continue;
			double kx = fx + fw * (i % 3) / 2, ky = fy + fh * (i / 3) / 2;
			cairo_rectangle(cr, kx - 3, ky - 3, 6, 6);
			cairo_set_source_rgb(cr, 1, 1, 1);
			cairo_fill_preserve(cr);
			cairo_set_source_rgb(cr, .04, .52, 1);
			cairo_stroke(cr);
		}
	}
	return FALSE;
}

/* What a press at (px, py) takes hold of. */
static int grip_at(double px, double py)
{
	double x, y, s = glass(&x, &y), l = x + w.sx * s, t = y + w.sy * s, r = l + w.sw * s, b = t + w.sh * s, near = 8;
	if (px < l - near || px > r + near || py < t - near || py > b + near)
		return 16;
	int g = (fabs(px - l) <= near ? 1 : fabs(px - r) <= near ? 2 : 0) | (fabs(py - t) <= near ? 4 : fabs(py - b) <= near ? 8 : 0);
	return g ? g : 15;
}

static gboolean on_press(GtkWidget *da, GdkEventButton *e, gpointer u)
{
	(void)u;
	if (!framed() || w.busy || e->button != 1 || e->type != GDK_BUTTON_PRESS)
		return FALSE;
	double x, y, s = glass(&x, &y);
	gtk_widget_grab_focus(da);
	w.grip = grip_at(e->x, e->y);
	w.px = (e->x - x) / s;
	w.py = (e->y - y) / s;
	w.ox = w.sx; w.oy = w.sy; w.ow = w.sw; w.oh = w.sh;
	return TRUE;
}

static void cursor(GtkWidget *da, int g)
{
	static const char *const names[17] = {[1] = "ew-resize", [2] = "ew-resize", [4] = "ns-resize", [8] = "ns-resize",
		[5] = "nwse-resize", [10] = "nwse-resize", [6] = "nesw-resize", [9] = "nesw-resize", [15] = "move", [16] = "crosshair"};
	static int was = -1;
	if (g == was)
		return;
	was = g;
	g_autoptr(GdkCursor) c = g && names[g] ? gdk_cursor_new_from_name(gtk_widget_get_display(da), names[g]) : NULL;
	gdk_window_set_cursor(gtk_widget_get_window(da), c);
}

static gboolean on_motion(GtkWidget *da, GdkEventMotion *e, gpointer u)
{
	(void)u;
	if (!framed())
		return FALSE;
	if (!w.grip) {
		cursor(da, w.busy ? 0 : grip_at(e->x, e->y));
		return FALSE;
	}
	double x, y, s = glass(&x, &y), cx = CLAMP((e->x - x) / s, 0, w.look_w), cy = CLAMP((e->y - y) / s, 0, w.look_h);
	if (w.grip == 15) {
		mark(w.ox + cx - w.px, w.oy + cy - w.py, w.ow, w.oh);
	} else if (w.grip == 16) {
		double ax = CLAMP(w.px, 0, w.look_w), ay = CLAMP(w.py, 0, w.look_h);
		if (hypot(cx - ax, cy - ay) * s > 4)
			mark(MIN(ax, cx), MIN(ay, cy), fabs(cx - ax), fabs(cy - ay));
	} else {
		double l = w.ox, t = w.oy, r = l + w.ow, b = t + w.oh;
		if (w.grip & 1) l = MIN(cx, r - 60);
		if (w.grip & 2) r = MAX(cx, l + 60);
		if (w.grip & 4) t = MIN(cy, b - 60);
		if (w.grip & 8) b = MAX(cy, t + 60);
		mark(l, t, r - l, b - t);
	}
	if (w.grip != 15)
		set_option(w.paper, 0);
	return TRUE;
}

static gboolean on_release(GtkWidget *da, GdkEventButton *e, gpointer u)
{
	(void)da; (void)e; (void)u;
	w.grip = 0;
	return FALSE;
}

/* ---- Choices ---- */

static void on_paper(GtkComboBox *c, gpointer u)
{
	(void)c; (void)u;
	const Paper *p = &papers[CLAMP(chosen(w.paper, 0), 0, (int)G_N_ELEMENTS(papers) - 1)];
	if (!w.filling && p->w && w.ready)
		mark(w.sx + p->w <= w.look_w ? w.sx : 0, w.sy + p->h <= w.look_h ? w.sy : 0, p->w, p->h);
}

static void fill_input(void)
{
	const Input *in = input_now();
	int ink = chosen(w.ink, INK_COLOUR), res = chosen(w.res, 300);
	w.filling = TRUE;
	gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(w.ink));
	for (int i = 0; i < INK_COUNT; i++)
		if (in->ink[i])
			option(w.ink, i, _(ink_names[i]));
	set_option(w.ink, ink);
	gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(w.res));
	for (guint i = 0; i < in->res->len; i++) {
		int r = g_array_index(in->res, int, i);
		g_autofree char *t = g_strdup_printf(r == 300 ? _("%d dpi (best for text)") : _("%d dpi"), r);
		option(w.res, r, t);
	}
	set_option(w.res, caps_res(in, res));
	w.look_w = in->max_w;
	w.look_h = in->max_h;
	if (!framed())
		g_clear_pointer(&w.look, cairo_surface_destroy);
	w.filling = FALSE;
	mark(0, 0, MIN(2480, in->max_w), MIN(3508, in->max_h));
	set_option(w.paper, in->max_w >= 2480 && in->max_h >= 3507 ? 1 : 0);
}

static void on_input(GtkComboBox *c, gpointer u)
{
	(void)c; (void)u;
	if (w.filling || !w.ready)
		return;
	fill_input();
	update();
}

static void on_any(GtkWidget *c, gpointer u)
{
	(void)c; (void)u;
	if (!w.filling)
		update();
}

/* ---- Saving ---- */

/* FOLDER/NAME.EXT, or NAME 2, NAME 3... if that's taken: nothing is written over. */
static char *free_name(const char *ext)
{
	g_autofree char *n = g_strstrip(g_strdup(gtk_entry_get_text(GTK_ENTRY(w.name))));
	g_strdelimit(n, "/", '-');
	const char *base = *n && *n != '.' ? n : _("Scan");
	for (int i = 1; i < 10000; i++) {
		g_autofree char *f = i == 1 ? g_strdup_printf("%s.%s", base, ext) : g_strdup_printf("%s %d.%s", base, i, ext);
		char *p = g_build_filename(w.dir, f, NULL);
		if (!g_file_test(p, G_FILE_TEST_EXISTS))
			return p;
		g_free(p);
	}
	return NULL;
}

static void saved(char *path, int pages)
{
	g_autofree char *b = g_path_get_basename(path);
	g_autofree char *t = pages > 1 ? g_strdup_printf(P_("Saved “%s”, %d page", "Saved “%s”, %d pages", (gulong)pages), b, pages)
						 : g_strdup_printf(_("Saved “%s”"), b);
	g_free(w.last);
	w.last = path;
	say(t);
	update();
}

/* Those that are saved leave the array. FALSE: some couldn't be, and are still in it. */
static gboolean save_pages(GPtrArray *pages)
{
	GError *e = NULL;
	char *path = NULL;
	gboolean ok = TRUE;
	int done = 0;
	if (chosen(w.format, 0) == 0) {
		path = free_name("pdf");
		ok = path && pdf_write(pages, path, &e);
		if (ok) {
			done = (int)pages->len;
			g_ptr_array_set_size(pages, 0);
		}
	} else {
		while (ok && pages->len) {
			gsize n;
			g_autoptr(GBytes) b = page_dated(pages->pdata[0], g_get_real_time() / G_USEC_PER_SEC);
			const char *d = g_bytes_get_data(b, &n);
			g_free(path);
			path = free_name("jpg");
			ok = path && g4_save_data(path, d, (gssize)n, &e);
			if (ok) {
				done++;
				g_ptr_array_remove_index(pages, 0);
			}
		}
	}
	if (!ok) {
		g_autofree char *some = done ? g_strdup_printf(P_("%d page was saved before that.", "%d pages were saved before that.", (gulong)done), done) : NULL;
		g_autofree char *t = some && e ? g_strdup_printf("%s %s", e->message, some) : g_strdup(some ? some : e ? e->message : NULL);
		sheet(_("The scan couldn’t be saved."), t);
		say(_("Not saved yet. Choose another folder, then Save."));
		g_clear_error(&e);
		g_free(path);
		return FALSE;
	}
	saved(path, done);
	return TRUE;
}

/* ---- Scanning ---- */

static void on_page(GBytes *jpeg, gpointer u)
{
	(void)u;
	Page *p = page_new(jpeg, w.ask.res);
	if (!p)
		return;                 /* (done says so, if it was the only one) */
	/* Some send the whole glass whatever they're asked: the part asked for is cut from it. */
	if (w.ask.in == IN_GLASS) {
		int ww = (int)((gint64)w.ask.w * w.ask.res / PER_INCH), wh = (int)((gint64)w.ask.h * w.ask.res / PER_INCH);
		int x = (int)((gint64)w.ask.x * w.ask.res / PER_INCH), y = (int)((gint64)w.ask.y * w.ask.res / PER_INCH);
		int full = (int)((gint64)w.caps.in[IN_GLASS].max_w * w.ask.res / PER_INCH);
		if (p->w > ww + 40 && abs(p->w - full) < 40 && x + ww <= p->w && y + wh <= p->h)
			page_cut(p, x, y, ww, wh);
	}
	if (!w.preview && (w.ask.in != IN_GLASS || w.doc))
		page_shelve(p);
	g_ptr_array_add(w.pages, p);
	if (w.ask.in != IN_GLASS) {
		g_autofree char *t = g_strdup_printf(_("Page %u is in…"), w.pages->len);
		say(t);
	}
}

static void over(void)
{
	w.busy = FALSE;
	g_clear_object(&w.stop);
	gtk_spinner_stop(GTK_SPINNER(w.spin));
	update();
}

/* The pages that came: into the PDF of several, or a file. FALSE: they couldn't be saved, and wait for
 * Save, so that nothing has to be scanned twice. */
static gboolean keep_pages(void)
{
	gboolean several = w.doc && chosen(w.format, 0) == 0;
	if (!several && save_pages(w.pages))
		return TRUE;
	w.doc = w.doc ? w.doc : g_ptr_array_new_with_free_func((GDestroyNotify)page_free);
	while (w.pages->len)
		g_ptr_array_add(w.doc, g_ptr_array_steal_index(w.pages, 0));
	if (several) {
		g_autofree char *t = g_strdup_printf(P_("%u page so far. Scan the next, or Save.",
							"%u pages so far. Scan the next, or Save.", w.doc->len), w.doc->len);
		say(t);
	}
	update();
	return several;
}

static void on_done(const char *error, gpointer u)
{
	(void)u;
	gboolean preview = w.preview, some = w.pages->len > 0, shown = FALSE;
	w.preview = FALSE;
	over();
	say(NULL);
	if (preview && some) {
		g_clear_pointer(&w.look, cairo_surface_destroy);
		w.look = page_surface(w.pages->pdata[0], 600, 800);
		shown = w.look != NULL;
		gtk_widget_queue_draw(w.view);
	} else if (some) {
		keep_pages();           /* (what came before something went wrong too) */
	}
	if (error)
		sheet(some || preview ? _("The scan stopped early.") : _("The scan didn’t work."), error);
	else if (preview ? !shown : !some)
		sheet(_("The scan didn’t work."), _("The scanner sent something that isn’t a picture Scan can read."));
	g_ptr_array_set_size(w.pages, 0);
	malloc_trim(0);
}

static void begin(gboolean preview)
{
	if (!w.ready || w.busy)
		return;
	const Input *in = input_now();
	Ask a = {(InputKind)chosen(w.input, 0), (Ink)chosen(w.ink, INK_COLOUR), chosen(w.res, 300), 0, 0, in->max_w, in->max_h};
	if (preview) {
		a.res = caps_res(in, 75);
		a.ink = in->ink[INK_COLOUR] ? INK_COLOUR : INK_GREY;
	} else if (a.in == IN_GLASS) {
		a.x = (int)w.sx; a.y = (int)w.sy; a.w = (int)w.sw; a.h = (int)w.sh;
	} else {
		const Paper *p = &papers[chosen(w.paper, 0)];
		if (p->w && p->w <= in->max_w) {
			a.w = p->w;
			a.h = MIN(p->h, in->max_h);
		}
	}
	w.ask = a;
	w.preview = preview;
	w.busy = TRUE;
	w.stop = g_cancellable_new();
	g_ptr_array_set_size(w.pages, 0);
	say(preview ? _("Looking at the glass…") : _("Scanning…"));
	gtk_spinner_start(GTK_SPINNER(w.spin));
	ScanCalls calls = {on_page, on_done, NULL};
	update();
	escl_scan(w.now->base, &w.caps, &a, w.stop, &calls);
}

static gboolean let_go(gpointer app)
{
	g_application_release(app);
	return G_SOURCE_REMOVE;
}

/* Pages a feeder had sent by then are kept. FALSE: they couldn't be saved. */
static gboolean stop_now(void)
{
	if (!w.busy || !w.stop)
		return TRUE;
	gboolean keep = w.ready && !w.preview && w.pages->len, ok = TRUE;
	g_cancellable_cancel(w.stop);
	g_application_hold(G_APPLICATION(w.app));       /* (the window may be closing: a moment more, to tell the scanner) */
	g_timeout_add(3000, let_go, w.app);
	w.preview = FALSE;
	over();
	if (keep)
		ok = keep_pages();
	else if (w.ready)
		say(_("Stopped."));
	g_ptr_array_set_size(w.pages, 0);
	return ok;
}

static void cmd_stop(void) { stop_now(); }

static void cmd_overview(void) { if (framed()) begin(TRUE); }

static void cmd_scan(void)
{
	if (w.busy)
		cmd_stop();
	else
		begin(FALSE);
}

static void cmd_save_doc(void)
{
	if (w.doc && w.doc->len && !w.busy && save_pages(w.doc) && !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w.more)))
		g_clear_pointer(&w.doc, g_ptr_array_unref);     /* (they had only been waiting to be saved) */
	update();
}

static void on_more(GtkToggleButton *b, gpointer u)
{
	(void)u;
	if (w.filling)
		return;
	if (gtk_toggle_button_get_active(b)) {
		w.doc = w.doc ? w.doc : g_ptr_array_new_with_free_func((GDestroyNotify)page_free);
	} else {
		if (w.doc && w.doc->len)
			cmd_save_doc();
		if (w.doc && !w.doc->len)
			g_clear_pointer(&w.doc, g_ptr_array_unref);
	}
	update();
}

/* ---- The scanners ---- */

static void on_caps(Caps *c, const char *error, gpointer u)
{
	(void)u;
	over();
	if (error) {
		message(w.now->name, error, TRUE);
		return;
	}
	caps_clear(&w.caps);
	w.caps = *c;
	w.filling = TRUE;
	gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(w.input));
	for (int i = 0; i < IN_COUNT; i++)
		if (w.caps.in[i].there)
			option(w.input, i, _(input_names[i]));
	gtk_combo_box_set_active(GTK_COMBO_BOX(w.input), 0);
	w.filling = FALSE;
	w.ready = TRUE;
	fill_input();
	gtk_stack_set_visible_child_name(GTK_STACK(w.stack), "glass");
	say(NULL);
	update();
}

static void ask_caps(void)
{
	if (w.stop)
		g_cancellable_cancel(w.stop);
	over();
	caps_clear(&w.caps);
	w.ready = FALSE;
	g_clear_pointer(&w.look, cairo_surface_destroy);
	message(w.now->name, _("Asking the scanner what it can do…"), FALSE);
	w.stop = g_cancellable_new();
	w.busy = TRUE;
	gtk_spinner_start(GTK_SPINNER(w.spin));
	update();
	escl_caps(w.now->base, w.stop, on_caps, NULL);
}

static void choose(const Scanner *s)
{
	if (w.now && !strcmp(w.now->id, s->id) && !strcmp(w.now->base, s->base))
		return;
	scanner_free(w.now);
	w.now = g_new(Scanner, 1);
	*w.now = (Scanner){g_strdup(s->id), g_strdup(s->name), g_strdup(s->base)};
	settings_write();
	ask_caps();
}

static void on_row(GtkListBox *l, GtkListBoxRow *r, gpointer u)
{
	(void)l; (void)u;
	if (r && !w.filling)
		choose(g_object_get_data(G_OBJECT(r), "scanner"));
}

static GtkWidget *row(const Scanner *s)
{
	GtkWidget *r = gtk_list_box_row_new(), *l = gtk_label_new(s->name);
	gtk_label_set_xalign(GTK_LABEL(l), 0);
	gtk_label_set_ellipsize(GTK_LABEL(l), PANGO_ELLIPSIZE_END);
	gtk_widget_set_tooltip_text(r, s->name);
	gtk_container_add(GTK_CONTAINER(r), l);
	g_object_set_data(G_OBJECT(r), "scanner", (gpointer)s);
	return r;
}

static void drop(GtkWidget *r, gpointer u) { (void)u; gtk_widget_destroy(r); }

static void fill_list(void)
{
	GtkListBoxRow *pick = NULL;
	g_autofree char *want = w.now ? g_strdup(w.now->id) : g_key_file_get_string(ini, "Scan", "scanner", NULL);
	w.filling = TRUE;
	gtk_container_foreach(GTK_CONTAINER(w.list), drop, NULL);
	GPtrArray *from[] = {w.found, w.typed};
	int n = 0;
	for (int k = 0; k < 2; k++)
		for (guint i = 0; from[k] && i < from[k]->len; i++, n++) {
			GtkWidget *r = row(from[k]->pdata[i]);
			gtk_list_box_insert(GTK_LIST_BOX(w.list), r, -1);
			if (!pick || !g_strcmp0(((Scanner *)from[k]->pdata[i])->id, want))
				pick = GTK_LIST_BOX_ROW(r);
		}
	gtk_widget_show_all(w.list);
	/* (a scan under way isn't left because its scanner stopped announcing itself for a moment) */
	if (pick && !(w.busy && w.ready))
		gtk_list_box_select_row(GTK_LIST_BOX(w.list), pick);
	w.filling = FALSE;
	if (n && !(w.busy && w.ready)) {
		choose(g_object_get_data(G_OBJECT(pick), "scanner"));
	} else if (!n && !w.busy) {
		g_clear_pointer(&w.now, scanner_free);
		w.ready = FALSE;
		message(_("No Scanner Found"), w.no_avahi
			? _("This Mac can’t look for scanners on the network just now. If you know the scanner’s address, add it with "
			  "File, Add Scanner by Address.")
			: _("Turn on a printer with a scanner, or a scanner, that’s on the same network as this Mac. Those made since "
			  "about 2012 that work without a driver (“AirPrint” or “Mopria” on the box) appear here by themselves."), FALSE);
	}
	update();
}

static void on_found(GPtrArray *f, gpointer u)
{
	(void)u;
	w.no_avahi = !f;
	w.found = f;
	fill_list();
}

/* The one at that address, if it's on the list already */
static const Scanner *known(const char *base)
{
	GPtrArray *from[] = {w.found, w.typed};
	for (int k = 0; k < 2; k++)
		for (guint i = 0; from[k] && i < from[k]->len; i++)
			if (!strcmp(((Scanner *)from[k]->pdata[i])->base, base))
				return from[k]->pdata[i];
	return NULL;
}

static void on_address(GtkDialog *d, int r, gpointer entry)
{
	if (r == GTK_RESPONSE_OK) {
		char *base = base_from_text(gtk_entry_get_text(GTK_ENTRY(entry)));
		if (!base) {
			gtk_style_context_add_class(gtk_widget_get_style_context(entry), "error");
			gtk_widget_grab_focus(entry);
			return;
		}
		const Scanner *s = known(base);
		if (s) {
			g_free(base);
		} else {
			g_autoptr(GUri) uri = g_uri_parse(base, G_URI_FLAGS_NONE, NULL);
			Scanner *n = g_new0(Scanner, 1);
			*n = (Scanner){g_strdup(base), g_strdup(g_uri_get_host(uri)), base};
			g_ptr_array_add(w.typed, n);
			s = n;
		}
		choose(s);
		fill_list();
	}
	gtk_widget_destroy(GTK_WIDGET(d));
}

static void cmd_address(void)
{
	GtkWidget *d = gtk_dialog_new_with_buttons(_("Add Scanner"), w.win, GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
						   _("Cancel"), GTK_RESPONSE_CANCEL, _("Add"), GTK_RESPONSE_OK, NULL);
	add_class(d, "g4-sheet");
	gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
	GtkWidget *box = gtk_dialog_get_content_area(GTK_DIALOG(d)), *l = gtk_label_new(_("The scanner’s address, such as 192.168.1.20:")),
		  *e = gtk_entry_new();
	gtk_label_set_xalign(GTK_LABEL(l), 0);
	gtk_entry_set_activates_default(GTK_ENTRY(e), TRUE);
	gtk_entry_set_width_chars(GTK_ENTRY(e), 34);
	gtk_container_set_border_width(GTK_CONTAINER(box), 16);
	gtk_box_set_spacing(GTK_BOX(box), 8);
	gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(box), e, FALSE, FALSE, 0);
	g_signal_connect(d, "response", G_CALLBACK(on_address), e);
	gtk_widget_show_all(d);
}

static void cmd_remove(void)
{
	for (guint i = 0; w.now && !w.busy && i < w.typed->len; i++)
		if (!strcmp(((Scanner *)w.typed->pdata[i])->id, w.now->id)) {
			g_clear_pointer(&w.now, scanner_free);
			g_ptr_array_remove_index(w.typed, i);
			settings_write();
			fill_list();
			return;
		}
}

static void cmd_again(void) { if (w.now && !w.busy) ask_caps(); }

static void cmd_open_last(void)
{
	if (!w.last)
		return;
	char *argv[] = {"g4-pictures", w.last, NULL};
	GError *e = NULL;
	if (!g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, &e)) {
		sheet(_("It couldn’t be opened."), e->message);
		g_clear_error(&e);
	}
}

static void cmd_show(void)
{
	g_autofree char *dir = w.last ? g_path_get_dirname(w.last) : g_strdup(w.dir);
	g_autofree char *uri = dir ? g_filename_to_uri(dir, NULL, NULL) : NULL;
	if (uri)
		gtk_show_uri_on_window(w.win, uri, GDK_CURRENT_TIME, NULL);
}

static void set_folder(const char *dir)
{
	g_free(w.dir);
	w.dir = g_strdup(dir);
	g_autofree char *name = g_filename_display_basename(dir);
	gtk_button_set_label(GTK_BUTTON(w.folder), name);
	gtk_widget_set_tooltip_text(w.folder, dir);
}

static void on_folder(GtkDialog *d, int r, gpointer u)
{
	(void)u;
	g_autofree char *dir = r == GTK_RESPONSE_ACCEPT ? gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(d)) : NULL;
	if (dir) {
		set_folder(dir);
		g_key_file_set_string(ini, "Scan", "folder", dir);
		settings_write();
	}
	gtk_widget_destroy(GTK_WIDGET(d));
}

static void cmd_folder(void)
{
	GtkWidget *d = gtk_file_chooser_dialog_new(_("Save Scans In"), w.win, GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER,
						   _("Cancel"), GTK_RESPONSE_CANCEL, _("Choose"), GTK_RESPONSE_ACCEPT, NULL);
	gtk_window_set_modal(GTK_WINDOW(d), TRUE);
	gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_ACCEPT);
	gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(d), w.dir);
	g_signal_connect(d, "response", G_CALLBACK(on_folder), NULL);
	gtk_widget_show(d);
}

static void cmd_close(void) { gtk_window_close(w.win); }

/* ---- What's shown as things change ---- */

static void enable(const char *action, gboolean on)
{
	GAction *a = g_action_map_lookup_action(G_ACTION_MAP(w.app), action);
	if (a)
		g_simple_action_set_enabled(G_SIMPLE_ACTION(a), on);
}

static void update(void)
{
	if (!w.win)
		return;
	gboolean scanning = w.busy && w.ready, pdf = chosen(w.format, 0) == 0;
	guint kept = w.doc ? w.doc->len : 0;
	gtk_label_set_text(GTK_LABEL(w.title), w.now ? w.caps.name && *w.caps.name ? w.caps.name : w.now->name : _("Scan"));
	gtk_widget_set_sensitive(w.side, w.ready && !w.busy);
	gtk_widget_set_sensitive(w.list, !scanning);
	gtk_widget_set_sensitive(w.overview, framed() && !w.busy);
	gtk_widget_set_sensitive(w.scan, w.ready);
	gtk_button_set_label(GTK_BUTTON(w.scan), scanning ? _("Stop") : _("Scan"));
	gtk_widget_set_visible(w.more, pdf);
	gtk_widget_set_visible(w.save, kept > 0);
	gtk_widget_set_sensitive(w.save, !w.busy);
	enable("overview", framed() && !w.busy);
	enable("scan", w.ready && !w.busy);
	enable("stop", scanning);
	enable("save", kept && !w.busy);
	enable("open-last", w.last != NULL);
	gtk_widget_queue_draw(w.view);
}

/* ---- Menus and keys ---- */

static void act_photos(GSimpleAction *a, GVariant *v, gpointer u);
#define ACTION(name, cmd) \
	static void act_##name(GSimpleAction *a, GVariant *v, gpointer u) { (void)a; (void)v; (void)u; cmd(); }
ACTION(overview, cmd_overview)
ACTION(scan, cmd_scan)
ACTION(stop, cmd_stop)
ACTION(save, cmd_save_doc)
ACTION(address, cmd_address)
ACTION(remove, cmd_remove)
ACTION(open_last, cmd_open_last)
ACTION(show, cmd_show)
ACTION(close, cmd_close)

static const GActionEntry actions[] = {
	{"overview", act_overview, NULL, NULL, NULL, {0}}, {"scan", act_scan, NULL, NULL, NULL, {0}},
	{"stop", act_stop, NULL, NULL, NULL, {0}}, {"save", act_save, NULL, NULL, NULL, {0}},
	{"address", act_address, NULL, NULL, NULL, {0}}, {"remove", act_remove, NULL, NULL, NULL, {0}},
	{"open-last", act_open_last, NULL, NULL, NULL, {0}}, {"show", act_show, NULL, NULL, NULL, {0}},
	{"photos", act_photos, NULL, NULL, NULL, {0}},
	{"close", act_close, NULL, NULL, NULL, {0}}, {"quit", act_close, NULL, NULL, NULL, {0}},
};

static const G4Menu menu[] = {
	{"Scan", NULL, NULL},
	{"Hide Scan", "app.hide", "<Primary>h"}, {"-", NULL, NULL}, {"Quit Scan", "app.quit", "<Primary>q"},
	{"File", NULL, NULL},
	{"Overview", "app.overview", "<Primary>t"}, {"Scan", "app.scan", "<Primary>n"}, {"Stop", "app.stop", "<Primary>period"},
	{"-", NULL, NULL}, {"Save Pages as PDF", "app.save", "<Primary>s"},
	{"Open Last Scan", "app.open-last", "<Primary>o"}, {"Show in Files", "app.show", "<Primary>r"},
	{"-", NULL, NULL}, {"Add Scanner by Address…", "app.address", "<Primary>k"}, {"Remove Added Scanner", "app.remove", NULL},
	{"-", NULL, NULL}, {"Close", "app.close", "<Primary>w"},
	{"Edit", NULL, NULL},
	{"Cut", "app.cut", "<Primary>x"}, {"Copy", "app.copy", "<Primary>c"}, {"Paste", "app.paste", "<Primary>v"},
	{"Select All", "app.select-all", "<Primary>a"},
};

static gboolean on_key(GtkWidget *wd, GdkEventKey *e, gpointer u)
{
	(void)wd; (void)u;
	if (e->state & (GDK_SUPER_MASK | GDK_MOD4_MASK | GDK_CONTROL_MASK)) {
		switch (gdk_keyval_to_lower(e->keyval)) {
		case GDK_KEY_t: cmd_overview(); break;
		case GDK_KEY_n: if (!w.busy) cmd_scan(); break;
		case GDK_KEY_period: cmd_stop(); break;
		case GDK_KEY_s: cmd_save_doc(); break;
		case GDK_KEY_o: cmd_open_last(); break;
		case GDK_KEY_r: cmd_show(); break;
		case GDK_KEY_k: cmd_address(); break;
		case GDK_KEY_w: case GDK_KEY_q: cmd_close(); break;
		default: return FALSE;
		}
		return TRUE;
	}
	if (e->keyval == GDK_KEY_Escape && w.busy && w.ready) {
		cmd_stop();
		return TRUE;
	}
	return FALSE;
}

static void on_unsaved(GtkDialog *d, int r, gpointer u)
{
	(void)u;
	gtk_widget_destroy(GTK_WIDGET(d));
	if (r == GTK_RESPONSE_OK) {
		cmd_save_doc();
		if (w.doc && w.doc->len)
			return;
	} else if (r != GTK_RESPONSE_NO) {
		return;
	}
	gtk_widget_destroy(GTK_WIDGET(w.win));
}

static gboolean on_delete(GtkWidget *wd, GdkEvent *e, gpointer u)
{
	(void)wd; (void)e; (void)u;
	if (w.ready && w.busy && !stop_now())
		return TRUE;            /* (what had come couldn't be saved, and the window says so) */
	if (!w.doc || !w.doc->len)
		return FALSE;
	GtkWidget *m = gtk_message_dialog_new(w.win, GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, GTK_MESSAGE_WARNING,
					      GTK_BUTTONS_NONE, _("Save the pages scanned so far?"));
	gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(m), _("They’re lost if you don’t."));
	add_class(m, "g4-sheet");
	gtk_dialog_add_buttons(GTK_DIALOG(m), _("Don’t Save"), GTK_RESPONSE_NO, _("Cancel"), GTK_RESPONSE_CANCEL, _("Save"), GTK_RESPONSE_OK, NULL);
	button_right(m);
	gtk_dialog_set_default_response(GTK_DIALOG(m), GTK_RESPONSE_OK);
	g_signal_connect(m, "response", G_CALLBACK(on_unsaved), NULL);
	gtk_widget_show(m);
	return TRUE;
}

static void on_destroy(GtkWidget *wd, gpointer u)
{
	(void)wd; (void)u;
	w.win = NULL;
	if (w.stop)
		g_cancellable_cancel(w.stop);
	g_clear_object(&w.stop);
	find_stop();
	w.found = NULL;
	w.busy = w.ready = FALSE;
	caps_clear(&w.caps);
	g_clear_pointer(&w.look, cairo_surface_destroy);
	g_clear_pointer(&w.pages, g_ptr_array_unref);
	g_clear_pointer(&w.doc, g_ptr_array_unref);
	g_clear_pointer(&w.typed, g_ptr_array_unref);
	g_clear_pointer(&w.now, scanner_free);
	g_clear_pointer(&w.last, g_free);
	g_clear_pointer(&w.dir, g_free);
	g_clear_pointer(&ini, g_key_file_free);
}

/* ---- Building it ---- */

static const char css[] =
	".scan-window .scan-top { background-color: @g4_toolbar; }\n"
	".scan-window .scan-middle { border-top: 1px solid @g4_toolbar_line; }\n"
	".scan-window .scan-title { font-weight: 600; font-size: 9.75pt; }\n"
	".scan-window .scan-list { padding: 8px; }\n"
	".scan-window .scan-list row { padding: 6px 8px; border-radius: 6px; }\n"
	".scan-window .scan-options { padding: 14px; border-left: 1px solid @g4_separator; }\n"
	".scan-window .scan-options label.scan-key { font-size: 8.25pt; color: @g4_text_secondary; }\n"
	".scan-window .scan-bar { background-color: @g4_toolbar; border-top: 1px solid @g4_toolbar_line; padding: 9px 14px; }\n"
	".scan-window .scan-glass { background-color: @g4_window; }\n";

static void field(GtkWidget *box, const char *name, GtkWidget *wd)
{
	GtkWidget *v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3), *l = gtk_label_new(name);
	gtk_label_set_xalign(GTK_LABEL(l), 0);
	add_class(l, "scan-key");
	gtk_label_set_mnemonic_widget(GTK_LABEL(l), wd);
	gtk_box_pack_start(GTK_BOX(v), l, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(v), wd, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(box), v, FALSE, FALSE, 0);
}

static void build(void)
{
	GtkWidget *win = gtk_application_window_new(w.app), *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	w.win = GTK_WINDOW(win);
	gtk_window_set_title(w.win, _("Scan"));
	gtk_window_set_default_size(w.win, 860, 620);
	add_class(win, "scan-window");
	GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	add_class(top, "scan-top");
	gtk_widget_set_size_request(top, -1, TOP_ROW);
	w.title = gtk_label_new(_("Scan"));
	add_class(w.title, "scan-title");
	gtk_label_set_ellipsize(GTK_LABEL(w.title), PANGO_ELLIPSIZE_END);
	gtk_label_set_max_width_chars(GTK_LABEL(w.title), 60);
	gtk_box_set_center_widget(GTK_BOX(top), w.title);
	gtk_box_pack_start(GTK_BOX(box), top, FALSE, FALSE, 0);

	GtkWidget *mid = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	add_class(mid, "scan-middle");
	w.list = gtk_list_box_new();
	add_class(w.list, "scan-list");
	gtk_list_box_set_selection_mode(GTK_LIST_BOX(w.list), GTK_SELECTION_BROWSE);
	g_signal_connect(w.list, "row-selected", G_CALLBACK(on_row), NULL);
	GtkWidget *sb = gtk_scrolled_window_new(NULL, NULL);
	add_class(sb, "g4-sidebar");
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sb), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_widget_set_size_request(sb, 180, -1);
	gtk_container_add(GTK_CONTAINER(sb), w.list);
	gtk_box_pack_start(GTK_BOX(mid), sb, FALSE, FALSE, 0);

	w.stack = gtk_stack_new();
	add_class(w.stack, "scan-glass");
	w.view = gtk_drawing_area_new();
	gtk_widget_set_can_focus(w.view, TRUE);
	gtk_widget_add_events(w.view, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK | GDK_POINTER_MOTION_MASK);
	g_signal_connect(w.view, "draw", G_CALLBACK(draw_glass), NULL);
	g_signal_connect(w.view, "button-press-event", G_CALLBACK(on_press), NULL);
	g_signal_connect(w.view, "button-release-event", G_CALLBACK(on_release), NULL);
	g_signal_connect(w.view, "motion-notify-event", G_CALLBACK(on_motion), NULL);
	gtk_stack_add_named(GTK_STACK(w.stack), w.view, "glass");
	GtkWidget *msg = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
	gtk_widget_set_valign(msg, GTK_ALIGN_CENTER);
	gtk_widget_set_halign(msg, GTK_ALIGN_CENTER);
	w.msg_title = gtk_label_new(_("Looking for Scanners…"));
	add_class(w.msg_title, "g4-title");
	gtk_label_set_line_wrap(GTK_LABEL(w.msg_title), TRUE);
	gtk_label_set_max_width_chars(GTK_LABEL(w.msg_title), 30);
	w.msg_text = gtk_label_new("");
	add_class(w.msg_text, "g4-subtitle");
	gtk_label_set_line_wrap(GTK_LABEL(w.msg_text), TRUE);
	gtk_label_set_justify(GTK_LABEL(w.msg_text), GTK_JUSTIFY_CENTER);
	gtk_label_set_max_width_chars(GTK_LABEL(w.msg_text), 44);
	w.msg_again = gtk_button_new_with_label(_("Try Again"));
	gtk_widget_set_halign(w.msg_again, GTK_ALIGN_CENTER);
	g_signal_connect(w.msg_again, "clicked", G_CALLBACK(cmd_again), NULL);
	gtk_box_pack_start(GTK_BOX(msg), w.msg_title, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(msg), w.msg_text, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(msg), w.msg_again, FALSE, FALSE, 0);
	gtk_stack_add_named(GTK_STACK(w.stack), msg, "message");
	gtk_box_pack_start(GTK_BOX(mid), w.stack, TRUE, TRUE, 0);

	w.side = gtk_box_new(GTK_ORIENTATION_VERTICAL, 11);
	add_class(w.side, "scan-options");
	gtk_widget_set_size_request(w.side, 261, -1);
	w.input = gtk_combo_box_text_new();
	w.ink = gtk_combo_box_text_new();
	w.res = gtk_combo_box_text_new();
	w.paper = gtk_combo_box_text_new();
	w.format = gtk_combo_box_text_new();
	for (guint i = 0; i < G_N_ELEMENTS(papers); i++)
		option(w.paper, (int)i, _(papers[i].name));
	option(w.format, 0, "PDF");
	option(w.format, 1, "JPEG");
	gtk_combo_box_set_active(GTK_COMBO_BOX(w.format), 0);
	g_signal_connect(w.input, "changed", G_CALLBACK(on_input), NULL);
	g_signal_connect(w.paper, "changed", G_CALLBACK(on_paper), NULL);
	g_signal_connect(w.format, "changed", G_CALLBACK(on_any), NULL);
	w.name = gtk_entry_new();
	gtk_entry_set_text(GTK_ENTRY(w.name), _("Scan"));
	gtk_entry_set_width_chars(GTK_ENTRY(w.name), 12);
	w.folder = gtk_button_new_with_label("");       /* (GTK's own button looks through every disk first) */
	gtk_label_set_ellipsize(GTK_LABEL(gtk_bin_get_child(GTK_BIN(w.folder))), PANGO_ELLIPSIZE_MIDDLE);
	g_signal_connect(w.folder, "clicked", G_CALLBACK(cmd_folder), NULL);
	const char *docs = g_get_user_special_dir(G_USER_DIRECTORY_DOCUMENTS);
	g_autofree char *chosen_dir = g_key_file_get_string(ini, "Scan", "folder", NULL);
	set_folder(chosen_dir && g_file_test(chosen_dir, G_FILE_TEST_IS_DIR) ? chosen_dir
		   : docs && g_file_test(docs, G_FILE_TEST_IS_DIR) ? docs : g_get_home_dir());
	field(w.side, _("Scan from"), w.input);
	field(w.side, _("Kind"), w.ink);
	field(w.side, _("Resolution"), w.res);
	field(w.side, _("Size"), w.paper);
	field(w.side, _("Format"), w.format);
	w.more = gtk_check_button_new_with_label(_("Several pages in one PDF"));
	gtk_label_set_line_wrap(GTK_LABEL(gtk_bin_get_child(GTK_BIN(w.more))), TRUE);
	g_signal_connect(w.more, "toggled", G_CALLBACK(on_more), NULL);
	gtk_box_pack_start(GTK_BOX(w.side), w.more, FALSE, FALSE, 0);
	field(w.side, _("Name"), w.name);
	field(w.side, _("Save in"), w.folder);
	gtk_box_pack_start(GTK_BOX(mid), w.side, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(box), mid, TRUE, TRUE, 0);

	GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
	add_class(bar, "scan-bar");
	w.spin = gtk_spinner_new();
	w.status = gtk_label_new("");
	gtk_label_set_ellipsize(GTK_LABEL(w.status), PANGO_ELLIPSIZE_END);
	gtk_label_set_xalign(GTK_LABEL(w.status), 0);
	w.overview = gtk_button_new_with_label(_("Overview"));
	w.scan = gtk_button_new_with_label(_("Scan"));
	add_class(w.scan, "suggested-action");
	w.save = gtk_button_new_with_label(_("Save"));  /* (only there with pages waiting for it) */
	gtk_widget_set_no_show_all(w.save, TRUE);
	g_signal_connect(w.save, "clicked", G_CALLBACK(cmd_save_doc), NULL);
	g_signal_connect(w.overview, "clicked", G_CALLBACK(cmd_overview), NULL);
	g_signal_connect(w.scan, "clicked", G_CALLBACK(cmd_scan), NULL);
	gtk_box_pack_start(GTK_BOX(bar), w.spin, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(bar), w.status, TRUE, TRUE, 0);
	gtk_box_pack_end(GTK_BOX(bar), w.scan, FALSE, FALSE, 0);
	gtk_box_pack_end(GTK_BOX(bar), w.save, FALSE, FALSE, 0);
	gtk_box_pack_end(GTK_BOX(bar), w.overview, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(box), bar, FALSE, FALSE, 0);

	gtk_container_add(GTK_CONTAINER(win), box);
	g_signal_connect(win, "key-press-event", G_CALLBACK(on_key), NULL);
	g_signal_connect(win, "delete-event", G_CALLBACK(on_delete), NULL);
	g_signal_connect(win, "destroy", G_CALLBACK(on_destroy), NULL);
	g4_glass_attach(w.win, NULL);
	g4_frame_integrate(w.win, top, TOP_ROW);
	gtk_widget_show_all(box);
	gtk_widget_hide(w.msg_again);
	gtk_stack_set_visible_child_name(GTK_STACK(w.stack), "message");
}

/* ---- Tests: G4_SCAN_STEPS="wait,overview,..." a step every 0.7 s, once what's under way is done ---- */

/* The window's message, or its sheet's (with why): to be freed */
static char *said(void)
{
	g_autoptr(GList) all = gtk_window_list_toplevels();
	for (GList *l = all; l; l = l->next)
		if (GTK_IS_MESSAGE_DIALOG(l->data)) {
			g_autofree char *t = NULL, *why = NULL;
			g_object_get(l->data, "text", &t, "secondary-text", &why, NULL);
			return g_strconcat(t, " ", why, NULL);
		}
	return g_strdup(!g_strcmp0(gtk_stack_get_visible_child_name(GTK_STACK(w.stack)), "message")
			? gtk_label_get_text(GTK_LABEL(w.msg_title)) : "-");
}

static gboolean step(gpointer u)
{
	static int at;
	char **s = u;
	if (!w.win || !s[at])
		return G_SOURCE_REMOVE;
	const char *t = s[at];
	if (w.busy && strcmp(t, "stop") && strcmp(t, "close"))
		return G_SOURCE_CONTINUE;
	at++;
	if (!strcmp(t, "overview")) cmd_overview();
	else if (!strcmp(t, "scan")) cmd_scan();
	else if (!strcmp(t, "stop")) cmd_stop();
	else if (!strcmp(t, "save")) cmd_save_doc();
	else if (!strcmp(t, "close")) cmd_close();
	else if (!strcmp(t, "ok")) {            /* a sheet answered */
		g_autoptr(GList) tops = gtk_window_list_toplevels();
		for (GList *l = tops; l; l = l->next)
			if (GTK_IS_DIALOG(l->data)) {
				gtk_dialog_response(l->data, GTK_RESPONSE_OK);
				break;
			}
	}
	else if (!strcmp(t, "several")) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w.more), !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w.more)));
	else if (g_str_has_prefix(t, "input")) set_option(w.input, atoi(t + 5));
	else if (g_str_has_prefix(t, "ink")) set_option(w.ink, atoi(t + 3));
	else if (g_str_has_prefix(t, "res")) set_option(w.res, atoi(t + 3));
	else if (g_str_has_prefix(t, "paper")) set_option(w.paper, atoi(t + 5));
	else if (g_str_has_prefix(t, "format")) set_option(w.format, atoi(t + 6));
	else if (g_str_has_prefix(t, "mark")) {
		int x = 0, y = 0, ww = 0, h = 0;
		if (sscanf(t + 4, "%d:%d:%d:%d", &x, &y, &ww, &h) == 4) {
			set_option(w.paper, 0);
			mark(x, y, ww, h);
		}
	} else if (!strcmp(t, "say")) {
		g_autofree char *says = said();
		g_print("scanner=%s ready=%d kept=%u last=%s status=%s says=%s\n", w.now ? w.now->base : "-", w.ready,
			w.doc ? w.doc->len : 0, w.last ? w.last : "-", gtk_label_get_text(GTK_LABEL(w.status)), says);
	}
	return G_SOURCE_CONTINUE;
}

static void on_startup(GApplication *a, gpointer u)
{
	(void)a; (void)u;
	GtkCssProvider *p = gtk_css_provider_new();
	gtk_css_provider_load_from_data(p, css, -1, NULL);
	gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(p),
						  GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
	g_object_unref(p);
	gtk_window_set_default_icon_name("g4-scan");
	g4_glass_start();
	g_action_map_add_action_entries(G_ACTION_MAP(w.app), actions, G_N_ELEMENTS(actions), NULL);
	g4_menus_set(w.app, menu, G_N_ELEMENTS(menu));
}

static void on_activate(GApplication *a, gpointer u)
{
	(void)a; (void)u;
	if (w.win) {
		gtk_window_present(w.win);
		return;
	}
	settings_read();
	w.pages = g_ptr_array_new_with_free_func((GDestroyNotify)page_free);
	build();
	gtk_window_present(w.win);
	update();
	find_start(on_found, NULL);
	fill_list();
	const char *steps = g_getenv("G4_SCAN_STEPS");
	if (steps)
		g_timeout_add(700, step, g_strsplit(steps, ",", -1));
}

/* g4-scan --photos ("Import from Scanner" in Photos and Pictures): pictures, not a PDF, into Pictures. */
static void act_photos(GSimpleAction *a, GVariant *v, gpointer u)
{
	(void)a; (void)v; (void)u;
	g_application_activate(G_APPLICATION(w.app));
	if (!w.win || w.busy)
		return;
	const char *p = g_get_user_special_dir(G_USER_DIRECTORY_PICTURES);
	g_autofree char *dir = p ? g_strdup(p) : g_build_filename(g_get_home_dir(), "Pictures", NULL);
	set_option(w.format, 1);
	if (g_file_test(dir, G_FILE_TEST_IS_DIR))
		set_folder(dir);
}

static int on_options(GApplication *a, GVariantDict *d, gpointer u)
{
	(void)u;
	if (!g_variant_dict_contains(d, "photos"))
		return -1;
	if (!g_application_register(a, NULL, NULL))
		return 1;
	g_action_group_activate_action(G_ACTION_GROUP(a), "photos", NULL);
	return g_application_get_is_remote(a) ? 0 : -1;         /* (here: the window follows) */
}

int scan_run(int argc, char **argv)
{
	mallopt(M_MMAP_THRESHOLD, 256 * 1024);  /* (pages' memory goes straight back) */
	g_setenv("GDK_GL", "disable", FALSE);
	g_set_prgname("g4-scan");
	g_set_application_name(_("Scan"));
	gdk_set_program_class("Scan");
	w.app = gtk_application_new(SCAN_APP_ID, G_APPLICATION_DEFAULT_FLAGS);
	g_signal_connect(w.app, "startup", G_CALLBACK(on_startup), NULL);
	g_signal_connect(w.app, "activate", G_CALLBACK(on_activate), NULL);
	g_application_add_main_option(G_APPLICATION(w.app), "photos", 0, G_OPTION_FLAG_NONE, G_OPTION_ARG_NONE,
				      "Scan pictures into Pictures", NULL);     /* no-tr */
	g_signal_connect(w.app, "handle-local-options", G_CALLBACK(on_options), NULL);
	int r = g_application_run(G_APPLICATION(w.app), argc, argv);
	g_object_unref(w.app);
	return r;
}
