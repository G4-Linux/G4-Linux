/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The POP3 protocol, as a client: RFC 1939, with CAPA and pipelining (RFC 2449), STLS (RFC 2595), signing in with SASL
 * (RFC 5034: PLAIN, or an access token by XOAUTH2 or OAUTHBEARER), and the reasons a server gives for a no (RFC 2449, 3206).
 * What's done with the messages is popbox.c's. They're only read: the command that removes one from the server isn't here at all,
 * so nothing that goes wrong anywhere else in Mail can send it.
 *
 * As everywhere in Mail, nothing is said before the connection is encrypted: TLS from the first byte (995), or STLS (110).
 * A password goes by SASL PLAIN or USER and PASS, whichever the server offers; APOP only where it offers neither.
 *
 * A message is given on as it comes, in pieces, so it can be of any size, with lines of any length and any bytes in it. It
 * ends with a line that has only a dot. Servers that send bare line feeds are understood; but in a message that has proper
 * line ends, a dot after a bare line feed may be the message's own. Then the server is asked something else: if its answer
 * comes next, the message was over. Such a connection isn't used any further (pop_doubtful): should that have been wrong,
 * no other message is mistaken for the next. */
#include "mail.h"
#include "g4tr.h"

#define MOST 200000             /* messages in a mailbox: no more than that is believed */

struct Pop {
	Conn *c;
	GString *line;
	char *host, *stamp;     /* (the greeting's <...@...>, for APOP) */
	int port, delay;
	char *sasl;             /* " PLAIN XOAUTH2 " */
	gboolean capa, user, top, uidl, stls, pipelining;
	guint asked;            /* commands sent and not answered yet */
	gboolean broken, doubtful;
};

static void log_line(const char *dir, const char *line)
{
	if (mail_debug)
		dbg("%s %.72s", dir, line);     /* (answers and commands only: never message text) */
}

/* ---- What a server's no means ---- */

static gboolean has_word(const char *low, const char *const *words)
{
	for (; *words; words++)
		if (strstr(low, *words))
			return TRUE;
	return FALSE;
}

/* [AUTH], [IN-USE]... where a server gives reasons; most don't, and then by its words. While signing in, a mailbox that's in
 * use mustn't look like a wrong password. */
int pop_refusal(const char *text, gboolean signing_in)
{
	char *low = g_ascii_strdown(text, -1);
	static const char *const AUTH[] = {"[auth]", NULL};
	static const char *const BUSY[] = {"[in-use]", "[login-delay", "[sys/temp]", NULL};
	static const char *const PERM[] = {"[sys/perm]", NULL};
	static const char *const IN_USE[] = {"in use", "maildrop lock", "mailbox lock", "maildrop already", "mailbox already", "lock maildrop",
					     "lock mailbox", "lock the mail", "locked by", "already locked", "is locked by", "another session", "another pop",
					     "too many connections", "too many sessions", "too frequent", "too soon", "minimum interval", "login delay", NULL};
	static const char *const PASSWORD[] = {"password", "credential", "authentic", "username", "user name", "invalid", "incorrect", "denied", NULL};
	static const char *const LATER[] = {"temporar", "try again later", "try later", "unavailable", "busy", NULL};
	int code = has_word(low, AUTH)     ? MAIL_ERR_AUTH
		 : has_word(low, BUSY)     ? MAIL_ERR_BUSY
		 : has_word(low, PERM)     ? MAIL_ERR_PROTO
		 : !signing_in             ? MAIL_ERR_PROTO
		 : has_word(low, IN_USE)   ? MAIL_ERR_BUSY
		 : has_word(low, PASSWORD) ? MAIL_ERR_AUTH
		 : has_word(low, LATER)    ? MAIL_ERR_BUSY : MAIL_ERR_AUTH;
	g_free(low);
	return code;
}

/* ---- Commands and their answers ---- */

static gboolean read_line(Pop *p, GError **err)
{
	if (!p->broken && conn_read_line(p->c, p->line, -1, err))
		return TRUE;
	if (p->broken && err && !*err)
		g_set_error(err, MAIL_ERROR, MAIL_ERR_NET, _("The connection broke."));
	p->broken = TRUE;
	return FALSE;
}

static gboolean send_line(Pop *p, const char *line, const char *shown, GError **err)
{
	log_line("C:", shown);
	if (!p->broken && conn_printf(p->c, err, "%s\r\n", line)) {
		p->asked++;
		return TRUE;
	}
	if (p->broken && err && !*err)
		g_set_error(err, MAIL_ERROR, MAIL_ERR_NET, _("The connection broke."));
	p->broken = TRUE;
	return FALSE;
}

/* Is the line that's been read a yes? For -ERR what the server says is the error, and the connection is still good. */
static gboolean said_yes(Pop *p, gboolean signing_in, GError **err)
{
	const char *l = p->line->str;
	log_line("S:", l);
	if (p->asked)
		p->asked--;
	if (!g_ascii_strncasecmp(l, "+OK", 3))
		return TRUE;
	if (g_ascii_strncasecmp(l, "-ERR", 4)) {
		p->broken = TRUE;
		g_set_error(err, MAIL_ERROR, MAIL_ERR_PROTO, _("%s gave an answer Mail doesn’t understand."), p->host);
		return FALSE;
	}
	char *say = g_utf8_make_valid(l + 4, -1);
	g_strstrip(say);
	int code = pop_refusal(say, signing_in);
	if (code == MAIL_ERR_BUSY)
		g_set_error(err, MAIL_ERROR, code, _("The mailbox at %s can’t be opened just now: %s"), p->host, *say ? say : "-ERR");
	else if (*say)
		g_set_error_literal(err, MAIL_ERROR, code, say);
	else if (signing_in)
		g_set_error(err, MAIL_ERROR, code, _("%s refused to log in."), p->host);
	else
		g_set_error(err, MAIL_ERROR, code, _("%s refused, without saying why."), p->host);
	g_free(say);
	return FALSE;
}

static gboolean answer(Pop *p, gboolean signing_in, GError **err)
{
	return read_line(p, err) && said_yes(p, signing_in, err);
}

static gboolean command(Pop *p, const char *line, GError **err)
{
	return send_line(p, line, line, err) && answer(p, FALSE, err);
}

/* A list's next line (without the dot it was given if it began with one). *END: that was the last. */
static gboolean list_line(Pop *p, gboolean *end, GError **err)
{
	if (!read_line(p, err))
		return FALSE;
	*end = !strcmp(p->line->str, ".") && p->line->len == 1;
	if (!*end && p->line->str[0] == '.')
		g_string_erase(p->line, 0, 1);
	return TRUE;
}

/* What the server can do. One that doesn't know the question is an old one, not a broken one. */
static gboolean ask_capa(Pop *p, GError **err)
{
	GError *e = NULL;
	p->capa = p->user = p->top = p->uidl = p->stls = p->pipelining = FALSE;
	g_clear_pointer(&p->sasl, g_free);
	if (!command(p, "CAPA", &e)) {
		if (p->broken) {
			g_propagate_error(err, e);
			return FALSE;
		}
		g_error_free(e);
		return TRUE;
	}
	p->capa = TRUE;
	GString *sasl = g_string_new(" ");
	gboolean end = FALSE;
	for (int i = 0; i < 1000; i++) {
		if (!list_line(p, &end, err)) {
			g_string_free(sasl, TRUE);
			return FALSE;
		}
		if (end)
			break;
		char *l = g_ascii_strup(p->line->str, -1);
		g_strstrip(l);
		log_line("S:", l);
		if (!strcmp(l, "USER"))
			p->user = TRUE;
		else if (!strcmp(l, "TOP"))
			p->top = TRUE;
		else if (!strcmp(l, "UIDL"))
			p->uidl = TRUE;
		else if (!strcmp(l, "STLS"))
			p->stls = TRUE;
		else if (!strcmp(l, "PIPELINING"))
			p->pipelining = TRUE;
		else if (g_str_has_prefix(l, "LOGIN-DELAY "))
			p->delay = CLAMP(atoi(l + 12), 0, 86400);
		else if (g_str_has_prefix(l, "SASL "))
			g_string_append_printf(sasl, "%s ", l + 5);
		g_free(l);
	}
	p->sasl = g_string_free(sasl, FALSE);
	if (!end) {
		p->broken = TRUE;
		g_set_error(err, MAIL_ERROR, MAIL_ERR_PROTO, _("%s gave an answer Mail doesn’t understand."), p->host);
	}
	return end;
}

static gboolean has_sasl(Pop *p, const char *mech)
{
	char *w = g_strdup_printf(" %s ", mech);
	gboolean yes = p->sasl && strstr(p->sasl, w);
	g_free(w);
	return yes;
}

/* ---- Signing in ---- */

/* AUTH, and what goes with it when the server says to go on (never on the same line: that may be 255 bytes at most, and tokens
 * are longer). *REFUSED: it said no before it was given anything. */
static gboolean sasl(Pop *p, const char *mech, const char *b64, const char *give_up, gboolean *refused, GError **err)
{
#define GO_ON (p->line->str[0] == '+' && g_ascii_strncasecmp(p->line->str, "+OK", 3))
	char *c = g_strdup_printf("AUTH %s", mech);
	gboolean ok = send_line(p, c, c, err) && read_line(p, err);
	g_free(c);
	if (ok && !GO_ON) {
		*refused = TRUE;
		if (said_yes(p, TRUE, err))
			g_set_error(err, MAIL_ERROR, MAIL_ERR_AUTH, _("%s refused to log in."), p->host);
		return FALSE;
	}
	ok = ok && conn_printf(p->c, err, "%s\r\n", b64) && read_line(p, err);
	if (ok && GO_ON) {
		/* a token refused: why, in JSON; and then the no */
		dbg("%s: the sign-in was refused", p->host);
		ok = conn_printf(p->c, err, "%s\r\n", give_up);
		if (ok && answer(p, TRUE, err))
			g_set_error(err, MAIL_ERROR, MAIL_ERR_AUTH, _("%s refused the sign-in token."), p->host);
		return FALSE;
	}
#undef GO_ON
	return ok && said_yes(p, TRUE, err);
}

static gboolean sign_in_token(Pop *p, const char *user, const char *token, GError **err)
{
	gboolean xo = has_sasl(p, "XOAUTH2"), ob = has_sasl(p, "OAUTHBEARER"), refused = FALSE;
	if (!xo && !ob) {
		g_set_error(err, MAIL_ERROR, MAIL_ERR_AUTH, _("%s doesn’t take a sign-in token (no XOAUTH2 or OAUTHBEARER)."), p->host);
		return FALSE;
	}
	char *raw = xo ? g_strdup_printf("user=%s\001auth=Bearer %s\001\001", user, token)
		       : g_strdup_printf("n,a=%s,\001host=%s\001port=%d\001auth=Bearer %s\001\001", user, p->host, p->port, token);
	char *b = g_base64_encode((guchar *)raw, strlen(raw));
	wipe_free(raw);
	gboolean ok = sasl(p, xo ? "XOAUTH2" : "OAUTHBEARER", b, xo ? "" : "AQ==", &refused, err);
	wipe_free(b);
	return ok;
}

static gboolean sign_in_apop(Pop *p, const char *user, const char *pass, GError **err)
{
	char *both = g_strconcat(p->stamp, pass, NULL);
	char *md5 = g_compute_checksum_for_string(G_CHECKSUM_MD5, both, -1);
	char *c = g_strdup_printf("APOP %s %s", user, md5);
	gboolean ok = send_line(p, c, "APOP ***", err) && answer(p, TRUE, err);
	wipe_free(both);
	wipe_free(c);
	wipe_free(md5);
	return ok;
}

static gboolean sign_in(Pop *p, const char *user, const char *pass, GError **err)
{
	GError *e = NULL;
	gboolean ok, refused = FALSE;
	if (strpbrk(user, "\r\n") || strpbrk(pass, "\r\n")) {   /* (it would be a command of its own) */
		g_set_error(err, MAIL_ERROR, MAIL_ERR_AUTH, _("%s refused to log in."), p->host);
		return FALSE;
	}
	if (has_sasl(p, "PLAIN")) {
		gsize ul = strlen(user), pl = strlen(pass);
		guchar *raw = g_malloc0(ul + pl + 2);
		memcpy(raw + 1, user, ul);
		memcpy(raw + ul + 2, pass, pl);
		char *b = g_base64_encode(raw, ul + pl + 2);
		memset(raw, 0, ul + pl + 2);
		g_free(raw);
		ok = sasl(p, "PLAIN", b, "*", &refused, &e);
		wipe_free(b);
		if (ok || !refused || p->broken) {
			if (e)
				g_propagate_error(err, e);
			return ok;
		}
		g_clear_error(&e);              /* (offered, and then not known: the older way) */
	}
	if (p->capa && !p->user && !refused && p->stamp)
		return sign_in_apop(p, user, pass, err);
	char *c = g_strdup_printf("USER %s", user);
	ok = send_line(p, c, "USER ***", &e) && answer(p, TRUE, &e);
	g_free(c);
	if (ok) {
		c = g_strdup_printf("PASS %s", pass);
		ok = send_line(p, c, "PASS ***", &e) && answer(p, TRUE, &e);
		wipe_free(c);
	} else if (!p->broken && p->stamp && e->code != MAIL_ERR_BUSY) {
		g_clear_error(&e);              /* (it doesn't take USER) */
		return sign_in_apop(p, user, pass, err);
	}
	if (e)
		g_propagate_error(err, e);
	return ok;
}

/* The greeting's time stamp, if it's one: "<1896.697170952@dbc.mtview.ca.us>". (Anything else could be somebody in between
 * asking for the answer to a sum of theirs.) */
static char *stamp_of(const char *line)
{
	const char *a = strchr(line, '<'), *b = a ? strchr(a, '>') : NULL;
	const char *at = a ? strchr(a, '@') : NULL;
	if (!b || !at || at > b || at == a + 1 || at + 1 == b)
		return NULL;
	for (const char *c = a; c <= b; c++)
		if ((guchar)*c <= 0x20 || (guchar)*c >= 0x7f || (c > a && *c == '<'))
			return NULL;
	return g_strndup(a, b - a + 1);
}

Pop *pop_connect(const char *host, int port, gboolean tls, const char *user, const char *secret, gboolean bearer, GError **err)
{
	Pop *p = g_new0(Pop, 1);
	p->line = g_string_new(NULL);
	p->host = g_strdup(host);
	p->port = port;
	p->c = conn_open(host, port, tls, 60, err);
	if (!p->c || !read_line(p, err))
		goto fail;
	log_line("S:", p->line->str);
	if (g_ascii_strncasecmp(p->line->str, "+OK", 3)) {
		gboolean no = !g_ascii_strncasecmp(p->line->str, "-ERR", 4);
		char *say = g_utf8_make_valid(p->line->str, MIN(p->line->len, 200));
		if (no)
			g_set_error(err, MAIL_ERROR, MAIL_ERR_NET, _("%s isn’t taking connections: %s"), host, g_strstrip(say + 4));
		else
			g_set_error(err, MAIL_ERROR, MAIL_ERR_PROTO, _("%s doesn’t speak POP3 on port %d."), host, port);
		g_free(say);
		goto fail;
	}
	p->stamp = stamp_of(p->line->str);
	if (!ask_capa(p, err))
		goto fail;
	if (!tls) {
		/* STLS, or nothing. Anything said before it is forgotten after it. (One that doesn't say what it can do is asked.) */
		GError *e = NULL;
		if ((p->capa && !p->stls) || !command(p, "STLS", &e)) {
			if (e && p->broken) {
				g_propagate_error(err, e);
				goto fail;
			}
			g_clear_error(&e);
			g_set_error(err, MAIL_ERROR, MAIL_ERR_TLS,
				    _("%s doesn’t offer a secure connection on port %d (no STARTTLS). Mail only connects securely."), host, port);
			goto fail;
		}
		if (!conn_starttls(p->c, err) || !ask_capa(p, err))
			goto fail;
	}
	if (!secret) {
		g_set_error(err, MAIL_ERROR, MAIL_ERR_NO_PASSWORD, _("No password."));
		goto fail;
	}
	if (!(bearer ? sign_in_token(p, user, secret, err) : sign_in(p, user, secret, err)))
		goto fail;
	return p;
fail:
	pop_close(p);
	return NULL;
}

void pop_close(Pop *p)
{
	if (!p)
		return;
	conn_close(p->c);
	g_string_free(p->line, TRUE);
	g_free(p->host);
	g_free(p->stamp);
	g_free(p->sasl);
	g_free(p);
}

/* Done, and said so: the server gives the mailbox free at once. */
void pop_quit(Pop *p)
{
	GError *e = NULL;
	if (!p->asked && !command(p, "QUIT", &e))
		dbg("%s: QUIT: %s", p->host, e->message);
	g_clear_error(&e);
	pop_close(p);
}

void pop_wake(Pop *p) { if (p) conn_wake(p->c); }
const char *pop_tls_summary(Pop *p) { return conn_tls_summary(p->c); }
gboolean pop_usable(Pop *p) { return !p->broken; }
gboolean pop_doubtful(Pop *p) { return p->doubtful; }
gboolean pop_has_top(Pop *p) { return p->top || !p->capa; }
int pop_login_delay(Pop *p) { return p->delay; }
/* How many commands may be on their way at once. */
guint pop_window(Pop *p) { return p->pipelining ? 8 : 1; }

/* ---- The mailbox ---- */

gboolean pop_stat(Pop *p, guint *n, guint64 *size, GError **err)
{
	if (!command(p, "STAT", err))
		return FALSE;
	char *end = NULL;
	const char *s = p->line->str + 3;
	guint64 c = g_ascii_strtoull(s, &end, 10);
	if (end == s) {
		p->broken = TRUE;
		g_set_error(err, MAIL_ERROR, MAIL_ERR_PROTO, _("%s gave an answer Mail doesn’t understand."), p->host);
		return FALSE;
	}
	*n = (guint)MIN(c, MOST);
	*size = g_ascii_strtoull(end, NULL, 10);
	return TRUE;
}

/* UIDL's or LIST's lines: "NUMBER what". Lines that make no sense are passed over. */
static gboolean numbered(Pop *p, const char *cmd, void (*each)(guint num, const char *what, gpointer u), gpointer u, GError **err)
{
	if (!command(p, cmd, err))
		return FALSE;
	for (guint i = 0; i <= MOST; i++) {
		gboolean end;
		if (!list_line(p, &end, err))
			return FALSE;
		if (end)
			return TRUE;
		char *l = g_strchomp(p->line->str), *rest = NULL;
		guint64 n = g_ascii_isdigit(l[0]) ? g_ascii_strtoull(l, &rest, 10) : 0;
		if (n < 1 || n > MOST || (*rest != ' ' && *rest != '\t'))
			continue;
		while (*rest == ' ' || *rest == '\t')
			rest++;
		if (*rest)
			each((guint)n, rest, u);
	}
	p->broken = TRUE;
	g_set_error(err, MAIL_ERROR, MAIL_ERR_PROTO, _("%s gave an answer Mail doesn’t understand."), p->host);
	return FALSE;
}

static void a_uidl(guint num, const char *what, gpointer u)
{
	GPtrArray *a = u;
	if (num > a->len)
		g_ptr_array_set_size(a, (int)num);
	if (strlen(what) <= 500 && !a->pdata[num - 1])
		a->pdata[num - 1] = g_utf8_make_valid(what, -1);
}

static void a_size(guint num, const char *what, gpointer u)
{
	GArray *a = u;
	gint64 v = g_ascii_isdigit(*what) ? (gint64)g_ascii_strtoull(what, NULL, 10) : -1, none = -1;
	while (a->len < num)
		g_array_append_val(a, none);
	g_array_index(a, gint64, num - 1) = v;
}

/* Each message's own name on the server, by number less one (char*, NULL: it has none). NULL: with pop_usable, the server
 * doesn't do that. */
GPtrArray *pop_uidl(Pop *p, GError **err)
{
	GPtrArray *a = g_ptr_array_new_with_free_func(g_free);
	if (numbered(p, "UIDL", a_uidl, a, err))
		return a;
	g_ptr_array_unref(a);
	return NULL;
}

/* A server without them can't be asked what's new, and everything would come again each time. */
gboolean pop_no_names(const char *host, GError **err)
{
	g_set_error(err, MAIL_ERROR, MAIL_ERR_NO_UIDL, _("%s can’t tell Mail which messages are new, so Mail can’t receive its mail."), host);
	return FALSE;
}

/* Does the server have them? (Some refuse the list of an empty mailbox, though they do: that isn't a no.) */
gboolean pop_has_uidl(Pop *p, GError **err)
{
	guint n = 0;
	guint64 size;
	GPtrArray *a = pop_uidl(p, NULL);
	if (a)
		g_ptr_array_unref(a);
	return a || p->uidl || (pop_usable(p) && pop_stat(p, &n, &size, NULL) && !n) || pop_no_names(p->host, err);
}

GArray *pop_list(Pop *p, GError **err)   /* gint64: each one's size; -1: it isn't said */
{
	GArray *a = g_array_new(FALSE, FALSE, sizeof(gint64));
	if (numbered(p, "LIST", a_size, a, err))
		return a;
	g_array_unref(a);
	return NULL;
}

/* ---- Messages ---- */

gboolean pop_ask(Pop *p, PopVerb v, guint num, GError **err)
{
	char line[64];
	g_snprintf(line, sizeof line, v == POP_TOP ? "TOP %u 0" : "RETR %u", num);
	return send_line(p, line, line, err);
}

/* Was that dot the end? Something is asked, if nothing is on its way already: its answer comes next, or the message goes on. */
static gboolean probe(Pop *p, gboolean *end, GError **err)
{
	gsize n;
	p->doubtful = TRUE;
	if (!p->asked && !send_line(p, "NOOP", "NOOP", err))
		return FALSE;
	const char *d = conn_peek(p->c, 3, &n, err);
	if (!d)
		return FALSE;
	*end = !strncmp(d, "+OK", 3) || !strncmp(d, "-ER", 3);
	return TRUE;
}

static gboolean body(Pop *p, PopSink sink, gpointer u, GError **err)
{
	enum { START, INSIDE, DOT, DOT_CR } at = START;
	gboolean after_crlf = TRUE, proper = FALSE;     /* the line before ended with CR LF; some line here has */
	char last = 0;
	for (;;) {
		gsize n;
		const char *d = conn_peek(p->c, 1, &n, err);
		if (!d)
			return FALSE;
		if (at == START) {
			at = *d == '.' ? DOT : INSIDE;
			if (at == DOT)
				conn_skip(p->c, 1);
			continue;
		}
		if (at == INSIDE) {
			/* as many lines as there are, up to one that begins with a dot */
			gsize take = 0;
			while (at == INSIDE && take < n) {
				const char *nl = memchr(d + take, '\n', n - take);
				take = nl ? (gsize)(nl - d) + 1 : n;
				if (!nl)
					break;
				after_crlf = (take >= 2 ? d[take - 2] : last) == '\r';
				proper |= after_crlf;
				if (take == n || d[take] == '.')
					at = START;
			}
			last = d[take - 1];
			if (!sink(d, take, u, err))
				return FALSE;
			conn_skip(p->c, take);
			continue;
		}
		gboolean line_end = *d == '\n';
		if (at == DOT && *d == '\r') {
			at = DOT_CR;
			conn_skip(p->c, 1);
		} else if (line_end) {
			/* a dot alone */
			gboolean end = TRUE, cr = at == DOT_CR;
			conn_skip(p->c, 1);
			if (proper && (!after_crlf || !cr) && !probe(p, &end, err))
				return FALSE;
			if (end)
				return TRUE;
			if (!sink(cr ? ".\r\n" : ".\n", cr ? 3 : 2, u, err))
				return FALSE;
			after_crlf = cr;
			at = START;
			last = '\n';
		} else {
			/* ".." is a dot; a dot before anything else wasn't doubled, so it's the message's own */
			if (at == DOT && *d == '.')
				conn_skip(p->c, 1);
			if (!sink(at == DOT ? "." : ".\r", at == DOT ? 1 : 2, u, err))
				return FALSE;
			last = at == DOT ? '.' : '\r';
			at = INSIDE;
		}
	}
}

/* The answer to TOP or RETR, and the message with it, to SINK in pieces. FALSE and still pop_usable: the server hasn't got it,
 * or won't give it. */
gboolean pop_take_message(Pop *p, PopSink sink, gpointer u, GError **err)
{
	if (!answer(p, FALSE, err))
		return FALSE;
	if (body(p, sink, u, err))
		return TRUE;
	p->broken = TRUE;
	return FALSE;
}
