/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A page sends a GET and then a POST over the same HTTP/2 connection, and the server, ours with nghttp2, does with the POST's stream what CASE says:
 *   take      answers it                                                        the POST has to arrive once
 *   refuse    RST_STREAM(REFUSED_STREAM): it wasn't looked at                   sent again, whole; taken once
 *   goaway    GOAWAY that names the GET as the last stream seen, then closes    sent again, on a new connection; taken once
 *   earlier   GOAWAY a moment before the POST is sent                           a new connection from the start; taken once
 *   polite    GOAWAY that names the POST as the last stream seen, while its body comes; answered 300 ms later      once, on this connection
 *   polite2   the same with GOAWAY's highest number first, then the real one, as nginx and others do               once, on this connection
 *   fatal     GOAWAY(INTERNAL_ERROR) that names the POST, once it has come whole                                    an error, and never a second time
 *   cut       the connection just ends once the POST has come whole             an error, and never a second time
 *   reset     RST_STREAM(INTERNAL_ERROR)                                        an error, and never a second time */
#include <libsoup/soup.h>
#include <nghttp2/nghttp2.h>
#include <string.h>
static const char *what; static GTlsCertificate *cert; static int port, conns, posts_whole, posts_seen, bad_body, said;
typedef struct { GIOStream *io; nghttp2_session *s; int32_t post; gsize body; gboolean close; } C;
static nghttp2_ssize out(nghttp2_session *s, const uint8_t *d, size_t n, int f, void *u) { (void)s; (void)f; gsize w; C *c = u; return g_output_stream_write_all(g_io_stream_get_output_stream(c->io), d, n, &w, NULL, NULL) ? (nghttp2_ssize)w : NGHTTP2_ERR_CALLBACK_FAILURE; }
static nghttp2_ssize two(nghttp2_session *s, int32_t id, uint8_t *b, size_t n, uint32_t *f, nghttp2_data_source *src, void *u) { (void)s; (void)id; (void)n; (void)src; (void)u; memcpy(b, "ok", 2); *f |= NGHTTP2_DATA_FLAG_EOF; return 2; }
static void answer(C *c, int32_t id) { nghttp2_nv h[] = {{(uint8_t *)":status", (uint8_t *)"200", 7, 3, 0}, {(uint8_t *)"content-type", (uint8_t *)"text/plain", 12, 10, 0}}; nghttp2_data_provider2 p = {.read_callback = two}; nghttp2_submit_response2(c->s, id, h, 2, &p); }
static int header(nghttp2_session *s, const nghttp2_frame *f, const uint8_t *n, size_t nl, const uint8_t *v, size_t vl, uint8_t fl, void *u) { (void)s; (void)fl; C *c = u; if (nl == 7 && !memcmp(n, ":method", 7) && vl == 4 && !memcmp(v, "POST", 4)) { c->post = f->hd.stream_id; c->body = 0; posts_seen++; } return 0; }
static int chunk(nghttp2_session *s, uint8_t fl, int32_t id, const uint8_t *d, size_t n, void *u) { (void)s; (void)fl; C *c = u; if (id == c->post) { for (size_t i = 0; i < n; i++) if (d[i] != 'x') bad_body++; c->body += n; } return 0; }
static int frame(nghttp2_session *s, const nghttp2_frame *f, void *u)
{
	C *c = u; int32_t id = f->hd.stream_id; gboolean end = f->hd.flags & NGHTTP2_FLAG_END_STREAM;
	if (f->hd.type != NGHTTP2_HEADERS && f->hd.type != NGHTTP2_DATA) return 0;
	if (id != c->post) { if (end) { answer(c, id); if (!strcmp(what, "earlier") && conns == 1) { nghttp2_session_send(s); nghttp2_submit_goaway(s, 0, id, NGHTTP2_NO_ERROR, NULL, 0); c->close = TRUE; } } return 0; }
	if (conns == 1 && !said && f->hd.type == NGHTTP2_HEADERS && (!strcmp(what, "refuse") || !strcmp(what, "goaway"))) { said = 1; if (what[0] == 'r') nghttp2_submit_rst_stream(s, 0, id, NGHTTP2_REFUSED_STREAM); else { nghttp2_submit_goaway(s, 0, 1, NGHTTP2_NO_ERROR, NULL, 0); c->close = TRUE; } return 0; }
	if (f->hd.type == NGHTTP2_HEADERS && conns == 1 && g_str_has_prefix(what, "polite")) { if (what[6]) nghttp2_submit_shutdown_notice(s); nghttp2_submit_goaway(s, 0, id, NGHTTP2_NO_ERROR, NULL, 0); return 0; }
	if (!end) return 0;
	if (g_str_has_prefix(what, "polite")) { nghttp2_session_send(s); g_usleep(300000); }
	posts_whole++; if (c->body != 200000) bad_body++;
	if (!strcmp(what, "fatal")) { nghttp2_submit_goaway(s, 0, id, NGHTTP2_INTERNAL_ERROR, NULL, 0); c->close = TRUE; return 0; }
	if (!strcmp(what, "cut")) return NGHTTP2_ERR_CALLBACK_FAILURE;
	if (!strcmp(what, "reset")) nghttp2_submit_rst_stream(s, 0, id, NGHTTP2_INTERNAL_ERROR); else answer(c, id);
	return 0;
}
static gpointer serve(gpointer x)
{
	C c = {0}; g_autoptr(GError) e = NULL; GIOStream *t = g_tls_server_connection_new(x, cert, &e); const char *alpn[] = {"h2", NULL}; g_tls_connection_set_advertised_protocols(G_TLS_CONNECTION(t), alpn);
	if (!g_tls_connection_handshake(G_TLS_CONNECTION(t), NULL, &e)) { g_printerr("server: %s\n", e->message); return NULL; }
	conns++; c.io = t; nghttp2_session_callbacks *k; nghttp2_session_callbacks_new(&k); nghttp2_session_callbacks_set_send_callback2(k, out); nghttp2_session_callbacks_set_on_header_callback(k, header);
	nghttp2_session_callbacks_set_on_data_chunk_recv_callback(k, chunk); nghttp2_session_callbacks_set_on_frame_recv_callback(k, frame); nghttp2_session_server_new(&c.s, k, &c);
	nghttp2_settings_entry v = {NGHTTP2_SETTINGS_INITIAL_WINDOW_SIZE, 1 << 20}; nghttp2_submit_settings(c.s, 0, &v, 1); nghttp2_session_send(c.s); uint8_t b[16384]; gssize n;
	while ((n = g_input_stream_read(g_io_stream_get_input_stream(t), b, sizeof b, NULL, NULL)) > 0) { if (nghttp2_session_mem_recv2(c.s, b, n) < 0 || nghttp2_session_send(c.s)) break; if (c.close) { g_usleep(what[0] == 'e' ? 100000 : 300000); break; } }
	g_socket_close(g_socket_connection_get_socket(x), NULL); return NULL;
}
static gpointer listen_(gpointer l) { GSocketConnection *c; while ((c = g_socket_listener_accept(l, NULL, NULL, NULL))) g_thread_unref(g_thread_new("c", serve, c)); return NULL; }
static gboolean yes(SoupMessage *m, GTlsCertificate *c, GTlsCertificateFlags f, gpointer u) { (void)m; (void)c; (void)f; (void)u; return TRUE; }
static void again(SoupMessage *m, gpointer b) { g_autoptr(GInputStream) i = g_memory_input_stream_new_from_bytes(b); soup_message_set_request_body(m, "text/plain", i, g_bytes_get_size(b)); }
static GMainLoop *loop; static char *result;
static void done(GObject *o, GAsyncResult *r, gpointer m) { g_autoptr(GError) e = NULL; g_autoptr(GBytes) b = soup_session_send_and_read_finish(SOUP_SESSION(o), r, &e); g_free(result); result = e ? g_strdup_printf("error: %s", e->message) : g_strdup_printf("%d", soup_message_get_status(m)); g_main_loop_quit(loop); }
static gboolean late(gpointer u) { (void)u; g_free(result); result = g_strdup("NOTHING after 8 s"); g_main_loop_quit(loop); return FALSE; }
int main(int n, char **a)
{
	(void)n; what = a[1]; loop = g_main_loop_new(NULL, FALSE); cert = g_tls_certificate_new_from_files(a[2], a[3], NULL); GSocketListener *l = g_socket_listener_new(); port = g_socket_listener_add_any_inet_port(l, NULL, NULL); g_thread_unref(g_thread_new("l", listen_, l));
	SoupSession *s = soup_session_new_with_options("max-conns", 17, "max-conns-per-host", 6, NULL); g_autofree char *uri = g_strdup_printf("https://127.0.0.1:%d/", port);
	SoupMessage *g = soup_message_new("GET", uri); g_signal_connect(g, "accept-certificate", G_CALLBACK(yes), NULL); soup_session_send_and_read_async(s, g, 0, NULL, done, g); g_main_loop_run(loop); g_print("%-8s GET %s; ", what, result);
	if (what[0] == 'e') { g_timeout_add(400, (GSourceFunc)(void (*)(void))g_main_loop_quit, loop); g_main_loop_run(loop); }
	char *d = g_malloc(200000); memset(d, 'x', 200000); GBytes *b = g_bytes_new_take(d, 200000); SoupMessage *p = soup_message_new("POST", uri); g_signal_connect(p, "accept-certificate", G_CALLBACK(yes), NULL); g_signal_connect(p, "restarted", G_CALLBACK(again), b); again(p, b);
	guint t = g_timeout_add(8000, late, NULL); soup_session_send_and_read_async(s, p, 0, NULL, done, p); g_main_loop_run(loop); (void)t; g_usleep(200000);
	gboolean error = what[0] == 'c' || what[0] == 'f' || !strcmp(what, "reset"), ok = (error ? g_str_has_prefix(result, "error") : !strcmp(result, "200")) && posts_whole == 1 && !bad_body;
	g_print("POST %s; %d connections, the POST begun %d times, taken whole %d times, wrong bodies %d: %s\n", result, conns, posts_seen, posts_whole, bad_body, ok ? "ok" : "BAD"); return !ok;
}
