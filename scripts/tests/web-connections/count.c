/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Counts the connections a libsoup session opens for a page's messages, against libsoup's own server with TLS: count h2|h1 CERT KEY
 * With HTTP/2 all of them share one; with HTTP/1.1 every POST gets its own, as nobody would know whether the server has seen it. */
#include <libsoup/soup.h>
#include <string.h>
static GHashTable *seen; static int bodies_wrong, served;
static void handler(SoupServer *s, SoupServerMessage *m, const char *path, GHashTable *q, gpointer u)
{
	(void)s; (void)q; (void)u; (void)path;
	GInetSocketAddress *a = G_INET_SOCKET_ADDRESS(soup_server_message_get_remote_address(m)); served++;
	g_hash_table_add(seen, GINT_TO_POINTER((int)g_inet_socket_address_get_port(a)));
	SoupMessageBody *b = soup_server_message_get_request_body(m); g_autoptr(GBytes) y = soup_message_body_flatten(b);
	if (!strcmp(soup_server_message_get_method(m), "POST") && (g_bytes_get_size(y) != 3000 || ((const char *)g_bytes_get_data(y, NULL))[2999] != 'x')) bodies_wrong++;
	soup_server_message_set_status(m, 200, NULL); soup_server_message_set_response(m, "text/plain", SOUP_MEMORY_STATIC, "ok", 2);
}
static int left, failed, version; static GMainLoop *loop;
static void done(GObject *o, GAsyncResult *r, gpointer u) { g_autoptr(GError) e = NULL; g_autoptr(GBytes) b = soup_session_send_and_read_finish(SOUP_SESSION(o), r, &e);
	version = soup_message_get_http_version(u);
	if (e || !b || g_bytes_get_size(b) != 2 || soup_message_get_status(u) != 200) { failed++; g_printerr("   %s\n", e ? e->message : "?"); }
	g_object_unref(u); if (!--left) g_main_loop_quit(loop); }
static gboolean yes(SoupMessage *m, GTlsCertificate *c, GTlsCertificateFlags f, gpointer u) { (void)m; (void)c; (void)f; (void)u; return TRUE; }
static void send_(SoupSession *s, const char *method, const char *uri)
{
	SoupMessage *m = soup_message_new(method, uri); g_signal_connect(m, "accept-certificate", G_CALLBACK(yes), NULL); left++;
	if (!strcmp(method, "POST")) { char *d = g_malloc(3000); memset(d, 'x', 3000); g_autoptr(GBytes) b = g_bytes_new_take(d, 3000); soup_message_set_request_body_from_bytes(m, "text/plain", b); }
	soup_session_send_and_read_async(s, m, G_PRIORITY_DEFAULT, NULL, done, m);
}
static int round_(const char *what) { g_main_loop_run(loop); int n = g_hash_table_size(seen); g_print("%-46s %2d connections so far, %d messages failed (HTTP/%s)\n", what, n, failed, version == SOUP_HTTP_2_0 ? "2" : "1.1"); return n; }
int main(int c, char **a)
{
	g_setenv("SOUP_SERVER_HTTP2", "1", TRUE); loop = g_main_loop_new(NULL, FALSE); seen = g_hash_table_new(NULL, NULL); g_autoptr(GError) e = NULL; gboolean h2 = c < 2 || !strcmp(a[1], "h2");
	g_autoptr(GTlsCertificate) cert = g_tls_certificate_new_from_files(a[2], a[3], &e); if (!cert) { g_printerr("%s\n", e->message); return 2; }
	SoupServer *s = soup_server_new("tls-certificate", cert, NULL); soup_server_add_handler(s, NULL, handler, NULL, NULL);
	if (!soup_server_listen_local(s, 0, SOUP_SERVER_LISTEN_HTTPS | SOUP_SERVER_LISTEN_IPV4_ONLY, &e)) { g_printerr("%s\n", e->message); return 2; }
	GSList *l = soup_server_get_uris(s); g_autofree char *uri = g_uri_to_string(l->data);
	SoupSession *x = soup_session_new_with_options("max-conns", 17, "max-conns-per-host", 6, NULL);       /* (as WebKit has it) */
	if (!h2) g_setenv("SOUP_FORCE_HTTP1", "1", TRUE);
	gint64 t0;
	send_(x, "GET", uri); round_("a page"); t0 = g_get_monotonic_time();
	for (int i = 0; i < 10; i++) { send_(x, "POST", uri); round_(i == 9 ? "ten POSTs, one after the other" : "  one POST"); }
	for (int i = 0; i < 5; i++) { send_(x, "GET", uri); send_(x, "POST", uri); }
	round_("five GETs and five POSTs at once");
	send_(x, "GET", uri); int n = round_("one more GET");
	g_print("%.0f ms, %d served, %d bodies wrong\n", (g_get_monotonic_time() - t0) / 1000.0, served, bodies_wrong); return failed || bodies_wrong || served != 22 || (h2 ? n != 1 : n < 11);
}
