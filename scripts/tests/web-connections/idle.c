/* SPDX-License-Identifier: GPL-2.0-or-later */
/* What a session does with a connection that has been idle, or that the computer has slept on. idle CERT KEY ; the program's own clock_gettime() stands in for the sleep. */
#define _GNU_SOURCE
#include <libsoup/soup.h>
#include <string.h>
#include <time.h>
#include <sys/syscall.h>
#include <unistd.h>
static gint64 slept; /* seconds */
int clock_gettime(clockid_t c, struct timespec *t);
#include <dlfcn.h>
__attribute__((visibility("default"))) int clock_gettime(clockid_t c, struct timespec *t) { static int (*real)(clockid_t, struct timespec *); if (!real) real = dlsym(RTLD_NEXT, sizeof(time_t) > sizeof(long) ? "__clock_gettime64" : "clock_gettime"); int r = real(c, t); if (c == CLOCK_BOOTTIME) t->tv_sec += slept; return r; }
static GHashTable *seen; static int bad; static GMainLoop *loop; static int left;
static void handler(SoupServer *s, SoupServerMessage *m, const char *path, GHashTable *q, gpointer u) { (void)s; (void)q; (void)u; (void)path; g_hash_table_add(seen, GINT_TO_POINTER((int)g_inet_socket_address_get_port(G_INET_SOCKET_ADDRESS(soup_server_message_get_remote_address(m)))));
	soup_server_message_set_status(m, 200, NULL); soup_server_message_set_response(m, "text/plain", SOUP_MEMORY_STATIC, "ok", 2); }
static void done(GObject *o, GAsyncResult *r, gpointer m) { g_autoptr(GError) e = NULL; g_autoptr(GBytes) b = soup_session_send_and_read_finish(SOUP_SESSION(o), r, &e); if (e || soup_message_get_status(m) != 200) { bad++; g_print("  failed: %s\n", e ? e->message : "?"); } g_object_unref(m); if (!--left) g_main_loop_quit(loop); }
static gboolean yes(SoupMessage *m, GTlsCertificate *c, GTlsCertificateFlags f, gpointer u) { (void)m; (void)c; (void)f; (void)u; return TRUE; }
static SoupSession *x; static char *uri;
static void ask(const char *method, const char *what, int expected) { SoupMessage *m = soup_message_new(method, uri); g_signal_connect(m, "accept-certificate", G_CALLBACK(yes), NULL); left = 1; soup_session_send_and_read_async(x, m, 0, NULL, done, m); g_main_loop_run(loop); int n = g_hash_table_size(seen); if (n != expected) bad++; g_print("%-62s %d connections in all: %s\n", what, n, n == expected ? "ok" : "BAD"); }
static gboolean quit(gpointer u) { (void)u; g_main_loop_quit(loop); return FALSE; }
static void wait_(int s) { g_timeout_add(s * 1000, quit, NULL); g_main_loop_run(loop); }
int main(int n, char **a)
{
	(void)n; g_setenv("SOUP_SERVER_HTTP2", "1", TRUE); loop = g_main_loop_new(NULL, FALSE); seen = g_hash_table_new(NULL, NULL); g_autoptr(GTlsCertificate) cert = g_tls_certificate_new_from_files(a[1], a[2], NULL);
	SoupServer *s = soup_server_new("tls-certificate", cert, NULL); soup_server_add_handler(s, NULL, handler, NULL, NULL); soup_server_listen_local(s, 0, SOUP_SERVER_LISTEN_HTTPS | SOUP_SERVER_LISTEN_IPV4_ONLY, NULL); GSList *l = soup_server_get_uris(s); uri = g_uri_to_string(l->data);
	x = soup_session_new_with_options("max-conns", 17, "max-conns-per-host", 6, "idle-timeout", 115, NULL);
	ask("GET", "a page", 1); ask("POST", "a POST at once", 1); wait_(5); ask("POST", "a POST after 5 s", 1); wait_(12); ask("GET", "a page after 12 s", 1); wait_(12); ask("POST", "a POST after 12 s: a connection of its own", 2);
	slept += 5; ask("GET", "a page after 5 s of sleep", 2); slept += 60; ask("GET", "a page after a minute of sleep: a new connection", 3); ask("GET", "one more page: that new one", 3); ask("POST", "a POST: that new one", 3); slept += 3600; ask("POST", "a POST after an hour of sleep: a new connection", 4);
	g_print("%s\n", bad ? "FAILED" : "all right"); return bad != 0;
}
