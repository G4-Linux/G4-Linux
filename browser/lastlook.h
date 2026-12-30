/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * lastlook.h: a page as it was, while it loads. (A part of g4-browser.c.)
 *
 * A heavy page takes a G4 seconds until there's something to read. So the Browser keeps a picture of what each page looked like,
 * and the next time the page is opened the picture is there at once, drawn by the Browser itself in the page's place, until the page
 * has something to show. A line at the top says from when it is. Its links work; nothing else does, and nothing can be typed in.
 *
 * KEEPING. LOOK_AFTER seconds after a page has loaded, once nobody has scrolled, clicked or typed for a moment and the page itself
 * has nothing more to do (many are still building themselves up when they say that they've loaded): what WebKit has drawn for the
 * window is copied from there (the page paints nothing for it), with its place on the page, and a question to the page gives where
 * its links are. A thread at the lowest priority packs it and writes it. Never kept: a page with a password field, or a field for a
 * card's number; one whose server says "no-store"; the answer to a sent form, or where that leads; one that somebody has typed
 * into; one in a private window (the Browser has none yet); one with its scripts off (nobody can ask it then); whatever isn't http
 * or https. If a page isn't to be kept any more, what there was of it goes. ~/.cache/g4-browser/looks, for its owner alone,
 * LOOKS_MOST bytes in all, the longest unused go first. An address that led to another one is kept as that, so that a typed one
 * finds its picture too. "Clear history" and "Clear cookies and website data" take them along, and so does switching this off.
 *
 * SHOWING. The picture must fit: the same width, zoom, and Light or Dark. It's painted once. While it's shown WebKit's own drawing
 * is left out, and the page gets no clicks and no keys. Once the page has drawn the whole window, and then whenever it has drawn a
 * good part of it again, that is looked at, coarsely: which patches of the window have something in them. When it has as much as
 * the picture, in much the same places, it takes the picture's place, at the same spot on the page; not within LOOK_HANDS_OFF
 * seconds of a click, and it gets no click for as long afterwards. While it's laid out very differently, or has less to show even
 * when it has loaded, a click on the line at the top brings it. Never does it take over with less by itself.
 */
#include <sys/resource.h>
#include <sys/syscall.h>
#include <pango/pangocairo.h>

#ifndef LOOKS_FROM_THE_START
#define LOOKS_FROM_THE_START FALSE       /* "Show pages as they were while they load": until somebody chooses */
#endif
#ifndef LOOKS_MOST
#define LOOKS_MOST (40 << 20)
#endif
#ifndef LOOK_LONGEST
#define LOOK_LONGEST 30                  /* seconds from the page's first words until the line says that it may be looked at as it is */
#endif
#define LOOK_AFTER 3
#define LOOK_STILL 2                     /* seconds without a hand on the page */
#define LOOK_HANDS_OFF 0.3
#define LOOK_EVERY 400                   /* milliseconds from one look at the page to the next; each later one a little later */
#define LOOK_WORTH 10                    /* ... if it has drawn a tenth of the window since */
#define LOOK_BUSY .15                    /* a page that takes more of a processor than this is still at work */
#define LOOK_RESTLESS 20                 /* seconds; one that still is by then never rests, and is taken as it is */
#define LOOK_PATCH_W 32
#define LOOK_PATCH_H 16
#define LOOK_LINE 28                     /* the line at the top */
#define LOOK_MAGIC "G4look1"             /* (another form of the file: another number) */
#define LOOK_LEADS "G4look>"             /* only the address follows that this one leads to */

typedef struct {
	char magic[8];
	gint64 at;                       /* when it was, seconds */
	guint32 width, height, x, y, tall;      /* its size, its place on the page, and how tall the page was */
	guint32 dark, zoom;              /* zoom in thousandths */
	guint32 uri, links, patches, packed;    /* so many bytes of each follow */
} LookHead;

typedef struct { int x, y, w, h; const char *to; } LookLink;

typedef struct {
	LookHead head;
	char *uri, *links;
	char *asked;                     /* the address it was looked up by: uri, or one that led there */
	guint8 *patches;                 /* 1: something is there */
	cairo_surface_t *picture;
	GArray *spots;                   /* LookLink, once it's asked for */
} LastLook;

typedef enum { LOOK_LOADS, LOOK_SLOW, LOOK_DIFFERS, LOOK_FAILED, LOOK_LEAVES } LookState;
static const char *const LOOK_WORDS[] = {
	"The new one is loading.",
	"The new one isn’t all there yet: click here to see it so far.",
	"The new one looks different: click here to see it.",
	"The new one didn’t come: click here to see why.",
	"Another page is loading.",
};

/* Whether a page has nothing to do: what its process had taken at the last question. */
typedef struct { clockid_t clock; double taken, at; gboolean unknown, rests; } PageRest;

/* What a view shows instead of its page. */
typedef struct {
	LastLook *look;
	LookState state;
	gboolean committed, drew, loaded, placed, asking;
	gboolean half, alike;            /* it has half as much to show as the picture, at least; and in much the same places */
	gboolean peeks;                  /* the page's own drawing is wanted just now */
	double came, loaded_at, whole_at, touched;      /* the page's first words; all of it; as much as the picture */
	int pressed;                     /* the link that a button went down on, or -1 */
	cairo_region_t *news;            /* what the page has drawn since the last look at it, or since it came */
	gboolean seen;                   /* it has drawn the whole window: the page that was there before is gone */
	PageRest rest;
	guint soon, looks, pull;         /* the next look at it, how many there were, and look_pull() */
	cairo_surface_t *page;           /* the page's own drawing, to compare */
	gulong draws, events, dialogs, asks;
} Shown;

/* A page that may be kept. */
typedef struct { guint soon; double touched, since; gulong events; char *uri; PageRest rest; } Keeping;

static gboolean looks_on;
static GMutex looks_lock;                /* for the folder; and with it: */
static int looks_cleared;                /* so often: what was on its way then isn't written any more */

static Shown *shown_on(WebKitWebView *v) { return g_object_get_data(G_OBJECT(v), "look"); }

/* Asked again and again, a second or more apart. (If there's no telling, it rests.) */
static gboolean page_rests(WebKitWebView *v, PageRest *p)
{
	double now = tabs_now();
	struct timespec t;
	if (p->unknown || (p->at && now - p->at < .9))
		return p->unknown || p->rests;
	if (!p->at) {
		Rest *r = rest_of(v);
		int pid = r->number ? process_numbered(r->number) : r->pid;
		p->unknown = !pid || clock_getcpuclockid(pid, &p->clock);
	}
	if (p->unknown || clock_gettime(p->clock, &t))
		return p->unknown = TRUE;
	double taken = t.tv_sec + t.tv_nsec / 1e9;
	p->rests = p->at && taken - p->taken < LOOK_BUSY * (now - p->at);
	p->taken = taken;
	p->at = now;
	return p->rests;
}

/* ---- The folder ---- */

static char *looks_folder(void)
{
	return g_build_filename(g_get_user_cache_dir(), "g4-browser", "looks", NULL);
}

/* The name says nothing of the address, and all of a site begin alike. */
static char *look_name(const char *uri)
{
	g_autofree char *site = site_of(uri), *s = g_compute_checksum_for_string(G_CHECKSUM_SHA256, site ? site : "", -1);
	g_autofree char *u = g_compute_checksum_for_string(G_CHECKSUM_SHA256, uri, -1);
	return g_strdup_printf("%.16s-%.32s", s, u);
}

/* All of them, or a site's. */
static void looks_clear(const char *site)
{
	g_autofree char *dir = looks_folder(), *s = site ? g_compute_checksum_for_string(G_CHECKSUM_SHA256, site, -1) : NULL;
	g_mutex_lock(&looks_lock);
	looks_cleared++;
	g_autoptr(GDir) d = g_dir_open(dir, 0, NULL);
	const char *name;
	while (d && (name = g_dir_read_name(d)))
		if (!s || !strncmp(name, s, 16)) {
			g_autofree char *path = g_build_filename(dir, name, NULL);
			g_unlink(path);
		}
	g_mutex_unlock(&looks_lock);
}

static void look_forget(const char *uri)
{
	g_autofree char *dir = looks_folder(), *name = look_name(uri), *path = g_build_filename(dir, name, NULL);
	g_unlink(path);
}

typedef struct { char *path; gint64 size, used; } LookFile;
static int by_use(gconstpointer a, gconstpointer b) { const LookFile *x = a, *y = b; return (x->used > y->used) - (x->used < y->used); }

/* The longest unused go until there's room. (looks_lock is held) */
static void looks_tidy(const char *dir)
{
	g_autoptr(GDir) d = g_dir_open(dir, 0, NULL);
	g_autoptr(GArray) all = g_array_new(FALSE, FALSE, sizeof(LookFile));
	const char *name;
	gint64 sum = 0;
	while (d && (name = g_dir_read_name(d))) {
		LookFile f = {g_build_filename(dir, name, NULL), 0, 0};
		GStatBuf st;
		if (g_stat(f.path, &st) == 0) {
			f.size = st.st_size;
			f.used = (gint64)st.st_mtim.tv_sec * 1000 + st.st_mtim.tv_nsec / 1000000;
		}
		sum += f.size;
		g_array_append_val(all, f);
	}
	g_array_sort(all, by_use);
	for (guint i = 0; i < all->len; i++) {
		LookFile *f = &g_array_index(all, LookFile, i);
		if (sum > LOOKS_MOST) {
			g_unlink(f->path);
			sum -= f->size;
		}
		g_free(f->path);
	}
}

static void last_free(LastLook *l)
{
	if (!l)
		return;
	g_free(l->uri);
	g_free(l->links);
	g_free(l->asked);
	g_free(l->patches);
	if (l->spots)
		g_array_unref(l->spots);
	if (l->picture)
		cairo_surface_destroy(l->picture);
	g_free(l);
}

#define LOOK_PATCHES(w, h) (((w) / LOOK_PATCH_W) * ((h) / LOOK_PATCH_H))

/* ---- How a picture is packed ----
 *
 * Line by line, in words of 32 bits as the points are. A word with 2 bits of what and 30 of how many: so many points as in the line
 * above; so many of the one that follows; or so many that follow. A page is mostly paper: 1024 x 700 points are 100 to 400 KB instead of 2.8 MB, and unpacked they're there
 * in little more than the time it takes to copy them, which no general way of packing is as quick at. */
enum { LOOK_THESE, LOOK_AS_ABOVE, LOOK_ONE };

static guint32 *look_pack(const guint8 *data, int stride, int width, int height, guint32 *to)      /* (room for them all, and a word more for every line) */
{
	for (int y = 0; y < height; y++) {
		const guint32 *p = (const guint32 *)(data + y * stride), *above = y ? (const guint32 *)(data + (y - 1) * stride) : NULL;
		int x = 0, from = 0;      /* those from here on haven't been written yet */
		while (x <= width) {
			int same = 0, run = 0;
			while (above && x + same < width && p[x + same] == above[x + same])
				same++;
			while (same < width - x && x + run < width && p[x + run] == p[x])
				run++;
			if (x < width && same < 2 && run < 3) {
				x++;
				continue;
			}
			if (x > from) {
				*to++ = LOOK_THESE << 30 | (x - from);
				memcpy(to, p + from, (x - from) * 4);
				to += x - from;
			}
			if (x == width)
				break;
			if (same >= run) {
				*to++ = LOOK_AS_ABOVE << 30 | same;
				x += same;
			} else {
				*to++ = (guint32)LOOK_ONE << 30 | run;
				*to++ = p[x];
				x += run;
			}
			from = x;
		}
	}
	return to;
}

static gboolean look_unpack(const guint32 *p, const guint32 *end, guint8 *data, int stride, int width, int height)
{
	for (int y = 0; y < height; y++) {
		guint32 *line = (guint32 *)(data + y * stride);
		for (int x = 0; x < width;) {
			if (p >= end)
				return FALSE;
			int what = *p >> 30, n = *p & 0x3fffffff;
			p++;
			if (!n || n > width - x)
				return FALSE;
			if (what == LOOK_AS_ABOVE && y) {
				memcpy(line + x, data + (y - 1) * stride + x * 4, n * 4);
			} else if (what == LOOK_ONE && p < end) {
				guint32 one = *p++;
				for (int i = 0; i < n; i++)
					line[x + i] = one;
			} else if (what == LOOK_THESE && n <= end - p) {
				memcpy(line + x, p, n * 4);
				p += n;
			} else {
				return FALSE;
			}
			x += n;
		}
	}
	return p == end;
}

static LastLook *look_read(const char *uri)
{
	g_autofree char *dir = looks_folder(), *name = look_name(uri), *path = g_build_filename(dir, name, NULL), *data = NULL;
	gsize size;
	if (!g_file_get_contents(path, &data, &size, NULL))
		return NULL;
	g_autofree char *asked = g_strdup(uri), *to = NULL;
	if (size > sizeof LOOK_LEADS && !memcmp(data, LOOK_LEADS, sizeof LOOK_LEADS)) {
		uri = to = g_strndup(data + sizeof LOOK_LEADS, size - sizeof LOOK_LEADS);
		g_free(name);
		g_free(path);
		name = look_name(uri);
		path = g_build_filename(dir, name, NULL);
		g_clear_pointer(&data, g_free);
		if (!g_file_get_contents(path, &data, &size, NULL))
			return NULL;
	}
	if (size < sizeof(LookHead))
		return NULL;
	LastLook *l = g_new0(LastLook, 1);
	LookHead *h = &l->head;
	memcpy(h, data, sizeof *h);
	const char *p = data + sizeof *h;
	if (memcmp(h->magic, LOOK_MAGIC, sizeof h->magic) || !h->width || !h->height || h->width > 8192 || h->height > 8192 || h->patches != LOOK_PATCHES(h->width, h->height) ||
	    (guint64)sizeof *h + h->packed + h->patches + h->uri + h->links != size || h->packed % 4) {
		last_free(l);
		return NULL;
	}
	const guint32 *packed = (const guint32 *)(const void *)p;      /* (first, so that its words begin where words do) */
	p += h->packed;
	l->patches = g_memdup2(p, h->patches);
	l->uri = g_strndup(p += h->patches, h->uri);
	l->links = g_strndup(p + h->uri, h->links);
	l->picture = cairo_image_surface_create(CAIRO_FORMAT_RGB24, h->width, h->height);
	if (strcmp(l->uri, uri) || cairo_surface_status(l->picture) ||
	    !look_unpack(packed, packed + h->packed / 4, cairo_image_surface_get_data(l->picture), cairo_image_surface_get_stride(l->picture), h->width, h->height)) {
		last_free(l);
		return NULL;
	}
	cairo_surface_mark_dirty(l->picture);
	l->asked = g_steal_pointer(&asked);
	utimensat(AT_FDCWD, path, NULL, 0);      /* (used just now) */
	return l;
}

/* ---- Which patches of a picture have something in them ---- */

/* In each patch the lines 4 to 11 are looked at, every second point. (Its green: of the three, the one that the eye goes by.) */
static void look_patches(cairo_surface_t *s, int width, int height, guint8 *to)
{
	int stride = cairo_image_surface_get_stride(s), across = width / LOOK_PATCH_W;
	cairo_surface_flush(s);
	const guint8 *data = cairo_image_surface_get_data(s);
	for (int row = 0; row < height / LOOK_PATCH_H; row++)
		for (int col = 0; col < across; col++) {
			int least = 255, most = 0;
			for (int y = row * LOOK_PATCH_H + 4; y < row * LOOK_PATCH_H + 12; y++) {
				const guint32 *line = (const guint32 *)(data + y * stride);
				for (int x = col * LOOK_PATCH_W; x < (col + 1) * LOOK_PATCH_W; x += 2) {
					int green = line[x] >> 8 & 0xff;
					least = MIN(least, green);
					most = MAX(most, green);
				}
			}
			to[row * across + col] = most - least > 32;
		}
}

/* ---- Showing ---- */

/* Whatever WebKit has drawn it asks GTK to paint, and that would be the picture again each time, many times a second while a page builds itself up.
 * So its askings end here while there's a picture. (What GTK itself wants painted, as when the window was covered, doesn't come this way.) */
static void (*look_asks)(GtkWidget *w, const cairo_region_t *r);

static void look_paint(WebKitWebView *v, int height)
{
	cairo_region_t *r = cairo_region_create_rectangle(&(GdkRectangle){0, 0, gtk_widget_get_allocated_width(GTK_WIDGET(v)), height});
	look_asks(GTK_WIDGET(v), r);
	cairo_region_destroy(r);
}

/* With a page that's put together from layers, WebKit sends for the next drawing only when the last one has been painted. So one point of it is, on nothing. */
static gboolean look_pull(gpointer v)
{
	static cairo_surface_t *nothing;
	Shown *s = shown_on(v);
	if (!nothing)
		nothing = cairo_image_surface_create(CAIRO_FORMAT_RGB24, 1, 1);
	cairo_t *cr = cairo_create(nothing);
	s->pull = 0;
	s->peeks = TRUE;
	gtk_widget_draw(v, cr);
	s->peeks = FALSE;
	cairo_destroy(cr);
	return G_SOURCE_REMOVE;
}

static void on_look_asks(GtkWidget *w, const cairo_region_t *r)
{
	Shown *s = shown_on(WEBKIT_WEB_VIEW(w));
	if (!s) {
		look_asks(w, r);
		return;
	}
	s->drew = TRUE;
	cairo_region_union(s->news, r);
	if (!s->pull)
		s->pull = g_idle_add(look_pull, w);
}

static double region_size(const cairo_region_t *r)
{
	double sum = 0;
	for (int i = cairo_region_num_rectangles(r); i-- > 0;) {
		GdkRectangle a;
		cairo_region_get_rectangle(r, i, &a);
		sum += (double)a.width * a.height;
	}
	return sum;
}

static void shown_free(gpointer p)
{
	Shown *s = p;
	if (s->soon)
		g_source_remove(s->soon);
	if (s->pull)
		g_source_remove(s->pull);
	cairo_region_destroy(s->news);
	if (s->page)
		cairo_surface_destroy(s->page);
	last_free(s->look);
	g_free(s);
}

static char *look_when(gint64 at)
{
	g_autoptr(GDateTime) then = g_date_time_new_from_unix_local(at), now = g_date_time_new_now_local(), before = g_date_time_add_days(now, -1);
	g_autofree char *time = g_date_time_format(then, "%H:%M"), *day = g_date_time_format(then, "%F"), *today = g_date_time_format(now, "%F"), *yesterday = g_date_time_format(before, "%F");
	if (!strcmp(day, today))
		return g_strdup_printf("at %s", time);
	if (!strcmp(day, yesterday))
		return g_strdup_printf("yesterday at %s", time);
	g_autofree char *date = g_date_time_format(then, g_date_time_get_year(then) == g_date_time_get_year(now) ? "%-e %B" : "%-e %B %Y");
	return g_strdup_printf("on %s at %s", date, time);
}

/* The line at the top, in the colours of the Browser's other bars. */
static void look_line(GtkWidget *w, cairo_t *cr, Shown *s)
{
	static GtkStyleContext *sc;
	if (!sc) {
		GtkWidgetPath *path = gtk_widget_path_new();
		gtk_widget_path_append_type(path, GTK_TYPE_INFO_BAR);
		gtk_widget_path_iter_set_object_name(path, -1, "infobar");
		gtk_widget_path_iter_add_class(path, -1, "info");
		int inner = gtk_widget_path_append_type(path, GTK_TYPE_REVEALER);
		gtk_widget_path_iter_set_object_name(path, inner, "revealer");
		inner = gtk_widget_path_append_type(path, GTK_TYPE_BOX);
		gtk_widget_path_iter_set_object_name(path, inner, "box");
		sc = gtk_style_context_new();
		gtk_style_context_set_path(sc, path);
		gtk_widget_path_unref(path);
	}
	int width = gtk_widget_get_allocated_width(w), tall;
	GdkRGBA words;
	g_autofree char *when = look_when(s->look->head.at), *text = g_strdup_printf("As it was %s. %s", when, LOOK_WORDS[s->state]);
	g_autoptr(PangoLayout) l = gtk_widget_create_pango_layout(w, text);
	pango_layout_set_width(l, (width - 16) * PANGO_SCALE);
	pango_layout_set_ellipsize(l, PANGO_ELLIPSIZE_END);
	pango_layout_get_pixel_size(l, NULL, &tall);
	gtk_render_background(sc, cr, 0, 0, width, LOOK_LINE);
	gtk_render_frame(sc, cr, 0, 0, width, LOOK_LINE);
	gtk_style_context_get_color(gtk_widget_get_style_context(w), GTK_STATE_FLAG_NORMAL, &words);      /* (a bar takes it from the window) */
	gdk_cairo_set_source_rgba(cr, &words);
	cairo_move_to(cr, 8, (LOOK_LINE - tall) / 2);
	pango_cairo_show_layout(cr, l);
}

static void look_end(WebKitWebView *v);

static gboolean look_misfit(gpointer v)
{
	look_end(v);
	g_object_unref(v);
	return G_SOURCE_REMOVE;
}

static gboolean look_draw(WebKitWebView *v, cairo_t *cr, Shown *s)
{
	int width = gtk_widget_get_allocated_width(GTK_WIDGET(v)), height = gtk_widget_get_allocated_height(GTK_WIDGET(v)), tall = s->look->head.height;
	GdkRectangle part;
	if (width != (int)s->look->head.width) {      /* the window has changed: it doesn't fit any more */
		g_idle_add(look_misfit, g_object_ref(v));
		return FALSE;
	}
	if (!gdk_cairo_get_clip_rectangle(cr, &part))
		return TRUE;
	if (part.y + part.height > LOOK_LINE) {
		cairo_save(cr);
		cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
		cairo_rectangle(cr, 0, LOOK_LINE, width, height - LOOK_LINE);
		cairo_clip(cr);
		cairo_set_source_surface(cr, s->look->picture, 0, 0);
		cairo_paint(cr);
		if (height > tall) {
			cairo_set_source_rgb(cr, .5, .5, .5);
			cairo_rectangle(cr, 0, tall, width, height - tall);
			cairo_fill(cr);
		}
		cairo_restore(cr);
	}
	if (part.y < LOOK_LINE)
		look_line(GTK_WIDGET(v), cr, s);
	return TRUE;
}

static gboolean on_look_draws(WebKitWebView *v, cairo_t *cr, Shown *s)
{
	return !s->peeks && look_draw(v, cr, s);
}

/* The page itself is to be seen from now on. */
static gboolean on_hands_off(WebKitWebView *v, GdkEvent *ev, gpointer unused)
{
	(void)v; (void)unused;
	return ev->type == GDK_BUTTON_PRESS || ev->type == GDK_2BUTTON_PRESS || ev->type == GDK_3BUTTON_PRESS || ev->type == GDK_BUTTON_RELEASE;
}

static gboolean hands_on_again(gpointer v)
{
	g_signal_handlers_disconnect_by_func(v, on_hands_off, NULL);
	g_object_unref(v);
	return G_SOURCE_REMOVE;
}

static void look_keep_soon(WebKitWebView *v);

static void look_lets_go(WebKitWebView *v, Shown *s)
{
	g_signal_handler_disconnect(v, s->draws);
	g_signal_handler_disconnect(v, s->events);
	g_signal_handler_disconnect(v, s->dialogs);
	g_signal_handler_disconnect(v, s->asks);
}

static void look_end(WebKitWebView *v)
{
	Shown *s = shown_on(v);
	if (!s)
		return;
	look_lets_go(v, s);
	gboolean loaded = s->loaded;
	g_debug("last look: over after %.2f s", s->came ? tabs_now() - s->came : 0);
	g_object_set_data(G_OBJECT(v), "look", NULL);
	GdkWindow *w = gtk_widget_get_window(GTK_WIDGET(v));
	if (w)
		gdk_window_set_cursor(w, NULL);
	gtk_widget_queue_draw(GTK_WIDGET(v));
	g_signal_connect(v, "event", G_CALLBACK(on_hands_off), NULL);
	g_timeout_add(LOOK_HANDS_OFF * 1000, hands_on_again, g_object_ref(v));
	if (loaded)
		look_keep_soon(v);
}

static void look_says(WebKitWebView *v, Shown *s, LookState state)
{
	if (s->state == state)
		return;
	s->state = state;
	g_debug("last look: %s", LOOK_WORDS[state]);
	if (state == LOOK_FAILED || state == LOOK_LEAVES)
		g_clear_handle_id(&s->soon, g_source_remove);
	look_paint(v, LOOK_LINE);
}

static LookLink *look_link_at(Shown *s, double x, double y)
{
	LastLook *l = s->look;
	if (y < LOOK_LINE)
		return NULL;
	if (!l->spots) {
		l->spots = g_array_new(FALSE, FALSE, sizeof(LookLink));
		for (char *line = l->links, *end; line && *line; line = end) {
			LookLink k = {0};
			int n = 0;
			if ((end = strchr(line, '\n')))
				*end++ = '\0';
			if (sscanf(line, "%d %d %d %d %n", &k.x, &k.y, &k.w, &k.h, &n) == 4 && n && worth_keeping(line + n)) {
				k.to = line + n;
				g_array_append_val(l->spots, k);
			}
		}
	}
	for (guint i = 0; i < l->spots->len; i++) {
		LookLink *k = &g_array_index(l->spots, LookLink, i);
		if (x >= k->x && y >= k->y && x < k->x + k->w && y < k->y + k->h)
			return k;
	}
	return NULL;
}

static gboolean on_look_event(WebKitWebView *v, GdkEvent *ev, Shown *s)
{
	Browser *b = g_object_get_data(G_OBJECT(v), "browser");
	double x = 0, y = 0;
	gdk_event_get_coords(ev, &x, &y);
	LookLink *k;
	switch (ev->type) {
	case GDK_MOTION_NOTIFY:
		k = look_link_at(s, x, y);
		if (ev->motion.window) {
			g_autoptr(GdkCursor) hand = k || (y < LOOK_LINE && s->state != LOOK_LOADS && s->state != LOOK_LEAVES) ?
				gdk_cursor_new_from_name(gdk_window_get_display(ev->motion.window), "pointer") : NULL;
			gdk_window_set_cursor(ev->motion.window, hand);
		}
		return TRUE;
	case GDK_BUTTON_PRESS:
		s->touched = tabs_now();
		k = look_link_at(s, x, y);
		s->pressed = k ? (int)(k - (LookLink *)(void *)s->look->spots->data) : -1;
		return TRUE;
	case GDK_BUTTON_RELEASE: {
		s->touched = tabs_now();
		if (y < LOOK_LINE && ev->button.button == 1 && s->pressed < 0) {
			if (s->state != LOOK_LOADS && s->state != LOOK_LEAVES)
				look_end(v);
			return TRUE;
		}
		k = look_link_at(s, x, y);
		if (!k || s->pressed != (int)(k - (LookLink *)(void *)s->look->spots->data) || ev->button.button > 2)
			return TRUE;
		g_autofree char *to = g_strdup(k->to);
		if (ev->button.button == 2 || ev->button.state & (GDK_CONTROL_MASK | GDK_SUPER_MASK | GDK_MOD4_MASK)) {
			WebKitWebView *n = new_tab(b, to, NULL, FALSE);
			g_object_set_data_full(G_OBJECT(n), "opened-from", g_strdup(s->look->uri), g_free);
		} else if (!link_goes_light(v, to)) {
			load_as_it_is(v, to);
		}
		return TRUE;
	}
	case GDK_SCROLL: case GDK_KEY_PRESS: case GDK_KEY_RELEASE: case GDK_2BUTTON_PRESS: case GDK_3BUTTON_PRESS:
	case GDK_TOUCH_BEGIN: case GDK_TOUCH_UPDATE: case GDK_TOUCH_END: case GDK_TOUCH_CANCEL: case GDK_TOUCHPAD_SWIPE: case GDK_TOUCHPAD_PINCH:
		return TRUE;
	default:
		return FALSE;
	}
}

/* The page asks something itself: that has to be seen. */
static gboolean on_look_asked(WebKitWebView *v, gpointer unused, Shown *s)
{
	(void)unused; (void)s;
	look_end(v);
	return FALSE;
}

static void on_look_placed(GObject *o, GAsyncResult *res, gpointer unused)
{
	(void)unused;
	WebKitWebView *v = WEBKIT_WEB_VIEW(o);
	g_autoptr(JSCValue) a = webkit_web_view_evaluate_javascript_finish(v, res, NULL);
	Shown *s = shown_on(v);
	if (!s)
		return;
	s->asking = FALSE;
	int y = a && jsc_value_is_number(a) ? jsc_value_to_int32(a) : -1;
	if (y >= 0 && ABS(y - (int)s->look->head.y) < 4) {
		s->placed = s->drew = TRUE;      /* (what it draws there is what counts: at the next look) */
	}
}

/* What the page has drawn, by patches: how many have something, and how many of those had it in the picture. */
static void look_compare(WebKitWebView *v, Shown *s, int *was, int *is, int *both)
{
	LookHead *h = &s->look->head;
	int width = h->width, height = MIN((int)h->height, gtk_widget_get_allocated_height(GTK_WIDGET(v))), n = LOOK_PATCHES(width, height);
	if (!s->page)
		s->page = cairo_image_surface_create(CAIRO_FORMAT_RGB24, width, h->height);
	cairo_t *cr = cairo_create(s->page);
	for (int y = 0; y + LOOK_PATCH_H <= height; y += LOOK_PATCH_H)      /* (no more than look_patches() looks at) */
		cairo_rectangle(cr, 0, y + 4, width, 8);
	cairo_clip(cr);
	s->peeks = TRUE;
	gtk_widget_draw(GTK_WIDGET(v), cr);
	s->peeks = FALSE;
	cairo_destroy(cr);
	g_autofree guint8 *page = g_malloc(n + 1);
	look_patches(s->page, width, height, page);
	*was = *is = *both = 0;
	for (int i = 0; i < n; i++) {
		*was += s->look->patches[i];
		*is += page[i];
		*both += page[i] & s->look->patches[i];
	}
	g_debug("last look: %d patches then, %d now, %d in the same places", *was, *is, *both);
}

static gboolean look_look(gpointer data)
{
	WebKitWebView *v = data;
	Shown *s = shown_on(v);
	LookHead *h = &s->look->head;
	double now = tabs_now(), window = (double)gtk_widget_get_allocated_width(GTK_WIDGET(v)) * gtk_widget_get_allocated_height(GTK_WIDGET(v)), news = region_size(s->news);
	/* It says that it has loaded, and has nothing more to do. */
	gboolean settled = s->loaded && now - s->loaded_at > LOOK_STILL && (page_rests(v, &s->rest) || now - s->loaded_at > LOOK_RESTLESS);
	s->soon = g_timeout_add(MIN(LOOK_EVERY + 100 * s->looks, 1500), look_look, v);
	if (!in_front(v))
		return G_SOURCE_REMOVE;
	if (!s->seen && news >= window * .9) {
		s->seen = TRUE;
		s->drew = !h->y;      /* (what it draws at the right place is what counts) */
	}
	if (h->y && s->seen && !s->placed && !s->asking && !settled) {
		g_autofree char *to = g_strdup_printf("(function () { var d = document.scrollingElement; if (!d || d.scrollHeight < %u + innerHeight) return -1; scrollTo({left: %u, top: %u, behavior: 'instant'}); return Math.round(scrollY); })()", h->y, h->x, h->y);
		s->asking = TRUE;
		webkit_web_view_evaluate_javascript(v, to, -1, "g4-looks", NULL, NULL, on_look_placed, NULL);
	}
	if (s->drew && s->seen && (s->placed || !h->y) && (settled || news * LOOK_WORTH >= window)) {
		int was, is, both;
		s->drew = FALSE;
		s->looks++;
		cairo_region_subtract(s->news, s->news);
		look_compare(v, s, &was, &is, &both);
		s->half = is * 2 > was;
		if (is * 100 < was * 85)
			s->whole_at = 0;
		else if (!s->whole_at)
			s->whole_at = now;
		s->alike = both * 100 >= was * 65;
	}
	if (s->whole_at && s->alike && now - s->touched >= LOOK_HANDS_OFF) {
		look_end(v);
		return G_SOURCE_REMOVE;
	}
	if (s->whole_at && !s->alike ? now - s->whole_at > LOOK_AFTER : settled && (s->half || (h->y && !s->placed)))
		look_says(v, s, LOOK_DIFFERS);
	else if (!s->whole_at && (settled || now - s->came > LOOK_LONGEST))
		look_says(v, s, LOOK_SLOW);
	if (now - s->came > 2 * LOOK_LONGEST)      /* it stays as it is, until the click */
		g_clear_handle_id(&s->soon, g_source_remove);
	return G_SOURCE_REMOVE;
}

/* The page is about to load. If there's a picture of it, it's on the screen when this returns. */
static void look_show(WebKitWebView *v, const char *uri)
{
	Shown *s = shown_on(v);
	GtkWidget *w = GTK_WIDGET(v);
	if (s && (!strcmp(s->look->uri, uri) || !strcmp(s->look->asked, uri)) && s->state != LOOK_LEAVES) {
		if (!webkit_web_view_is_loading(v))
			look_says(v, s, LOOK_LOADS);      /* (tried again) */
		return;
	}
	LastLook *l = NULL;
	if (looks_on && gtk_widget_get_mapped(w) && in_front(v) && worth_keeping(uri) && !strchr(uri, '#') && !webkit_web_view_is_ephemeral(v) &&
	    g_strcmp0(uri, g_object_get_data(G_OBJECT(v), "posted")) && g_strcmp0(uri, g_object_get_data(G_OBJECT(v), "there")))      /* (what's there already isn't covered) */
		l = look_read(uri);
	if (l && ((int)l->head.width != gtk_widget_get_allocated_width(w) || (int)l->head.zoom != (int)(webkit_web_view_get_zoom_level(v) * 1000 + .5) ||
	          !l->head.dark != !appearance_dark()))
		g_clear_pointer(&l, last_free);
	double x, y;
	if (l && rest_of(v)->put_back && sscanf(rest_of(v)->at, "%lf, %lf", &x, &y) == 2 && ABS(y - l->head.y) > 4)      /* (a tab that slept goes back to its place) */
		g_clear_pointer(&l, last_free);
	if (!l) {
		if (s)
			look_says(v, s, LOOK_LEAVES);      /* (as a page stays until the next one comes) */
		return;
	}
	if (s)
		look_lets_go(v, s);
	s = g_new0(Shown, 1);
	s->look = l;
	s->pressed = -1;
	s->news = cairo_region_create();
	if (!look_asks) {
		GtkWidgetClass *all = GTK_WIDGET_GET_CLASS(v);
		look_asks = all->queue_draw_region;
		all->queue_draw_region = on_look_asks;
	}
	g_object_set_data_full(G_OBJECT(v), "look", s, shown_free);
	s->draws = g_signal_connect(v, "draw", G_CALLBACK(on_look_draws), s);
	s->events = g_signal_connect(v, "event", G_CALLBACK(on_look_event), s);
	s->dialogs = g_signal_connect(v, "script-dialog", G_CALLBACK(on_look_asked), s);
	s->asks = g_signal_connect(v, "authenticate", G_CALLBACK(on_look_asked), s);
	/* Drawn before the page begins to load: that keeps a single processor busy at once. */
	GdkWindow *win = gtk_widget_get_window(w);
	look_paint(v, gtk_widget_get_allocated_height(w));
	G_GNUC_BEGIN_IGNORE_DEPRECATIONS
	gdk_window_process_updates(gdk_window_get_toplevel(win), TRUE);
	G_GNUC_END_IGNORE_DEPRECATIONS
	gdk_display_sync(gdk_window_get_display(win));
	g_debug("last look: shown: %s", uri);
}

/* The page didn't come. */
static void look_failed(WebKitWebView *v)
{
	Shown *s = shown_on(v);
	if (s && s->state != LOOK_LEAVES)
		look_says(v, s, LOOK_FAILED);
}

/* ---- Keeping ---- */

typedef struct {
	LookHead head;
	char *uri, *links, *name;
	char *from;                      /* the address that led to it, or NULL */
	cairo_surface_t *picture;
	int cleared;
} Kept;

static void kept_free(Kept *k)
{
	g_free(k->uri);
	g_free(k->links);
	g_free(k->name);
	g_free(k->from);
	cairo_surface_destroy(k->picture);
	g_free(k);
}

static gpointer look_write(gpointer data)
{
	Kept *k = data;
	LookHead *h = &k->head;
	setpriority(PRIO_PROCESS, syscall(SYS_gettid), 19);
	h->uri = strlen(k->uri);
	h->links = strlen(k->links);
	h->patches = LOOK_PATCHES(h->width, h->height);
	guint8 *file = g_malloc(sizeof *h + ((gsize)h->width + 1) * h->height * 4 + h->patches + h->uri + h->links), *p = file + sizeof *h;
	guint32 *packed = (guint32 *)(void *)p;
	h->packed = (look_pack(cairo_image_surface_get_data(k->picture), cairo_image_surface_get_stride(k->picture), h->width, h->height, packed) - packed) * 4;
	look_patches(k->picture, h->width, h->height, p += h->packed);
	memcpy(p += h->patches, k->uri, h->uri);
	memcpy(p += h->uri, k->links, h->links);
	memcpy(h->magic, LOOK_MAGIC, sizeof h->magic);
	memcpy(file, h, sizeof *h);
	g_autofree char *dir = looks_folder(), *path = g_build_filename(dir, k->name, NULL);
	g_mutex_lock(&looks_lock);
	if (k->cleared == looks_cleared) {
		g_mkdir_with_parents(dir, 0700);
		g_chmod(dir, 0700);
		g_file_set_contents_full(path, (const char *)file, p + h->links - file, G_FILE_SET_CONTENTS_CONSISTENT, 0600, NULL);
		if (k->from) {
			g_autofree char *other = look_name(k->from), *there = g_build_filename(dir, other, NULL);
			g_autoptr(GString) leads = g_string_new_len(LOOK_LEADS, sizeof LOOK_LEADS);
			g_string_append(leads, k->uri);
			g_file_set_contents_full(there, leads->str, leads->len, G_FILE_SET_CONTENTS_NONE, 0600, NULL);
		}
		looks_tidy(dir);
	}
	g_mutex_unlock(&looks_lock);
	g_debug("last look: written, %d KB", (int)((p + h->links - file) / 1024));
	g_free(file);
	kept_free(k);
	return NULL;
}

static void keeping_free(gpointer p)
{
	Keeping *k = p;
	if (k->soon)
		g_source_remove(k->soon);
	g_free(k->uri);
	g_free(k);
}

static void keeping_over(WebKitWebView *v)
{
	Keeping *k = g_object_get_data(G_OBJECT(v), "keeping");
	if (!k)
		return;
	g_signal_handler_disconnect(v, k->events);
	g_object_set_data(G_OBJECT(v), "keeping", NULL);
}

/* (What costs is elementFromPoint. A news page has 234 links in the window and shows 11 of them: the others are in menus that aren't open, and
 * with a point for each, all of this took a G4 541 ms. So whether a link is visible at all is asked first, and after 0.1 s it's enough.)
 *
 * Asked in the page: "never", or its place, its height, and the links in the window that are really where they seem to be, one to a line. */
static const char look_question[] =
	"(function () {"
	"	function secret(w) {"
	"		if (w.document.querySelector('input[type=password],input[autocomplete^=cc-],input[autocomplete*=password]')) return true;"
	"		for (var i = 0; i < w.frames.length; i++) {"
	"			try { w.frames[i].document.body; } catch (x) { continue; }"
	"			if (secret(w.frames[i])) return true;"
	"		}"
	"		return false;"
	"	}"
	"	if (secret(window)) return 'never';"
	"	var d = document, W = innerWidth, H = innerHeight, z = %f, o = [], n = 0, seen = {opacityProperty: true, visibilityProperty: true}, t = performance.now();"
	"	for (var a of d.links) {"
	"		var r = a.getBoundingClientRect();"
	"		if (r.bottom <= 0 || r.top >= H || r.right <= 0 || r.left >= W) continue;"
	"		if (a.checkVisibility && !a.checkVisibility(seen)) continue;"
	"		if (!/^https?:/.test(a.href) || a.href.length > 2000) continue;"
	"		for (r of a.getClientRects()) {"
	"			var x = r.left + r.width / 2, y = r.top + r.height / 2;"
	"			if (r.width < 4 || r.height < 4 || x < 0 || y < 0 || x >= W || y >= H) continue;"
	"			var e = d.elementFromPoint(x, y);"
	"			if (!e || !(a.contains(e) || e.contains(a) && e.tagName == 'A')) continue;"
	"			o.push([r.left, r.top, r.width, r.height].map(p => Math.round(p * z)).join(' ') + ' ' + a.href);"
	"			n++;"
	"		}"
	"		if (n >= 300 || performance.now() - t > 100) break;"
	"	}"
	"	return Math.round(scrollX) + ' ' + Math.round(scrollY) + ' ' + d.documentElement.scrollHeight + '\\n' + o.join('\\n');"
	"})()";

/* May this page be kept, as far as the Browser itself knows? never: what there was of it goes. */
static gboolean look_allowed(WebKitWebView *v, const char *uri, gboolean *never)
{
	Rest *r = rest_of(v);
	WebKitWebResource *page = webkit_web_view_get_main_resource(v);
	WebKitURIResponse *resp = page ? webkit_web_resource_get_response(page) : NULL;
	SoupMessageHeaders *h = resp ? webkit_uri_response_get_http_headers(resp) : NULL;
	const char *store = h ? soup_message_headers_get_list(h, "Cache-Control") : NULL;
	g_autofree char *low = store ? g_ascii_strdown(store, -1) : NULL;
	if (webkit_web_view_is_ephemeral(v) || r->ours || r->answer || g_object_get_data(G_OBJECT(v), "by-form") || r->written || !g_strcmp0(uri, g_object_get_data(G_OBJECT(v), "posted")) ||
	    !resp || webkit_uri_response_get_status_code(resp) != 200)
		return FALSE;
	*never = low && strstr(low, "no-store");
	return !*never;
}

static void on_look_answers(GObject *o, GAsyncResult *res, gpointer unused)
{
	(void)unused;
	WebKitWebView *v = WEBKIT_WEB_VIEW(o);
	g_autoptr(JSCValue) a = webkit_web_view_evaluate_javascript_finish(v, res, NULL);
	g_autofree char *said = a && jsc_value_is_string(a) ? jsc_value_to_string(a) : NULL;
	Keeping *k = g_object_get_data(G_OBJECT(v), "keeping");
	if (!k)
		return;
	const char *uri = webkit_web_view_get_uri(v);
	GtkWidget *w = GTK_WIDGET(v);
	LookHead h = {0};
	char *links = said ? strchr(said, '\n') : NULL;
	gboolean never = FALSE, same = !g_strcmp0(uri, k->uri), still = tabs_now() - k->touched > LOOK_STILL;
	if (same && still && !webkit_web_view_is_loading(v) && in_front(v) && gtk_widget_get_mapped(w) && !shown_on(v) && links && look_allowed(v, uri, &never) &&
	    sscanf(said, "%u %u %u", &h.x, &h.y, &h.tall) == 3) {
		Kept *n = g_new0(Kept, 1);
		h.width = gtk_widget_get_allocated_width(w);
		h.height = gtk_widget_get_allocated_height(w);
		h.dark = appearance_dark();
		h.zoom = webkit_web_view_get_zoom_level(v) * 1000 + .5;
		h.at = g_get_real_time() / G_USEC_PER_SEC;
		n->head = h;
		n->uri = g_strdup(uri);
		n->links = g_strdup(links + 1);
		n->name = look_name(uri);
		const char *from = g_object_get_data(G_OBJECT(v), "led-from");
		n->from = g_strcmp0(from, uri) && worth_keeping(from) && !strchr(from, '#') ? g_strdup(from) : NULL;
		n->cleared = looks_cleared;
		n->picture = cairo_image_surface_create(CAIRO_FORMAT_RGB24, h.width, h.height);
		cairo_t *cr = cairo_create(n->picture);
		gtk_widget_draw(w, cr);
		cairo_destroy(cr);
		cairo_surface_flush(n->picture);
		g_debug("last look: kept: %s", uri);
		g_object_set_data(G_OBJECT(v), "was-kept", GINT_TO_POINTER(TRUE));
		g_thread_unref(g_thread_new("last look", look_write, n));
	} else if (same && said && !strcmp(said, "never")) {
		look_forget(uri);
	}
	keeping_over(v);
}

static gboolean look_keep(gpointer data)
{
	WebKitWebView *v = data;
	Keeping *k = g_object_get_data(G_OBJECT(v), "keeping");
	const char *uri = webkit_web_view_get_uri(v);
	double wait = LOOK_STILL - (tabs_now() - k->touched);
	gboolean never = FALSE;
	k->soon = 0;
	if (!looks_on || g_strcmp0(uri, k->uri) || webkit_web_view_is_loading(v) || !in_front(v) || shown_on(v) || rest_of(v)->silent || has_dialog(v)) {
		keeping_over(v);
	} else if (!look_allowed(v, uri, &never)) {
		if (never)
			look_forget(uri);
		keeping_over(v);
	} else if (wait > 0) {
		k->soon = g_timeout_add(wait * 1000 + 50, look_keep, v);
	} else if (!page_rests(v, &k->rest) && tabs_now() - k->since < LOOK_RESTLESS) {
		k->soon = g_timeout_add(1000, look_keep, v);
	} else {
		char z[G_ASCII_DTOSTR_BUF_SIZE];
		g_ascii_dtostr(z, sizeof z, webkit_web_view_get_zoom_level(v));
		g_auto(GStrv) parts = g_strsplit(look_question, "%f", 2);
		g_autofree char *ask = g_strjoinv(z, parts);
		g_debug("last look: to be kept: %s", uri);
		webkit_web_view_evaluate_javascript(v, ask, -1, "g4-looks", NULL, NULL, on_look_answers, NULL);
	}
	return G_SOURCE_REMOVE;
}

static gboolean on_page_touched(WebKitWebView *v, GdkEvent *ev, Keeping *k)
{
	(void)v;
	if (ev->type == GDK_BUTTON_PRESS || ev->type == GDK_BUTTON_RELEASE || ev->type == GDK_SCROLL || ev->type == GDK_KEY_PRESS || ev->type == GDK_TOUCH_UPDATE)
		k->touched = tabs_now();
	return FALSE;
}

/* It has loaded, or is in front again: once it's quiet, a picture. */
static void look_keep_soon(WebKitWebView *v)
{
	const char *uri = webkit_web_view_get_uri(v);
	keeping_over(v);
	if (!looks_on || !worth_keeping(uri) || strchr(uri, '#') || webkit_web_view_is_ephemeral(v) || g_object_get_data(G_OBJECT(v), "was-kept"))
		return;
	Keeping *k = g_new0(Keeping, 1);
	k->uri = g_strdup(uri);
	k->events = g_signal_connect(v, "event", G_CALLBACK(on_page_touched), k);
	k->since = tabs_now();
	page_rests(v, &k->rest);
	k->soon = g_timeout_add(LOOK_AFTER * 1000, look_keep, v);
	g_object_set_data_full(G_OBJECT(v), "keeping", k, keeping_free);
}

/* ---- What g4-browser.c tells ---- */

/* The page in front loads, and there was no picture when it began: its tab wasn't in front yet, or slept. */
static void look_late(WebKitWebView *v)
{
	const char *uri = webkit_web_view_get_uri(v);
	gboolean woken = g_object_steal_data(G_OBJECT(v), "woken") != NULL;
	if (uri && !shown_on(v) && (woken || (webkit_web_view_is_loading(v) && !g_object_get_data(G_OBJECT(v), "came") && !g_object_get_data(G_OBJECT(v), "there-before"))))
		look_show(v, uri);
}

static void look_tells(WebKitWebView *v, WebKitLoadEvent ev)
{
	const char *uri = webkit_web_view_get_uri(v);
	Shown *s = shown_on(v);
	if (ev == WEBKIT_LOAD_STARTED) {
		g_object_set_data(G_OBJECT(v), "came", NULL);
		g_object_set_data(G_OBJECT(v), "was-kept", NULL);
		g_object_set_data_full(G_OBJECT(v), "led-from", g_strdup(uri), g_free);
		g_object_set_data(G_OBJECT(v), "by-form", g_object_steal_data(G_OBJECT(v), "form-next"));
		keeping_over(v);
		if (s) {
			s->committed = s->loaded = s->placed = FALSE;
			s->whole_at = 0;
			g_clear_handle_id(&s->soon, g_source_remove);
		}
	}
	/* (Not for Back and Forward: WebKit goes to where somebody was on the page, and the picture may be of another place.) */
	if ((ev == WEBKIT_LOAD_STARTED || (ev == WEBKIT_LOAD_REDIRECTED && !s)) && uri && !g_object_get_data(G_OBJECT(v), "there-before") &&
	    !g_object_get_data(G_OBJECT(v), "by-form"))
		look_show(v, uri);
	if (ev == WEBKIT_LOAD_COMMITTED) {
		g_object_set_data(G_OBJECT(v), "came", GINT_TO_POINTER(TRUE));
		g_object_set_data_full(G_OBJECT(v), "there", g_strdup(uri), g_free);
		if (!s)
			return;
		if (g_strcmp0(uri, s->look->uri) && g_strcmp0(uri, s->look->asked)) {      /* another page: the one that was meant, or where this one leads now */
			look_end(v);
			return;
		}
		s->committed = TRUE;
		s->drew = s->seen = FALSE;
		s->looks = 0;
		cairo_region_subtract(s->news, s->news);
		s->came = tabs_now();
		if (s->state == LOOK_FAILED && !rest_of(v)->ours)
			look_says(v, s, LOOK_LOADS);      /* (it came after all) */
		if (s->state == LOOK_LOADS && !s->soon)
			s->soon = g_timeout_add(LOOK_EVERY, look_look, v);
	}
	if (ev == WEBKIT_LOAD_FINISHED && s) {
		s->loaded = s->drew = TRUE;      /* (one look more, however little it has drawn since) */
		s->loaded_at = tabs_now();
		s->rest = (PageRest){0};
		page_rests(v, &s->rest);
	} else if (ev == WEBKIT_LOAD_FINISHED) {
		look_keep_soon(v);
	}
}

/* Its process has ended: nothing is there any more. */
static void look_gone(WebKitWebView *v)
{
	g_object_set_data(G_OBJECT(v), "there", NULL);
	keeping_over(v);
	look_end(v);
}

static gboolean looks_wanted(void)
{
	g_autoptr(GKeyFile) k = g_key_file_new();
	g_autofree char *path = settings_path();
	if (!g_key_file_load_from_file(k, path, G_KEY_FILE_NONE, NULL) || !g_key_file_has_key(k, "pages", "looks", NULL))
		return LOOKS_FROM_THE_START;
	return g_key_file_get_boolean(k, "pages", "looks", NULL);
}
