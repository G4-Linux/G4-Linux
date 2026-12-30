/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * The small pictures beside bookmarks: on the bar, in the menus, in the window with all of them and on the start page.
 * They come from the file somebody imports, or from the website itself, when a bookmarked page that has none yet has been
 * opened. Nothing is asked for in order to draw a bar, and for a page that isn't bookmarked nothing is asked for at all.
 *
 * (WebKitGTK's own database of icons is another thing: it asks every site for its icon, writes the address of every page into
 * a second history, makes the window wait at the start, and unpacks what it gets in the window's process, of any size.)
 *
 * A site's icon is fetched and unpacked by the page's own process, in a script world of its own that the page can't see. The
 * window gets ICON_SIDE times ICON_SIDE points of four bytes, or it takes nothing.
 *
 * They are kept in bookmark-icons, beside bookmarks.tsv, which stays as it was: a line with how many there are, their
 * bookmarks' addresses, a line each, and then the points, ready to be drawn. If it's damaged there are no icons, and that's all. */
#include "iconpng.h"

#define ICONS_MOST 2000
#define ICON_BYTES (ICON_SIDE * ICON_SIDE * 4)
#define ICON_ROOM (ICON_SIDE + 6)             /* what it takes beside a name */
#if G_BYTE_ORDER == G_BIG_ENDIAN
#define ICONS_HEAD "G4 Browser icons 1 big "
#else
#define ICONS_HEAD "G4 Browser icons 1 little "
#endif

typedef struct {
	goffset at;                    /* where its points are in the file, until they're wanted; or -1 */
	cairo_surface_t *s;
} MarkIcon;
static GHashTable *icons;              /* a bookmark's address: its MarkIcon */
static GHashTable *icons_asked;        /* the addresses whose site has been asked since the Browser was started */
static int icons_file = -1;
static guint icons_later;

static void icon_is_here(const char *uri);      /* bookmarks.h */

static void icon_free(gpointer p)
{
	MarkIcon *i = p;
	g_clear_pointer(&i->s, cairo_surface_destroy);
	g_free(i);
}

static cairo_surface_t *icon_of_points(const guint32 *points)
{
	cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, ICON_SIDE, ICON_SIDE);
	if (cairo_surface_status(s) != CAIRO_STATUS_SUCCESS) {
		cairo_surface_destroy(s);
		return NULL;
	}
	memcpy(cairo_image_surface_get_data(s), points, ICON_BYTES);      /* (a row is as long as its points) */
	cairo_surface_mark_dirty(s);
	return s;
}

/* Which there are. The points stay in the file until somebody wants to see them. */
static void icons_load(void)
{
	if (icons)
		return;
	icons = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, icon_free);
	g_autofree char *path = data_path("bookmark-icons"), *names = NULL;
	char head[64] = "";
	struct stat st;
	int start = 0;
	guint n = 0, names_len = 0;
	int f = open(path, O_RDONLY | O_CLOEXEC);
	if (f < 0)
		return;
	if (fstat(f, &st) || pread(f, head, sizeof head - 1, 0) < 1 || sscanf(head, ICONS_HEAD "%9u %9u%n", &n, &names_len, &start) != 2 ||
	    head[start++] != '\n' || n > ICONS_MOST || names_len > (guint)st.st_size || st.st_size != start + (goffset)names_len + (goffset)n * ICON_BYTES) {
		close(f);
		return;
	}
	names = g_malloc(names_len + 1);
	if (pread(f, names, names_len, start) != (gssize)names_len) {
		close(f);
		return;
	}
	names[names_len] = 0;
	guint i = 0;
	for (char *line = names, *end; i < n && (end = strchr(line, '\n')); line = end + 1, i++) {
		MarkIcon *icon = g_new0(MarkIcon, 1);
		*end = 0;
		icon->at = start + (goffset)names_len + (goffset)i * ICON_BYTES;
		g_hash_table_replace(icons, g_strdup(line), icon);
	}
	icons_file = f;
}

/* A bookmark's picture; NULL: it has none. */
static cairo_surface_t *icon_of(const char *uri)
{
	icons_load();
	MarkIcon *i = uri ? g_hash_table_lookup(icons, uri) : NULL;
	if (i && !i->s) {
		guint32 points[ICON_SIDE * ICON_SIDE];
		if (i->at >= 0 && pread(icons_file, points, ICON_BYTES, i->at) == ICON_BYTES)
			i->s = icon_of_points(points);
		if (!i->s) {
			g_hash_table_remove(icons, uri);
			return NULL;
		}
	}
	return i ? i->s : NULL;
}

static gboolean write_all(int f, const void *data, gsize len)
{
	for (const char *p = data; len;) {
		gssize n = write(f, p, len);
		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			return FALSE;
		p += n;
		len -= n;
	}
	return TRUE;
}

/* Those of the bookmarks there are now, in their order, so that the bar's are together at the front. The file is written whole
 * beside the old one and takes its place; if it can't be, the old one stays. */
static void icons_save(void)
{
	icons_load();
	g_autoptr(GString) names = g_string_new(NULL);
	g_autoptr(GByteArray) points = g_byte_array_new();
	g_autoptr(GHashTable) seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	for (guint i = 0; i < marks->len && g_hash_table_size(seen) < ICONS_MOST; i++) {
		const char *line = marks->pdata[i];
		g_autofree char *uri = g_strndup(line, strcspn(line, "\t"));
		cairo_surface_t *s = icon_of(uri);
		if (!s || g_hash_table_contains(seen, uri))
			continue;
		g_string_append_printf(names, "%s\n", uri);
		cairo_surface_flush(s);
		g_byte_array_append(points, cairo_image_surface_get_data(s), ICON_BYTES);
		g_hash_table_add(seen, g_steal_pointer(&uri));
	}
	GHashTableIter it;
	gpointer uri;
	g_hash_table_iter_init(&it, icons);
	while (g_hash_table_iter_next(&it, &uri, NULL))
		if (!g_hash_table_contains(seen, uri))
			g_hash_table_iter_remove(&it);
	/* (From here on every one that's left is in memory, and the old file isn't read again.) */
	if (icons_file >= 0)
		close(icons_file);
	icons_file = -1;
	g_autofree char *path = data_path("bookmark-icons"), *new = g_strconcat(path, ".new", NULL);
	g_autofree char *head = g_strdup_printf(ICONS_HEAD "%u %u\n", g_hash_table_size(seen), (guint)names->len);
	if (!g_hash_table_size(seen)) {
		g_unlink(path);
		return;
	}
	int f = open(new, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
	gboolean good = f >= 0 && write_all(f, head, strlen(head)) && write_all(f, names->str, names->len) && write_all(f, points->data, points->len);
	if (f >= 0 && close(f))
		good = FALSE;
	if (!good || g_rename(new, path))
		g_unlink(new);
}

static gboolean on_icons_later(gpointer unused)
{
	(void)unused;
	icons_later = 0;
	icons_save();
	return FALSE;
}

/* Several that come one after the other are written once. */
static void icons_save_soon(void)
{
	if (!icons_later)
		icons_later = g_timeout_add_seconds(5, on_icons_later, NULL);
}

/* The Browser ends. */
static void icons_end(void)
{
	if (icons_later) {
		g_source_remove(icons_later);
		on_icons_later(NULL);
	}
}

/* (takes the picture) */
static void icon_set(const char *uri, cairo_surface_t *s)
{
	icons_load();
	MarkIcon *i = g_new0(MarkIcon, 1);
	i->at = -1;
	i->s = s;
	g_hash_table_replace(icons, g_strdup(uri), i);
}

/* A bookmark is gone, and so is its icon. */
static void icon_drop(const char *uri)
{
	icons_load();
	if (icons_asked)
		g_hash_table_remove(icons_asked, uri);
	if (g_hash_table_remove(icons, uri))
		icons_save_soon();
}

/* ---- Beside a name ---- */

static gboolean on_icon_draw(GtkWidget *w, cairo_t *cr, gpointer unused)
{
	(void)unused;
	cairo_surface_t *s = g_object_get_data(G_OBJECT(w), "icon");
	GtkAllocation a, l;
	gtk_widget_get_allocation(w, &a);
	gtk_widget_get_allocation(gtk_bin_get_child(GTK_BIN(w)), &l);
	if (s) {
		cairo_set_source_surface(cr, s, l.x - a.x - ICON_ROOM, l.y - a.y + (l.height - ICON_SIDE) / 2);
		cairo_paint(cr);
	}
	return FALSE;
}

/* A button or a menu item with a bookmark's name has its icon at the left. It's drawn, and no widget of its own: thirty more of
 * those are what a G4 would notice. Without an icon there's nothing: in a row the name begins where the icon would, in a column
 * (in_line) it stays in line with the others. */
static void icon_beside(GtkWidget *w, const char *uri, gboolean in_line)
{
	cairo_surface_t *s = icon_of(uri);
	if (!s && !in_line)
		return;
	gtk_widget_set_margin_start(gtk_bin_get_child(GTK_BIN(w)), ICON_ROOM);
	if (!s)
		return;
	if (!g_object_get_data(G_OBJECT(w), "icon"))
		g_signal_connect_after(w, "draw", G_CALLBACK(on_icon_draw), NULL);
	g_object_set_data_full(G_OBJECT(w), "icon", cairo_surface_reference(s), (GDestroyNotify)cairo_surface_destroy);
	gtk_widget_queue_draw(w);
}

static cairo_status_t icon_adds(void *to, const unsigned char *data, unsigned int n)
{
	g_byte_array_append(to, data, n);
	return CAIRO_STATUS_SUCCESS;
}

/* For the start page, which may fetch nothing: the picture itself in place of an address. */
static char *icon_words(cairo_surface_t *s)
{
	g_autoptr(GByteArray) png = g_byte_array_new();
	if (cairo_surface_write_to_png_stream(s, icon_adds, png) != CAIRO_STATUS_SUCCESS)
		return NULL;
	g_autofree char *b = g_base64_encode(png->data, png->len);
	return g_strconcat("data:image/png;base64,", b, NULL);
}

/* ---- From the site ---- */

/* The one nearest to what's needed, and if there's none or it can't be had the one that sites have at the top: two requests at
 * most, of 64 KB each. An icon that lies elsewhere can be had only if that server lets other sites' pages read it. */
static const char ICON_ASK[] =
	"const side = 16, most = 65536, all = [];\n"
	"for (const l of document.querySelectorAll('link[rel~=\"icon\" i][href]')) {\n"
	"  if (l.media && !matchMedia(l.media).matches) continue;\n"
	"  const sizes = (l.getAttribute('sizes') || '').split(/\\s+/).map(s => parseInt(s)).filter(s => s > 0);\n"
	"  const fit = sizes.filter(s => s >= side);\n"
	"  all.push([/svg/i.test(l.type) || /\\.svg$/i.test(l.href) ? 64 : fit.length ? Math.min(...fit) : sizes.length ? 1000 : 32, l.href]);\n"
	"}\n"
	"all.sort((a, b) => a[0] - b[0]);\n"
	"const own = u => { try { return new URL(u).origin == location.origin } catch (e) { return false } };\n"
	"const first = all.length ? all[0][1] : null, next = all.slice(1).map(a => a[1]).find(own) || location.origin + '/favicon.ico';\n"
	"for (const u of new Set(first ? [first, next] : [next])) try {\n"
	"  const r = await fetch(u, {credentials: 'same-origin', signal: AbortSignal.timeout(20000)});\n"
	"  if (!r.ok) continue;\n"
	"  const parts = [], from = r.body.getReader();\n"
	"  let n = 0;\n"
	"  for (;;) {\n"
	"    const {done, value} = await from.read();\n"
	"    if (done) break;\n"
	"    if ((n += value.length) > most) { from.cancel(); break }\n"
	"    parts.push(value);\n"
	"  }\n"
	"  if (!n || n > most) continue;\n"
	"  let pic;\n"
	"  try { pic = await createImageBitmap(new Blob(parts)) } catch (e) {\n"
	"    pic = new Image;\n"
	"    pic.src = URL.createObjectURL(new Blob(parts, {type: 'image/svg+xml'}));\n"
	"    try { await pic.decode() } finally { URL.revokeObjectURL(pic.src) }\n"
	"  }\n"
	"  const c = document.createElement('canvas'), g = c.getContext('2d'), w = pic.width || side, h = pic.height || side, k = side / Math.max(w, h);\n"
	"  c.width = c.height = side;\n"
	"  g.imageSmoothingQuality = 'high';\n"
	"  g.drawImage(pic, (side - w * k) / 2, (side - h * k) / 2, w * k, h * k);\n"
	"  const d = g.getImageData(0, 0, side, side).data;\n"
	"  if (d.some((v, i) => i % 4 == 3 && v > 16)) return btoa(String.fromCharCode(...d));\n"
	"} catch (e) {}\n"
	"return '';";

/* What the page's process says it is: nothing it could say does more than give this bookmark another picture. */
static cairo_surface_t *icon_of_answer(const char *words)
{
	if (strlen(words) != (ICON_BYTES + 2) / 3 * 4)
		return NULL;
	gsize len = 0;
	g_autofree guchar *d = g_base64_decode(words, &len);
	if (len != ICON_BYTES)
		return NULL;
	guint32 points[ICON_SIDE * ICON_SIDE];
	for (int i = 0; i < ICON_SIDE * ICON_SIDE; i++) {
		guint a = d[4 * i + 3], r = (d[4 * i] * a + 127) / 255, g = (d[4 * i + 1] * a + 127) / 255, b = (d[4 * i + 2] * a + 127) / 255;
		points[i] = a << 24 | r << 16 | g << 8 | b;
	}
	return icon_of_points(points);
}

static void on_icon_answer(GObject *v, GAsyncResult *res, gpointer list)
{
	g_auto(GStrv) uris = list;
	g_autoptr(JSCValue) a = webkit_web_view_call_async_javascript_function_finish(WEBKIT_WEB_VIEW(v), res, NULL);
	g_autofree char *words = a && jsc_value_is_string(a) ? jsc_value_to_string(a) : NULL;
	cairo_surface_t *s = words ? icon_of_answer(words) : NULL;
	for (int i = 0; s && uris[i]; i++)
		if (mark_index(uris[i]) >= 0 && !icon_of(uris[i])) {       /* (it may be gone by now) */
			icon_set(uris[i], cairo_surface_reference(s));
			icon_is_here(uris[i]);
			icons_save_soon();
		}
	g_clear_pointer(&s, cairo_surface_destroy);
}

/* The bookmark that has this address, as it was typed or as WebKit writes it, if its icon is still wanted. */
static const char *icon_wanted(const char *uri)
{
	int i = worth_keeping(uri) ? mark_index(uri) : -1;
	if (i < 0 && worth_keeping(uri) && g_str_has_suffix(uri, "/") && strchr(strstr(uri, "://") + 3, '/') == uri + strlen(uri) - 1) {
		g_autofree char *bare = g_strndup(uri, strlen(uri) - 1);      /* (https://example.co.nz) */
		i = mark_index(bare);
	}
	if (i < 0)
		return NULL;
	const char *line = marks->pdata[i];
	g_autofree char *mark = g_strndup(line, strcspn(line, "\t"));
	if (icon_of(mark) || (icons_asked && g_hash_table_contains(icons_asked, mark)))
		return NULL;
	if (!icons_asked)
		icons_asked = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	g_hash_table_add(icons_asked, g_strdup(mark));
	return g_hash_table_lookup(icons_asked, mark);
}

/* A page is there. If it's bookmarked, or came in a bookmark's place from the same site, and has no icon yet, the site is asked. */
static gboolean icon_ask(gpointer view)
{
	WebKitWebView *v = view;
	g_object_steal_data(G_OBJECT(v), "icon-soon");
	const char *uri = webkit_web_view_get_uri(v), *from = g_object_get_data(G_OBJECT(v), "came-from");
	WebKitWebResource *page = webkit_web_view_get_main_resource(v);
	WebKitURIResponse *resp = page ? webkit_web_resource_get_response(page) : NULL;
	if (webkit_web_view_is_loading(v) || !worth_keeping(uri) || !resp || webkit_uri_response_get_status_code(resp) / 100 != 2)
		return FALSE;
	g_autofree char *site = site_of(uri), *its = site_of(from);
	g_autoptr(GPtrArray) uris = g_ptr_array_new_with_free_func(g_free);
	const char *one = icon_wanted(uri), *other = !g_strcmp0(site, its) ? icon_wanted(from) : NULL;
	if (one)
		g_ptr_array_add(uris, g_strdup(one));
	if (other)
		g_ptr_array_add(uris, g_strdup(other));
	if (!uris->len)
		return FALSE;
	g_ptr_array_add(uris, NULL);
	webkit_web_view_call_async_javascript_function(v, ICON_ASK, -1, NULL, "g4-icons", NULL, NULL, on_icon_answer, g_ptr_array_steal(uris, NULL));
	return FALSE;
}

static void icon_not_now(gpointer id) { g_source_remove(GPOINTER_TO_UINT(id)); }

/* The page comes first: a moment after it has loaded, when nothing else is to be done. (A tab that's closed takes this with it.) */
static void icon_ask_soon(WebKitWebView *v)
{
	guint id = g_timeout_add_full(G_PRIORITY_LOW, 1500, icon_ask, v, NULL);
	g_object_set_data_full(G_OBJECT(v), "icon-soon", GUINT_TO_POINTER(id), icon_not_now);
}

static void icon_tells(WebKitWebView *v, WebKitLoadEvent ev, const char *uri)
{
	if (ev == WEBKIT_LOAD_STARTED) {
		char *mark = g_object_steal_data(G_OBJECT(v), "next-mark");
		g_object_set_data_full(G_OBJECT(v), "came-from", mark ? mark : g_strdup(uri), g_free);
	} else if (ev == WEBKIT_LOAD_FINISHED && marks->len) {
		icon_ask_soon(v);
	}
}
