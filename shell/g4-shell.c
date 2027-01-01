/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * g4-shell: G4 Linux's desktop: the menu bar, the Dock and the wallpaper.
 *
 * g4-wm moves the windows; this draws everything around them. The
 * "frosted glass" is the wallpaper, blurred once when it is chosen, so the G4
 * needs no compositor for it and redraws cost one copy.
 *
 *   g4-shell                  run the desktop
 *   g4-shell --wallpaper FILE change the wallpaper of the one that is running
 *   g4-shell --about          show "About This PowerBook" (or iMac, Power Mac...)
 *   g4-shell --open WINDOW    open update, about, wallpaper, activity, search, screenshot,
 *                             record, launchpad or wifi in the one that is running; or have it read
 *                             again what System Settings changed: dock (the Dock's size),
 *                             clock (the clock's options, the time zone), menubar (the menu
 *                             bar's battery and processor items), shortcuts (the keys) or
 *                             hotcorners
 *
 * G4 Linux 27 adds screenshots by the keys and screen recording (capture.h: Command-Shift-3,
 * 4 and 5), Search (search.h: Command-Space), folders in the Dock (stacks.h) and
 * programs kept in it (keep.h).
 *
 * Settings: ~/.config/g4linux/{wallpaper,dock.conf,menu.conf,screenshot}; the defaults
 * are in /usr/share/g4linux/shell.
 */
#define _GNU_SOURCE
#include <sys/wait.h>
#include <gtk/gtk.h>
#include <gio/gdesktopappinfo.h>
#include <gdk/gdkx.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/XF86keysym.h>
#include <X11/extensions/Xrandr.h>
#include <X11/extensions/shape.h>
#include <cairo-xlib.h>
#include <alsa/asoundlib.h>
#include "volume.h"
#include "brightness.h"
#include "g4tr.h"
#include "g4battery.h"
#include "g4ready.h"
#include "geforce.h"
#include <glib/gstdio.h>
#include <glib-unix.h>
#include <unistd.h>
#include <errno.h>
#include <glob.h>
#include <math.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>

#define DATA "/usr/share/g4linux"
#define BAR bar_h             /* height of the menu bar: 22, more with larger text (bar_measure) */
static int bar_h = 22;
static gboolean bar_measure(void);
static void on_text_size(GObject *o, GParamSpec *p, gpointer u);
#define ICON icon_px          /* a Dock icon, with its margins (37 at first) */
#define ICON_SRC 192          /* the largest an icon's picture is kept, and magnified to */
#define GAP 1                 /* between icons */
#define PAD 6                 /* around them */
#define DOCK_H (ICON + 2 * PAD)
#define TAG_ROOM 34            /* above the magnified icons, for the name of the one under the pointer */
#define DOCK_UP (dock_classic ? 5 : 0)   /* Classic floats this far above the screen's edge; Modern sits on it */
/* The Dock's look (~/.config/g4linux/dock-style, Style=classic or modern): classic is
 * a flatter bar with nearly square corners, darker glass and a small triangle under
 * each open program; modern is a rounded, lighter one. */
static gboolean dock_classic = FALSE;   /* the modern Dock (Modern) by default; Classic in System Settings */
static int dock_shade = 20;   /* the glass, 0 (light, frosted white) to 100 (dark, smoky): Shade= in dock-style */
static gboolean dock_shade_chosen;   /* (Shade= set: else Dark starts the glass smoky) */
#define RADIUS (dock_classic ? 6 : 7)   /* Modern: the top corners only */

/* The main display: the one with the menu bar and the Dock (RandR's primary output, or
 * the one at the screen's top left), MX, MY its place and SW, SH its size; RW, RH the
 * whole screen, every display of it. With one display they're the same. */
static int SW, SH, MX, MY, RW, RH;
static int screen_home_w, screen_home_h;   /* the screen's size at login (screen_settled) */            /* the screen */
/* The Dock's size and magnification (Dock Preferences: ~/.config/g4linux/dock-size).
 * At first a small Dock that magnifies the icon under the pointer to 75. */
static int icon_px = 37, mag_px = 75;
static int icon_want = 37;             /* the size chosen: icon_px is less where a Dock at the side has more icons than fit */
/* Which edge of the main display the Dock is at, and whether it's out of the way until the pointer comes there
 * (~/.config/g4linux/dock-place: Side=bottom, left or right; Hide=yes; without the file, at the bottom, and it stays). */
enum { SIDE_BOTTOM, SIDE_LEFT, SIDE_RIGHT };
static int dock_side = SIDE_BOTTOM;
static int dock_bx, dock_head;         /* the room either side and above the bar, for magnifying */
static double dock_px = -1, dock_last = -1, mag_amount; /* the pointer along the bar (and where it last was); how far magnified (0..1) */
static gboolean dock_still;
static int kn_dock_item = -1;             /* the icon the keyboard has chosen: ringed (keynav.h) */
static int drop_hi = -1;                  /* the icon a drag would drop on: darkened (stacks.h) */   /* no magnifying (Launchpad's up, with a hole for the bar only) */
static Display *dpy;
static Window root;
static gboolean hardware_test; /* G4_SHELL_TEST: sample battery, Wi-Fi and volume */

/* ------------------------------------------------------------------ X11 -- */

static Atom atom(const char *name) { return XInternAtom(dpy, name, False); }

/* A window property that is a list of 32-bit values. Free with XFree. */
static unsigned long *prop(Window w, const char *name, unsigned long *n)
{
	Atom type;
	int format;
	unsigned long left;
	unsigned char *data = NULL;
	*n = 0;
	gdk_x11_display_error_trap_push(gdk_display_get_default());
	if (XGetWindowProperty(dpy, w, atom(name), 0, 1 << 20, False, AnyPropertyType, &type,
			       &format, n, &left, &data) != Success || format != 32) {
		if (data)
			XFree(data);
		data = NULL;
		*n = 0;
	}
	gdk_x11_display_error_trap_pop_ignored(gdk_display_get_default());
	return (unsigned long *)data;
}

/* ---- Light or Dark, and the accent ----
 * g4-settingsd sets _G4_APPEARANCE on the root window ("dark accent=#0a74e0 mode=auto tint=blue apps=1") when the look
 * changes, and only then: the root's property changes come here already (on_root_event), so reading it
 * costs nothing. What GTK draws (menus, pop-ups, the theme's colour names in CSS) follows by itself; what the
 * shell draws itself (the bar's and the Dock's glass, Stacks, Search, notifications) reads this. */
static gboolean look_dark;
static double accent_rgb[3] = {.04, .47, .94};   /* G4 Linux's blue, until told otherwise */
/* The accent's name, for the pictures that follow it (Files, the folders, the Trash), and whether
 * every app of ours takes it too (Tint app icons): icon_named looks for those first. */
static char look_tint[16];
static gboolean look_apps;

/* the word after `key` in look, if it's letters only (it becomes part of a path) */
static void look_word(const char *look, const char *key, char *out, gsize size)
{
	const char *a = strstr(look, key);
	gsize i = 0;
	for (a = a ? a + strlen(key) : ""; g_ascii_islower(a[i]) && i < size - 1; i++)
		out[i] = a[i];
	out[i] = 0;
}

/* TRUE if it changed */
static gboolean read_look(void)
{
	Atom type;
	int format;
	unsigned long n = 0, left;
	unsigned char *data = NULL;
	gboolean dark = FALSE;
	double acc[3] = {.04, .47, .94};
	char tint[sizeof look_tint] = "";
	gboolean apps = FALSE;
	gdk_x11_display_error_trap_push(gdk_display_get_default());
	if (XGetWindowProperty(dpy, root, atom("_G4_APPEARANCE"), 0, 64, False, AnyPropertyType, &type, &format, &n,
			       &left, &data) == Success && data && format == 8) {
		g_autofree char *look = g_strndup((const char *)data, n);
		dark = g_str_has_prefix(look, "dark");
		look_word(look, " tint=", tint, sizeof tint);
		apps = *tint && strstr(look, " apps=1");
		const char *a = strstr(look, "accent=#");
		unsigned int c;
		if (a && sscanf(a + 8, "%6x", &c) == 1) {
			acc[0] = (c >> 16 & 255) / 255.0;
			acc[1] = (c >> 8 & 255) / 255.0;
			acc[2] = (c & 255) / 255.0;
		}
	}
	if (data)
		XFree(data);
	gdk_x11_display_error_trap_pop_ignored(gdk_display_get_default());
	gboolean changed = dark != look_dark || memcmp(acc, accent_rgb, sizeof acc) || strcmp(tint, look_tint) || apps != look_apps;
	look_dark = dark;
	look_apps = apps;
	g_strlcpy(look_tint, tint, sizeof look_tint);
	memcpy(accent_rgb, acc, sizeof acc);
	return changed;
}

/* the accent, at alpha A */
static void set_accent(cairo_t *cr, double a)
{
	cairo_set_source_rgba(cr, accent_rgb[0], accent_rgb[1], accent_rgb[2], a);
}

/* LIGHT or DARK (0xrrggbb, as the look is), at alpha A */
static void set_look(cairo_t *cr, guint32 light, guint32 dark, double a)
{
	guint32 c = look_dark ? dark : light;
	cairo_set_source_rgba(cr, (c >> 16 & 255) / 255.0, (c >> 8 & 255) / 255.0, (c & 255) / 255.0, a);
}

static gboolean has_atom(Window w, const char *name, const char *value)
{
	unsigned long n;
	unsigned long *v = prop(w, name, &n);
	gboolean yes = FALSE;
	for (unsigned long i = 0; v && i < n; i++)
		yes |= v[i] == atom(value);
	if (v)
		XFree(v);
	return yes;
}

static Window active_window(void)
{
	unsigned long n, *v = prop(root, "_NET_ACTIVE_WINDOW", &n);
	Window w = v && n ? v[0] : None;
	if (v)
		XFree(v);
	return w;
}

static char *window_title(Window w)
{
	Atom type;
	int format;
	unsigned long n, left;
	unsigned char *data = NULL;
	char *t = NULL;
	gdk_x11_display_error_trap_push(gdk_display_get_default());
	if (XGetWindowProperty(dpy, w, atom("_NET_WM_NAME"), 0, 1024, False, atom("UTF8_STRING"),
			       &type, &format, &n, &left, &data) == Success && data && n)
		t = g_strndup((char *)data, n);
	if (data)
		XFree(data);
	if (!t) {
		char *name = NULL;
		if (XFetchName(dpy, w, &name) && name) {
			t = g_locale_to_utf8(name, -1, NULL, NULL, NULL);
			XFree(name);
		}
	}
	gdk_x11_display_error_trap_pop_ignored(gdk_display_get_default());
	return t ? t : g_strdup(_("Window"));
}

static void window_class(Window w, char **name, char **class)
{
	XClassHint h = {0};
	*name = *class = NULL;
	gdk_x11_display_error_trap_push(gdk_display_get_default());
	if (XGetClassHint(dpy, w, &h)) {
		*name = g_strdup(h.res_name);
		*class = g_strdup(h.res_class);
		XFree(h.res_name);
		XFree(h.res_class);
	}
	gdk_x11_display_error_trap_pop_ignored(gdk_display_get_default());
}

static void tell(Window w, const char *what, long a, long b, long c)
{
	XEvent e = {.xclient = {.type = ClientMessage, .window = w, .message_type = atom(what), .format = 32}};
	e.xclient.data.l[0] = a;
	e.xclient.data.l[1] = b;
	e.xclient.data.l[2] = c;
	gdk_x11_display_error_trap_push(gdk_display_get_default());
	XSendEvent(dpy, root, False, SubstructureNotifyMask | SubstructureRedirectMask, &e);
	gdk_x11_display_error_trap_pop_ignored(gdk_display_get_default());
}
static void activate(Window w) { tell(w, "_NET_ACTIVE_WINDOW", 2, gtk_get_current_event_time(), 0); }
static void close_window(Window w) { tell(w, "_NET_CLOSE_WINDOW", gtk_get_current_event_time(), 2, 0); }

/* A UTF-8 property of a window, or NULL. */
static char *utf8_prop(Window w, const char *name)
{
	Atom type;
	int format;
	unsigned long n, left;
	unsigned char *data = NULL;
	char *t = NULL;
	gdk_x11_display_error_trap_push(gdk_display_get_default());
	if (XGetWindowProperty(dpy, w, atom(name), 0, 256, False, atom("UTF8_STRING"), &type, &format, &n, &left, &data) == Success
	    && data && n)
		t = g_strndup((char *)data, n);
	if (data)
		XFree(data);
	gdk_x11_display_error_trap_pop_ignored(gdk_display_get_default());
	return t;
}

/* Settings > Accessibility > Reduce motion ("motion=reduced" in _G4_ACCESS): the Dock's icons don't hop,
 * Launchpad opens, turns its pages and closes at once, and notifications and the screenshot's picture
 * don't slide. Kept; asked again when the property changes (on_root). */
static int motion_said = -1;
static gboolean motion_reduced(void)
{
	if (motion_said < 0) {
		g_autofree char *s = utf8_prop(DefaultRootWindow(dpy), "_G4_ACCESS");
		motion_said = s && strstr(s, "motion=reduced");
	}
	return motion_said;
}

/* The session bus (the one GLib shares: the badges' too). */
static GDBusConnection *session_bus(void)
{
	static GDBusConnection *c;
	if (!c)
		c = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
	return c;
}
static void minimise(Window w)
{
	gdk_x11_display_error_trap_push(gdk_display_get_default());
	XIconifyWindow(dpy, w, DefaultScreen(dpy));
	gdk_x11_display_error_trap_pop_ignored(gdk_display_get_default());
}

/* Is this a window a person opened, rather than a panel? */
static gboolean ordinary(Window w)
{
	return !has_atom(w, "_NET_WM_WINDOW_TYPE", "_NET_WM_WINDOW_TYPE_DOCK")
		&& !has_atom(w, "_NET_WM_WINDOW_TYPE", "_NET_WM_WINDOW_TYPE_DESKTOP")
		&& !has_atom(w, "_NET_WM_STATE", "_NET_WM_STATE_SKIP_TASKBAR");
}

/* Is the window still open? */
static gboolean still_open(Window w)
{
	unsigned long n, *v = prop(root, "_NET_CLIENT_LIST", &n);
	gboolean yes = FALSE;
	for (unsigned long i = 0; v && i < n; i++)
		yes |= v[i] == w;
	if (v)
		XFree(v);
	return yes;
}

static void reserve(GtkWidget *w, long left, long right, long top, long bottom)
{
	/* (A strut counts from the whole screen's edge, along a range of it: on two displays
	 * the main one's top or foot can be inside the screen, so the room reaches in that
	 * much further, and along the main display only.) */
	long l = left ? MX + left : 0, r = right ? RW - (MX + SW) + right : 0;
	long t = top ? MY + top : 0, b = bottom ? RH - (MY + SH) + bottom : 0;
	long s[12] = {l, r, t, b, left ? MY : 0, left ? MY + SH - 1 : 0, right ? MY : 0, right ? MY + SH - 1 : 0,
		      top ? MX : 0, top ? MX + SW - 1 : 0, bottom ? MX : 0, bottom ? MX + SW - 1 : 0};
	Window x = GDK_WINDOW_XID(gtk_widget_get_window(w));
	XChangeProperty(dpy, x, atom("_NET_WM_STRUT"), XA_CARDINAL, 32, PropModeReplace, (unsigned char *)s, 4);
	XChangeProperty(dpy, x, atom("_NET_WM_STRUT_PARTIAL"), XA_CARDINAL, 32, PropModeReplace, (unsigned char *)s, 12);
}

/* ------------------------------------------------------------- Programs -- */

#include "lastwords.h"

static gboolean ready_take(const char *cmd);     /* (ready.h) */

static void run(const char *cmd)
{
	if (ready_take(cmd))
		return;                         /* (started ahead of time: only shown) */
	if (g_str_has_prefix(cmd, "g4-shell --open ") && !strpbrk(cmd + 16, " ;|&")) {
		/* One of g4-shell's own (Launchpad, from the Dock, Search or the Programs menu):
		 * asked of itself, as another program would, without starting a second g4-shell
		 * to ask (a fifth of a second on a G4). */
		const char *what = cmd + strlen("g4-shell --open ");
		XChangeProperty(dpy, root, atom("_G4_OPEN"), XA_STRING, 8, PropModeReplace, (const unsigned char *)what, strlen(what));
		return;
	}
	words_run(cmd);
}

static char *settings_file(const char *name) { return g_build_filename(g_get_user_config_dir(), "g4linux", name, NULL); }

/* A settings file: the person's own, or ours. */
static GKeyFile *settings(const char *name)
{
	GKeyFile *k = g_key_file_new();
	g_autofree char *own = settings_file(name);
	g_autofree char *ours = g_build_filename(DATA "/shell", name, NULL);
	if (!g_key_file_load_from_file(k, own, G_KEY_FILE_NONE, NULL))
		g_key_file_load_from_file(k, ours, G_KEY_FILE_NONE, NULL);
	return k;
}

/* ------------------------------------------------- Wallpaper and glass -- */

#include "glass.h"
#include "g4glass.h"

static char *wall_file;

/* The wallpaper as the root window's background too, for programs that draw
 * on it. The picture is made on a connection of its own that the X server
 * keeps after it closes, as wallpaper setters agree (Esetroot's convention):
 * whoever changes the wallpaper next frees it by killing its owner, as
 * Window Maker's wmsetbg did. Made on the shell's own connection, the owner
 * killed would be the shell. (g4-wm sets no wallpaper of its own.) */
/* The picture at a size of its own: another display's wallpaper (the main one's is wall). */
static cairo_surface_t *picture_at(const char *file, int w, int h)
{
	g_autofree char *dir = g_path_get_dirname(file), *base = g_path_get_basename(file);
	g_autofree char *large = g_build_filename(dir, "large", base, NULL);
	g_autoptr(GdkPixbuf) p = gdk_pixbuf_new_from_file((w > 1024 || h > 768) && g_file_test(large, G_FILE_TEST_EXISTS) ? large : file, NULL);
	if (!p || w <= 0 || h <= 0)
		return NULL;
	cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, w, h);
	cairo_t *cr = cairo_create(s);
	double pw = gdk_pixbuf_get_width(p), ph = gdk_pixbuf_get_height(p), k = MAX(w / pw, h / ph);
	cairo_translate(cr, (w - pw * k) / 2, (h - ph * k) / 2);
	cairo_scale(cr, k, k);
	gdk_cairo_set_source_pixbuf(cr, p, 0, 0);
	cairo_paint(cr);
	cairo_destroy(cr);
	return s;
}

static void put_on_root(void)
{
	Display *own = XOpenDisplay(DisplayString(dpy));
	if (!own)
		return;
	int scr = DefaultScreen(own);
	Window r = DefaultRootWindow(own);
	Atom xroot = XInternAtom(own, "_XROOTPMAP_ID", False), eroot = XInternAtom(own, "ESETROOT_PMAP_ID", False);
	XSetCloseDownMode(own, RetainPermanent);
	Pixmap pm = XCreatePixmap(own, r, RW, RH, DefaultDepth(own, scr));
	cairo_surface_t *xs = cairo_xlib_surface_create(own, pm, DefaultVisual(own, scr), RW, RH);
	cairo_t *cr = cairo_create(xs);
	/* Each display its own picture of the wallpaper; black between
	 * displays of different sizes, where nothing shows. */
	if (RW != SW || RH != SH) {
		cairo_set_source_rgb(cr, 0, 0, 0);
		cairo_paint(cr);
		GdkDisplay *d = gdk_display_get_default();
		for (int i = 0, n = gdk_display_get_n_monitors(d); i < n && wall_file; i++) {
			GdkRectangle g;
			gdk_monitor_get_geometry(gdk_display_get_monitor(d, i), &g);
			if (g.x == MX && g.y == MY && g.width == SW && g.height == SH)
				continue;           /* (the main one, and its mirrors: below) */
			cairo_surface_t *s = picture_at(wall_file, g.width, g.height);
			if (s) {
				cairo_set_source_surface(cr, s, g.x, g.y);
				cairo_paint(cr);
				cairo_surface_destroy(s);
			}
		}
	}
	cairo_set_source_surface(cr, wall, MX, MY);
	cairo_paint(cr);
	cairo_destroy(cr);
	cairo_surface_flush(xs);
	cairo_surface_destroy(xs);

	/* The picture before, if it was left the same way (both properties name it), is freed. */
	Atom type;
	int format;
	unsigned long n, after;
	unsigned char *a = NULL, *b = NULL;
	if (XGetWindowProperty(own, r, xroot, 0, 1, False, XA_PIXMAP, &type, &format, &n, &after, &a) == Success && a && n == 1 &&
	    XGetWindowProperty(own, r, eroot, 0, 1, False, XA_PIXMAP, &type, &format, &n, &after, &b) == Success && b && n == 1 &&
	    *(Pixmap *)a == *(Pixmap *)b && *(Pixmap *)a != pm)
		XKillClient(own, *(Pixmap *)a);
	if (a)
		XFree(a);
	if (b)
		XFree(b);

	XSetWindowBackgroundPixmap(own, r, pm);
	XChangeProperty(own, r, xroot, XA_PIXMAP, 32, PropModeReplace, (unsigned char *)&pm, 1);
	XChangeProperty(own, r, eroot, XA_PIXMAP, 32, PropModeReplace, (unsigned char *)&pm, 1);
	XClearWindow(own, r);
	XCloseDisplay(own);
}

/* ----------------------------------------------------------------- Dock -- */

typedef struct Stack Stack;   /* a folder in the Dock (stacks.h) */
typedef struct {
	char *name, *cmd, **match;
	gboolean pinned, trash;
	cairo_surface_t *icon;
	char *icon_name;                /* the name it came from, to load it again in another accent; NULL: its own window's */
	GArray *wins;           /* Window */
	char *bus, *path;       /* a GTK program's place on the session bus, while it runs (item_note_bus) */
	guint watch;
	int x;                  /* its left edge in the Dock (its top, in a Dock at the side) */
	int hop;                /* frames left of its launch hop */
	guint number;           /* its own, never given twice: what an open menu keeps of it (app_add) */
	char *launcher;         /* the .desktop file it came from, if it did (keep.h) */
	Stack *stack;           /* a folder's, on the Dock's right */
} Item;

static void stack_open(Item *it);
static void stack_menu(Item *it, GtkWidget *menu);
static void stack_free(Stack *s);
static void stacks_draw_drop(cairo_t *cr, double *x, double *size);
static void stacks_have_pictures(void);
static void badge_draw(cairo_t *cr, Item *it, double x, double y, double size);
static gboolean badge_box(Item *it, double x, double y, double size, cairo_rectangle_int_t *q);
static guint right_start(void);
static gboolean launcher_gone(const char *launcher, const char *cmd);
static void item_unkeep(Item *it);

static GtkWidget *dock;
static cairo_surface_t *dock_glass;
static GPtrArray *items;
static int dock_w, hover = -1, pressed = -1;

/* An icon's picture: a square in the pixels of its file (128 for most), the picture in its middle, so that it's
 * scaled only once, to the size it's drawn at (icon_image, icon_paint). A larger one is made ICON_SRC. */
static cairo_surface_t *icon_from_pixbuf(GdkPixbuf *p)
{
	int w = gdk_pixbuf_get_width(p), h = gdk_pixbuf_get_height(p), most = MAX(w, h);
	int side = CLAMP(most, 42, ICON_SRC);   /* (a small picture isn't blown up past 1.25 at the Dock's own size, 52) */
	cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, side, side);
	cairo_t *cr = cairo_create(s);
	if (most > side) {
		double k = (double)side / most;
		cairo_translate(cr, (side - w * k) / 2, (side - h * k) / 2);
		cairo_scale(cr, k, k);
		gdk_cairo_set_source_pixbuf(cr, p, 0, 0);
		cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BEST);
	} else
		gdk_cairo_set_source_pixbuf(cr, p, (side - w) / 2, (side - h) / 2);
	cairo_paint(cr);
	cairo_destroy(cr);
	return s;
}

static int icon_side(cairo_surface_t *icon) { return cairo_image_surface_get_width(icon); }

/* An icon px pixels large: smaller with the good filter, larger with the best. */
static cairo_surface_t *icon_image(cairo_surface_t *icon, int px)
{
	cairo_surface_t *img = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, px, px);
	cairo_t *c = cairo_create(img);
	int side = icon_side(icon);
	cairo_scale(c, (double)px / side, (double)px / side);
	cairo_set_source_surface(c, icon, 0, 0);
	cairo_pattern_set_filter(cairo_get_source(c), px > side ? CAIRO_FILTER_BEST : CAIRO_FILTER_GOOD);
	cairo_paint(c);
	cairo_destroy(c);
	return img;
}

/* The same, straight onto a picture that's being drawn. */
static void icon_paint(cairo_t *cr, cairo_surface_t *icon, double x, double y, int px)
{
	int side = icon_side(icon);
	cairo_surface_t *img = px > side ? icon_image(icon, px) : NULL;
	cairo_save(cr);
	cairo_translate(cr, x, y);
	if (!img)
		cairo_scale(cr, (double)px / side, (double)px / side);
	cairo_set_source_surface(cr, img ? img : icon, 0, 0);
	cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
	cairo_paint(cr);
	cairo_restore(cr);
	if (img)
		cairo_surface_destroy(img);
}

static cairo_surface_t *launchpad_icon(void);

/* The picture of `name` in the accent's colour, if it has one: icons/tint/ACCENT (every app of ours,
 * when they are tinted), then icons/accent/ACCENT (Files, the folders, the Trash). */
static GdkPixbuf *icon_tinted(const char *name)
{
	if (!*look_tint)
		return NULL;
	if (name[0] == '/')
		return NULL;
	const char *n = g_str_has_prefix(name, "g4-") ? name + 3 : name;
	const char *in[] = {look_apps ? "tint" : NULL, "accent"};
	for (guint i = 0; i < G_N_ELEMENTS(in); i++) {
		g_autofree char *f = in[i] ? g_strconcat(DATA "/icons/", in[i], "/", look_tint, "/", n, ".png", NULL) : NULL;
		GdkPixbuf *p = f && g_file_test(f, G_FILE_TEST_EXISTS) ? gdk_pixbuf_new_from_file(f, NULL) : NULL;
		if (p)
			return p;
	}
	return NULL;
}

static void each_launcher(void (*fn)(const char *path, GKeyFile *k));

/* The kind of program a launcher's Categories make it: our tile of that kind (g4-genre-...),
 * or NULL. The first that fits, the particular before the general. */
static const char *kind_of(char **categories)
{
	static const char *const kinds[][2] = {
		{"Emulator", "emulator"}, {"BoardGame", "board"}, {"CardGame", "cards"}, {"Shooter", "shooter"},
		{"StrategyGame", "strategy"}, {"AdventureGame", "adventure"}, {"RolePlaying", "adventure"},
		{"BlocksGame", "puzzle"}, {"LogicGame", "puzzle"}, {"Game", "arcade"},
		{"Utility", "tool"}, {"System", "tool"}, {"Settings", "tool"}, {"Development", "tool"},
	};
	for (guint i = 0; categories && i < G_N_ELEMENTS(kinds); i++)
		if (g_strv_contains((const char *const *)categories, kinds[i][0]))
			return kinds[i][1];
	return NULL;
}

static const char *instead_file, *instead_kind;

static void instead_note(const char *path, GKeyFile *k)
{
	(void)path;
	g_autofree char *icon = instead_kind ? NULL : g_key_file_get_string(k, "Desktop Entry", "Icon", NULL);
	if (g_strcmp0(icon, instead_file))
		return;
	g_auto(GStrv) c = g_key_file_get_string_list(k, "Desktop Entry", "Categories", NULL, NULL);
	instead_kind = kind_of(c);
}

/* A launcher gave its picture's path (xmahjongg.gif, dosbox.ico) and that file is missing or
 * can't be read: the icon theme's by the same name, else our tile for its kind of program. */
static GdkPixbuf *icon_instead(const char *file)
{
	GtkIconTheme *t = gtk_icon_theme_get_default();
	g_autofree char *name = g_path_get_basename(file);
	char *dot = strrchr(name, '.');
	if (dot && dot != name)
		*dot = 0;
	GdkPixbuf *p = gtk_icon_theme_load_icon(t, name, 128, GTK_ICON_LOOKUP_FORCE_SIZE, NULL);
	if (p)
		return p;
	instead_file = file, instead_kind = NULL;
	each_launcher(instead_note);
	instead_file = NULL;
	g_autofree char *tile = instead_kind ? g_strconcat("g4-genre-", instead_kind, NULL) : NULL;
	return tile ? gtk_icon_theme_load_icon(t, tile, 128, GTK_ICON_LOOKUP_FORCE_SIZE, NULL) : NULL;
}

static cairo_surface_t *icon_named(const char *name)
{
	/* The Mac's own picture if this system has it (a personal build), then the
	 * icon package's (g4linux/icons), then G4 Linux's, then the icon
	 * theme's. Launchpad (and the Dock, for a program running that it doesn't keep) asks
	 * by the program's own icon name, g4-files or g4-store: the Dock's picture of it,
	 * files or store, comes first then, so each program has one picture everywhere. */
	/* A menu's program that has no launcher is asked for by what it runs (search.h): those
	 * whose picture goes by another name. */
	static const char *const alias[][2] = {
		{"g4-text", "g4-editor"}, {"g4-archive", "g4-archives"},
		{"g4-help", "help-browser"},
	};
	for (guint i = 0; i < G_N_ELEMENTS(alias); i++)
		if (!strcmp(name, alias[i][0])) {
			name = alias[i][1];
			break;
		}
	/* The Dock's list has Photos and Videos by their files: the same pictures as by their names. */
	const char *file = name[0] == '/' ? name : NULL;
	g_autofree char *base = NULL;
	if (file && g_str_has_prefix(file, "/usr/share/icons/hicolor/") && g_str_has_suffix(file, ".png")) {
		base = g_path_get_basename(file);
		base[strlen(base) - 4] = 0;
		name = base;
	}
	g_autofree char *mac = g_strconcat(DATA "/icons/mac/", name, ".png", NULL);
	g_autofree char *dock = g_strconcat(DATA "/icons/dock/", name, ".png", NULL);
	g_autofree char *ours = g_strconcat(DATA "/icons/apps/", name, ".png", NULL);
	gboolean g4 = g_str_has_prefix(name, "g4-") && name[3];
	g_autofree char *mac_short = g4 ? g_strconcat(DATA "/icons/mac/", name + 3, ".png", NULL) : NULL;
	g_autofree char *dock_short = g4 ? g_strconcat(DATA "/icons/dock/", name + 3, ".png", NULL) : NULL;
	g_autoptr(GdkPixbuf) p = NULL;
	if (name[0] != '/' && g_file_test(mac, G_FILE_TEST_EXISTS))
		p = gdk_pixbuf_new_from_file(mac, NULL);
	else if (mac_short && g_file_test(mac_short, G_FILE_TEST_EXISTS))
		p = gdk_pixbuf_new_from_file(mac_short, NULL);
	else if ((p = icon_tinted(name)))
		;
	else if (name[0] != '/' && g_file_test(dock, G_FILE_TEST_EXISTS))
		p = gdk_pixbuf_new_from_file(dock, NULL);
	else if (dock_short && g_file_test(dock_short, G_FILE_TEST_EXISTS))
		p = gdk_pixbuf_new_from_file(dock_short, NULL);
	else if (file && g_file_test(file, G_FILE_TEST_EXISTS))
		p = gdk_pixbuf_new_from_file(file, NULL);
	else if (g_file_test(ours, G_FILE_TEST_EXISTS))
		p = gdk_pixbuf_new_from_file(ours, NULL);
	else if (name[0] != '/')
		p = gtk_icon_theme_load_icon(gtk_icon_theme_get_default(), name, 128, GTK_ICON_LOOKUP_FORCE_SIZE, NULL);
	if (!p && file)
		p = icon_instead(file);
	if (!p && !strcmp(name, "launchpad"))
		return launchpad_icon();          /* (drawn, when the icon set hasn't one: launchpad.h) */
	return p ? icon_from_pixbuf(p) : NULL;
}

/* The picture a program gives its own window. */
static cairo_surface_t *icon_of_window(Window w)
{
	unsigned long n, *v = prop(w, "_NET_WM_ICON", &n);
	unsigned long *best = NULL;
	for (unsigned long i = 0; v && i + 2 < n && v[i] && v[i + 1];) {
		if (v[i + 1] > (n - i - 2) / v[i])      /* more than is there (the sizes multiplied can pass 32 bits) */
			break;
		unsigned long size = v[i] * v[i + 1];
		if (!best || (v[i] > best[0] && best[0] < 64) || (v[i] < best[0] && v[i] >= 48))
			best = v + i;
		i += 2 + size;
	}
	cairo_surface_t *out = NULL;
	if (best) {
		int W = best[0], H = best[1];
		g_autoptr(GdkPixbuf) p = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, W, H);
		guchar *px = gdk_pixbuf_get_pixels(p);
		int stride = gdk_pixbuf_get_rowstride(p);
		for (int y = 0; y < H; y++)
			for (int x = 0; x < W; x++) {
				unsigned long c = best[2 + y * W + x];
				guchar *q = px + y * stride + x * 4;
				q[0] = c >> 16; q[1] = c >> 8; q[2] = c; q[3] = c >> 24;
			}
		out = icon_from_pixbuf(p);
	}
	if (v)
		XFree(v);
	return out;
}

/* The launchers in /Applications, by the program each runs: the names and
 * icons to show for windows the Dock has no item of its own for. */
typedef struct { char *name, *icon, *path; } Known;
static GHashTable *known;

static char *program_of(const char *exec)
{
	g_auto(GStrv) argv = NULL;
	if (!exec || !g_shell_parse_argv(exec, NULL, &argv, NULL))
		return NULL;
	int i = 0;
	if (argv[i] && g_str_has_suffix(argv[i], "g4-run"))
		i += 2;                               /* g4-run SET PROGRAM ... */
	while (argv[i] && strchr(argv[i], '=') && argv[i][0] != '-')
		i++;                                  /* VAR=value PROGRAM */
	return argv[i] ? g_path_get_basename(argv[i]) : NULL;
}

static void known_free(Known *k)
{
	g_free(k->name);
	g_free(k->icon);
	g_free(k->path);
	g_free(k);
}

/* The Applications folder: G4 Linux's own launchers, and one for each
 * program installed (g4-applications-sync keeps it), system tools in Utilities.
 * (G4_APPLICATIONS: another, for the tests.) */
static const char *applications_dir(void)
{
	const char *d = g_getenv("G4_APPLICATIONS");
	return d && *d ? d : "/Applications";
}

static void each_launcher(void (*fn)(const char *path, GKeyFile *k))
{
	g_autofree char *util = g_build_filename(applications_dir(), "Utilities", NULL);
	const char *dirs[] = {applications_dir(), util};
	for (guint d = 0; d < G_N_ELEMENTS(dirs); d++) {
		GDir *dir = g_dir_open(dirs[d], 0, NULL);
		const char *n;
		while (dir && (n = g_dir_read_name(dir))) {
			if (!g_str_has_suffix(n, ".desktop"))
				continue;
			g_autofree char *path = g_build_filename(dirs[d], n, NULL);
			g_autoptr(GKeyFile) k = g_key_file_new();
			if (g_key_file_load_from_file(k, path, G_KEY_FILE_NONE, NULL))
				fn(path, k);
		}
		if (dir)
			g_dir_close(dir);
	}
}

static void learn(const char *path, GKeyFile *k)
{
	g_autofree char *exec = g_key_file_get_string(k, "Desktop Entry", "Exec", NULL);
	char *prog = program_of(exec);
	if (!prog || !strcmp(prog, "g4-terminal") || !strcmp(prog, "xfce4-terminal") || g_hash_table_contains(known, prog)) {
		g_free(prog);
		return;
	}
	Known *it = g_new0(Known, 1);
	it->name = g_key_file_get_locale_string(k, "Desktop Entry", "Name", NULL, NULL);
	it->icon = g_key_file_get_string(k, "Desktop Entry", "Icon", NULL);
	it->path = g_strdup(path);
	g_hash_table_insert(known, prog, it);
}

/* Every .desktop file installed, by the four things a window's class may match, best
 * first: "w:" the class it gives itself (StartupWMClass), "i:" its file's name
 * ("org.remmina.Remmina"), "l:" the last part of that, "p:" the program it runs. All are
 * read once, the first time /Applications has no answer (on a G4 that's slow), and again
 * only after a program is installed or removed. */
static GHashTable *app_infos;

/* A program installed or removed: read them again, once a window asks. */
static void on_apps_changed(GAppInfoMonitor *m, gpointer u)
{
	(void)m; (void)u;
	g_clear_pointer(&known, g_hash_table_unref);
	g_clear_pointer(&app_infos, g_hash_table_unref);
}

/* (Called before either table is first read.) */
static void apps_watch(void)
{
	static GAppInfoMonitor *mon;
	if (mon)
		return;
	mon = g_app_info_monitor_get();
	g_signal_connect(mon, "changed", G_CALLBACK(on_apps_changed), NULL);
}

static void app_info_note(const char *by, const char *what, GDesktopAppInfo *d)
{
	if (!what || !*what)
		return;
	g_autofree char *low = g_ascii_strdown(what, -1);
	char *key = g_strconcat(by, low, NULL);
	if (g_hash_table_contains(app_infos, key))
		g_free(key);
	else
		g_hash_table_insert(app_infos, key, g_object_ref(d));
}

static const char *last_part(const char *s)
{
	const char *dot = strrchr(s, '.');
	return dot && dot[1] ? dot + 1 : s;
}

static void app_infos_read(void)
{
	apps_watch();
	app_infos = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_object_unref);
	GList *all = g_app_info_get_all();
	for (GList *l = all; l; l = l->next) {
		if (!G_IS_DESKTOP_APP_INFO(l->data))
			continue;
		GDesktopAppInfo *d = l->data;
		app_info_note("w:", g_desktop_app_info_get_startup_wm_class(d), d);
		if (!g_app_info_should_show(l->data))   /* (helpers: "Remmina Connect") */
			continue;
		g_autofree char *id = g_strdup(g_app_info_get_id(l->data));
		if (id && g_str_has_suffix(id, ".desktop"))
			id[strlen(id) - strlen(".desktop")] = 0;
		app_info_note("i:", id, d);
		app_info_note("l:", id ? last_part(id) : NULL, d);
		/* (A program run in Terminal has Terminal's window.) */
		g_autofree char *prog = program_of(g_app_info_get_commandline(l->data));
		if (prog && strcmp(prog, "g4-terminal") && strcmp(prog, "xfce4-terminal"))
			app_info_note("p:", prog, d);
	}
	g_list_free_full(all, g_object_unref);
}

/* The .desktop file for a window's class or name, or NULL. (The table's own.) */
static GDesktopAppInfo *app_info_find(const char *rname, const char *class)
{
	if (!app_infos)
		app_infos_read();
	static const char *const how[] = {"w:", "i:", "l:", "p:"};
	const char *by[] = {class, rname};
	for (guint h = 0; h < G_N_ELEMENTS(how); h++)
		for (guint i = 0; i < G_N_ELEMENTS(by); i++) {
			if (!by[i] || !*by[i])
				continue;
			g_autofree char *low = g_ascii_strdown(how[h][0] == 'l' ? last_part(by[i]) : by[i], -1);
			g_autofree char *key = g_strconcat(how[h], low, NULL);
			GDesktopAppInfo *d = g_hash_table_lookup(app_infos, key);
			if (d)
				return d;
		}
	return NULL;
}

static Known *known_for(const char *name, const char *class)
{
	if (!known) {
		known = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)known_free);
		each_launcher(learn);
		apps_watch();
	}
	const char *by[] = {name, class};
	for (guint i = 0; i < G_N_ELEMENTS(by); i++) {
		if (!by[i])
			continue;
		/* "org.xfce.mousepad" is mousepad: programs named the reverse-DNS way. */
		g_autofree char *low = g_ascii_strdown(by[i], -1);
		const char *dot = strrchr(low, '.');
		Known *k = g_hash_table_lookup(known, low);
		if (!k && dot && dot[1])
			k = g_hash_table_lookup(known, dot + 1);
		if (k)
			return k;
	}
	/* Not by its program: a wrapper runs it, or it isn't in Applications yet. */
	GDesktopAppInfo *d = app_info_find(name, class);
	if (!d)
		return NULL;
	g_autofree char *key = g_strdup_printf("file:%s", g_app_info_get_id(G_APP_INFO(d)));
	Known *k = g_hash_table_lookup(known, key);
	if (!k) {
		k = g_new0(Known, 1);
		k->name = g_strdup(g_app_info_get_name(G_APP_INFO(d)));
		k->icon = g_desktop_app_info_get_string(d, "Icon");
		k->path = g_app_info_get_commandline(G_APP_INFO(d)) ? g_strdup(g_desktop_app_info_get_filename(d)) : NULL;
		g_hash_table_insert(known, g_steal_pointer(&key), k);
	}
	return k;
}

/* The file browser shows a launcher's name, and runs it without asking, once
 * it has recorded the launcher's checksum. Those in /Applications are the
 * system's own, so record them for this person. */
/* Running from the disc (g4linux.live on the kernel's command line, or
 * G4_LIVE in the environment, for tests)? */
static gboolean live;
static void live_welcome(void);

/* The first time someone logs in: g4-welcome. From the disc, the window that
 * offers to install instead: the greeting is for after installing. */
static gboolean welcome_once(gpointer u)
{
	(void)u;
	g_autofree char *done = settings_file(live ? "live-welcomed" : "welcomed"), *dir = g_path_get_dirname(done);
	if (g_file_test(done, G_FILE_TEST_EXISTS) || (!live && !g_find_program_in_path("g4-welcome")))
		return FALSE;
	g_mkdir_with_parents(dir, 0755);
	g_file_set_contents(done, "", 0, NULL);
	if (live)
		live_welcome();
	else
		run("exec g4-welcome");
	return FALSE;
}

static int untrusted;
static void trust(const char *path, GKeyFile *k)
{
	(void)k;
	g_autofree char *data = NULL;
	gsize len;
	if (!g_file_get_contents(path, &data, &len, NULL))
		return;
	g_autofree char *sum = g_compute_checksum_for_data(G_CHECKSUM_SHA256, (guchar *)data, len);
	g_autoptr(GFile) f = g_file_new_for_path(path);
	g_autoptr(GFileInfo) info = g_file_query_info(f, "metadata::xfce-exe-checksum", G_FILE_QUERY_INFO_NONE, NULL, NULL);
	const char *have = info ? g_file_info_get_attribute_string(info, "metadata::xfce-exe-checksum") : NULL;
	if (!g_strcmp0(have, sum))
		return;
	g_autoptr(GError) err = NULL;
	if (!g_file_set_attribute_string(f, "metadata::xfce-exe-checksum", sum, G_FILE_QUERY_INFO_NONE, NULL, &err)) {
		untrusted++;
		g_printerr("g4-shell: could not mark %s as trusted: %s\n", path, err->message);
	}
}
static gboolean trust_applications(gpointer tries)
{
	untrusted = 0;
	each_launcher(trust);
	/* GVfs may still be starting: try again shortly, a few times. */
	if (untrusted && GPOINTER_TO_INT(tries) < 5)
		g_timeout_add_seconds(3, trust_applications, GINT_TO_POINTER(GPOINTER_TO_INT(tries) + 1));
	return FALSE;
}

static Item *item_new(const char *name, const char *cmd, char **match, cairo_surface_t *icon, gboolean pinned)
{
	static guint numbers;
	Item *it = g_new0(Item, 1);
	it->number = ++numbers;
	it->name = g_strdup(name);
	it->cmd = g_strdup(cmd);
	it->match = match;
	it->icon = icon;             /* (a folder's comes with its stack) */
	it->pinned = pinned;
	it->wins = g_array_new(FALSE, FALSE, sizeof(Window));
	return it;
}

/* Its name as shown: a program's in this Mac's language, a folder's as it is. */
static const char *item_says(const Item *it) { return it->stack ? it->name : _(it->name); }

static void item_forget_bus(Item *it);
static void item_free(Item *it)
{
	item_forget_bus(it);
	g_free(it->name);
	g_free(it->cmd);
	g_strfreev(it->match);
	if (it->icon)
		cairo_surface_destroy(it->icon);
	g_free(it->icon_name);
	g_free(it->launcher);
	g_array_free(it->wins, TRUE);
	stack_free(it->stack);
	g_free(it);
}

/* Running: a window open, or a GTK program still on the bus without one (item_note_bus). */
static gboolean item_running(Item *it) { return it->wins->len || it->bus; }

static gboolean item_matches(Item *it, const char *s)
{
	for (char **m = it->match; s && m && *m; m++)
		if (!g_ascii_strcasecmp(*m, s))
			return TRUE;
	return FALSE;
}

/* WM_WINDOW_ROLE: how one terminal (--role=weechat) differs from another. */
static char *window_role(Window w)
{
	Atom type;
	int format;
	unsigned long n, left;
	unsigned char *data = NULL;
	char *role = NULL;
	gdk_x11_display_error_trap_push(gdk_display_get_default());
	if (XGetWindowProperty(dpy, w, atom("WM_WINDOW_ROLE"), 0, 256, False, XA_STRING, &type, &format, &n, &left,
			       &data) == Success && data && n)
		role = g_strndup((char *)data, n);
	if (data)
		XFree(data);
	gdk_x11_display_error_trap_pop_ignored(gdk_display_get_default());
	return role;
}

/* What the Dock and the menu bar need to know of a window, read once when it's first met
 * and dropped when it leaves the client list: its type, whether it's in the Dock, its role
 * and class, its GTK program's bus name, and the icon geometry last written to it. None of
 * it changes in a window's life, so a desktop switch or a click reads nothing again (the X
 * trace had every window's properties read, and _NET_WM_ICON_GEOMETRY written, each time). */
typedef struct {
	gboolean ordinary;        /* one a person opened, in the Dock (ordinary()'s test) */
	gboolean dock;            /* a panel: the menu bar names a program for any window but these,
				   * helper windows included; the desktop too (Files
				   * draws it, so with it in front the bar says Files) */
	char *role, *name, *class, *bus, *path;
	long geom[4];             /* (all 0: not written yet) */
} WinFacts;

static GHashTable *win_facts;   /* Window -> WinFacts* */

static void win_facts_free(gpointer p)
{
	WinFacts *f = p;
	g_free(f->role);
	g_free(f->name);
	g_free(f->class);
	g_free(f->bus);
	g_free(f->path);
	g_free(f);
}

static WinFacts *facts_for(Window w)
{
	if (!win_facts)
		win_facts = g_hash_table_new_full(NULL, NULL, NULL, win_facts_free);
	WinFacts *f = g_hash_table_lookup(win_facts, GSIZE_TO_POINTER(w));
	if (f)
		return f;
	f = g_new0(WinFacts, 1);
	f->dock = has_atom(w, "_NET_WM_WINDOW_TYPE", "_NET_WM_WINDOW_TYPE_DOCK");
	f->ordinary = !f->dock && !has_atom(w, "_NET_WM_WINDOW_TYPE", "_NET_WM_WINDOW_TYPE_DESKTOP")
		      && !has_atom(w, "_NET_WM_STATE", "_NET_WM_STATE_SKIP_TASKBAR");
	f->role = window_role(w);
	window_class(w, &f->name, &f->class);
	f->bus = utf8_prop(w, "_GTK_UNIQUE_BUS_NAME");
	f->path = utf8_prop(w, "_GTK_APPLICATION_OBJECT_PATH");
	g_hash_table_insert(win_facts, GSIZE_TO_POINTER(w), f);
	return f;
}

/* Those no longer in the client list forgotten (an X window's id may come round again). */
static void facts_keep_only(const unsigned long *v, unsigned long n)
{
	if (!win_facts)
		return;
	GHashTable *now = g_hash_table_new(NULL, NULL);
	for (unsigned long i = 0; v && i < n; i++)
		g_hash_table_add(now, GSIZE_TO_POINTER(v[i]));
	GHashTableIter it;
	gpointer k;
	g_hash_table_iter_init(&it, win_facts);
	while (g_hash_table_iter_next(&it, &k, NULL))
		if (!g_hash_table_contains(now, k))
			g_hash_table_iter_remove(&it);
	g_hash_table_unref(now);
}

/* The Dock's item for a window: by its role, then its name, then its class. */
static Item *item_for(Window w)
{
	WinFacts *f = facts_for(w);
	const char *by[] = {f->role, f->name, f->class};
	for (guint k = 0; k < G_N_ELEMENTS(by); k++)
		for (guint i = 0; by[k] && i < items->len; i++)
			if (item_matches(items->pdata[i], by[k]))
				return items->pdata[i];
	return NULL;
}

/* The Dock window: the bar's width plus room each side, its height plus room above.
 *
 * At the left or right edge of the screen it's a column instead, in the middle between the menu bar and the
 * screen's foot, and its window is as high as that, with the room for magnified icons and their names beside the
 * bar. Everything of the Dock is measured along the bar (from its left, or its top) and across it (from the side
 * that looks into the screen, 0, to the screen's edge, DOCK_H; less than 0 is over the bar), the same for all three
 * edges; dock_box says where that is in the window. */
#define TAG_SIDE 196           /* beside the magnified icons of a Dock at the side, for the names: a long one is shortened */

/* A box, a along the bar and b across it, la long and lb deep: where its top left corner is, from the bar's own. */
static void dock_box(double a, double b, double la, double lb, double *x, double *y)
{
	(void)la;
	*x = dock_side == SIDE_BOTTOM ? a : dock_side == SIDE_RIGHT ? b : DOCK_H - b - lb;
	*y = dock_side == SIDE_BOTTOM ? b : a;
}
/* The bar's corner in the window. */
static int dock_ox(void) { return dock_side == SIDE_BOTTOM ? dock_bx : dock_side == SIDE_RIGHT ? dock_head : 0; }
static int dock_oy(void) { return dock_side == SIDE_BOTTOM ? dock_head : dock_bx; }
/* The same box on whole pixels, in the window. */
static cairo_rectangle_int_t dock_rect(int a, int b, int la, int lb)
{
	if (dock_side == SIDE_BOTTOM)
		return (cairo_rectangle_int_t){dock_bx + a, dock_head + b, la, lb};
	return (cairo_rectangle_int_t){dock_ox() + (dock_side == SIDE_RIGHT ? b : DOCK_H - b - lb), dock_oy() + a, lb, la};
}
/* A point of the window, along the window's length: what item_at, dock_follow and the drops go by. */
static double dock_along(double x, double y) { return dock_side == SIDE_BOTTOM ? x : y; }

/* The Dock's window is as wide as the screen (or as the Dock, if that's wider), the bar in
 * the middle of it: a program's icon coming or going changes what's drawn in it, never its
 * size. (Resized, X gives a window a new picture, and the compositor must take it up as
 * an effect plays: a window closing on the 12-inch PowerBook lost a frame to it, 81 ms.) */
static int dock_win_x(void)
{
	if (dock_side == SIDE_LEFT)
		return MX + DOCK_UP;
	if (dock_side == SIDE_RIGHT)
		return MX + SW - DOCK_UP - DOCK_H - dock_head;
	return MX + (dock_w > SW ? (SW - dock_w) / 2 : 0);
}
static int dock_win_y(void) { return dock_side == SIDE_BOTTOM ? MY + SH - DOCK_H - DOCK_UP - dock_head : MY + BAR; }
static int dock_win_w(void) { return dock_side == SIDE_BOTTOM ? (dock_w > SW ? dock_w : SW) : DOCK_H + dock_head; }
static int dock_win_h(void) { return dock_side == SIDE_BOTTOM ? DOCK_H + dock_head : SH - BAR; }

/* Where the bar is on the main display, at rest: its corner. */
static int dock_bar_x(void)
{
	return dock_side == SIDE_LEFT ? DOCK_UP : dock_side == SIDE_RIGHT ? SW - DOCK_H - DOCK_UP : (SW - dock_w) / 2;
}
static int dock_bar_y(void) { return dock_side == SIDE_BOTTOM ? SH - DOCK_H - DOCK_UP : dock_win_y() - MY + dock_bx; }

/* How far the Dock reaches into the main display at this edge, for what's laid out beside it: 0 at the others. And
 * for what's there when a Dock that hides isn't. */
static int dock_deep(int side) { return dock_side == side ? DOCK_H + DOCK_UP : 0; }

/* A Dock that hides (dockhide.h). */
static gboolean dock_may_hide;  /* as chosen */
static gboolean dock_hides;     /* it does (dock_hides_here) */
static gboolean dock_away;      /* it's out of sight, or on its way: what of it's drawn isn't the window's */
static gboolean dock_reshape;   /* its window's shape isn't what shape_dock last made it */
static double dock_l, dock_r;   /* the bar's ends as last shaped, along it */
static void dockhide_front(Window w);
static gboolean dh_fills(Window top);
static void dockhide_let_go(void);
static void dockhide_gone(void);
static gboolean dockhide_over(double at);
static void dockhide_settle(void);
static void dockhide_composited(void);
static void dockhide_menu(GtkWidget *menu);
static void dockhide_shaped(void);

static void dockhide_show(void);
static int dock_room(int side) { return dock_hides ? 0 : dock_deep(side); }

/* The room at its edge that windows leave it: none for one that hides. */
static void dock_reserve(void)
{
	int room = dock_hides ? 0 : DOCK_H + DOCK_UP + 3;
	reserve(dock, dock_side == SIDE_LEFT ? room : 0, dock_side == SIDE_RIGHT ? room : 0, 0, dock_side == SIDE_BOTTOM ? room : 0);
}

static cairo_surface_t *dock_back;   /* the wallpaper behind the whole Dock window */
static double dock_light;
static int dock_glass_w, dock_glass_h, dock_glass_side;

/* The glass is made for the whole of its edge: how much that is, and where it goes, from the bar's corner. */
static int glass_want_w(void) { return dock_side == SIDE_BOTTOM ? SW : DOCK_H; }
static int glass_want_h(void) { return dock_side == SIDE_BOTTOM ? DOCK_H : SH - BAR; }
static void glass_source(cairo_t *cr)
{
	if (dock_side == SIDE_BOTTOM)
		cairo_set_source_surface(cr, dock_glass, MX - dock_win_x() - dock_bx, 0);
	else
		cairo_set_source_surface(cr, dock_glass, 0, -dock_bx);
}

/* The frosted glass, the screen's width (so the Dock growing or shrinking by an icon
 * needn't blur it again: that cost the 12-inch a stall each time a program opened or
 * closed); the bar's outline is cut from it as drawn. Made again only when its height
 * or the wallpaper changes. */
static void paint_dock_glass(void)
{
	int x = dock_side == SIDE_BOTTOM ? 0 : dock_bar_x(), y = dock_side == SIDE_BOTTOM ? SH - DOCK_H - DOCK_UP : BAR;
	int w = glass_want_w(), h = glass_want_h();
	/* Modern is blurred much harder: no detail left, just the colour behind (made once). */
	cairo_surface_t *f = frost(x, y, w, h, dock_classic ? 13 : 28, &dock_light);
	if (dock_glass)
		cairo_surface_destroy(dock_glass);
	dock_glass = cairo_image_surface_create(CAIRO_FORMAT_RGB24, dock_glass_w = w, dock_glass_h = h);
	dock_glass_side = dock_side;
	cairo_t *cr = cairo_create(dock_glass);
	cairo_set_source_surface(cr, f, 0, 0);
	cairo_paint(cr);
	/* The glass's shade, as chosen: dark smoke at one end, white frost at the other. (In Dark, where no shade
	 * was chosen, smoky.) */
	double dark = (look_dark && !dock_shade_chosen ? 85 : dock_shade) / 100.0;
	if (dark > .5) {
		cairo_set_source_rgba(cr, 0.05, 0.06, 0.09, (dark - .5) * 2 * (dock_light < .35 ? .62 : .78));
		cairo_paint(cr);
	} else {
		cairo_set_source_rgba(cr, 1, 1, 1, (.5 - dark) * 2 * (dock_classic ? (dock_light < .35 ? .34 : .50) : (dock_light < .35 ? .45 : .45)));
		cairo_paint(cr);
	}
	if (!dock_classic) {
		/* The wallpaper's colour comes up through the frost, so
		 * the glass is tinted by what's behind it, not a white panel. Made once. */
		cairo_surface_flush(dock_glass);
		unsigned char *px = cairo_image_surface_get_data(dock_glass);
		int stride = cairo_image_surface_get_stride(dock_glass);
		for (int yy = 0; yy < h; yy++) {
			guint32 *row = (guint32 *)(px + yy * stride);
			for (int xx = 0; xx < w; xx++) {
				guint32 c = row[xx];
				double rr = (c >> 16) & 255, gg = (c >> 8) & 255, bb = c & 255, l = .299 * rr + .587 * gg + .114 * bb;
				rr = CLAMP(l + (rr - l) * 1.45, 0, 255); gg = CLAMP(l + (gg - l) * 1.45, 0, 255); bb = CLAMP(l + (bb - l) * 1.45, 0, 255);
				row[xx] = (guint32)rr << 16 | (guint32)gg << 8 | (guint32)bb;
			}
		}
		cairo_surface_mark_dirty(dock_glass);
	}
	if (dock_classic) {
		/* A little lighter along its top, as the early Dock's (at the side: along the edge that looks into the screen). */
		cairo_pattern_t *g = dock_side == SIDE_BOTTOM ? cairo_pattern_create_linear(0, 0, 0, DOCK_H)
			: cairo_pattern_create_linear(dock_side == SIDE_RIGHT ? 0 : DOCK_H, 0, dock_side == SIDE_RIGHT ? DOCK_H : 0, 0);
		cairo_pattern_add_color_stop_rgba(g, 0, 1, 1, 1, .16);
		cairo_pattern_add_color_stop_rgba(g, .5, 1, 1, 1, .05);
		cairo_pattern_add_color_stop_rgba(g, 1, 1, 1, 1, 0);
		cairo_set_source(cr, g);
		cairo_paint(cr);
		cairo_pattern_destroy(g);
	}
	cairo_destroy(cr);
	cairo_surface_destroy(f);
	if (dock_back)
		cairo_surface_destroy(dock_back);
	dock_back = cairo_image_surface_create(CAIRO_FORMAT_RGB24, dock_side == SIDE_BOTTOM ? w : dock_win_w(), dock_win_h());
	cr = cairo_create(dock_back);
	if (wall) {
		cairo_set_source_surface(cr, wall, dock_side == SIDE_BOTTOM ? 0 : MX - dock_win_x(), MY - dock_win_y());
		cairo_paint(cr);
	}
	cairo_destroy(cr);
}

/* A Dock at the side soon fills its edge, and magnified it would reach past both ends, the first icons under the menu
 * bar. So what's either side of the pointer (at px, on icon k) is drawn as much smaller as it takes to stay in the window:
 * nearer the middle, where there's room, not at all. */
static void dock_squeeze(double *x, double *size, guint k, double px)
{
	guint n = items->len;
	double before = px - x[0], after = x[n - 1] + size[n - 1] - px;
	double room_b = px + dock_bx - ((Item *)items->pdata[0])->x;
	double room_a = dock_w + dock_bx - PAD - 2 - px;
	double fb = before > room_b && room_b > 0 ? room_b / before : 1, fa = after > room_a && room_a > 0 ? room_a / after : 1;
	for (guint i = 0; i < n; i++) {
		double from = x[i], to = x[i] + size[i];
		from = px + (from - px) * (i <= k ? fb : fa);
		to = px + (to - px) * (i < k ? fb : fa);
		x[i] = from;
		size[i] = to - from;
	}
}

/* Where each icon is, and how big, with the pointer at dock_px (bar coordinates):
 * the icons near it grow to mag_px, the ones either side make way, and the one under
 * the pointer stays under it. Also the bar's ends. */
static void dock_geometry(double *x, double *size, double *left, double *right)
{
	guint n = items->len;
	double grow = mag_px > ICON ? (mag_px - ICON) * mag_amount : 0;
	/* The wave reaches about three icons either side: wider the
	 * bigger the magnification, so neighbours step down smoothly. */
	double reach = MAX(ICON * 3.5, mag_px * 1.6), px = dock_px >= 0 ? dock_px : dock_last;
	for (guint i = 0; i < n; i++) {
		Item *it = items->pdata[i];
		double d = grow > 0 && px >= 0 ? fabs(px - (it->x + ICON / 2.0)) : reach;
		size[i] = ICON + (d < reach ? grow * (cos(G_PI * d / reach) + 1) / 2 : 0);
	}
	/* Laid out left to right keeping the rests' spacing (and the rules between groups). */
	double at = n ? ((Item *)items->pdata[0])->x : 0;
	for (guint i = 0; i < n; i++) {
		Item *it = items->pdata[i];
		if (i) at += it->x - ((Item *)items->pdata[i - 1])->x - ICON;   /* the gap, or a rule's */
		x[i] = at;
		at += size[i];
	}
	/* The point under the pointer stays put. */
	double shift = 0;
	guint k = 0;
	if (grow > 0 && px >= 0 && n) {
		while (k + 1 < n && px >= ((Item *)items->pdata[k + 1])->x) k++;
		Item *it = items->pdata[k];
		double t = CLAMP((px - it->x) / ICON, 0, 1);
		shift = px - (x[k] + t * size[k]);
	}
	for (guint i = 0; i < n; i++) x[i] += shift;
	if (dock_side != SIDE_BOTTOM && grow > 0 && px >= 0 && n)
		dock_squeeze(x, size, k, px);
	*left = n ? x[0] - (((Item *)items->pdata[0])->x) : 0;
	*right = n ? x[n - 1] + size[n - 1] + (dock_w - ((Item *)items->pdata[n - 1])->x - ICON) : dock_w;
	if (*left < -dock_bx) *left = -dock_bx;
	if (*right > dock_w + dock_bx) *right = dock_w + dock_bx;
}

/* With a compositor and a window that has an alpha channel, the Dock is drawn
 * see-through; without one, it is cut to shape. */
static gboolean dock_rgba;
static gboolean dock_see_through(void)
{
	return dock_rgba && gdk_screen_is_composited(gdk_screen_get_default());
}

/* The name over the icon under the pointer: drawn in the Dock window itself, each
 * name made once (with Pango) and kept on the X server, so pointing along the Dock
 * moves no window. (A window of its own, given new text, size and shape for each
 * icon, cost the 12-inch frames on the first pass along the Dock.) The window has
 * TAG_ROOM above the magnified icons for it. */
typedef struct {
	cairo_surface_t *img, *kept;    /* made here; on the X server */
	int w, h;
} Tag;
static GHashTable *tags;        /* by name */
static int tag_item = -1;       /* whose name is shown (-1: none) */

static void tag_free(gpointer p)
{
	Tag *t = p;
	if (t->img) cairo_surface_destroy(t->img);
	if (t->kept) cairo_surface_destroy(t->kept);
	g_free(t);
}

static Tag *tag_get(const char *name)
{
	if (!tags)
		tags = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, tag_free);
	Tag *t = g_hash_table_lookup(tags, name ? name : "");
	if (t)
		return t;
	/* As the menus' look: light, a grey edge, rounded; Inter 13 px, medium. */
	PangoLayout *pl = gtk_widget_create_pango_layout(dock, name ? name : "");
	PangoFontDescription *fd = pango_font_description_from_string("Inter Medium");
	pango_font_description_set_absolute_size(fd, 13 * PANGO_SCALE);
	pango_layout_set_font_description(pl, fd);
	pango_font_description_free(fd);
	int tw = 0, th = 0;
	pango_layout_get_pixel_size(pl, &tw, &th);
	if (dock_side != SIDE_BOTTOM && tw + 24 > TAG_SIDE - 8) {
		/* (Beside the icons there's only so much room: a long name ends in dots.) */
		pango_layout_set_width(pl, (TAG_SIDE - 8 - 24) * PANGO_SCALE);
		pango_layout_set_ellipsize(pl, PANGO_ELLIPSIZE_END);
		pango_layout_get_pixel_size(pl, &tw, &th);
	}
	t = g_new0(Tag, 1);
	t->w = tw + 24;
	t->h = th + 9;
	t->img = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, t->w, t->h);
	cairo_t *c = cairo_create(t->img);
	rounded(c, .5, .5, t->w - 1, t->h - 1, 7);
	cairo_set_source_rgb(c, 246 / 255., 246 / 255., 248 / 255.);
	cairo_fill_preserve(c);
	cairo_set_source_rgb(c, 0xb9 / 255., 0xb9 / 255., 0xbe / 255.);
	cairo_set_line_width(c, 1);
	cairo_stroke(c);
	cairo_move_to(c, 12, 4);
	cairo_set_source_rgb(c, 0x1d / 255., 0x1d / 255., 0x1f / 255.);
	pango_cairo_show_layout(c, pl);
	cairo_destroy(c);
	g_object_unref(pl);
	g_hash_table_insert(tags, g_strdup(name ? name : ""), t);
	return t;
}

/* The name copied to the X server, like (a surface of) the Dock window. */
static void tag_keep(Tag *t, cairo_surface_t *like)
{
	t->kept = cairo_surface_create_similar(like, CAIRO_CONTENT_COLOR_ALPHA, t->w, t->h);
	cairo_t *c = cairo_create(t->kept);
	cairo_set_operator(c, CAIRO_OPERATOR_SOURCE);
	cairo_set_source_surface(c, t->img, 0, 0);
	cairo_paint(c);
	cairo_destroy(c);
}

/* Where item i's name goes (Dock window, from the bar's corner), size[] and x[] as dock_geometry
 * gives them: over its icon, or beside it in a Dock at the side. */
static void tag_place(Tag *t, int i, const double *x, const double *size, int *tx, int *ty)
{
	if (dock_side != SIDE_BOTTOM) {
		int a = CLAMP((int)lround(x[i] + size[i] / 2 - t->h / 2.), 2 - dock_bx, MAX(2, dock_win_h() - 2 - t->h) - dock_bx);
		cairo_rectangle_int_t q = dock_rect(a, -(int)(size[i] - ICON) - 7 - t->w, t->h, t->w);
		*tx = q.x - dock_ox();
		*ty = q.y - dock_oy();
		return;
	}
	*tx = (int)lround(x[i] + size[i] / 2 - t->w / 2.);
	/* (Kept on the screen, and in the window.) */
	int lo = MAX(4 - dock_win_x(), 0) - dock_bx, hi = MIN(SW - 4 - dock_win_x(), dock_win_w()) - dock_bx - t->w;
	if (*tx > hi) *tx = hi;
	if (*tx < lo) *tx = lo;
	*ty = -(int)(size[i] - ICON) - 7 - t->h;   /* (where its window of its own went) */
}

/* Redraw only the span the bar and its icons cover, now and last time: the window
 * is far wider than that, to have room to magnify. */
static void redraw_dock(void)
{
	static double last_l = -1e9, last_r = 1e9;
	guint n = items->len;
	double x[n ? n : 1], size[n ? n : 1], l, r;
	dock_geometry(x, size, &l, &r);
	double a = MIN(l, last_l), b = MAX(r, last_r);
	last_l = l; last_r = r;
	if (dock_side != SIDE_BOTTOM) {
		/* At the side the window's room is mostly the names': the bar with what's magnified over it, and the
		 * name beside its icon where it is and where it was. */
		static GdkRectangle was;
		GdkRectangle now = {0};
		int y0 = MAX(0, dock_bx + (int)floor(a) - 2), y1 = MIN(dock_win_h(), dock_bx + (int)ceil(b) + 2);
		int over = dock_head - TAG_SIDE + 12;   /* (and a wide count on an icon) */
		if (y1 > y0)
			gtk_widget_queue_draw_area(dock, dock_side == SIDE_RIGHT ? dock_head - over : 0, y0, DOCK_H + over, y1 - y0);
		if (tag_item >= 0 && tag_item < (int)n) {
			Tag *t = tag_get(item_says(items->pdata[tag_item]));
			int tx, ty;
			tag_place(t, tag_item, x, size, &tx, &ty);
			now = (GdkRectangle){dock_ox() + tx, dock_oy() + ty, t->w, t->h};
		}
		if (was.width)
			gtk_widget_queue_draw_area(dock, was.x, was.y, was.width, was.height);
		if (now.width)
			gtk_widget_queue_draw_area(dock, now.x, now.y, now.width, now.height);
		was = now;
		return;
	}
	/* (And the name over the icon under the pointer, where it is and where it was: at
	 * either end it can reach past the bar.) */
	static int tag_l = 1 << 30, tag_r = -(1 << 30);
	int now_l = 1 << 30, now_r = -(1 << 30);
	if (tag_item >= 0 && tag_item < (int)n) {
		Tag *t = tag_get(item_says(items->pdata[tag_item]));
		int tx, ty;
		tag_place(t, tag_item, x, size, &tx, &ty);
		now_l = tx; now_r = tx + t->w;
	}
	a = MIN(a, MIN(tag_l, now_l));
	b = MAX(b, MAX(tag_r, now_r));
	tag_l = now_l; tag_r = now_r;
	int x0 = MAX(0, dock_bx + (int)floor(a) - 2), x1 = MIN(dock_win_w(), dock_bx + (int)ceil(b) + 2);
	if (x1 > x0)
		gtk_widget_queue_draw_area(dock, x0, 0, x1 - x0, dock_win_h());
}

static void shape_dock(void);
static void prewarm_icons(void);
static void on_composited_changed(GdkScreen *s, gpointer u)
{
	(void)s; (void)u;
	shape_dock();
	dockhide_composited();
	gtk_widget_queue_draw(dock);
}

/* The whole pixels an icon of this size is drawn at: in twos when magnified (or squeezed: dock_squeeze), to keep few. */
static int icon_pixels(double size)
{
	return size > ICON + .5 || (dock_side != SIDE_BOTTOM && size < ICON - .5) ? MAX(ICON + 2 * (int)lround((size - ICON) / 2), 2) : (int)lround(size);
}

/* An icon as it's drawn at this size: the picture in whole pixels, its foot where it was,
 * a launch's hop above it. (Along the bar and across it.) */
static void icon_place(Item *it, double x, double size, int *px, int *ix, int *iy)
{
	double hop = it->hop > 0 ? 7 * fabs(sin(it->hop * G_PI / 13.5)) * size / ICON : 0;
	*px = icon_pixels(size);
	*ix = (int)round(x + (size - *px) / 2);
	*iy = (int)round(PAD - 1 + ICON - hop - *px);
}

/* An icon's outline, for cutting the Dock's window along it: in each row of its picture, from where to where it's at
 * least half solid. Read once, and kept with the picture. */
typedef struct {
	int side;
	short from[ICON_SRC], to[ICON_SRC];
} Outline;
static cairo_user_data_key_t outline_key;

static const Outline *icon_outline(cairo_surface_t *icon)
{
	Outline *o = cairo_surface_get_user_data(icon, &outline_key);
	if (o)
		return o;
	int side = icon_side(icon);
	cairo_surface_t *a = cairo_image_surface_create(CAIRO_FORMAT_A8, side, side);
	cairo_t *c = cairo_create(a);
	cairo_set_source_surface(c, icon, 0, 0);
	cairo_paint(c);
	cairo_destroy(c);
	cairo_surface_flush(a);
	const unsigned char *row = cairo_image_surface_get_data(a);
	o = g_new(Outline, 1);
	o->side = side;
	for (int y = 0; y < side; y++, row += cairo_image_surface_get_stride(a)) {
		int from = 0, to = side;
		while (from < to && row[from] < 128) from++;
		while (to > from && row[to - 1] < 128) to--;
		o->from[y] = from;
		o->to[y] = to;
	}
	cairo_surface_destroy(a);
	cairo_surface_set_user_data(icon, &outline_key, o, g_free);
	return o;
}

/* A box with round corners, into a region: the points at least half in it. */
static void region_add_rounded(cairo_region_t *reg, int x, int y, int w, int h, int rad)
{
	rad = MIN(rad, MIN(w, h) / 2);
	cairo_rectangle_int_t q = {x, y + rad, w, h - 2 * rad};
	cairo_region_union_rectangle(reg, &q);
	for (int k = 0; k < rad; k++) {
		double dy = rad - k - .5;
		int in = (int)lround(rad - sqrt(rad * rad - dy * dy));
		q = (cairo_rectangle_int_t){x + in, y + k, w - 2 * in, 1};
		cairo_region_union_rectangle(reg, &q);
		q.y = y + h - 1 - k;
		cairo_region_union_rectangle(reg, &q);
	}
}

/* What the Dock shows above its bar, without a compositor: each magnified (or hopping) icon along its own outline, with
 * its count, the keyboard's ring, and the name over the icon under the pointer. Whatever is behind shows all round them. */
static void region_add_icons(cairo_region_t *reg, guint n, const double *x, const double *size)
{
	int px, ix, iy, most = 0, m = 0;
	gboolean side = dock_side != SIDE_BOTTOM;
	for (guint i = 0; i < n; i++) {
		icon_place(items->pdata[i], x[i], size[i], &px, &ix, &iy);
		most += iy >= 0 ? 0 : side ? px : -iy;
	}
	cairo_rectangle_int_t *rows = g_new(cairo_rectangle_int_t, most + 1), q;
	for (guint i = 0; side && i < n; i++) {
		/* (Beside the bar: of each row of the icon, what's over the bar's edge.) */
		Item *it = items->pdata[i];
		icon_place(it, x[i], size[i], &px, &ix, &iy);
		const Outline *o = it->icon && iy < 0 ? icon_outline(it->icon) : NULL;
		q = dock_rect(ix, iy, px, px);
		int left = dock_side == SIDE_LEFT ? DOCK_H - q.x : 0, right = dock_side == SIDE_RIGHT ? dock_head - q.x : px;
		for (int k = 0; o && k < px; k++) {
			int s = (2 * k + 1) * o->side / (2 * px);
			int from = MAX(left, (o->from[s] * px + o->side / 2) / o->side), to = MIN(right, (o->to[s] * px + o->side / 2) / o->side);
			if (to > from)
				rows[m++] = (cairo_rectangle_int_t){q.x + from, q.y + k, to - from, 1};
		}
		if (badge_box(it, q.x - dock_ox(), q.y - dock_oy(), size[i], &q))
			region_add_rounded(reg, dock_ox() + q.x, dock_oy() + q.y, q.width, q.height, q.height / 2);
	}
	for (guint i = 0; !side && i < n; i++) {
		Item *it = items->pdata[i];
		icon_place(it, x[i], size[i], &px, &ix, &iy);
		const Outline *o = it->icon && iy < 0 ? icon_outline(it->icon) : NULL;
		for (int k = 0; o && k < px && iy + k < 0; k++) {
			int side = o->side, s = (2 * k + 1) * side / (2 * px);
			int from = (o->from[s] * px + side / 2) / side, to = (o->to[s] * px + side / 2) / side;
			if (to > from)
				rows[m++] = (cairo_rectangle_int_t){dock_bx + ix + from, dock_head + iy + k, to - from, 1};
		}
		if (dock_side == SIDE_BOTTOM && badge_box(it, x[i], iy, size[i], &q))
			region_add_rounded(reg, dock_bx + q.x, dock_head + q.y, q.width, q.height, q.height / 2);
	}
	cairo_region_t *cut = cairo_region_create_rectangles(rows, m);
	cairo_region_union(reg, cut);
	cairo_region_destroy(cut);
	g_free(rows);
	if (kn_dock_item >= 0 && kn_dock_item < (int)n) {
		int k = kn_dock_item, ring = (int)ceil(size[k]) + 6;
		q = dock_rect((int)floor(x[k]) - 3, PAD - 1 + ICON - (int)ceil(size[k]) - 3, ring, ring);
		region_add_rounded(reg, q.x, q.y, ring, ring, 9);
	}
	if (tag_item >= 0 && tag_item < (int)n) {
		Tag *t = tag_get(item_says(items->pdata[tag_item]));
		int tx, ty;
		tag_place(t, tag_item, x, size, &tx, &ty);
		region_add_rounded(reg, dock_ox() + tx, dock_oy() + ty, t->w, t->h, 7);
	}
}

/* The Dock's window cut to a shape (NULL: none), told to the X server itself. GDK would cut each drawing of a frame
 * along it as well, a rectangle at a time; this way only the finished frame is, as it's copied to the window. (X takes
 * the screen's own pixels, not GTK's points: at a scale of 2 there are two of them to a point.) */
static void cut_dock(const cairo_region_t *shape)
{
	Window w = GDK_WINDOW_XID(gtk_widget_get_window(dock));
	int n = shape ? cairo_region_num_rectangles(shape) : 0, k = gtk_widget_get_scale_factor(dock);
	if (!shape) {
		XShapeCombineMask(dpy, w, ShapeBounding, 0, 0, None, ShapeSet);
		return;
	}
	XRectangle *rs = g_new(XRectangle, n + 1);
	for (int i = 0; i < n; i++) {
		cairo_rectangle_int_t q;
		cairo_region_get_rectangle(shape, i, &q);
		rs[i] = (XRectangle){q.x * k, q.y * k, q.width * k, q.height * k};
	}
	XShapeCombineRectangles(dpy, w, ShapeBounding, 0, 0, rs, n, ShapeSet, YXBanded);
	g_free(rs);
}

static void launchpad_dock_changed(void);

/* Where the Dock takes clicks (REG: the bar, and the magnified icons above it), and what of it shows when it's cut to
 * shape (VIS: what is drawn). */
static void dock_shapes(cairo_region_t **reg_out, cairo_region_t **vis_out)
{
	guint n = items->len;
	double x[n ? n : 1], size[n ? n : 1], l, r;
	dock_geometry(x, size, &l, &r);
	cairo_region_t *reg = cairo_region_create();
	int bw = (int)(r - l), h = DOCK_H, rad = RADIUS;
	for (int y = 0; dock_side != SIDE_BOTTOM && y < bw; y++) {
		/* (At the side: from its top to its foot, both ends round; what's between them is one box.) */
		double dy = y < rad ? rad - y - .5 : y >= bw - rad ? y - (bw - rad) + .5 : 0;
		int in = dy > 0 ? (int)floor(rad - sqrt(rad * rad - dy * dy)) : 0, tall = y == rad && bw > 2 * rad ? bw - 2 * rad : 1;
		cairo_rectangle_int_t q = dock_rect((int)l + y, in, tall, h - in - (dock_classic ? in : 0));
		cairo_region_union_rectangle(reg, &q);
		y += tall - 1;
	}
	for (int y = 0; dock_side == SIDE_BOTTOM && y < h; y++) {
		double dy = y < rad ? rad - y - .5 : y >= h - rad && dock_classic ? y - (h - rad) + .5 : 0;
		int in = dy > 0 ? (int)floor(rad - sqrt(rad * rad - dy * dy)) : 0;
		cairo_rectangle_int_t q = {dock_bx + (int)l + in, dock_head + y, bw - 2 * in, 1};
		cairo_region_union_rectangle(reg, &q);
	}
	cairo_region_t *vis = cairo_region_copy(reg);
	if (!dock_see_through())
		region_add_icons(vis, n, x, size);
	for (guint i = 0; i < n; i++)
		if (size[i] > ICON + 0.5) {
			cairo_rectangle_int_t q = dock_rect((int)x[i], PAD - 1 + ICON - (int)size[i], (int)ceil(size[i]), (int)size[i] - ICON + PAD);
			cairo_region_union_rectangle(reg, &q);
		}
	dock_l = l; dock_r = r;
	*reg_out = reg; *vis_out = vis;
}

/* The Dock window is cut to the bar and the magnified icons above it. */
static void shape_dock(void)
{
	if (!gtk_widget_get_realized(dock) || dock_away)
		return;
	cairo_region_t *reg, *vis;
	gboolean through = dock_see_through();
	dock_shapes(&reg, &vis);
	/* (Sent to the X server only when it's changed.) */
	static cairo_region_t *last, *last_vis;
	static gboolean last_through;
	if (last && !dock_reshape && through == last_through && cairo_region_equal(reg, last) && cairo_region_equal(vis, last_vis)) {
		cairo_region_destroy(reg);
		cairo_region_destroy(vis);
		return;
	}
	if (last) {
		cairo_region_destroy(last);
		cairo_region_destroy(last_vis);
	}
	last = cairo_region_copy(reg);
	last_vis = cairo_region_copy(vis);
	last_through = through;
	dock_reshape = FALSE;
	GdkWindow *gw = gtk_widget_get_window(dock);
	/* (Cut to shape, without a compositor, it's what is drawn that shows; clicks are taken only on the bar and icons.) */
	if (through) {
		/* Drawn see-through and blended by the compositor: the window keeps its
		 * shape (none), and only where it takes clicks follows the icons. */
		cut_dock(NULL);
		gdk_window_input_shape_combine_region(gw, reg, 0, 0);
	} else {
		cut_dock(vis);
		gdk_window_input_shape_combine_region(gw, cairo_region_equal(reg, vis) ? NULL : reg, 0, 0);
	}
	cairo_region_destroy(reg);
	cairo_region_destroy(vis);
	dockhide_shaped();
	launchpad_dock_changed();
}

/* The Dock's icons one after the other along the bar, ICON large: how long it is with them. */
static int line_up_icons(void)
{
	int x = PAD + 2;
	for (guint i = 0; i < items->len; i++) {
		Item *it = items->pdata[i], *before = i ? items->pdata[i - 1] : NULL;
		/* A rule sets off the programs that are only visiting, and the right-hand end:
		 * the folders and the Trash. */
		gboolean right = it->stack || it->trash, was_right = before && (before->stack || before->trash);
		if (before && ((!right && it->pinned != before->pinned) || (right && !was_right)))
			x += 9;
		it->x = x;
		x += ICON + GAP;
	}
	return x - GAP + PAD + 2;
}

static void layout_dock(void)
{
	static int side_was = SIDE_BOTTOM, icon_was = 37;
	gboolean side = dock_side != SIDE_BOTTOM;
	int length = side ? SH - BAR : SW;      /* (what there is of it) */
	icon_px = icon_want;
	int w = line_up_icons();
	/* A column is soon as long as a small screen is high: its icons get smaller till they're all on it, with a little
	 * left at both ends. */
	while (side && w > length - 8 && icon_px > 12) {
		icon_px = CLAMP(icon_px - (w - length + 8) / (int)MAX(items->len, 1), 12, icon_px - 1);
		w = line_up_icons();
	}
	/* (The room either side, for magnifying and the names: the rest of the screen's width.) */
	int bx = w > length ? 0 : (length - w) / 2, head = (mag_px > ICON ? mag_px - ICON + 4 : 0) + (side ? TAG_SIDE : TAG_ROOM);
	gboolean resized = w != dock_w || bx != dock_bx || head != dock_head || dock_side != side_was;
	dock_w = w; dock_bx = bx; dock_head = head;
	if (dock_side != side_was) {
		if (tags)
			g_hash_table_remove_all(tags);  /* (as long as there's room for: tag_get) */
		tag_item = hover = -1;
		dock_px = dock_last = -1;
		mag_amount = 0;
		side_was = dock_side;
	}
	if (icon_px != icon_was) {
		icon_was = icon_px;
		if (gtk_widget_get_realized(dock))
			dock_reserve();                 /* (and the bar isn't as deep now) */
	}
	if (!dock_glass || !dock_back || dock_glass_side != dock_side || dock_glass_w != glass_want_w() || dock_glass_h != glass_want_h() ||
	    cairo_image_surface_get_height(dock_back) != dock_win_h())
		paint_dock_glass();
	if (resized) {
		dockhide_settle();
		int x = dock_win_x(), y = dock_win_y(), ww = dock_win_w(), wh = dock_win_h();
		if (gtk_widget_get_realized(dock)) {
			/* (All of it at once, and how small it may be before that. GTK would say the place now and the rest
			 * later: g4-wm's answer to that has the old size in it, which GTK then keeps, and a Dock back from
			 * the side was a window as high as the screen, most of it below the edge.) */
			GdkGeometry least = {.min_width = ww, .min_height = wh};
			gdk_window_set_geometry_hints(gtk_widget_get_window(dock), &least, GDK_HINT_MIN_SIZE);
			gdk_window_move_resize(gtk_widget_get_window(dock), x, y, ww, wh);
		}
		gtk_widget_set_size_request(dock, ww, wh);
		gtk_window_resize(GTK_WINDOW(dock), ww, wh);
		gtk_window_move(GTK_WINDOW(dock), x, y);
	}
	shape_dock();
	gtk_widget_queue_draw(dock);
	prewarm_icons();
}

/* An icon at the size it's drawn, kept on the X server. Scaling a 192-pixel icon in
 * each frame cost the 12-inch PowerBook some 50 ms a frame of magnification (cairo
 * does it on the processor, back and forth through X); copying a kept one, under 10
 * (scripts/tests/dockbench.c). Magnified sizes go in steps of two pixels, to keep few.
 * They're kept with the icon itself (its user data), so they go when it does. */
#define KEPT_SIZES 160
static cairo_user_data_key_t kept_key;

static void free_kept(void *p)
{
	cairo_surface_t **k = p;
	for (int i = 0; i < KEPT_SIZES; i++)
		if (k[i])
			cairo_surface_destroy(k[i]);
	g_free(k);
}

static cairo_surface_t *icon_kept(cairo_surface_t *icon, cairo_surface_t *like, int px)
{
	if (px < 1 || px >= KEPT_SIZES)
		return NULL;
	cairo_surface_t **k = cairo_surface_get_user_data(icon, &kept_key);
	if (!k) {
		k = g_new0(cairo_surface_t *, KEPT_SIZES);
		cairo_surface_set_user_data(icon, &kept_key, k, free_kept);
	}
	if (!k[px]) {
		/* Scaled here once; then sent to the X server. */
		cairo_surface_t *img = icon_image(icon, px);
		k[px] = cairo_surface_create_similar(like, CAIRO_CONTENT_COLOR_ALPHA, px, px);
		cairo_t *c = cairo_create(k[px]);
		cairo_set_operator(c, CAIRO_OPERATOR_SOURCE);
		cairo_set_source_surface(c, img, 0, 0);
		cairo_paint(c);
		cairo_destroy(c);
		cairo_surface_destroy(img);
	}
	return k[px];
}

/* The kept sizes made ahead, so the first sweep along the Dock finds them ready
 * (making them as it went cost it frames: up to 113 ms on the 12-inch). Gently: a
 * second and a half after the Dock last changed (not while a window is opening), one
 * size every 40 ms, and none while it's magnifying. */
static guint prewarm_id;
static int prewarm_from;        /* (the smallest size: less than ICON only where dock_squeeze makes them so) */

static gboolean prewarm_step(gpointer u)
{
	(void)u;
	GdkWindow *gw = gtk_widget_get_realized(dock) ? gtk_widget_get_window(dock) : NULL;
	if (!gw) {
		prewarm_id = 0;
		return FALSE;
	}
	if (mag_amount > 0)
		return TRUE;
	cairo_surface_t *like = gdk_window_create_similar_surface(gw, CAIRO_CONTENT_COLOR_ALPHA, 1, 1);
	/* The names first (one a step), then the icons' sizes. */
	for (guint i = 0; i < items->len; i++) {
		Tag *t = tag_get(item_says(items->pdata[i]));
		if (!t->kept) {
			tag_keep(t, like);
			cairo_surface_destroy(like);
			return TRUE;
		}
	}
	int made = 0, top = mag_px > ICON ? ICON + 2 * (int)lround((mag_px - ICON) / 2.0) : ICON;
	for (guint i = 0; i < items->len && made < 1; i++) {
		Item *it = items->pdata[i];
		if (!it->icon)
			continue;
		for (int px = prewarm_from; px <= top && px < KEPT_SIZES && made < 1; px += 2) {
			cairo_surface_t **k = cairo_surface_get_user_data(it->icon, &kept_key);
			if (!k || !k[px]) {
				icon_kept(it->icon, like, px);
				made++;
			}
		}
	}
	cairo_surface_destroy(like);
	if (!made)
		prewarm_id = 0;
	return made > 0;
}

static gboolean prewarm_begin(gpointer u)
{
	(void)u;
	guint n = items->len;
	prewarm_from = ICON;
	if (dock_side != SIDE_BOTTOM && mag_px > ICON && mag_amount == 0 && n) {
		/* (As with the pointer on the first and on the last icon.) */
		double x[n], size[n], l, r, was = dock_px;
		mag_amount = 1;
		for (int end = 0; end < 2; end++) {
			dock_px = end ? ((Item *)items->pdata[n - 1])->x + ICON / 2.0 : ((Item *)items->pdata[0])->x + ICON / 2.0;
			dock_geometry(x, size, &l, &r);
			prewarm_from = MIN(prewarm_from, icon_pixels(size[end ? 0 : n - 1]));
		}
		dock_px = was;
		mag_amount = 0;
	}
	prewarm_id = g_timeout_add(40, prewarm_step, NULL);
	return FALSE;
}

static void prewarm_icons(void)
{
	if (prewarm_id)
		g_source_remove(prewarm_id);
	prewarm_id = g_timeout_add(1500, prewarm_begin, NULL);
}

/* Kept on the X server, so a frame of the Dock is only copies: the rounded top corners of
 * the Modern bar's glass (the two that look into the screen), as masks, and the dot under a running program. Drawn each
 * frame as paths (a clip round the bar, an arc for each dot), they were filled by the
 * X server on the processor, and one such fill in a frame moved the Dock's pixmap out
 * of video memory and back: on the 12-inch PowerBook a frame of magnification cost
 * 8.3 ms, at most 27; kept, 4.3, at most 6.3 (scripts/tests/dockbench.c). */
static cairo_surface_t *dock_corner[4], *dock_dot[2];

static cairo_surface_t *dock_corner_mask(cairo_surface_t *like, int right, int foot)
{
	int k = right + 2 * foot;
	if (dock_corner[k])
		return dock_corner[k];
	int rad = RADIUS;
	cairo_surface_t *m = cairo_surface_create_similar(like, CAIRO_CONTENT_ALPHA, rad, rad);
	cairo_t *c = cairo_create(m);
	cairo_set_operator(c, CAIRO_OPERATOR_SOURCE);
	cairo_set_source_rgba(c, 0, 0, 0, 0);
	cairo_paint(c);
	cairo_set_source_rgba(c, 0, 0, 0, 1);
	cairo_arc(c, right ? 0 : rad, foot ? 0 : rad, rad, 0, 2 * G_PI);
	cairo_fill(c);
	cairo_destroy(c);
	return dock_corner[k] = m;
}

/* The dot under a running program (5 pixels square, its middle at 2.5, 2.5): dark, or
 * light in Dark. */
static cairo_surface_t *dock_dot_pic(cairo_surface_t *like)
{
	int k = look_dark ? 1 : 0;
	if (dock_dot[k])
		return dock_dot[k];
	cairo_surface_t *s = cairo_surface_create_similar(like, CAIRO_CONTENT_COLOR_ALPHA, 5, 5);
	cairo_t *c = cairo_create(s);
	cairo_set_operator(c, CAIRO_OPERATOR_SOURCE);
	cairo_set_source_rgba(c, 0, 0, 0, 0);
	cairo_paint(c);
	cairo_set_operator(c, CAIRO_OPERATOR_OVER);
	cairo_arc(c, 2.5, 2.5, 1.6, 0, 2 * G_PI);
	set_look(c, 0x000000, 0xffffff, look_dark ? .75 : .85);
	cairo_fill(c);
	cairo_destroy(c);
	return dock_dot[k] = s;
}

/* See-through, the Dock is drawn on the X server, and the glass, made here, went there again for each picture of it: from the
 * first time it's drawn it's kept there instead, in the window's own format. (Without a compositor cairo puts the Dock together
 * here, on the wallpaper behind it, and the glass stays here too.) */
static void glass_to_server(cairo_surface_t *like)
{
	if (cairo_surface_get_type(dock_glass) != CAIRO_SURFACE_TYPE_IMAGE || cairo_surface_get_type(like) == CAIRO_SURFACE_TYPE_IMAGE)
		return;
	cairo_surface_t *s = cairo_surface_create_similar(like, cairo_surface_get_content(like), dock_glass_w, dock_glass_h);
	cairo_t *c = cairo_create(s);
	cairo_set_operator(c, CAIRO_OPERATOR_SOURCE);
	cairo_set_source_surface(c, dock_glass, 0, 0);
	cairo_paint(c);
	cairo_destroy(c);
	cairo_surface_destroy(dock_glass);
	dock_glass = s;
}

static gboolean on_dock_draw(GtkWidget *w, cairo_t *cr, gpointer u)
{
	(void)w; (void)u;
	guint n = items->len;
	double x[n ? n : 1], size[n ? n : 1], l, r;
	dock_geometry(x, size, &l, &r);
	stacks_have_pictures();
	if (dock_see_through()) {
		cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
		cairo_paint(cr);
		cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
		glass_to_server(cairo_get_target(cr));
	} else if (dock_back) {
		if (cairo_surface_get_type(dock_glass) != CAIRO_SURFACE_TYPE_IMAGE)
			paint_dock_glass();     /* (the compositor has gone) */
		cairo_set_source_surface(cr, dock_back, dock_side == SIDE_BOTTOM ? MX - dock_win_x() : 0, 0);
		cairo_paint(cr);
	}
	cairo_translate(cr, dock_ox(), dock_oy());
	gboolean side = dock_side != SIDE_BOTTOM;
	double bx, by;                  /* (where dock_box says) */
	/* The bar: frosted glass, a dark rim, and a lit edge inside it. */
	if (dock_classic) {
		cairo_save(cr);
		if (side)
			rounded(cr, 0, l, DOCK_H, r - l, RADIUS);
		else
			rounded(cr, l, 0, r - l, DOCK_H, RADIUS);
		cairo_clip(cr);
		glass_source(cr);
		cairo_paint(cr);
		cairo_restore(cr);
	} else if (side) {
		/* The same at the side: the two corners that look into the screen rounded. */
		int il = (int)floor(l), ir = (int)ceil(r), rr = RADIUS, in = dock_side == SIDE_RIGHT ? 0 : DOCK_H - rr;
		cairo_save(cr);
		cairo_rectangle(cr, in ? 0 : rr, il, DOCK_H - rr, ir - il);
		cairo_rectangle(cr, in, il + rr, rr, ir - il - 2 * rr);
		cairo_clip(cr);
		glass_source(cr);
		cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
		cairo_paint(cr);
		cairo_restore(cr);
		for (int foot = 0; foot < 2; foot++) {
			glass_source(cr);
			cairo_mask_surface(cr, dock_corner_mask(cairo_get_target(cr), in > 0, foot), in, foot ? ir - rr : il);
		}
	} else {
		/* On the screen's edge, the top corners rounded, no rim: the glass through
		 * rectangles on whole pixels, and through the kept corner masks. */
		int il = (int)floor(l), ir = (int)ceil(r), rr = RADIUS;
		cairo_save(cr);
		cairo_rectangle(cr, il + rr, 0, ir - il - 2 * rr, DOCK_H);
		cairo_rectangle(cr, il, rr, rr, DOCK_H - rr);
		cairo_rectangle(cr, ir - rr, rr, rr, DOCK_H - rr);
		cairo_clip(cr);
		glass_source(cr);
		cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);      /* (nothing shows through it: a plain copy) */
		cairo_paint(cr);
		cairo_restore(cr);
		glass_source(cr);
		cairo_mask_surface(cr, dock_corner_mask(cairo_get_target(cr), 0, 0), il, 0);
		glass_source(cr);
		cairo_mask_surface(cr, dock_corner_mask(cairo_get_target(cr), 1, 0), ir - rr, 0);
	}
	if (dock_classic) {
		cairo_set_line_width(cr, 1);
		double long_x = side ? DOCK_H : r - l, long_y = side ? r - l : DOCK_H, cx = side ? 0 : l, cy = side ? l : 0;
		rounded(cr, cx + .5, cy + .5, long_x - 1, long_y - 1, RADIUS - .5);
		cairo_set_source_rgba(cr, 0, 0, 0, .45);
		cairo_stroke(cr);
		rounded(cr, cx + 1.5, cy + 1.5, long_x - 3, long_y - 3, RADIUS - 1.5);
		cairo_set_source_rgba(cr, 1, 1, 1, .22);
		cairo_stroke(cr);
	}
	for (guint i = 0; i < n; i++) {
		Item *it = items->pdata[i];
		double y = PAD - 1 + ICON - size[i];
		if (it->hop > 0)
			y -= 7 * fabs(sin(it->hop * G_PI / 13.5)) * size[i] / ICON;
		if (i > 0 && it->x - ((Item *)items->pdata[i - 1])->x > ICON + GAP) {
			double rx = x[i] - (it->x - ((Item *)items->pdata[i - 1])->x - ICON) / 2;
			/* (Lying, in a Dock at the side.) */
			if (dock_classic) {
				set_look(cr, 0x000000, 0xffffff, look_dark ? .16 : .18);
				cairo_rectangle(cr, side ? 12 : rx - 1, side ? rx - 1 : 12, side ? DOCK_H - 24 : 1, side ? 1 : DOCK_H - 24);
				cairo_fill(cr);
				set_look(cr, 0xffffff, 0x000000, look_dark ? .30 : .25);
				cairo_rectangle(cr, side ? 12 : rx, side ? rx : 12, side ? DOCK_H - 24 : 1, side ? 1 : DOCK_H - 24);
				cairo_fill(cr);
			} else {   /* One thin line, most of the Dock's height (dark; light in Dark) */
				set_look(cr, 0x000000, 0xffffff, look_dark ? .30 : .42);
				cairo_rectangle(cr, side ? 6 : floor(rx), side ? floor(rx) : 6, side ? DOCK_H - 12 : 1, side ? 1 : DOCK_H - 12);   /* (whole pixels: a plain fill) */
				cairo_fill(cr);
			}
		}
		/* Whole pixels (in twos when magnified), its foot where it was: a plain copy of
		 * a kept icon, or of one made for this frame, if it's larger than its picture and too
		 * large to keep. (Pressed, darkened: drawn scaled, as before.) */
		int px = icon_pixels(size[i]);
		cairo_surface_t *kept = it->icon && (int)i != pressed ? icon_kept(it->icon, cairo_get_target(cr), px) : NULL;
		cairo_surface_t *made = it->icon && !kept && px > icon_side(it->icon) ? icon_image(it->icon, px) : NULL;
		if (kept || made) {
			kept = kept ? kept : made;
			dock_box(round(x[i] + (size[i] - px) / 2), round(y + size[i] - px), px, px, &bx, &by);
			cairo_set_source_surface(cr, kept, bx, by);
			cairo_paint(cr);
			if ((int)i == drop_hi || (int)i == pressed) {        /* it will take what's dragged over it (stacks.h) */
				cairo_set_source_rgba(cr, 0, 0, 0, .35);
				cairo_mask_surface(cr, kept, bx, by);
			}
			if (made)
				cairo_surface_destroy(made);
		} else if (it->icon) {
			double k = size[i] / icon_side(it->icon);
			cairo_save(cr);
			dock_box(x[i], y, size[i], size[i], &bx, &by);
			cairo_translate(cr, bx, by);
			cairo_scale(cr, k, k);
			cairo_set_source_surface(cr, it->icon, 0, 0);
			cairo_pattern_set_filter(cairo_get_source(cr), size[i] > ICON + 0.5 ? CAIRO_FILTER_BILINEAR : CAIRO_FILTER_GOOD);
			cairo_paint(cr);
			if ((int)i == pressed || (int)i == drop_hi) {
				cairo_set_source_rgba(cr, 0, 0, 0, .35);
				cairo_mask_surface(cr, it->icon, 0, 0);
			}
			cairo_restore(cr);
		}
		dock_box(x[i], y, size[i], size[i], &bx, &by);
		badge_draw(cr, it, bx, by, size[i]);   /* a program's count, as Mail's unread (badges.h) */
		if (item_running(it) && dock_classic) {
			/* A small triangle under an open program, pointing up at it. (Between the icon and the screen's edge.) */
			double cx = x[i] + size[i] / 2.;
			dock_box(cx - 3.5, DOCK_H - 1.5, 0, 0, &bx, &by);
			cairo_move_to(cr, bx, by);
			dock_box(cx + 3.5, DOCK_H - 1.5, 0, 0, &bx, &by);
			cairo_line_to(cr, bx, by);
			dock_box(cx, DOCK_H - 5.5, 0, 0, &bx, &by);
			cairo_line_to(cr, bx, by);
			cairo_close_path(cr);
			cairo_set_source_rgba(cr, 1, 1, 1, .85);
			cairo_fill(cr);
		} else if (item_running(it)) {
			/* Small, dark, low (light in Dark): the kept dot, on whole pixels. */
			dock_box(round(x[i] + size[i] / 2. - 2.5), round(DOCK_H - 2.75 - 2.5), 5, 5, &bx, &by);
			cairo_set_source_surface(cr, dock_dot_pic(cairo_get_target(cr)), bx, by);
			cairo_paint(cr);
		}
	}
	if (n)
		stacks_draw_drop(cr, x, size);
	if (kn_dock_item >= 0 && kn_dock_item < (int)n) {
		/* The keyboard's: a ring in the accent, white outside it so that it shows on any glass. */
		int k = kn_dock_item;
		double ry = PAD - 1 + ICON - size[k];
		dock_box(x[k] - 1, ry - 1, size[k] + 2, size[k] + 2, &bx, &by);
		rounded(cr, bx, by, size[k] + 2, size[k] + 2, 7);
		cairo_set_source_rgb(cr, 1, 1, 1);
		cairo_set_line_width(cr, 4);
		cairo_stroke_preserve(cr);
		cairo_set_source_rgb(cr, accent_rgb[0], accent_rgb[1], accent_rgb[2]);
		cairo_set_line_width(cr, 2);
		cairo_stroke(cr);
	}
	if (tag_item >= 0 && tag_item < (int)n) {
		Tag *t = tag_get(item_says(items->pdata[tag_item]));
		if (!t->kept)
			tag_keep(t, cairo_get_target(cr));
		int tx, ty;
		tag_place(t, tag_item, x, size, &tx, &ty);
		cairo_set_source_surface(cr, t->kept, tx, ty);
		cairo_paint(cr);
	}
	return TRUE;
}

/* The item at x along the Dock window (dock_along), as it's drawn now. */
static int item_at(double wx)
{
	guint n = items->len;
	double x[n ? n : 1], size[n ? n : 1], l, r, bx = wx - dock_bx;
	dock_geometry(x, size, &l, &r);
	for (guint i = 0; i < n; i++)
		if (bx >= x[i] - GAP / 2. && bx < x[i] + size[i] + GAP / 2.)
			return i;
	return -1;
}

static void show_tag(int i)
{
	if (i == tag_item)
		return;
	tag_item = i;
	shape_dock();           /* (only does anything when cut to shape) */
	redraw_dock();
}

static gboolean hop(gpointer u)
{
	(void)u;
	gboolean more = FALSE;
	for (guint i = 0; i < items->len; i++) {
		Item *it = items->pdata[i];
		if (it->hop > 0) {
			it->hop--;
			more |= it->hop > 0;
			if (!dock_see_through())
				shape_dock();
			redraw_dock();
		}
	}
	return more;
}

#include "ready.h"

static void launchpad_hide(void);
static gboolean launchpad_dragged(double x, double y, gboolean drop);

static void launch(Item *it)
{
	if (!it->cmd)
		return;
	if (launcher_gone(it->launcher, it->cmd)) {
		item_unkeep(it);                /* (removed from this Mac: its icon goes too, keep.h) */
		return;
	}
	if (g_str_has_prefix(it->cmd, "g4-shell --open ")) {
		run(it->cmd);                   /* one of g4-shell's own (Launchpad): no hop */
		return;
	}
	run(it->cmd);
	if (motion_reduced() || dock_away || ready_at_once(it->cmd))
		return;
	it->hop = 54;                           /* (1.8 s, a hop every 0.45 s, at 30 a second) */
	g_timeout_add(33, hop, NULL);
}

static void click_item(Item *it)
{
	if (ready_second_click(it->cmd))
		return;
	/* Anything else in the Dock clicked while Launchpad's up puts Launchpad away. */
	if (!it->cmd || !strstr(it->cmd, "--open launchpad"))
		launchpad_hide();
	if (it->stack) {
		stack_open(it);
		return;
	}
	if (!it->wins->len && it->bus && session_bus()) {
		/* Running with no window (it stays a while after its last): a new one from it,
		 * at once, rather than through its command, a second start that hands over. */
		if (it->cmd && ready_take(it->cmd))
			return;                 /* (Files: it has one made already) */
		g_dbus_connection_call(session_bus(), it->bus, it->path, "org.gtk.Application", "Activate",
				       g_variant_new("(a{sv})", NULL), NULL, G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL, NULL);
		return;
	}
	if (!it->wins->len) {
		launch(it);
		return;
	}
	Window a = active_window();
	for (guint i = 0; i < it->wins->len; i++)
		if (g_array_index(it->wins, Window, i) == a) {
			/* Its window is at the front: the next one, or away. */
			if (it->wins->len > 1)
				activate(g_array_index(it->wins, Window, (i + 1) % it->wins->len));
			else
				minimise(a);
			return;
		}
	for (guint i = 0; i < it->wins->len; i++)
		activate(g_array_index(it->wins, Window, i));
}

/* Magnification eases in as the pointer arrives and out as it leaves. The Dock is
 * redrawn thirty times a second at most, as the compositor shows it: pointer motion
 * comes far faster, and each redraw is work for g4-shell, the X server and the
 * compositor. */
static guint mag_timer, motion_timer;
static double redrawn_at;

static void dock_frame(void)
{
	redrawn_at = g_get_monotonic_time() / 1e6;
	tag_item = kn_dock_item >= 0 ? kn_dock_item : hover;
	shape_dock();
	redraw_dock();
}

static gboolean mag_step(gpointer u)
{
	(void)u;
	double want = dock_px >= 0 ? 1 : 0;
	mag_amount += (want - mag_amount) * 0.58;
	if (fabs(want - mag_amount) < 0.02) mag_amount = want;
	dock_frame();
	if (mag_amount == want) { mag_timer = 0; return FALSE; }
	return TRUE;
}

static gboolean motion_step(gpointer u)
{
	(void)u;
	motion_timer = 0;
	if (!mag_timer)
		dock_frame();
	return FALSE;
}

/* The pointer, or something dragged, at x along the Dock (dock_along): the icons magnified about it
 * (the same kept sizes either way), its name over the one under it. */
static void dock_follow(double ex)
{
	if (dockhide_over(ex))
		return;                 /* (not there yet: once it is) */
	gboolean magnify = mag_px > ICON && !dock_still;
	if (magnify)
		dock_px = dock_last = ex - dock_bx;   /* (first: what's under it is then as it's drawn) */
	int i = item_at(ex);
	gboolean changed = i != hover;
	hover = i;
	if (changed && hardware_test)          /* (the tests: what's under the pointer, as drawn) */
		g_printerr("dock: over %s\n", i >= 0 && ((Item *)items->pdata[i])->name ? ((Item *)items->pdata[i])->name : "nothing");
	if (magnify) {
		if (!mag_timer && mag_amount < 1) mag_timer = g_timeout_add(33, mag_step, NULL);
		if (!mag_timer && !motion_timer) {
			double since = g_get_monotonic_time() / 1e6 - redrawn_at;
			if (since >= 1 / 30.0)
				dock_frame();
			else
				motion_timer = g_timeout_add(MAX(1, (int)((1 / 30.0 - since) * 1000)), motion_step, NULL);
		}
	} else if (changed) {
		show_tag(i);
	}
}

static gboolean on_dock_motion(GtkWidget *w, GdkEventMotion *e, gpointer u)
{
	(void)w; (void)u;
	if (launchpad_dragged(e->x_root - MX, e->y_root - MY, FALSE))
		return TRUE;
	if (kn_dock_item < 0)                   /* (the keyboard has the Dock, and the grab sends the pointer here from anywhere) */
		dock_follow(dock_along(e->x, e->y));
	return FALSE;
}

/* Gone from the Dock (the pointer, or a drag that left or was dropped). */
static void dock_unfollow(void)
{
	dockhide_gone();
	if (dock_away)
		return;
	hover = -1;
	show_tag(-1);
	if (mag_px > ICON && dock_px >= 0) {
		/* Shrinks back about the last point (dock_last), not jumping to the middle. */
		dock_px = -1;
		if (!mag_timer) mag_timer = g_timeout_add(33, mag_step, NULL);
	}
}

static gboolean on_dock_leave(GtkWidget *w, GdkEventCrossing *e, gpointer u)
{
	(void)w; (void)u;
	if (e->detail == GDK_NOTIFY_INFERIOR) return FALSE;
	if (kn_dock_item >= 0)
		dockhide_gone();
	else
		dock_unfollow();
	return FALSE;
}

static gboolean on_dock_enter(GtkWidget *w, GdkEventCrossing *e, gpointer u)
{
	(void)w; (void)u;
	if (dock_hides && e->detail != GDK_NOTIFY_INFERIOR)
		dockhide_over(dock_along(e->x, e->y));
	return FALSE;
}

static GtkWidget *menu_add(GtkWidget *menu, const char *label, GCallback cb, gpointer data);
static GtkWidget *menu_line(GtkWidget *menu);
static void style_menu(GtkWidget *menu);

/* A GTK program says where it is on the session bus (_GTK_UNIQUE_BUS_NAME and
 * _GTK_APPLICATION_OBJECT_PATH on its windows). Remembered while it runs, the Dock can
 * quit it properly, by its own Quit (app.quit), and keep its dot while it runs with no
 * window: G4 Linux's Calculator, Notes, Stickies and Text stay
 * five minutes after their last window closes. The dot goes when it leaves the bus. */
static void update_windows(void);
static void item_forget_bus(Item *it)
{
	if (it->watch)
		g_bus_unwatch_name(it->watch);
	it->watch = 0;
	g_clear_pointer(&it->bus, g_free);
	g_clear_pointer(&it->path, g_free);
}

static void item_bus_vanished(GDBusConnection *c, const char *name, gpointer u)
{
	Item *it = u;
	(void)c;
	/* A window still open has its program on another bus (another Mac's, over SSH, or one of its own): not
	 * looked for here again, or it would be found missing, and everything read and drawn again, for ever. */
	for (guint i = 0; i < it->wins->len; i++) {
		WinFacts *f = facts_for(g_array_index(it->wins, Window, i));
		if (!g_strcmp0(f->bus, name))
			g_clear_pointer(&f->bus, g_free);
	}
	item_forget_bus(it);
	update_windows();       /* (one not kept in the Dock goes from it now) */
	if (dock)
		gtk_widget_queue_draw(dock);
}

static void item_note_bus(Item *it, Window w)
{
	WinFacts *f = facts_for(w);
	if (!f->bus || !f->path || !g_strcmp0(f->bus, it->bus) || !session_bus())
		return;
	item_forget_bus(it);
	it->bus = g_strdup(f->bus);
	it->path = g_strdup(f->path);
	it->watch = g_bus_watch_name_on_connection(session_bus(), it->bus, G_BUS_NAME_WATCHER_FLAGS_NONE, NULL,
						   item_bus_vanished, it, NULL);
}

/* Its own Quit refused (no app.quit): its windows closed, as before. */
static void item_quit_done(GObject *c, GAsyncResult *r, gpointer wins)
{
	g_autoptr(GError) e = NULL;
	g_autoptr(GVariant) v = g_dbus_connection_call_finish(G_DBUS_CONNECTION(c), r, &e);
	for (guint i = 0; !v && i < ((GArray *)wins)->len; i++)
		close_window(g_array_index((GArray *)wins, Window, i));
	g_array_unref(wins);
}

/* Quit a program: a GTK program by its own Quit, which ends it (closing its windows
 * may leave it running a while); any other by closing its windows. */
static void item_quit(Item *it)
{
	if (it->bus && session_bus()) {
		GArray *wins = g_array_copy(it->wins);
		g_dbus_connection_call(session_bus(), it->bus, it->path, "org.gtk.Actions", "Activate",
				       g_variant_new("(sava{sv})", "quit", NULL, NULL), NULL, G_DBUS_CALL_FLAGS_NONE, 5000, NULL,
				       item_quit_done, wins);
		return;
	}
	for (guint i = 0; i < it->wins->len; i++)
		close_window(g_array_index(it->wins, Window, i));
}

static void on_activate_window(GtkMenuItem *m, gpointer w) { (void)m; activate(GPOINTER_TO_SIZE(w)); }
static GtkWidget *app_add(GtkWidget *menu, const char *label, GCallback cb, Item *it);
static void on_app_new(GtkMenuItem *m, gpointer u);
static void on_app_quit(GtkMenuItem *m, gpointer u);
static gboolean item_may_go(Item *it);
static void on_item_keep(GtkMenuItem *m, gpointer u);
static void on_item_remove(GtkMenuItem *m, gpointer u);
static void on_empty_trash(GtkMenuItem *m, gpointer u) { (void)m; (void)u; run("gio trash --empty"); }

/* A menu over the bar, UP pixels from it, its middle at MIDDLE along the main display; beside it, in a Dock at the side. */
static void menu_by_dock(GtkMenu *menu, int middle, int up, gint *x, gint *y)
{
	GtkRequisition r;
	gtk_widget_get_preferred_size(GTK_WIDGET(menu), NULL, &r);
	dockhide_menu(GTK_WIDGET(menu));
	if (dock_side == SIDE_BOTTOM) {
		*x = MX + CLAMP(middle - r.width / 2, 4, SW - r.width - 4);
		*y = MY + SH - DOCK_H - DOCK_UP - up - r.height;
		return;
	}
	*x = MX + (dock_side == SIDE_LEFT ? DOCK_UP + DOCK_H + up : SW - DOCK_UP - DOCK_H - up - r.width);
	*y = MY + CLAMP(middle - r.height / 2, BAR + 4, MAX(BAR + 4, SH - r.height - 4));
}

/* Over the middle of a Dock icon (MIDDLE: the screen's, not the icon's item, which may go while the menu is open). */
static void menu_over_dock(GtkMenu *menu, gint *x, gint *y, gboolean *push, gpointer middle)
{
	menu_by_dock(menu, GPOINTER_TO_INT(middle), (mag_px > ICON ? (int)((mag_px - ICON) * mag_amount) : 0) + 6, x, y);
	*push = FALSE;
}

/* The middle of an icon along the main display, at rest. */
static int item_middle(const Item *it) { return (dock_side == SIDE_BOTTOM ? dock_bar_x() : dock_bar_y()) + it->x + ICON / 2; }

static void item_menu(Item *it, GdkEventButton *e)
{
	GtkWidget *menu = gtk_menu_new();
	for (guint i = 0; i < it->wins->len; i++) {
		Window w = g_array_index(it->wins, Window, i);
		g_autofree char *t = window_title(w);
		GtkWidget *m = menu_add(menu, t, G_CALLBACK(on_activate_window), GSIZE_TO_POINTER(w));
		GtkWidget *l = gtk_bin_get_child(GTK_BIN(m));
		gtk_label_set_ellipsize(GTK_LABEL(l), PANGO_ELLIPSIZE_END);
		gtk_label_set_max_width_chars(GTK_LABEL(l), 34);
	}
	if (it->wins->len)
		menu_line(menu);
	if (it->trash)
		menu_add(menu, _("Empty Trash"), G_CALLBACK(on_empty_trash), NULL);
	if (it->stack)
		stack_menu(it, menu);
	if (it->cmd)
		app_add(menu, it->wins->len ? _("New Window") : _("Open"), G_CALLBACK(on_app_new), it);
	if (item_may_go(it))
		app_add(menu, _("Remove from Dock"), G_CALLBACK(on_item_remove), it);
	else if (!it->pinned && (it->cmd || it->launcher))
		app_add(menu, _("Keep in Dock"), G_CALLBACK(on_item_keep), it);
	if (item_running(it))
		app_add(menu, _("Quit"), G_CALLBACK(on_app_quit), it);
	style_menu(menu);
	if (hardware_test)
		g_printerr("dock: menu of %s: %s\n", it->name, item_running(it) ? "running" : "not running");
	G_GNUC_BEGIN_IGNORE_DEPRECATIONS
	gtk_menu_popup(GTK_MENU(menu), NULL, NULL, menu_over_dock, GINT_TO_POINTER(item_middle(it)), e->button, e->time);
	if (!e->button)          /* (by keyboard: its first choice chosen) */
		gtk_menu_shell_select_first(GTK_MENU_SHELL(menu), TRUE);
	G_GNUC_END_IGNORE_DEPRECATIONS
}

static void dock_menu(GdkEventButton *e);

static gboolean on_dock_press(GtkWidget *w, GdkEventButton *e, gpointer u)
{
	(void)w; (void)u;
	double at = dock_along(e->x, e->y);
	int i = item_at(at);
	if (e->type == GDK_BUTTON_PRESS && i < 0 && e->button == 3 && at >= dock_bx && at < dock_bx + dock_w) {
		dock_menu(e);                     /* (between the icons: the Dock's own menu) */
		return TRUE;
	}
	if (e->type != GDK_BUTTON_PRESS || i < 0)
		return FALSE;
	show_tag(-1);
	if (e->button == 3 || (e->state & GDK_CONTROL_MASK)) {
		item_menu(items->pdata[i], e);
	} else if (e->button == 1) {
		pressed = i;
		gtk_widget_queue_draw(dock);
	}
	return TRUE;
}
static gboolean on_dock_release(GtkWidget *w, GdkEventButton *e, gpointer u)
{
	(void)w; (void)u;
	if (launchpad_dragged(e->x_root - MX, e->y_root - MY, TRUE))
		return TRUE;
	int i = item_at(dock_along(e->x, e->y)), was = pressed;
	pressed = -1;
	gtk_widget_queue_draw(dock);
	if (e->button == 1 && was >= 0 && i == was)
		click_item(items->pdata[i]);
	dockhide_let_go();
	return TRUE;
}

static gboolean trash_full(void)
{
	g_autofree char *dir = g_build_filename(g_get_user_data_dir(), "Trash", "files", NULL);
	GDir *d = g_dir_open(dir, 0, NULL);
	gboolean full = d && g_dir_read_name(d);
	if (d)
		g_dir_close(d);
	return full;
}

/* Show the Trash full or empty, as it is. */
static int trash_shown = -1;
static void update_trash(void)
{
	int full = trash_full(), was = trash_shown;
	if (full == was || !items)
		return;
	trash_shown = full;
	for (guint i = 0; i < items->len; i++) {
		Item *it = items->pdata[i];
		cairo_surface_t *pic = it->trash ? icon_named(full ? "trash-full" : "trash") : NULL;
		if (pic) {
			if (it->icon)
				cairo_surface_destroy(it->icon);
			it->icon = pic;
		}
	}
	if (dock)
		gtk_widget_queue_draw(dock);
}

/* ------------------------------------------------------------- Menu bar -- */

static GtkWidget *bar, *app_item, *app_label, *clock_label, *window_menu, *battery_item, *wifi_item, *sound_item,
	*help_item, *help_area;
static char *help_status;       /* a help session's state, while one runs (g4-help-agent) */
static GtkWidget *battery_area, *battery_label, *wifi_area, *sound_area;
static gboolean bar_battery = TRUE, bar_percentage, bar_processor;   /* (the menu bar's options: load_menubar) */
static gboolean bar_bluetooth = TRUE;   /* Bluetooth's item, on a Mac with Bluetooth (bluetooth.h) */
static gboolean gm_programs_wanted;   /* (Programs in the menu bar: globalmenu.h) */
static void gm_rest(void);
static cairo_surface_t *bar_glass;
static gboolean bar_dark;
static double battery = -1, volume = -1;
static gboolean battery_unknown;       /* there is one, but how full it is isn't known (g4battery.h) */
static gboolean charging, muted;
static int wifi = -1;         /* -1 no card, 0 not connected, 1-3 bars */
#define WIFI_STRENGTH(cdbm) ((cdbm) > -6000 ? 3 : (cdbm) > -7200 ? 2 : 1)      /* (iwd counts in hundredths of a dBm) */
static Window last_active;    /* the window that was in front */

static GtkWidget *menu_add(GtkWidget *menu, const char *label, GCallback cb, gpointer data)
{
	GtkWidget *m = gtk_menu_item_new_with_label(label);
	if (cb)
		g_signal_connect(m, "activate", cb, data);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), m);
	return m;
}
static GtkWidget *menu_line(GtkWidget *menu)
{
	GtkWidget *m = gtk_separator_menu_item_new();
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), m);
	return m;
}

/* An item with something dim at its right: its keys (as signs, ⌥⌘⎋), or
 * a note ("1 update"). */
static GtkWidget *menu_add_keys(GtkWidget *menu, const char *label, const char *keys, GCallback cb, gpointer data)
{
	GtkWidget *m = gtk_menu_item_new(), *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 24);
	GtkWidget *l = gtk_label_new(label), *k = gtk_label_new(keys);
	gtk_label_set_xalign(GTK_LABEL(l), 0);
	gtk_style_context_add_class(gtk_widget_get_style_context(k), "g4-keys");
	gtk_box_pack_start(GTK_BOX(row), l, TRUE, TRUE, 0);
	gtk_box_pack_end(GTK_BOX(row), k, FALSE, FALSE, 0);
	gtk_container_add(GTK_CONTAINER(m), row);
	if (cb)
		g_signal_connect(m, "activate", cb, data);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), m);
	return m;
}

/* Rounded corners for a menu. With a compositor its own transparency does it. */
static void on_menu_size(GtkWidget *menu, GdkRectangle *a, gpointer u)
{
	(void)u;
	GtkWidget *top = gtk_widget_get_toplevel(menu);
	if (gtk_widget_get_realized(top) && !gdk_screen_is_composited(gtk_widget_get_screen(menu)))
		cut(gtk_widget_get_window(top), a->width, a->height, 7);
}
static void style_menu(GtkWidget *menu)
{
	gtk_menu_set_reserve_toggle_size(GTK_MENU(menu), FALSE);
	/* A window with transparency (32-bit), so that with the compositor running the
	 * rounded corners show what's behind them. GTK gives menus made before the
	 * compositor starts (the menu bar's, at login) an opaque one, which drew the
	 * corners black. (Without a compositor, on_menu_size cuts the corners instead.) */
	GdkVisual *rgba = gdk_screen_get_rgba_visual(gtk_widget_get_screen(menu));
	GtkWidget *top = gtk_widget_get_toplevel(menu);
	if (rgba && GTK_IS_WINDOW(top) && !gtk_widget_get_realized(top))
		gtk_widget_set_visual(top, rgba);
	g_signal_connect(menu, "size-allocate", G_CALLBACK(on_menu_size), NULL);
	gtk_widget_show_all(menu);
}

static void on_run(GtkMenuItem *m, const char *cmd) { (void)m; run(cmd); }

/* A question, with Cancel and a button that does it; for the power key (powerkey.h) with Restart and Sleep too. */
enum { ANSWER_RESTART = 1, ANSWER_SLEEP };
static int questions;         /* how many are open */
static gboolean mac_can_sleep(void);
static int question(const char *what, const char *detail, const char *yes, gboolean power)
{
	GtkWidget *d = gtk_message_dialog_new(NULL, 0, GTK_MESSAGE_WARNING, GTK_BUTTONS_NONE, "%s", what);
	gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", detail);
	if (power) {
		gtk_dialog_add_button(GTK_DIALOG(d), _("Restart"), ANSWER_RESTART);
		gtk_widget_set_sensitive(gtk_dialog_add_button(GTK_DIALOG(d), _("Sleep"), ANSWER_SLEEP), mac_can_sleep());
	}
	gtk_dialog_add_button(GTK_DIALOG(d), _("Cancel"), GTK_RESPONSE_CANCEL);
	GtkWidget *b = gtk_dialog_add_button(GTK_DIALOG(d), yes, GTK_RESPONSE_OK);
	gtk_style_context_add_class(gtk_widget_get_style_context(b), "suggested-action");
	gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
	gtk_window_set_position(GTK_WINDOW(d), GTK_WIN_POS_CENTER);
	gtk_window_set_keep_above(GTK_WINDOW(d), TRUE);
	gtk_window_set_skip_taskbar_hint(GTK_WINDOW(d), TRUE);
	/* It's asked for now. (Shift-Command-Q is taken before GTK hears of it: GTK would say that this window is from before the
	 * last click in the program in front, and g4-wm leave the keyboard, and Return, to that program.) */
	gtk_widget_realize(d);
	gdk_x11_window_set_user_time(gtk_widget_get_window(d), gdk_x11_get_server_time(gtk_widget_get_window(d)));
	questions++;
	int r = gtk_dialog_run(GTK_DIALOG(d));
	questions--;
	gtk_widget_destroy(d);
	return r;
}
static gboolean confirm(const char *what, const char *detail, const char *yes)
{
	return question(what, detail, yes, FALSE) == GTK_RESPONSE_OK;
}
static const char *machine_kind(void);
static char *about_label(void);
static void on_restart(GtkMenuItem *m, gpointer u)
{
	(void)m; (void)u;
	g_autofree char *q = g_strdup_printf(_("Restart the %s now?"), machine_kind());
	if (confirm(q, _("Save your work first: programs that are open will close."), _("Restart")))
		run("loginctl reboot");
}
static void on_shutdown(GtkMenuItem *m, gpointer u)
{
	(void)m; (void)u;
	g_autofree char *q = g_strdup_printf(_("Shut down the %s now?"), machine_kind());
	if (confirm(q, _("Save your work first: programs that are open will close."), _("Shut Down")))
		run("loginctl poweroff");
}
static void on_logout(GtkMenuItem *m, gpointer u)
{
	(void)m; (void)u;
	if (confirm(_("Log out now?"), _("Save your work first: programs that are open will close."), _("Log Out")))
		run("pkill -TERM -u \"$(id -u)\" -x g4-wm");
}

/* ---- About This PowerBook ---- */

static char *command_output(const char *cmd)
{
	char *out = NULL;
	char *argv[] = {"/bin/sh", "-c", (char *)cmd, NULL};
	g_spawn_sync(NULL, argv, NULL, G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, &out, NULL, NULL, NULL);
	if (!out)
		return g_strdup("");
	return g_strstrip(out);
}

/* "G4 Linux 27 Tasman, update 1": the release, and the update Software Update last
 * installed (none on a fresh CD). Shown wherever the system's version is. */
static char *os_version(void)
{
	return command_output("/usr/libexec/g4linux/fetch-info system || "
			      "(. /etc/os-release; echo \"$PRETTY_NAME\")");
}

static void about_row(GtkWidget *grid, int row, const char *key, const char *value)
{
	GtkWidget *k = gtk_label_new(key), *v = gtk_label_new(value);
	gtk_label_set_xalign(GTK_LABEL(k), 1);
	gtk_label_set_xalign(GTK_LABEL(v), 0);
	gtk_label_set_selectable(GTK_LABEL(v), TRUE);
	gtk_widget_set_can_focus(v, FALSE);
	gtk_style_context_add_class(gtk_widget_get_style_context(k), "g4-key");
	gtk_grid_attach(GTK_GRID(grid), k, 0, row, 1, 1);
	gtk_grid_attach(GTK_GRID(grid), v, 1, row, 1, 1);
}

static void on_more_info(GtkButton *b, gpointer u)
{
	(void)b; (void)u;
	/* System Information; fastfetch in a Terminal where it isn't installed (held open,
	 * quietly: g4-terminal has no "the child process exited" bar). */
	g_autofree char *title = about_label(), *quoted = g_shell_quote(title);
	g_autofree char *cmd = g_strdup_printf("g4-sysinfo || g4-terminal --title=%s --geometry=98x26 --hold -x fastfetch", quoted);
	run(cmd);
}

/* Which G4 this is, from Open Firmware and models.txt. */
typedef struct { char *id, *icon, *name, *detail; } Machine;
static Machine machine;

static void find_machine(void)
{
	g_autofree char *id = NULL, *table = NULL;
	if (hardware_test)
		id = g_strdup("PowerBook6,2");          /* the preview shows the 12-inch */
	else if (g_file_get_contents("/proc/device-tree/model", &id, NULL, NULL))
		g_strstrip(id);
	machine.id = g_strdup(id ? id : "");
	if (g_file_get_contents(DATA "/models.txt", &table, NULL, NULL)) {
		g_auto(GStrv) lines = g_strsplit(table, "\n", -1);
		for (char **l = lines; *l && !machine.name; l++) {
			g_auto(GStrv) f = g_strsplit(*l, "|", 4);
			if (g_strv_length(f) == 4 && !strcmp(f[0], machine.id)) {
				machine.icon = g_strdup(f[1]);
				machine.name = g_strdup(f[2]);
				machine.detail = g_strdup(f[3]);
			}
		}
	}
	if (!machine.name) {
		machine.icon = g_strdup("computer");
		machine.name = g_strdup("G4 Linux");
		machine.detail = g_strdup(machine.id);
	}
	/* The 12- and 14-inch iBook G4 share their model names: the panel's own
	 * size tells them apart (about 246 mm across, or 285). */
	if (g_str_has_prefix(machine.name, "iBook")) {
		GdkMonitor *mon = gdk_display_get_monitor(gdk_display_get_default(), 0);
		int mm = mon ? gdk_monitor_get_width_mm(mon) : 0;
		if (mm > 0) {
			gboolean big = mm > 265;
			char *detail = g_strdup_printf("%s, %s", big ? "14-inch" : "12-inch", machine.detail);
			g_free(machine.detail);
			machine.detail = detail;
			g_free(machine.icon);
			machine.icon = g_strdup(big ? "ibook-g4-14" : "ibook-g4-12");
		}
	}
}

/* "PowerBook", "iBook", "iMac", "eMac", "Power Mac", "Cube", "Mac mini", "Xserve": what to
 * call this Mac in a sentence, from models.txt's name less its G4 (the Cube before the
 * Power Mac it's named after); "Mac" for one models.txt doesn't know. The installer and the
 * Setup Assistant say it the same way (apps/setup's sui_machine). */
static const char *machine_kind(void)
{
	static const char *const kinds[][2] = {
		{"PowerBook", "PowerBook"}, {"iBook", "iBook"}, {"iMac", "iMac"}, {"eMac", "eMac"},
		{"Power Mac G4 Cube", "Cube"}, {"Power Mac", "Power Mac"}, {"Mac mini", "Mac mini"}, {"Xserve", "Xserve"},
	};
	for (guint i = 0; machine.name && i < G_N_ELEMENTS(kinds); i++)
		if (g_str_has_prefix(machine.name, kinds[i][0]))
			return kinds[i][1];
	return "Mac";
}

/* "About This PowerBook", "About This iMac", "About This Mac" */
static char *about_label(void)
{
	return g_strdup_printf(_("About This %s"), machine_kind());
}

static GtkWidget *machine_picture(void)
{
	g_autofree char *file = g_strdup_printf(DATA "/icons/models/%s.png", machine.icon);
	GdkPixbuf *p = gdk_pixbuf_new_from_file_at_scale(file, 168, 168, TRUE, NULL);
	/* No picture of this model: a PowerBook for a laptop; a desktop Mac (the Mac mini)
	 * gets the icon theme's computer below. */
	if (!p && !g_str_has_prefix(machine.id ? machine.id : "", "PowerMac"))
		p = gdk_pixbuf_new_from_file_at_scale(DATA "/icons/powerbook.png", 168, 168, TRUE, NULL);
	/* No picture of this model: a laptop from the icon theme (a monitor, "computer",
	 * looks wrong for a PowerBook); a desktop's is the computer below. */
	if (!p && !g_str_has_prefix(machine.id ? machine.id : "", "PowerMac"))
		p = gtk_icon_theme_load_icon(gtk_icon_theme_get_default(), "computer-laptop", 168, 0, NULL);
	if (!p)
		p = gtk_icon_theme_load_icon(gtk_icon_theme_get_default(), "computer", 128, 0, NULL);
	GtkWidget *img = p ? gtk_image_new_from_pixbuf(p) : gtk_image_new();
	if (p)
		g_object_unref(p);
	return img;
}

static void about(GtkMenuItem *m, gpointer u)
{
	(void)m; (void)u;
	static GtkWidget *win;
	if (win) {
		gtk_window_present(GTK_WINDOW(win));
		return;
	}
	g_autofree char *title = about_label();
	win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	gtk_window_set_title(GTK_WINDOW(win), title);
	gtk_window_set_skip_taskbar_hint(GTK_WINDOW(win), TRUE);
	gtk_window_set_resizable(GTK_WINDOW(win), FALSE);
	gtk_window_set_position(GTK_WINDOW(win), GTK_WIN_POS_CENTER);
	gtk_style_context_add_class(gtk_widget_get_style_context(win), "g4-about");
	g_signal_connect(win, "destroy", G_CALLBACK(gtk_widget_destroyed), &win);

	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	gtk_container_set_border_width(GTK_CONTAINER(box), 24);
	gtk_container_add(GTK_CONTAINER(win), box);
	GdkPixbuf *mark = gdk_pixbuf_new_from_file_at_scale(DATA "/welcome-g4.png", -1, 44, TRUE, NULL);
	if (mark) {
		gtk_box_pack_start(GTK_BOX(box), gtk_image_new_from_pixbuf(mark), FALSE, FALSE, 4);
		g_object_unref(mark);
	}
	gtk_box_pack_start(GTK_BOX(box), machine_picture(), FALSE, FALSE, 0);

	GtkWidget *name = gtk_label_new(NULL), *sub = gtk_label_new(machine.detail);
	g_autofree char *markup = g_markup_printf_escaped("<span size='21000' weight='600'>%s</span>", machine.name);
	gtk_label_set_markup(GTK_LABEL(name), markup);
	gtk_style_context_add_class(gtk_widget_get_style_context(sub), "g4-key");
	gtk_box_pack_start(GTK_BOX(box), name, FALSE, FALSE, 8);
	gtk_box_pack_start(GTK_BOX(box), sub, FALSE, FALSE, 0);

	GtkWidget *grid = gtk_grid_new();
	gtk_grid_set_row_spacing(GTK_GRID(grid), 5);
	gtk_grid_set_column_spacing(GTK_GRID(grid), 10);
	gtk_widget_set_halign(grid, GTK_ALIGN_CENTER);
	/* In the preview (emulation on the iMac) the hardware's are sample values. */
	g_autofree char *cpu = hardware_test ? g_strdup(_("PowerPC G4, 1 GHz + AltiVec"))
		: command_output("/usr/libexec/g4linux/fetch-info cpu");
	g_autofree char *mem = hardware_test ? g_strdup("1.25 GB")
		: command_output("awk '/^MemTotal/ { g = $2 / 1048576; printf \"%.2f GB\", int(g * 4 + .9) / 4 }' /proc/meminfo");
	g_autofree char *gpu = hardware_test ? g_strdup(_("NVIDIA GeForce FX Go5200, 64 MB"))
		: command_output("lspci 2>/dev/null | sed -n '/VGA compatible controller: /{s/.*controller: //; s/ (rev .*//; s/ Corporation//; "
				 "s/.*\\[AMD.ATI\\]/ATI/; s/ .*\\[\\(.*\\)\\]$/ \\1/; p}' | head -1 | cut -c1-46");   /* ("NVIDIA GeForce FX Go5200") */
	g_autofree char *os = os_version();
	g_autofree char *kern = command_output(hardware_test ? "echo \"Linux $(cat " DATA "/preview-kernel 2>/dev/null || ls /lib/modules | head -1)\"" : "uname -sr");
	about_row(grid, 0, _("Processor"), cpu);
	about_row(grid, 1, _("Memory"), mem);
	if (*gpu)
		about_row(grid, 2, _("Graphics"), gpu);
	about_row(grid, 3, _("System"), os);
	about_row(grid, 4, _("Kernel"), kern);
	gtk_box_pack_start(GTK_BOX(box), grid, FALSE, FALSE, 18);
	GtkWidget *more = gtk_button_new_with_label(_("More Info…"));
	gtk_widget_set_halign(more, GTK_ALIGN_CENTER);
	g_signal_connect(more, "clicked", G_CALLBACK(on_more_info), NULL);
	gtk_box_pack_start(GTK_BOX(box), more, FALSE, FALSE, 0);
	gtk_widget_show_all(win);
	gtk_widget_grab_focus(more);
}

/* ---- Choosing the wallpaper ---- */

static void set_wallpaper(const char *file, gboolean remember);
/* "aoraki-dusk.jpg" -> "Aoraki Dusk" */
static char *picture_name(const char *file)
{
	g_autofree char *base = g_path_get_basename(file);
	char *dot = strrchr(base, '.');
	if (dot)
		*dot = 0;
	gboolean first = TRUE;
	for (char *c = base; *c; c++) {
		if (*c == '-' || *c == '_') {
			*c = ' ';
			first = TRUE;
		} else {
			if (first)
				*c = g_ascii_toupper(*c);
			first = FALSE;
		}
	}
	/* (The files' own names have no macrons.) */
	static const char *const macrons[][2] = {{"Totaranui", "Tōtaranui"}, {"Tokangawha", "Tokangawhā"}};
	for (guint i = 0; i < G_N_ELEMENTS(macrons); i++)
		if (!strcmp(base, macrons[i][0]))
			return g_strdup(macrons[i][1]);
	return g_steal_pointer(&base);
}

#define THUMB_W 148
#define THUMB_H 111

/* A small picture of a wallpaper, with rounded corners: made when the system
 * was built, or now for a person's own. */
static GtkWidget *thumbnail(const char *file)
{
	g_autofree char *dir = g_path_get_dirname(file), *base = g_path_get_basename(file);
	g_autofree char *small = g_build_filename(dir, "thumbs", base, NULL);
	g_autoptr(GdkPixbuf) p = gdk_pixbuf_new_from_file(small, NULL);
	if (!p)
		p = gdk_pixbuf_new_from_file_at_scale(file, THUMB_W, THUMB_H, TRUE, NULL);
	cairo_surface_t *c = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, THUMB_W, THUMB_H);
	cairo_t *cr = cairo_create(c);
	rounded(cr, 0, 0, THUMB_W, THUMB_H, 7);
	cairo_clip(cr);
	set_look(cr, 0xccccd1, 0x3d3d40, 1);
	cairo_paint(cr);
	if (p) {
		gdk_cairo_set_source_pixbuf(cr, p, (THUMB_W - gdk_pixbuf_get_width(p)) / 2, (THUMB_H - gdk_pixbuf_get_height(p)) / 2);
		cairo_paint(cr);
	}
	cairo_destroy(cr);
	GtkWidget *image = gtk_image_new_from_surface(c);
	cairo_surface_destroy(c);
	return image;
}

static int by_version(gconstpointer a, gconstpointer b) { return strverscmp(*(char **)a, *(char **)b); }

/* Every wallpaper there is: the system's, then the person's own. */
static GPtrArray *all_wallpapers(void)
{
	GPtrArray *files = g_ptr_array_new_with_free_func(g_free);
	g_autofree char *own = g_build_filename(g_get_home_dir(), "Pictures", "Wallpapers", NULL);
	/* Wallpapers the system keeps out of the chooser (a personal build shows
	 * the Mac's instead of G4 Linux's abstract ones): one file name a line. */
	g_autofree char *hide_text = NULL;
	g_auto(GStrv) hidden = g_file_get_contents(DATA "/wallpapers/hidden.list", &hide_text, NULL, NULL)
		? g_strsplit(hide_text, "\n", -1) : NULL;
	const char *dirs[] = {DATA "/wallpapers", own};
	for (int d = 0; d < 2; d++) {
		GDir *dir = g_dir_open(dirs[d], 0, NULL);
		const char *n;
		guint from = files->len;
		while (dir && (n = g_dir_read_name(dir))) {
			if (!(g_str_has_suffix(n, ".jpg") || g_str_has_suffix(n, ".png") || g_str_has_suffix(n, ".jpeg")) ||
			    (d == 0 && hidden && g_strv_contains((const char *const *)hidden, n)))
				continue;
			char *path = g_build_filename(dirs[d], n, NULL);
			/* (a system picture's old name, a link to it: listed once, by its own name) */
			if (d == 0 && g_file_test(path, G_FILE_TEST_IS_SYMLINK))
				g_free(path);
			else
				g_ptr_array_add(files, path);
		}
		if (dir)
			g_dir_close(dir);
		if (files->len > from)
			qsort(files->pdata + from, files->len - from, sizeof(gpointer), by_version);
	}
	return files;
}

static void on_pick(GtkFlowBox *f, GtkFlowBoxChild *c, gpointer u)
{
	(void)f; (void)u;
	const char *file = g_object_get_data(G_OBJECT(c), "file");
	if (file && g_strcmp0(file, wall_file))
		set_wallpaper(file, TRUE);
}

static GtkWidget *add_tile(GtkWidget *flow, const char *file)
{
	g_autofree char *name = picture_name(file);
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4), *label = gtk_label_new(name);
	gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
	gtk_label_set_max_width_chars(GTK_LABEL(label), 18);
	gtk_box_pack_start(GTK_BOX(box), thumbnail(file), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(box), label, FALSE, FALSE, 0);
	GtkWidget *child = gtk_flow_box_child_new();
	gtk_container_add(GTK_CONTAINER(child), box);
	g_object_set_data_full(G_OBJECT(child), "file", g_strdup(file), g_free);
	gtk_container_add(GTK_CONTAINER(flow), child);
	if (!g_strcmp0(file, wall_file))
		gtk_flow_box_select_child(GTK_FLOW_BOX(flow), GTK_FLOW_BOX_CHILD(child));
	return child;
}

static void wallpapers(GtkMenuItem *m, gpointer u)
{
	(void)m; (void)u;
	static GtkWidget *win;
	if (win) {
		gtk_window_present(GTK_WINDOW(win));
		return;
	}
	win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	gtk_window_set_title(GTK_WINDOW(win), _("Wallpaper"));
	gtk_window_set_skip_taskbar_hint(GTK_WINDOW(win), TRUE);
	gtk_window_set_default_size(GTK_WINDOW(win), 4 * (THUMB_W + 26) + 34, 486);
	gtk_window_set_position(GTK_WINDOW(win), GTK_WIN_POS_CENTER);
	gtk_style_context_add_class(gtk_widget_get_style_context(win), "g4-walls");
	g_signal_connect(win, "destroy", G_CALLBACK(gtk_widget_destroyed), &win);
	GtkWidget *outer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL), *flow = gtk_flow_box_new();
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_flow_box_set_homogeneous(GTK_FLOW_BOX(flow), TRUE);
	gtk_flow_box_set_activate_on_single_click(GTK_FLOW_BOX(flow), TRUE);
	gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(flow), 5);
	gtk_flow_box_set_min_children_per_line(GTK_FLOW_BOX(flow), 2);
	g_signal_connect(flow, "child-activated", G_CALLBACK(on_pick), NULL);
	gtk_container_add(GTK_CONTAINER(scroll), flow);
	gtk_container_set_focus_vadjustment(GTK_CONTAINER(flow), gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scroll)));
	gtk_box_pack_start(GTK_BOX(outer), scroll, TRUE, TRUE, 0);
	gtk_container_add(GTK_CONTAINER(win), outer);
	g_autoptr(GPtrArray) files = all_wallpapers();
	GtkWidget *now = NULL;
	for (guint i = 0; i < files->len; i++) {
		GtkWidget *tile = add_tile(flow, files->pdata[i]);
		if (!g_strcmp0(files->pdata[i], wall_file))
			now = tile;
	}

	gtk_widget_show_all(win);
	if (now) {
		gtk_flow_box_select_child(GTK_FLOW_BOX(flow), GTK_FLOW_BOX_CHILD(now));
		gtk_widget_grab_focus(now);
	} else {
		gtk_flow_box_unselect_all(GTK_FLOW_BOX(flow));
	}
}

/* ---- Wi-Fi: the networks iwd sees, joined from the menu bar ----
 * iwd's D-Bus API (net.connman.iwd): the station's networks, strongest first;
 * Network.Connect to join; and an agent of ours that iwd asks for passwords.
 * G4_IWD_BUS=session talks to a stand-in iwd on the session bus (tests). */
#define IWD "net.connman.iwd"
#define AGENT_PATH "/org/g4linux/WifiAgent"
static GDBusConnection *iwd_bus;
/* The login screen comes before the network's services, so iwd may not be there yet. Asking for it must not
 * start it: D-Bus would, ahead of its own service and of the firewall (or where the owner has turned it off).
 * Only when it has run for a while and is gone, D-Bus may bring it back: three times at most, half a minute
 * apart. One that ends as soon as it has started (no Wi-Fi card, or somebody asked too early) is left alone. */
#define IWD_A_WHILE (30 * G_USEC_PER_SEC)
static int iwd_tries;
static gint64 iwd_since;

static GDBusCallFlags iwd_start(void)
{
	static gint64 last;
	gint64 now = g_get_monotonic_time();
	if (iwd_tries <= 0 || (last && now - last < IWD_A_WHILE))
		return G_DBUS_CALL_FLAGS_NO_AUTO_START;
	iwd_tries--;
	last = now;
	return G_DBUS_CALL_FLAGS_NONE;
}

static GDBusConnection *iwd_connection(void)
{
	if (!iwd_bus)
		iwd_bus = g_bus_get_sync(g_strcmp0(g_getenv("G4_IWD_BUS"), "session") ? G_BUS_TYPE_SYSTEM : G_BUS_TYPE_SESSION, NULL, NULL);
	return iwd_bus;
}

static void notice(const char *title, const char *detail)
{
	GtkWidget *d = gtk_message_dialog_new(NULL, 0, GTK_MESSAGE_INFO, GTK_BUTTONS_OK, "%s", title);
	if (detail)
		gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", detail);
	gtk_window_set_position(GTK_WINDOW(d), GTK_WIN_POS_CENTER);
	gtk_window_set_keep_above(GTK_WINDOW(d), TRUE);
	gtk_window_set_skip_taskbar_hint(GTK_WINDOW(d), TRUE);
	g_signal_connect(d, "response", G_CALLBACK(gtk_widget_destroy), NULL);
	gtk_widget_show_all(d);
}

typedef struct { char *path, *name, *type; gboolean connected; int signal; } Net;
static void net_free(Net *n)
{
	g_free(n->path);
	g_free(n->name);
	g_free(n->type);
	g_free(n);
}

/* The station (the Wi-Fi card iwd drives) and the networks it sees, strongest first. */
static GPtrArray *wifi_networks(char **station_out)
{
	GPtrArray *nets = g_ptr_array_new_with_free_func((GDestroyNotify)net_free);
	GDBusConnection *c = iwd_connection();
	if (!c)
		return nets;
	g_autoptr(GVariant) objs = g_dbus_connection_call_sync(c, IWD, "/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects",
							       NULL, G_VARIANT_TYPE("(a{oa{sa{sv}}})"), iwd_start(), 1500, NULL, NULL);
	if (!objs)
		return nets;
	g_autoptr(GVariant) dict = g_variant_get_child_value(objs, 0);
	g_autofree char *station = NULL;
	GVariantIter it;
	const char *path;
	GVariant *ifaces;
	g_variant_iter_init(&it, dict);
	while (g_variant_iter_next(&it, "{&o@a{sa{sv}}}", &path, &ifaces)) {
		g_autoptr(GVariant) st = g_variant_lookup_value(ifaces, "net.connman.iwd.Station", G_VARIANT_TYPE("a{sv}"));
		if (st && !station)
			station = g_strdup(path);
		g_variant_unref(ifaces);
	}
	if (!station)
		return nets;
	g_autoptr(GVariant) ordered = g_dbus_connection_call_sync(c, IWD, station, "net.connman.iwd.Station", "GetOrderedNetworks",
								  NULL, G_VARIANT_TYPE("(a(on))"), G_DBUS_CALL_FLAGS_NONE, 1500, NULL, NULL);
	if (ordered) {
		g_autoptr(GVariant) list = g_variant_get_child_value(ordered, 0);
		GVariantIter li;
		const char *np;
		gint16 signal;
		g_variant_iter_init(&li, list);
		while (g_variant_iter_next(&li, "(&on)", &np, &signal)) {
			g_autoptr(GVariant) ifs = g_variant_lookup_value(dict, np, G_VARIANT_TYPE("a{sa{sv}}"));
			g_autoptr(GVariant) props = ifs ? g_variant_lookup_value(ifs, "net.connman.iwd.Network", G_VARIANT_TYPE("a{sv}")) : NULL;
			if (!props)
				continue;
			Net *n = g_new0(Net, 1);
			n->path = g_strdup(np);
			n->signal = signal;
			if (!g_variant_lookup(props, "Name", "s", &n->name))
				n->name = g_strdup(_("(no name)"));
			if (!g_variant_lookup(props, "Type", "s", &n->type))
				n->type = g_strdup("psk");
			g_variant_lookup(props, "Connected", "b", &n->connected);
			g_ptr_array_add(nets, n);
		}
	}
	if (station_out)
		*station_out = g_steal_pointer(&station);
	return nets;
}

static void on_joined(GObject *src, GAsyncResult *res, gpointer name)
{
	g_autoptr(GError) err = NULL;
	g_autoptr(GVariant) r = g_dbus_connection_call_finish(G_DBUS_CONNECTION(src), res, &err);
	if (err) {
		g_autofree char *remote = g_dbus_error_get_remote_error(err);
		/* Cancelled at the password, or replaced by another join: nothing to say. */
		if (g_strcmp0(remote, "net.connman.iwd.Aborted") && g_strcmp0(remote, "net.connman.iwd.Agent.Error.Canceled")
		    && g_strcmp0(remote, "net.connman.iwd.InProgress")) {
			g_autofree char *title = g_strdup_printf(_("Couldn't join “%s”"), (char *)name);
			notice(title, !g_strcmp0(remote, "net.connman.iwd.Failed") || !g_strcmp0(remote, "net.connman.iwd.InvalidFormat")
				? _("Check the password and try again.") : _("The network didn't answer. Move closer to it, or try again."));
		}
	}
	g_free(name);
}

static void on_join(GtkMenuItem *m, gpointer u)
{
	(void)u;
	const char *path = g_object_get_data(G_OBJECT(m), "path");
	const char *name = g_object_get_data(G_OBJECT(m), "name");
	if (!path || !iwd_connection())
		return;
	g_dbus_connection_call(iwd_connection(), IWD, path, "net.connman.iwd.Network", "Connect", NULL, NULL,
			       G_DBUS_CALL_FLAGS_NONE, 120000, NULL, on_joined, g_strdup(name));
}

/* ---- The agent: iwd asks it for a network's password ---- */
static GDBusMethodInvocation *asking;
static GtkWidget *ask_win, *ask_entry;

static void ask_answer(gboolean join)
{
	GDBusMethodInvocation *inv = g_steal_pointer(&asking);
	if (inv) {
		if (join)
			g_dbus_method_invocation_return_value(inv, g_variant_new("(s)", gtk_entry_get_text(GTK_ENTRY(ask_entry))));
		else
			g_dbus_method_invocation_return_dbus_error(inv, "net.connman.iwd.Agent.Error.Canceled", "Cancelled");
	}
	if (ask_win)
		gtk_widget_destroy(ask_win);
}
static void on_ask_join(GtkWidget *w, gpointer u) { (void)w; (void)u; ask_answer(TRUE); }
static void on_ask_cancel(GtkWidget *w, gpointer u) { (void)w; (void)u; ask_answer(FALSE); }
static void on_ask_closed(GtkWidget *w, gpointer u) { (void)w; (void)u; ask_win = NULL; ask_answer(FALSE); }
static void on_ask_show(GtkToggleButton *b, gpointer u) { (void)u; gtk_entry_set_visibility(GTK_ENTRY(ask_entry), gtk_toggle_button_get_active(b)); }

static void ask_password(GDBusMethodInvocation *inv, const char *network)
{
	if (asking)
		ask_answer(FALSE);        /* one question at a time */
	asking = inv;
	g_autoptr(GVariant) v = g_dbus_connection_call_sync(iwd_connection(), IWD, network, "org.freedesktop.DBus.Properties", "Get",
							    g_variant_new("(ss)", "net.connman.iwd.Network", "Name"),
							    G_VARIANT_TYPE("(v)"), G_DBUS_CALL_FLAGS_NONE, 1500, NULL, NULL);
	g_autoptr(GVariant) inner = v ? g_variant_get_child_value(v, 0) : NULL;
	g_autoptr(GVariant) name = inner ? g_variant_get_variant(inner) : NULL;

	ask_win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	gtk_window_set_title(GTK_WINDOW(ask_win), "Wi-Fi");
	gtk_window_set_resizable(GTK_WINDOW(ask_win), FALSE);
	gtk_window_set_position(GTK_WINDOW(ask_win), GTK_WIN_POS_CENTER);
	gtk_window_set_keep_above(GTK_WINDOW(ask_win), TRUE);
	gtk_window_set_skip_taskbar_hint(GTK_WINDOW(ask_win), TRUE);
	gtk_style_context_add_class(gtk_widget_get_style_context(ask_win), "g4-about");
	g_signal_connect(ask_win, "destroy", G_CALLBACK(on_ask_closed), NULL);

	GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16), *col = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	gtk_container_set_border_width(GTK_CONTAINER(row), 20);
	gtk_container_add(GTK_CONTAINER(ask_win), row);
	GtkWidget *img = gtk_image_new_from_icon_name("network-wireless", GTK_ICON_SIZE_DIALOG);
	gtk_widget_set_valign(img, GTK_ALIGN_START);
	gtk_box_pack_start(GTK_BOX(row), img, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(row), col, TRUE, TRUE, 0);
	g_autofree char *title = g_strdup_printf(_("The Wi-Fi network “%s” needs a password."),
						 name && g_variant_is_of_type(name, G_VARIANT_TYPE_STRING) ? g_variant_get_string(name, NULL) : "");
	GtkWidget *t = gtk_label_new(title);
	gtk_label_set_xalign(GTK_LABEL(t), 0);
	gtk_label_set_line_wrap(GTK_LABEL(t), TRUE);
	gtk_label_set_max_width_chars(GTK_LABEL(t), 40);
	gtk_style_context_add_class(gtk_widget_get_style_context(t), "g4-update-title");
	gtk_box_pack_start(GTK_BOX(col), t, FALSE, FALSE, 0);
	ask_entry = gtk_entry_new();
	gtk_entry_set_visibility(GTK_ENTRY(ask_entry), FALSE);
	gtk_entry_set_input_purpose(GTK_ENTRY(ask_entry), GTK_INPUT_PURPOSE_PASSWORD);
	gtk_entry_set_placeholder_text(GTK_ENTRY(ask_entry), _("Password"));
	gtk_entry_set_width_chars(GTK_ENTRY(ask_entry), 32);
	g_signal_connect(ask_entry, "activate", G_CALLBACK(on_ask_join), NULL);
	gtk_box_pack_start(GTK_BOX(col), ask_entry, FALSE, FALSE, 0);
	GtkWidget *show = gtk_check_button_new_with_label(_("Show password"));
	g_signal_connect(show, "toggled", G_CALLBACK(on_ask_show), NULL);
	gtk_box_pack_start(GTK_BOX(col), show, FALSE, FALSE, 0);
	GtkWidget *buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	gtk_widget_set_halign(buttons, GTK_ALIGN_END);
	gtk_widget_set_margin_top(buttons, 8);
	GtkWidget *cancel = gtk_button_new_with_label(_("Cancel")), *join = gtk_button_new_with_label(_("Join"));
	gtk_style_context_add_class(gtk_widget_get_style_context(join), "suggested-action");
	g_signal_connect(cancel, "clicked", G_CALLBACK(on_ask_cancel), NULL);
	g_signal_connect(join, "clicked", G_CALLBACK(on_ask_join), NULL);
	gtk_box_pack_start(GTK_BOX(buttons), cancel, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(buttons), join, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(col), buttons, FALSE, FALSE, 0);
	gtk_widget_show_all(ask_win);
	gtk_window_present(GTK_WINDOW(ask_win));
	gtk_widget_grab_focus(ask_entry);
}

static void on_agent_call(GDBusConnection *c, const char *sender, const char *path, const char *iface, const char *method,
			  GVariant *args, GDBusMethodInvocation *inv, gpointer u)
{
	(void)c; (void)sender; (void)path; (void)iface; (void)u;
	if (!strcmp(method, "RequestPassphrase")) {
		const char *network;
		g_variant_get(args, "(&o)", &network);
		ask_password(inv, network);
	} else if (!strcmp(method, "Cancel")) {
		if (ask_win)
			gtk_widget_destroy(ask_win);       /* iwd gave up waiting */
		g_dbus_method_invocation_return_value(inv, NULL);
	} else if (!strcmp(method, "Release")) {
		g_dbus_method_invocation_return_value(inv, NULL);
	} else {
		/* Enterprise (802.1X) networks: iwctl in Terminal handles those. */
		g_dbus_method_invocation_return_dbus_error(inv, "net.connman.iwd.Agent.Error.Canceled", "Not supported here");
	}
}

static const char agent_xml[] =
	"<node><interface name='net.connman.iwd.Agent'>"
	"<method name='Release'/>"
	"<method name='RequestPassphrase'><arg type='o' direction='in'/><arg type='s' direction='out'/></method>"
	"<method name='RequestPrivateKeyPassphrase'><arg type='o' direction='in'/><arg type='s' direction='out'/></method>"
	"<method name='RequestUserNameAndPassword'><arg type='o' direction='in'/><arg type='s' direction='out'/><arg type='s' direction='out'/></method>"
	"<method name='RequestUserPassword'><arg type='o' direction='in'/><arg type='s' direction='in'/><arg type='s' direction='out'/></method>"
	"<method name='Cancel'><arg type='s' direction='in'/></method>"
	"</interface></node>";

/* Whenever iwd starts (or is there already), hand it our agent. */
static void on_iwd_appeared(GDBusConnection *c, const char *name, const char *owner, gpointer u)
{
	(void)name; (void)owner; (void)u;
	iwd_since = g_get_monotonic_time();
	iwd_tries = 0;
	static guint registered;
	if (!registered) {
		static const GDBusInterfaceVTable vtable = {on_agent_call, NULL, NULL, {0}};
		GDBusNodeInfo *info = g_dbus_node_info_new_for_xml(agent_xml, NULL);
		if (info) {
			registered = g_dbus_connection_register_object(c, AGENT_PATH, info->interfaces[0], &vtable, NULL, NULL, NULL);
			g_dbus_node_info_unref(info);
		}
	}
	g_dbus_connection_call(c, IWD, "/net/connman/iwd", "net.connman.iwd.AgentManager", "RegisterAgent",
			       g_variant_new("(o)", AGENT_PATH), NULL, G_DBUS_CALL_FLAGS_NO_AUTO_START, -1, NULL, NULL, NULL);
}

/* It's gone (or wasn't there when we began to look). */
static void on_iwd_vanished(GDBusConnection *c, const char *name, gpointer u)
{
	(void)c; (void)name; (void)u;
	iwd_tries = iwd_since && g_get_monotonic_time() - iwd_since >= IWD_A_WHILE ? 3 : 0;
	iwd_since = 0;
}

static void wifi_start(void)
{
	GDBusConnection *c = iwd_connection();
	if (c)
		g_bus_watch_name_on_connection(c, IWD, G_BUS_NAME_WATCHER_FLAGS_NONE, on_iwd_appeared, on_iwd_vanished, NULL, NULL);
}

/* ---- Wi-Fi Settings: a window, not iwctl in Terminal ----
 * Wi-Fi on or off (iwd's Device.Powered); the networks this Mac has joined (iwd's
 * KnownNetworks), each to join by itself or forget; Join Other Network… for a hidden
 * one (Station.ConnectHiddenNetwork: the agent above asks its password); and
 * Advanced… (iwctl in Terminal) for what this doesn't cover, such as 802.1X. */
static GtkWidget *ws_win, *ws_list, *ws_power;
static char *ws_device;

/* iwd's objects: { path: { interface: { property: value } } }, or NULL. */
static GVariant *iwd_managed(void)
{
	GDBusConnection *c = iwd_connection();
	if (!c)
		return NULL;
	g_autoptr(GVariant) objs = g_dbus_connection_call_sync(c, IWD, "/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects",
							       NULL, G_VARIANT_TYPE("(a{oa{sa{sv}}})"), iwd_start(), 1500, NULL, NULL);
	return objs ? g_variant_get_child_value(objs, 0) : NULL;
}

/* The first object with the interface, and (if asked) its properties. */
static char *iwd_first(GVariant *dict, const char *iface, GVariant **props)
{
	GVariantIter it;
	const char *path;
	GVariant *ifaces;
	g_variant_iter_init(&it, dict);
	while (g_variant_iter_next(&it, "{&o@a{sa{sv}}}", &path, &ifaces)) {
		GVariant *p = g_variant_lookup_value(ifaces, iface, G_VARIANT_TYPE("a{sv}"));
		g_variant_unref(ifaces);
		if (p) {
			if (props)
				*props = p;
			else
				g_variant_unref(p);
			return g_strdup(path);
		}
	}
	return NULL;
}

typedef struct { char *path, *name, *type, *last; gboolean autoconnect; } WifiKnown;
static void wifi_known_free(WifiKnown *k)
{
	g_free(k->path);
	g_free(k->name);
	g_free(k->type);
	g_free(k->last);
	g_free(k);
}
static gint wifi_known_newest_first(gconstpointer a, gconstpointer b)
{
	return g_strcmp0((*(WifiKnown **)b)->last, (*(WifiKnown **)a)->last);
}

static void ws_set(const char *path, const char *iface, const char *prop, gboolean value)
{
	if (path && iwd_connection())
		g_dbus_connection_call(iwd_connection(), IWD, path, "org.freedesktop.DBus.Properties", "Set",
				       g_variant_new("(ssv)", iface, prop, g_variant_new_boolean(value)),
				       NULL, G_DBUS_CALL_FLAGS_NONE, 10000, NULL, NULL, NULL);
}

static gboolean on_ws_power(GtkSwitch *s, gboolean state, gpointer u)
{
	(void)s; (void)u;
	ws_set(ws_device, "net.connman.iwd.Device", "Powered", state);
	return FALSE;
}

static void on_ws_auto(GtkToggleButton *b, gpointer u)
{
	(void)u;
	ws_set(g_object_get_data(G_OBJECT(b), "path"), "net.connman.iwd.KnownNetwork", "AutoConnect",
	       gtk_toggle_button_get_active(b));
}

static void ws_fill(void);
static void on_ws_forgotten(GObject *src, GAsyncResult *res, gpointer u)
{
	(void)u;
	g_autoptr(GVariant) r = g_dbus_connection_call_finish(G_DBUS_CONNECTION(src), res, NULL);
	ws_fill();
}

static void on_ws_forget(GtkButton *b, gpointer u)
{
	(void)u;
	const char *path = g_object_get_data(G_OBJECT(b), "path");
	const char *name = g_object_get_data(G_OBJECT(b), "name");
	g_autofree char *q = g_strdup_printf(_("Forget the Wi-Fi network “%s”?"), name ? name : "");
	if (!path || !confirm(q, _("This Mac won't join it by itself any more, and you'll need its password to join it again."), _("Forget")))
		return;
	g_dbus_connection_call(iwd_connection(), IWD, path, "net.connman.iwd.KnownNetwork", "Forget", NULL, NULL,
			       G_DBUS_CALL_FLAGS_NONE, 10000, NULL, on_ws_forgotten, NULL);
}

static void ws_fill(void)
{
	if (!ws_win)
		return;
	GList *kids = gtk_container_get_children(GTK_CONTAINER(ws_list));
	for (GList *k = kids; k; k = k->next)
		gtk_widget_destroy(k->data);
	g_list_free(kids);
	g_autoptr(GVariant) dict = iwd_managed();
	g_clear_pointer(&ws_device, g_free);
	gboolean powered = FALSE;
	g_autoptr(GPtrArray) known = g_ptr_array_new_with_free_func((GDestroyNotify)wifi_known_free);
	if (dict) {
		GVariant *dp = NULL;
		ws_device = iwd_first(dict, "net.connman.iwd.Device", &dp);
		if (dp) {
			g_variant_lookup(dp, "Powered", "b", &powered);
			g_variant_unref(dp);
		}
		GVariantIter it;
		const char *path;
		GVariant *ifaces;
		g_variant_iter_init(&it, dict);
		while (g_variant_iter_next(&it, "{&o@a{sa{sv}}}", &path, &ifaces)) {
			g_autoptr(GVariant) p = g_variant_lookup_value(ifaces, "net.connman.iwd.KnownNetwork", G_VARIANT_TYPE("a{sv}"));
			g_variant_unref(ifaces);
			if (!p)
				continue;
			WifiKnown *k = g_new0(WifiKnown, 1);
			k->path = g_strdup(path);
			if (!g_variant_lookup(p, "Name", "s", &k->name))
				k->name = g_strdup(_("(no name)"));
			if (!g_variant_lookup(p, "Type", "s", &k->type))
				k->type = g_strdup("psk");
			g_variant_lookup(p, "LastConnectedTime", "s", &k->last);
			k->autoconnect = TRUE;
			g_variant_lookup(p, "AutoConnect", "b", &k->autoconnect);
			g_ptr_array_add(known, k);
		}
	}
	g_ptr_array_sort(known, wifi_known_newest_first);

	g_signal_handlers_block_by_func(ws_power, on_ws_power, NULL);
	gtk_switch_set_active(GTK_SWITCH(ws_power), powered);
	g_signal_handlers_unblock_by_func(ws_power, on_ws_power, NULL);
	gtk_widget_set_sensitive(ws_power, ws_device != NULL);

	if (!known->len) {
		GtkWidget *l = gtk_label_new(ws_device ? _("No networks yet: choose one from the Wi-Fi menu in the menu bar, and this Mac remembers it.")
						       : _("This Mac has no Wi-Fi card that iwd can use."));
		gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
		gtk_label_set_max_width_chars(GTK_LABEL(l), 44);
		gtk_label_set_xalign(GTK_LABEL(l), 0);
		gtk_style_context_add_class(gtk_widget_get_style_context(l), "dim-label");
		gtk_box_pack_start(GTK_BOX(ws_list), l, FALSE, FALSE, 6);
	}
	for (guint i = 0; i < known->len; i++) {
		WifiKnown *k = known->pdata[i];
		GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
		g_autofree char *open = g_strconcat("  ", C_("network", "(open)"), NULL);
		g_autofree char *label = g_strdup_printf("%s%s", k->name, !strcmp(k->type, "open") ? open : "");
		GtkWidget *name = gtk_label_new(label);
		gtk_label_set_xalign(GTK_LABEL(name), 0);
		gtk_label_set_ellipsize(GTK_LABEL(name), PANGO_ELLIPSIZE_END);
		gtk_box_pack_start(GTK_BOX(row), name, TRUE, TRUE, 0);
		GtkWidget *autoj = gtk_check_button_new_with_label(_("Join automatically"));
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(autoj), k->autoconnect);
		g_object_set_data_full(G_OBJECT(autoj), "path", g_strdup(k->path), g_free);
		g_signal_connect(autoj, "toggled", G_CALLBACK(on_ws_auto), NULL);
		gtk_box_pack_start(GTK_BOX(row), autoj, FALSE, FALSE, 0);
		GtkWidget *forget = gtk_button_new_with_label(_("Forget"));
		g_object_set_data_full(G_OBJECT(forget), "path", g_strdup(k->path), g_free);
		g_object_set_data_full(G_OBJECT(forget), "name", g_strdup(k->name), g_free);
		g_signal_connect(forget, "clicked", G_CALLBACK(on_ws_forget), NULL);
		gtk_box_pack_start(GTK_BOX(row), forget, FALSE, FALSE, 0);
		gtk_box_pack_start(GTK_BOX(ws_list), row, FALSE, FALSE, 0);
	}
	gtk_widget_show_all(ws_list);
}

static void on_ws_hidden_join(GtkWidget *w, gpointer entry)
{
	const char *name = gtk_entry_get_text(GTK_ENTRY(entry));
	if (!*name)
		return;
	g_autoptr(GVariant) dict = iwd_managed();
	g_autofree char *station = dict ? iwd_first(dict, "net.connman.iwd.Station", NULL) : NULL;
	if (!station) {
		notice(_("Wi-Fi is off"), _("Turn Wi-Fi on in Wi-Fi Settings, then try again."));
		return;
	}
	g_dbus_connection_call(iwd_connection(), IWD, station, "net.connman.iwd.Station", "ConnectHiddenNetwork",
			       g_variant_new("(s)", name), NULL, G_DBUS_CALL_FLAGS_NONE, 120000, NULL, on_joined, g_strdup(name));
	gtk_widget_destroy(gtk_widget_get_toplevel(w));
}

static void on_ws_cancel_window(GtkWidget *w, gpointer u) { (void)u; gtk_widget_destroy(gtk_widget_get_toplevel(w)); }

static void on_ws_other(GtkButton *b, gpointer u)
{
	(void)b; (void)u;
	GtkWidget *w = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	gtk_window_set_title(GTK_WINDOW(w), _("Join Other Network"));
	gtk_window_set_resizable(GTK_WINDOW(w), FALSE);
	gtk_window_set_position(GTK_WINDOW(w), GTK_WIN_POS_CENTER);
	gtk_window_set_keep_above(GTK_WINDOW(w), TRUE);
	gtk_style_context_add_class(gtk_widget_get_style_context(w), "g4-about");
	GtkWidget *col = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	gtk_container_set_border_width(GTK_CONTAINER(col), 20);
	gtk_container_add(GTK_CONTAINER(w), col);
	GtkWidget *t = gtk_label_new(_("Join a Wi-Fi network that doesn't show its name."));
	gtk_label_set_xalign(GTK_LABEL(t), 0);
	gtk_style_context_add_class(gtk_widget_get_style_context(t), "g4-update-title");
	gtk_box_pack_start(GTK_BOX(col), t, FALSE, FALSE, 0);
	GtkWidget *entry = gtk_entry_new();
	gtk_entry_set_placeholder_text(GTK_ENTRY(entry), _("Network name"));
	gtk_entry_set_width_chars(GTK_ENTRY(entry), 32);
	g_signal_connect(entry, "activate", G_CALLBACK(on_ws_hidden_join), entry);
	gtk_box_pack_start(GTK_BOX(col), entry, FALSE, FALSE, 0);
	GtkWidget *note = gtk_label_new(_("If it has a password, you'll be asked for it next."));
	gtk_label_set_xalign(GTK_LABEL(note), 0);
	gtk_style_context_add_class(gtk_widget_get_style_context(note), "dim-label");
	gtk_box_pack_start(GTK_BOX(col), note, FALSE, FALSE, 0);
	GtkWidget *buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	gtk_widget_set_halign(buttons, GTK_ALIGN_END);
	gtk_widget_set_margin_top(buttons, 8);
	GtkWidget *cancel = gtk_button_new_with_label(_("Cancel")), *join = gtk_button_new_with_label(_("Join"));
	gtk_style_context_add_class(gtk_widget_get_style_context(join), "suggested-action");
	g_signal_connect(cancel, "clicked", G_CALLBACK(on_ws_cancel_window), NULL);
	g_signal_connect(join, "clicked", G_CALLBACK(on_ws_hidden_join), entry);
	gtk_box_pack_start(GTK_BOX(buttons), cancel, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(buttons), join, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(col), buttons, FALSE, FALSE, 0);
	gtk_widget_show_all(w);
	gtk_window_present(GTK_WINDOW(w));
}

static void on_ws_advanced(GtkButton *b, gpointer u) { (void)b; (void)u; run("g4-terminal --title='Wi-Fi' -x iwctl"); }
static void on_ws_closed(GtkWidget *w, gpointer u) { (void)w; (void)u; ws_win = NULL; }

static void on_wifi_settings(GtkMenuItem *m, gpointer u)
{
	(void)m; (void)u;
	if (ws_win) {
		ws_fill();
		gtk_window_present(GTK_WINDOW(ws_win));
		return;
	}
	ws_win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	gtk_window_set_title(GTK_WINDOW(ws_win), "Wi-Fi");
	gtk_window_set_default_size(GTK_WINDOW(ws_win), 520, -1);
	gtk_window_set_position(GTK_WINDOW(ws_win), GTK_WIN_POS_CENTER);
	gtk_style_context_add_class(gtk_widget_get_style_context(ws_win), "g4-about");
	g_signal_connect(ws_win, "destroy", G_CALLBACK(on_ws_closed), NULL);
	GtkWidget *col = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
	gtk_container_set_border_width(GTK_CONTAINER(col), 20);
	gtk_container_add(GTK_CONTAINER(ws_win), col);

	GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
	gtk_box_pack_start(GTK_BOX(top), gtk_image_new_from_icon_name("network-wireless", GTK_ICON_SIZE_DIALOG), FALSE, FALSE, 0);
	GtkWidget *title = gtk_label_new("Wi-Fi");
	gtk_label_set_xalign(GTK_LABEL(title), 0);
	gtk_style_context_add_class(gtk_widget_get_style_context(title), "g4-update-title");
	gtk_box_pack_start(GTK_BOX(top), title, TRUE, TRUE, 0);
	ws_power = gtk_switch_new();
	gtk_widget_set_valign(ws_power, GTK_ALIGN_CENTER);
	g_signal_connect(ws_power, "state-set", G_CALLBACK(on_ws_power), NULL);
	gtk_box_pack_start(GTK_BOX(top), ws_power, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(col), top, FALSE, FALSE, 0);

	GtkWidget *head = gtk_label_new(_("Networks this Mac has joined"));
	gtk_label_set_xalign(GTK_LABEL(head), 0);
	gtk_style_context_add_class(gtk_widget_get_style_context(head), "dim-label");
	gtk_box_pack_start(GTK_BOX(col), head, FALSE, FALSE, 0);
	GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(scroll), 150);
	gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroll), TRUE);
	gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scroll), 320);
	ws_list = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
	gtk_container_add(GTK_CONTAINER(scroll), ws_list);
	gtk_box_pack_start(GTK_BOX(col), scroll, TRUE, TRUE, 0);

	GtkWidget *buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	GtkWidget *other = gtk_button_new_with_label(_("Join Other Network…")), *adv = gtk_button_new_with_label(_("Advanced…")),
		  *done = gtk_button_new_with_label(_("Done"));
	gtk_style_context_add_class(gtk_widget_get_style_context(done), "suggested-action");
	g_signal_connect(other, "clicked", G_CALLBACK(on_ws_other), NULL);
	g_signal_connect(adv, "clicked", G_CALLBACK(on_ws_advanced), NULL);
	g_signal_connect(done, "clicked", G_CALLBACK(on_ws_cancel_window), NULL);
	gtk_box_pack_start(GTK_BOX(buttons), other, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(buttons), adv, FALSE, FALSE, 0);
	gtk_box_pack_end(GTK_BOX(buttons), done, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(col), buttons, FALSE, FALSE, 0);
	ws_fill();
	gtk_widget_show_all(ws_win);
	gtk_window_present(GTK_WINDOW(ws_win));
}

static gboolean draw_net_strength(GtkWidget *w, cairo_t *cr, gpointer strength);

/* The Wi-Fi menu: "Get Wi-Fi Firmware" while the AirPort has none, then the
 * networks in reach, strongest first. */
static void on_wifi_menu(GtkWidget *menu, gpointer u)
{
	(void)u;
	GList *kids = gtk_container_get_children(GTK_CONTAINER(menu));
	for (GList *k = kids; k; k = k->next)
		gtk_widget_destroy(k->data);
	g_list_free(kids);
	int needed = 1;
	char *check[] = {"g4-wifi-firmware", "--check", NULL};
	if (g_spawn_sync(NULL, check, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL,
			 NULL, NULL, NULL, NULL, &needed, NULL) && g_spawn_check_wait_status(needed, NULL)) {
		gboolean carried = g_file_test(DATA "/wifi-firmware/b43", G_FILE_TEST_IS_DIR);
		menu_add(menu, carried ? _("Turn On Wi-Fi…") : _("Get Wi-Fi Firmware…"), G_CALLBACK(on_run),
			 "g4-terminal --title='Wi-Fi' --hold -x g4-wifi-firmware");
		menu_line(menu);
	}
	g_autofree char *station = NULL;
	g_autoptr(GPtrArray) nets = wifi_networks(&station);
	if (station) {
		/* A fresh look around, for the next time the menu opens. */
		g_dbus_connection_call(iwd_connection(), IWD, station, "net.connman.iwd.Station", "Scan", NULL, NULL,
				       G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL, NULL);
		GtkWidget *head = menu_add(menu, nets->len ? _("Wi-Fi Networks") : _("Looking for networks…"), NULL, NULL);
		gtk_widget_set_sensitive(head, FALSE);
		for (guint i = 0; i < nets->len && i < 14; i++) {
			Net *n = nets->pdata[i];
			g_autofree char *esc = g_markup_escape_text(n->name, -1);
			g_autofree char *open = g_strdup_printf(" <span alpha='55%%'>%s</span>", C_("network", "(open)"));
			g_autofree char *markup = g_strconcat(esc, !strcmp(n->type, "open") ? open : "", NULL);
			/* As in the other menus: the tick before the names, and at the right how strong each is, as the menu
			 * bar draws it (WIFI_STRENGTH). */
			GtkWidget *item = gtk_check_menu_item_new(), *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 24), *l = gtk_label_new(NULL),
				  *fan = gtk_drawing_area_new();
			gtk_label_set_markup(GTK_LABEL(l), markup);
			gtk_label_set_xalign(GTK_LABEL(l), 0);
			gtk_label_set_ellipsize(GTK_LABEL(l), PANGO_ELLIPSIZE_END);
			gtk_label_set_max_width_chars(GTK_LABEL(l), 40);
			gtk_widget_set_size_request(fan, 16, 12);
			g_signal_connect(fan, "draw", G_CALLBACK(draw_net_strength), GINT_TO_POINTER(WIFI_STRENGTH(n->signal)));
			gtk_box_pack_start(GTK_BOX(row), l, TRUE, TRUE, 0);
			gtk_box_pack_end(GTK_BOX(row), fan, FALSE, FALSE, 0);
			gtk_container_add(GTK_CONTAINER(item), row);
			gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(item), n->connected);        /* (before it does anything) */
			if (!n->connected)
				g_signal_connect(item, "activate", G_CALLBACK(on_join), NULL);
			gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
			g_object_set_data_full(G_OBJECT(item), "path", g_strdup(n->path), g_free);
			g_object_set_data_full(G_OBJECT(item), "name", g_strdup(n->name), g_free);
		}
		menu_line(menu);
	}
	menu_add(menu, _("Wi-Fi Settings…"), G_CALLBACK(on_wifi_settings), NULL);
	gtk_widget_show_all(menu);
}

static void on_shadows(GtkMenuItem *m, gpointer want)
{
	(void)m;
	g_autofree char *off = settings_file("no-shadows");
	if (GPOINTER_TO_INT(want)) {
		g_unlink(off);
		run("pgrep -x picom >/dev/null || exec picom --config " DATA "/shell/picom.conf");
	} else {
		g_file_set_contents(off, "", 0, NULL);
		run("pkill -x picom");
	}
}

/* A newer release, found by g4-update --check: its version, or NULL. An update of this release has the same version and
 * a number, in update_number; a year's release has none (0). */
static char *update_ready;
static int update_number;
#ifndef REVISION_FILE
#define REVISION_FILE "/etc/g4linux/revision"   /* the number of the update that's installed, as g4-update writes it */
#endif

/* What g4-update --check said: "G4 Linux 27 update 12 is available: updated packages.", "G4 Linux 28 is available. (...)",
 * or NULL when there's nothing newer. */
static void update_said(const char *out)
{
	g_clear_pointer(&update_ready, g_free);
	update_number = 0;
	if (!out || !g_str_has_prefix(out, "G4 Linux "))
		return;
	g_auto(GStrv) w = g_strsplit(out, " ", 6);
	guint n = g_strv_length(w);
	if (n >= 3)
		update_ready = g_strdup(w[2]);
	if (n >= 5 && !strcmp(w[3], "update"))
		update_number = MAX(0, atoi(w[4]));
}

/* How many updates this Mac hasn't got yet, for the menu. The installed one's number is read each time, so the count is
 * gone as soon as Software Update is through. All of them come in one go: the newest holds those before it. */
static int updates_waiting(void)
{
	if (!update_ready)
		return 0;
	if (!update_number)
		return 1;
	g_autofree char *have = NULL;
	return MAX(0, update_number - (g_file_get_contents(REVISION_FILE, &have, NULL, NULL) ? atoi(have) : 0));
}
static void on_update_checked(GObject *src, GAsyncResult *res, gpointer u)
{
	(void)u;
	g_autofree char *out = NULL;
	GSubprocess *p = G_SUBPROCESS(src);
	if (!g_subprocess_communicate_utf8_finish(p, res, &out, NULL, NULL))
		return;
	update_said(g_subprocess_get_if_exited(p) && g_subprocess_get_exit_status(p) == 0 ? out : NULL);
}
static gboolean check_updates(gpointer u);
static gboolean check_updates_once(gpointer u)
{
	check_updates(u);
	return FALSE;
}
static gboolean check_updates(gpointer u)
{
	(void)u;
	GSubprocess *p = g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE, NULL,
					  "g4-update", "--check", NULL);
	if (p) {
		g_subprocess_communicate_utf8_async(p, NULL, NULL, on_update_checked, NULL);
		g_object_unref(p);
	}
	return TRUE;
}

/* ---- Software Update: a window ---- */

/* What the window is showing. */
enum { UPD_CHECKING, UPD_CURRENT, UPD_AVAILABLE, UPD_UPDATING, UPD_DONE, UPD_FAILED };
static struct {
	GtkWidget *win, *title, *detail, *notes, *bar, *button;
	int state;
	guint pulse;
	gboolean restart;
	gboolean running;        /* g4-update is running, its output coming through a pipe */
	char *last;              /* the update's last line, for when it fails */
	char *ready;             /* a year's release downloaded, to install at a restart: its name */
} upd;
/* A reload (on_reload) asked for while an update runs: done once it has ended. */
static gboolean reload_pending;
static gboolean reload_idle(gpointer u);
static void reload_after(GtkWidget *w, gpointer u) { (void)w; g_idle_add(reload_idle, u); }

static void upd_show(int state, const char *title, const char *detail, const char *button)
{
	upd.state = state;
	gtk_label_set_text(GTK_LABEL(upd.title), title);
	gtk_label_set_text(GTK_LABEL(upd.detail), detail ? detail : "");
	gtk_widget_set_visible(upd.button, button != NULL);
	if (button)
		gtk_button_set_label(GTK_BUTTON(upd.button), button);
	gboolean busy = state == UPD_CHECKING || state == UPD_UPDATING;
	gtk_widget_set_visible(upd.bar, busy);
	if (!busy && upd.pulse) {
		g_source_remove(upd.pulse);
		upd.pulse = 0;
	}
}

static gboolean upd_pulse(gpointer u)
{
	(void)u;
	gtk_progress_bar_pulse(GTK_PROGRESS_BAR(upd.bar));
	return TRUE;
}

static void upd_busy(void)
{
	if (!upd.pulse)
		upd.pulse = g_timeout_add(120, upd_pulse, NULL);
}

static void upd_check(void);

/* g4-update --check: exit 0 and "G4 Linux X is available. (This is Y.)" then
 * the release's notes; 1 when up to date; 2 when offline; 3 when unsigned. */
static void upd_checked(GObject *src, GAsyncResult *res, gpointer u)
{
	(void)u;
	GSubprocess *p = G_SUBPROCESS(src);
	g_autofree char *out = NULL, *err = NULL;
	g_subprocess_communicate_utf8_finish(p, res, &out, &err, NULL);
	if (!upd.win)
		return;
	int code = g_subprocess_get_if_exited(p) ? g_subprocess_get_exit_status(p) : 2;
	g_autofree char *first = NULL;
	const char *rest = "";
	if (out) {
		char *nl = strchr(out, '\n');
		first = nl ? g_strndup(out, nl - out) : g_strdup(out);
		rest = nl ? nl + 1 : "";
	}
	g_strstrip(first ? first : (first = g_strdup("")));
	if (code == 0 && strstr(first, " is ready to install")) {
		/* A year's release, downloaded and checked: it installs at a restart. */
		gtk_widget_hide(upd.notes);
		upd.restart = TRUE;
		g_autofree char *what = g_strndup(first, strstr(first, " is ready to install") - first);
		g_autofree char *title = g_strdup_printf(_("%s is ready to install"), what);
		upd_show(UPD_DONE, title, _("Restart to install it: your Mac restarts twice on the way. Your files stay as they are."),
			 _("Restart…"));
	} else if (code == 0) {
		update_said(first);
		g_autofree char *title = g_strdup_printf(_("G4 Linux %s is available"), update_ready ? update_ready : "");
		g_autofree char *notes = g_strstrip(g_strdup(rest));
		gtk_label_set_text(GTK_LABEL(upd.notes), notes);
		gtk_widget_set_visible(upd.notes, *notes != 0);
		upd_show(UPD_AVAILABLE, title, _("It downloads only what has changed. Your files and settings stay as they are."), _("Update Now"));
	} else if (code == 1) {
		update_said(NULL);
		g_autofree char *os = os_version();
		g_autofree char *detail = g_strdup_printf(_("%s is the newest release."), os);
		gtk_widget_hide(upd.notes);
		upd_show(UPD_CURRENT, _("G4 Linux is up to date"), detail, _("Done"));
	} else if (code == 3) {
		gtk_widget_hide(upd.notes);
		upd_show(UPD_FAILED, _("The newest release isn't signed by G4 Linux"),
			 _("Software Update only installs releases signed with G4 Linux's key, so it left this one alone."), _("Check Again"));
	} else {
		gtk_widget_hide(upd.notes);
		upd_show(UPD_FAILED, _("Software Update couldn't reach G4 Linux's releases"),
			 _("Connect to the internet (Wi-Fi, Ethernet, or a phone's USB tethering), then check again."), _("Check Again"));
	}
}

static void upd_check(void)
{
	gtk_widget_hide(upd.notes);
	upd_show(UPD_CHECKING, _("Checking for updates…"), NULL, NULL);
	upd_busy();
	GSubprocess *p = g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE, NULL,
					  "g4-update", "--check", NULL);
	if (!p) {
		upd_show(UPD_FAILED, _("Software Update is missing"), _("g4-update was not found."), NULL);
		return;
	}
	g_subprocess_communicate_utf8_async(p, NULL, NULL, upd_checked, NULL);
	g_object_unref(p);
}

/* The update's output, a line at a time: emerge counts its packages. */
static void upd_line(GObject *src, GAsyncResult *res, gpointer u)
{
	(void)u;
	GDataInputStream *in = G_DATA_INPUT_STREAM(src);
	g_autofree char *line = g_data_input_stream_read_line_finish_utf8(in, res, NULL, NULL);
	if (!line) {
		g_object_unref(in);
		return;
	}
	if (upd.win) {
		const char *p = strstr(line, ">>> Installing (");
		int a, b;
		if (p && sscanf(p, ">>> Installing (%d of %d)", &a, &b) == 2 && b > 0) {
			if (upd.pulse) {
				g_source_remove(upd.pulse);
				upd.pulse = 0;
			}
			gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(upd.bar), (double)a / b);
			const char *name = strchr(p, ')');
			g_autofree char *pkg = name ? g_strdup(name + 2) : g_strdup("");
			char *colons = strstr(pkg, "::");
			if (colons)
				*colons = 0;
			g_autofree char *detail = g_strdup_printf(_("Installing %d of %d: %s"), a, b, pkg);
			gtk_label_set_text(GTK_LABEL(upd.detail), detail);
		} else if (g_str_has_prefix(line, "Fetching") || g_str_has_prefix(line, "Updating") || g_str_has_prefix(line, "G4 Linux is now")) {
			gtk_label_set_text(GTK_LABEL(upd.detail), line);
		}
		if (strstr(line, "A new kernel"))
			upd.restart = TRUE;
		if (g_str_has_prefix(line, "Restart to finish: ")) {
			g_free(upd.ready);
			upd.ready = g_strdup(line + strlen("Restart to finish: "));
		} else if (g_str_has_prefix(line, "Downloading") || g_str_has_prefix(line, "Checking")) {
			gtk_label_set_text(GTK_LABEL(upd.detail), line);
		}
		if (*g_strstrip(line)) {
			g_free(upd.last);
			upd.last = g_strdup(line);
		}
	}
	g_data_input_stream_read_line_async(in, G_PRIORITY_DEFAULT, NULL, upd_line, NULL);
}

static void upd_in_terminal(void)
{
	run("g4-terminal --title='Software Update' --geometry=90x26 --hold -x sudo g4-update");
}

static void upd_done(GObject *src, GAsyncResult *res, gpointer u)
{
	(void)u;
	GSubprocess *p = G_SUBPROCESS(src);
	g_subprocess_wait_finish(p, res, NULL);
	int code = g_subprocess_get_if_exited(p) ? g_subprocess_get_exit_status(p) : 1;
	upd.running = FALSE;
	if (reload_pending) {
		/* After the window, so its news is read first (or now, if it was closed). */
		if (upd.win)
			g_signal_connect(upd.win, "destroy", G_CALLBACK(reload_after), NULL);
		else
			g_idle_add(reload_idle, NULL);
	}
	if (!upd.win)
		return;
	if (code == 0 && upd.ready) {
		g_autofree char *title = g_strdup_printf(_("%s is ready to install"), upd.ready);
		upd.restart = TRUE;
		upd_show(UPD_DONE, title, _("Restart to install it: your Mac restarts twice on the way. Your files stay as they are."),
			 _("Restart…"));
	} else if (code == 0) {
		g_clear_pointer(&update_ready, g_free);
		g_autofree char *os = os_version();
		g_autofree char *detail = g_strdup_printf(upd.restart ? _("This Mac now has %s. Restart to start its new kernel.")
								      : _("This Mac now has %s."), os);
		upd_show(UPD_DONE, _("G4 Linux is up to date"), detail, upd.restart ? _("Restart…") : _("Done"));
	} else if (code == 126) {      /* the password was not given */
		upd_show(UPD_AVAILABLE, _("The update needs an administrator's password"),
			 _("Software Update asks for it before it changes the system."), _("Update Now"));
	} else if (code == 127) {      /* no password dialog: do it in a terminal */
		upd_show(UPD_AVAILABLE, _("Software Update opened in a Terminal window"), NULL, _("Update Now"));
		upd_in_terminal();
	} else {
		upd_show(UPD_FAILED, _("The update didn't finish"), upd.last ? upd.last : NULL, _("Try Again"));
	}
}

static void upd_start(void)
{
	upd.restart = FALSE;
	g_clear_pointer(&upd.last, g_free);
	g_clear_pointer(&upd.ready, g_free);
	g_autofree char *title = g_strdup_printf(_("Updating to G4 Linux %s…"), update_ready ? update_ready : "");
	upd_show(UPD_UPDATING, title, _("Asking for an administrator's password…"), NULL);
	upd_busy();
	g_autoptr(GError) err = NULL;
	GSubprocess *p = g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_MERGE, &err,
					  "pkexec", "/usr/bin/g4-update", "--yes", NULL);
	if (!p) {
		upd_show(UPD_AVAILABLE, _("Software Update opened in a Terminal window"), NULL, _("Update Now"));
		upd_in_terminal();
		return;
	}
	upd.running = TRUE;
	GDataInputStream *in = g_data_input_stream_new(g_subprocess_get_stdout_pipe(p));
	g_data_input_stream_read_line_async(in, G_PRIORITY_DEFAULT, NULL, upd_line, NULL);
	g_subprocess_wait_async(p, NULL, upd_done, NULL);
	g_object_unref(p);
}

static void on_upd_button(GtkButton *b, gpointer u)
{
	(void)b; (void)u;
	switch (upd.state) {
	case UPD_AVAILABLE: upd_start(); break;
	case UPD_FAILED: upd_check(); break;
	case UPD_DONE:
		if (upd.restart) {
			on_restart(NULL, NULL);
			break;
		}
		/* fall through */
	default: gtk_widget_destroy(upd.win);
	}
}

static gboolean on_upd_close(GtkWidget *w, GdkEvent *e, gpointer u)
{
	(void)w; (void)e; (void)u;
	return upd.state == UPD_UPDATING;    /* never close it mid-update */
}

static void software_update(GtkMenuItem *m, gpointer u)
{
	(void)m; (void)u;
	if (upd.win) {
		gtk_window_present(GTK_WINDOW(upd.win));
		return;
	}
	upd.win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	gtk_window_set_title(GTK_WINDOW(upd.win), _("Software Update"));
	gtk_window_set_resizable(GTK_WINDOW(upd.win), FALSE);
	gtk_window_set_skip_taskbar_hint(GTK_WINDOW(upd.win), TRUE);
	gtk_window_set_position(GTK_WINDOW(upd.win), GTK_WIN_POS_CENTER);
	gtk_window_set_default_size(GTK_WINDOW(upd.win), 460, -1);
	gtk_style_context_add_class(gtk_widget_get_style_context(upd.win), "g4-about");
	g_signal_connect(upd.win, "destroy", G_CALLBACK(gtk_widget_destroyed), &upd.win);
	g_signal_connect(upd.win, "delete-event", G_CALLBACK(on_upd_close), NULL);

	GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16), *col = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
	gtk_container_set_border_width(GTK_CONTAINER(row), 20);
	gtk_container_add(GTK_CONTAINER(upd.win), row);
	cairo_surface_t *pic = icon_named("update");
	cairo_surface_t *large = pic ? icon_image(pic, ICON_SRC) : NULL;
	GtkWidget *img = large ? gtk_image_new_from_surface(large) : gtk_image_new();
	if (pic) {
		cairo_surface_destroy(pic);
		cairo_surface_destroy(large);
	}
	gtk_widget_set_valign(img, GTK_ALIGN_START);
	gtk_box_pack_start(GTK_BOX(row), img, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(row), col, TRUE, TRUE, 0);

	upd.title = gtk_label_new(NULL);
	upd.detail = gtk_label_new(NULL);
	upd.notes = gtk_label_new(NULL);
	GtkWidget *labels[] = {upd.title, upd.detail, upd.notes};
	for (int i = 0; i < 3; i++) {
		gtk_label_set_xalign(GTK_LABEL(labels[i]), 0);
		gtk_label_set_line_wrap(GTK_LABEL(labels[i]), TRUE);
		gtk_label_set_max_width_chars(GTK_LABEL(labels[i]), 48);
		gtk_box_pack_start(GTK_BOX(col), labels[i], FALSE, FALSE, 0);
	}
	gtk_style_context_add_class(gtk_widget_get_style_context(upd.title), "g4-update-title");
	gtk_style_context_add_class(gtk_widget_get_style_context(upd.detail), "g4-key");
	upd.bar = gtk_progress_bar_new();
	gtk_widget_set_margin_top(upd.bar, 6);
	gtk_box_pack_start(GTK_BOX(col), upd.bar, FALSE, FALSE, 0);
	upd.button = gtk_button_new_with_label(_("Update Now"));
	gtk_widget_set_halign(upd.button, GTK_ALIGN_END);
	gtk_widget_set_margin_top(upd.button, 10);
	g_signal_connect(upd.button, "clicked", G_CALLBACK(on_upd_button), NULL);
	gtk_box_pack_start(GTK_BOX(col), upd.button, FALSE, FALSE, 0);
	gtk_widget_show_all(upd.win);
	upd_check();
}

/* ---- Desktop effects (g4-compositor) and the Dock's size ---- */

/* ~/.config/g4linux/effects: key=1 or key=0 lines, read by g4-compositor (SIGUSR1). */
static int effect_on(const char *key, int fallback)
{
	g_autofree char *f = settings_file("effects"), *text = NULL;
	if (!g_file_get_contents(f, &text, NULL, NULL))
		return fallback;
	g_autofree char *want = g_strconcat(key, "=", NULL);
	for (char *l = text; l && *l;) {
		if (g_str_has_prefix(l, want))
			return atoi(l + strlen(want));
		l = strchr(l, '\n');
		if (l) l++;
	}
	return fallback;
}

static void set_effect(const char *key, int on)
{
	static const char *keys[] = {"shadows", "fade", "genie", "cube", "wobbly"};
	static const int dflt[] = {1, 1, 1, 1, 0};
	GString *out = g_string_new("");
	for (guint i = 0; i < G_N_ELEMENTS(keys); i++)
		g_string_append_printf(out, "%s=%d\n", keys[i], !strcmp(keys[i], key) ? on : effect_on(keys[i], dflt[i]));
	if (effect_on("scale", 0))      /* (System Settings: minimised windows shrink, instead of the Genie) */
		g_string_append(out, "scale=1\n");
	g_autofree char *f = settings_file("effects"), *dir = g_path_get_dirname(f);
	g_mkdir_with_parents(dir, 0755);
	g_file_set_contents(f, out->str, -1, NULL);
	g_string_free(out, TRUE);
	run("pkill -USR1 -x g4-compositor");
}

static void on_effect(GtkCheckMenuItem *m, gpointer key)
{
	set_effect(key, gtk_check_menu_item_get_active(m));
}

/* Smooth effects: the compositor, on now and at each login, or off. */
static void on_effects(GtkCheckMenuItem *m, gpointer u)
{
	(void)u;
	/* Kept both ways: no-effects when turned off; effects-on when turned on, which is
	 * what starts it at login on a chip G4 Linux hasn't proven it on (g4-session). */
	g_autofree char *off = settings_file("no-effects"), *on = settings_file("effects-on");
	g_autofree char *dir = g_path_get_dirname(off);
	g_mkdir_with_parents(dir, 0755);
	if (gtk_check_menu_item_get_active(m)) {
		g_unlink(off);
		g_file_set_contents(on, "", 0, NULL);
		/* (--try: asked for by hand, so tried even if it stopped the screen before.) */
		run("pgrep -x g4-compositor >/dev/null || exec g4-compositor --try");
	} else {
		g_unlink(on);
		g_file_set_contents(off, "", 0, NULL);
		run("pkill -x g4-compositor");
	}
}

static GtkWidget *menu_check(GtkWidget *menu, const char *label, gboolean on, GCallback cb, gpointer data)
{
	GtkWidget *m = gtk_check_menu_item_new_with_label(label);
	gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(m), on);
	g_signal_connect(m, "toggled", cb, data);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), m);
	gtk_widget_show(m);
	return m;
}

static void place_icons(void);

/* The Dock's size and magnification, kept in ~/.config/g4linux/dock-size. */
static void load_dock_style(void)
{
	g_autoptr(GKeyFile) k = g_key_file_new();
	g_autofree char *f = settings_file("dock-style");
	if (g_key_file_load_from_file(k, f, G_KEY_FILE_NONE, NULL)) {
		g_autofree char *style = g_key_file_get_string(k, "Dock", "Style", NULL);
		if (style) dock_classic = g_strcmp0(style, "classic") == 0;
		/* (Modern's own default is lighter: frosted, as today's.) */
		dock_shade = dock_classic ? 80 : 20;
		GError *e = NULL;
		int shade = g_key_file_get_integer(k, "Dock", "Shade", &e);
		if (!e) dock_shade = CLAMP(shade, 0, 100);
		dock_shade_chosen = !e;
		g_clear_error(&e);
	}
}

static void load_dock_place(void);
static void load_dock_size(void)
{
	load_dock_style();
	load_dock_place();
	g_autoptr(GKeyFile) k = g_key_file_new();
	g_autofree char *f = settings_file("dock-size");
	if (!g_key_file_load_from_file(k, f, G_KEY_FILE_NONE, NULL))
		return;
	int size = g_key_file_get_integer(k, "Dock", "Size", NULL), mag = g_key_file_get_integer(k, "Dock", "Magnify", NULL);
	if (size >= 28 && size <= 96) icon_px = icon_want = size;
	mag_px = mag > icon_want ? MIN(mag, ICON_SRC) : 0;
}

/* The edge it's at, and whether it hides (System Settings > Desktop & Dock: Position on screen, Hide the Dock automatically). A file of its own: the size's is
 * written anew each time. */
static void load_dock_place(void)
{
	g_autoptr(GKeyFile) k = g_key_file_new();
	g_autofree char *f = settings_file("dock-place");
	g_key_file_load_from_file(k, f, G_KEY_FILE_NONE, NULL);
	g_autofree char *side = g_key_file_get_string(k, "Dock", "Side", NULL);
	dock_side = !g_strcmp0(side, "left") ? SIDE_LEFT : !g_strcmp0(side, "right") ? SIDE_RIGHT : SIDE_BOTTOM;
	g_autofree char *hide = g_key_file_get_string(k, "Dock", "Hide", NULL);
	dock_may_hide = !g_strcmp0(hide, "yes");
}

/* It hides, if it's to and its edge is the end of the screen: where another display goes on beyond it the pointer
 * can't be held at the edge, so the Dock stays. TRUE if that's something else than before. */
static gboolean dock_hides_here(void)
{
	gboolean hid = dock_hides, more = FALSE;
	int n = 0, x = MX, y = MY, w = 1, h = 1;                /* (a row or a column just beyond it) */
	if (dock_side == SIDE_BOTTOM) { y += SH; w = SW; }
	else { x += dock_side == SIDE_LEFT ? -1 : SW; h = SH; }
	gdk_x11_display_error_trap_push(gdk_display_get_default());
	XRRMonitorInfo *m = dock_may_hide ? XRRGetMonitors(dpy, root, True, &n) : NULL;
	gdk_x11_display_error_trap_pop_ignored(gdk_display_get_default());
	for (int i = 0; m && i < n; i++)
		more |= m[i].x < x + w && x < m[i].x + m[i].width && m[i].y < y + h && y < m[i].y + m[i].height;
	if (m)
		XRRFreeMonitors(m);
	dock_hides = dock_may_hide && !more;
	return dock_hides != hid;
}

static void save_dock_size(void)
{
	g_autoptr(GKeyFile) k = g_key_file_new();
	g_key_file_set_integer(k, "Dock", "Size", icon_want);
	g_key_file_set_integer(k, "Dock", "Magnify", mag_px);
	g_autofree char *f = settings_file("dock-size"), *dir = g_path_get_dirname(f);
	g_mkdir_with_parents(dir, 0755);
	g_key_file_save_to_file(k, f, NULL);
}

static GtkWidget *dock_prefs, *mag_check, *mag_scale;
static int mag_wanted = 128;

static void dock_resized(void)
{
	if (mag_px && mag_px <= icon_want) mag_px = MIN(icon_want + 16, ICON_SRC);
	layout_dock();
	dock_reserve();
	place_icons();
	save_dock_size();
}
static void on_dock_size(GtkRange *r, gpointer u) { (void)u; icon_want = (int)gtk_range_get_value(r); dock_resized(); }
static void on_dock_mag(GtkWidget *w, gpointer u)
{
	(void)w; (void)u;
	gboolean on = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(mag_check));
	mag_wanted = (int)gtk_range_get_value(GTK_RANGE(mag_scale));
	gtk_widget_set_sensitive(mag_scale, on);
	mag_px = on ? MAX(mag_wanted, icon_want + 8) : 0;
	dock_resized();
}

static GtkWidget *scale_row(GtkWidget *grid, int row, const char *label, const char *lo, const char *hi, int min, int max, int value)
{
	GtkWidget *l = gtk_label_new(label);
	gtk_widget_set_halign(l, GTK_ALIGN_END);
	GtkWidget *sc = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, min, max, 1);
	gtk_scale_set_draw_value(GTK_SCALE(sc), FALSE);
	gtk_range_set_value(GTK_RANGE(sc), value);
	gtk_widget_set_size_request(sc, 260, -1);
	GtkWidget *a = gtk_label_new(lo), *b = gtk_label_new(hi);
	gtk_style_context_add_class(gtk_widget_get_style_context(a), "dim-label");
	gtk_style_context_add_class(gtk_widget_get_style_context(b), "dim-label");
	gtk_grid_attach(GTK_GRID(grid), l, 0, row, 1, 1);
	gtk_grid_attach(GTK_GRID(grid), sc, 1, row, 2, 1);
	gtk_widget_set_halign(a, GTK_ALIGN_START);
	gtk_widget_set_halign(b, GTK_ALIGN_END);
	gtk_grid_attach(GTK_GRID(grid), a, 1, row + 1, 1, 1);
	gtk_grid_attach(GTK_GRID(grid), b, 2, row + 1, 1, 1);
	return sc;
}

static void on_dock_prefs(GtkMenuItem *m, gpointer u)
{
	(void)m; (void)u;
	if (dock_prefs) {
		gtk_window_present(GTK_WINDOW(dock_prefs));
		return;
	}
	dock_prefs = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	gtk_window_set_title(GTK_WINDOW(dock_prefs), _("Dock"));
	gtk_window_set_resizable(GTK_WINDOW(dock_prefs), FALSE);
	gtk_window_set_position(GTK_WINDOW(dock_prefs), GTK_WIN_POS_CENTER);
	g_signal_connect(dock_prefs, "destroy", G_CALLBACK(gtk_widget_destroyed), &dock_prefs);
	GtkWidget *grid = gtk_grid_new();
	gtk_grid_set_row_spacing(GTK_GRID(grid), 4);
	gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
	g_object_set(grid, "margin", 20, NULL);
	GtkWidget *size = scale_row(grid, 0, _("Size:"), _("Small"), _("Large"), 28, 96, icon_want);
	g_signal_connect(size, "value-changed", G_CALLBACK(on_dock_size), NULL);
	mag_check = gtk_check_button_new_with_label(_("Magnification:"));
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(mag_check), mag_px > 0);
	if (mag_px) mag_wanted = mag_px;
	mag_scale = scale_row(grid, 2, "", _("Min"), _("Ludicrous"), 40, ICON_SRC, mag_wanted);
	GtkWidget *empty = gtk_grid_get_child_at(GTK_GRID(grid), 0, 2);
	gtk_container_remove(GTK_CONTAINER(grid), empty);
	gtk_grid_attach(GTK_GRID(grid), mag_check, 0, 2, 1, 1);
	gtk_widget_set_sensitive(mag_scale, mag_px > 0);
	g_signal_connect(mag_check, "toggled", G_CALLBACK(on_dock_mag), NULL);
	g_signal_connect(mag_scale, "value-changed", G_CALLBACK(on_dock_mag), NULL);
	gtk_container_add(GTK_CONTAINER(dock_prefs), grid);
	gtk_widget_show_all(dock_prefs);
}

/* The Dock's own menu (a right click between its icons): the desktop's effects one by
 * one, and Dock Preferences. (They aren't in the G4 menu; System Settings has them
 * too.) */
static void menu_at_pointer_over_dock(GtkMenu *menu, gint *x, gint *y, gboolean *push, gpointer middle)
{
	menu_by_dock(menu, GPOINTER_TO_INT(middle), 6, x, y);
	*push = FALSE;
}
static void dock_menu(GdkEventButton *e)
{
	GtkWidget *menu = gtk_menu_new();
	g_autofree char *compositor = g_find_program_in_path("g4-compositor");
	if (compositor) {
		gboolean running = gdk_screen_is_composited(gdk_screen_get_default());
		menu_check(menu, _("Smooth Effects"), running, G_CALLBACK(on_effects), NULL);
		GtkWidget *e5[5];
		e5[0] = menu_check(menu, _("Window Shadows"), effect_on("shadows", 1), G_CALLBACK(on_effect), "shadows");
		e5[1] = menu_check(menu, _("Fade Windows In and Out"), effect_on("fade", 1), G_CALLBACK(on_effect), "fade");
		e5[2] = menu_check(menu, _("Shrink Windows into the Dock"), effect_on("genie", 1), G_CALLBACK(on_effect), "genie");
		e5[3] = menu_check(menu, _("Cube Between Workspaces"), effect_on("cube", 1), G_CALLBACK(on_effect), "cube");
		e5[4] = menu_check(menu, _("Wobbly Windows"), effect_on("wobbly", 0), G_CALLBACK(on_effect), "wobbly");
		for (int i = 0; i < 5; i++)
			gtk_widget_set_sensitive(e5[i], running);
		menu_line(menu);
	} else {
		g_autofree char *picom = g_find_program_in_path("picom");
		if (picom) {
			gboolean on = gdk_screen_is_composited(gdk_screen_get_default());
			menu_add(menu, on ? _("Turn Window Shadows Off") : _("Turn Window Shadows On"), G_CALLBACK(on_shadows), GINT_TO_POINTER(!on));
			menu_line(menu);
		}
	}
	menu_add(menu, _("Dock Preferences…"), G_CALLBACK(on_dock_prefs), NULL);
	style_menu(menu);
	int middle = dock_side == SIDE_BOTTOM ? (int)e->x_root - MX : (int)e->y_root - MY;
	G_GNUC_BEGIN_IGNORE_DEPRECATIONS
	gtk_menu_popup(GTK_MENU(menu), NULL, NULL, menu_at_pointer_over_dock, GINT_TO_POINTER(middle), e->button, e->time);
	G_GNUC_END_IGNORE_DEPRECATIONS
}

/* ---- The live disc: trying G4 Linux, and installing it ---- */

static Item *item_named(const char *name);
static void click_item(Item *it);

/* The installer: the Dock's, which also brings its window forward if it is open. */
static void install_now(void)
{
	Item *it = item_named("Install G4 Linux");
	if (it)
		click_item(it);
	else
		run("g4-terminal --title='Install G4 Linux' --role=g4-install --geometry=96x30 -x sudo g4-install");
}
static void on_install(GtkMenuItem *m, gpointer u) { (void)m; (void)u; install_now(); }

static GtkWidget *live_win;
static void on_live_try(GtkButton *b, gpointer u) { (void)b; (void)u; gtk_widget_destroy(live_win); }
static void on_live_install(GtkButton *b, gpointer u)
{
	(void)b; (void)u;
	gtk_widget_destroy(live_win);
	install_now();
}

static void live_welcome(void)
{
	if (live_win) {
		gtk_window_present(GTK_WINDOW(live_win));
		return;
	}
	const char *kind = machine_kind();
	/* (Not a dialog: one of those stays in front of its program's windows, and Software Update opened behind it.) */
	live_win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	gtk_window_set_title(GTK_WINDOW(live_win), _("Welcome to G4 Linux"));
	gtk_window_set_skip_taskbar_hint(GTK_WINDOW(live_win), TRUE);
	gtk_window_set_resizable(GTK_WINDOW(live_win), FALSE);
	gtk_window_set_position(GTK_WINDOW(live_win), GTK_WIN_POS_CENTER);
	gtk_style_context_add_class(gtk_widget_get_style_context(live_win), "g4-about");
	g_signal_connect(live_win, "destroy", G_CALLBACK(gtk_widget_destroyed), &live_win);

	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	gtk_container_set_border_width(GTK_CONTAINER(box), 26);
	gtk_container_add(GTK_CONTAINER(live_win), box);
	gtk_box_pack_start(GTK_BOX(box), machine_picture(), FALSE, FALSE, 0);

	GtkWidget *title = gtk_label_new(NULL);
	gtk_label_set_markup(GTK_LABEL(title), _("<span size='21000' weight='600'>Welcome to G4 Linux</span>"));
	gtk_box_pack_start(GTK_BOX(box), title, FALSE, FALSE, 10);

	g_autofree char *says = g_strdup_printf(_("G4 Linux is running from the disc, so nothing on this %s has changed. "
						"Try it for as long as you like, and when you're ready, install it "
						"on the %s's own disk."), kind, kind);
	GtkWidget *body = gtk_label_new(says), *hint = gtk_label_new(_("The installer is also first in the Dock, and in the G4 menu."));
	GtkWidget *labels[] = {body, hint};
	for (int i = 0; i < 2; i++) {
		gtk_label_set_line_wrap(GTK_LABEL(labels[i]), TRUE);
		gtk_label_set_max_width_chars(GTK_LABEL(labels[i]), 46);
		gtk_label_set_justify(GTK_LABEL(labels[i]), GTK_JUSTIFY_CENTER);
		gtk_box_pack_start(GTK_BOX(box), labels[i], FALSE, FALSE, i ? 8 : 0);
	}
	gtk_style_context_add_class(gtk_widget_get_style_context(hint), "g4-key");

	GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
	gtk_widget_set_halign(row, GTK_ALIGN_CENTER);
	gtk_widget_set_margin_top(row, 16);
	GtkWidget *try = gtk_button_new_with_label(_("Try G4 Linux")), *install = gtk_button_new_with_label(_("Install G4 Linux…"));
	gtk_style_context_add_class(gtk_widget_get_style_context(install), "suggested-action");
	g_signal_connect(try, "clicked", G_CALLBACK(on_live_try), NULL);
	g_signal_connect(install, "clicked", G_CALLBACK(on_live_install), NULL);
	gtk_box_pack_start(GTK_BOX(row), try, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(row), install, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
	gtk_widget_set_can_default(install, TRUE);
	gtk_window_set_default(GTK_WINDOW(live_win), install);
	gtk_widget_show_all(live_win);
	gtk_widget_grab_focus(install);
	gtk_window_present(GTK_WINDOW(live_win));
}

/* Recent Items: the documents opened lately (GTK's own list, recently-used.xbel, which
 * the programs keep), the newest first, and Clear Menu. */
static void on_recent(GtkMenuItem *m, gpointer u)
{
	(void)u;
	const char *uri = g_object_get_data(G_OBJECT(m), "uri");
	if (uri && !g_app_info_launch_default_for_uri(uri, NULL, NULL)) {
		g_autofree char *q = g_shell_quote(uri);
		g_autofree char *cmd = g_strdup_printf("exec g4-files %s", q);
		run(cmd);
	}
}
static void on_recent_clear(GtkMenuItem *m, gpointer u)
{
	(void)m; (void)u;
	gtk_recent_manager_purge_items(gtk_recent_manager_get_default(), NULL);
}
static gint recent_newest(gconstpointer a, gconstpointer b)
{
	time_t x = gtk_recent_info_get_modified((GtkRecentInfo *)a), y = gtk_recent_info_get_modified((GtkRecentInfo *)b);
	return x < y ? 1 : x > y ? -1 : 0;
}
static GtkWidget *recent_menu(void)
{
	GtkWidget *menu = gtk_menu_new();
	GList *all = g_list_sort(gtk_recent_manager_get_items(gtk_recent_manager_get_default()), recent_newest);
	gtk_widget_set_sensitive(menu_add(menu, _("Documents"), NULL, NULL), FALSE);
	int n = 0;
	for (GList *l = all; l && n < 10; l = l->next) {
		GtkRecentInfo *r = l->data;
		if (!gtk_recent_info_exists(r))
			continue;
		GtkWidget *m = menu_add(menu, gtk_recent_info_get_display_name(r), G_CALLBACK(on_recent), NULL);
		g_object_set_data_full(G_OBJECT(m), "uri", g_strdup(gtk_recent_info_get_uri(r)), g_free);
		n++;
	}
	g_list_free_full(all, (GDestroyNotify)gtk_recent_info_unref);
	if (!n)
		gtk_widget_set_sensitive(menu_add(menu, _("None"), NULL, NULL), FALSE);
	menu_line(menu);
	gtk_widget_set_sensitive(menu_add(menu, _("Clear Menu"), G_CALLBACK(on_recent_clear), NULL), n > 0);
	style_menu(menu);
	return menu;
}

/* Force Quit…: g4-wm's own sheet (as Option-Command-Escape opens it), asked for with a
 * message on the root window. */
static void on_force_quit(GtkMenuItem *m, gpointer u)
{
	(void)m; (void)u;
	XEvent e = {0};
	e.xclient.type = ClientMessage;
	e.xclient.window = root;
	e.xclient.message_type = atom("_G4_FORCE_QUIT");
	e.xclient.format = 32;
	e.xclient.data.l[0] = CurrentTime;
	XSendEvent(dpy, root, False, SubstructureRedirectMask | SubstructureNotifyMask, &e);
	XFlush(dpy);
}

#include "cansleep.h"

static void on_g4_menu(GtkWidget *menu, gpointer u)
{
	(void)u;
	/* Made fresh each time it opens, so it is always right. */
	GList *kids = gtk_container_get_children(GTK_CONTAINER(menu));
	for (GList *k = kids; k; k = k->next)
		gtk_widget_destroy(k->data);
	g_list_free(kids);
	g_autofree char *about_this = about_label();
	if (live) {
		menu_add(menu, _("Install G4 Linux…"), G_CALLBACK(on_install), NULL);
		menu_line(menu);
	}
	/* Not here: the wallpaper, the Dock and the effects are in System Settings. */
	menu_add(menu, about_this, G_CALLBACK(about), NULL);
	if (!live) {               /* (what runs from the disc can't be updated) */
		int n = updates_waiting();
		g_autofree char *count = n ? g_strdup_printf(P_("%d update", "%d updates", n), n) : NULL;
		if (count)
			menu_add_keys(menu, _("Software Update…"), count, G_CALLBACK(on_run), "g4-settings update");
		else
			menu_add(menu, _("Software Update…"), G_CALLBACK(on_run), "g4-settings update");
	}
	/* The welcome film again, whenever someone wants it (first login plays it by itself). */
	if (g_find_program_in_path("g4-welcome"))
		menu_add(menu, _("Welcome to G4 Linux"), G_CALLBACK(on_run), "g4-welcome --replay");
	menu_line(menu);
	menu_add(menu, _("System Settings…"), G_CALLBACK(on_run), "g4-settings");
	if (!live)                 /* (installing on a system that runs from the disc would be lost) */
		menu_add(menu, _("App Store…"), G_CALLBACK(on_run), "g4-store");
	menu_line(menu);
	GtkWidget *recent = menu_add(menu, _("Recent Items"), NULL, NULL);
	gtk_menu_item_set_submenu(GTK_MENU_ITEM(recent), recent_menu());
	menu_line(menu);
	menu_add_keys(menu, _("Force Quit…"), "⌥⌘⎋", G_CALLBACK(on_force_quit), NULL);
	menu_line(menu);
	gtk_widget_set_sensitive(menu_add(menu, _("Sleep"), G_CALLBACK(on_run), "loginctl suspend"), mac_can_sleep());
	menu_add(menu, _("Restart…"), G_CALLBACK(on_restart), NULL);
	menu_add(menu, _("Shut Down…"), G_CALLBACK(on_shutdown), NULL);
	menu_line(menu);
	menu_add_keys(menu, _("Lock Screen"), "⌃⌘Q", G_CALLBACK(on_run), "g4-lock --now");
	const char *real = g_get_real_name();
	g_autofree char *out = g_strdup_printf(_("Log Out %s…"), real && *real && strcmp(real, "Unknown") ? real : g_get_user_name());
	menu_add_keys(menu, out, "⇧⌘Q", G_CALLBACK(on_logout), NULL);
	gtk_widget_show_all(menu);
}

/* ---- The other menus ---- */

/* menu.conf: [Programs] is the menu itself, every other group a submenu. */
/* Programs that packages add (the App Store's, say): DATA/menu.d/NAME.conf, in the
 * same form as menu.conf, merged into it. */
static void add_menu_d(GKeyFile *k)
{
	g_autoptr(GDir) d = g_dir_open(DATA "/menu.d", 0, NULL);
	g_autoptr(GPtrArray) names = g_ptr_array_new_with_free_func(g_free);
	const char *n;
	while (d && (n = g_dir_read_name(d)))
		if (g_str_has_suffix(n, ".conf"))
			g_ptr_array_add(names, g_strdup(n));
	g_ptr_array_sort(names, (GCompareFunc)g_strcmp0);
	for (guint i = 0; i < names->len; i++) {
		g_autofree char *f = g_build_filename(DATA "/menu.d", names->pdata[i], NULL);
		g_autoptr(GKeyFile) more = g_key_file_new();
		if (!g_key_file_load_from_file(more, f, G_KEY_FILE_NONE, NULL))
			continue;
		g_auto(GStrv) groups = g_key_file_get_groups(more, NULL);
		for (char **g = groups; *g; g++) {
			g_auto(GStrv) keys = g_key_file_get_keys(more, *g, NULL, NULL);
			for (char **key = keys; key && *key; key++) {
				g_autofree char *v = g_key_file_get_string(more, *g, *key, NULL);
				if (v)
					g_key_file_set_string(k, *g, *key, v);
			}
		}
	}
}

/* A menu name without its note: "Geany (code)" is the App Store's "Geany". */
static char *plain_name(const char *name)
{
	const char *p = strstr(name, " (");
	return p ? g_strndup(name, p - name) : g_strdup(name);
}

/* Whether the menu already starts this program: by its name, or by a command
 * that runs it ("g4-run apps audacious" for the App Store's "audacious"). */
static gboolean in_menu(GKeyFile *k, const char *name, const char *open)
{
	g_autofree char *mid = g_strconcat(" ", open, " ", NULL);
	g_autofree char *end = g_strconcat(" ", open, NULL);
	g_auto(GStrv) groups = g_key_file_get_groups(k, NULL);
	for (char **g = groups; g && *g; g++) {
		g_auto(GStrv) keys = g_key_file_get_keys(k, *g, NULL, NULL);
		for (char **n = keys; n && *n; n++) {
			g_autofree char *bare = plain_name(*n);
			g_autofree char *cmd = g_key_file_get_string(k, *g, *n, NULL);
			if (!g_ascii_strcasecmp(bare, name) ||
			    (cmd && (!strcmp(cmd, open) || strstr(cmd, mid) || g_str_has_suffix(cmd, end))))
				return TRUE;
		}
	}
	return FALSE;
}

/* What the App Store installed, under its shelf's name (Games, Writing and
 * Pictures...): its list as the App Store last fetched it, else the system's copy. */
static void add_store_apps(GKeyFile *k)
{
	g_autoptr(GKeyFile) store = g_key_file_new();
	g_autofree char *cached = g_build_filename(g_get_user_cache_dir(), "g4linux", "store.conf", NULL);
	if (!g_key_file_load_from_file(store, cached, G_KEY_FILE_NONE, NULL) &&
	    !g_key_file_load_from_file(store, DATA "/shell/store.conf", G_KEY_FILE_NONE, NULL))
		return;
	g_auto(GStrv) groups = g_key_file_get_groups(store, NULL);
	for (char **g = groups; g && *g; g++) {
		g_autofree char *package = g_key_file_get_string(store, *g, "package", NULL);
		g_autofree char *open = g_key_file_get_string(store, *g, "open", NULL);
		g_autofree char *shelf = g_key_file_get_string(store, *g, "category", NULL);
		if (!package || !open || !*open || !shelf || !g_ascii_strcasecmp(shelf, "featured"))
			continue;
		g_autofree char *pattern = g_strdup_printf("/var/db/pkg/%s-[0-9]*", package);
		glob_t found;
		gboolean have = glob(pattern, GLOB_NOSORT, NULL, &found) == 0 && found.gl_pathc > 0;
		globfree(&found);
		if (have && !in_menu(k, *g, open))
			g_key_file_set_string(k, shelf, *g, open);
	}
}

/* The Applications folder's launchers (or its Utilities'), by name: read again only
 * when the folder has changed (a program installed or removed). */
typedef struct { char *name, *path, *prog; } AppLauncher;
static GPtrArray *app_lists[2];
static gint64 app_lists_mtime[2];

static void app_launcher_free(gpointer p)
{
	AppLauncher *a = p;
	g_free(a->name);
	g_free(a->path);
	g_free(a->prog);
	g_free(a);
}

static gint app_launcher_order(gconstpointer pa, gconstpointer pb)
{
	const AppLauncher *a = *(AppLauncher *const *)pa, *b = *(AppLauncher *const *)pb;
	g_autofree char *x = g_utf8_casefold(_(a->name), -1), *y = g_utf8_casefold(_(b->name), -1);
	return g_utf8_collate(x, y);
}

static GPtrArray *app_folder(int utilities)
{
	g_autofree char *dir = utilities ? g_build_filename(applications_dir(), "Utilities", NULL) : g_strdup(applications_dir());
	GStatBuf st;
	gint64 mtime = g_stat(dir, &st) == 0 ? (gint64)st.st_mtime : -1;
	if (app_lists[utilities] && mtime == app_lists_mtime[utilities])
		return app_lists[utilities];
	if (app_lists[utilities])
		g_ptr_array_unref(app_lists[utilities]);
	GPtrArray *list = app_lists[utilities] = g_ptr_array_new_with_free_func(app_launcher_free);
	app_lists_mtime[utilities] = mtime;
	g_autoptr(GDir) d = g_dir_open(dir, 0, NULL);
	const char *n;
	while (d && (n = g_dir_read_name(d))) {
		if (!g_str_has_suffix(n, ".desktop"))
			continue;
		g_autofree char *path = g_build_filename(dir, n, NULL);
		g_autoptr(GKeyFile) k = g_key_file_new();
		const char *g = "Desktop Entry";
		if (!g_key_file_load_from_file(k, path, G_KEY_FILE_NONE, NULL) || g_key_file_get_boolean(k, g, "NoDisplay", NULL) ||
		    g_key_file_get_boolean(k, g, "Hidden", NULL))
			continue;
		g_autofree char *name = g_key_file_get_locale_string(k, g, "Name", NULL, NULL);
		g_autofree char *exec = g_key_file_get_string(k, g, "Exec", NULL);
		if (!name || !exec)
			continue;
		AppLauncher *a = g_new0(AppLauncher, 1);
		a->name = g_steal_pointer(&name);
		a->path = g_steal_pointer(&path);
		a->prog = program_of(exec);
		g_ptr_array_add(list, a);
	}
	g_ptr_array_sort(list, app_launcher_order);
	return list;
}

static void on_launcher(GtkMenuItem *m, gpointer u)
{
	(void)u;
	const char *path = g_object_get_data(G_OBJECT(m), "path");
	g_autoptr(GDesktopAppInfo) info = path ? g_desktop_app_info_new_from_filename(path) : NULL;
	if (info)
		g_app_info_launch(G_APP_INFO(info), NULL, NULL, NULL);
}

static void add_launchers(GtkWidget *menu, GPtrArray *list, GHashTable *seen)
{
	for (guint i = 0; i < list->len; i++) {
		AppLauncher *a = list->pdata[i];
		GtkWidget *m = menu_add(menu, _(a->name), G_CALLBACK(on_launcher), NULL);
		g_object_set_data_full(G_OBJECT(m), "path", g_strdup(a->path), g_free);
		g_hash_table_add(seen, g_strdup(a->name));
		if (a->prog)
			g_hash_table_add(seen, g_strdup(a->prog));
	}
}

/* The Programs menu, from the Applications folder: Launchpad, then every program
 * there by name and Utilities' in a submenu, so what's installed shows up at once.
 * Then menu.conf's shelves (and what packages and the App Store added to it) for G4
 * Linux's own programs that aren't in the folder. Without the folder, menu.conf's. */
static void fill_programs(GtkWidget *menu, gpointer u)
{
	(void)u;
	GList *kids = gtk_container_get_children(GTK_CONTAINER(menu));
	for (GList *c = kids; c; c = c->next)
		gtk_widget_destroy(c->data);
	g_list_free(kids);
	g_autoptr(GKeyFile) k = settings("menu.conf");
	add_menu_d(k);
	add_store_apps(k);
	/* Launchpad first: every program, as a grid (launchpad.h). */
	menu_add(menu, "Launchpad", G_CALLBACK(on_run), "g4-shell --open launchpad");
	menu_line(menu);
	g_autoptr(GHashTable) seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	GPtrArray *apps = app_folder(0), *utils = app_folder(1);
	add_launchers(menu, apps, seen);
	if (utils->len) {
		GtkWidget *sub = gtk_menu_new();
		add_launchers(sub, utils, seen);
		style_menu(sub);
		gtk_menu_item_set_submenu(GTK_MENU_ITEM(menu_add(menu, _("Utilities"), NULL, NULL)), sub);
	}
	if (apps->len || utils->len)
		menu_line(menu);
	/* The shelves in their order, System last (a shelf new to the menu, Games say,
	 * would otherwise come after it); each without what the folder has. */
	g_auto(GStrv) all = g_key_file_get_groups(k, NULL);
	g_autoptr(GPtrArray) order = g_ptr_array_new();
	for (char **g = all; g && *g; g++)
		if (g_strcmp0(*g, "System"))
			g_ptr_array_add(order, *g);
	if (g_key_file_has_group(k, "System"))
		g_ptr_array_add(order, "System");
	g_ptr_array_add(order, NULL);
	for (char **g = (char **)order->pdata; *g; g++) {
		GtkWidget *into = menu;
		if (g_strcmp0(*g, "Programs"))
			into = gtk_menu_new();
		int added = 0;
		g_auto(GStrv) keys = g_key_file_get_keys(k, *g, NULL, NULL);
		for (char **n = keys; n && *n; n++) {
			char *cmd = g_key_file_get_string(k, *g, *n, NULL);
			g_autofree char *prog = program_of(cmd), *bare = plain_name(*n);
			if (g_hash_table_contains(seen, bare) || (prog && g_hash_table_contains(seen, prog))) {
				g_free(cmd);
				continue;               /* (in the Applications folder) */
			}
			menu_add(into, _(*n), G_CALLBACK(on_run), cmd);
			added++;
		}
		if (into == menu) {
			if (added)
				menu_line(menu);
		} else if (added) {
			style_menu(into);
			gtk_menu_item_set_submenu(GTK_MENU_ITEM(menu_add(menu, _(*g), NULL, NULL)), into);
		} else
			g_object_ref_sink(into), g_object_unref(into);
	}
	style_menu(menu);
	gtk_widget_show_all(menu);
}

static GtkWidget *programs_menu(void)
{
	/* (filled each time it opens, and not before: at the start nobody sees it) */
	GtkWidget *menu = gtk_menu_new();
	menu_add(menu, "Launchpad", NULL, NULL);
	style_menu(menu);
	g_signal_connect(menu, "show", G_CALLBACK(fill_programs), NULL);
	return menu;
}

static void on_go(GtkMenuItem *m, const char *where)
{
	(void)m;
	g_autofree char *q = g_shell_quote(where);
	g_autofree char *cmd = g_strconcat("g4-files ", q, NULL);
	run(cmd);
}
static GtkWidget *go_menu(void)
{
	GtkWidget *menu = gtk_menu_new();
	const char *home = g_get_home_dir();
	menu_add(menu, _("Applications"), G_CALLBACK(on_go), (gpointer)applications_dir());
	menu_add(menu, _("Home"), G_CALLBACK(on_go), (gpointer)home);
	menu_line(menu);
	struct { const char *name; GUserDirectory d; } at[] = {
		{N_("Documents"), G_USER_DIRECTORY_DOCUMENTS}, {N_("Downloads"), G_USER_DIRECTORY_DOWNLOAD},
		{N_("Music"), G_USER_DIRECTORY_MUSIC}, {N_("Pictures"), G_USER_DIRECTORY_PICTURES}, {N_("Videos"), G_USER_DIRECTORY_VIDEOS}};
	for (guint i = 0; i < G_N_ELEMENTS(at); i++) {
		const char *d = g_get_user_special_dir(at[i].d);
		menu_add(menu, _(at[i].name), G_CALLBACK(on_go), d ? (gpointer)d : g_build_filename(home, at[i].name, NULL));
	}
	menu_line(menu);
	menu_add(menu, _("Discs and Drives"), G_CALLBACK(on_go), "computer:///");
	menu_add(menu, _("Trash"), G_CALLBACK(on_go), "trash:///");
	style_menu(menu);
	return menu;
}

static Item *item_named(const char *name)
{
	for (guint i = 0; name && items && i < items->len; i++)
		if (!g_strcmp0(((Item *)items->pdata[i])->name, name))
			return items->pdata[i];
	return NULL;
}
/* Menu items keep the number of the Dock's item, not the item, which may be gone by the time they're chosen (nor its
 * name: two programs can have the same). */
static Item *chosen_item(GtkMenuItem *m)
{
	guint number = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(m), "item"));
	for (guint i = 0; i < items->len; i++)
		if (((Item *)items->pdata[i])->number == number)
			return items->pdata[i];
	return NULL;
}
static void on_app_new(GtkMenuItem *m, gpointer u) { (void)u; Item *it = chosen_item(m); if (it) launch(it); }
static void on_app_hide(GtkMenuItem *m, gpointer u)
{
	(void)u;
	Item *it = chosen_item(m);
	for (guint i = 0; it && i < it->wins->len; i++)
		minimise(g_array_index(it->wins, Window, i));
}
static void on_app_hide_others(GtkMenuItem *m, gpointer u)
{
	(void)u;
	Item *keep = chosen_item(m);
	for (guint i = 0; keep && i < items->len; i++) {
		Item *it = items->pdata[i];
		for (guint j = 0; it != keep && j < it->wins->len; j++)
			minimise(g_array_index(it->wins, Window, j));
	}
}
static void on_app_show_all(GtkMenuItem *m, gpointer u)
{
	(void)m; (void)u;
	for (guint i = 0; i < items->len; i++) {
		Item *it = items->pdata[i];
		for (guint j = 0; j < it->wins->len; j++)
			activate(g_array_index(it->wins, Window, j));
	}
}
static void on_app_quit(GtkMenuItem *m, gpointer u)
{
	(void)u;
	Item *it = chosen_item(m);
	if (it)
		item_quit(it);
}
static GtkWidget *app_add(GtkWidget *menu, const char *label, GCallback cb, Item *it)
{
	GtkWidget *m = menu_add(menu, label, cb, NULL);
	g_object_set_data(G_OBJECT(m), "item", GUINT_TO_POINTER(it->number));
	return m;
}

/* The .desktop file of a window's program (see app_info_find), or NULL. */
static GDesktopAppInfo *app_info_for(Window w)
{
	g_autofree char *rname = NULL, *class = NULL;
	window_class(w, &rname, &class);
	GDesktopAppInfo *d = app_info_find(rname, class);
	return d ? g_object_ref(d) : NULL;
}

static void on_app_prefs(GtkMenuItem *m, gpointer u)
{
	(void)u;
	GDesktopAppInfo *d = g_object_get_data(G_OBJECT(m), "info");
	if (d)
		g_desktop_app_info_launch_action(d, "preferences", NULL);
}

static void on_app_menu(GtkWidget *menu, gpointer u)
{
	(void)u;
	GList *kids = gtk_container_get_children(GTK_CONTAINER(menu));
	for (GList *k = kids; k; k = k->next)
		gtk_widget_destroy(k->data);
	g_list_free(kids);
	Item *it = last_active ? item_for(last_active) : NULL;
	if (it) {
		g_autofree char *hide = g_strdup_printf(_("Hide %s"), item_says(it)), *quit = g_strdup_printf(_("Quit %s"), item_says(it));
		if (it->cmd) {
			app_add(menu, _("New Window"), G_CALLBACK(on_app_new), it);
			menu_line(menu);
		}
		/* Preferences…, when the program's .desktop file offers them ([Desktop Action
		 * preferences]: Files, Mail…). */
		GDesktopAppInfo *info = last_active ? app_info_for(last_active) : NULL;
		gboolean prefs = FALSE;
		const char *const *acts = info ? g_desktop_app_info_list_actions(info) : NULL;
		for (int i = 0; acts && acts[i]; i++)
			prefs |= !strcmp(acts[i], "preferences");
		if (prefs) {
			GtkWidget *pm = menu_add(menu, _("Preferences…"), G_CALLBACK(on_app_prefs), NULL);
			g_object_set_data_full(G_OBJECT(pm), "info", g_object_ref(info), g_object_unref);
			menu_line(menu);
		}
		g_clear_object(&info);
		app_add(menu, hide, G_CALLBACK(on_app_hide), it);
		app_add(menu, _("Hide Others"), G_CALLBACK(on_app_hide_others), it);
		menu_add(menu, _("Show All"), G_CALLBACK(on_app_show_all), NULL);
		menu_line(menu);
		app_add(menu, quit, G_CALLBACK(on_app_quit), it);
	}
	gtk_widget_show_all(menu);
}

static void on_minimise_active(GtkMenuItem *m, gpointer u) { (void)m; (void)u; minimise(last_active); }
static void on_close_active(GtkMenuItem *m, gpointer u) { (void)m; (void)u; close_window(last_active); }
static void on_zoom_active(GtkMenuItem *m, gpointer u)
{
	(void)m; (void)u;
	tell(last_active, "_NET_WM_STATE", 2, atom("_NET_WM_STATE_MAXIMIZED_VERT"), atom("_NET_WM_STATE_MAXIMIZED_HORZ"));
}
static void on_desktop(GtkMenuItem *m, gpointer n) { (void)m; tell(root, "_NET_CURRENT_DESKTOP", GPOINTER_TO_INT(n), 0, 0); }

static void on_window_menu(GtkWidget *menu, gpointer u)
{
	(void)u;
	GList *kids = gtk_container_get_children(GTK_CONTAINER(menu));
	for (GList *k = kids; k; k = k->next)
		gtk_widget_destroy(k->data);
	g_list_free(kids);
	Window a = last_active;
	gboolean any = a && still_open(a);
	gtk_widget_set_sensitive(menu_add(menu, _("Minimise"), G_CALLBACK(on_minimise_active), NULL), any);
	gtk_widget_set_sensitive(menu_add(menu, _("Zoom"), G_CALLBACK(on_zoom_active), NULL), any);
	gtk_widget_set_sensitive(menu_add(menu, _("Close"), G_CALLBACK(on_close_active), NULL), any);
	unsigned long n, *v = prop(root, "_NET_CLIENT_LIST", &n);
	gboolean listed = FALSE;
	for (unsigned long i = 0; v && i < n; i++) {
		if (!ordinary(v[i]))
			continue;
		if (!listed)
			menu_line(menu);
		listed = TRUE;
		g_autofree char *t = window_title(v[i]);
		GtkWidget *m = gtk_check_menu_item_new_with_label(t);
		gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(m), v[i] == a);
		GtkWidget *l = gtk_bin_get_child(GTK_BIN(m));
		gtk_label_set_ellipsize(GTK_LABEL(l), PANGO_ELLIPSIZE_END);
		gtk_label_set_max_width_chars(GTK_LABEL(l), 40);
		g_signal_connect(m, "activate", G_CALLBACK(on_activate_window), GSIZE_TO_POINTER(v[i]));
		gtk_menu_shell_append(GTK_MENU_SHELL(menu), m);
	}
	if (v)
		XFree(v);
	menu_line(menu);
	unsigned long *c = prop(root, "_NET_CURRENT_DESKTOP", &n);
	unsigned long now = c && n ? c[0] : 0;
	if (c)
		XFree(c);
	for (int i = 0; i < 4; i++) {
		g_autofree char *t = g_strdup_printf(_("Desktop %d"), i + 1);
		GtkWidget *m = gtk_check_menu_item_new_with_label(t);
		gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(m), (unsigned long)i == now);
		g_signal_connect(m, "activate", G_CALLBACK(on_desktop), GINT_TO_POINTER(i));
		gtk_menu_shell_append(GTK_MENU_SHELL(menu), m);
	}
	gtk_widget_show_all(menu);
}

/* ---- Battery, Wi-Fi, sound ---- */

static void read_battery(void)
{
	battery_unknown = g4_battery_look(&battery, &charging);
}

static void read_wifi(void)
{
	/* A Wi-Fi card: a network interface the kernel's Wi-Fi layer drives. */
	wifi = -1;
	g_autoptr(GDir) d = g_dir_open("/sys/class/net", 0, NULL);
	for (const char *n; d && (n = g_dir_read_name(d));) {
		g_autofree char *phy = g_build_filename("/sys/class/net", n, "phy80211", NULL);
		if (g_file_test(phy, G_FILE_TEST_EXISTS)) {
			wifi = 0;
			break;
		}
	}
	if (wifi < 0)
		return;
	/* Its signal, once it has joined a network: from iwd, which drives it (the
	 * kernel's older /proc/net/wireless is going, and warns whoever reads it). */
	g_autoptr(GPtrArray) nets = wifi_networks(NULL);
	for (guint i = 0; i < nets->len; i++) {
		Net *n = nets->pdata[i];
		if (n->connected) {
			double level = n->signal / 100.0;      /* iwd counts in hundredths of a dBm */
			wifi = WIFI_STRENGTH(level * 100);
			break;
		}
	}
}

static gboolean tas3004_drc;    /* the TAS3004's compressor (its DRC Range runs 0-239) */
static snd_mixer_t *mixer;
static gboolean mixer_tried;
static snd_mixer_elem_t *mixer_el;
/* At the start the mixer waits for the desktop to be drawn (sound_first): until then the
 * menu bar's speaker has its place, with its waves pale. Whoever needs the volume before
 * that, a key or a click, reads it at once. */
static gboolean sound_waits = TRUE;
/* The sound output changed (~/.asoundrc: a USB card, Bluetooth headphones): the default
 * mixer is taken again when it's next needed. */
static void mixer_forget(void)
{
	if (mixer)
		snd_mixer_close(mixer);
	mixer = NULL;
	mixer_el = NULL;
	mixer_tried = FALSE;
}
static snd_mixer_elem_t *mixer_elem(void)
{
	snd_mixer_elem_t *elem = mixer_el;
	gboolean tried = mixer_tried;
	if (!tried) {
		mixer_tried = TRUE;
		if (snd_mixer_open(&mixer, 0) < 0) {
			mixer = NULL;
			return NULL;
		}
		if (snd_mixer_attach(mixer, "default") < 0 || snd_mixer_selem_register(mixer, NULL, NULL) < 0 || snd_mixer_load(mixer) < 0)
			return NULL;
		tas3004_drc = volume_has_tas3004_drc(mixer);
		elem = mixer_el = volume_elem(mixer);
	}
	if (elem)
		snd_mixer_handle_events(mixer);
	return elem;
}
static void read_sound(void)
{
	snd_mixer_elem_t *e = mixer_elem();
	sound_waits = FALSE;
	volume = -1;
	muted = FALSE;
	if (!e)
		return;
	long lo, hi, v;
	snd_mixer_selem_get_playback_volume_range(e, &lo, &hi);
	if (hi <= lo || snd_mixer_selem_get_playback_volume(e, 0, &v) < 0)
		return;
	hi = volume_top(e, lo, hi, tas3004_drc);
	volume = MIN(1.0, (double)(v - lo) / (hi - lo));
	int on = 1;
	if (snd_mixer_selem_has_playback_switch(e))
		snd_mixer_selem_get_playback_switch(e, 0, &on);
	muted = !on || volume <= 0;
}
static void set_sound(double v, int mute)
{
	snd_mixer_elem_t *e = mixer_elem();
	if (e) {
		long lo, hi;
		snd_mixer_selem_get_playback_volume_range(e, &lo, &hi);
		hi = volume_top(e, lo, hi, tas3004_drc);
		if (v >= 0)
			snd_mixer_selem_set_playback_volume_all(e, lo + CLAMP(v, 0, 1) * (hi - lo));
		if (snd_mixer_selem_has_playback_switch(e))
			snd_mixer_selem_set_playback_switch_all(e, !mute);
	}
	read_sound();
	gtk_widget_queue_draw(sound_area);
}

/* ---- The volume and brightness keys, and the picture they bring up ---- */

/* A dark rounded square low in the middle of the screen, a
 * speaker (or a sun, for the screen's brightness) and sixteen blocks for the
 * level, gone a moment after the last press. With the compositor's glass, the frosted desktop under it, darkened;
 * without, what is under it is copied as it appears, and darkened. */
#define BEZEL 200
static GtkWidget *bezel;
static cairo_surface_t *bezel_under;
static guint bezel_timer, bezel_follow;
static double bright = -1;           /* shown instead of the volume, if 0 or more */

static gboolean bezel_hide(gpointer u)
{
	(void)u;
	bezel_timer = 0;
	if (bezel_follow) g_source_remove(bezel_follow);
	bezel_follow = 0;
	gtk_widget_hide(bezel);
	g_clear_pointer(&bezel_under, cairo_surface_destroy);
	return G_SOURCE_REMOVE;
}

/* A speaker facing right, and as many sound waves as it is loud. */
static void speaker(cairo_t *cr, double cx, double cy, int waves)
{
	cairo_move_to(cr, cx - 34, cy - 11);
	cairo_line_to(cr, cx - 22, cy - 11);
	cairo_line_to(cr, cx - 4, cy - 28);
	cairo_line_to(cr, cx - 4, cy + 28);
	cairo_line_to(cr, cx - 22, cy + 11);
	cairo_line_to(cr, cx - 34, cy + 11);
	cairo_close_path(cr);
	cairo_fill(cr);
	cairo_set_line_width(cr, 5);
	cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
	for (int i = 0; i < waves; i++) {
		cairo_new_sub_path(cr);
		cairo_arc(cr, cx - 2, cy, 13 + i * 11, -G_PI / 4, G_PI / 4);
		cairo_stroke(cr);
	}
}

/* A sun: a disc and eight rays. */
static void sun(cairo_t *cr, double cx, double cy)
{
	cairo_arc(cr, cx, cy, 15, 0, 2 * G_PI);
	cairo_fill(cr);
	cairo_set_line_width(cr, 5);
	cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
	for (int i = 0; i < 8; i++) {
		double a = i * G_PI / 4;
		cairo_move_to(cr, cx + 24 * cos(a), cy + 24 * sin(a));
		cairo_line_to(cr, cx + 33 * cos(a), cy + 33 * sin(a));
		cairo_stroke(cr);
	}
}

static gboolean on_bezel_draw(GtkWidget *w, cairo_t *cr, gpointer u)
{
	(void)u;
	gboolean glass = g4_glass_on(w);
	if (glass) {
		cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
		cairo_set_source_rgba(cr, 0, 0, 0, 0);
		cairo_paint(cr);
		cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
	} else if (bezel_under) {
		cairo_set_source_surface(cr, bezel_under, 0, 0);
		cairo_paint(cr);
	}
	rounded(cr, 0, 0, BEZEL, BEZEL, 22);
	cairo_set_source_rgba(cr, 0, 0, 0, glass ? .45 : .5);
	cairo_fill(cr);
	double level = muted ? 0 : CLAMP(volume, 0, 1);
	int waves = level <= 0 ? 0 : level < .34 ? 1 : level < .67 ? 2 : 3;
	cairo_set_source_rgba(cr, 1, 1, 1, .92);
	if (bright >= 0) sun(cr, BEZEL / 2.0, 86);
	else speaker(cr, BEZEL / 2.0 - 2, 86, waves);
	int lit = bright >= 0 ? brightness_blocks(bright) : (int)lround(level * 16);
	for (int i = 0; i < 16; i++) {
		cairo_rectangle(cr, 21 + i * 10, 160, 8, 8);
		cairo_set_source_rgba(cr, 1, 1, 1, i < lit ? .92 : .22);
		cairo_fill(cr);
	}
	return TRUE;
}

static void show_bezel(void)
{
	int x = MX + (SW - BEZEL) / 2, y = MY + SH * 7 / 10 - BEZEL / 2;
	if (!bezel) {
		bezel = gtk_window_new(GTK_WINDOW_POPUP);
		gtk_window_set_default_size(GTK_WINDOW(bezel), BEZEL, BEZEL);
		gtk_widget_set_app_paintable(bezel, TRUE);
		g4_glass_whole(bezel, 22);      /* (glass: the frosted desktop under it, corners of 22) */
		g_signal_connect(bezel, "draw", G_CALLBACK(on_bezel_draw), NULL);
		gtk_window_move(GTK_WINDOW(bezel), x, y);
		gtk_widget_realize(bezel);
		cut(gtk_widget_get_window(bezel), BEZEL, BEZEL, 22);
	}
	if (!gtk_widget_get_visible(bezel)) {
		GdkPixbuf *under = g4_glass_on(bezel) ? NULL : gdk_pixbuf_get_from_window(gdk_get_default_root_window(), x, y, BEZEL, BEZEL);
		if (under) {
			bezel_under = gdk_cairo_surface_create_from_pixbuf(under, 1, NULL);
			g_object_unref(under);
		}
		gtk_window_move(GTK_WINDOW(bezel), x, y);
		gtk_widget_show(bezel);
	}
	gtk_widget_queue_draw(bezel);
	if (bezel_timer)
		g_source_remove(bezel_timer);
	bezel_timer = g_timeout_add(1500, bezel_hide, NULL);
}

/* The keys (on the PowerBook, F3 to F5): down and up in sixteenths, either
 * bringing the sound back if it was off, and mute. */
static KeyCode key_up, key_down, key_mute, key_brighter, key_dimmer;
static void volume_key(KeyCode k)
{
	bright = -1;
	if (bezel_follow) g_source_remove(bezel_follow);
	bezel_follow = 0;
	static double before = .5;           /* for a control with no on/off switch */
	if (hardware_test) {                 /* the preview: no sound card */
		if (k == key_mute)
			muted = !muted;
		else {
			volume = CLAMP(round(volume * 16 + (k == key_up ? 1 : -1)) / 16, 0, 1);
			muted = FALSE;
		}
		gtk_widget_queue_draw(sound_area);
		show_bezel();
		return;
	}
	snd_mixer_elem_t *e = mixer_elem();
	read_sound();
	if (!e || volume < 0)
		return;
	if (k != key_mute)
		set_sound(round(volume * 16 + (k == key_up ? 1 : -1)) / 16, FALSE);
	else if (snd_mixer_selem_has_playback_switch(e))
		set_sound(-1, !muted);
	else if (volume > 0) {
		before = volume;
		set_sound(0, FALSE);
	} else
		set_sound(before, FALSE);
	show_bezel();
}

/* The brightness keys (F1 and F2): pbbuttonsd changes the level (brightness.h); here,
 * the picture, following it for as long as it's up. */
static gboolean follow_brightness(gpointer u)
{
	(void)u;
	double v = brightness_read();
	if (v >= 0 && brightness_blocks(v) != brightness_blocks(bright))
		gtk_widget_queue_draw(bezel);
	if (v >= 0) bright = v;
	return G_SOURCE_CONTINUE;       /* (until the picture goes: bezel_hide) */
}

static void brightness_key(void)
{
	double v = brightness_read();
	if (v < 0)
		return;                 /* no backlight: a desktop Mac, a keyboard that has the keys */
	bright = v;
	show_bezel();
	if (!bezel_follow) bezel_follow = g_timeout_add(50, follow_brightness, NULL);
}

static void grab_volume_keys(void)
{
	key_up = XKeysymToKeycode(dpy, XF86XK_AudioRaiseVolume);
	key_down = XKeysymToKeycode(dpy, XF86XK_AudioLowerVolume);
	key_mute = XKeysymToKeycode(dpy, XF86XK_AudioMute);
	key_brighter = XKeysymToKeycode(dpy, XF86XK_MonBrightnessUp);
	key_dimmer = XKeysymToKeycode(dpy, XF86XK_MonBrightnessDown);
	KeyCode keys[] = {key_up, key_down, key_mute, key_brighter, key_dimmer};
	gdk_x11_display_error_trap_push(gdk_display_get_default());
	for (guint i = 0; i < G_N_ELEMENTS(keys); i++)
		if (keys[i])
			XGrabKey(dpy, keys[i], AnyModifier, root, False, GrabModeAsync, GrabModeAsync);
	gdk_x11_display_error_trap_pop_ignored(gdk_display_get_default());
}

static void read_hardware(void)
{
	if (hardware_test) {
		battery = 84; charging = FALSE; wifi = 3; volume = .7;
	} else {
		read_battery();
		read_wifi();
		if (!sound_waits)
			read_sound();
	}
	gtk_widget_set_visible(battery_item, (battery >= 0 || battery_unknown) && bar_battery);
	gtk_widget_set_visible(wifi_item, wifi >= 0);
	gtk_widget_set_visible(sound_item, volume >= 0 || (sound_waits && g_file_test("/proc/asound/card0", G_FILE_TEST_EXISTS)));
	gtk_widget_set_visible(battery_label, bar_percentage && !battery_unknown);
	if (battery >= 0 && bar_percentage) {
		g_autofree char *t = g_strdup_printf("%.0f%%", battery);
		gtk_label_set_text(GTK_LABEL(battery_label), t);
	}
	gtk_widget_queue_draw(bar);
}

/* The desktop has been drawn: now the volume. */
static gboolean sound_first(gpointer u)
{
	(void)u;
	if (sound_waits && !hardware_test) {
		read_sound();
		gtk_widget_set_visible(sound_item, volume >= 0);
		gtk_widget_queue_draw(sound_area);
	}
	return FALSE;
}

static void ink(GtkWidget *w, cairo_t *cr, double alpha)
{
	/* The color of the text beside it: white on a blue menu title. */
	GtkWidget *item = gtk_widget_get_ancestor(w, GTK_TYPE_MENU_ITEM);
	GdkRGBA c;
	GtkStyleContext *s = gtk_widget_get_style_context(item);
	gtk_style_context_get_color(s, gtk_style_context_get_state(s), &c);
	cairo_set_source_rgba(cr, c.red, c.green, c.blue, c.alpha * alpha);
}
static gboolean draw_battery(GtkWidget *w, cairo_t *cr, gpointer u)
{
	(void)u;
	/* 24 by 12 with the nub at the right, the charge inside (red when
	 * it's low), and a bolt over it while charging. */
	double y = floor((gtk_widget_get_allocated_height(w) - 12) / 2.);
	cairo_set_line_width(cr, 1);
	ink(w, cr, .8);                         /* (a firm outline, on whole pixels) */
	rounded(cr, .5, y + .5, 21, 11, 3.2);
	cairo_stroke(cr);
	rounded(cr, 22.5, y + 4, 1.8, 4, .9);
	cairo_fill(cr);
	if (battery_unknown) {                  /* (a question mark in place of the charge) */
		ink(w, cr, 1);
		g4_battery_question(cr, 0, y);
		return TRUE;
	}
	if (battery <= 10 && !charging)
		cairo_set_source_rgb(cr, .93, .22, .2);
	else
		ink(w, cr, charging ? .5 : 1);
	rounded(cr, 2, y + 2, MAX(2.5, 18 * CLAMP(battery, 0, 100) / 100), 8, 1.8);
	cairo_fill(cr);
	if (charging) {
		double cx = 11, cy = y + 6;
		cairo_move_to(cr, cx + 1.6, cy - 5.6);
		cairo_line_to(cr, cx - 3.4, cy + .8);
		cairo_line_to(cr, cx - .2, cy + .8);
		cairo_line_to(cr, cx - 1.6, cy + 5.6);
		cairo_line_to(cr, cx + 3.4, cy - .8);
		cairo_line_to(cr, cx + .2, cy - .8);
		cairo_close_path(cr);
		ink(w, cr, 1);
		cairo_fill(cr);
	}
	return TRUE;
}
/* 20 across, 14 high (a quarter circle, its point at the bottom); of the three parts, as many full as it's strong. */
static void draw_fan(GtkWidget *w, cairo_t *cr, int strength, double scale)
{
	double x = gtk_widget_get_allocated_width(w) / 2. / scale, y = gtk_widget_get_allocated_height(w) / 2. / scale + 7;
	cairo_scale(cr, scale, scale);
	cairo_set_line_cap(cr, CAIRO_LINE_CAP_BUTT);
	for (int i = 3; i >= 1; i--) {
		ink(w, cr, strength >= i ? 1 : .28);
		if (i == 1) {
			cairo_move_to(cr, x, y);
			cairo_arc(cr, x, y, 4.6, -G_PI * .75, -G_PI * .25);
			cairo_close_path(cr);
			cairo_fill(cr);
		} else {
			cairo_set_line_width(cr, 2.1);
			cairo_arc(cr, x, y, i == 2 ? 8.6 : 12.9, -G_PI * .75, -G_PI * .25);
			cairo_stroke(cr);
		}
	}
}
static gboolean draw_wifi(GtkWidget *w, cairo_t *cr, gpointer u)
{
	(void)u;
	draw_fan(w, cr, wifi, 1);
	return TRUE;
}
static gboolean draw_net_strength(GtkWidget *w, cairo_t *cr, gpointer strength)     /* (a network's, in the Wi-Fi menu) */
{
	draw_fan(w, cr, GPOINTER_TO_INT(strength), .8);
	return TRUE;
}
static gboolean draw_sound(GtkWidget *w, cairo_t *cr, gpointer u)
{
	(void)u;
	/* A speaker 6 high on whole pixels, and three waves, 18 across. */
	double y = floor(gtk_widget_get_allocated_height(w) / 2.);
	ink(w, cr, 1);
	cairo_move_to(cr, 0, y - 3);
	cairo_line_to(cr, 3, y - 3);
	cairo_line_to(cr, 8, y - 7);
	cairo_line_to(cr, 8, y + 7);
	cairo_line_to(cr, 3, y + 3);
	cairo_line_to(cr, 0, y + 3);
	cairo_close_path(cr);
	cairo_fill(cr);
	cairo_set_line_width(cr, 1.7);
	cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
	for (int i = 0; i < 3; i++) {
		ink(w, cr, !muted && volume > i * .33 ? 1 : .25);
		cairo_arc(cr, 8, y, 3.4 + 3.1 * i, -.85, .85);
		cairo_stroke(cr);
	}
	return TRUE;
}

static gboolean on_sound_scroll(GtkWidget *w, GdkEventScroll *e, gpointer u)
{
	(void)w; (void)u;
	if (sound_waits && !hardware_test)
		read_sound();
	set_sound(volume + (e->direction == GDK_SCROLL_UP ? .06 : -.06), FALSE);
	return TRUE;
}
/* (notify.h) */
static guint note_send(guint replaces, const char *app, const char *summary, const char *body, GdkPixbuf *image,
		       const char *const *actions, int value, int timeout,
		       void (*act)(const char *, gpointer), gpointer data, GDestroyNotify data_free);
static gboolean note_dnd(void);
static gboolean note_screen_locked(void);

static gboolean help_in_front(void)
{
	Window w = active_window();
	XClassHint c = {0};
	gboolean yes = FALSE;
	if (!w)
		return FALSE;
	gdk_x11_display_error_trap_push(gdk_display_get_default());
	if (XGetClassHint(dpy, w, &c))
		yes = !g_strcmp0(c.res_name, "g4-help");
	gdk_x11_display_error_trap_pop_ignored(gdk_display_get_default());
	if (c.res_name)
		XFree(c.res_name);
	if (c.res_class)
		XFree(c.res_class);
	return yes;
}

static void help_open(const char *key, gpointer u) { (void)key; (void)u; run("g4-help"); }

/* The team wrote something: a notification with a soft sound, unless the Help window is in front already. */
static void help_note(const char *dir)
{
	static gint64 seen = -1;        /* how long the notes were at the last look; -1: no session, or none looked at yet */
	static guint shown;
	static const char *const open_it[] = {"default", "Open", NULL};
	g_autofree char *f = g_build_filename(dir, "notes", NULL), *text = NULL;
	gint64 was = seen;
	GStatBuf st;
	if (!help_status) {
		seen = -1;
		return;
	}
	seen = g_stat(f, &st) == 0 ? st.st_size : 0;
	if (was < 0 || seen <= was || seen > 4 << 20 || help_in_front() || !g_file_get_contents(f, &text, NULL, NULL) ||
	    (gint64)strlen(text) <= was)
		return;
	g_auto(GStrv) lines = g_strsplit(text + was, "\n", -1);
	const char *news = NULL;
	for (char **l = lines; *l; l++)
		if (strchr(*l, '\t') && !g_str_has_prefix(*l, "you\t"))
			news = strchr(*l, '\t') + 1;
	if (!news || !*news)
		return;
	/* Its lines (U+2028 between them), as many as a notification has room for: four of some 44 letters. The rest is in the window. */
	g_auto(GStrv) parts = g_strsplit(news, "\u2028", -1);
	g_autoptr(GString) begin = g_string_new(parts[0]);
	int rows = 1 + g_utf8_strlen(parts[0], -1) / 44, k = 1;
	for (; parts[k] && rows < 4; rows += 1 + g_utf8_strlen(parts[k++], -1) / 44)
		g_string_append_printf(begin, "\u2028%s", parts[k]);
	if (parts[k])
		g_string_append(begin, " …");
	g_autofree char *body = g_markup_escape_text(begin->str, -1);
	g_autoptr(GdkPixbuf) icon = gtk_icon_theme_load_icon(gtk_icon_theme_get_default(), "help-browser", 40, GTK_ICON_LOOKUP_FORCE_SIZE, NULL);
	shown = note_send(shown, "Help Improve G4 Linux", _("The G4 Linux team wrote to you"), body, icon, open_it, -1, 12000, help_open, NULL, NULL);
	if (!note_dnd() && !note_screen_locked())
		run("exec aplay -q " DATA "/sounds/message.wav");
}

/* A help session: the G4 Linux team working on this Mac (g4-help-agent). Its sign
 * stays in the menu bar while it runs, so its owner always knows. */
static void read_help(void)
{
	const char *dir = g_getenv("G4_HELP_STATE") ? g_getenv("G4_HELP_STATE") : "/var/lib/g4-help";
	g_autofree char *state_file = g_build_filename(dir, "state", NULL), *pid_file = g_build_filename(dir, "agent.pid", NULL);
	g_autofree char *state = NULL, *pid = NULL;
	char *status = NULL;
	if (g_file_get_contents(state_file, &state, NULL, NULL) &&
	    g_file_get_contents(pid_file, &pid, NULL, NULL)) {
		long n = strtol(pid, NULL, 10);
		if (n > 0 && (kill(n, 0) == 0 || errno == EPERM)) {
			char *at = strstr(state, "status=");
			if (at == state || (at && at[-1] == '\n'))
				status = g_strndup(at + 7, strcspn(at + 7, "\n"));
		}
	}
	gboolean was = help_status != NULL;
	g_free(help_status);
	help_status = status;
	gtk_widget_set_visible(help_item, status != NULL);
	if (was || status)
		gtk_widget_queue_draw(help_area);
	help_note(dir);
}

static gboolean draw_help(GtkWidget *w, cairo_t *cr, gpointer u)
{
	(void)u;
	double cx = gtk_widget_get_allocated_width(w) / 2.0, cy = gtk_widget_get_allocated_height(w) / 2.0, r = 6.2;
	gboolean away = help_status && (!strcmp(help_status, "reconnecting") || !strcmp(help_status, "paused"));
	ink(w, cr, away ? .45 : 1);
	cairo_set_line_width(cr, 3.2);
	/* A lifebuoy: a ring in four bands. */
	for (int i = 0; i < 4; i++) {
		cairo_new_sub_path(cr);
		cairo_arc(cr, cx, cy, r, i * G_PI / 2 + .18, i * G_PI / 2 + G_PI / 2 - .18);
		cairo_stroke(cr);
	}
	cairo_set_line_width(cr, 1);
	cairo_arc(cr, cx, cy, r + 2.1, 0, 2 * G_PI);
	cairo_stroke(cr);
	if (help_status && !strcmp(help_status, "working")) {   /* the team is here */
		cairo_arc(cr, cx + 6.5, cy - 6, 2.6, 0, 2 * G_PI);
		cairo_set_source_rgb(cr, .2, .75, .3);
		cairo_fill(cr);
	}
	return TRUE;
}

/* (Asked first: it stands beside the item that shows the window, and a slip of the pointer ended a session.) */
static void on_help_stop(GtkMenuItem *m, gpointer u)
{
	(void)m; (void)u;
	if (confirm(_("Stop the help session now?"), _("The G4 Linux team can't do anything on this computer after that, until you start a new one."),
		    _("Stop Session")))
		run("pkexec /usr/libexec/g4linux/g4-help-stop");
}

static void on_help_menu(GtkWidget *menu, gpointer u)
{
	(void)u;
	GList *kids = gtk_container_get_children(GTK_CONTAINER(menu));
	for (GList *k = kids; k; k = k->next)
		gtk_widget_destroy(k->data);
	g_list_free(kids);
	const char *s = help_status ? help_status : "";
	const char *say = !strcmp(s, "working") ? _("Help Session: the G4 Linux team is working")
		: !strcmp(s, "reconnecting") ? _("Help Session: reconnecting…")
		: !strcmp(s, "paused") ? _("Help Session: carrying on shortly…")
		: _("Help Session: waiting for the G4 Linux team");
	gtk_widget_set_sensitive(menu_add(menu, say, NULL, NULL), FALSE);
	menu_line(menu);
	menu_add(menu, _("Show Help Improve G4 Linux…"), G_CALLBACK(on_run), "g4-help");
	menu_line(menu);
	menu_add(menu, _("Stop Session…"), G_CALLBACK(on_help_stop), NULL);
	gtk_widget_show_all(menu);
}

/* ~/.config/g4linux's KEY=VALUE files (System Settings writes them, as kv.c): a key's
 * value (NULL when it isn't there), or a yes or no (`fallback` when it isn't). */
static char *conf_get(const char *text, const char *key)
{
	size_t n = strlen(key);
	for (const char *l = text; l && *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : NULL) {
		while (*l == ' ' || *l == '\t')
			l++;
		if (!strncmp(l, key, n) && l[n] == '=') {
			const char *v = l + n + 1, *end = strchr(v, '\n');
			return g_strstrip(g_strndup(v, end ? (gsize)(end - v) : strlen(v)));
		}
	}
	return NULL;
}

static gboolean conf_bool(const char *text, const char *key, gboolean fallback)
{
	g_autofree char *v = conf_get(text, key);
	if (!v)
		return fallback;
	return !g_ascii_strcasecmp(v, "yes") || !strcmp(v, "1") || !g_ascii_strcasecmp(v, "true");
}

/* One key of such a file set, the rest kept as they were. */
static void conf_set(const char *name, const char *key, const char *value)
{
	g_autofree char *f = settings_file(name), *text = NULL, *dir = g_path_get_dirname(f);
	g_file_get_contents(f, &text, NULL, NULL);
	g_auto(GStrv) lines = g_strsplit(text ? text : "", "\n", -1);
	GString *out = g_string_new(NULL);
	gboolean set = FALSE;
	size_t n = strlen(key);
	for (char **l = lines; *l; l++) {
		if (!**l && !l[1])
			break;                          /* (after the last line's newline) */
		const char *k = *l + strspn(*l, " \t");
		if (!strncmp(k, key, n) && k[n] == '=') {
			if (!set)
				g_string_append_printf(out, "%s=%s\n", key, value);
			set = TRUE;
		} else
			g_string_append_printf(out, "%s\n", *l);
	}
	if (!set)
		g_string_append_printf(out, "%s=%s\n", key, value);
	g_mkdir_with_parents(dir, 0700);
	g_file_set_contents(f, out->str, out->len, NULL);
	g_string_free(out, TRUE);
}

/* The clock (~/.config/g4linux/clock, from System Settings > Date & Time):
 * "Thu 9:46 AM" unless told otherwise.
 *   24-hour=no  show-weekday=yes  show-date=no  flash-separators=no  show-clock=yes
 * In this Mac's time zone (/etc/timezone, read again when System Settings changes it:
 * GLib keeps the zone it first read for the life of the program). Its figures are all
 * as wide (Inter's tabular figures), so it doesn't move as the minutes go by. Flashing,
 * a timer each second takes the colon away and puts it back; without, the 5-second tick
 * keeps it. */
static gboolean clock_24, clock_weekday = TRUE, clock_date, clock_flash, clock_shown = TRUE;
static GTimeZone *clock_zone;
static guint clock_flasher;
static GtkWidget *clock_item;
static void clock_update(void);
static gboolean clock_flash_tick(gpointer u);

static void load_clock(void)
{
	g_autofree char *f = settings_file("clock"), *text = NULL, *zone = NULL;
	g_file_get_contents(f, &text, NULL, NULL);
	clock_24 = conf_bool(text, "24-hour", g4_region_24h());
	clock_weekday = conf_bool(text, "show-weekday", TRUE);
	clock_date = conf_bool(text, "show-date", FALSE);
	clock_flash = conf_bool(text, "flash-separators", FALSE);
	clock_shown = conf_bool(text, "show-clock", TRUE);
	g_clear_pointer(&clock_zone, g_time_zone_unref);
	if (g_file_get_contents("/etc/timezone", &zone, NULL, NULL) && *g_strstrip(zone))
		clock_zone = g_time_zone_new_identifier(zone);
	if (clock_item)
		gtk_widget_set_visible(clock_item, clock_shown);
	if (clock_flash && clock_shown && !clock_flasher) {
		/* From the next second on (so the colon goes with the seconds). */
		gint64 us = g_get_real_time() % G_USEC_PER_SEC;
		clock_flasher = g_timeout_add((guint)((G_USEC_PER_SEC - us) / 1000) + 1, clock_flash_tick, GINT_TO_POINTER(1));
	} else if ((!clock_flash || !clock_shown) && clock_flasher) {
		g_source_remove(clock_flasher);
		clock_flasher = 0;
	}
}

static void clock_update(void)
{
	if (!clock_label || !clock_shown)
		return;
	g_autoptr(GDateTime) t = clock_zone ? g_date_time_new_now(clock_zone) : g_date_time_new_now_local();
	/* The day as the region writes it, with the month's short name: "22 Dec", "Dec 22", "22. Dez". */
	g_auto(GStrv) day = g_strsplit(g4_date_pattern(G4_DAY), "%B", 2);
	g_autofree char *date = g_strjoinv("%b", day);
	g_autofree char *fmt = g_strconcat(clock_weekday ? "%a " : "", clock_date ? date : "", clock_date ? " " : "",
					   clock_24 ? "%H:%M" : "%-I:%M %p", NULL);
	g_autofree char *text = g_date_time_format(t, fmt);
	if (clock_flash && g_date_time_get_second(t) % 2) {
		/* The colon gone for this second: there, but clear, so nothing moves. */
		g_autofree char *safe = g_markup_escape_text(text, -1);
		g_auto(GStrv) parts = g_strsplit(safe, ":", 2);
		g_autofree char *m = g_strjoinv("<span alpha=\"1\">:</span>", parts);
		gtk_label_set_markup(GTK_LABEL(clock_label), m);
	} else
		gtk_label_set_text(GTK_LABEL(clock_label), text);
}

static gboolean clock_flash_tick(gpointer u)
{
	clock_update();
	if (u) {                                    /* the first, on the second: then each second */
		clock_flasher = g_timeout_add(1000, clock_flash_tick, NULL);
		return G_SOURCE_REMOVE;
	}
	return G_SOURCE_CONTINUE;
}

/* The menu bar's other options (~/.config/g4linux/menubar: System Settings' Energy Saver
 * and Desktop & Dock, and the battery's own menu):
 *   battery=yes               the battery's item (on a Mac with one)
 *   battery-percentage=no     its charge in figures beside it
 *   bluetooth=yes             Bluetooth's item (on a Mac with Bluetooth: System Settings' Bluetooth)
 *   processor=no              the processor's load and temperature, with Activity
 *                             Monitor and System Information in its window */
static GtkWidget *stats_item;
static guint stats_timer;
static void read_hardware(void);
static void bt_show(void);
static gboolean stats_tick(gpointer u);

static void load_menubar(void)
{
	g_autofree char *f = settings_file("menubar"), *text = NULL;
	g_file_get_contents(f, &text, NULL, NULL);
	bar_battery = conf_bool(text, "battery", TRUE);
	bar_percentage = conf_bool(text, "battery-percentage", FALSE);
	bar_processor = conf_bool(text, "processor", FALSE);
	bar_bluetooth = conf_bool(text, "bluetooth", TRUE);
	bt_show();
	gm_programs_wanted = conf_bool(text, "programs", FALSE);
	gm_rest();
	if (stats_item) {
		gtk_widget_set_visible(stats_item, bar_processor);
		/* Looked at only while it's there to be seen: nothing every 2 s otherwise. */
		if (bar_processor && !stats_timer) {
			stats_tick(NULL);               /* (a first look, and its width) */
			stats_timer = g_timeout_add_seconds(2, stats_tick, NULL);
		} else if (!bar_processor && stats_timer) {
			g_source_remove(stats_timer);
			stats_timer = 0;
		}
	}
	if (battery_item)
		read_hardware();
}

static void backup_tick(void);
static gboolean tick(gpointer u)
{
	(void)u;
	update_trash();
	read_help();
	backup_tick();
	clock_update();
	static int n;
	if (n++ % 6 == 0)
		read_hardware();
	return TRUE;
}

/* ---- Little windows under the menu bar: the calendar, the volume ---- */

static void pop_hide(GtkWidget *w)
{
	gtk_grab_remove(w);
	gdk_seat_ungrab(gdk_display_get_default_seat(gdk_display_get_default()));
	gtk_widget_hide(w);
}
static gboolean on_pop_click(GtkWidget *w, GdkEventButton *e, gpointer u)
{
	(void)u;
	GtkAllocation a;
	gtk_widget_get_allocation(w, &a);
	int x, y;
	gdk_window_get_origin(gtk_widget_get_window(w), &x, &y);
	if (e->x_root < x || e->y_root < y || e->x_root >= x + a.width || e->y_root >= y + a.height) {
		pop_hide(w);
		return TRUE;
	}
	return FALSE;
}
/* Escape puts it away; other keys work what's in it (the volume, the calendar's days). */
static gboolean on_pop_key(GtkWidget *w, GdkEventKey *e, gpointer u)
{
	(void)u;
	if (e->keyval != GDK_KEY_Escape)
		return FALSE;
	pop_hide(w);
	return TRUE;
}
static GtkWidget *pop_new(GtkWidget *child)
{
	GtkWidget *w = gtk_window_new(GTK_WINDOW_POPUP);
	gtk_style_context_add_class(gtk_widget_get_style_context(w), "g4-pop");
	gtk_container_add(GTK_CONTAINER(w), child);
	gtk_widget_add_events(w, GDK_BUTTON_PRESS_MASK);
	g_signal_connect(w, "button-press-event", G_CALLBACK(on_pop_click), NULL);
	g_signal_connect(w, "key-press-event", G_CALLBACK(on_pop_key), NULL);
	gtk_widget_show_all(child);
	return w;
}
static void pop_show(GtkWidget *w, int middle)
{
	GtkRequisition r;
	gtk_widget_get_preferred_size(w, NULL, &r);
	gtk_window_move(GTK_WINDOW(w), CLAMP(middle - r.width / 2, MX + 6, MX + SW - r.width - 6), MY + BAR + 4);
	gtk_widget_show(w);
	cut(gtk_widget_get_window(w), r.width, r.height, 9);
	gdk_seat_grab(gdk_display_get_default_seat(gdk_display_get_default()), gtk_widget_get_window(w),
		      GDK_SEAT_CAPABILITY_ALL, TRUE, NULL, NULL, NULL, NULL);
	gtk_grab_add(w);
	gtk_widget_child_focus(w, GTK_DIR_TAB_FORWARD);
}
static int middle_of(GtkWidget *w)
{
	GtkAllocation a;
	gtk_widget_get_allocation(w, &a);
	int x = 0, y = 0;
	gdk_window_get_origin(gtk_widget_get_window(w), &x, &y);
	return x + a.x + a.width / 2;
}

static gboolean on_clock(GtkWidget *w, GdkEventButton *e, gpointer u)
{
	(void)e; (void)u;
	static GtkWidget *pop, *cal;
	if (!pop) {
		cal = gtk_calendar_new();
		pop = pop_new(cal);
	}
	g_autoptr(GDateTime) t = g_date_time_new_now_local();
	gtk_calendar_select_month(GTK_CALENDAR(cal), g_date_time_get_month(t) - 1, g_date_time_get_year(t));
	gtk_calendar_select_day(GTK_CALENDAR(cal), g_date_time_get_day_of_month(t));
	pop_show(pop, middle_of(w));
	return TRUE;
}

static void on_slide(GtkRange *r, gpointer u)
{
	(void)u;
	double v = gtk_range_get_value(r);
	if (fabs(v - volume) > .004)
		set_sound(v, FALSE);
}
static gboolean on_sound(GtkWidget *w, GdkEventButton *e, gpointer u)
{
	(void)u;
	static GtkWidget *pop, *slide;
	if (e->button != 1) {
		if (sound_waits && !hardware_test)
			read_sound();
		set_sound(-1, !muted);     /* any other button: mute */
		return TRUE;
	}
	if (!pop) {
		GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
		gtk_container_set_border_width(GTK_CONTAINER(box), 10);
		GtkWidget *l = gtk_label_new(_("Sound"));
		gtk_label_set_xalign(GTK_LABEL(l), 0);
		gtk_style_context_add_class(gtk_widget_get_style_context(l), "g4-app");
		slide = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, 1, .02);
		gtk_scale_set_draw_value(GTK_SCALE(slide), FALSE);
		gtk_widget_set_size_request(slide, 210, -1);
		g_signal_connect(slide, "value-changed", G_CALLBACK(on_slide), NULL);
		gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 0);
		gtk_box_pack_start(GTK_BOX(box), slide, FALSE, FALSE, 0);
		pop = pop_new(box);
	}
	read_sound();
	gtk_range_set_value(GTK_RANGE(slide), volume);
	pop_show(pop, middle_of(w));
	return TRUE;
}

/* Activity (temperatures, clocks, load, power, with live graphs) and Energy Saver. */
#include "stats.h"

/* ---- Putting the bar together ---- */

static gboolean on_bar_draw(GtkWidget *w, cairo_t *cr, gpointer u)
{
	(void)w; (void)u;
	cairo_set_source_surface(cr, bar_glass, 0, 0);
	cairo_paint(cr);
	return FALSE;
}

/* The menu bar: solid (no see-through glass, and no blurring the wallpaper for it each
 * time it changes): light grey with a hairline under it, or in Dark a dark grey. */
static void paint_bar_glass(void)
{
	if (bar_glass)
		cairo_surface_destroy(bar_glass);
	bar_glass = cairo_image_surface_create(CAIRO_FORMAT_RGB24, SW, BAR);
	bar_dark = look_dark;
	cairo_t *cr = cairo_create(bar_glass);
	if (bar_dark)
		cairo_set_source_rgb(cr, 0x2b / 255.0, 0x2b / 255.0, 0x2b / 255.0);
	else
		cairo_set_source_rgb(cr, 0xec / 255.0, 0xec / 255.0, 0xec / 255.0);
	cairo_paint(cr);
	if (bar_dark)
		cairo_set_source_rgb(cr, 0x14 / 255.0, 0x14 / 255.0, 0x14 / 255.0);
	else
		cairo_set_source_rgb(cr, 0xc6 / 255.0, 0xc6 / 255.0, 0xc6 / 255.0);
	cairo_rectangle(cr, 0, BAR - 1, SW, 1);
	cairo_fill(cr);
	cairo_destroy(cr);
	GtkStyleContext *s = gtk_widget_get_style_context(bar);
	if (bar_dark)
		gtk_style_context_add_class(s, "dark");
	else
		gtk_style_context_remove_class(s, "dark");
}

static GtkWidget *bar_item(GtkWidget *menubar, GtkWidget *child, GtkWidget *menu)
{
	GtkWidget *m = gtk_menu_item_new();
	gtk_container_add(GTK_CONTAINER(m), child);
	if (menu)
		gtk_menu_item_set_submenu(GTK_MENU_ITEM(m), menu);
	gtk_menu_shell_append(GTK_MENU_SHELL(menubar), m);
	return m;
}

static GtkWidget *drawing(int w, GCallback draw)
{
	GtkWidget *a = gtk_drawing_area_new();
	gtk_widget_set_size_request(a, w, 22);          /* (at least: it's given the bar's height, larger with larger text) */
	g_signal_connect(a, "draw", draw, NULL);
	return a;
}

/* ---- The G4, at the left of the menu bar ----
 *
 * One grey picture set by hand, pixel by pixel (menu-mark.h), given its colour here: the accent chosen
 * in Settings, deepened (lightened, in Dark) only as far as it takes to stand out from the bar. An accent that
 * wouldn't be itself any more by then (yellow in Light), and graphite, are plain instead: the colour of the
 * bar's words. So is the G4 of an open menu, white on the accent. */
#include "menu-mark.h"
#define MENU_MARK_ACCENT TRUE       /* FALSE: always plain black or white */

static double luminance(const double c[3])
{
	double l = 0;
	static const double part[3] = {.2126, .7152, .0722};
	for (int k = 0; k < 3; k++)
		l += part[k] * (c[k] <= .03928 ? c[k] / 12.92 : pow((c[k] + .055) / 1.055, 2.4));
	return l;
}

/* The accent as the mark wears it on a light or dark bar; FALSE: plain. */
static gboolean mark_colour(gboolean dark, double out[3])
{
	static const double bars[2][3] = {{.925, .925, .925}, {.169, .169, .169}};
	double bar = luminance(bars[dark]), hi = 0, lo = 1;
	for (int k = 0; k < 3; k++) {
		hi = MAX(hi, accent_rgb[k]);
		lo = MIN(lo, accent_rgb[k]);
	}
	if (!MENU_MARK_ACCENT || hi - lo < .1)
		return FALSE;
	for (double f = 0; f <= .3; f += .01) {
		for (int k = 0; k < 3; k++)
			out[k] = dark ? accent_rgb[k] + (1 - accent_rgb[k]) * f : accent_rgb[k] * (1 - f);
		double l = luminance(out), ratio = dark ? (l + .05) / (bar + .05) : (bar + .05) / (l + .05);
		if (ratio >= 3.2)
			return TRUE;
	}
	return FALSE;
}

static gboolean draw_mark(GtkWidget *w, cairo_t *cr, gpointer u)
{
	static cairo_surface_t *mask;
	(void)u;
	if (!mask) {
		mask = cairo_image_surface_create(CAIRO_FORMAT_A8, MENU_MARK_W, MENU_MARK_H);
		unsigned char *d = cairo_image_surface_get_data(mask);
		for (int y = 0; y < MENU_MARK_H; y++)
			memcpy(d + y * cairo_image_surface_get_stride(mask), menu_mark[y], MENU_MARK_W);
		cairo_surface_mark_dirty(mask);
	}
	GtkStateFlags state = gtk_widget_get_state_flags(gtk_widget_get_parent(w));
	double c[3];
	if (!(state & GTK_STATE_FLAG_PRELIGHT) && mark_colour(bar_dark, c)) {
		cairo_set_source_rgb(cr, c[0], c[1], c[2]);
	} else {
		GdkRGBA words;
		GtkStyleContext *s = gtk_widget_get_style_context(w);
		gtk_style_context_get_color(s, gtk_style_context_get_state(s), &words);
		gdk_cairo_set_source_rgba(cr, &words);
	}
	cairo_mask_surface(cr, mask, 0, (gtk_widget_get_allocated_height(w) - MENU_MARK_H) / 2);
	return FALSE;
}

/* ---- The desktop is there ----
 *
 * At a login everything else waits for the desktop: the session's other programs (g4-session) and the system's
 * services. Once the wallpaper, the menu bar and the Dock have been drawn for the first time, the window manager runs
 * and the shell has nothing left to do, so that a click is answered at once, it says so in
 * $XDG_RUNTIME_DIR/g4-desktop-up: "drawn 21.34 answers 21.98", both in seconds since the Mac started. g4-session takes
 * an old one away first; a shell that starts again in the same session leaves it as it is. */
static double up_drawn;
static int up_tries;

static char *up_file(void)
{
	const char *dir = g_getenv("XDG_RUNTIME_DIR");      /* (nowhere else: others read it there) */
	return dir && *dir ? g_build_filename(dir, "g4-desktop-up", NULL) : NULL;
}

static gboolean up_say(gpointer u);
static gboolean up_again(gpointer u)
{
	g_idle_add_full(G_PRIORITY_LOW, up_say, u, NULL);
	return FALSE;
}

static gboolean up_say(gpointer u)
{
	/* (no window manager yet: a program's window would have no title bar. Ten seconds, then without.) */
	GdkScreen *screen = gdk_screen_get_default();
	if (!gdk_x11_screen_supports_net_wm_hint(screen, gdk_atom_intern_static_string("_NET_ACTIVE_WINDOW")) && ++up_tries < 100) {
		g_timeout_add(100, up_again, u);
		return FALSE;
	}
	g_autofree char *file = up_file(), *text = NULL;
	char a[G_ASCII_DTOSTR_BUF_SIZE], b[G_ASCII_DTOSTR_BUF_SIZE];
	text = g_strdup_printf("drawn %s answers %s\n", g_ascii_formatd(a, sizeof a, "%.2f", up_drawn),
			       g_ascii_formatd(b, sizeof b, "%.2f", g_get_monotonic_time() / 1e6));
	if (file)
		g_file_set_contents(file, text, -1, NULL);
	return FALSE;
}

/* After the frame both were first drawn in: X has the last of it when it answers. */
static gboolean up_picture(gpointer u)
{
	XSync(dpy, False);
	up_drawn = g_get_monotonic_time() / 1e6;
	return up_again(u);
}

static gboolean up_first_draw(GtkWidget *w, cairo_t *cr, gpointer u)
{
	(void)cr;
	static int left = 2;                /* the menu bar and the Dock */
	g_signal_handlers_disconnect_by_func(w, up_first_draw, u);
	g_autofree char *file = up_file();
	if (--left)
		return FALSE;
	if (file && !g_file_test(file, G_FILE_TEST_EXISTS))
		g_idle_add_full(GDK_PRIORITY_REDRAW + 5, up_picture, NULL, NULL);
	g_idle_add_full(GDK_PRIORITY_REDRAW + 6, sound_first, NULL, NULL);      /* (after the drawing, before "answers") */
	return FALSE;
}

static GtkWidget *panel(const char *role)
{
	GtkWidget *w = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	g_signal_connect(w, "draw", G_CALLBACK(up_first_draw), NULL);
	gtk_window_set_title(GTK_WINDOW(w), role);
	gtk_window_set_role(GTK_WINDOW(w), role);
	gtk_window_set_type_hint(GTK_WINDOW(w), GDK_WINDOW_TYPE_HINT_DOCK);
	/* (Asked to close, as a pager or a script may: no. GTK would destroy it, and the shell go on without.) */
	g_signal_connect(w, "delete-event", G_CALLBACK(gtk_true), NULL);
	gtk_window_set_decorated(GTK_WINDOW(w), FALSE);
	gtk_window_set_accept_focus(GTK_WINDOW(w), FALSE);
	gtk_window_set_skip_taskbar_hint(GTK_WINDOW(w), TRUE);
	gtk_window_set_keep_above(GTK_WINDOW(w), TRUE);
	gtk_window_stick(GTK_WINDOW(w));
	gtk_widget_set_app_paintable(w, TRUE);
	return w;
}

/* ---- G4 Linux 27: notifications, in place of dunst (notify.h) ---- */
#include "notify.h"
/* ---- end of notifications ---- */
#include "camsign.h"

/* ---- G4 Linux 27: screenshots and recording, Search, folders in the Dock ---- */
#include "capture.h"
#include "shortcuts.h"
#include "guidemenu.h"
#include "search.h"
#include "launchpad.h"
#include "keep.h"
#include "stacks.h"
#include "badges.h"
#include "keepawake.h"
#include "powerkey.h"
#include "hotcorners.h"
#include "globalmenu.h"
#include "controlclick.h"
#include "bluetooth.h"
#include "keynav.h"
#include "dockhide.h"
#include "backup.h"
#include "diskcheck.h"

static void make_bar(void)
{
	bar_measure();
	g_signal_connect(gtk_settings_get_default(), "notify::gtk-xft-dpi", G_CALLBACK(on_text_size), NULL);
	bar = panel("menubar");
	gtk_style_context_add_class(gtk_widget_get_style_context(bar), "g4-bar");
	gtk_window_set_default_size(GTK_WINDOW(bar), SW, BAR);
	gtk_widget_set_size_request(bar, SW, BAR);
	g_signal_connect(bar, "draw", G_CALLBACK(on_bar_draw), NULL);
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	gtk_container_add(GTK_CONTAINER(bar), box);

	GtkWidget *left = gtk_menu_bar_new(), *right = gtk_menu_bar_new();
	gtk_box_pack_start(GTK_BOX(box), left, FALSE, FALSE, 4);
	gtk_box_pack_end(GTK_BOX(box), right, FALSE, FALSE, 7);   /* (the last item's drawing has 3 to spare) */

	GtkWidget *g4 = gtk_menu_new();
	g_signal_connect(g4, "show", G_CALLBACK(on_g4_menu), NULL);
	menu_add(g4, _("About"), G_CALLBACK(about), NULL);
	style_menu(g4);
	GtkWidget *logo = bar_item(left, drawing(MENU_MARK_W, G_CALLBACK(draw_mark)), g4);
	gtk_style_context_add_class(gtk_widget_get_style_context(logo), "g4-logo");   /* (the G4 menu's mark) */

	app_label = gtk_label_new("");
	gtk_style_context_add_class(gtk_widget_get_style_context(app_label), "g4-app");
	window_menu = gtk_menu_new();
	GtkWidget *app_menu = gtk_menu_new();
	g_signal_connect(app_menu, "show", G_CALLBACK(on_app_menu), NULL);
	menu_add(app_menu, _("Quit"), NULL, NULL);
	style_menu(app_menu);
	app_item = bar_item(left, app_label, app_menu);
	/* Then the program in front's own menus (globalmenu.h); and G4 Linux's
	 * own beside or instead of them: Programs (only if it's asked for: Launchpad, the Dock
	 * and Applications have them), Go and Window. */
	GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0), *rest = gtk_menu_bar_new();
	gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(box), rest, FALSE, FALSE, 0);
	GtkWidget *programs = bar_item(rest, gtk_label_new(_("Programs")), programs_menu());
	GtkWidget *go = bar_item(rest, gtk_label_new(_("Go")), go_menu());
	g_signal_connect(window_menu, "show", G_CALLBACK(on_window_menu), NULL);
	menu_add(window_menu, _("Minimise"), NULL, NULL);
	style_menu(window_menu);
	GtkWidget *win = bar_item(rest, gtk_label_new(_("Window")), window_menu);
	GtkWidget *help = bar_item(rest, gtk_label_new(_("Help")), gtk_menu_new());
	GtkWidget *mine[4] = {programs, go, win, help};
	for (int i = 0; i < 4; i++) {
		gtk_widget_show_all(mine[i]);             /* (their words shown: then only the items come and go) */
		gtk_widget_set_no_show_all(mine[i], TRUE);
	}
	globalmenu_start(row, programs, go, win, help);

	/* The right-hand side: the extras first (the recording's stop button,
	 * Help, the processor when it's asked for, Backups), then Bluetooth, Wi-Fi, Sound, the battery, the clock,
	 * Search and the notifications. Each drawing is as wide as what it draws and each
	 * item has the same padding (.g4-right), so they're all the same distance apart. */
	gtk_style_context_add_class(gtk_widget_get_style_context(right), "g4-right");
	capture_bar_item(right);              /* (capture.h) */

	GtkWidget *hm = gtk_menu_new();
	g_signal_connect(hm, "show", G_CALLBACK(on_help_menu), NULL);
	menu_add(hm, _("Help Session"), NULL, NULL);
	style_menu(hm);
	help_area = drawing(18, G_CALLBACK(draw_help));
	help_item = bar_item(right, help_area, hm);

	stats_area = drawing(21, G_CALLBACK(draw_stats));   /* the bars; and "35°" where it's known (stats_size) */
	stats_item = bar_item(right, stats_area, NULL);
	g_signal_connect(stats_item, "button-press-event", G_CALLBACK(on_stats), NULL);

	camera_bar_item(right);               /* (camsign.h: only while a program has a camera open) */
	backup_bar_item(right);               /* (backup.h: only while a backup runs or needs looking at) */
	bluetooth_bar_item(right);            /* (bluetooth.h: only on a Mac with Bluetooth) */

	GtkWidget *net = gtk_menu_new();
	g_signal_connect(net, "show", G_CALLBACK(on_wifi_menu), NULL);
	menu_add(net, _("Wi-Fi Networks…"), NULL, NULL);
	style_menu(net);
	wifi_area = drawing(20, G_CALLBACK(draw_wifi));
	wifi_item = bar_item(right, wifi_area, net);

	sound_area = drawing(18, G_CALLBACK(draw_sound));
	sound_item = bar_item(right, sound_area, NULL);
	g_signal_connect(sound_item, "button-press-event", G_CALLBACK(on_sound), NULL);
	gtk_widget_add_events(sound_item, GDK_SCROLL_MASK);
	g_signal_connect(sound_item, "scroll-event", G_CALLBACK(on_sound_scroll), NULL);

	/* Figures all as wide (Inter's tabular ones): the clock and the charge don't move. */
	PangoAttrList *tnum = pango_attr_list_new();
	pango_attr_list_insert(tnum, pango_attr_font_features_new("tnum 1"));

	GtkWidget *b = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
	battery_label = gtk_label_new("");
	gtk_label_set_attributes(GTK_LABEL(battery_label), tnum);
	battery_area = drawing(24, G_CALLBACK(draw_battery));
	gtk_box_pack_start(GTK_BOX(b), battery_label, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(b), battery_area, FALSE, FALSE, 0);
	battery_item = bar_item(right, b, energy_menu());

	clock_label = gtk_label_new("");
	gtk_label_set_attributes(GTK_LABEL(clock_label), tnum);
	pango_attr_list_unref(tnum);
	clock_item = bar_item(right, clock_label, NULL);
	gtk_style_context_add_class(gtk_widget_get_style_context(clock_item), "g4-clock");
	g_signal_connect(clock_item, "button-press-event", G_CALLBACK(on_clock), NULL);
	search_bar_item(right);               /* (search.h) */
	notify_bar_item(right);               /* (notify.h, which starts the service) */
	gtk_widget_show_all(box);
	gtk_widget_set_no_show_all(help_item, TRUE);
	gtk_widget_set_no_show_all(stats_item, TRUE);
	gtk_widget_set_no_show_all(battery_label, TRUE);
	gtk_widget_set_no_show_all(clock_item, TRUE);
	gtk_widget_hide(stats_item);
	read_help();
}

/* ---- Keeping up with the windows ---- */

/* Say where each window's Dock icon is (_NET_WM_ICON_GEOMETRY): minimising pours
 * the window into it (the compositor's Genie). Written only when its slot moves. */
static void place_icons(void)
{
	long dx = MX + dock_bar_x(), dy = MY + dock_bar_y();
	for (guint i = 0; i < items->len; i++) {
		Item *it = items->pdata[i];
		double x, y;
		dock_box(it->x + 5, PAD + 4, ICON - 10, ICON - 10, &x, &y);
		long g[4] = {dx + (long)x, dy + (long)y, ICON - 10, ICON - 10};
		for (guint j = 0; j < it->wins->len; j++) {
			Window w = g_array_index(it->wins, Window, j);
			WinFacts *f = facts_for(w);
			if (!memcmp(f->geom, g, sizeof g))
				continue;   /* (its slot hasn't moved: nothing to tell X) */
			memcpy(f->geom, g, sizeof g);
			gdk_x11_display_error_trap_push(gdk_display_get_default());
			XChangeProperty(dpy, w, atom("_NET_WM_ICON_GEOMETRY"), XA_CARDINAL, 32, PropModeReplace, (unsigned char *)g, 4);
			gdk_x11_display_error_trap_pop_ignored(gdk_display_get_default());
		}
	}
}

static gboolean is_window(GtkWidget *w, Window x)
{
	GdkWindow *g = w ? gtk_widget_get_window(w) : NULL;
	return g && GDK_WINDOW_XID(g) == x;
}

/* One of the shell's own windows: Welcome, About This Mac, Wi-Fi. All have its program, and so the one launcher that
 * runs it, which is Software Update's: only that window is called so, the others are G4 Linux's. */
static gboolean own_window(Window w) { return !g_strcmp0(facts_for(w)->class, "G4 Linux") && !is_window(upd.win, w); }

static void update_windows(void)
{
	unsigned long n, *v = prop(root, "_NET_CLIENT_LIST", &n);
	gm_windows_now((Window *)v, v ? n : 0);   /* (each window's own menus, made ahead: globalmenu.h) */
	facts_keep_only(v, v ? n : 0);
	for (guint i = 0; i < items->len; i++)
		g_array_set_size(((Item *)items->pdata[i])->wins, 0);
	ready_windows_begin();
	for (unsigned long i = 0; v && i < n; i++) {
		WinFacts *f = facts_for(v[i]);
		if (!f->ordinary)
			continue;
		Item *it = item_for(v[i]);
		if (!it)
			it = item_by_launcher(v[i]);
		if (!it) {
			g_autofree char *name = g_strdup(f->name), *class = g_strdup(f->class);
			if (!class)
				continue;
			char **match = g_new0(char *, 2);
			match[0] = g_strdup(class);
			/* The Applications folder's name and icon for this program, then
			 * the theme's picture, then the one the program gives itself. */
			gboolean own = own_window(v[i]);
			Known *k = own ? NULL : known_for(name, class);
			g_autofree char *lower = own ? g_strdup(is_window(dock_prefs, v[i]) ? "g4-settings" : "g4-wifi") : g_ascii_strdown(class, -1);
			const char *from = k && k->icon ? k->icon : lower;
			cairo_surface_t *pic = icon_named(from);
			if (!pic)
				pic = icon_named(from = lower);
			if (!pic)
				from = NULL;
			if (!pic)
				pic = icon_of_window(v[i]);
			if (!pic)
				pic = icon_named("program");
			class[0] = g_ascii_toupper(class[0]);
			it = item_new(k && k->name ? k->name : class, NULL, match, pic, FALSE);
			it->icon_name = g_strdup(from);
			/* (g4-shell's own windows all have one class: none is kept, not Software Update's either) */
			it->launcher = k && strcmp(f->class, "G4 Linux") ? g_strdup(k->path) : NULL;
			/* Before the right-hand end: the folders and the Trash, always last. */
			g_ptr_array_insert(items, (int)right_start(), it);
		}
		g_array_append_val(it->wins, v[i]);
		item_note_bus(it, v[i]);
		ready_window(f->bus);
		it->hop = MIN(it->hop, 13);     /* (its window is up: this hop is the last) */
	}
	ready_windows_end();
	if (v)
		XFree(v);
	for (guint i = items->len; i-- > 0;) {
		Item *it = items->pdata[i];
		if (!it->pinned && !item_running(it))
			g_ptr_array_remove_index(items, i);
	}
	layout_dock();
	place_icons();
}

static void update_active(void)
{
	Window a = active_window();
	if (a && !still_open(a))
		a = None;
	if ((!a || facts_for(a)->dock) && last_active && still_open(last_active) && gtk_grab_get_current())
		return;              /* only a menu: the same program is still in front */
	if (a && !facts_for(a)->dock) {
		last_active = a;
		Item *it = item_for(a);
		g_autofree char *rname = NULL, *class = NULL;
		const char *name = it ? it->name : NULL;
		if (!name) {
			class = g_strdup(facts_for(a)->class);
			Known *k = own_window(a) ? NULL : known_for(facts_for(a)->name, class);
			if (k && k->name)
				name = k->name;
			else if (class && class[0])
				class[0] = g_ascii_toupper(class[0]);
			if (!name)
				name = class ? class : _("Program");
		}
		gtk_label_set_text(GTK_LABEL(app_label), _(name));
		gtk_widget_show(app_item);
		gm_front(a);
		cc_front(a);
		dockhide_front(a);
		hotcorners_front(a);
	} else {
		/* Nothing in front: only the G4 menu. */
		last_active = None;
		gtk_widget_hide(app_item);
		gm_front(None);
		cc_front(None);
		dockhide_front(None);
		hotcorners_front(None);
	}
}

static gboolean list_changed;     /* (_NET_CLIENT_LIST changed since the last look) */

static gboolean later(gpointer u)
{
	gboolean *waiting = u;
	*waiting = FALSE;
	/* only when windows came or went: a desktop switch or a click changes only which is
	 * in front, and the Dock's windows are as they were */
	if (list_changed) {
		list_changed = FALSE;
		dockhide_raise();
		update_windows();
	}
	update_active();
	hotcorners_stack();
	return FALSE;
}

/* A string another g4-shell left on the root window, taken off it. */
static char *take_root_string(Atom a)
{
	Atom type;
	int format;
	unsigned long n, left;
	unsigned char *data = NULL;
	char *s = NULL;
	if (XGetWindowProperty(dpy, root, a, 0, 4096, True, XA_STRING, &type, &format, &n, &left, &data) == Success && data && n)
		s = g_strndup((char *)data, n);
	if (data)
		XFree(data);
	return s;
}

/* Light or Dark, or the accent, changed (System Settings, or Auto at sunset or sunrise): what the shell
 * draws itself, again. (Its GTK parts have followed already.) */
static char icons_tint[sizeof look_tint];   /* the accent the pictures shown were loaded in, and whether the apps were */
static gboolean icons_apps;

/* The Dock's folders again, and what Stacks and Search keep of the icon theme: when it changes. */
static void on_icon_theme(void)
{
	type_icons_forget();
	if (sr.icons)
		g_hash_table_remove_all(sr.icons);
	for (guint i = 0; items && i < items->len; i++) {
		Item *it = items->pdata[i];
		if (it->stack)
			stack_compose(it->stack);
	}
}

/* Another accent, or tinted apps on or off: the Dock's pictures and Launchpad's, loaded again (only then). */
static void repaint_icons(void)
{
	if (!strcmp(icons_tint, look_tint) && icons_apps == look_apps)
		return;
	/* (between two accents, with the apps in their own colours, only Files and Applications differ) */
	gboolean all = icons_apps || look_apps || !*icons_tint || !*look_tint;
	g_strlcpy(icons_tint, look_tint, sizeof icons_tint);
	icons_apps = look_apps;
	trash_shown = -1;
	for (guint i = 0; items && i < items->len; i++) {
		Item *it = items->pdata[i];
		gboolean ours = it->icon_name && !it->stack && !it->trash &&
				(all || !strcmp(it->icon_name, "files") || !strcmp(it->icon_name, "g4-files") ||
				 !strcmp(it->icon_name, "applications"));
		cairo_surface_t *pic = ours ? icon_named(it->icon_name) : NULL;
		if (ours && !pic && all)          /* (no plain one: not the last accent's, left behind) */
			pic = icon_named("program");
		if (pic) {
			if (it->icon)
				cairo_surface_destroy(it->icon);
			it->icon = pic;
		}
	}
	update_trash();
	on_icon_theme();
	lp_pictures_forget();
	if (dock)
		gtk_widget_queue_draw(dock);
}

static void look_changed(void)
{
	if (!read_look())
		return;
	paint_bar_glass();
	if (dock_w)
		paint_dock_glass();
	repaint_icons();
	for (GList *l = gtk_window_list_toplevels(); l; l = g_list_delete_link(l, l))
		gtk_widget_queue_draw(l->data);
}

/* ---- The screen changing size ----
 *
 * A game going full screen changes the screen's size (Chromium B.S.U.: 800x600) and
 * changes it back when it quits; so do a projector and Displays. The root window says
 * so (ConfigureNotify: its size taken from that, as Xlib's DisplayWidth keeps the old
 * one), and 300 ms after the last change (SDL makes two in quick succession) everything
 * that was made for the old size is made again: the wallpaper and the root window's
 * picture, the menu bar's and the Dock's glass, the menu bar's width, the Dock centred at
 * the bottom, both their struts, the windows' minimise targets, the Hot Corners' windows
 * and the banners on screen. What was open over the old screen is put away: Launchpad
 * (its kept pictures let go), Search, a folder from the Dock, the screenshot toolbar; a
 * recording stops and is saved (ffmpeg can't capture more than the screen). g4-wm puts
 * the windows back itself. */
static int screen_w_new, screen_h_new;
static guint screen_timer;

/* Where RandR's primary output is, if one is said and lit. (Asked of X each time: GDK's
 * own idea of the primary monitor didn't follow a change of it, only of the layout.) */
static gboolean primary_place(GdkRectangle *g)
{
	int ev, er;
	if (!XRRQueryExtension(dpy, &ev, &er))
		return FALSE;
	RROutput p = XRRGetOutputPrimary(dpy, root);
	XRRScreenResources *res = p ? XRRGetScreenResourcesCurrent(dpy, root) : NULL;
	gboolean ok = FALSE;
	if (res) {
		XRROutputInfo *o = XRRGetOutputInfo(dpy, res, p);
		XRRCrtcInfo *c = o && o->crtc ? XRRGetCrtcInfo(dpy, res, o->crtc) : NULL;
		if (c && c->width && c->height) {
			*g = (GdkRectangle){c->x, c->y, (int)c->width, (int)c->height};
			ok = TRUE;
		}
		if (c)
			XRRFreeCrtcInfo(c);
		if (o)
			XRRFreeOutputInfo(o);
		XRRFreeScreenResources(res);
	}
	return ok;
}

/* Which display is the main one, and the whole screen's size (RW x RH: as the root
 * window last said, Xlib's DisplayWidth keeping the old one). */
static void main_display(int rw, int rh)
{
	RW = rw;
	RH = rh;
	GdkRectangle g = {0, 0, rw, rh};
	if (!primary_place(&g)) {
		GdkMonitor *m = gdk_display_get_monitor_at_point(gdk_display_get_default(), 0, 0);
		if (m)
			gdk_monitor_get_geometry(m, &g);
	}
	/* (A display outside the screen, as monitors are being rearranged: the screen.) */
	if (g.width <= 0 || g.height <= 0 || g.x < 0 || g.y < 0 || g.x + g.width > rw || g.y + g.height > rh)
		g = (GdkRectangle){0, 0, rw, rh};
	MX = g.x;
	MY = g.y;
	SW = g.width;
	SH = g.height;
}

static void bar_place(void)
{
	gtk_widget_set_size_request(bar, SW, BAR);
	gtk_window_resize(GTK_WINDOW(bar), SW, BAR);
	gtk_window_move(GTK_WINDOW(bar), MX, MY);
	if (gtk_widget_get_realized(bar))
		gdk_window_move_resize(gtk_widget_get_window(bar), MX, MY, SW, BAR);
	reserve(bar, 0, 0, BAR, 0);
}

/* Settings > Accessibility > Text size raises the dots an inch that text is drawn for: the bar grows with its
 * words. TRUE if it changed. */
static gboolean bar_measure(void)
{
	int dpi = -1, was = bar_h;
	g_object_get(gtk_settings_get_default(), "gtk-xft-dpi", &dpi, NULL);
	bar_h = dpi > 0 ? CLAMP((int)lround(22 * dpi / (96.0 * 1024)), 22, 44) : 22;
	return bar_h != was;
}

static void on_text_size(GObject *o, GParamSpec *p, gpointer u)
{
	(void)o; (void)p; (void)u;
	if (!bar || !bar_measure())
		return;
	paint_bar_glass();
	bar_place();
	if (dock_side != SIDE_BOTTOM)
		layout_dock();                  /* (it begins below the menu bar) */
	place_icons();
	note_place();
	gtk_widget_queue_draw(bar);
}

static gboolean screen_settled(gpointer u)
{
	(void)u;
	screen_timer = 0;
	int ox = MX, oy = MY, ow = SW, oh = SH, orw = RW, orh = RH;
	main_display(screen_w_new, screen_h_new);
	if (ox == MX && oy == MY && ow == SW && oh == SH && orw == RW && orh == RH)
		return G_SOURCE_REMOVE;
	if (hardware_test)
		g_printerr("screen: main display %dx%d+%d+%d -> %dx%d+%d+%d, the screen %dx%d\n", ow, oh, ox, oy, SW, SH, MX, MY, RW, RH);
	/* Put away what was open over the old size. */
	gboolean home = SW == screen_home_w && SH == screen_home_h;
	launchpad_screen_changed(home);
	sr_close();
	sp_close();
	pick_close();
	tb_close();
	if (rec.on)
		rec_stop();
	/* The wallpaper cut to the new size, the root window's picture, both lots of glass. */
	if (wall_file)
		set_wallpaper(wall_file, FALSE);
	/* The menu bar, the screen's width again; the Dock centred at its foot; their struts. */
	dockhide_settle();
	gboolean another = dock_hides_here();
	bar_place();
	layout_dock();
	gtk_widget_set_size_request(dock, dock_win_w(), dock_win_h());
	gtk_window_resize(GTK_WINDOW(dock), dock_win_w(), dock_win_h());
	gtk_window_move(GTK_WINDOW(dock), dock_win_x(), dock_win_y());
	if (gtk_widget_get_realized(dock))
		gdk_window_move_resize(gtk_widget_get_window(dock), dock_win_x(), dock_win_y(), dock_win_w(), dock_win_h());
	shape_dock();
	dock_reserve();
	place_icons();
	hotcorners_moved();
	dockhide_moved();
	if (another)
		dockhide_setting();
	note_place();
	gtk_widget_queue_draw(bar);
	gtk_widget_queue_draw(dock);
	XFlush(dpy);
	return G_SOURCE_REMOVE;
}

static void screen_resized(int w, int h)
{
	if (w <= 0 || h <= 0)
		return;
	screen_w_new = w;
	screen_h_new = h;
	if (screen_timer)
		g_source_remove(screen_timer);
	screen_timer = g_timeout_add(300, screen_settled, NULL);
}

/* The displays rearranged, or another made the main one, with the screen the same size. */
static void on_monitors_changed(GdkScreen *s, gpointer u)
{
	(void)s; (void)u;
	screen_resized(screen_w_new, screen_h_new);
}

static GdkFilterReturn on_root_event(GdkXEvent *x, GdkEvent *e, gpointer u)
{
	(void)e; (void)u;
	XEvent *ev = (XEvent *)x;
	static gboolean waiting;
	if (powerkey_event(ev))
		return GDK_FILTER_REMOVE;
	if (ev->type == KeyPress && ev->xkey.keycode &&
	    (ev->xkey.keycode == key_up || ev->xkey.keycode == key_down || ev->xkey.keycode == key_mute)) {
		volume_key(ev->xkey.keycode);
		return GDK_FILTER_REMOVE;
	}
	if (ev->type == KeyPress && ev->xkey.keycode &&
	    (ev->xkey.keycode == key_brighter || ev->xkey.keycode == key_dimmer)) {
		brightness_key();
		return GDK_FILTER_REMOVE;
	}
	/* Command-Shift-3, 4 and 5, Command-Space, Command-Control-Escape (capture.h). */
	if (ev->type == KeyPress && desktop_key(&ev->xkey))
		return GDK_FILTER_REMOVE;
	if (ev->type == KeyRelease)
		desktop_key_up(&ev->xkey);       /* (so a held key's repeats aren't taken as presses) */

	/* (Another display made the main one: RandR says so, the screen the same size.) */
	static int rr_base = -1;
	if (rr_base == -1) {
		int er;
		if (!XRRQueryExtension(dpy, &rr_base, &er))
			rr_base = -2;
	}
	if (rr_base >= 0 && ev->type == rr_base + RRScreenChangeNotify)
		screen_resized(((XRRScreenChangeNotifyEvent *)ev)->width, ((XRRScreenChangeNotifyEvent *)ev)->height);
	if (ev->type == ConfigureNotify && ev->xconfigure.window == root && ev->xconfigure.send_event == False)
		screen_resized(ev->xconfigure.width, ev->xconfigure.height);
	if (ev->type == PropertyNotify && ev->xproperty.state == PropertyNewValue) {
		if (ev->xproperty.atom == atom("_G4_APPEARANCE"))
			look_changed();
		else if (ev->xproperty.atom == atom("_G4_WALLPAPER")) {
			g_autofree char *file = take_root_string(ev->xproperty.atom);
			if (file && g_file_test(file, G_FILE_TEST_IS_REGULAR))
				set_wallpaper(file, TRUE);
		} else if (ev->xproperty.atom == atom("_G4_OPEN")) {
			g_autofree char *what = take_root_string(ev->xproperty.atom);
			if (!g_strcmp0(what, "update"))
				software_update(NULL, NULL);
			else if (!g_strcmp0(what, "about"))
				about(NULL, NULL);
			else if (!g_strcmp0(what, "wallpaper"))
				wallpapers(NULL, NULL);
			else if (!g_strcmp0(what, "activity")) {
				/* The processor's window, when its item is in the menu bar; else Activity Monitor. */
				if (stats_item && gtk_widget_get_visible(stats_item))
					on_stats(stats_item, NULL, NULL);
				else
					run("g4-activity");
			}
			else if (!g_strcmp0(what, "search"))
				search_toggle();
			else if (!g_strcmp0(what, "screenshot"))
				tb_open();
			else if (!g_strcmp0(what, "record"))
				tb_open_recording();      /* (Videos' New Screen Recording) */
			else if (!g_strcmp0(what, "launchpad"))
				launchpad_toggle();
			else if (!g_strcmp0(what, "wifi"))
				on_wifi_settings(NULL, NULL);
			else if (!g_strcmp0(what, "dock")) {
				/* System Settings changed the Dock's size, its magnification or its place, or whether it hides. */
				dockhide_settle();
				load_dock_size();
				dock_hides_here();
				if (mag_px && mag_px <= icon_want) mag_px = MIN(icon_want + 16, ICON_SRC);
				layout_dock();
				dock_reserve();
				place_icons();
				dockhide_setting();
			} else if (!g_strcmp0(what, "ready")) {
				/* ... whether the Dock's programs are kept ready (ready.h). */
				ready_setting();
			} else if (!g_strcmp0(what, "clock")) {
				/* System Settings changed the clock's options or the time zone. */
				load_clock();
				clock_update();
			} else if (!g_strcmp0(what, "menubar")) {
				/* ... the battery's or the processor's item. */
				load_menubar();
			} else if (!g_strcmp0(what, "shortcuts")) {
				/* ... the keyboard shortcuts (shortcuts.h). */
				shortcuts_changed();
			} else if (!g_strcmp0(what, "hotcorners")) {
				/* ... the Hot Corners (hotcorners.h). */
				hotcorners_load();
			}
		}
	}
	if (ev->type == PropertyNotify && ev->xproperty.atom == atom("_NET_CLIENT_LIST"))
		list_changed = TRUE;
	if (ev->type == PropertyNotify && !waiting
	    && (ev->xproperty.atom == atom("_NET_CLIENT_LIST") || ev->xproperty.atom == atom("_NET_ACTIVE_WINDOW"))) {
		waiting = TRUE;
		g_timeout_add(60, later, &waiting);
	}
	if (ev->type == PropertyNotify)
		kn_root_says(ev->xproperty.atom);
	if (ev->type == PropertyNotify && ev->xproperty.atom == atom("_G4_ACCESS"))
		motion_said = -1;
	/* The program in front: its name and menus at once (they're made already). */
	if (ev->type == PropertyNotify && ev->xproperty.atom == atom("_NET_ACTIVE_WINDOW"))
		update_active();
	return GDK_FILTER_CONTINUE;
}

/* A new keyboard layout (MappingNotify, which names no window, so this filter is
 * GDK's global one): the keys' codes may have moved, so take them again. */
static GdkFilterReturn on_any_event(GdkXEvent *x, GdkEvent *e, gpointer u)
{
	(void)e; (void)u;
	XEvent *ev = (XEvent *)x;
	powerkey_woke(ev);
	if (ev->type == PropertyNotify)
		cc_property(&ev->xproperty);
	if (ev->type == MappingNotify && ev->xmapping.request != MappingPointer) {
		XRefreshKeyboardMapping(&ev->xmapping);
		XUngrabKey(dpy, AnyKey, AnyModifier, root);
		grab_volume_keys();
		powerkey_grab();
		grab_desktop_keys();
	}
	return GDK_FILTER_CONTINUE;
}

/* A wallpaper's old name, kept as a link to the picture beside it (split-apple.jpg, now
 * tokangawha.jpg): the picture itself, the one the Wallpaper window lists and marks. */
static char *real_wallpaper(const char *file)
{
	if (g_file_test(file, G_FILE_TEST_IS_SYMLINK)) {
		g_autofree char *to = g_file_read_link(file, NULL);
		if (to && !strchr(to, '/')) {
			g_autofree char *dir = g_path_get_dirname(file);
			return g_build_filename(dir, to, NULL);
		}
	}
	return g_strdup(file);
}

static void set_wallpaper(const char *file, gboolean remember)
{
	cairo_surface_t *s = picture(file);
	if (!s)
		return;
	if (wall)
		cairo_surface_destroy(wall);
	wall = s;
	char *copy = real_wallpaper(file);
	g_free(wall_file);
	wall_file = copy;
	put_on_root();
	paint_bar_glass();
	gtk_widget_queue_draw(bar);
	if (dock_w) {
		paint_dock_glass();
		shape_dock();
		gtk_widget_queue_draw(dock);
	}
	if (remember) {
		g_autofree char *f = settings_file("wallpaper"), *dir = g_path_get_dirname(f);
		g_mkdir_with_parents(dir, 0755);
		g_file_set_contents(f, file, -1, NULL);
	}
}

static void make_dock(void)
{
	load_dock_size();
	dock_hides_here();
	items = g_ptr_array_new_with_free_func((GDestroyNotify)item_free);
	g_autoptr(GKeyFile) k = settings("dock.conf");
	g_auto(GStrv) groups = g_key_file_get_groups(k, NULL);
	for (char **g = groups; g && *g; g++) {
		g_autofree char *icon = g_key_file_get_string(k, *g, "Icon", NULL);
		g_autofree char *cmd = g_key_file_get_string(k, *g, "Exec", NULL);
		g_autofree char *folder = g_key_file_get_string(k, *g, "Folder", NULL);
		g_autofree char *launcher = g_key_file_get_string(k, *g, "Launcher", NULL);
		if (launcher_gone(launcher, cmd))
			continue;                    /* (its program was removed from this Mac: keep.h) */
		cairo_surface_t *pic = icon && !folder ? icon_named(icon) : NULL;
		if (!pic && !g_strcmp0(icon, "launchpad"))
			pic = launchpad_icon();      /* (drawn here when the icon set hasn't one) */
		if (!pic && !folder)
			pic = icon_named("program");
		Item *it = item_new(*g, folder ? NULL : cmd, g_key_file_get_string_list(k, *g, "Match", NULL, NULL), pic, TRUE);
		it->icon_name = g_strdup(icon);
		it->launcher = g_steal_pointer(&launcher);
		it->trash = !g_strcmp0(icon, "trash");
		if (it->trash)
			trash_shown = FALSE;         /* (this picture: update_trash has another only if it's full) */
		g_ptr_array_add(items, it);
		if (folder) {
			/* A folder in the Dock (stacks.h). */
			g_autofree char *sort = g_key_file_get_string(k, *g, "Sort", NULL);
			g_autofree char *disp = g_key_file_get_string(k, *g, "Display", NULL);
			g_autofree char *view = g_key_file_get_string(k, *g, "View", NULL);
			stack_new(it, folder, sort, disp, view);
		}
	}

	dock = panel("dock");
	/* An alpha channel, for drawing see-through when a compositor runs. */
	GdkVisual *rgba = gdk_screen_get_rgba_visual(gtk_widget_get_screen(dock));
	if (rgba) {
		gtk_widget_set_visual(dock, rgba);
		dock_rgba = TRUE;
	}
	g_signal_connect(gtk_widget_get_screen(dock), "composited-changed", G_CALLBACK(on_composited_changed), NULL);
	gtk_widget_add_events(dock, GDK_POINTER_MOTION_MASK | GDK_ENTER_NOTIFY_MASK | GDK_LEAVE_NOTIFY_MASK | GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK);
	g_signal_connect(dock, "draw", G_CALLBACK(on_dock_draw), NULL);
	g_signal_connect(dock, "motion-notify-event", G_CALLBACK(on_dock_motion), NULL);
	g_signal_connect(dock, "enter-notify-event", G_CALLBACK(on_dock_enter), NULL);
	g_signal_connect(dock, "leave-notify-event", G_CALLBACK(on_dock_leave), NULL);
	keynav_start();
	g_signal_connect(dock, "button-press-event", G_CALLBACK(on_dock_press), NULL);
	g_signal_connect(dock, "button-release-event", G_CALLBACK(on_dock_release), NULL);
	stacks_accept_drops();
	badges_start();                   /* counts on the icons (badges.h) */
	keepawake_start();                /* the screen stays on during a film (keepawake.h) */
	powerkey_start();                 /* the power key asks first (powerkey.h) */
	launchpad_warm_later();           /* Launchpad's pictures made ahead, once (launchpad.h) */

}

/* The G4 theme's colour names (g4_text, g4_accent...), for when another GTK theme is in use: the theme's own
 * colors-light.css at the lowest priority, so when G4 is the theme its colours (Light or Dark) always win. */
static void g4_colour_fallback(void)
{
	for (const char *const *d = g_get_system_data_dirs(); *d; d++) {
		char *f = g_build_filename(*d, "themes", "G4", "gtk-3.0", "colors-light.css", NULL);
		gboolean have = g_file_test(f, G_FILE_TEST_EXISTS);
		if (have) {
			GtkCssProvider *p = gtk_css_provider_new();
			if (gtk_css_provider_load_from_path(p, f, NULL))
				gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(p),
									  GTK_STYLE_PROVIDER_PRIORITY_FALLBACK);
			g_object_unref(p);
		}
		g_free(f);
		if (have)
			return;
	}
}

/* (in the theme's colour names, g4_*, so Light and Dark and the accent follow; the bar's words follow its glass) */
static const char *CSS =
	"* { -gtk-icon-shadow: none; }"
	".g4-bar menubar { background: transparent; border: none; box-shadow: none; padding: 0; margin: 0; }"
	/* The menu bar's words: Inter at 13.5 px, regular (the program's name bold), black or
	 * white at 85%. (Its capitals are tall for its size: "Window" is 51 px wide, measured.)
	 * The open title in the accent colour, square. */
	".g4-bar menubar > menuitem { padding: 0 9px; margin: 0; min-height: 22px; border: none; border-radius: 0;"
	"  color: rgba(0,0,0,.85); font-family: Inter; font-size: 10.125pt; font-weight: 400;"
	"  text-shadow: none; background: none; box-shadow: none; }"
	".g4-bar menubar > menuitem:hover { background: @g4_accent; color: @g4_on_accent; }"
	".g4-bar.dark menubar > menuitem { color: rgba(255,255,255,.85); }"
	".g4-bar.dark menubar > menuitem:hover { background: @g4_accent; color: @g4_on_accent; }"
	".g4-bar .g4-app { font-weight: 700; }"
	".g4-bar menubar > menuitem.g4-logo { padding: 0 9px 0 16px; }"
	".g4-bar menubar.g4-right > menuitem { padding: 0 8px; }"
	".g4-bar menubar.g4-right > menuitem.g4-clock { padding-right: 7px; }"   /* (the last letter's own space) */
	"menu { background: @g4_menu; border: 1px solid @g4_menu_border; border-radius: 7px; padding: 5px; margin: 0; }"
	/* (Frosted glass while the compositor draws it: g4glass.h gives the menu's window .g4-glass.) */
	"window.g4-glass.popup menu { background: @g4_menu_glass; border-color: @g4_menu_glass_border; }"
	"menu menuitem { color: @g4_text; font-family: Inter; font-size: 9.75pt; font-weight: 400; padding: 3px 11px;"
	"  min-height: 17px; border-radius: 5px; text-shadow: none; }"
	"menu menuitem:hover { background: @g4_accent; color: @g4_on_accent; }"
	"menu menuitem:disabled { color: @g4_text_disabled; }"
	"menu menuitem .g4-keys, menu menuitem accelerator { color: @g4_text_disabled; }"
	"menu menuitem:hover .g4-keys, menu menuitem:hover accelerator { color: alpha(@g4_on_accent,.75); }"
	"menu separator { background: @g4_separator; min-height: 1px; margin: 5px 11px; }"
	"menu menuitem check, menu menuitem radio { color: inherit; background: none; border: none; box-shadow: none; min-width: 13px; min-height: 13px; margin-right: 5px; }"
	/* the one chosen of several (the front window, View's choices) with a tick, not a dot */
	"menu menuitem radio:checked { -gtk-icon-source: -gtk-recolor(url('resource:///org/gtk/libgtk/theme/Adwaita/assets/check-symbolic.svg')); }"
	".g4-pop { background: @g4_menu; border: 1px solid @g4_menu_border; border-radius: 9px; }"
	".g4-pop calendar { background: @g4_menu; color: @g4_text; border: none; font-family: Inter; font-size: 9.75pt; padding: 8px; }"
	".g4-pop calendar.header { border: none; font-weight: 600; background: none; }"
	".g4-pop calendar:selected { background: @g4_accent; color: @g4_on_accent; border-radius: 6px; }"
	".g4-pop label { color: @g4_text; font-family: Inter; font-size: 9.75pt; }"
	".g4-pop .g4-app { font-weight: 600; }"
	".g4-pop .g4-stat { color: @g4_text_secondary; font-size: 9pt; }"
	".g4-about { background: @g4_window; color: @g4_text; font-family: Inter; }"
	".g4-about .g4-key { color: @g4_text_secondary; }"
	".g4-about .g4-update-title { font-size: 11.25pt; font-weight: 600; }"
	".g4-walls scrolledwindow, .g4-walls viewport, .g4-walls flowbox { background: @g4_content; border: none; }"
	".g4-walls flowbox { padding: 8px; }"
	".g4-walls flowboxchild { padding: 6px 7px 5px; border-radius: 9px; }"
	".g4-walls .g4-foot { padding: 9px 14px; border-top: 1px solid @g4_separator; background: @g4_window; }"
	".g4-walls .g4-foot label { font-family: Inter; font-size: 9.75pt; color: @g4_text_secondary; }"
	".g4-walls flowboxchild label { font-family: Inter; font-size: 9.75pt; color: @g4_text; }"
	".g4-walls flowboxchild:hover { background: @g4_hover; }"
	".g4-walls flowboxchild:selected { background: @g4_accent; }"
	".g4-walls flowboxchild:selected label { color: @g4_on_accent; }"
	/* Search's field: big, light, on the window's own glass. */
	".g4-search entry { background: transparent; border: none; box-shadow: none; outline: none; padding: 0;"
	"  min-height: 0; font-family: Inter; font-size: 16.5pt; font-weight: 300; color: @g4_text; caret-color: @g4_text; }"
	".g4-search entry image { color: @g4_text_secondary; }"
	".g4-search entry selection { background: @g4_highlight; color: @g4_text; }";

/* SIGHUP: start again in place (the same process, so the session doesn't count it as
 * a crash), reading icons, fonts and settings afresh: what the Mac Look sends after
 * installing or removing itself. */
static char **self_argv;
static gboolean on_reload(gpointer u)
{
	(void)u;
	/* Not while Software Update runs: the new g4-shell would not hear it, and the
	 * update, its pipe closed, would stop part-way (as the Mac Look's own install,
	 * inside an update, once made it). */
	if (upd.running) {
		reload_pending = TRUE;
		return G_SOURCE_CONTINUE;
	}
	/* By its real path, so it keeps its name (g4-shell): through /proc/self/exe it
	 * would be called "exe". */
	g_autofree char *self = g_file_read_link("/proc/self/exe", NULL);
	/* Once an update has put a new g4-shell in its place, the link names the old
	 * file "/usr/bin/g4-shell (deleted)": the new one is at the path without it. */
	if (self && g_str_has_suffix(self, " (deleted)"))
		self[strlen(self) - strlen(" (deleted)")] = 0;
	ready_reload();
	if (self)
		execv(self, self_argv);
	return G_SOURCE_CONTINUE;      /* (only if exec failed: carry on as before) */
}
static gboolean reload_idle(gpointer u)
{
	on_reload(u);
	return G_SOURCE_REMOVE;
}

int main(int argc, char **argv)
{
	self_argv = argv;
	g4_tr_init();
	/* After a reload, what the shell before it started and that has since ended. */
	while (waitpid(-1, NULL, WNOHANG) > 0)
		;
	gdk_set_allowed_backends("x11");
	if (argc > 2 && (!strcmp(argv[1], "--wallpaper") || !strcmp(argv[1], "--open"))) {
		/* Ask the one that is running, through a property of the root window. */
		gtk_init(&argc, &argv);
		Display *d = GDK_DISPLAY_XDISPLAY(gdk_display_get_default());
		gboolean wp = !strcmp(argv[1], "--wallpaper");
		g_autofree char *value = wp ? g_canonicalize_filename(argv[2], NULL) : g_strdup(argv[2]);
		XChangeProperty(d, DefaultRootWindow(d), XInternAtom(d, wp ? "_G4_WALLPAPER" : "_G4_OPEN", False), XA_STRING, 8,
				PropModeReplace, (unsigned char *)value, strlen(value));
		XSync(d, False);                 /* (not only sent: with this program gone at once, X lost some unread) */
		return 0;
	}
	gtk_init(&argc, &argv);
	gdk_set_program_class("G4 Linux");
	g4_glass_attach(NULL, NULL);    /* (the menus: the menu bar's, the Dock's, the status items') */
	g_unix_signal_add(SIGHUP, on_reload, NULL);
	hardware_test = g_getenv("G4_SHELL_TEST") != NULL;
	{
		g_autofree char *cmdline = NULL;
		g_auto(GStrv) words = NULL;
		if (g_file_get_contents("/proc/cmdline", &cmdline, NULL, NULL))
			words = g_strsplit_set(g_strstrip(cmdline), " \t\n", -1);
		for (char **w = words; w && *w && !live; w++)
			live = !strcmp(*w, "g4linux.live") || g_str_has_prefix(*w, "g4linux.live=");
		live = live || g_getenv("G4_LIVE");
	}
	find_machine();
	if (argc > 1 && !strcmp(argv[1], "--about")) {
		GtkCssProvider *p = gtk_css_provider_new();
		gtk_css_provider_load_from_data(p, CSS, -1, NULL);
		gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(p), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
		about(NULL, NULL);
		gtk_main();
		return 0;
	}
	GdkScreen *screen = gdk_screen_get_default();
	dpy = GDK_DISPLAY_XDISPLAY(gdk_display_get_default());
	root = DefaultRootWindow(dpy);
	read_look();                          /* (Light or Dark, before anything is drawn) */
	g_strlcpy(icons_tint, look_tint, sizeof icons_tint);
	icons_apps = look_apps;
	screen_w_new = gdk_window_get_width(gdk_screen_get_root_window(screen));
	screen_h_new = gdk_window_get_height(gdk_screen_get_root_window(screen));
	main_display(screen_w_new, screen_h_new);
	screen_home_w = SW, screen_home_h = SH;

	g4_colour_fallback();
	GtkCssProvider *css = gtk_css_provider_new();
	gtk_css_provider_load_from_data(css, CSS, -1, NULL);
	gtk_style_context_add_provider_for_screen(screen, GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);

	make_bar();
	make_dock();
	g_signal_connect(gtk_icon_theme_get_default(), "changed", G_CALLBACK(on_icon_theme), NULL);

	/* The chosen wallpaper, or the first one. */
	g_autofree char *f = settings_file("wallpaper"), *chosen = NULL;
	if (g_file_get_contents(f, &chosen, NULL, NULL))
		g_strstrip(chosen);
	set_wallpaper(chosen && g_file_test(chosen, G_FILE_TEST_EXISTS) ? chosen : default_wallpaper(), FALSE);
	if (!bar_glass)
		paint_bar_glass();

	gtk_widget_realize(bar);
	reserve(bar, 0, 0, BAR, 0);
	gtk_window_move(GTK_WINDOW(bar), MX, MY);
	gtk_widget_show(bar);

	gtk_widget_realize(dock);
	dock_reserve();
	dock_w = 0;
	update_windows();
	dockhide_begin();
	gtk_widget_show(dock);
	gdk_window_move(gtk_widget_get_window(dock), dock_win_x(), dock_win_y());
	shape_dock();

	GdkWindow *rw = gdk_screen_get_root_window(screen);
	gdk_window_set_events(rw, gdk_window_get_events(rw) | GDK_PROPERTY_CHANGE_MASK | GDK_STRUCTURE_MASK);
	gdk_window_add_filter(rw, on_root_event, NULL);
	g_signal_connect(screen, "monitors-changed", G_CALLBACK(on_monitors_changed), NULL);
	gdk_window_add_filter(NULL, on_any_event, NULL);
	grab_volume_keys();
	grab_desktop_keys();
	update_active();
	load_clock();
	load_menubar();                       /* (and the processor's sampling, if it's shown) */
	hotcorners_load();                    /* (none: no windows) */
	ready_begin();                        /* the Dock's programs started ahead of time, if that's on (ready.h) */
	tick(NULL);
	g_timeout_add_seconds(5, tick, NULL);
	g_timeout_add_seconds(g_getenv("G4_DISK_ERRORS") ? 2 : 20, disk_look, NULL);       /* (diskcheck.h) */
	g_timeout_add_seconds(2, trust_applications, GINT_TO_POINTER(0));
	g_timeout_add(1500, welcome_once, NULL);
	wifi_start();
	/* Software Update: look two minutes in, then every six hours (not from the disc). */
	if (!live) {
		g_timeout_add_seconds(120, check_updates_once, NULL);
		g_timeout_add_seconds(6 * 3600, check_updates, NULL);
	}
	gtk_main();
	return 0;
}
