/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Camera's window: the picture, with everything else in one bar under it: the last thing
 * taken, Photo or Video, the shutter, the countdown, the mirror and the effects. The
 * camera is on only while its picture can be seen (or a video is being made): put in the
 * Dock, or on another desktop, the window lets it go. It never goes on behind the lock screen,
 * where the menu bar's sign can't be seen either. While it's on, the top row says so. */
#include "camera.h"
#define G4MENU_OWN_KEYS         /* (on_key reads them: Command or Control) */
#include "g4menu.h"
#include "g4glass.h"
#include "g4frame.h"

#include <X11/Xmd.h>
#include <X11/extensions/dpms.h>
#include <glib-unix.h>
#include <glib/gstdio.h>
#include <malloc.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <unistd.h>

#define TOP_ROW 40
#define VIDEO_MAX (10 * 60)     /* a video's longest, in seconds: about 700 MB */
#define ROOM_START (150 << 20)  /* bytes free to begin a video, and to go on with one */
#define ROOM_STOP (50 << 20)

static struct {
	GtkApplication *app;
	GtkWindow *win;
	GtkWidget *view, *stack, *none_title, *none_text, *try_again, *title, *pick, *sign, *on_photo, *on_video,
		  *shutter, *last, *b_timer, *b_mirror, *b_fx, *timer_label;
	GPtrArray *cams;
	char *cam;                      /* the one chosen: its id */
	cairo_surface_t *picture, *last_pic;
	char *last_path;
	Fx fx;
	gboolean mirror, sound, grid, video, filling, iconified, hidden, shown;
	guint16 held;                   /* the key that took a photo and is still down */
	int timer, count;               /* the countdown: how long, and what's left */
	guint count_id, flash_id, sec_id, relist_id, seen_id, dark_id;
	gboolean busy;                  /* a photo is on its way */
	int jobs;                       /* ...and being saved */
	Shape shape;
	Recorder *rec;
	char *rec_part, *rec_to, *rec_why;      /* the file, its name to be, why it stopped by itself */
	gint64 rec_from, awake, looked; /* monotonic: a video's start; when the display was last kept awake, and looked at */
	gboolean rec_wait;              /* the recorder is being made ready, in a thread: nothing is filmed yet */
	gboolean rec_ending, quit_after;
	int dev;                        /* the watch on /dev */
	guint dev_id;
} w = {.dev = -1};

static void camera_on(void);
static void camera_off(void);
static void update(void);
static void look_dark(void);

static void add_class(GtkWidget *wd, const char *c) { gtk_style_context_add_class(gtk_widget_get_style_context(wd), c); }

/* ---- Settings: ~/.config/g4linux/camera.ini ---- */

static char *ini_path(void) { return g_build_filename(g_get_user_config_dir(), "g4linux", "camera.ini", NULL); }

static void settings_read(void)
{
	g_autoptr(GKeyFile) k = g_key_file_new();
	g_autofree char *p = ini_path();
	w.mirror = w.sound = TRUE;
	if (!g_key_file_load_from_file(k, p, G_KEY_FILE_NONE, NULL))
		return;
	if (g_key_file_has_key(k, "Camera", "mirror", NULL))
		w.mirror = g_key_file_get_boolean(k, "Camera", "mirror", NULL);
	if (g_key_file_has_key(k, "Camera", "sound", NULL))
		w.sound = g_key_file_get_boolean(k, "Camera", "sound", NULL);
	int t = g_key_file_get_integer(k, "Camera", "timer", NULL);
	w.timer = t == 3 || t == 10 ? t : 0;
	w.cam = g_key_file_get_string(k, "Camera", "camera", NULL);
}

static void settings_write(void)
{
	g_autoptr(GKeyFile) k = g_key_file_new();
	g_autofree char *p = ini_path(), *dir = g_path_get_dirname(p);
	g_key_file_set_boolean(k, "Camera", "mirror", w.mirror);
	g_key_file_set_boolean(k, "Camera", "sound", w.sound);
	g_key_file_set_integer(k, "Camera", "timer", w.timer);
	if (w.cam)
		g_key_file_set_string(k, "Camera", "camera", w.cam);
	g_mkdir_with_parents(dir, 0700);
	g_key_file_save_to_file(k, p, NULL);
}

/* A video being made, or about to be */
static gboolean filming(void) { return w.rec || w.rec_wait; }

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
	gtk_window_set_title(GTK_WINDOW(m), _("Camera"));
	button_right(m);
	g_signal_connect(m, "response", G_CALLBACK(gtk_widget_destroy), NULL);
	gtk_widget_show(m);
}

static void rounded(cairo_t *cr, double x, double y, double wd, double ht, double r)
{
	cairo_new_sub_path(cr);
	cairo_arc(cr, x + wd - r, y + r, r, -G_PI / 2, 0);
	cairo_arc(cr, x + wd - r, y + ht - r, r, 0, G_PI / 2);
	cairo_arc(cr, x + r, y + ht - r, r, G_PI / 2, G_PI);
	cairo_arc(cr, x + r, y + r, r, G_PI, 3 * G_PI / 2);
	cairo_close_path(cr);
}

static int words_wide(GtkWidget *wd, const char *text, const char *font)
{
	g_autoptr(PangoLayout) pl = gtk_widget_create_pango_layout(wd, text);
	PangoFontDescription *fd = pango_font_description_from_string(font);
	int tw;
	pango_layout_set_font_description(pl, fd);
	pango_font_description_free(fd);
	pango_layout_get_pixel_size(pl, &tw, NULL);
	return tw;
}

static void words(cairo_t *cr, GtkWidget *wd, const char *text, const char *font, double x, double y, int align)
{
	g_autoptr(PangoLayout) pl = gtk_widget_create_pango_layout(wd, text);
	PangoFontDescription *fd = pango_font_description_from_string(font);
	pango_layout_set_font_description(pl, fd);
	pango_font_description_free(fd);
	int tw, th;
	pango_layout_get_pixel_size(pl, &tw, &th);
	cairo_move_to(cr, align ? x - tw / 2.0 : x, y - th / 2.0);
	pango_cairo_show_layout(cr, pl);
}

/* ---- The picture ---- */

static gboolean draw_picture(GtkWidget *da, cairo_t *cr, gpointer u)
{
	(void)u;
	int W = gtk_widget_get_allocated_width(da), H = gtk_widget_get_allocated_height(da);
	cairo_set_source_rgb(cr, .09, .09, .1);
	cairo_paint(cr);
	if (w.flash_id) {
		cairo_set_source_rgb(cr, 1, 1, 1);
		cairo_paint(cr);
		return TRUE;
	}
	if (w.picture) {
		int pw = cairo_image_surface_get_width(w.picture), ph = cairo_image_surface_get_height(w.picture);
		cairo_set_source_surface(cr, w.picture, (W - pw) / 2, (H - ph) / 2);
		cairo_paint(cr);
	} else {
		cairo_set_source_rgb(cr, .6, .6, .62);
		words(cr, da, _("Starting the camera…"), "Inter 12", W / 2.0, H / 2.0, 1);
	}
	if (w.grid && w.picture)
		for (int i = 0; i < FX_COUNT; i++) {
			GdkRectangle r;
			grid_tile(i, W, H, &r);
			double half = MAX(34, words_wide(da, _(fx_name((Fx)i)), "Inter 9") / 2.0 + 10);
			cairo_set_source_rgba(cr, 0, 0, 0, .55);
			rounded(cr, r.x + r.width / 2.0 - half, r.y + r.height - 26, half * 2, 20, 10);
			cairo_fill(cr);
			cairo_set_source_rgb(cr, 1, 1, 1);
			words(cr, da, _(fx_name((Fx)i)), "Inter 9", r.x + r.width / 2.0, r.y + r.height - 16, 1);
			if (i == (int)w.fx) {
				cairo_set_line_width(cr, 3);
				rounded(cr, r.x + 1.5, r.y + 1.5, r.width - 3, r.height - 3, 4);
				cairo_stroke(cr);
			}
		}
	if (w.count) {
		char t[8];
		g_snprintf(t, sizeof t, "%d", w.count);
		cairo_set_source_rgba(cr, 0, 0, 0, .45);
		cairo_arc(cr, W / 2.0, H / 2.0, 70, 0, 2 * G_PI);
		cairo_fill(cr);
		cairo_set_source_rgb(cr, 1, 1, 1);
		words(cr, da, t, "Inter Bold 60", W / 2.0, H / 2.0, 1);
	}
	if (filming()) {
		int s = w.rec ? (int)((g_get_monotonic_time() - w.rec_from) / G_USEC_PER_SEC) : 0;
		g_autofree char *time = g_strdup_printf("%d:%02d", s / 60, s % 60);
		g_autofree char *t = w.rec_wait ? g_strdup(_("Starting…")) : w.rec_ending ? g_strdup(_("Saving…")) : recorder_has_sound(w.rec) ? g_steal_pointer(&time)
				   : g_strdup_printf("%s  %s", time, _("No sound"));
		double wide = words_wide(da, t, "Inter 11") + 38;
		cairo_set_source_rgba(cr, 0, 0, 0, .55);
		rounded(cr, 14, 14, wide, 26, 13);
		cairo_fill(cr);
		if (w.rec_wait)
			cairo_set_source_rgb(cr, .7, .7, .7);
		else
			cairo_set_source_rgb(cr, .98, .24, .2);
		cairo_arc(cr, 28, 27, 5, 0, 2 * G_PI);
		cairo_fill(cr);
		cairo_set_source_rgb(cr, 1, 1, 1);
		words(cr, da, t, "Inter 11", 39, 27, 0);
	}
	return TRUE;
}

static void on_view_size(GtkWidget *da, GdkRectangle *a, gpointer u)
{
	(void)da; (void)u;
	engine_view(a->width, a->height);
}

static void look(void)
{
	engine_look(w.fx, w.mirror, w.grid);
	update();
}

static gboolean on_view_press(GtkWidget *da, GdkEventButton *e, gpointer u)
{
	(void)u;
	if (!w.grid || e->button != 1 || e->type != GDK_BUTTON_PRESS)
		return FALSE;
	for (int i = 0; i < FX_COUNT; i++) {
		GdkRectangle r;
		grid_tile(i, gtk_widget_get_allocated_width(da), gtk_widget_get_allocated_height(da), &r);
		if (e->x >= r.x && e->x < r.x + r.width && e->y >= r.y && e->y < r.y + r.height) {
			w.fx = (Fx)i;
			w.grid = FALSE;
			look();
			return TRUE;
		}
	}
	return FALSE;
}

/* ---- What the engine says ---- */

static void on_picture(cairo_surface_t *s, gpointer u)
{
	(void)u;
	if (w.picture)
		cairo_surface_destroy(w.picture);
	w.picture = cairo_surface_reference(s);
	gtk_widget_queue_draw(w.view);
	look_dark();
}

static void set_last(const char *path, const Pic *p)
{
	g_free(w.last_path);
	w.last_path = g_strdup(path);
	if (p) {
		int iw = 52, ih = MAX(1, 52 * p->h / p->w);
		cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, iw, ih);
		cairo_surface_flush(s);
		Pic t = {iw, ih, (guint32 *)(void *)cairo_image_surface_get_data(s), 0};
		pic_scale(p, &t, 0, 0, iw, ih);
		cairo_surface_mark_dirty(s);
		if (w.last_pic)
			cairo_surface_destroy(w.last_pic);
		w.last_pic = s;
	}
	update();
	gtk_widget_queue_draw(w.last);
}

static gboolean flash_over(gpointer u)
{
	(void)u;
	w.flash_id = 0;
	gtk_widget_queue_draw(w.view);
	return G_SOURCE_REMOVE;
}

typedef struct {
	Pic pic;
	char *path;
	gint64 when;
} Job;

static void job_free(Job *j)
{
	pic_free(&j->pic);
	g_free(j->path);
	g_free(j);
}

static void job_run(GTask *t, gpointer src, gpointer data, GCancellable *c)
{
	(void)src; (void)c;
	Job *j = data;
	GError *e = NULL;
	if (!(j->path = save_path(FALSE, j->when, &e)) || !save_photo(j->path, &j->pic, j->when, &e))
		g_task_return_error(t, e);
	else
		g_task_return_boolean(t, TRUE);
}

static void job_done(GObject *o, GAsyncResult *r, gpointer u)
{
	(void)o; (void)u;
	Job *j = g_task_get_task_data(G_TASK(r));
	GError *e = NULL;
	w.busy = FALSE;
	w.jobs--;
	gboolean ok = g_task_propagate_boolean(G_TASK(r), &e);
	if (!w.win) {
		g_clear_error(&e);
	} else if (ok) {
		set_last(j->path, &j->pic);
	} else {
		sheet(_("The photo couldn’t be saved."), e->message);
		g_clear_error(&e);
		w.quit_after = FALSE;
		update();
	}
	if (w.win && w.quit_after && !filming() && !w.jobs)
		gtk_widget_destroy(GTK_WIDGET(w.win));
	g_application_release(G_APPLICATION(w.app));
}

static void on_photo(Pic *p, gpointer u)
{
	(void)u;
	Job *j = g_new0(Job, 1);
	j->pic = *p;
	g_free(p);
	j->when = g_get_real_time() / G_USEC_PER_SEC;
	w.jobs++;
	g_application_hold(G_APPLICATION(w.app));
	g_autoptr(GTask) t = g_task_new(NULL, NULL, job_done, NULL);
	g_task_set_task_data(t, j, (GDestroyNotify)job_free);
	g_task_run_in_thread(t, job_run);
	if (!w.flash_id)
		w.flash_id = g_timeout_add(110, flash_over, NULL);
	gtk_widget_queue_draw(w.view);
}

static void on_started(const Shape *s, gpointer u)
{
	(void)u;
	w.shape = *s;
	update();
}

static void show_none(const char *title, const char *text, gboolean again)
{
	gtk_label_set_text(GTK_LABEL(w.none_title), title);
	gtk_label_set_text(GTK_LABEL(w.none_text), text);
	gtk_widget_set_visible(w.try_again, again);
	gtk_stack_set_visible_child_name(GTK_STACK(w.stack), "none");
}

static void rec_stop(void);

static void on_stopped(const char *why, gpointer u)
{
	(void)u;
	if (w.rec_wait) {
		w.rec_ending = TRUE;    /* (none of it was filmed) */
	} else if (w.rec && !w.rec_ending) {
		g_free(w.rec_why);
		w.rec_why = g_strdup(why);
		rec_stop();
	}
	camera_off();
	show_none(_("The Camera Stopped"), why, TRUE);
	update();
	if (w.quit_after && !filming() && !w.jobs)
		gtk_widget_destroy(GTK_WIDGET(w.win));
}

/* ---- The camera on and off ---- */

static const EngineCalls calls = {on_picture, on_photo, on_stopped, on_started, NULL};

static void countdown_end(void)
{
	if (w.count_id)
		g_source_remove(w.count_id);
	w.count_id = 0;
	w.count = 0;
}

static void camera_off(void)
{
	countdown_end();
	engine_stop();
	w.busy = FALSE;
	w.shape = (Shape){0};
	g_clear_pointer(&w.picture, cairo_surface_destroy);
	update();
}

static Cam *chosen(void)
{
	for (guint i = 0; w.cams && i < w.cams->len; i++)
		if (!g_strcmp0(((Cam *)w.cams->pdata[i])->id, w.cam))
			return w.cams->pdata[i];
	return w.cams && w.cams->len ? w.cams->pdata[0] : NULL;
}

/* No camera is opened, not even to ask its name, before the window is on the screen. */
static gboolean too_soon(void)
{
	return !w.shown && cams_there();
}

static void camera_on(void)
{
	Cam *c = chosen();
	if (w.hidden || too_soon())
		return;
	if (!c) {
		camera_off();
		show_none(_("No Camera Connected"),
			  _("Plug in a USB webcam and it appears here by itself. Choose one that needs no driver of its own: "
			  "its box says “UVC” or “USB Video Class”.\n\nIf yours doesn’t work, tell us with Help Improve G4 Linux, and we’ll look into it."), FALSE);
		return;
	}
	gtk_stack_set_visible_child_name(GTK_STACK(w.stack), "view");
	if (!engine_running())
		engine_start(c->id, &calls);
	look();
}

static void relist(void)
{
	if (too_soon())
		return;
	Cam *was = chosen();
	g_autofree char *id = was ? g_strdup(was->id) : NULL;
	GPtrArray *all = cams_list(engine_running() ? was : NULL);
	if (w.cams)
		g_ptr_array_unref(w.cams);
	w.cams = all;
	w.filling = TRUE;
	gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(w.pick));
	for (guint i = 0; i < w.cams->len; i++) {
		Cam *c = w.cams->pdata[i];
		gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(w.pick), c->id, c->name);
	}
	Cam *now = chosen();
	if (now)
		gtk_combo_box_set_active_id(GTK_COMBO_BOX(w.pick), now->id);
	w.filling = FALSE;
	if (filming())
		return;
	if (engine_running() && now && !g_strcmp0(id, now->id)) {
		update();
		return;
	}
	engine_stop();
	camera_on();
	update();
}

static gboolean on_map(GtkWidget *win, GdkEvent *e, gpointer u)
{
	(void)win; (void)e; (void)u;
	if (!w.shown) {
		w.shown = TRUE;
		relist();
	}
	return FALSE;
}

static gboolean relist_now(gpointer u)
{
	(void)u;
	w.relist_id = 0;
	relist();
	return G_SOURCE_REMOVE;
}

/* A camera plugged in or out: /dev changes; and again when udev has set who may use it.
 * (Nothing is looked at while nothing changes. GLib's own watch would wake Camera each time
 * any program writes to /dev/null.) */
static gboolean on_dev(gint fd, GIOCondition c, gpointer u)
{
	(void)c; (void)u;
	union { struct inotify_event e; char room[4096]; } b;
	gboolean camera = FALSE;
	ssize_t n;
	while ((n = read(fd, &b, sizeof b)) > 0)
		for (const char *p = b.room; p < b.room + n;) {
			const struct inotify_event *e = (const struct inotify_event *)(const void *)p;
			p += sizeof *e + e->len;
			camera |= (e->mask & IN_Q_OVERFLOW) != 0 ||
				  (e->len && (g_str_has_prefix(e->name, "video") || g_str_has_prefix(e->name, "fw")));
		}
	if (camera) {
		if (w.relist_id)
			g_source_remove(w.relist_id);
		w.relist_id = g_timeout_add(500, relist_now, NULL);
	}
	return G_SOURCE_CONTINUE;
}

static void on_pick(GtkComboBox *c, gpointer u)
{
	(void)u;
	const char *id = gtk_combo_box_get_active_id(c);
	if (w.filling || !id || filming() || !g_strcmp0(id, w.cam))
		return;
	g_free(w.cam);
	w.cam = g_strdup(id);
	settings_write();
	camera_off();
	camera_on();
}

/* ---- Whether the picture can be seen: not in the Dock, on another desktop, behind the lock screen or in the dark ---- */

static gboolean desktop_of(GdkWindow *g, const char *prop, unsigned long *out)
{
	Display *d = GDK_DISPLAY_XDISPLAY(gdk_display_get_default());
	Atom type;
	int format;
	unsigned long n = 0, more;
	unsigned char *data = NULL;
	gdk_x11_display_error_trap_push(gdk_display_get_default());
	int r = XGetWindowProperty(d, GDK_WINDOW_XID(g), gdk_x11_get_xatom_by_name(prop), 0, 1, False, XA_CARDINAL, &type,
				   &format, &n, &more, &data);
	gdk_x11_display_error_trap_pop_ignored(gdk_display_get_default());
	gboolean ok = r == Success && data && n == 1 && format == 32;
	if (ok)
		*out = *(unsigned long *)(void *)data & 0xffffffffu;
	if (data)
		XFree(data);
	return ok;
}

/* The lock screen over everything, or the screen saver (apps/lock says so on the root window) */
static gboolean covered(void)
{
	Atom type;
	int format;
	unsigned long n = 0, more;
	unsigned char *v = NULL;
	gboolean yes = XGetWindowProperty(GDK_DISPLAY_XDISPLAY(gdk_display_get_default()), GDK_ROOT_WINDOW(),
					  gdk_x11_get_xatom_by_name("_G4_LOCK_STATE"), 0, 4, False, XA_STRING, &type, &format, &n,
					  &more, &v) == Success && v && n && !(n == 8 && !memcmp(v, "unlocked", 8));
	if (v)
		XFree(v);
	return yes;
}

/* The display switched off, on a Mac that doesn't lock then */
static gboolean display_off(void)
{
	Display *d = GDK_DISPLAY_XDISPLAY(gdk_display_get_default());
	int event, error;
	CARD16 level = DPMSModeOn;
	BOOL on = False;
	return DPMSQueryExtension(d, &event, &error) && DPMSInfo(d, &level, &on) && on && level != DPMSModeOn;
}

static gboolean seen_now(gpointer u);

static gboolean dark_over(gpointer u)
{
	(void)u;
	if (display_off())
		return G_SOURCE_CONTINUE;
	w.dark_id = 0;
	seen_now(NULL);
	return G_SOURCE_REMOVE;
}

/* With each picture; and nothing but that, so nothing is looked at while the camera is off for another reason. */
static void look_dark(void)
{
	gint64 now = g_get_monotonic_time();
	if (w.dark_id || now - w.looked < 5 * G_USEC_PER_SEC)
		return;
	w.looked = now;
	if (display_off()) {
		w.dark_id = g_timeout_add_seconds(3, dark_over, NULL);
		seen_now(NULL);
	}
}

static gboolean seen_now(gpointer u)
{
	(void)u;
	w.seen_id = 0;
	unsigned long mine, shown;
	GdkWindow *g = gtk_widget_get_window(GTK_WIDGET(w.win));
	gboolean elsewhere = g && desktop_of(g, "_NET_WM_DESKTOP", &mine) && mine != 0xffffffffu &&
			     desktop_of(gdk_get_default_root_window(), "_NET_CURRENT_DESKTOP", &shown) && mine != shown;
	gboolean locked = covered(), hidden = w.iconified || elsewhere || locked || w.dark_id;
	if (locked && filming() && !w.rec_ending) {     /* (in the Dock it goes on, and the menu bar's sign says so) */
		if (w.rec) {
			g_free(w.rec_why);
			w.rec_why = g_strdup(_("The screen was locked."));
		}
		rec_stop();
	}
	if (hidden == w.hidden)
		return G_SOURCE_REMOVE;
	w.hidden = hidden;
	if (hidden && !filming())
		camera_off();
	else if (!hidden)
		camera_on();
	return G_SOURCE_REMOVE;
}

static gboolean on_state(GtkWidget *win, GdkEventWindowState *e, gpointer u)
{
	(void)win; (void)u;
	if (e->changed_mask & GDK_WINDOW_STATE_ICONIFIED) {
		w.iconified = (e->new_window_state & GDK_WINDOW_STATE_ICONIFIED) != 0;
		seen_now(NULL);
	}
	return FALSE;
}

/* (A moment after: going past a desktop on the way to the next doesn't start the camera.) */
static GdkFilterReturn on_x(GdkXEvent *xe, GdkEvent *e, gpointer u)
{
	(void)e; (void)u;
	const XEvent *x = xe;
	if (x->type == PropertyNotify && w.win && !w.seen_id &&
	    (x->xproperty.atom == gdk_x11_get_xatom_by_name("_NET_CURRENT_DESKTOP") ||
	     x->xproperty.atom == gdk_x11_get_xatom_by_name("_NET_WM_DESKTOP") ||
	     x->xproperty.atom == gdk_x11_get_xatom_by_name("_G4_LOCK_STATE")))
		w.seen_id = g_timeout_add(400, seen_now, NULL);
	return GDK_FILTER_CONTINUE;
}

/* ---- Photos and videos ---- */

static void take(void)
{
	if (!engine_running() || w.busy || !w.picture)
		return;
	w.busy = TRUE;
	engine_photo();
	update();
}

static gboolean on_second(gpointer u)
{
	(void)u;
	if (w.rec && !w.rec_ending) {
		if (g_get_monotonic_time() - w.rec_from > (gint64)VIDEO_MAX * G_USEC_PER_SEC)
			w.rec_why = g_strdup(_("A video can be ten minutes long."));
		else if (video_room() < ROOM_STOP)
			w.rec_why = g_strdup(_("The disk is nearly full."));
		if (w.rec_why)
			rec_stop();
		/* The display stays on, though nobody touches the Mac (apps/lock/idle.c hears this) */
		gint64 now = g_get_monotonic_time();
		if (now - w.awake > 25 * G_USEC_PER_SEC) {
			w.awake = now;
			XResetScreenSaver(GDK_DISPLAY_XDISPLAY(gdk_display_get_default()));
			XFlush(GDK_DISPLAY_XDISPLAY(gdk_display_get_default()));
		}
	}
	gtk_widget_queue_draw(w.view);
	return G_SOURCE_CONTINUE;
}

typedef struct {
	char *part, *to, *error;
	gboolean kept;
} Film;

static void film_free(Film *f)
{
	g_free(f->part);
	g_free(f->to);
	g_free(f->error);
	g_free(f);
}

static void film_run(GTask *t, gpointer src, gpointer data, GCancellable *c)
{
	(void)src; (void)c;
	Film *f = data;
	GError *e = NULL;
	/* (after something went wrong too: what came before it may be whole) */
	f->kept = video_finish(g_steal_pointer(&f->part), f->to, &e);
	if (!f->kept && !f->error)
		f->error = g_strdup(e->message);
	g_clear_error(&e);
	g_task_return_boolean(t, TRUE);
}

static void film_done(GObject *o, GAsyncResult *r, gpointer u)
{
	(void)o; (void)u;
	Film *f = g_task_get_task_data(G_TASK(r));
	recorder_free(w.rec);
	w.rec = NULL;
	w.rec_ending = FALSE;
	g_autofree char *why = g_steal_pointer(&w.rec_why);
	if (f->kept) {
		Pic p = {0};
		if (w.picture)
			p = (Pic){cairo_image_surface_get_width(w.picture), cairo_image_surface_get_height(w.picture),
				  (guint32 *)(void *)cairo_image_surface_get_data(w.picture), 0};
		set_last(f->to, p.px ? &p : NULL);
	}
	if (!f->kept) {
		sheet(_("The video couldn’t be saved."), f->error);
		w.quit_after = FALSE;
	} else if (f->error || why) {
		g_autofree char *t = g_strdup_printf("%s %s", f->error ? f->error : why, _("The video up to then is saved."));
		if (gtk_stack_get_visible_child(GTK_STACK(w.stack)) == w.view || w.quit_after)
			sheet(_("The video was stopped early."), t);
		else
			gtk_label_set_text(GTK_LABEL(w.none_text), t);  /* (the page says why already) */
		w.quit_after = FALSE;
	}
	if (w.quit_after) {
		gtk_widget_destroy(GTK_WIDGET(w.win));
		return;
	}
	if (w.hidden)
		camera_off();
	update();
	gtk_widget_queue_draw(w.view);
}

static void rec_done(const char *error, gpointer u)
{
	(void)u;
	engine_record(NULL);
	if (w.sec_id)
		g_source_remove(w.sec_id);
	w.sec_id = 0;
	w.rec_ending = TRUE;
	update();
	Film *f = g_new0(Film, 1);
	*f = (Film){g_steal_pointer(&w.rec_part), g_steal_pointer(&w.rec_to), g_strdup(error), FALSE};
	/* (waiting for a slow disk to have it all: not in the window's way) */
	g_autoptr(GTask) t = g_task_new(NULL, NULL, film_done, NULL);
	g_task_set_task_data(t, f, (GDestroyNotify)film_free);
	g_task_run_in_thread(t, film_run);
}

static void rec_stop(void)
{
	if (!filming() || w.rec_ending)
		return;
	if (w.rec_wait) {               /* given up before it began: rec_ready puts it away */
		w.rec_ending = TRUE;
		update();
		return;
	}
	w.rec_ending = TRUE;
	engine_record(NULL);
	recorder_stop(w.rec);
	update();
	gtk_widget_queue_draw(w.view);
}

/* Making the recorder ready takes a G4 two seconds the first time (GStreamer's plugins and the
 * microphone): in a thread, while the window says so and the picture stays live. The video,
 * and its clock, begin when it's done. */
typedef struct {
	char *path, *sound;
	int w, h;
	double fps;
	Recorder *rec;
} Start;

static void start_free(Start *s)
{
	g_free(s->path);
	g_free(s->sound);
	g_free(s);
}

static void start_run(GTask *t, gpointer src, gpointer data, GCancellable *c)
{
	(void)src; (void)c;
	Start *s = data;
	GError *e = NULL;
	const char *slow = g_getenv("G4_CAMERA_TEST_SLOW");
	if (slow)
		g_usleep((gulong)CLAMP(atoi(slow), 0, 60) * 1000000);
	s->rec = recorder_new(s->path, s->w, s->h, s->fps, s->sound, rec_done, NULL, &e);
	if (s->rec)
		g_task_return_boolean(t, TRUE);
	else
		g_task_return_error(t, e);
}

static void rec_ready(GObject *o, GAsyncResult *r, gpointer u)
{
	(void)o; (void)u;
	Start *s = g_task_get_task_data(G_TASK(r));
	GError *e = NULL;
	gboolean ok = g_task_propagate_boolean(G_TASK(r), &e), stopped = w.rec_ending || !w.win || !engine_running();
	w.rec_wait = w.rec_ending = FALSE;
	if (ok && !stopped)
		ok = recorder_play(s->rec, &e);
	if (!ok || stopped) {
		recorder_free(s->rec);
		g_unlink(s->path);
		g_clear_pointer(&w.rec_part, g_free);
		g_clear_pointer(&w.rec_to, g_free);
		if (!stopped)
			sheet(_("The video couldn’t be started."), e ? e->message : NULL);
		g_clear_error(&e);
		if (!w.win)
			return;
		if (w.quit_after && !w.jobs && !w.busy) {
			gtk_widget_destroy(GTK_WIDGET(w.win));
			return;
		}
		if (w.hidden)
			camera_off();
	} else {
		w.rec = s->rec;
		w.rec_from = g_get_monotonic_time();
		w.sec_id = g_timeout_add_seconds(1, on_second, NULL);
		engine_record(w.rec);
	}
	update();
	gtk_widget_queue_draw(w.view);
}

static void rec_start(void)
{
	if (!engine_running() || !w.picture || !w.shape.w || filming())
		return;
	if (video_room() < ROOM_START) {
		sheet(_("There’s too little room for a video."), _("A minute of video takes about 70 MB. Empty the Trash, or move "
		      "something to another disk, and try again."));
		return;
	}
	GError *e = NULL;
	w.rec_to = save_path(TRUE, g_get_real_time() / G_USEC_PER_SEC, &e);
	if (!w.rec_to || !(w.rec_part = video_begin(w.rec_to, &e))) {
		sheet(_("The video couldn’t be started."), e ? e->message : NULL);
		g_clear_error(&e);
		g_clear_pointer(&w.rec_to, g_free);
		return;
	}
	const char *mic = g_getenv("G4_CAMERA_SOUND");
	Start *s = g_new0(Start, 1);
	*s = (Start){g_strdup(w.rec_part), w.sound ? g_strdup(mic ? mic : "alsasrc") : NULL, w.shape.w, w.shape.h,
		     w.shape.fps > 0 ? w.shape.fps : 30, NULL};
	w.rec_wait = TRUE;
	w.rec_ending = FALSE;
	g_autoptr(GTask) t = g_task_new(NULL, NULL, rec_ready, NULL);
	g_task_set_task_data(t, s, (GDestroyNotify)start_free);
	g_task_run_in_thread(t, start_run);
	update();
	gtk_widget_queue_draw(w.view);
}

static void fire(void)
{
	if (w.grid) {                   /* (of the whole picture, not of the effects) */
		w.grid = FALSE;
		look();
	}
	if (w.video)
		rec_start();
	else
		take();
}

static gboolean on_count(gpointer u)
{
	(void)u;
	if (--w.count > 0) {
		gtk_widget_queue_draw(w.view);
		return G_SOURCE_CONTINUE;
	}
	w.count_id = 0;
	fire();
	update();
	return G_SOURCE_REMOVE;
}

static void cmd_shutter(void)
{
	if (filming()) {
		rec_stop();
		return;
	}
	if (w.count) {
		countdown_end();
		update();
		gtk_widget_queue_draw(w.view);
		return;
	}
	if (!engine_running())
		return;
	if (w.timer) {
		w.count = w.timer;
		w.count_id = g_timeout_add(1000, on_count, NULL);
		gtk_widget_queue_draw(w.view);
		update();
	} else {
		fire();
	}
}

/* ---- The commands ---- */

static void cmd_mirror(void)
{
	w.mirror = !w.mirror;
	settings_write();
	look();
}

static void cmd_effects(void)
{
	if (!engine_running() || filming() || w.busy)
		return;
	w.grid = !w.grid;
	look();
}

static void cmd_timer(void)
{
	w.timer = w.timer == 0 ? 3 : w.timer == 3 ? 10 : 0;
	settings_write();
	update();
}

static void set_video(gboolean v)
{
	if (filming() || w.count || w.video == v)
		return;
	w.video = v;
	update();
}

static void cmd_sound(void)
{
	w.sound = !w.sound;
	settings_write();
	update();
}

static void cmd_open_last(void)
{
	if (!w.last_path)
		return;
	const char *prog = g_str_has_suffix(w.last_path, ".mov") ? "g4-videos" : "g4-pictures";
	char *argv[] = {(char *)prog, w.last_path, NULL};
	GError *e = NULL;
	if (!g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, &e)) {
		sheet(_("It couldn’t be opened."), e->message);
		g_clear_error(&e);
	}
}

static void cmd_show_files(void)
{
	const char *root = g_get_user_special_dir(w.video ? G_USER_DIRECTORY_VIDEOS : G_USER_DIRECTORY_PICTURES);
	g_autofree char *dir = w.last_path ? g_path_get_dirname(w.last_path) : g_strdup(root ? root : g_get_home_dir());
	g_autofree char *uri = g_filename_to_uri(dir, NULL, NULL);
	gtk_show_uri_on_window(w.win, uri, GDK_CURRENT_TIME, NULL);
}

static void cmd_again(void)
{
	camera_off();
	relist();
}

static void cmd_close(void) { gtk_window_close(w.win); }

/* ---- What's shown as things change ---- */

static void update(void)
{
	if (!w.win)
		return;
	gboolean on = engine_running(), rec = filming(), many = w.cams && w.cams->len > 1;
	Cam *c = chosen();
	gtk_label_set_text(GTK_LABEL(w.title), c ? c->name : _("Camera"));
	gtk_widget_set_visible(w.title, !many);
	gtk_widget_set_visible(w.pick, many);
	gtk_widget_set_sensitive(w.pick, !rec);
	gtk_widget_set_visible(w.sign, on);
	gtk_widget_set_sensitive(w.shutter, on && !w.rec_ending && !w.busy);
	gtk_widget_set_tooltip_text(w.shutter, rec ? _("Stop (Space)") : w.count ? _("Cancel (Esc)")
				    : w.video ? _("Record a video (Space)") : _("Take a photo (Space)"));
	w.filling = TRUE;
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w.video ? w.on_video : w.on_photo), TRUE);
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w.b_mirror), w.mirror);
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w.b_fx), w.grid || w.fx != FX_NONE);
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w.b_timer), w.timer != 0);
	w.filling = FALSE;
	char t[8];
	/* TR: a countdown of so many seconds, short: under a small button */
	g_autofree char *secs = g_strdup_printf(_("%d s"), w.timer);
	gtk_label_set_text(GTK_LABEL(w.timer_label), w.timer ? secs : _("Off"));
	gtk_widget_set_sensitive(w.on_photo, on && !rec && !w.count);
	gtk_widget_set_sensitive(w.on_video, on && !rec && !w.count);
	gtk_widget_set_sensitive(w.b_mirror, on);
	gtk_widget_set_sensitive(w.b_fx, on && !rec);
	gtk_widget_set_sensitive(w.b_timer, on && !rec && !w.count);
	gtk_widget_set_opacity(w.last, w.last_path ? 1 : 0);
	gtk_widget_set_sensitive(w.last, w.last_path != NULL);
	gtk_widget_queue_draw(w.shutter);
	GAction *a = g_action_map_lookup_action(G_ACTION_MAP(w.app), "mirror");
	if (a)
		g_simple_action_set_state(G_SIMPLE_ACTION(a), g_variant_new_boolean(w.mirror));
	if ((a = g_action_map_lookup_action(G_ACTION_MAP(w.app), "sound")))
		g_simple_action_set_state(G_SIMPLE_ACTION(a), g_variant_new_boolean(w.sound));
	if ((a = g_action_map_lookup_action(G_ACTION_MAP(w.app), "mode")))
		g_simple_action_set_state(G_SIMPLE_ACTION(a), g_variant_new_string(w.video ? "video" : "photo"));
	if ((a = g_action_map_lookup_action(G_ACTION_MAP(w.app), "timer"))) {
		g_snprintf(t, sizeof t, "%d", w.timer);
		g_simple_action_set_state(G_SIMPLE_ACTION(a), g_variant_new_string(t));
	}
}

/* ---- Drawn buttons ---- */

static gboolean draw_shutter(GtkWidget *da, cairo_t *cr, gpointer u)
{
	(void)u;
	double W = gtk_widget_get_allocated_width(da), r = W / 2 - 1.5, c = W / 2;
	GdkRGBA fg;
	GtkStyleContext *sc = gtk_widget_get_style_context(da);
	gtk_style_context_get_color(sc, gtk_style_context_get_state(sc), &fg);
	double dim = gtk_widget_is_sensitive(da) ? 1 : .35;
	cairo_set_source_rgba(cr, fg.red, fg.green, fg.blue, .45 * dim);
	cairo_set_line_width(cr, 3);
	cairo_arc(cr, c, c, r - 1, 0, 2 * G_PI);
	cairo_stroke(cr);
	if (w.video || filming())
		cairo_set_source_rgba(cr, .93, .22, .18, dim);
	else
		cairo_set_source_rgba(cr, fg.red, fg.green, fg.blue, .85 * dim);
	if (filming() || w.count)
		rounded(cr, c - r * .38, c - r * .38, r * .76, r * .76, 3);
	else
		cairo_arc(cr, c, c, r - 5.5, 0, 2 * G_PI);
	cairo_fill(cr);
	return TRUE;
}

static gboolean draw_last(GtkWidget *da, cairo_t *cr, gpointer u)
{
	(void)u;
	if (!w.last_pic)
		return TRUE;
	double W = gtk_widget_get_allocated_width(da), H = gtk_widget_get_allocated_height(da);
	int pw = cairo_image_surface_get_width(w.last_pic), ph = cairo_image_surface_get_height(w.last_pic);
	double s = MAX(W / pw, H / ph);
	rounded(cr, 0, 0, W, H, 4);
	cairo_clip(cr);
	cairo_translate(cr, (W - pw * s) / 2, (H - ph * s) / 2);
	cairo_scale(cr, s, s);
	cairo_set_source_surface(cr, w.last_pic, 0, 0);
	cairo_paint(cr);
	return TRUE;
}

enum { G_TIMER, G_MIRROR, G_FX };

static gboolean draw_glyph(GtkWidget *da, cairo_t *cr, gpointer u)
{
	GdkRGBA fg;
	GtkStyleContext *sc = gtk_widget_get_style_context(da);
	gtk_style_context_get_color(sc, gtk_style_context_get_state(sc), &fg);
	gdk_cairo_set_source_rgba(cr, &fg);
	cairo_translate(cr, gtk_widget_get_allocated_width(da) / 2.0, gtk_widget_get_allocated_height(da) / 2.0);
	cairo_set_line_width(cr, 1.5);
	cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
	switch (GPOINTER_TO_INT(u)) {
	case G_TIMER:
		cairo_arc(cr, 0, 1, 6.5, 0, 2 * G_PI);
		cairo_move_to(cr, 0, 1);
		cairo_line_to(cr, 0, -3);
		cairo_move_to(cr, -2, -8);
		cairo_line_to(cr, 2, -8);
		cairo_stroke(cr);
		break;
	case G_MIRROR:
		cairo_move_to(cr, 0, -8);
		cairo_line_to(cr, 0, 8);
		cairo_stroke(cr);
		cairo_move_to(cr, -2.5, -5);
		cairo_line_to(cr, -2.5, 5);
		cairo_line_to(cr, -8, 5);
		cairo_close_path(cr);
		cairo_fill(cr);
		cairo_move_to(cr, 3, -4);
		cairo_line_to(cr, 3, 4.5);
		cairo_line_to(cr, 7.5, 4.5);
		cairo_close_path(cr);
		cairo_stroke(cr);
		break;
	default:
		for (int i = 0; i < 3; i++) {
			double a = -G_PI / 2 + i * 2 * G_PI / 3;
			cairo_new_sub_path(cr);
			cairo_arc(cr, 3.2 * cos(a), 3.2 * sin(a) + .8, 4.6, 0, 2 * G_PI);
		}
		cairo_stroke(cr);
	}
	return TRUE;
}

static GtkWidget *drawn(int wd, int ht, GCallback draw, int what)
{
	GtkWidget *da = gtk_drawing_area_new();
	gtk_widget_set_size_request(da, wd, ht);
	g_signal_connect(da, "draw", draw, GINT_TO_POINTER(what));
	return da;
}

static void on_toggle(GtkToggleButton *b, gpointer cmd)
{
	(void)b;
	if (!w.filling)
		((void (*)(void))cmd)();
}

static GtkWidget *tool(int glyph, const char *label, const char *tip, void (*cmd)(void), GtkWidget **label_out)
{
	GtkWidget *b = gtk_toggle_button_new(), *v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 1), *l = gtk_label_new(label);
	gtk_box_pack_start(GTK_BOX(v), drawn(22, 20, G_CALLBACK(draw_glyph), glyph), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(v), l, FALSE, FALSE, 0);
	gtk_container_add(GTK_CONTAINER(b), v);
	gtk_button_set_relief(GTK_BUTTON(b), GTK_RELIEF_NONE);
	add_class(b, "g4-glyph-button");
	gtk_widget_set_size_request(b, 56, -1);
	gtk_widget_set_focus_on_click(b, FALSE);
	gtk_widget_set_tooltip_text(b, tip);
	atk_object_set_name(gtk_widget_get_accessible(b), tip);
	g_signal_connect(b, "toggled", G_CALLBACK(on_toggle), (gpointer)cmd);
	if (label_out)
		*label_out = l;
	return b;
}

static void on_mode(GtkToggleButton *b, gpointer video)
{
	if (!w.filling && gtk_toggle_button_get_active(b))
		set_video(GPOINTER_TO_INT(video));
}

/* ---- Menus and keys ---- */

#define ACTION(name, cmd) \
	static void act_##name(GSimpleAction *a, GVariant *v, gpointer u) { (void)a; (void)v; (void)u; cmd(); }
ACTION(shutter, cmd_shutter)
ACTION(open_last, cmd_open_last)
ACTION(show_files, cmd_show_files)
ACTION(close, cmd_close)
ACTION(mirror, cmd_mirror)
ACTION(sound, cmd_sound)
ACTION(effects, cmd_effects)

static void act_mode(GSimpleAction *a, GVariant *v, gpointer u)
{
	(void)a; (void)u;
	set_video(!strcmp(g_variant_get_string(v, NULL), "video"));
}

static void act_timer(GSimpleAction *a, GVariant *v, gpointer u)
{
	(void)a; (void)u;
	int t = atoi(g_variant_get_string(v, NULL));
	w.timer = t == 3 || t == 10 ? t : 0;
	settings_write();
	update();
}

static const GActionEntry actions[] = {
	{"shutter", act_shutter, NULL, NULL, NULL, {0}}, {"open-last", act_open_last, NULL, NULL, NULL, {0}},
	{"show-files", act_show_files, NULL, NULL, NULL, {0}}, {"close", act_close, NULL, NULL, NULL, {0}},
	{"quit", act_close, NULL, NULL, NULL, {0}}, {"effects", act_effects, NULL, NULL, NULL, {0}},
	{"mirror", act_mirror, NULL, "true", NULL, {0}}, {"sound", act_sound, NULL, "true", NULL, {0}},
	{"mode", act_mode, "s", "'photo'", NULL, {0}}, {"timer", act_timer, "s", "'0'", NULL, {0}},
};

static const G4Menu menu[] = {
	{"Camera", NULL, NULL},
	{"Hide Camera", "app.hide", "<Primary>h"}, {"-", NULL, NULL}, {"Quit Camera", "app.quit", "<Primary>q"},
	{"File", NULL, NULL},
	{"Take Photo or Record", "app.shutter", "space"}, {"-", NULL, NULL},
	{"Open Last Taken", "app.open-last", "<Primary>o"}, {"Show in Files", "app.show-files", "<Primary>r"},
	{"-", NULL, NULL}, {"Close", "app.close", "<Primary>w"},
	{"Picture", NULL, NULL},
	{"Photo", "app.mode::photo", "<Primary>1"}, {"Video", "app.mode::video", "<Primary>2"}, {"-", NULL, NULL},
	{"Mirror", "app.mirror", "<Primary><Shift>m"}, {"Effects", "app.effects", "<Primary>e"}, {"-", NULL, NULL},
	{"{Countdown", NULL, NULL}, {"Off", "app.timer::0", NULL}, {"3 Seconds", "app.timer::3", NULL},
	{"10 Seconds", "app.timer::10", NULL}, {"}", NULL, NULL},
	{"Record Sound with Videos", "app.sound", NULL},
};

static gboolean on_key(GtkWidget *wd, GdkEventKey *e, gpointer u)
{
	(void)wd; (void)u;
	if (e->state & (GDK_SUPER_MASK | GDK_MOD4_MASK | GDK_CONTROL_MASK)) {
		switch (gdk_keyval_to_lower(e->keyval)) {
		case GDK_KEY_1: set_video(FALSE); break;
		case GDK_KEY_2: set_video(TRUE); break;
		case GDK_KEY_m:         /* (without Shift it puts any window in the Dock) */
			if (!(e->state & GDK_SHIFT_MASK))
				return FALSE;
			cmd_mirror();
			break;
		case GDK_KEY_e: cmd_effects(); break;
		case GDK_KEY_o: cmd_open_last(); break;
		case GDK_KEY_r: cmd_show_files(); break;
		case GDK_KEY_w: case GDK_KEY_q: cmd_close(); break;
		default: return FALSE;
		}
		return TRUE;
	}
	switch (e->keyval) {
	case GDK_KEY_space: case GDK_KEY_Return: case GDK_KEY_KP_Enter: {
		/* (a button reached with Tab keeps its own keys) */
		GtkWidget *f = gtk_window_get_focus(w.win);
		if (f && GTK_IS_BUTTON(f) && f != w.shutter && gtk_window_get_focus_visible(w.win))
			return FALSE;
		if (w.held != e->hardware_keycode) {    /* (held down it repeats: that's still one photo) */
			w.held = e->hardware_keycode;
			cmd_shutter();
		}
		return TRUE;
	}
	case GDK_KEY_Escape:
		if (w.count) {
			cmd_shutter();
		} else if (w.grid) {
			cmd_effects();
		} else {
			return FALSE;
		}
		return TRUE;
	default: return FALSE;
	}
}

static gboolean on_key_up(GtkWidget *wd, GdkEventKey *e, gpointer u)
{
	(void)wd; (void)u;
	if (e->hardware_keycode == w.held)
		w.held = 0;
	return FALSE;
}

static gboolean on_focus_out(GtkWidget *wd, GdkEvent *e, gpointer u)
{
	(void)wd; (void)e; (void)u;
	w.held = 0;                     /* (it may be let go where this window doesn't hear of it) */
	return FALSE;
}

static gboolean on_delete(GtkWidget *wd, GdkEvent *e, gpointer u)
{
	(void)wd; (void)e; (void)u;
	countdown_end();
	if (!filming() && !w.busy && !w.jobs)
		return FALSE;
	w.quit_after = TRUE;            /* what's being taken is saved first; if it can't be, the window stays to say so */
	rec_stop();
	return TRUE;
}

static void on_destroy(GtkWidget *wd, gpointer u)
{
	(void)wd; (void)u;
	w.win = NULL;
	engine_stop();
	countdown_end();
	if (w.flash_id)
		g_source_remove(w.flash_id);
	if (w.sec_id)
		g_source_remove(w.sec_id);
	if (w.relist_id)
		g_source_remove(w.relist_id);
	if (w.seen_id)
		g_source_remove(w.seen_id);
	if (w.dark_id)
		g_source_remove(w.dark_id);
	w.flash_id = w.sec_id = w.relist_id = w.seen_id = w.dark_id = 0;
	gdk_window_remove_filter(NULL, on_x, NULL);
	if (w.rec)
		recorder_free(w.rec);
	w.rec = NULL;
	if (w.dev_id)
		g_source_remove(w.dev_id);
	w.dev_id = 0;
	if (w.dev >= 0)
		close(w.dev);
	w.dev = -1;
	g_clear_pointer(&w.picture, cairo_surface_destroy);
	g_clear_pointer(&w.last_pic, cairo_surface_destroy);
	g_clear_pointer(&w.cams, g_ptr_array_unref);
	g_clear_pointer(&w.last_path, g_free);
	g_clear_pointer(&w.cam, g_free);
	g_clear_pointer(&w.rec_part, g_free);
	g_clear_pointer(&w.rec_to, g_free);
	g_clear_pointer(&w.rec_why, g_free);
}

/* ---- Building it ---- */

static const char css[] =
	".cam-window .cam-bar { background-color: @g4_toolbar; border-top: 1px solid @g4_toolbar_line; padding: 7px 14px; }\n"
	".cam-window .cam-top { background-color: @g4_toolbar; }\n"
	".cam-window .cam-title { font-weight: 600; font-size: 9.75pt; }\n"
	".cam-window .cam-sign { font-size: 9pt; color: @g4_text_secondary; }\n"
	".cam-window .cam-bar button.g4-glyph-button { padding: 2px 4px; }\n"
	".cam-window .cam-bar button.g4-glyph-button label { font-size: 8.25pt; }\n"
	".cam-window .cam-bar button.g4-glyph-button:checked, .cam-window .cam-bar button.g4-glyph-button:checked:backdrop,\n"
	".cam-window .cam-bar button.g4-glyph-button:checked:disabled { color: @g4_accent; background-image: none; "
	"background-color: alpha(@g4_text, .1); border-color: transparent; box-shadow: none; }\n"
	".cam-window .cam-bar button.g4-glyph-button:disabled, .cam-window .cam-bar button.g4-glyph-button:checked:disabled,\n"
	".cam-window .cam-bar button.g4-glyph-button:disabled label { color: @g4_toolbar_off; }\n"
	".cam-window button.cam-shutter, .cam-window button.cam-last { padding: 0; border: none; background: none; box-shadow: none; }\n"
	".cam-window .cam-none { background-color: @g4_window; }\n";

static gboolean draw_dot(GtkWidget *da, cairo_t *cr, gpointer u)
{
	(void)u;
	cairo_set_source_rgb(cr, .2, .78, .35);
	cairo_arc(cr, gtk_widget_get_allocated_width(da) / 2.0, gtk_widget_get_allocated_height(da) / 2.0, 4, 0, 2 * G_PI);
	cairo_fill(cr);
	return TRUE;
}

static void build(void)
{
	GtkWidget *win = gtk_application_window_new(w.app);
	w.win = GTK_WINDOW(win);
	gtk_window_set_title(w.win, _("Camera"));
	gtk_window_set_default_size(w.win, 640, TOP_ROW + 480 + 66);
	add_class(win, "cam-window");
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);

	/* The top row: the lights' place, the camera's name (or the choice of them), the sign. */
	GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	add_class(top, "cam-top");
	gtk_widget_set_size_request(top, -1, TOP_ROW);
	GtkWidget *middle = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	w.title = gtk_label_new(_("Camera"));
	add_class(w.title, "cam-title");
	gtk_label_set_ellipsize(GTK_LABEL(w.title), PANGO_ELLIPSIZE_END);
	w.pick = gtk_combo_box_text_new();
	gtk_widget_set_valign(w.pick, GTK_ALIGN_CENTER);
	gtk_widget_set_focus_on_click(w.pick, FALSE);
	g_signal_connect(w.pick, "changed", G_CALLBACK(on_pick), NULL);
	gtk_box_pack_start(GTK_BOX(middle), w.title, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(middle), w.pick, FALSE, FALSE, 0);
	gtk_box_set_center_widget(GTK_BOX(top), middle);
	w.sign = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 5);
	gtk_box_pack_start(GTK_BOX(w.sign), drawn(10, 10, G_CALLBACK(draw_dot), 0), FALSE, FALSE, 0);
	GtkWidget *sl = gtk_label_new(_("Camera on"));
	add_class(sl, "cam-sign");
	gtk_box_pack_start(GTK_BOX(w.sign), sl, FALSE, FALSE, 0);
	gtk_widget_set_margin_end(w.sign, 14);
	gtk_box_pack_end(GTK_BOX(top), w.sign, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(box), top, FALSE, FALSE, 0);

	/* The picture; or, without a camera, what to do about it. */
	w.stack = gtk_stack_new();
	w.view = gtk_drawing_area_new();
	gtk_widget_set_size_request(w.view, 320, 240);
	gtk_widget_add_events(w.view, GDK_BUTTON_PRESS_MASK);
	g_signal_connect(w.view, "draw", G_CALLBACK(draw_picture), NULL);
	g_signal_connect(w.view, "size-allocate", G_CALLBACK(on_view_size), NULL);
	g_signal_connect(w.view, "button-press-event", G_CALLBACK(on_view_press), NULL);
	gtk_stack_add_named(GTK_STACK(w.stack), w.view, "view");
	GtkWidget *none = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10), *nb = gtk_event_box_new();
	add_class(nb, "cam-none");
	gtk_widget_set_valign(none, GTK_ALIGN_CENTER);
	gtk_widget_set_halign(none, GTK_ALIGN_CENTER);
	GtkWidget *pic = gtk_image_new_from_icon_name("camera-web-symbolic", GTK_ICON_SIZE_DIALOG);
	gtk_image_set_pixel_size(GTK_IMAGE(pic), 64);
	gtk_widget_set_opacity(pic, .4);
	w.none_title = gtk_label_new("");
	add_class(w.none_title, "g4-title");
	w.none_text = gtk_label_new("");
	add_class(w.none_text, "g4-subtitle");
	gtk_label_set_line_wrap(GTK_LABEL(w.none_text), TRUE);
	gtk_label_set_justify(GTK_LABEL(w.none_text), GTK_JUSTIFY_CENTER);
	gtk_label_set_max_width_chars(GTK_LABEL(w.none_text), 56);
	w.try_again = gtk_button_new_with_label(_("Try Again"));
	gtk_widget_set_halign(w.try_again, GTK_ALIGN_CENTER);
	gtk_widget_set_margin_top(w.try_again, 6);
	g_signal_connect(w.try_again, "clicked", G_CALLBACK(cmd_again), NULL);
	for (GtkWidget **k = (GtkWidget *[]){pic, w.none_title, w.none_text, w.try_again, NULL}; *k; k++)
		gtk_box_pack_start(GTK_BOX(none), *k, FALSE, FALSE, 0);
	gtk_container_add(GTK_CONTAINER(nb), none);
	gtk_stack_add_named(GTK_STACK(w.stack), nb, "none");
	gtk_box_pack_start(GTK_BOX(box), w.stack, TRUE, TRUE, 0);

	/* The bar: last taken, Photo or Video | the shutter | countdown, mirror, effects. */
	GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	add_class(bar, "cam-bar");
	GtkWidget *left = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);
	w.last = gtk_button_new();
	add_class(w.last, "cam-last");
	gtk_container_add(GTK_CONTAINER(w.last), drawn(52, 39, G_CALLBACK(draw_last), 0));
	gtk_widget_set_tooltip_text(w.last, _("Open the last one taken"));
	gtk_widget_set_valign(w.last, GTK_ALIGN_CENTER);
	g_signal_connect(w.last, "clicked", G_CALLBACK(cmd_open_last), NULL);
	GtkWidget *seg = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	add_class(seg, "g4-segmented");
	w.on_photo = gtk_radio_button_new_with_label(NULL, _("Photo"));
	w.on_video = gtk_radio_button_new_with_label_from_widget(GTK_RADIO_BUTTON(w.on_photo), _("Video"));
	for (int i = 0; i < 2; i++) {
		GtkWidget *b = i ? w.on_video : w.on_photo;
		gtk_toggle_button_set_mode(GTK_TOGGLE_BUTTON(b), FALSE);
		gtk_widget_set_focus_on_click(b, FALSE);
		g_signal_connect(b, "toggled", G_CALLBACK(on_mode), GINT_TO_POINTER(i));
		gtk_box_pack_start(GTK_BOX(seg), b, FALSE, FALSE, 0);
	}
	gtk_widget_set_valign(seg, GTK_ALIGN_CENTER);
	gtk_box_pack_start(GTK_BOX(left), w.last, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(left), seg, FALSE, FALSE, 0);
	w.shutter = gtk_button_new();
	add_class(w.shutter, "cam-shutter");
	gtk_container_add(GTK_CONTAINER(w.shutter), drawn(50, 50, G_CALLBACK(draw_shutter), 0));
	gtk_widget_set_focus_on_click(w.shutter, FALSE);
	atk_object_set_name(gtk_widget_get_accessible(w.shutter), _("Shutter"));
	g_signal_connect(w.shutter, "clicked", G_CALLBACK(cmd_shutter), NULL);
	GtkWidget *right = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
	w.b_timer = tool(G_TIMER, _("Off"), _("Countdown: off, 3 or 10 seconds"), cmd_timer, &w.timer_label);
	w.b_mirror = tool(G_MIRROR, _("Mirror"), _("Show and take it as a mirror would"), cmd_mirror, NULL);
	w.b_fx = tool(G_FX, _("Effects"), _("Choose an effect"), cmd_effects, NULL);
	gtk_box_pack_start(GTK_BOX(right), w.b_timer, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(right), w.b_mirror, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(right), w.b_fx, FALSE, FALSE, 0);
	gtk_widget_set_valign(right, GTK_ALIGN_CENTER);
	gtk_box_pack_start(GTK_BOX(bar), left, FALSE, FALSE, 0);
	gtk_box_set_center_widget(GTK_BOX(bar), w.shutter);
	gtk_box_pack_end(GTK_BOX(bar), right, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(box), bar, FALSE, FALSE, 0);

	gtk_container_add(GTK_CONTAINER(win), box);
	g_signal_connect(win, "key-press-event", G_CALLBACK(on_key), NULL);
	g_signal_connect(win, "key-release-event", G_CALLBACK(on_key_up), NULL);
	g_signal_connect(win, "focus-out-event", G_CALLBACK(on_focus_out), NULL);
	g_signal_connect(win, "delete-event", G_CALLBACK(on_delete), NULL);
	g_signal_connect(win, "destroy", G_CALLBACK(on_destroy), NULL);
	g_signal_connect(win, "window-state-event", G_CALLBACK(on_state), NULL);
	g_signal_connect(win, "map-event", G_CALLBACK(on_map), NULL);
	g4_glass_attach(w.win, NULL);
	g4_frame_integrate(w.win, top, TOP_ROW);
	gtk_widget_show_all(box);
	gtk_widget_hide(w.pick);
	gtk_widget_hide(w.sign);
	gtk_widget_hide(w.try_again);
}

/* ---- Tests: G4_CAMERA_STEPS="wait,photo,..." a step every 0.7 s ---- */

/* The window's message, or its sheet's: to be freed */
static char *said(void)
{
	g_autoptr(GList) all = gtk_window_list_toplevels();
	char *t = NULL;
	for (GList *l = all; l && !t; l = l->next)
		if (GTK_IS_MESSAGE_DIALOG(l->data))
			g_object_get(l->data, "text", &t, NULL);
	return t ? t : g_strdup(!g_strcmp0(gtk_stack_get_visible_child_name(GTK_STACK(w.stack)), "none")
				? gtk_label_get_text(GTK_LABEL(w.none_title)) : "-");
}

/* "filming", "filmed" and "off" wait until it's so (40 s at the longest): a busy Mac takes its time */
static gboolean not_yet(const char *t)
{
	return (!strcmp(t, "filming") && !w.rec) || (!strcmp(t, "filmed") && filming()) || (!strcmp(t, "off") && engine_running());
}

static gboolean step(gpointer u)
{
	static int at, waited;
	char **s = u;
	if (!w.win || !s[at])
		return G_SOURCE_REMOVE;
	if (not_yet(s[at]) && waited++ < 60)
		return G_SOURCE_CONTINUE;
	waited = 0;
	const char *t = s[at++];
	int shown, got;
	double ms;
	if (!strcmp(t, "shutter")) cmd_shutter();
	else if (!strcmp(t, "effects")) cmd_effects();
	else if (!strcmp(t, "mirror")) cmd_mirror();
	else if (!strcmp(t, "timer")) cmd_timer();
	else if (!strcmp(t, "video")) set_video(TRUE);
	else if (!strcmp(t, "photo")) set_video(FALSE);
	else if (!strcmp(t, "relist")) relist();
	else if (!strcmp(t, "hide")) gtk_window_iconify(w.win);
	else if (!strcmp(t, "show")) gtk_window_deiconify(w.win);
	else if (!strcmp(t, "close")) cmd_close();
	else if (!strcmp(t, "ok")) {            /* a sheet answered */
		g_autoptr(GList) all = gtk_window_list_toplevels();
		for (GList *l = all; l; l = l->next)
			if (GTK_IS_DIALOG(l->data)) {
				gtk_dialog_response(l->data, GTK_RESPONSE_OK);
				break;
			}
	}
	else if (g_str_has_prefix(t, "fx")) { w.fx = (Fx)CLAMP(atoi(t + 2), 0, FX_COUNT - 1); w.grid = FALSE; look(); }
	else if (!strcmp(t, "say")) {
		engine_figures(&shown, &got, &ms);
		g_autofree char *says = said();
		g_print("on=%d shown=%d read=%d ms=%.1f last=%s rec=%d says=%s\n", engine_running(), shown, got, ms,
			w.last_path ? w.last_path : "-", w.rec != NULL, says);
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
	gtk_window_set_default_icon_name("g4-camera");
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
	w.fx = FX_NONE;
	w.grid = w.video = w.iconified = w.hidden = w.shown = w.quit_after = FALSE;
	build();
	gtk_window_present(w.win);
	w.dev = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
	if (w.dev >= 0) {
		inotify_add_watch(w.dev, "/dev", IN_CREATE | IN_DELETE | IN_ATTRIB);
		w.dev_id = g_unix_fd_add(w.dev, G_IO_IN, on_dev, NULL);
	}
	GdkWindow *root = gdk_get_default_root_window();
	gdk_window_set_events(root, gdk_window_get_events(root) | GDK_PROPERTY_CHANGE_MASK);
	gdk_window_add_filter(NULL, on_x, NULL);
	w.hidden = covered();
	relist();
	int kept = video_rescue();
	if (kept)
		sheet(kept == 1 ? _("A video was cut short last time.") : _("Some videos were cut short last time."),
		      _("Camera stopped before it was finished. What was taken until then is saved in Videos."));
	const char *steps = g_getenv("G4_CAMERA_STEPS");
	if (steps)
		g_timeout_add(700, step, g_strsplit(steps, ",", -1));
}

int cam_run(int argc, char **argv)
{
	mallopt(M_MMAP_THRESHOLD, 256 * 1024);  /* (pictures' memory goes straight back) */
	g_setenv("GDK_GL", "disable", FALSE);
	g_set_prgname("g4-camera");
	g_set_application_name(_("Camera"));
	gdk_set_program_class("Camera");
	w.app = gtk_application_new(CAM_APP_ID, G_APPLICATION_DEFAULT_FLAGS);
	g_signal_connect(w.app, "startup", G_CALLBACK(on_startup), NULL);
	g_signal_connect(w.app, "activate", G_CALLBACK(on_activate), NULL);
	int r = g_application_run(G_APPLICATION(w.app), argc, argv);
	g_object_unref(w.app);
	return r;
}
