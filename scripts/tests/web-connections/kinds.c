/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A libsoup session that does what kinds.py tells it, a line at a time, and answers with a line:
 *   get URL [URL...]   each over a new connection, all at once: "4" or "6", the kind of address it went to, and the milliseconds; "-" and why it failed
 *   sync URL           the same, one that blocks
 *   stop URL MS        given up after so long: the milliseconds until that was over
 *   sleep SECONDS      the program's own clock_gettime() stands in for it
 *   idle SECONDS       the same, but awake: both clocks go on
 *   proxy URL|direct   a new session with this proxy, or none
 *   ca FILE            certificates are looked at, by this authority */
#define _GNU_SOURCE
#include <libsoup/soup.h>
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
static gint64 slept, idle;
int clock_gettime(clockid_t c, struct timespec *t);
__attribute__((visibility("default"))) int clock_gettime(clockid_t c, struct timespec *t) { static int (*real)(clockid_t, struct timespec *); if (!real) real = dlsym(RTLD_NEXT, sizeof(time_t) > sizeof(long) ? "__clock_gettime64" : "clock_gettime"); int r = real(c, t); if (c == CLOCK_BOOTTIME) t->tv_sec += slept + idle; if (c == CLOCK_MONOTONIC) t->tv_sec += idle; return r; }
static SoupSession *x; static GMainLoop *loop; static GString *out; static int left; static GTlsDatabase *ca;
typedef struct { SoupMessage *m; gint64 t0; char **say; } One;
static void session(const char *proxy)
{
	g_clear_object(&x); x = soup_session_new_with_options("max-conns", 17, "max-conns-per-host", 6, NULL);       /* (as WebKit has it) */
	if (proxy) { g_autoptr(GProxyResolver) r = g_simple_proxy_resolver_new(proxy, NULL); soup_session_set_proxy_resolver(x, r); }
	if (ca) soup_session_set_tls_database(x, ca);
}
static char *said(SoupMessage *m, GError *e, gint64 t0)
{
	GSocketAddress *a = soup_message_get_remote_address(m); int ms = (g_get_monotonic_time() - t0) / 1000;
	if (e || soup_message_get_status(m) != 200) return g_strdup_printf("- %d %s", ms, e ? e->message : soup_message_get_reason_phrase(m));
	return g_strdup_printf("%s %d", G_IS_PROXY_ADDRESS(a) ? "p" : g_socket_address_get_family(a) == G_SOCKET_FAMILY_IPV6 ? "6" : "4", ms);
}
static void done(GObject *o, GAsyncResult *r, gpointer u)
{
	One *n = u; g_autoptr(GError) e = NULL; g_autoptr(GBytes) b = soup_session_send_and_read_finish(SOUP_SESSION(o), r, &e);
	*n->say = said(n->m, e, n->t0); g_object_unref(n->m); g_free(n); if (!--left) g_main_loop_quit(loop);
}
static gboolean stop(gpointer c) { g_cancellable_cancel(c); return FALSE; }
static SoupMessage *asks(const char *uri) { SoupMessage *m = soup_message_new("GET", uri); soup_message_add_flags(m, SOUP_MESSAGE_NEW_CONNECTION); return m; }
int main(void)
{
	char line[4096]; loop = g_main_loop_new(NULL, FALSE); out = g_string_new(NULL); session(NULL);
	while (fgets(line, sizeof line, stdin)) {
		g_auto(GStrv) w = g_strsplit(g_strstrip(line), " ", -1); int n = g_strv_length(w) - 1; g_string_truncate(out, 0);
		if (!strcmp(w[0], "get") || !strcmp(w[0], "stop")) {
			g_autoptr(GCancellable) c = NULL; int many = n; if (w[0][0] == 's') { c = g_cancellable_new(); g_timeout_add(atoi(w[2]), stop, c); many = 1; }
			char **say = g_new0(char *, many + 1);
			for (int i = 0; i < many; i++) { One *o = g_new0(One, 1); o->m = asks(w[i + 1]); o->t0 = g_get_monotonic_time(); o->say = &say[i]; left++; soup_session_send_and_read_async(x, o->m, 0, c, done, o); }
			g_main_loop_run(loop); g_autofree char *all = g_strjoinv("; ", say); g_string_assign(out, all); g_strfreev(say);
		} else if (!strcmp(w[0], "sync")) {
			g_autoptr(SoupMessage) m = asks(w[1]); g_autoptr(GError) e = NULL; gint64 t0 = g_get_monotonic_time(); g_autoptr(GBytes) b = soup_session_send_and_read(x, m, NULL, &e); g_autofree char *s = said(m, e, t0); g_string_assign(out, s);
		} else if (!strcmp(w[0], "sleep")) { slept += atoi(w[1]); g_string_assign(out, "ok"); }
		else if (!strcmp(w[0], "idle")) { idle += atoi(w[1]); g_string_assign(out, "ok"); }
		else if (!strcmp(w[0], "proxy")) { session(strcmp(w[1], "direct") ? w[1] : NULL); g_string_assign(out, "ok"); }
		else if (!strcmp(w[0], "ca")) { ca = g_tls_file_database_new(w[1], NULL); session(NULL); g_string_assign(out, ca ? "ok" : "no"); }
		else if (!strcmp(w[0], "turn")) { while (g_main_context_iteration(NULL, FALSE)); g_string_assign(out, "ok"); }      /* (what the network monitor has to say) */
		puts(out->str); fflush(stdout);
	}
	g_clear_object(&x); return 0;
}
