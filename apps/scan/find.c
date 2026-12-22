/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The scanners on the network, which announce themselves (mDNS): Avahi hears them, and tells
 * over D-Bus as they come and go. Nothing is asked again and again. */
#include "scan.h"

#include <string.h>

#define AVAHI "org.freedesktop.Avahi"
#define MOST 100                /* scanners listed: a network with more is up to something */

static GDBusConnection *bus;
static GPtrArray *found;
static char *browsers[2];
static guint sub;
static GCancellable *stop;
static void (*changed)(GPtrArray *, gpointer);
static gpointer data;
static const char *const types[2] = {"_uscan._tcp", "_uscans._tcp"};

void scanner_free(Scanner *s)
{
	if (!s)
		return;
	g_free(s->id);
	g_free(s->name);
	g_free(s->base);
	g_free(s);
}

static Scanner *by_id(const char *id, guint *at)
{
	for (guint i = 0; i < found->len; i++)
		if (!strcmp(((Scanner *)found->pdata[i])->id, id)) {
			if (at)
				*at = i;
			return found->pdata[i];
		}
	return NULL;
}

/* A host and its folder as an address; an IPv6 one in brackets. */
static char *base_make(const char *scheme, const char *host, guint port, const char *folder)
{
	while (*folder == '/')
		folder++;
	g_autofree char *f = g_strdup(folder);
	g_strchomp(f);
	while (*f && f[strlen(f) - 1] == '/')
		f[strlen(f) - 1] = 0;
	return g_strdup_printf(strchr(host, ':') ? "%s://[%s]:%u/%s" : "%s://%s:%u/%s", scheme, host, port, *f ? f : "eSCL");
}

static void on_resolved(GObject *o, GAsyncResult *r, gpointer secure)
{
	g_autoptr(GVariant) v = g_dbus_connection_call_finish(G_DBUS_CONNECTION(o), r, NULL);
	if (!v || !found)
		return;                 /* (gone again already) */
	const char *name, *address;
	guint16 port;
	g_autoptr(GVariant) txt = NULL;
	g_variant_get(v, "(iis&ss&si&sq@aayu)", NULL, NULL, &name, NULL, NULL, NULL, NULL, &address, &port, &txt, NULL);
	g_autofree char *folder = g_strdup("eSCL"), *title = NULL;
	for (gsize i = 0; i < g_variant_n_children(txt); i++) {
		g_autoptr(GVariant) t = g_variant_get_child_value(txt, i);
		gsize n;
		const char *b = g_variant_get_fixed_array(t, &n, 1);
		g_autofree char *s = g_strndup(b ? b : "", n);
		if (!g_ascii_strncasecmp(s, "rs=", 3)) {
			g_free(folder);
			folder = g_strdup(s + 3);
		} else if (!g_ascii_strncasecmp(s, "ty=", 3) && s[3]) {
			g_free(title);
			title = name_tidy(s + 3);
		}
	}
	g_autofree char *base = base_make(secure ? "https" : "http", address, port, folder);
	Scanner *s = by_id(name, NULL);
	if (s) {                        /* the same one again: by plain HTTP if it can, which a G4 does quicker */
		if (secure && g_str_has_prefix(s->base, "http:"))
			return;
		g_free(s->base);
		s->base = g_steal_pointer(&base);
	} else {
		if (found->len >= MOST)
			return;
		s = g_new0(Scanner, 1);
		s->id = g_strdup(name);
		s->name = title && *title ? g_steal_pointer(&title) : name_tidy(name);
		s->base = g_steal_pointer(&base);
		g_ptr_array_add(found, s);
	}
	changed(found, data);
}

static void on_signal(GDBusConnection *c, const char *sender, const char *path, const char *iface, const char *signal,
		      GVariant *v, gpointer u)
{
	(void)sender; (void)path; (void)iface; (void)u;
	if (!g_variant_is_of_type(v, G_VARIANT_TYPE("(iissu)")) && !g_variant_is_of_type(v, G_VARIANT_TYPE("(iisssu)")))
		return;
	int ifc, proto;
	const char *name, *type, *domain;
	guint32 flags;
	g_variant_get(v, "(ii&s&s&su)", &ifc, &proto, &name, &type, &domain, &flags);
	gboolean secure = !strcmp(type, types[1]);
	if (!secure && strcmp(type, types[0]))
		return;
	if (!strcmp(signal, "ItemNew")) {
		g_dbus_connection_call(c, AVAHI, "/", AVAHI ".Server", "ResolveService",
				       g_variant_new("(iisssiu)", ifc, proto, name, type, domain, 0 /* IPv4 */, 0u),
				       G_VARIANT_TYPE("(iissssisqaayu)"), G_DBUS_CALL_FLAGS_NONE, 10000, stop, on_resolved,
				       GINT_TO_POINTER(secure));
	} else if (!strcmp(signal, "ItemRemove")) {
		guint at;
		Scanner *s = by_id(name, &at);
		if (s && g_str_has_prefix(s->base, secure ? "https:" : "http:")) {
			g_ptr_array_remove_index(found, at);
			changed(found, data);
		}
	}
}

static void on_browser(GObject *o, GAsyncResult *r, gpointer u)
{
	GError *e = NULL;
	g_autoptr(GVariant) v = g_dbus_connection_call_finish(G_DBUS_CONNECTION(o), r, &e);
	int i = GPOINTER_TO_INT(u);
	if (v) {
		g_free(browsers[i]);
		g_variant_get(v, "(o)", &browsers[i]);
	} else if (i == 0 && !g_error_matches(e, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
		changed(NULL, data);
	}
	g_clear_error(&e);
}

static void on_bus(GObject *o, GAsyncResult *r, gpointer u)
{
	(void)o; (void)u;
	GError *e = NULL;
	GDBusConnection *c = g_bus_get_finish(r, &e);
	if (!c) {
		if (!g_error_matches(e, G_IO_ERROR, G_IO_ERROR_CANCELLED))
			changed(NULL, data);
		g_error_free(e);
		return;
	}
	bus = c;
	/* (listening first: Avahi begins telling before it has said which browser it is) */
	sub = g_dbus_connection_signal_subscribe(bus, AVAHI, AVAHI ".ServiceBrowser", NULL, NULL, NULL,
						 G_DBUS_SIGNAL_FLAGS_NONE, on_signal, NULL, NULL);
	for (int i = 0; i < 2; i++)
		g_dbus_connection_call(bus, AVAHI, "/", AVAHI ".Server", "ServiceBrowserNew",
				       g_variant_new("(iissu)", -1, -1, types[i], "local", 0u), G_VARIANT_TYPE("(o)"),
				       G_DBUS_CALL_FLAGS_NONE, 10000, stop, on_browser, GINT_TO_POINTER(i));
}

void find_start(void (*fn)(GPtrArray *, gpointer), gpointer u)
{
	changed = fn;
	data = u;
	found = g_ptr_array_new_with_free_func((GDestroyNotify)scanner_free);
	stop = g_cancellable_new();
	const char *test = g_getenv("G4_SCAN_BUS");     /* (the tests' own Avahi is on the session bus) */
	g_bus_get(test && !strcmp(test, "session") ? G_BUS_TYPE_SESSION : G_BUS_TYPE_SYSTEM, stop, on_bus, NULL);
}

void find_stop(void)
{
	if (!found)
		return;
	g_cancellable_cancel(stop);
	g_clear_object(&stop);
	for (int i = 0; i < 2; i++) {
		if (bus && browsers[i])
			g_dbus_connection_call(bus, AVAHI, browsers[i], AVAHI ".ServiceBrowser", "Free", NULL, NULL,
					       G_DBUS_CALL_FLAGS_NO_AUTO_START, -1, NULL, NULL, NULL);
		g_clear_pointer(&browsers[i], g_free);
	}
	if (bus && sub)
		g_dbus_connection_signal_unsubscribe(bus, sub);
	sub = 0;
	g_clear_object(&bus);
	g_clear_pointer(&found, g_ptr_array_unref);
}

char *base_from_text(const char *typed)
{
	g_autofree char *t = g_strstrip(g_strdup(typed));
	if (!*t || strpbrk(t, " \t\"<>\\"))
		return NULL;
	g_autofree char *full = strstr(t, "://") ? g_strdup(t) : g_strdup_printf("http://%s", t);
	g_autoptr(GUri) u = g_uri_parse(full, G_URI_FLAGS_NONE, NULL);
	if (!u || !g_uri_get_host(u) || !*g_uri_get_host(u))
		return NULL;
	gboolean secure = !strcmp(g_uri_get_scheme(u), "https");
	if (!secure && strcmp(g_uri_get_scheme(u), "http"))
		return NULL;
	int port = g_uri_get_port(u);
	return base_make(secure ? "https" : "http", g_uri_get_host(u), port > 0 ? (guint)port : secure ? 443 : 80, g_uri_get_path(u));
}
