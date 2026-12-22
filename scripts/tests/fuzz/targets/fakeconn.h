/* A server that says whatever the input is, and takes whatever it's told: tls.c's
 * connections, without a network. */
#include "mail.h"
struct Conn { const char *d; gsize n, pos; };
static Conn the_conn;
Conn *conn_open(const char *h, int p, gboolean tls, int t, GError **e) { (void)h; (void)p; (void)tls; (void)t; (void)e; return &the_conn; }
gboolean conn_starttls(Conn *c, GError **e) { (void)c; (void)e; return TRUE; }
void conn_close(Conn *c) { (void)c; }
void conn_wake(Conn *c) { (void)c; }
gboolean conn_woken(Conn *c) { (void)c; return FALSE; }
const char *conn_tls_summary(Conn *c) { (void)c; return ""; }
gboolean conn_write(Conn *c, const void *b, gsize n, GError **e) { (void)c; (void)b; (void)n; (void)e; return TRUE; }
gboolean conn_printf(Conn *c, GError **e, const char *f, ...) { (void)c; (void)e; (void)f; return TRUE; }
static gboolean gone(GError **e) { g_set_error(e, MAIL_ERROR, MAIL_ERR_NET, "gone"); return FALSE; }
gboolean conn_read_line(Conn *c, GString *out, int t, GError **e)
{
	(void)t;
	/* a new buffer each time, so that a pointer kept into the old one is caught */
	g_free(out->str);
	out->str = g_malloc0(1);
	out->len = 0;
	out->allocated_len = 1;
	if (c->pos >= c->n)
		return gone(e);
	const char *s = c->d + c->pos, *nl = memchr(s, '\n', c->n - c->pos);
	gsize n = nl ? (gsize)(nl - s) : c->n - c->pos;
	c->pos += n + (nl != NULL);
	if (n && s[n - 1] == '\r')
		n--;
	g_free(out->str);
	out->str = g_malloc(n + 1);
	memcpy(out->str, s, n);
	out->str[n] = 0;
	out->len = n;
	out->allocated_len = n + 1;
	return TRUE;
}
gboolean conn_read_bytes(Conn *c, GString *out, gsize n, GError **e)
{
	if (n > c->n - c->pos)
		return gone(e);
	g_string_append_len(out, c->d + c->pos, n);
	c->pos += n;
	return TRUE;
}
char *oauth_json_get(const char *j, const char *k) { (void)j; (void)k; return NULL; }
GQuark mail_error_quark(void) { return g_quark_from_static_string("mail"); }
