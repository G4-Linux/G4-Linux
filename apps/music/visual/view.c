/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * The visualiser on the screen: in Music's window as a page, or over the whole screen in a window of its own.
 *
 * With OpenGL (1.1 is enough, as on the Radeon 9200; textures are powers of two), drawn with GLX onto
 * the widget's own X window as Covers does: the field as one texture stretched over everything, then the
 * overlay's triangles, then the song's card. Without it, the X server stretches the picture (cairo, which asks it
 * to with XRender), and the frames come half as often.
 *
 * A timer of its own asks for thirty frames a second, and runs only while there is something to
 * draw: not when the page is hidden or the window put away, nor once the music has paused and
 * the picture has settled, nor where nobody sees it (on another desktop, under the lock, the screen saver or a window that
 * hides all of it). Each frame's processor time is measured: over about a third of one frame's time, it steps the
 * detail down; well under for a while, up again. If it's the graphics card that can't keep up, twenty a second.
 *
 * And it keeps the Mac cool (heat.h): as the warmest sensor rises, first less detail, then twelve frames a
 * second, then a still picture with the song's name until it has cooled. The slow effects are drawn twenty times a second at most.
 *
 * The music comes first: with less than a quarter of a second of sound ready beyond what is heard, every
 * other frame is left out and the detail goes down, so the processor is the decoder's.
 *
 * The first time, it asks whether to be calmer, and is until that's answered.
 *
 * Keys: left and right, the effect; L keeps this one; C calmer; F full screen; Escape leaves.
 *
 *   G4_MUSIC_DEBUG=1            what it costs, every five seconds
 *   G4_VISUAL_EFFECT=ID         start with that one and keep it
 *   G4_VISUAL_LEVEL=0..3        keep the detail there
 *   G4_VISUAL_MEASURE=SECONDS   each of G4_VISUAL_PLAN (full:undertow,window:silk...) for that long, a wait to cool before
 *                               it, a line for each on standard output, then quit; at once if anybody uses the Mac
 *   G4_VISUAL_COOL=SECONDS      the longest it waits for that (0: not at all)
 *   G4_VISUAL_TRACE=1           each second, the frames drawn and how long showing one took
 *   G4_VISUAL_HEAT=0            don't mind the heat (only for measuring, with something else that does)
 *   G4_MUSIC_GL=0, G4_MUSIC_SOFTWARE_GL=1   as for Covers
 */
#include "visual.h"
#include "heat.h"
#include "tap.h"
#include "vis.h"
#include "../g4tr.h"
#include <GL/gl.h>
#include <GL/glx.h>
#include <X11/Xatom.h>
#include <gdk/gdkx.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef GL_BGRA
#define GL_BGRA 0x80E1
#endif
#ifndef GL_UNSIGNED_INT_8_8_8_8_REV
#define GL_UNSIGNED_INT_8_8_8_8_REV 0x8367
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif

#define FIELD_TEX 512
#define CARD_W 1024
#define CARD_H 256
#define CROP 2.5                        /* the field's outermost pixels stay out of sight: a warp draws in darkness there */
#define AHEAD 30000000                  /* ns from asking for a frame to seeing it: about one of the screen's */

typedef struct {
	GtkWidget *area;
	GLXContext ctx;
	Window xid;
	GLuint field, sprites, card;
	guint card_made;                /* which card the texture holds */
	gboolean live;                  /* realized */
} Stage;

static struct {
	VisualHost host;
	Vis *vis;
	Listener *ear;
	Heard heard;
	Stage page, full;
	GtkWidget *win;                 /* the full-screen window, while there is one */
	Display *dpy;
	XVisualInfo *vi;
	GdkVisual *gv;
	gboolean gl, gl_tried;
	GSource *clock;
	gint64 due, last, looked;       /* looked: when somebody was last looked for */
	gboolean playing, shown, hidden, unseen;
	/* not going: what to say, and until when */
	enum {GOING, PAUSED, ENDED, RESTING} state;
	double state_from, shown_at;
	const char *ended;              /* the word for it, while nothing plays */
	gboolean waiting;               /* the clock is on a slow round, not a frame's */
	gboolean went;                  /* music has played since the whole screen was taken */
	cairo_surface_t *art;           /* the last song's artwork */
	GtkWidget *bar;                 /* full screen's controls */
	/* keeping up */
	int fixed_level, frames, over, short_of;
	gboolean skipped;
	int unhurried;                  /* steps down to an even pace this card and the compositor manage: 20, 15, 12 frames a second */
	int behind;
	/* keeping cool */
	int heat, warm;                 /* heat.h's step; the warmest sensor, in C (-1: none) */
	double heat_read;
	gboolean trace;                 /* G4_VISUAL_TRACE=1 */
	double trace_from, trace_show;
	int trace_frames;
	gboolean blind;                 /* the processor or the graphics chip has no sensor: fewer frames from the start */
	gboolean resting;               /* a still picture and the song's name, until the Mac has cooled */
	double cost;
	gint64 since, calm_since;
	double all_cost, all_process;
	int all_frames, late, spared;
	gint64 all_since;
	gboolean debug;
	/* the card */
	char *title, *artist;
	cairo_surface_t *card;
	int card_w, card_h, card_size;  /* card_size: the height it was made for */
	guint card_no, card_drawn;
	gboolean card_song;             /* it's the song's, */
	gboolean card_bare;             /* and its artwork hasn't come yet */
	gboolean card_due;              /* the song's, at the next frame: when the size is known */
	double card_from, card_for;     /* seconds: since when, how long */
	/* the pointer, the screen's sleep */
	GdkCursor *blank;
	double moved, kept_awake;
	gboolean pointer_hidden;
	/* measuring */
	double measure, measure_from;
	char **plan;
	gboolean cooling;
	int measure_warm;
	int measure_at, pointer_x, pointer_y;
} V;

static double now_s(void) { return g_get_monotonic_time() / 1e6; }
static double cpu_ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
	return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

static double whole_ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t);
	return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

static Stage *front(void) { return V.win ? &V.full : &V.page; }
static void wake(void);

/* ---- The card: the song's artwork, title and artist; or a word about the effect ---- */

static void card_text(cairo_t *cr, const char *s, double x, double y, double w, double px, int weight, double grey)
{
	PangoLayout *l = pango_cairo_create_layout(cr);
	PangoFontDescription *d = pango_font_description_from_string("Inter");
	pango_font_description_set_absolute_size(d, px * PANGO_SCALE);
	pango_font_description_set_weight(d, weight);
	pango_layout_set_font_description(l, d);
	pango_font_description_free(d);
	pango_layout_set_text(l, s, -1);
	pango_layout_set_width(l, (int)(w * PANGO_SCALE));
	pango_layout_set_ellipsize(l, PANGO_ELLIPSIZE_END);
	pango_layout_set_single_paragraph_mode(l, TRUE);
	/* a soft shadow, so it reads over anything */
	for (int i = 0; i < 9; i++) {
		cairo_set_source_rgba(cr, 0, 0, 0, i == 4 ? 0.45 : 0.16);
		cairo_move_to(cr, x + (i % 3 - 1) * 1.5, y + (i / 3 - 1) * 1.5 + 1);
		pango_cairo_show_layout(cr, l);
	}
	cairo_set_source_rgba(cr, grey, grey, grey, 1);
	cairo_move_to(cr, x, y);
	pango_cairo_show_layout(cr, l);
	g_object_unref(l);
}

static void card_make(const char *big, const char *small, cairo_surface_t *art, double seconds)
{
	int H = gtk_widget_get_allocated_height(front()->area), W = gtk_widget_get_allocated_width(front()->area);
	double k = CLAMP(H / 768.0, 0.62, 1.7), side = art ? 104 * k : 0, pad = 10;
	V.card_w = (int)CLAMP(620 * k, 200, MIN(CARD_W, W - 24));
	V.card_h = (int)MIN((art ? 104 : 64) * k + 2 * pad, CARD_H);
	V.card_size = H;
	if (V.card)
		cairo_surface_destroy(V.card);
	V.card = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, V.card_w, V.card_h);
	cairo_t *cr = cairo_create(V.card);
	double x = pad;
	if (art) {
		int aw = cairo_image_surface_get_width(art);
		double r = 5 * k;
		for (int i = 5; i > 0; i--) {   /* its shadow */
			cairo_set_source_rgba(cr, 0, 0, 0, 0.08);
			cairo_rectangle(cr, pad - i, pad - i + 2, side + 2 * i, side + 2 * i);
			cairo_fill(cr);
		}
		cairo_save(cr);
		cairo_new_sub_path(cr);
		cairo_arc(cr, pad + side - r, pad + r, r, -G_PI / 2, 0);
		cairo_arc(cr, pad + side - r, pad + side - r, r, 0, G_PI / 2);
		cairo_arc(cr, pad + r, pad + side - r, r, G_PI / 2, G_PI);
		cairo_arc(cr, pad + r, pad + r, r, G_PI, 3 * G_PI / 2);
		cairo_clip(cr);
		cairo_translate(cr, pad, pad);
		cairo_scale(cr, side / MAX(aw, 1), side / MAX(aw, 1));
		cairo_set_source_surface(cr, art, 0, 0);
		cairo_paint(cr);
		cairo_restore(cr);
		x += side + 18 * k;
	}
	double w = V.card_w - x - pad, mid = V.card_h / 2.0;
	if (big && small) {
		card_text(cr, big, x, mid - 31 * k, w, 27 * k, 600, 1);
		card_text(cr, small, x, mid + 6 * k, w, 17 * k, 400, 0.86);
	} else if (big) {
		card_text(cr, big, x, mid - 15 * k, w, 24 * k, 600, 1);
	}
	cairo_destroy(cr);
	cairo_surface_flush(V.card);
	V.card_no++;
	V.card_song = V.card_bare = FALSE;
	V.card_from = now_s();
	V.card_for = seconds;
}

/* The song's artwork: the last one's too, once it has ended */
static cairo_surface_t *art_now(void)
{
	cairo_surface_t *a = V.ended || !V.host.art ? NULL : V.host.art();
	if (a && a != V.art) {
		if (V.art)
			cairo_surface_destroy(V.art);
		V.art = cairo_surface_reference(a);
	}
	return V.art;
}

/* What's under the song's name: who by; or, when it isn't going, why */
static const char *card_word(void)
{
	return V.state == PAUSED ? _("Paused") : V.state == ENDED ? V.ended : V.state == RESTING ? _("Resting while the Mac cools") : V.title ? V.artist : NULL;
}

static void card_song(void)
{
	V.card_due = FALSE;
	const char *name = V.title ? V.title : V.artist;
	if (!name && V.state == GOING)
		return;
	cairo_surface_t *art = name ? art_now() : NULL;
	card_make(name ? name : _("Nothing is playing"), name ? card_word() : NULL, art, 7);
	V.card_song = TRUE;
	V.card_bare = name && !art;
}

/* The artwork is read in the background, and may come after the words: they move over for it */
static void card_look_again(void)
{
	cairo_surface_t *art;
	if (!V.card_song || !V.card_bare || (V.state == GOING && now_s() - V.card_from > 5) || !(art = art_now()))
		return;
	double from = V.card_from;
	card_make(V.title ? V.title : V.artist, card_word(), art, 7);
	V.card_song = TRUE;
	V.card_from = from;
}

static double card_alpha(void)
{
	double t = now_s() - V.card_from, in = V.card_for > 3 ? 1.0 : 0.25, out = V.card_for > 3 ? 1.6 : 0.5;
	if (V.state != GOING && V.card && V.card_song)  /* (it stays as long as that does) */
		return MIN(t, 1);
	if (!V.card || t >= V.card_for)
		return 0;
	double a = MIN(MIN(t / in, (V.card_for - t) / out), 1);
	return a * a * (3 - 2 * a);
}

/* ---- OpenGL ---- */

static gboolean software(const char *r)
{
	g_autofree char *low = r ? g_ascii_strdown(r, -1) : NULL;
	return !low || strstr(low, "llvmpipe") || strstr(low, "softpipe") || strstr(low, "software") || strstr(low, "swrast");
}

static void plan_gl(void)
{
	if (V.gl_tried)
		return;
	V.gl_tried = TRUE;
	V.dpy = gdk_x11_display_get_xdisplay(gdk_display_get_default());
	int a, b;
	if (!g_strcmp0(g_getenv("G4_MUSIC_GL"), "0") || !glXQueryExtension(V.dpy, &a, &b))
		return;
	int want[] = {GLX_RGBA, GLX_DOUBLEBUFFER, GLX_RED_SIZE, 5, GLX_GREEN_SIZE, 5, GLX_BLUE_SIZE, 5, None};
	V.vi = glXChooseVisual(V.dpy, gdk_x11_get_default_screen(), want);
	if (V.vi)
		V.gv = gdk_x11_screen_lookup_visual(gdk_screen_get_default(), V.vi->visualid);
	V.gl = V.gv != NULL;
}

static GLuint texture(int w, int h, GLenum inner, GLenum format, GLenum type, const void *px)
{
	GLuint t;
	glGenTextures(1, &t);
	glBindTexture(GL_TEXTURE_2D, t);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexImage2D(GL_TEXTURE_2D, 0, inner, w, h, 0, format, type, px);
	return t;
}

static void no_gl(Stage *s, const char *why)
{
	g_printerr("music: no OpenGL for the visualiser (%s): the X server draws it\n", why);
	if (s->ctx) {
		glXMakeCurrent(V.dpy, None, NULL);
		glXDestroyContext(V.dpy, s->ctx);
	}
	s->ctx = NULL;
	V.gl = FALSE;
}

static void on_realize(GtkWidget *w, Stage *s)
{
	GdkWindow *gw = gtk_widget_get_window(w);
	s->live = TRUE;
	if (!V.gl)
		return;
	if (!gdk_window_ensure_native(gw)) {
		no_gl(s, "no window of its own");
		return;
	}
	G_GNUC_BEGIN_IGNORE_DEPRECATIONS
	gdk_window_set_background_pattern(gw, NULL);
	G_GNUC_END_IGNORE_DEPRECATIONS
	s->xid = gdk_x11_window_get_xid(gw);
	s->ctx = glXCreateContext(V.dpy, V.vi, NULL, True);
	if (!s->ctx || !glXMakeCurrent(V.dpy, s->xid, s->ctx)) {
		no_gl(s, "no context");
		return;
	}
	const char *r = (const char *)glGetString(GL_RENDERER), *ver = (const char *)glGetString(GL_VERSION);
	GLint most = 0;
	glGetIntegerv(GL_MAX_TEXTURE_SIZE, &most);
	kern_init();
	if (V.debug)
		g_printerr("music: the visualiser on %s, OpenGL %s, %s\n", r ? r : "?", ver ? ver : "?", K->name);
	if ((software(r) && !g_getenv("G4_MUSIC_SOFTWARE_GL")) || most < CARD_W) {
		no_gl(s, r ? r : "no renderer");
		return;
	}
	const char *glx = glXQueryExtensionsString(V.dpy, gdk_x11_get_default_screen());
	if (glx && strstr(glx, "GLX_MESA_swap_control")) {
		int (*interval)(unsigned) = (int (*)(unsigned))glXGetProcAddress((const GLubyte *)"glXSwapIntervalMESA");
		if (interval)
			interval(1);
	}
	glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
	s->field = texture(FIELD_TEX, FIELD_TEX, GL_RGB8, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, NULL);
	s->card = texture(CARD_W, CARD_H, GL_RGBA8, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, NULL);
	s->card_made = 0;
	const uint8_t *px = sprites();
	uint8_t *four = g_malloc(SPRITES * SPRITES * 4);
	for (int i = 0; i < SPRITES * SPRITES; i++)
		memset(four + i * 4, px[i], 4);
	s->sprites = texture(SPRITES, SPRITES, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, four);
	g_free(four);
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_LIGHTING);
	glDisable(GL_DITHER);
	glEnable(GL_TEXTURE_2D);
	glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
	glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
}

static void on_unrealize(GtkWidget *w, Stage *s)
{
	(void)w;
	s->live = FALSE;
	if (!s->ctx)
		return;
	if (glXMakeCurrent(V.dpy, s->xid, s->ctx)) {
		glDeleteTextures(1, &s->field);
		glDeleteTextures(1, &s->card);
		glDeleteTextures(1, &s->sprites);
	}
	glXMakeCurrent(V.dpy, None, NULL);
	glXDestroyContext(V.dpy, s->ctx);
	s->ctx = NULL;
}

static void rect(double x0, double y0, double x1, double y1, double u0, double v0, double u1, double v1)
{
	glBegin(GL_QUADS);
	glTexCoord2d(u0, v0); glVertex2d(x0, y0);
	glTexCoord2d(u1, v0); glVertex2d(x1, y0);
	glTexCoord2d(u1, v1); glVertex2d(x1, y1);
	glTexCoord2d(u0, v1); glVertex2d(x0, y1);
	glEnd();
}

static void present_gl(Stage *s, gboolean fresh)
{
	int W = gtk_widget_get_allocated_width(s->area), H = gtk_widget_get_allocated_height(s->area);
	Picture p = vis_picture(V.vis);
	if (!glXMakeCurrent(V.dpy, s->xid, s->ctx))
		return;
	glViewport(0, 0, W, H);
	glMatrixMode(GL_MODELVIEW);
	glLoadIdentity();
	glMatrixMode(GL_PROJECTION);
	glLoadIdentity();
	double ex = p.aspect * (1 - 2 * CROP / p.w), ey = 1 - 2 * CROP / p.h;
	glOrtho(-ex, ex, ey, -ey, -1, 1);
	glBindTexture(GL_TEXTURE_2D, s->field);
	if (fresh)
		glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, p.w, p.h, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, p.px);
	glDisable(GL_BLEND);
	glColor4f(1, 1, 1, 1);
	const double T = FIELD_TEX;
	rect(-p.aspect, -1, p.aspect, 1, 0.5 / T, 0.5 / T, (p.w - 0.5) / T, (p.h - 0.5) / T);
	glEnable(GL_BLEND);
	if (p.n) {
		glBindTexture(GL_TEXTURE_2D, s->sprites);
		glVertexPointer(2, GL_FLOAT, sizeof(Vert), &p.v->x);
		glTexCoordPointer(2, GL_FLOAT, sizeof(Vert), &p.v->u);
		glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(Vert), p.v->c);
		glEnableClientState(GL_VERTEX_ARRAY);
		glEnableClientState(GL_TEXTURE_COORD_ARRAY);
		glEnableClientState(GL_COLOR_ARRAY);
		glDrawArrays(GL_TRIANGLES, 0, p.n);
		glDisableClientState(GL_COLOR_ARRAY);
		glDisableClientState(GL_TEXTURE_COORD_ARRAY);
		glDisableClientState(GL_VERTEX_ARRAY);
	}
	double a = card_alpha();
	if (a > 0) {
		glBindTexture(GL_TEXTURE_2D, s->card);
		if (s->card_made != V.card_no) {
			s->card_made = V.card_no;
			glPixelStorei(GL_UNPACK_ROW_LENGTH, cairo_image_surface_get_stride(V.card) / 4);
			glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, V.card_w, V.card_h, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, cairo_image_surface_get_data(V.card));
			glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
		}
		glLoadIdentity();
		glOrtho(0, W, H, 0, -1, 1);
		glColor4d(a, a, a, a);
		double x = W * 0.035, y = H - H * 0.045 - V.card_h;
		x = floor(x), y = floor(y);
		rect(x, y, x + V.card_w, y + V.card_h, 0, 0, (double)V.card_w / CARD_W, (double)V.card_h / CARD_H);
	}
	glXSwapBuffers(V.dpy, s->xid);
}

static gboolean on_draw(GtkWidget *w, cairo_t *cr, Stage *s)
{
	int W = gtk_widget_get_allocated_width(w), H = gtk_widget_get_allocated_height(w);
	if (s != front() || !V.vis) {
		cairo_set_source_rgb(cr, 0, 0, 0);
		cairo_paint(cr);
		return TRUE;
	}
	if (s->ctx) {
		present_gl(s, TRUE);
		return TRUE;
	}
	Picture p = vis_picture(V.vis);
	cairo_surface_t *im = cairo_image_surface_create_for_data((unsigned char *)p.px, CAIRO_FORMAT_RGB24, p.w, p.h, p.w * 4);
	cairo_save(cr);
	cairo_scale(cr, W / (p.w - 2 * CROP), H / (p.h - 2 * CROP));
	cairo_translate(cr, -CROP, -CROP);
	cairo_set_source_surface(cr, im, 0, 0);
	cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BILINEAR);
	cairo_pattern_set_extend(cairo_get_source(cr), CAIRO_EXTEND_PAD);
	cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
	cairo_paint(cr);
	cairo_restore(cr);
	cairo_surface_destroy(im);
	double a = card_alpha();
	if (a > 0) {
		cairo_set_source_surface(cr, V.card, floor(W * 0.035), floor(H - H * 0.045 - V.card_h));
		cairo_paint_with_alpha(cr, a);
	}
	return TRUE;
}

/* ---- Keeping time ---- */

static void sleep_clock(void)
{
	if (V.clock)
		g_source_set_ready_time(V.clock, -1);
	V.last = 0;
}

/* In a window under the compositor each frame is drawn twice, ours and then the desktop with it, and both wait for the graphics
 * chip: a 12-inch PowerBook manages twelve or so whatever the detail, half its processor idle, and its chip warms by 7 C in ten
 * seconds. Fifteen even ones from the start, then, and less detail. Over the whole screen, or with no compositor, it has the chip to itself. */
static gboolean in_company(void)
{
	return !V.win && front()->ctx && gdk_screen_is_composited(gdk_screen_get_default());
}

static gint64 frame_us(void)
{
	if (V.heat >= 2)
		return 83333;
	if (V.state != GOING && V.win)
		return 100000;          /* (slow and dim: ten a second are plenty) */
	if (!front()->ctx)
		return 60000;
	static const int pace[4] = {33333, 50000, 66667, 83333};
	int slow = in_company() ? 2 : !V.vis || effects[vis_effect(V.vis)].fps <= 20;
	return pace[MIN(3, MAX(slow, V.unhurried) + (V.blind != 0))];   /* (blind: 20 or 15 a second, not 30 or 20) */
}

/* The detail follows what a frame costs the processor: at most a third of the time there is for one */
static void keep_up(double ms, double gap_us)
{
	if (V.trace) {                  /* (every second, for the kit; the pace is left as it is) */
		double now = g_get_real_time() / 1e6;
		V.trace_frames++;
		if (now - V.trace_from >= 1) {
			g_printerr("trace %.2f %s %dx%d %s %.1f fps, shown in %.1f ms each, level %d, heat step %d\n", now, V.win ? "full" : "window",
				gtk_widget_get_allocated_width(front()->area), gtk_widget_get_allocated_height(front()->area), effects[vis_effect(V.vis)].id,
				V.trace_frames / (now - V.trace_from), V.trace_show / V.trace_frames, vis_level(V.vis), V.heat);
			V.trace_from = now;
			V.trace_frames = 0;
			V.trace_show = 0;
		}
	}
	const double room = frame_us() / 1000.0;
	V.cost += ms;
	V.late += gap_us > frame_us() * 1.5;
	V.all_cost += ms;
	V.all_frames++;
	if (++V.frames < 30)
		return;
	double each = V.cost / V.frames, rate = V.frames / ((g_get_monotonic_time() - V.since) / 1e6);
	int level = vis_level(V.vis);
	if (V.fixed_level < 0 && level > 1 && in_company())
		vis_set_level(V.vis, level = 1);
	gint64 t = g_get_monotonic_time();
	if (V.fixed_level < 0) {
		if ((each > room * 0.37 || (rate < 800 / room && each > room * 0.28)) && level > 0) {
			if (++V.over >= 2) {
				vis_set_level(V.vis, level - 1);
				V.calm_since = t;
				V.over = 0;
			}
		} else {
			V.over = 0;
			if (each > room * 0.20 || rate < 930 / room)
				V.calm_since = t;
			else if (level < (in_company() ? 1 : 3) && !V.heat && t - V.calm_since > 12 * G_USEC_PER_SEC) {
				vis_set_level(V.vis, level + 1);
				V.calm_since = t;
			}
		}
	}
	/* Late though the processor has time to spare: the graphics card, or the compositor drawing it all again.
	 * Less detail wouldn't help; an even, slower pace looks better than an uneven one, and runs cooler. */
	if (!V.trace && front()->ctx && rate < (in_company() ? 900 : 800) / room && frame_us() < 80000 && each < room * 0.45) {
		if (++V.behind >= 2) {
			V.unhurried = MAX(V.unhurried, in_company() ? 2 : effects[vis_effect(V.vis)].fps <= 20) + 1;
			V.behind = 0;
			V.calm_since = t;
		}
	} else {
		V.behind = 0;
	}
	V.frames = 0;
	V.cost = 0;
	V.since = t;
}

static void report(FILE *f, double wall)
{
	int64_t heard = 0;
	tap_heard(0, &heard);
	fprintf(f, "%-16s level %d  %5.1f frames a second  %5.1f ms each on the processor (%.0f%% of it; all of Music %.0f%%)  %d late  %d left out for the music  held for flashing %d  %s, sound %.2f s ready, heard %.3f at %.3f\n",
		effects[vis_effect(V.vis)].name, vis_level(V.vis), V.all_frames / wall, V.all_cost / MAX(1, V.all_frames), V.all_cost / wall / 10, (whole_ms() - V.all_process) / wall / 10, V.late, V.spared, vis_limited(V.vis),
		V.win ? "full screen" : "in the window", tap_ready() / 1e9, heard / 1e9, g_get_real_time() / 1e6);
	fflush(f);
	V.all_cost = V.all_frames = V.late = V.spared = 0;
	V.all_since = g_get_monotonic_time();
	V.all_process = whole_ms();
}

static void stop_measuring(const char *why)
{
	printf("stopped: %s\n", why);
	fflush(stdout);
	V.measure = 0;
	visual_set_full(FALSE);
	g_application_quit(g_application_get_default());
}

/* The plan: "full:undertow,window:silk..."; before each, a wait on a still screen until the Mac is at 63 C or less (or
 * for 90 s). True: it is waiting, draw nothing. */
static gboolean measure_step(double t)
{
	Window w;
	int x, y, a;
	unsigned m;
	XQueryPointer(V.dpy, DefaultRootWindow(V.dpy), &w, &w, &x, &y, &a, &a, &m);
	if (V.measure_from && (abs(x - V.pointer_x) + abs(y - V.pointer_y) > 2 || (m & (Button1Mask | Button2Mask | Button3Mask)))) {
		stop_measuring("somebody is using the Mac");
		return TRUE;
	}
	V.pointer_x = x;
	V.pointer_y = y;
	if (!V.measure_from) {
		V.plan = g_strsplit(g_getenv("G4_VISUAL_PLAN") ? g_getenv("G4_VISUAL_PLAN") : "full:undertow", ",", -1);
		V.measure_from = t;
		V.cooling = TRUE;
	}
	const char *now = V.plan[V.measure_at];
	if (V.cooling) {
		int c = heat_now();
		if (c > 63 && t - V.measure_from < (g_getenv("G4_VISUAL_COOL") ? atoi(g_getenv("G4_VISUAL_COOL")) : 90))
			return TRUE;
		gboolean full = g_str_has_prefix(now, "full:");
		for (int i = 0; i < n_effects; i++)
			if (g_str_has_suffix(now, effects[i].id))
				vis_show_effect(V.vis, i);
		vis_lock_effect(V.vis, true);
		V.cooling = FALSE;
		V.measure_from = t;
		V.measure_warm = c;
		visual_set_full(full);
		V.unhurried = 0;
		V.all_cost = V.all_frames = V.late = V.spared = 0;
		V.all_since = g_get_monotonic_time();
		V.all_process = whole_ms();
		return FALSE;
	}
	if (t - V.measure_from < V.measure)
		return FALSE;
	printf("%s  from %d C to %d C, %d frames a second at most, heat step %d: ", now, V.measure_warm, heat_now(), (int)(1000000 / frame_us()), V.heat);
	report(stdout, (g_get_monotonic_time() - V.all_since) / 1e6);
	V.measure_from = t;
	V.cooling = TRUE;
	if (!V.plan[++V.measure_at])
		stop_measuring("all done");
	return TRUE;
}

/* Every ten seconds: the Mac's warmth, and what follows from it. A visualiser is left on for a whole album. */
static void keep_cool(double t)
{
	if (t - V.heat_read < 9.5 || !g_strcmp0(g_getenv("G4_VISUAL_HEAT"), "0"))
		return;
	V.heat_read = t;
	V.warm = heat_now();
	int was = V.heat;
	int step = heat_step(was, heat_felt());
	V.blind = heat_blind();
	V.heat = V.blind ? MAX(step, 1) : step; /* (what we can't measure, we spare from the start) */
	if (V.heat == was)
		return;
	if (V.debug)
		g_printerr("music: the visualiser at %d C: %s\n", V.warm, (const char *[]){"as usual", "less detail", "fewer frames", "resting"}[V.heat]);
	if (V.heat > was && V.fixed_level < 0)
		vis_set_level(V.vis, MAX(0, MIN(vis_level(V.vis) - 1, 2 - V.heat)));
	if ((V.heat == 3) != V.resting) {
		V.resting = V.heat == 3;
		vis_set_playing(V.vis, V.playing && !V.resting);
	}
	V.calm_since = g_get_monotonic_time();
}

/* Going, or why not. Then the song's name stays, with a word for it; and in full screen, where there is nothing else to see,
 * the picture goes on, dim and slow, for a minute. It is never left dark with no word. */
static void look_at_state(void)
{
	int is = V.playing ? (V.resting ? RESTING : GOING) : V.ended ? ENDED : PAUSED;
	double now = now_s();
	if (is != (int)V.state) {
		if (is == GOING)
			V.card_from = now - V.card_for + 1.6;
		else
			V.card_due = TRUE;
		V.state = is;
		V.state_from = now;
		if (V.debug)
			g_printerr("music: the visualiser: %s\n", (const char *[]){"going", "paused", "the list has ended", "resting"}[is]);
	} else if (is != GOING && !V.card_due && (!V.card_song || !V.card) && card_alpha() <= 0) {
		V.card_due = TRUE;      /* (after a word about something else) */
	}
	V.went |= is == GOING;
	vis_set_idling(V.vis, V.win && !V.resting && (is == PAUSED || is == ENDED) && now - V.state_from < 60);
}

/* Full screen's controls and the pointer: there while someone moves it or presses a key, and for three seconds after */
static void look_at_bar(double now)
{
	if (V.pointer_hidden || now - V.moved < 3)
		return;
	GdkWindow *w = gtk_widget_get_window(V.win);
	int y = -1;
	gdk_window_get_device_position(w, gdk_seat_get_pointer(gdk_display_get_default_seat(gdk_display_get_default())), NULL, &y, NULL);
	if (V.bar && gtk_widget_get_visible(V.bar) && y >= 0 && y < gtk_widget_get_allocated_height(V.bar))
		return;                         /* (it's on them) */
	V.pointer_hidden = TRUE;
	gdk_window_set_cursor(w, V.blank);
	if (V.bar)
		gtk_widget_hide(V.bar);
}

/* A property of the root window, at most LONGS of its words (NULL: it has none); XFree() it */
static guchar *root_says(Display *x, const char *name, Atom type, long longs, gulong *n)
{
	Atom t = None;
	int format = 0;
	gulong left = 0;
	guchar *d = NULL;
	*n = 0;
	if (XGetWindowProperty(x, GDK_ROOT_WINDOW(), gdk_x11_get_xatom_by_name(name), 0, longs, False, type, &t, &format, n, &left, &d) == Success &&
	    d && *n)
		return d;
	if (d)
		XFree(d);
	return NULL;
}

/* Is it on another desktop, under the lock or the screen saver, or under a window that hides all of it? (The window manager
 * leaves windows of other desktops mapped, and GTK is told of none of these.) */
static gboolean nobody_sees(Stage *s)
{
	GdkDisplay *d = gtk_widget_get_display(s->area);
	GdkWindow *area = gtk_widget_get_window(s->area), *top = gdk_window_get_toplevel(area);
	Display *x = GDK_DISPLAY_XDISPLAY(d);
	gulong n = 0;
	gboolean no = FALSE, above = FALSE;
	gdk_x11_display_error_trap_push(d);     /* (any of those windows may go meanwhile) */
	guint32 on = gdk_x11_window_get_desktop(top);
	if (on != G_MAXUINT32 && on != gdk_x11_screen_get_current_desktop(gdk_window_get_screen(top)))
		no = TRUE;
	guchar *lock = no ? NULL : root_says(x, "_G4_LOCK_STATE", XA_STRING, 4, &n);
	if (lock && strcmp((const char *)lock, "unlocked"))
		no = TRUE;
	Window *w = no ? NULL : (Window *)(void *)root_says(x, "_NET_CLIENT_LIST_STACKING", XA_WINDOW, 1024, &n);
	int k = gdk_window_get_scale_factor(area), ax = 0, ay = 0;
	gdk_window_get_origin(area, &ax, &ay);
	for (gulong i = 0; w && i < n && !no; i++) {     /* (the lowest first) */
		XWindowAttributes a;
		Window child;
		int wx, wy;
		if (w[i] == GDK_WINDOW_XID(top))
			above = TRUE;
		else if (above && XGetWindowAttributes(x, w[i], &a) && a.map_state == IsViewable &&
			 XTranslateCoordinates(x, w[i], a.root, 0, 0, &wx, &wy, &child))
			no = wx <= ax * k && wy <= ay * k && wx + a.width >= (ax + gdk_window_get_width(area)) * k &&
			     wy + a.height >= (ay + gdk_window_get_height(area)) * k;
	}
	if (lock)
		XFree(lock);
	if (w)
		XFree(w);
	gdk_x11_display_error_trap_pop_ignored(d);
	return no;
}

static gboolean on_clock(gpointer u)
{
	(void)u;
	Stage *s = front();
	gint64 t = g_get_monotonic_time();
	if (!V.shown || V.hidden || !s->live || !gtk_widget_get_mapped(s->area)) {
		sleep_clock();
		return G_SOURCE_CONTINUE;
	}
	/* Nobody there to see it: once a second, whether there is. (Once the music has stopped it settles, and rests anyway.) */
	if (t - V.looked > (V.unseen ? G_USEC_PER_SEC * 9 / 10 : 2 * G_USEC_PER_SEC)) {
		gboolean was = V.unseen;
		V.looked = t;
		V.unseen = !V.measure && nobody_sees(s);
		if (V.debug && V.unseen != was)
			g_printerr("music: the visualiser: %s\n", V.unseen ? "nobody sees it" : "somebody sees it");
	}
	if (V.unseen && V.playing) {
		V.last = 0;
		V.waiting = TRUE;
		g_source_set_ready_time(V.clock, t + G_USEC_PER_SEC);
		return G_SOURCE_CONTINUE;
	}
	/* The decoder first */
	int64_t ready = V.playing ? tap_ready() : -1;
	if (ready >= 0 && ready < 250000000) {
		if (++V.short_of == 20 && V.fixed_level < 0 && vis_level(V.vis) > 0)
			vis_set_level(V.vis, vis_level(V.vis) - 1);
		if ((V.skipped = !V.skipped)) {
			V.spared++;
			g_source_set_ready_time(V.clock, t + frame_us());
			V.due = t + frame_us();
			return G_SOURCE_CONTINUE;
		}
	} else {
		V.short_of = 0;
	}
	if (V.measure > 0 && measure_step(t / 1e6)) {
		V.last = 0;
		if (V.measure > 0)
			g_source_set_ready_time(V.clock, t + 2 * G_USEC_PER_SEC);
		return G_SOURCE_CONTINUE;
	}
	s = front();                    /* (the measuring may have changed it) */
	if (!gtk_widget_get_mapped(s->area)) {
		g_source_set_ready_time(V.clock, t + 50000);
		return G_SOURCE_CONTINUE;
	}
	V.waiting = FALSE;
	keep_cool(t / 1e6);
	look_at_state();
	/* The list has ended: the desktop back, unless someone is there */
	if (V.win && V.state == ENDED && V.went && !V.measure && now_s() - MAX(V.state_from, V.moved) > 10) {
		visual_set_full(FALSE);
		return G_SOURCE_CONTINUE;
	}
	double c0 = cpu_ms();
	float dt = V.last ? (float)((t - V.last) / 1e6) : 1 / 30.0f;
	gint64 gap = V.last ? t - V.last : 0;
	V.last = t;
	vis_set_shape(V.vis, gtk_widget_get_allocated_width(s->area), gtk_widget_get_allocated_height(s->area));
	vis_set_sharp(V.vis, s->ctx != NULL);
	int64_t ns;
	if (V.playing && !V.resting && tap_ring() && tap_heard(AHEAD, &ns))
		listener_hear(V.ear, tap_ring(), ns, dt, &V.heard);
	else if (V.win && !V.resting)
		listener_idle(&V.heard, dt, t / 1e6);
	else
		listener_quiet(&V.heard, dt);
	gboolean more = vis_frame(V.vis, &V.heard, dt);
	if (V.card_due && gtk_widget_get_allocated_height(s->area) > 1)
		card_song();
	if (V.card_bare && V.all_frames % 8 == 0)
		card_look_again();
	double solid = card_alpha();
	gboolean card = V.state != GOING && V.card_song ? solid < 1 || V.card_drawn != V.card_no : solid > 0;
	V.card_drawn = V.card_no;
	/* (A still picture over the whole screen is shown again now and then: were it ever lost there, nothing would bring it back.) */
	gboolean again = V.win && V.state != GOING && now_s() - V.shown_at > 1.5;
	if (more || card || again) {
		V.shown_at = now_s();
		if (s->ctx) {
			double from = now_s();
			present_gl(s, TRUE);
			V.trace_show += (now_s() - from) * 1000;
		} else {
			/* (drawn now, so its cost is counted with the frame's) */
			gtk_widget_queue_draw(s->area);
			G_GNUC_BEGIN_IGNORE_DEPRECATIONS
			gdk_window_process_updates(gtk_widget_get_window(s->area), FALSE);
			G_GNUC_END_IGNORE_DEPRECATIONS
		}
	}
	double wall = now_s();
	if (V.win) {
		look_at_bar(wall);
		/* The screen stays awake while music plays over all of it, and only then (not if the lock has just come) */
		if (V.playing && !V.resting && !V.measure && wall - V.kept_awake > 25 && !nobody_sees(s)) {
			V.kept_awake = wall;
			XResetScreenSaver(V.dpy);
			XFlush(V.dpy);
		}
	}
	if (V.state == GOING)
		keep_up(cpu_ms() - c0, (double)gap);
	if (!V.measure && V.debug && wall - V.all_since / 1e6 >= 5)
		report(stderr, wall - V.all_since / 1e6);
	if (!more && !card && !V.measure) {
		V.last = 0;
		if (V.win) {
			V.waiting = TRUE;
			g_source_set_ready_time(V.clock, g_get_monotonic_time() + 2 * G_USEC_PER_SEC);
			return G_SOURCE_CONTINUE;
		}
		if (V.resting && V.playing) {   /* only to see whether it has cooled */
			V.waiting = TRUE;
			g_source_set_ready_time(V.clock, g_get_monotonic_time() + 10 * G_USEC_PER_SEC);
			return G_SOURCE_CONTINUE;
		}
		if (V.debug)
			g_printerr("music: the visualiser rests\n");
		sleep_clock();
		return G_SOURCE_CONTINUE;
	}
	t = g_get_monotonic_time();
	V.due += frame_us();
	if (V.due < t - frame_us() || V.due > t + 2 * frame_us())
		V.due = t + 1000;               /* behind: not all at once to catch up */
	else if (V.due < t + 1000)
		V.due = t + 1000;               /* (and always a moment for everything else) */
	g_source_set_ready_time(V.clock, V.due);
	return G_SOURCE_CONTINUE;
}

static gboolean clock_dispatch(GSource *s, GSourceFunc f, gpointer u) { (void)s; return f(u); }
static GSourceFuncs clock_funcs = {.dispatch = clock_dispatch};

static void wake(void)
{
	if (!V.vis || !V.shown)
		return;
	if (!V.clock) {
		V.clock = g_source_new(&clock_funcs, sizeof(GSource));
		g_source_set_priority(V.clock, G_PRIORITY_HIGH_IDLE + 15);      /* after keys, clicks and layout */
		g_source_set_callback(V.clock, on_clock, NULL, NULL);
		g_source_set_name(V.clock, "visualiser");
		g_source_set_ready_time(V.clock, -1);
		g_source_attach(V.clock, NULL);
	}
	if (g_source_get_ready_time(V.clock) < 0 || V.waiting) {
		V.waiting = FALSE;
		V.due = V.since = g_get_monotonic_time();
		V.frames = 0;
		V.cost = 0;
		V.calm_since = V.since;
		g_source_set_ready_time(V.clock, V.due);
	}
}

static gboolean calm(void) { return g_key_file_get_boolean(V.host.settings, "Visualiser", "calm", NULL); }
static gboolean asked(void) { return V.measure > 0 || g_key_file_has_key(V.host.settings, "Visualiser", "calm", NULL); }
static gboolean begin(void);
static gboolean ask_first(gpointer u);

/* Listening only while there is someone to see it */
static void shown_changed(void)
{
	gboolean shown = V.page.area && (gtk_widget_get_mapped(V.page.area) || V.win);
	if (shown == V.shown)
		return;
	V.shown = shown && begin();
	if (V.shown) {
		tap_open();
		V.all_since = g_get_monotonic_time();
		V.all_process = whole_ms();
		V.card_due = TRUE;
		if (!asked())
			g_idle_add(ask_first, NULL);
		wake();
	} else {
		tap_close();
		sleep_clock();
	}
}

/* ---- Keys, the menu ---- */

static void say(const char *what)
{
	if (front()->live)
		card_make(what, NULL, NULL, 2.2);
}

static void say_effect(void)
{
	g_autofree char *s = vis_locked(V.vis) ? g_strdup_printf(_("%s  ·  kept"), _(effects[vis_effect(V.vis)].name)) : g_strdup(_(effects[vis_effect(V.vis)].name));
	say(s);
}

static void remember(void)
{
	g_key_file_set_boolean(V.host.settings, "Visualiser", "keep", vis_locked(V.vis));
	g_key_file_set_string(V.host.settings, "Visualiser", "effect", effects[vis_effect(V.vis)].id);
	if (V.host.save)
		V.host.save();
}


static void step(int by)
{
	vis_step_effect(V.vis, by);
	say_effect();
	remember();
	wake();
}

static void toggle_keep(void)
{
	vis_lock_effect(V.vis, !vis_locked(V.vis));
	g_autofree char *s = vis_locked(V.vis) ? g_strdup_printf(_("Keeping %s"), _(effects[vis_effect(V.vis)].name)) : g_strdup(_("Changing with the music"));
	say(s);
	remember();
	wake();
}

static void toggle_calm(void)
{
	gboolean on = !calm();
	g_key_file_set_boolean(V.host.settings, "Visualiser", "calm", on);
	vis_set_calm(V.vis, on);
	say(on ? _("Calmer") : _("Lively"));
	remember();
	wake();
}

/* The first time only: some people are sensitive to flashing, or to things that move fast */
static void on_answer(GtkDialog *d, int r, gpointer u)
{
	(void)u;
	gtk_widget_destroy(GTK_WIDGET(d));
	if (r != GTK_RESPONSE_NO && r != GTK_RESPONSE_YES)
		return;                         /* (closed: calm for now, and asked again another time) */
	g_key_file_set_boolean(V.host.settings, "Visualiser", "calm", r == GTK_RESPONSE_YES);
	if (V.vis)
		vis_set_calm(V.vis, r == GTK_RESPONSE_YES);
	if (V.host.save)
		V.host.save();
	wake();
}

static gboolean ask_first(gpointer u)
{
	(void)u;
	static GtkWidget *d;
	if (d || !V.shown || asked())
		return G_SOURCE_REMOVE;
	GtkWidget *top = V.win ? V.win : gtk_widget_get_toplevel(V.page.area);
	d = gtk_message_dialog_new(GTK_WINDOW(top), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, GTK_MESSAGE_OTHER, GTK_BUTTONS_NONE,
				   "%s", _("How lively should the visualiser be?"));
	gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s",
		_("Its light and colour move with the music. If you are sensitive to flashing or fast movement, choose Calmer. Press C at any time to change."));
	gtk_dialog_add_buttons(GTK_DIALOG(d), _("Lively"), GTK_RESPONSE_NO, _("Calmer"), GTK_RESPONSE_YES, NULL);
	gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_YES);
	gtk_style_context_add_class(gtk_widget_get_style_context(d), "g4-sheet");
	g_signal_connect(d, "response", G_CALLBACK(on_answer), NULL);
	g_signal_connect(d, "destroy", G_CALLBACK(gtk_widget_destroyed), &d);
	gtk_widget_show_all(d);
	return G_SOURCE_REMOVE;
}

static void leave(void)
{
	visual_set_full(FALSE);
	if (V.host.left)
		V.host.left();
}

static void pointer_back(void);

static gboolean on_key(GtkWidget *w, GdkEventKey *e, gpointer u)
{
	(void)u;
	if (V.measure > 0) {
		stop_measuring("a key was pressed");
		return TRUE;
	}
	if (V.win && e->keyval != GDK_KEY_Escape)
		pointer_back();                 /* (whatever the key: how to get out is there to read) */
	guint mods = e->state & gtk_accelerator_get_default_mod_mask();
	if (mods == GDK_CONTROL_MASK || mods == GDK_SUPER_MASK || mods == GDK_META_MASK) {
		if (!V.win)
			return FALSE;           /* (Music's window sees to its own) */
		if (e->keyval == GDK_KEY_t || e->keyval == GDK_KEY_T) {
			leave();
			return TRUE;
		}
		/* The songs and the volume; the rest needs Music's window */
		if (e->keyval == GDK_KEY_q || e->keyval == GDK_KEY_w)
			visual_set_full(FALSE);
		else if (e->keyval != GDK_KEY_Left && e->keyval != GDK_KEY_Right && e->keyval != GDK_KEY_Up && e->keyval != GDK_KEY_Down &&
			 e->keyval != GDK_KEY_s && e->keyval != GDK_KEY_r)
			return TRUE;
		return V.host.key ? V.host.key(w, e, NULL) : FALSE;
	}
	if (mods & ~GDK_SHIFT_MASK)
		return FALSE;
	switch (e->keyval) {
	case GDK_KEY_Right: step(1); return TRUE;
	case GDK_KEY_Left: step(-1); return TRUE;
	case GDK_KEY_l: case GDK_KEY_L: toggle_keep(); return TRUE;
	case GDK_KEY_c: case GDK_KEY_C: toggle_calm(); return TRUE;
	case GDK_KEY_f: case GDK_KEY_F: case GDK_KEY_F11: visual_set_full(!V.win); return TRUE;
	case GDK_KEY_i: case GDK_KEY_I: V.card_due = TRUE; wake(); return TRUE;
	case GDK_KEY_Escape:
		if (V.win)
			visual_set_full(FALSE);
		else
			leave();
		return TRUE;
	case GDK_KEY_space:
		return V.win && V.host.key ? V.host.key(w, e, NULL) : FALSE;
	default: return V.win != NULL;
	}
}

static void on_pick(GtkMenuItem *i, gpointer which)
{
	if (GTK_IS_CHECK_MENU_ITEM(i) && !gtk_check_menu_item_get_active(GTK_CHECK_MENU_ITEM(i)))
		return;
	vis_show_effect(V.vis, GPOINTER_TO_INT(which));
	say_effect();
	remember();
	wake();
}
static void on_keep(GtkMenuItem *i, gpointer u) { (void)i; (void)u; toggle_keep(); }
static void on_calm(GtkMenuItem *i, gpointer u) { (void)i; (void)u; toggle_calm(); }
static void on_full(GtkMenuItem *i, gpointer u) { (void)i; (void)u; visual_set_full(!V.win); }

static void popup(GdkEvent *e)
{
	GtkWidget *m = gtk_menu_new(), *i;
	GSList *group = NULL;
	for (int k = 0; k < n_effects; k++) {
		i = gtk_radio_menu_item_new_with_label(group, _(effects[k].name));
		group = gtk_radio_menu_item_get_group(GTK_RADIO_MENU_ITEM(i));
		gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(i), k == vis_effect(V.vis));
		g_signal_connect(i, "activate", G_CALLBACK(on_pick), GINT_TO_POINTER(k));
		gtk_menu_shell_append(GTK_MENU_SHELL(m), i);
	}
	gtk_menu_shell_append(GTK_MENU_SHELL(m), gtk_separator_menu_item_new());
	i = gtk_check_menu_item_new_with_label(_("Keep This One"));
	gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(i), vis_locked(V.vis));
	g_signal_connect(i, "activate", G_CALLBACK(on_keep), NULL);
	gtk_menu_shell_append(GTK_MENU_SHELL(m), i);
	i = gtk_check_menu_item_new_with_label(_("Calmer"));
	gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(i), calm());
	g_signal_connect(i, "activate", G_CALLBACK(on_calm), NULL);
	gtk_menu_shell_append(GTK_MENU_SHELL(m), i);
	i = gtk_check_menu_item_new_with_label(_("Full Screen"));
	gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(i), V.win != NULL);
	g_signal_connect(i, "activate", G_CALLBACK(on_full), NULL);
	gtk_menu_shell_append(GTK_MENU_SHELL(m), i);
	gtk_menu_attach_to_widget(GTK_MENU(m), front()->area, NULL);
	g_signal_connect(m, "selection-done", G_CALLBACK(gtk_widget_destroy), NULL);
	gtk_widget_show_all(m);
	gtk_menu_popup_at_pointer(GTK_MENU(m), e);
}

static void pointer_back(void)
{
	V.moved = now_s();
	if (V.pointer_hidden && V.win) {
		gdk_window_set_cursor(gtk_widget_get_window(V.win), NULL);
		if (V.bar)
			gtk_widget_show(V.bar);
	}
	V.pointer_hidden = FALSE;
	if (V.win)
		wake();
}

static gboolean on_press(GtkWidget *w, GdkEventButton *e, gpointer u)
{
	(void)u;
	pointer_back();
	if (e->type == GDK_2BUTTON_PRESS && e->button == 1)
		visual_set_full(!V.win);
	else if (e->type == GDK_BUTTON_PRESS && e->button == 3)
		popup((GdkEvent *)e);
	else if (e->type == GDK_BUTTON_PRESS && !V.win)
		gtk_widget_grab_focus(w);
	return TRUE;
}

static gboolean on_motion(GtkWidget *w, GdkEventMotion *e, gpointer u)
{
	(void)w; (void)u;
	static double x, y;
	if (fabs(e->x_root - x) + fabs(e->y_root - y) > 3)      /* (not the window opening under a still pointer) */
		pointer_back();
	x = e->x_root;
	y = e->y_root;
	return FALSE;
}

/* ---- The widgets ---- */

static void on_map(GtkWidget *w, gpointer u) { (void)w; (void)u; shown_changed(); wake(); }
static gboolean later_shown(gpointer u) { (void)u; shown_changed(); return G_SOURCE_REMOVE; }
static void on_unmap(GtkWidget *w, gpointer u) { (void)w; (void)u; g_idle_add(later_shown, NULL); }

static GtkWidget *area_new(Stage *s)
{
	plan_gl();
	GtkWidget *a = s->area = gtk_drawing_area_new();
	if (V.gl) {
		gtk_widget_set_visual(a, V.gv);
		gtk_widget_set_app_paintable(a, TRUE);
		G_GNUC_BEGIN_IGNORE_DEPRECATIONS
		gtk_widget_set_double_buffered(a, FALSE);
		G_GNUC_END_IGNORE_DEPRECATIONS
	}
	gtk_widget_set_has_window(a, TRUE);
	gtk_widget_set_can_focus(a, TRUE);
	gtk_widget_add_events(a, GDK_BUTTON_PRESS_MASK | GDK_POINTER_MOTION_MASK | GDK_KEY_PRESS_MASK);
	g_signal_connect(a, "realize", G_CALLBACK(on_realize), s);
	g_signal_connect(a, "unrealize", G_CALLBACK(on_unrealize), s);
	g_signal_connect(a, "draw", G_CALLBACK(on_draw), s);
	g_signal_connect(a, "map", G_CALLBACK(on_map), NULL);
	g_signal_connect(a, "unmap", G_CALLBACK(on_unmap), NULL);
	g_signal_connect(a, "button-press-event", G_CALLBACK(on_press), NULL);
	g_signal_connect(a, "motion-notify-event", G_CALLBACK(on_motion), NULL);
	return a;
}

static gboolean on_window_state(GtkWidget *w, GdkEventWindowState *e, gpointer u)
{
	(void)w; (void)u;
	V.hidden = !V.win && (e->new_window_state & (GDK_WINDOW_STATE_ICONIFIED | GDK_WINDOW_STATE_WITHDRAWN)) != 0;
	if (!V.hidden)
		wake();
	return FALSE;
}

static void on_hierarchy(GtkWidget *w, GtkWidget *before, gpointer u)
{
	(void)before; (void)u;
	GtkWidget *top = gtk_widget_get_toplevel(w);
	if (GTK_IS_WINDOW(top) && !g_object_get_data(G_OBJECT(top), "visualiser")) {
		g_object_set_data(G_OBJECT(top), "visualiser", w);
		g_signal_connect(top, "window-state-event", G_CALLBACK(on_window_state), NULL);
	}
}

static void on_page_gone(GtkWidget *w, gpointer u)
{
	(void)w; (void)u;
	visual_set_full(FALSE);
	V.page.area = NULL;
	V.shown = FALSE;
	tap_close();
	if (V.clock) {
		g_source_destroy(V.clock);
		g_source_unref(V.clock);
		V.clock = NULL;
	}
}

void visual_prepare(GstElement *playbin)
{
	tap_prepare(playbin);
}

static gboolean start_measuring(gpointer u)
{
	(void)u;
	g_action_group_change_action_state(G_ACTION_GROUP(g_application_get_default()), "visualiser", g_variant_new_boolean(TRUE));
	return G_SOURCE_REMOVE;
}

GtkWidget *visual_new(const VisualHost *host)
{
	V.host = *host;
	V.debug = g_getenv("G4_MUSIC_DEBUG") != NULL;
	V.fixed_level = g_getenv("G4_VISUAL_LEVEL") ? atoi(g_getenv("G4_VISUAL_LEVEL")) : -1;
	V.trace = g_getenv("G4_VISUAL_TRACE") != NULL;
	V.measure = g_getenv("G4_VISUAL_MEASURE") ? g_ascii_strtod(g_getenv("G4_VISUAL_MEASURE"), NULL) : 0;
	if (V.measure > 0)
		g_timeout_add_seconds(10, start_measuring, NULL);       /* (the song has begun by then) */
	GtkWidget *a = area_new(&V.page);
	g_signal_connect(a, "key-press-event", G_CALLBACK(on_key), NULL);
	g_signal_connect(a, "hierarchy-changed", G_CALLBACK(on_hierarchy), NULL);
	g_signal_connect(a, "destroy", G_CALLBACK(on_page_gone), NULL);
	return a;
}

/* Its memory (6 MB) is taken when it's first shown */
static gboolean begin(void)
{
	if (V.vis)
		return TRUE;
	V.vis = vis_new((uint32_t)g_get_real_time());
	V.ear = listener_new();
	if (!V.vis || !V.ear)
		return FALSE;
	vis_set_calm(V.vis, calm() || !asked());
	vis_set_playing(V.vis, V.playing && !V.resting);
	if (V.fixed_level >= 0)
		vis_set_level(V.vis, V.fixed_level);
	g_autofree char *id = g_strdup(g_getenv("G4_VISUAL_EFFECT"));
	gboolean keep = id || g_key_file_get_boolean(V.host.settings, "Visualiser", "keep", NULL);
	if (!id && keep)
		id = g_key_file_get_string(V.host.settings, "Visualiser", "effect", NULL);
	for (int i = 0; id && i < n_effects; i++)
		if (!strcmp(effects[i].id, id))
			vis_show_effect(V.vis, i);
	vis_lock_effect(V.vis, keep);
	return TRUE;
}

static void on_leave_full(GtkWidget *b, gpointer u) { (void)b; (void)u; visual_set_full(FALSE); }

/* Along the top: Music's buttons, and the way out. Shown as full screen begins, too. */
static GtkWidget *bar_new(void)
{
	GtkWidget *all = gtk_event_box_new(), *b = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12), *l = gtk_label_new(_("Escape: leave full screen"));
	GtkWidget *out = gtk_button_new_with_label(_("Leave Full Screen"));
	gtk_style_context_add_class(gtk_widget_get_style_context(all), "background");
	gtk_container_set_border_width(GTK_CONTAINER(b), 8);
	gtk_widget_set_can_focus(out, FALSE);
	g_signal_connect(out, "clicked", G_CALLBACK(on_leave_full), NULL);
	if (V.host.controls)
		gtk_box_pack_start(GTK_BOX(b), V.host.controls(), FALSE, FALSE, 0);
	gtk_box_pack_end(GTK_BOX(b), out, FALSE, FALSE, 0);
	gtk_box_pack_end(GTK_BOX(b), l, FALSE, FALSE, 0);
	gtk_container_add(GTK_CONTAINER(all), b);
	gtk_widget_set_valign(all, GTK_ALIGN_START);
	g_signal_connect(all, "destroy", G_CALLBACK(gtk_widget_destroyed), &V.bar);
	return all;
}

gboolean visual_is_full(void) { return V.win != NULL; }

static gboolean on_full_delete(GtkWidget *w, GdkEvent *e, gpointer u)
{
	(void)w; (void)e; (void)u;
	visual_set_full(FALSE);
	return TRUE;
}

void visual_set_full(gboolean on)
{
	if (on == (V.win != NULL) || (on && !V.page.area))
		return;
	V.unhurried = 0;            /* (over the whole screen the compositor stands aside: try again) */
	V.behind = 0;
	if (!on) {
		GtkWidget *w = V.win;
		V.win = NULL;
		gtk_widget_destroy(w);
		V.full.area = NULL;
		if (V.page.area)
			gtk_widget_grab_focus(V.page.area);
		shown_changed();
		if (V.vis && V.shown && V.page.live) {
			V.card_from = 0;        /* (made for the other size) */
			V.card_song = FALSE;
		}
		wake();
		return;
	}
	GtkWidget *w = gtk_window_new(GTK_WINDOW_TOPLEVEL), *top = gtk_widget_get_toplevel(V.page.area);
	gtk_window_set_title(GTK_WINDOW(w), _("Visualiser"));
	gtk_window_set_decorated(GTK_WINDOW(w), FALSE);
	if (GTK_IS_WINDOW(top)) {
		gtk_window_set_transient_for(GTK_WINDOW(w), GTK_WINDOW(top));
	}
	V.win = w;
	V.hidden = FALSE;
	if (!V.blank)
		V.blank = gdk_cursor_new_for_display(gdk_display_get_default(), GDK_BLANK_CURSOR);
	V.moved = now_s();
	V.kept_awake = 0;
	V.pointer_hidden = FALSE;
	V.went = V.playing;
	V.state_from = V.moved;
	GtkWidget *over = gtk_overlay_new();
	gtk_container_add(GTK_CONTAINER(over), area_new(&V.full));
	gtk_overlay_add_overlay(GTK_OVERLAY(over), V.bar = bar_new());
	gtk_container_add(GTK_CONTAINER(w), over);
	g_signal_connect(w, "key-press-event", G_CALLBACK(on_key), NULL);
	g_signal_connect(w, "delete-event", G_CALLBACK(on_full_delete), NULL);
	GdkScreen *sc = gdk_screen_get_default();
	G_GNUC_BEGIN_IGNORE_DEPRECATIONS
	gtk_window_set_default_size(GTK_WINDOW(w), gdk_screen_get_width(sc), gdk_screen_get_height(sc));
	G_GNUC_END_IGNORE_DEPRECATIONS
	gtk_window_fullscreen(GTK_WINDOW(w));
	gtk_widget_show_all(w);
	gtk_window_present(GTK_WINDOW(w));
	V.card_due |= card_alpha() > 0; /* (made again for this size) */
	V.card_from = 0;
	shown_changed();
	wake();
}

void visual_playing(gboolean playing)
{
	V.playing = playing;
	if (playing && V.ended) {
		V.ended = NULL;
		V.card_due = TRUE;      /* (the same song again: its name, too) */
	}
	if (V.vis)
		vis_set_playing(V.vis, playing && !V.resting);
	wake();
}

void visual_ended(const char *word)
{
	V.ended = word;
	wake();
}

void visual_song(const char *title, const char *artist)
{
	if (!title && !artist)
		return;                         /* (the last one's name stays for "Finished") */
	if (!g_strcmp0(title, V.title) && !g_strcmp0(artist, V.artist))
		return;
	g_free(V.title);
	g_free(V.artist);
	if (V.art)
		cairo_surface_destroy(V.art);
	V.art = NULL;
	V.title = g_strdup(title && *title ? title : NULL);
	V.artist = g_strdup(artist && *artist ? artist : NULL);
	if (V.vis && (V.title || V.artist))
		vis_new_track(V.vis);
	V.card_due = TRUE;
	wake();
}
