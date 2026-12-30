/* SPDX-License-Identifier: GPL-2.0-or-later */
/* mail-pop3.sh's: Mail and a POP3 server that goes wrong (mail-pop3-server.py). Mail's own code but the window, which this file
 * stands in for. One case for each run:   mail-pop3 CASE DIR   with the server's ports in DIR/ports. */
#include "mail.h"
#include <glib/gstdio.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <unistd.h>

#define PASSWORD "Ruru at midnight 7"

static int passes, fails;
static const char *D;
static GAsyncQueue *events;
static int every = 1000;
sqlite3 *ui_db;

int setting_int(const char *key, int def) { return !strcmp(key, "check-minutes") ? every : def; }

#define CHECK(cond, ...) do { \
		if (cond) passes++; \
		else if (++fails < 40) { printf("FAIL %s:%d: ", __func__, __LINE__); printf(__VA_ARGS__); printf("\n"); } \
	} while (0)
#define SAID(e) ((e) ? (e)->message : "nothing said")
#define CODE(e) ((e) ? (e)->code : -1)

void ui_event(Event *e)
{
	Event *c = g_new0(Event, 1);
	*c = *e;
	c->acct = g_strdup(e->acct);
	c->text = g_strdup(e->text);
	c->ids = e->ids ? g_array_ref(e->ids) : NULL;
	c->bytes = e->bytes ? g_bytes_ref(e->bytes) : NULL;
	c->cert = cert_info_copy(e->cert);
	g_async_queue_push(events, c);
}

/* ---- The server ---- */

static int port_of(const char *name)
{
	char *f = g_build_filename(D, "ports", NULL), *s = NULL;
	g_file_get_contents(f, &s, NULL, NULL);
	gchar **l = g_strsplit(s ? s : "", "\n", -1);
	int port = 0;
	for (int i = 0; l[i]; i++)
		if (g_str_has_prefix(l[i], name) && l[i][strlen(name)] == ' ')
			port = atoi(l[i] + strlen(name));
	g_strfreev(l);
	g_free(s);
	g_free(f);
	return port;
}

static void conf(const char *fmt, ...) G_GNUC_PRINTF(1, 2);
static void conf(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	char *s = g_strdup_vprintf(fmt, ap), *f = g_build_filename(D, "conf", NULL);
	va_end(ap);
	g_strdelimit(s, ";", '\n');
	g_file_set_contents(f, s, -1, NULL);
	g_free(f);
	g_free(s);
}

static void put(int n, const char *name, const char *raw, gssize len)
{
	char *leaf = g_strdup_printf("%05d,%s", n, name), *f = g_build_filename(D, "box", leaf, NULL);
	g_file_set_contents(f, raw, len, NULL);
	g_free(leaf);
	g_free(f);
}

/* The mailbox's messages (GBytes*), in order. */
static GPtrArray *there(void)
{
	char *d = g_build_filename(D, "box", NULL);
	GDir *dir = g_dir_open(d, 0, NULL);
	GPtrArray *names = g_ptr_array_new_with_free_func(g_free), *a = g_ptr_array_new_with_free_func((GDestroyNotify)g_bytes_unref);
	for (const char *n; dir && (n = g_dir_read_name(dir));)
		g_ptr_array_add(names, g_build_filename(d, n, NULL));
	g_dir_close(dir);
	g_ptr_array_sort_values(names, (GCompareFunc)strcmp);
	for (guint i = 0; i < names->len; i++) {
		char *s;
		gsize n;
		if (g_file_get_contents(names->pdata[i], &s, &n, NULL))
			g_ptr_array_add(a, g_bytes_new_take(s, n));
	}
	g_ptr_array_free(names, TRUE);
	g_free(d);
	return a;
}

static void empty_box(void)
{
	char *d = g_build_filename(D, "box", NULL);
	GDir *dir = g_dir_open(d, 0, NULL);
	for (const char *n; (n = g_dir_read_name(dir));) {
		char *f = g_build_filename(d, n, NULL);
		g_unlink(f);
		g_free(f);
	}
	g_dir_close(dir);
	g_free(d);
}

static int left_there(void)
{
	GPtrArray *a = there();
	int n = (int)a->len;
	g_ptr_array_free(a, TRUE);
	return n;
}

/* How many lines of the server's log begin with WHAT, since it was last cleared. */
static int heard(const char *what)
{
	char *f = g_build_filename(D, "log", NULL), *s = NULL;
	int n = 0;
	g_file_get_contents(f, &s, NULL, NULL);
	for (const char *p = s; p && *p; p = strchr(p, '\n') ? strchr(p, '\n') + 1 : NULL)
		n += g_str_has_prefix(p, what);
	g_free(s);
	g_free(f);
	return n;
}

static void quiet(void)
{
	char *f = g_build_filename(D, "log", NULL);
	g_file_set_contents(f, "", 0, NULL);
	g_free(f);
}

/* ---- An account and a visit ---- */

static Account *account(const char *id, const char *how)
{
	Account *a = account_new();
	a->id = g_strdup(id);
	a->pop = TRUE;
	a->email = g_strdup("tui@example.invalid");
	a->desc = g_strdup("Tui");
	a->imap_host = g_strdup("localhost");
	a->smtp_host = g_strdup("localhost");
	a->imap_port = port_of(how);
	a->imap_sec = !strcmp(how, "pops") ? SEC_TLS : SEC_STARTTLS;
	a->smtp_port = port_of("smtp");
	secret_store(id, PASSWORD, NULL);
	if (!accounts)
		accounts = g_ptr_array_new();
	g_ptr_array_add(accounts, a);
	return a;
}

static gint arrived_n;
static gboolean unprepared;            /* (a visit long after Mail has looked through its files) */
static gboolean yes(gpointer u) { (void)u; return TRUE; }
static void on_arrived(gint64 folder, GArray *ids, gpointer u) { (void)folder; (void)u; arrived_n += (int)ids->len; }

static gint64 box_of(Account *a, int role) { return store_folder_role(ui_db, a->id, role); }

/* One visit, as from a Mail that has just started (M NULL), or in the course of things. The error's code, or -1. */
static int visit(Account *a, PopMemory *m, char **say)
{
	PopMemory none = {0};
	PopBox *b = popbox_open(a, ui_db);
	PopWatch w = {yes, NULL, NULL, on_arrived, NULL};
	GError *e = NULL;
	char *note = NULL;
	if (!unprepared)
		popbox_prepare(b, yes, NULL);
	popbox_check(b, m ? m : &none, &w, &note, &e);
	int code = CODE(e);
	if (say)
		*say = g_strdup(e ? e->message : note);
	g_clear_error(&e);
	g_free(note);
	popbox_memory_clear(&none);
	popbox_close(b);
	return code;
}

static gint64 sql(const char *q)
{
	sqlite3_stmt *s = NULL;
	gint64 v = 0;
	if (sqlite3_prepare_v2(ui_db, q, -1, &s, NULL) != SQLITE_OK)
		CHECK(0, "%s: %s", q, sqlite3_errmsg(ui_db));
	if (s && sqlite3_step(s) == SQLITE_ROW)
		v = sqlite3_column_int64(s, 0);
	sqlite3_finalize(s);
	return v;
}

/* This account's messages, all its mailboxes together (GBytes*). A row without a file, or a file without a row, is a failure. */
static GPtrArray *here(Account *a)
{
	GPtrArray *o = g_ptr_array_new_with_free_func((GDestroyNotify)g_bytes_unref);
	sqlite3_stmt *s;
	sqlite3_prepare_v2(ui_db, "SELECT m.id, m.uid FROM msgs m, folders f WHERE m.folder=f.id AND f.account=? AND m.uid<4026531840 ORDER BY m.uid", -1, &s, NULL);
	sqlite3_bind_text(s, 1, a->id, -1, SQLITE_TRANSIENT);
	while (sqlite3_step(s) == SQLITE_ROW) {
		GBytes *b = store_body(ui_db, sqlite3_column_int64(s, 0));
		CHECK(b, "%s: message %d has no file", a->id, sqlite3_column_int(s, 1));
		if (b)
			g_ptr_array_add(o, b);
	}
	sqlite3_finalize(s);
	char *d = g_build_filename(dir_data(), "local", a->id, NULL);
	GDir *dir = g_dir_open(d, 0, NULL);
	guint files = 0;
	for (const char *n; dir && (n = g_dir_read_name(dir));) {
		files++;
		CHECK(g_str_has_suffix(n, ".eml"), "%s: left behind: %s", a->id, n);
	}
	if (dir)
		g_dir_close(dir);
	CHECK(files == o->len, "%s: %u files for %u messages", a->id, files, o->len);
	CHECK(!sql("SELECT COUNT(*) FROM folders f WHERE total<>(SELECT COUNT(*) FROM msgs m WHERE m.folder=f.id AND (flags&1024)=0)"
		   " OR unseen<>(SELECT COUNT(*) FROM msgs m WHERE m.folder=f.id AND (flags&1033)=0)"), "%s: a mailbox's numbers aren't right", a->id);
	g_free(d);
	return o;
}

/* As the message comes when the server has put a line end after it. */
static GBytes *ended(GBytes *b)
{
	gsize n;
	const char *d = g_bytes_get_data(b, &n);
	if (n >= 2 && d[n - 2] == '\r' && d[n - 1] == '\n')
		return g_bytes_ref(b);
	GByteArray *o = g_byte_array_new();
	g_byte_array_append(o, (const guchar *)(d ? d : ""), (guint)n);
	g_byte_array_append(o, (const guchar *)"\r\n", 2);
	return g_byte_array_free_to_bytes(o);
}

/* Is each of WANT here, once, as it was, and nothing else? */
static gboolean all_here(Account *a, GPtrArray *want, const char *what)
{
	GPtrArray *h = here(a);
	gboolean ok = h->len == want->len;
	guint missing = 0;
	for (guint i = 0; i < want->len; i++) {
		GBytes *w = ended(want->pdata[i]);
		gboolean found = FALSE;
		for (guint j = 0; j < h->len && !found; j++)
			if (g_bytes_equal(h->pdata[j], w)) {
				g_ptr_array_remove_index_fast(h, j);
				found = TRUE;
			}
		missing += !found;
		g_bytes_unref(w);
	}
	ok = ok && !missing;
	CHECK(ok, "%s: %u of %u missing, %u too many", what, missing, want->len, h->len);
	g_ptr_array_free(h, TRUE);
	return ok;
}

static void letter(int n, const char *name, const char *subject)
{
	char *s = g_strdup_printf("Received: from a.example.invalid; Mon, 04 May 2026 08:0%d:00 +0000\r\nFrom: Kea <kea@example.invalid>\r\n"
				  "To: tui@example.invalid\r\nSubject: %s\r\nMessage-ID: <%s@example.invalid>\r\nDate: Mon, 04 May 2026 07:00:00 +0000\r\n\r\n"
				  "Dear Tui,\r\n..two dots\r\n.\r\n%s\r\n", n % 10, subject, subject, subject);
	put(n, name, s, -1);
	g_free(s);
}

static void few(int n)
{
	static const char *const S[] = {"kowhai", "rata", "rimu", "totara", "miro", "matai"};
	empty_box();
	for (int i = 0; i < n; i++) {
		char *u = g_strdup_printf("U%d", i + 1);
		letter(i + 1, u, S[i % 6]);
		g_free(u);
	}
}

/* ---- Cases ---- */

static int sign(const char *how, const char *with, gboolean bearer, char **say)
{
	GError *e = NULL;
	conf("%s", with);
	Pop *p = pop_connect("localhost", port_of(how), !strcmp(how, "pops"), "tui@example.invalid", bearer ? "made-up-token" : PASSWORD, bearer, &e);
	int code = CODE(e);
	if (p)
		pop_quit(p);
	if (say)
		*say = g_strdup(SAID(e));
	if (code != -1 && g_getenv("SHOW"))
		printf("     %s, %s: %s\n", how, with, SAID(e));
	g_clear_error(&e);
	return code;
}

static void t_signing(void)
{
	few(1);
	static const struct { const char *how, *conf; gboolean bearer; int want; } T[] = {
		{"pops", "", FALSE, -1}, {"pop", "", FALSE, -1}, {"pops", "pipelining", FALSE, -1},
		{"pops", "no-capa", FALSE, -1}, {"pop", "no-capa", FALSE, -1},          /* (an old one: USER and PASS; STLS all the same) */
		{"pops", "no-plain", FALSE, -1}, {"pops", "no-user", FALSE, -1},
		{"pops", "no-user;no-plain;apop", FALSE, -1}, {"pops", "no-capa;no-user;apop", FALSE, -1},
		{"pops", "xoauth2", TRUE, -1}, {"pops", "", TRUE, MAIL_ERR_AUTH},
		{"pops", "no-user;no-plain", FALSE, MAIL_ERR_AUTH},
		{"pop", "no-stls", FALSE, MAIL_ERR_TLS}, {"bare", "", FALSE, MAIL_ERR_TLS}, {"bare", "no-capa", FALSE, MAIL_ERR_TLS},
		{"badcert", "", FALSE, MAIL_ERR_CERT},
		{"pops", "refuse [AUTH] no", FALSE, MAIL_ERR_AUTH}, {"pops", "refuse Authentication failed. Please try again later", FALSE, MAIL_ERR_AUTH},
		{"pops", "locked [IN-USE] in use", FALSE, MAIL_ERR_BUSY}, {"pops", "locked Unable to lock maildrop", FALSE, MAIL_ERR_BUSY},
		{"pops", "no-plain;locked [SYS/TEMP] later", FALSE, MAIL_ERR_BUSY}, {"pops", "locked [LOGIN-DELAY] wait", FALSE, MAIL_ERR_BUSY},
	};
	for (gsize i = 0; i < G_N_ELEMENTS(T); i++) {
		char *say = NULL;
		quiet();
		int got = sign(T[i].how, T[i].conf, T[i].bearer, &say);
		CHECK(got == T[i].want, "%s with “%s”: %d (%s), not %d", T[i].how, T[i].conf, got, say, T[i].want);
		CHECK(!heard("IN THE CLEAR"), "%s with “%s”: something was said in the clear", T[i].how, T[i].conf);
		g_free(say);
	}
	/* a password for a stranger's sum: only where the greeting has a proper time stamp */
	quiet();
	sign("pops", "no-user;no-plain;apop", FALSE, NULL);
	CHECK(heard("APOP") == 1 && !heard("USER"), "APOP, where there's nothing else");
	quiet();
	sign("pops", "apop", FALSE, NULL);
	CHECK(!heard("APOP"), "not APOP, where there's something better");
	quiet();
	sign("bare", "no-capa", FALSE, NULL);
	CHECK(heard("STLS") == 1, "a server that doesn't say what it can do is asked for STLS");
	static const struct { const char *say; gboolean in; int want; } R[] = {
		{"mailbox is locked by another POP3 session", TRUE, MAIL_ERR_BUSY}, {"Maildrop already locked", TRUE, MAIL_ERR_BUSY},
		{"invalid password", TRUE, MAIL_ERR_AUTH}, {"", TRUE, MAIL_ERR_AUTH}, {"[SYS/PERM] no", TRUE, MAIL_ERR_PROTO},
		{"Service temporarily unavailable", TRUE, MAIL_ERR_BUSY}, {"no such message", FALSE, MAIL_ERR_PROTO},
		{"Username and password not accepted, try again later", TRUE, MAIL_ERR_AUTH},
	};
	for (gsize i = 0; i < G_N_ELEMENTS(R); i++)
		CHECK(pop_refusal(R[i].say, R[i].in) == R[i].want, "“%s”: %d", R[i].say, pop_refusal(R[i].say, R[i].in));
}

/* Any bytes there are, in every manner a server may give them. */
static void t_bytes(void)
{
	empty_box();
	GString *lng = g_string_new("Subject: long\r\n\r\n");
	for (int i = 0; i < 1500000; i++)
		g_string_append_c(lng, "abcdefghijklmnopqrstuvwxyz ."[i % 28]);
	g_string_append(lng, "\r\n.\r\n..\r\n.a\r\n");
	put(1, "long", lng->str, (gssize)lng->len);
	static const char nul[] = "Subject: nul\0nul\r\nContent-Type: text/plain; charset=utf-8\r\n\r\nbefore \0\0 after k\xc4\x81k\xc4\x81p\xc5\x8d\0\r\n\0\r\n.\0\r\n";
	put(2, "nul", nul, sizeof nul - 1);
	put(3, "dots", ".\r\n.\r\n..\r\n...\r\n.a\r\n\r\n.\r\n", -1);
	put(4, "nothing", "\r\n", -1);
	put(5, "noend", "Subject: no end\r\n\r\nthe last line", -1);
	put(6, "cr", "Subject: cr\r\n\r\na\rb\r\r\n\r\r\n.\rx\r\n.\r.\r\n", -1);
	put(7, "lf", "Subject: lf\nX: y\n\nbare\n.b\nline ends\r\n", -1);
	put(8, "8bit", "Subject: caf\xe9\r\n\r\n\xff\xfe\x80 \r\n", -1);
	GPtrArray *want = there();
	static const char *const HOW[] = {"", "pipelining", "stuff-crlf", "stuff-crlf;pipelining", "no-capa", "no-top;no-sizes", "bytewise"};
	for (gsize i = 0; i < G_N_ELEMENTS(HOW); i++) {
		if (!strcmp(HOW[i], "bytewise")) {      /* (without the long one) */
			g_ptr_array_remove_index(want, 0);
			empty_box();
			for (guint k = 0; k < want->len; k++)
				put((int)k + 1, "x", g_bytes_get_data(want->pdata[k], NULL), (gssize)g_bytes_get_size(want->pdata[k]));
			put(1, "y", g_bytes_get_data(want->pdata[0], NULL), (gssize)g_bytes_get_size(want->pdata[0]));
			empty_box();
			for (guint k = 0; k < want->len; k++) {
				char *u = g_strdup_printf("n%u", k);
				put((int)k + 1, u, g_bytes_get_data(want->pdata[k], NULL), (gssize)g_bytes_get_size(want->pdata[k]));
				g_free(u);
			}
		}
		char *id = g_strdup_printf("bytes%d", (int)i), *say = NULL;
		Account *a = account(id, i % 2 ? "pop" : "pops");
		conf("%s", HOW[i]);
		int r = visit(a, NULL, &say);
		CHECK(r == -1 && !say, "“%s”: %d %s", HOW[i], r, say);
		all_here(a, want, *HOW[i] ? HOW[i] : "a good server");
		CHECK(visit(a, NULL, NULL) == -1, "a second visit");
		all_here(a, want, "...after another visit");
		g_free(say);
		g_free(id);
	}
	/* what's shown of a message with NULs in it goes on after them */
	Account *a = accounts->pdata[0];
	gint64 id = sql("SELECT id FROM msgs WHERE subject LIKE 'nul%' LIMIT 1");
	GBytes *b = store_body(ui_db, id);
	Message *m = b ? mime_parse(b) : NULL;
	gboolean html;
	char *t = m ? mime_part_text(mime_best_text(m, FALSE, &html)) : NULL;
	CHECK(t && strstr(t, "after kākāpō"), "the text after a NUL: %s", t);
	g_free(t);
	mime_free(m);
	if (b)
		g_bytes_unref(b);
	(void)a;
	g_ptr_array_free(want, TRUE);

	/* servers with their own idea of a line: the text is whole, however its lines end */
	static const struct { const char *how, *raw, *want; } L[] = {
		{"bare-lf", "Subject: a\r\n\r\none\r\n.\r\ntwo\r\n", "Subject: a\n\none\n.\ntwo\n"},
		{"stuff-crlf;raw-end", "Subject: b\r\n\r\none\n.\r\ntwo\n.\r\nthree\n", "Subject: b\r\n\r\none\n.\r\ntwo\n.\r\nthree\n"},
		{"no-stuff", "Subject: c\r\n\r\n.one\r\n.two\r\n", "Subject: c\r\n\r\n.one\r\n.two\r\n"},
		{"stuff-crlf;raw-end;pipelining", "Subject: d\r\n\r\none\n.\r\ntwo\n.\nthree\n", "Subject: d\r\n\r\none\n.\r\ntwo\n.\nthree\n"},
	};
	for (gsize i = 0; i < G_N_ELEMENTS(L); i++) {
		empty_box();
		put(1, "one", L[i].raw, -1);
		letter(2, "two", "after");
		char *id2 = g_strdup_printf("lines%d", (int)i);
		Account *x = account(id2, "pops");
		conf("%s", L[i].how);
		int r = visit(x, NULL, NULL);
		GPtrArray *h = here(x);
		gboolean ok = FALSE;
		for (guint k = 0; k < h->len; k++)
			ok |= g_bytes_get_size(h->pdata[k]) == strlen(L[i].want) && !memcmp(g_bytes_get_data(h->pdata[k], NULL), L[i].want, strlen(L[i].want));
		CHECK(r == -1 && ok && h->len == 2, "“%s”: %d, %u messages, %s", L[i].how, r, h->len, ok ? "whole" : "not as it was");
		g_ptr_array_free(h, TRUE);
		g_free(id2);
	}
	g_string_free(lng, TRUE);
}

/* How many bytes the server says in a whole visit. */
static int whole_visit(void)
{
	char *f = g_build_filename(D, "log", NULL), *s = NULL;
	for (int i = 0; i < 100 && !heard("SENT"); i++)
		g_usleep(10000);
	g_file_get_contents(f, &s, NULL, NULL);
	const char *p = s ? g_strrstr(s, "SENT ") : NULL;
	int n = p ? atoi(p + 5) : 0;
	g_free(s);
	g_free(f);
	return n;
}

/* The line cut after every single byte that the server says: nothing half, nothing twice, nothing lost, whatever stays on the server. */
static void t_cut(int step)
{
	static const struct { const char *with; gboolean leave; const char *how; } W[] = {
		{"", TRUE, "pops"}, {"", FALSE, "pops"}, {"pipelining", FALSE, "pop"}, {"no-uidl;no-top", FALSE, "pops"}, {"names-are-numbers", FALSE, "pops"},
	};
	for (gsize k = 0; k < G_N_ELEMENTS(W); k++) {
		if (k == 3)             /* (the last two at every third byte: it's the same talk) */
			step *= 3;
		few(3);
		char *id = g_strdup_printf("cut%d", (int)k);
		Account *a = account(id, W[k].how);
		a->pop_leave = W[k].leave;
		g_free(id);
		GPtrArray *want = there();
		quiet();
		conf("%s", W[k].with);
		visit(a, NULL, NULL);
		int all = whole_visit(), cuts = 0;
		CHECK(all > 500, "a whole visit: %d bytes", all);
		for (int n = (int)k % MAX(step, 1); n <= all && fails < 20; n += step, cuts++) {
			few(3);
			id = g_strdup_printf("cut%d-%d", (int)k, n);
			a = account(id, W[k].how);
			a->pop_leave = W[k].leave;
			g_free(id);
			conf("%s;cut %d", W[k].with, n);
			int r = visit(a, NULL, NULL);
			/* what isn't here is there */
			GPtrArray *h = here(a), *s = there();
			CHECK(h->len + s->len >= want->len, "cut at %d of %d (%s): %u here and %u there", n, all, W[k].with, h->len, s->len);
			CHECK(!W[k].leave || s->len == 3, "cut at %d: %u are left on the server", n, s->len);
			g_ptr_array_free(h, TRUE);
			g_ptr_array_free(s, TRUE);
			CHECK(r != MAIL_ERR_DISK && r != MAIL_ERR_AUTH, "cut at %d: code %d", n, r);
			conf("%s", W[k].with);
			for (int i = 0; i < 2; i++) {
				r = visit(a, NULL, NULL);
				CHECK(r == -1, "after a cut at %d (%s): code %d", n, W[k].with, r);
			}
			char *what = g_strdup_printf("cut at %d of %d (%s)", n, all, W[k].with);
			all_here(a, want, what);
			g_free(what);
			int l = left_there();
			CHECK(l == (W[k].leave ? 3 : 0), "cut at %d (%s): %d left on the server", n, W[k].with, l);
			CHECK(popbox_put_away(a->id, a->id), "an account's end");
			store_forget_account(ui_db, a->id);
			secret_forget(a->id);
			g_ptr_array_remove(accounts, a);
			account_free(a);
		}
		printf("     %s%s: %d bytes, cut %d times\n", *W[k].with ? W[k].with : "a good server", W[k].leave ? ", left there" : ", removed there", all, cuts);
		g_ptr_array_free(want, TRUE);
	}
}

/* QUIT's answer, lost or a no: what was to be removed is looked at again, never something else in its place. */
static void t_quit(void)
{
	static const char *const HOW[] = {"quit-err", "forget", "quit-cut", "no-uidl;quit-err", "no-uidl;forget", "no-uidl;quit-cut", "no-top;quit-err"};
	for (gsize i = 0; i < G_N_ELEMENTS(HOW); i++) {
		few(3);
		GPtrArray *want = there();
		char *id = g_strdup_printf("quit%d", (int)i);
		Account *a = account(id, "pops");
		PopMemory m = {0};
		a->pop_leave = FALSE;
		conf("%s", HOW[i]);
		for (int k = 0; k < 3; k++) {
			visit(a, &m, NULL);
			all_here(a, want, HOW[i]);
		}
		conf("%s", g_str_has_prefix(HOW[i], "no-uidl") ? "no-uidl" : "");
		visit(a, &m, NULL);
		visit(a, &m, NULL);
		all_here(a, want, HOW[i]);
		CHECK(!left_there(), "%s: %d left on the server", HOW[i], left_there());
		popbox_memory_clear(&m);
		g_free(id);
		g_ptr_array_free(want, TRUE);
	}
	/* many are removed a part at a time, so that what's done is done */
	empty_box();
	for (int i = 1; i <= 600; i++) {
		char *n = g_strdup_printf("P%d", i);
		letter(i, n, n);
		g_free(n);
	}
	Account *p = account("quitparts", "pops");
	conf("pipelining");
	visit(p, NULL, NULL);
	CHECK(left_there() == 600, "600 fetched");
	p->pop_leave = FALSE;
	quiet();
	int code = visit(p, NULL, NULL);
	CHECK(code == -1 && !left_there() && heard("REMOVED 250") == 2 && heard("REMOVED 100") == 1 && !heard("RETR"), "600 removed: %d left, %d and %d", left_there(), code, heard("REMOVED"));
	/* the server had removed them, and has another message by the same name when Mail comes back */
	few(1);
	Account *a = account("quitname", "pops");
	a->pop_leave = FALSE;
	conf("names-are-numbers;quit-cut");
	visit(a, NULL, NULL);
	CHECK(!left_there(), "removed, and not a word said");
	letter(9, "U9", "another");
	conf("names-are-numbers");
	visit(a, NULL, NULL);
	GPtrArray *h = here(a);
	CHECK(h->len == 2, "the new one, by the old one's name: %u here", h->len);
	g_ptr_array_free(h, TRUE);
	/* ...one that's just as long, and by now messages are to be left there */
	few(1);
	a = account("quitkept", "pops");
	a->pop_leave = FALSE;
	conf("names-are-numbers;quit-cut");
	visit(a, NULL, NULL);
	letter(9, "U9", "KOWHAI");
	a->pop_leave = TRUE;
	conf("names-are-numbers");
	visit(a, NULL, NULL);
	h = here(a);
	CHECK(h->len == 2 && left_there() == 1, "the new one, as long, by the old one's name: %u here", h->len);
	g_ptr_array_free(h, TRUE);
}

static void t_names(void)
{
	/* names used again: the first is removed there by somebody else, and the next message has its number */
	few(3);
	Account *a = account("reuse", "pops");
	PopMemory m = {0};
	conf("names-are-numbers");
	visit(a, &m, NULL);
	GPtrArray *all = there();
	char *f = g_build_filename(D, "box", "00001,U1", NULL);
	g_unlink(f);
	letter(7, "U7", "a longer subject than before");
	letter(8, "U8", "rata!");
	GPtrArray *now = there();
	g_ptr_array_add(all, g_bytes_ref(now->pdata[2]));
	g_ptr_array_add(all, g_bytes_ref(now->pdata[3]));
	g_ptr_array_free(now, TRUE);
	CHECK(visit(a, &m, NULL) == -1, "a visit");
	all_here(a, all, "names used again");
	/* ...all gone, and later others of the same size by the same names */
	empty_box();
	visit(a, &m, NULL);
	letter(1, "U1", "KOWHAI");
	now = there();
	g_ptr_array_add(all, g_bytes_ref(now->pdata[0]));
	g_ptr_array_free(now, TRUE);
	visit(a, &m, NULL);
	all_here(a, all, "a name used again after it was gone, for a message as long");
	g_ptr_array_free(all, TRUE);
	popbox_memory_clear(&m);

	/* the server gives all its messages new names */
	static const char *const TOP[] = {"", ";no-top", ";pipelining"};
	for (gsize i = 0; i < G_N_ELEMENTS(TOP); i++) {
		few(6);
		char *id = g_strdup_printf("renamed%d", (int)i);
		a = account(id, "pops");
		conf("%s", TOP[i]);
		visit(a, NULL, NULL);
		all = there();
		letter(7, "U7", "new");
		now = there();
		g_ptr_array_add(all, g_bytes_ref(now->pdata[6]));
		g_ptr_array_free(now, TRUE);
		quiet();
		conf("names Other-%s", TOP[i]);
		visit(a, NULL, NULL);
		all_here(a, all, "all by new names, and one more");
		if (i != 1)
			CHECK(heard("RETR") == 1, "only the new one is fetched whole: %d", heard("RETR"));
		quiet();
		visit(a, NULL, NULL);
		CHECK(!heard("RETR") && !heard("TOP"), "and then they're known");
		/* the mailbox is empty for a while, and then as it was */
		conf("names Other-%s;many 0", TOP[i]);
		char *box = g_build_filename(D, "box", NULL), *away = g_build_filename(D, "away", NULL);
		g_rename(box, away);
		g_mkdir(box, 0700);
		visit(a, NULL, NULL);
		g_rmdir(box);
		g_rename(away, box);
		visit(a, NULL, NULL);
		all_here(a, all, "a mailbox that was empty for a while");
		g_free(box);
		g_free(away);
		g_free(id);
		g_ptr_array_free(all, TRUE);
	}

	/* one name for all, none at all, and nonsense among them */
	static const char *const ODD[] = {"names-twice", "garbage", "garbage;names-twice;pipelining"};
	for (gsize i = 0; i < G_N_ELEMENTS(ODD); i++) {
		few(5);
		all = there();
		char *id = g_strdup_printf("odd%d", (int)i);
		a = account(id, "pops");
		conf("%s", ODD[i]);
		for (int k = 0; k < 3; k++) {
			CHECK(visit(a, NULL, NULL) == -1, "%s: a visit", ODD[i]);
			all_here(a, all, ODD[i]);
		}
		g_free(id);
		g_ptr_array_free(all, TRUE);
	}

	/* a second message by the first one's name, and just as long */
	few(1);
	a = account("twin", "pops");
	conf("names-twice");
	visit(a, NULL, NULL);
	letter(2, "U2", "KOWHAI");
	all = there();
	visit(a, NULL, NULL);
	all_here(a, all, "two of one name and one length");
	g_ptr_array_free(all, TRUE);

	/* no names: they can't be left there, and that's said; nothing is fetched twice or removed */
	few(2);
	a = account("noname", "pops");
	conf("no-uidl");
	char *say = NULL;
	quiet();
	CHECK(visit(a, NULL, &say) == MAIL_ERR_NO_UIDL && say && strstr(say, "Leave messages on the server"), "without UIDL: %s", say);
	CHECK(!heard("RETR") && !heard("DELE") && left_there() == 2, "nothing is done then");
	g_free(say);
	/* a server that has them, and refuses for once, isn't one without */
	conf("%s", "");
	visit(a, NULL, NULL);
	a->pop_leave = FALSE;
	conf("no-uidl");
	quiet();
	int r = visit(a, NULL, NULL);
	CHECK(r != -1 && !heard("RETR") && !heard("DELE"), "UIDL refused for once: %d", r);
	g_free(f);
}

/* One message that can't be had doesn't keep the others. */
static void t_trouble(void)
{
	static const char *const HOW[] = {"broken 2", "empty 2", "broken 1;pipelining", "empty 4;pipelining"};
	for (gsize i = 0; i < G_N_ELEMENTS(HOW); i++) {
		few(4);
		GPtrArray *all = there();
		char *id = g_strdup_printf("trouble%d", (int)i), *say = NULL;
		Account *a = account(id, "pops");
		a->pop_leave = FALSE;
		PopMemory m = {0};
		conf("%s", HOW[i]);
		for (int k = 0; k < 3; k++) {
			g_clear_pointer(&say, g_free);
			CHECK(visit(a, &m, &say) == -1, "%s: a visit", HOW[i]);
			CHECK((say != NULL) == (k == 2), "%s, visit %d: %s", HOW[i], k + 1, say);
			/* (its number there is 1 now) */
			conf("%s %d%s", HOW[i][0] == 'b' ? "broken" : "empty", 1, strstr(HOW[i], ";") ? ";pipelining" : "");
		}
		GPtrArray *h = here(a);
		CHECK(h->len == 3 && left_there() == 1, "%s: %u here, %d there", HOW[i], h->len, left_there());
		g_ptr_array_free(h, TRUE);
		conf("%s", "");
		quiet();
		visit(a, &m, NULL);
		CHECK(!heard("RETR"), "it isn't tried at every visit");
		m.looked -= (gint64)3601 * G_USEC_PER_SEC;
		visit(a, &m, NULL);
		all_here(a, all, "when it can be read again");
		CHECK(!left_there(), "and then it's removed there");
		popbox_memory_clear(&m);
		g_free(id);
		g_free(say);
		g_ptr_array_free(all, TRUE);
	}
}

/* When messages go from the server. */
static void t_rules(void)
{
	few(4);
	GPtrArray *all = there();
	Account *a = account("rules", "pops");
	PopMemory m = {0};
	conf("%s", "");
	visit(a, &m, NULL);
	quiet();
	visit(a, &m, NULL);
	CHECK(heard("STAT") == 1 && !heard("UIDL") && !heard("LIST") && !heard("RETR"), "nothing new: only STAT is asked");
	CHECK(left_there() == 4, "they stay");
	/* after ten days */
	a->pop_days = 10;
	visit(a, &m, NULL);
	CHECK(left_there() == 4, "they stay for ten days");
	sql("UPDATE popped SET at=at-9*86400");
	visit(a, &m, NULL);
	CHECK(left_there() == 4, "...nine of them");
	sql("UPDATE popped SET at=at-86400-5 WHERE uid IN (SELECT uid FROM popped ORDER BY uid LIMIT 2)");
	visit(a, &m, NULL);
	CHECK(left_there() == 2, "...and then the two that are old enough go: %d left", left_there());
	/* a clock that wasn't set when they came */
	sql("UPDATE popped SET at=0");
	visit(a, &m, NULL);
	CHECK(left_there() == 2, "a clock that wasn't set: they stay");
	visit(a, &m, NULL);
	CHECK(left_there() == 2 && !sql("SELECT COUNT(*) FROM popped WHERE at=0 AND gone=0"), "...and their days are counted from now on");
	all_here(a, all, "all are here");
	a->pop_days = 0;

	/* when they're deleted here: from the Trash's being its place, until it's taken out again */
	few(4);
	Account *b = account("follow", "pops");
	b->pop_follow = TRUE;
	visit(b, NULL, NULL);
	gint64 inbox = box_of(b, ROLE_INBOX);
	GArray *u = store_uids(ui_db, inbox), *first = u;
	CHECK(u->len == 4, "%u in the Inbox", u->len);
	PopBox *pb = popbox_open(b, ui_db);
	GArray *folders = g_array_new(FALSE, FALSE, sizeof(gint64)), *one = g_array_new(FALSE, FALSE, sizeof(guint32));
	g_array_append_val(one, g_array_index(u, guint32, 0));
	Op o = {.account = b->id, .kind = OP_DELETE, .folder = inbox, .uids = one};
	CHECK(popbox_op(pb, &o, folders, NULL), "into the Trash");
	Op back = {.account = b->id, .kind = OP_MOVE, .folder = box_of(b, ROLE_TRASH), .dest = inbox, .uids = one};
	CHECK(popbox_op(pb, &back, folders, NULL), "and back");
	visit(b, NULL, NULL);
	CHECK(left_there() == 4, "back before Mail had looked again: it stays there");
	popbox_op(pb, &o, folders, NULL);
	visit(b, NULL, NULL);
	CHECK(left_there() == 3, "in the Trash: it goes from the server, %d left", left_there());
	/* for good */
	g_array_index(one, guint32, 0) = g_array_index(u, guint32, 1);
	o.add = TRUE;
	CHECK(popbox_op(pb, &o, folders, NULL), "deleted for good");
	GPtrArray *h = here(b);
	CHECK(h->len == 3, "for good: %u here", h->len);
	g_ptr_array_free(h, TRUE);
	b->pop_follow = FALSE;
	visit(b, NULL, NULL);
	h = here(b);
	CHECK(h->len == 3 && left_there() == 3, "not fetched again (%u here), and it stays there while that's not asked for", h->len);
	g_ptr_array_free(h, TRUE);
	b->pop_follow = TRUE;
	visit(b, NULL, NULL);
	CHECK(left_there() == 2, "...and goes when it is");
	/* a file that's missing here: never removed there, and fetched again */
	h = here(b);
	b->pop_leave = FALSE;
	char *f = g_strdup_printf("%s/local/follow/%u.eml", dir_data(), g_array_index(u, guint32, 2));
	CHECK(g_unlink(f) == 0, "a file is lost");
	quiet();
	visit(b, NULL, NULL);
	CHECK(heard("RETR") == 1, "it's fetched again");
	GPtrArray *h2 = here(b);
	CHECK(h2->len == h->len, "%u here", h2->len);
	visit(b, NULL, NULL);
	CHECK(!left_there(), "and only then removed: %d left", left_there());
	g_ptr_array_free(h, TRUE);
	g_ptr_array_free(h2, TRUE);
	CHECK(popbox_only_here(ui_db, "follow") == 3 && popbox_only_here(ui_db, "rules") == 2, "what's only here is counted: %d, %d",
	      popbox_only_here(ui_db, "follow"), popbox_only_here(ui_db, "rules"));
	/* a file that goes while Mail runs, just before its message is to be removed there */
	few(2);
	Account *w = account("wiped", "pops");
	visit(w, NULL, NULL);
	u = store_uids(ui_db, box_of(w, ROLE_INBOX));
	g_free(f);
	f = g_strdup_printf("%s/local/wiped/%u.eml", dir_data(), g_array_index(u, guint32, 0));
	CHECK(g_unlink(f) == 0, "a file is lost");
	w->pop_leave = FALSE;
	unprepared = TRUE;
	visit(w, NULL, NULL);
	unprepared = FALSE;
	CHECK(left_there() == 1, "the one whose file is gone stays there: %d left", left_there());
	visit(w, NULL, NULL);
	visit(w, NULL, NULL);
	h = here(w);
	CHECK(h->len == 2 && !left_there(), "...until it's here again: %u here, %d left", h->len, left_there());
	g_ptr_array_free(h, TRUE);
	/* another message by the name of one that's to go: it isn't removed, and it's fetched */
	few(3);
	Account *c = account("swapped", "pops");
	conf("names-are-numbers");
	visit(c, NULL, NULL);
	few(1);
	letter(2, "U2", "RATA");
	letter(3, "U3", "rimu");
	c->pop_days = 1;
	sql("UPDATE popped SET at=at-2*86400 WHERE account='swapped'");
	quiet();
	visit(c, NULL, NULL);
	h = here(c);
	CHECK(h->len == 4 && left_there() == 1, "another by the same name: %u here, %d there", h->len, left_there());
	g_ptr_array_free(h, TRUE);
	g_free(f);
	g_array_unref(folders);
	g_array_unref(one);
	g_array_unref(u);
	g_array_unref(first);
	popbox_close(pb);
	popbox_memory_clear(&m);
	g_ptr_array_free(all, TRUE);
}

/* A full disk: the server isn't told anything, and later everything is fetched, once. (No file may be longer than so much.) */
static void t_disk(void)
{
	struct rlimit was, r;
	signal(SIGXFSZ, SIG_IGN);
	getrlimit(RLIMIT_FSIZE, &was);
	few(6);
	GString *big = g_string_new("Subject: big\r\n\r\n");
	while (big->len < 600000)
		g_string_append(big, "a line of a letter with a picture in it\r\n");
	put(3, "big", big->str, (gssize)big->len);
	GPtrArray *all = there();
	/* (first the message itself can't be written; with more room, sometimes only the store) */
	static const int ROOM[] = {100, 5000, 50000, 100000, 200000, 400000, 500000};
	Account *a = account("disk", "pops");
	a->pop_leave = FALSE;
	conf("%s", "");
	conf("many 0");
	PopBox *b = popbox_open(a, ui_db);
	popbox_prepare(b, yes, NULL);
	popbox_close(b);
	int bad = 0;
	for (gsize i = 0; i < G_N_ELEMENTS(ROOM); i++) {
		r = was;
		r.rlim_cur = (rlim_t)ROOM[i];
		setrlimit(RLIMIT_FSIZE, &r);
		int code = visit(a, NULL, NULL);
		setrlimit(RLIMIT_FSIZE, &was);
		bad += code != -1;
		GPtrArray *h = here(a);
		CHECK((int)h->len + left_there() >= (int)all->len, "%d bytes: %u here, %d there", ROOM[i], h->len, left_there());
		g_ptr_array_free(h, TRUE);
	}
	CHECK(bad >= 6, "a full disk is told: %d times", bad);
	visit(a, NULL, NULL);
	visit(a, NULL, NULL);
	all_here(a, all, "when there's room again");
	CHECK(!left_there(), "and nothing is left there");
	g_string_free(big, TRUE);
	g_ptr_array_free(all, TRUE);
}

/* The store damaged, lost or an old one: the messages are files, and are all here again, once. */
static void t_damage(void)
{
	few(6);
	Account *a = account("damage", "pops");
	conf("%s", "");
	visit(a, NULL, NULL);
	GPtrArray *all = there();
	gint64 inbox = box_of(a, ROLE_INBOX);
	GArray *u = store_uids(ui_db, inbox);
	store_mark_uid(ui_db, inbox, g_array_index(u, guint32, 0), TRUE, F_SEEN | F_FLAGGED);
	PopBox *b = popbox_open(a, ui_db);
	GArray *folders = g_array_new(FALSE, FALSE, sizeof(gint64)), *one = g_array_new(FALSE, FALSE, sizeof(guint32));
	gint64 made = 0;
	CHECK(popbox_mailbox(b, MB_NEW, 0, "Ngā manu", &made, folders, NULL) && made, "a mailbox");
	g_array_append_val(one, g_array_index(u, guint32, 1));
	Op o = {.account = a->id, .kind = OP_MOVE, .folder = inbox, .dest = made, .uids = one};
	popbox_op(b, &o, folders, NULL);
	popbox_close(b);
	/* it says that it's damaged, though it can be read: all it knew is kept */
	store_close(ui_db);
	char *mark = g_build_filename(dir_data(), "cache.db.check", NULL), *db = g_build_filename(dir_data(), "cache.db", NULL);
	char *raw;
	gsize n;
	g_file_get_contents(db, &raw, &n, NULL);
	/* (a page in the middle of the file, of the many that are there) */
	for (gsize i = n / 4096 * 4096 - 4096; i < n; i++)
		raw[i] = (char)0xa5;
	g_file_set_contents(db, raw, (gssize)n, NULL);
	g_free(raw);
	g_file_set_contents(mark, "", 0, NULL);
	char *say = store_check();
	CHECK(say && strstr(say, "aren’t lost"), "what's said: %s", say);
	g_free(say);
	ui_db = store_open();
	visit(a, NULL, NULL);
	all_here(a, all, "a damaged store");
	Folder *f = store_folder_by_path(ui_db, a->id, "Ng&AQE- manu");
	CHECK(f && sql("SELECT COUNT(*) FROM msgs m, folders f WHERE m.folder=f.id AND f.name LIKE 'Ng%'") == 1, "what was moved is where it was");
	CHECK(sql("SELECT COUNT(*) FROM msgs WHERE (flags & 5)=5") == 1, "and what was read and flagged still is");
	folder_free(f);
	/* no store at all, and nobody to ask */
	store_close(ui_db);
	g_unlink(db);
	char *wal = g_strconcat(db, "-wal", NULL), *shm = g_strconcat(db, "-shm", NULL);
	g_unlink(wal);
	g_unlink(shm);
	ui_db = store_open();
	b = popbox_open(a, ui_db);
	CHECK(popbox_prepare(b, yes, NULL), "files are found that nobody knew");
	popbox_close(b);
	all_here(a, all, "no store");
	/* ...and the server offers them again */
	letter(7, "U7", "since then");
	quiet();
	visit(a, NULL, NULL);
	GPtrArray *now = there();
	all_here(a, now, "no store, and then a visit");
	CHECK(sql("SELECT COUNT(DISTINCT uid) FROM msgs") == 7, "each by a number of its own");
	visit(a, NULL, NULL);
	all_here(a, now, "...and another");
	/* an older store than the files: three came since */
	store_close(ui_db);
	g_file_get_contents(db, &raw, &n, NULL);
	ui_db = store_open();
	letter(8, "U8", "eight");
	letter(9, "U9", "nine");
	visit(a, NULL, NULL);
	store_close(ui_db);
	g_unlink(wal);
	g_unlink(shm);
	g_file_set_contents(db, raw, (gssize)n, NULL);
	g_free(raw);
	ui_db = store_open();
	letter(10, "U10", "ten");
	visit(a, NULL, NULL);
	g_ptr_array_free(now, TRUE);
	now = there();
	all_here(a, now, "an older store");
	g_ptr_array_free(now, TRUE);
	g_ptr_array_free(all, TRUE);
	g_array_unref(u);
	g_array_unref(one);
	g_array_unref(folders);
	g_free(mark);
	g_free(db);
	g_free(wal);
	g_free(shm);
}

/* ---- With Mail's workers ---- */

static Event *wait_for(EventKind kind, int seconds)
{
	gint64 end = g_get_monotonic_time() + (gint64)seconds * G_USEC_PER_SEC;
	while (g_get_monotonic_time() < end) {
		g_main_context_iteration(NULL, FALSE);
		Event *e = g_async_queue_timeout_pop(events, 5000);
		if (e && e->kind == kind)
			return e;
		if (e && e->kind == EV_ERROR && g_getenv("SHOW"))
			printf("     told: %s\n", e->text);
		event_free(e);
	}
	return NULL;
}

static int code_of(Event *e)
{
	int c = e ? e->code : -2;
	event_free(e);
	return c;
}

/* The changes made are done, with nobody else's help. */
static gboolean done(Account *a)
{
	for (int i = 0; i < 1000; i++) {
		while (g_main_context_iteration(NULL, FALSE))
			;
		if (!store_ops_waiting(ui_db, a->id, FALSE))
			return TRUE;
		g_usleep(5000);
	}
	return FALSE;
}

static int in_box(Account *a, const char *path)
{
	Folder *f = store_folder_by_path(ui_db, a->id, path);
	int n = f ? (int)store_uids(ui_db, f->id)->len : -1;
	folder_free(f);
	return n;
}

static GBytes *write_letter(Account *a, const char *subject, const char *body, char **msgid, gboolean draft)
{
	Outgoing o = {.from_name = "Tui", .from_addr = a->email, .to = "kea@example.invalid", .bcc = "weka@example.invalid",
		      .subject = (char *)subject, .body = (char *)body, .draft = draft, .msgid = g_strdup(*msgid)};
	GBytes *b = build_message(&o, NULL);
	if (!*msgid)
		*msgid = g_strdup(o.msgid);
	g_free(o.msgid);
	return b;
}

static int hits(Account *a, gint64 folder, const char *what)
{
	static guint serial;
	sync_search(a, folder, what, ++serial);
	Event *e;
	while ((e = wait_for(EV_SEARCH, 20)) && e->code != (int)serial)
		event_free(e);
	int n = e ? (int)e->ids->len : -1;
	event_free(e);
	return n;
}

static void t_mail(void)
{
	few(6);
	conf("%s", "");
	Account *a = account("mail", "pops");
	sync_start(a);
	Event *e = wait_for(EV_ONLINE, 20);
	CHECK(e && e->text && strstr(e->text, "TLS"), "signed in: %s", e ? e->text : "no");
	event_free(e);
	gint64 inbox = box_of(a, ROLE_INBOX);
	CHECK(in_box(a, "INBOX") == 6 && in_box(a, "Sent") == 0 && in_box(a, "Drafts") == 0 && in_box(a, "Trash") == 0 && in_box(a, "Junk") == 0,
	      "the mailboxes are there, and six in the Inbox");
	CHECK(sql("SELECT unseen FROM folders WHERE path='INBOX'") == 6, "unread: %d", (int)sql("SELECT unseen FROM folders WHERE path='INBOX'"));
	CHECK(sql("SELECT date FROM msgs ORDER BY uid LIMIT 1") == 1777881660, "dated when it came: %d", (int)sql("SELECT date FROM msgs ORDER BY uid LIMIT 1"));
	/* new mail is told, what was there at first isn't */
	while ((e = g_async_queue_try_pop(events))) {
		CHECK(e->kind != EV_NEW_MAIL, "the first visit's messages aren't news");
		event_free(e);
	}
	letter(7, "U7", "news");
	sync_get_mail(a);
	e = wait_for(EV_NEW_MAIL, 20);
	CHECK(e && e->ids->len == 1, "a new message is told");
	event_free(e);
	for (int i = 0; i < 300 && heard("CONNECT") != heard("SENT"); i++)
		g_usleep(10000);
	CHECK(heard("CONNECT") == heard("SENT"), "no connection stays open: %d, %d", heard("CONNECT"), heard("SENT"));

	/* from here on the server doesn't answer, and it makes no difference */
	conf("cut 0");
	sync_get_mail(a);
	e = wait_for(EV_ERROR, 20);
	CHECK(e && e->code == MAIL_ERR_NET && e->text && strstr(e->text, "The connection"), "the server doesn't answer: %s", e ? e->text : "nothing said");
	event_free(e);
	GArray *u = store_uids(ui_db, inbox), *one = g_array_new(FALSE, FALSE, sizeof(guint32));
	g_array_append_val(one, g_array_index(u, guint32, 0));
	CHECK(sync_set_flags(a, inbox, one, TRUE, F_SEEN | F_FLAGGED) && done(a) && sql("SELECT COUNT(*) FROM msgs WHERE (flags & 5)=5") == 1, "marked");
	CHECK(sync_move(a, inbox, one, 0, ROLE_ARCHIVE) && done(a) && in_box(a, "Archive") == 1 && in_box(a, "INBOX") == 6, "into an Archive that wasn't there");
	CHECK(sync_move(a, box_of(a, ROLE_ARCHIVE), one, inbox, 0) && done(a) && in_box(a, "Archive") == 0 && in_box(a, "INBOX") == 7, "and out again");
	CHECK(sql("SELECT COUNT(*) FROM msgs WHERE (flags & 5)=5") == 1, "its marks are still on it");
	CHECK(sync_delete(a, inbox, one, FALSE) && done(a) && in_box(a, "Trash") == 1, "into the Trash");
	CHECK(sync_move_back(a, box_of(a, ROLE_TRASH), inbox, "<kowhai@example.invalid>") && done(a) && in_box(a, "INBOX") == 7, "and back, by its Message-ID");
	sync_delete(a, inbox, one, FALSE);
	CHECK(done(a) && sync_delete(a, box_of(a, ROLE_TRASH), one, TRUE) && done(a) && in_box(a, "Trash") == 0, "for good");
	GPtrArray *h = here(a);
	CHECK(h->len == 6, "%u here", h->len);
	g_ptr_array_free(h, TRUE);

	/* mailboxes */
	sync_mailbox(a, MB_NEW, 0, "Whānau");
	e = wait_for(EV_MAILBOX, 20);
	gint64 wh = e ? e->folder : 0;
	CHECK(e && !e->text && wh, "a mailbox made: %s", e ? e->text : "no answer");
	event_free(e);
	sync_mailbox(a, MB_NEW, wh, "Kids");
	e = wait_for(EV_MAILBOX, 20);
	gint64 kids = e ? e->folder : 0;
	CHECK(kids && in_box(a, "Wh&AQE-nau/Kids") == 0, "one inside it");
	event_free(e);
	sync_mailbox(a, MB_NEW, 0, "WHĀNAU");
	e = wait_for(EV_MAILBOX, 20);
	CHECK(e && e->text, "not two of a name");
	event_free(e);
	sync_mailbox(a, MB_RENAME, wh, "Family");
	e = wait_for(EV_MAILBOX, 20);
	CHECK(e && !e->text && e->folder == wh && in_box(a, "Family/Kids") == 0, "renamed, and the one inside with it: %s", e ? e->text : "");
	event_free(e);
	g_array_index(one, guint32, 0) = g_array_index(u, guint32, 1);
	CHECK(sync_move(a, inbox, one, kids, 0) && done(a) && in_box(a, "Family/Kids") == 1, "moved into it");
	sync_mailbox(a, MB_DELETE, wh, NULL);
	e = wait_for(EV_MAILBOX, 20);
	CHECK(e && e->text, "not deleted with others inside");
	event_free(e);
	sync_mailbox(a, MB_DELETE, kids, NULL);
	e = wait_for(EV_MAILBOX, 20);
	CHECK(e && !e->text && in_box(a, "Family/Kids") == -1 && in_box(a, "Trash") == 1, "deleted: its message is in the Trash");
	event_free(e);
	sync_mailbox(a, MB_DELETE, inbox, NULL);
	e = wait_for(EV_MAILBOX, 20);
	CHECK(e && e->text, "the Inbox stays");
	event_free(e);

	/* drafts: each saving takes the last one's place */
	char *id = NULL;
	GBytes *b = write_letter(a, "A letter", "first thoughts", &id, TRUE);
	CHECK(sync_save_draft(a, id, b) && done(a) && in_box(a, "Drafts") == 1, "a draft");
	g_bytes_unref(b);
	b = write_letter(a, "A letter", "second thoughts", &id, TRUE);
	CHECK(sync_save_draft(a, id, b) && done(a) && in_box(a, "Drafts") == 1, "saved again: one draft, %d", in_box(a, "Drafts"));
	gint64 drafts = box_of(a, ROLE_DRAFTS), row = sql("SELECT m.id FROM msgs m, folders f WHERE f.id=m.folder AND f.role=2");
	GBytes *kept = store_body(ui_db, row);
	CHECK(kept && g_bytes_equal(kept, b), "the newer one");
	CHECK(hits(a, drafts, "second") == 1 && hits(a, drafts, "first thoughts") == 0, "and it's found by its words");
	g_bytes_unref(kept);
	g_bytes_unref(b);
	sync_discard_draft(a, id, drafts, 0);
	CHECK(done(a) && in_box(a, "Drafts") == 0 && hits(a, drafts, "second") == 0, "thrown away");

	/* sent: the copy is here, with who it was blind-copied to */
	GPtrArray *to = g_ptr_array_new();
	g_ptr_array_add(to, "kea@example.invalid");
	g_clear_pointer(&id, g_free);
	b = write_letter(a, "On its way", "with the ferry", &id, FALSE);
	CHECK(sync_send(a, to, b, 0, 0), "to be sent");
	CHECK(code_of(wait_for(EV_SENT, 20)) == -1, "it's sent");
	sync_do_waiting(a);
	CHECK(done(a) && in_box(a, "Sent") == 1, "a copy is in Sent");
	kept = store_body(ui_db, sql("SELECT m.id FROM msgs m, folders f WHERE f.id=m.folder AND f.role=3"));
	CHECK(kept && g_bytes_equal(kept, b), "as it was written");
	if (kept)
		g_bytes_unref(kept);
	g_bytes_unref(b);
	h = here(a);
	CHECK(h->len == 7, "%u here", h->len);
	g_ptr_array_free(h, TRUE);
	CHECK(!sql("SELECT COUNT(*) FROM bodies"), "nothing is kept twice");

	/* searching the text: capitals or not, and what's in another mailbox isn't found */
	CHECK(hits(a, inbox, "TWO DOTS") == 5 && hits(a, inbox, "rimu") == 1 && hits(a, inbox, "ferry") == 0 && hits(a, box_of(a, ROLE_SENT), "FERRY") == 1,
	      "searched: %d %d", hits(a, inbox, "TWO DOTS"), hits(a, inbox, "rimu"));
	/* the store of words damaged: it's made anew, and the mail's own store isn't blamed */
	sync_stop(a);
	g_usleep(500000);
	char *w = g_build_filename(g_get_user_cache_dir(), "g4linux", "mail", "words.db", NULL);
	CHECK(g_file_set_contents(w, "this isn't a database, and never was: it only has the name of one. So it's thrown away.", -1, NULL), "words");
	conf("%s", "");
	sync_start(a);
	CHECK(hits(a, inbox, "two dots") == 5, "searched after that: %d", hits(a, inbox, "two dots"));
	char *mark = g_build_filename(dir_data(), "cache.db.check", NULL);
	CHECK(!g_file_test(mark, G_FILE_TEST_EXISTS), "the mail's store isn't blamed");
	g_free(mark);
	g_free(w);

	/* stopped at once, though the server is slow */
	conf("slow 1000");
	sync_get_mail(a);
	g_usleep(300000);
	gint64 t = g_get_monotonic_time();
	sync_stop(a);
	CHECK(g_get_monotonic_time() - t < 200000, "stopping doesn't wait: %d ms", (int)((g_get_monotonic_time() - t) / 1000));
	/* a wrong password is asked for once, not again and again */
	conf("refuse [AUTH] no");
	g_usleep(4000000);
	while ((e = g_async_queue_try_pop(events)))
		event_free(e);
	sync_start(a);
	CHECK(code_of(wait_for(EV_ERROR, 20)) == MAIL_ERR_AUTH, "a wrong password");
	quiet();
	g_usleep(2000000);
	CHECK(!heard("CONNECT"), "and then nobody tries it again");
	/* the mailbox is in use: not worth a word at first */
	conf("locked [IN-USE] the phone has it");
	sync_restart(a);
	e = wait_for(EV_ERROR, 3);
	CHECK(!e, "in use: %s", e ? e->text : "");
	event_free(e);
	sync_stop(a);
	g_usleep(300000);
	/* started anew again and again while it's fetching: one visitor doesn't take what another has */
	for (int i = 0; i < 60; i++) {
		char *n = g_strdup_printf("N%d", i);
		letter(20 + i, n, n);
		g_free(n);
	}
	conf("slow 2");
	sync_start(a);
	for (int i = 0; i < 40; i++) {
		sync_restart(a);
		g_usleep((gulong)g_random_int_range(1000, 200000));
	}
	for (int i = 0; i < 200 && sql("SELECT COUNT(*) FROM popped WHERE gone=0") < left_there(); i++) {
		sync_get_mail(a);
		g_usleep(100000);
	}
	sync_stop(a);
	g_usleep(500000);
	int n60 = (int)sql("SELECT COUNT(*) FROM msgs WHERE subject GLOB 'N[0-9]*'"), d60 = (int)sql("SELECT COUNT(DISTINCT subject) FROM msgs WHERE subject GLOB 'N[0-9]*'");
	CHECK(n60 == 60 && d60 == 60, "started anew 40 times while 60 came: %d messages, %d of them different", n60, d60);
	/* all of it is there when Mail starts again */
	h = here(a);
	CHECK(h->len == 67, "%u here", h->len);
	g_ptr_array_free(h, TRUE);
	g_array_unref(u);
	g_array_unref(one);
	g_ptr_array_unref(to);
	g_free(id);
}

/* Run until it's killed (mail-pop3.sh does), or everything has been fetched and removed there; then "finished". */
static void t_run(void)
{
	Account *a = account("run", "pops");
	a->pop_leave = FALSE;
	for (int i = 0; i < 50; i++) {
		int r = visit(a, NULL, NULL);
		if (r == -1 && !left_there())
			break;
	}
	printf("finished\n");
}

/* ...and afterwards: DIR/first has what was in the mailbox. */
static void t_ran(void)
{
	Account *a = account("run", "pops");
	char *box = g_build_filename(D, "box", NULL), *first = g_build_filename(D, "first", NULL), *away = g_build_filename(D, "away", NULL);
	CHECK(!left_there(), "%d left on the server", left_there());
	g_rename(box, away);
	g_rename(first, box);
	GPtrArray *all = there();
	g_rename(box, first);
	g_rename(away, box);
	all_here(a, all, "after it was killed over and over");
	printf("     %u messages\n", all->len);
	g_ptr_array_free(all, TRUE);
}

static double cpu_ms(void)
{
	struct rusage r;
	getrusage(RUSAGE_SELF, &r);
	return (double)(r.ru_utime.tv_sec + r.ru_stime.tv_sec) * 1000 + (double)(r.ru_utime.tv_usec + r.ru_stime.tv_usec) / 1000;
}

static double timed(Account *a, PopMemory *m, const char *what, int n)
{
	PopBox *b = popbox_open(a, ui_db);
	PopWatch w = {yes, NULL, NULL, on_arrived, NULL};
	GError *e = NULL;
	double c = cpu_ms();
	gint64 t = g_get_monotonic_time();
	popbox_check(b, m, &w, NULL, &e);
	c = cpu_ms() - c;
	CHECK(!e, "%s: %s", what, SAID(e));
	printf("     %6d messages, %s: %.1f ms of the processor, %.1f ms in all\n", n, what, c, (double)(g_get_monotonic_time() - t) / 1000);
	g_clear_error(&e);
	popbox_close(b);
	return c;
}

static void t_many(int n)
{
	double full[2];
	int few_n = n / 4;
	const int N[] = {few_n, n};
	empty_box();
	for (int k = 0; k < 2; k++) {
		char *id = g_strdup_printf("many%d", k);
		Account *a = account(id, "pops");
		PopMemory m = {0}, none = {0};
		conf("pipelining;many %d", N[k]);
		PopBox *b = popbox_open(a, ui_db);
		popbox_prepare(b, yes, NULL);
		popbox_close(b);
		arrived_n = 0;
		timed(a, &m, "fetched", N[k]);
		CHECK(arrived_n == N[k], "%d of %d arrived", arrived_n, N[k]);
		timed(a, &m, "nothing new", N[k]);
		quiet();
		timed(a, &m, "nothing new", N[k]);
		CHECK(!heard("UIDL"), "then the list isn't even asked for");
		full[k] = timed(a, &none, "the whole list compared", N[k]);
		conf("pipelining;many %d", N[k] + 1);
		timed(a, &m, "one new one", N[k]);
		CHECK(arrived_n == N[k] + 1, "one more: %d", arrived_n);
		if (!k) {
			conf("pipelining;many %d;names X", N[k] + 1);
			quiet();
			popbox_memory_clear(&m);
			timed(a, &m, "all by new names", N[k]);
			CHECK(arrived_n == N[k] + 1 && !heard("RETR"), "none is fetched again: %d, %d", arrived_n, heard("RETR"));
		}
		popbox_memory_clear(&m);
		popbox_memory_clear(&none);
		g_free(id);
	}
	CHECK(full[1] < 8 * full[0] + 20, "four times as many take four times as long, not sixteen: %.1f and %.1f ms", full[0], full[1]);
}

/* Setting an account up: what's found, and by which way in. */
static void web(const char *domain, const char *incoming)
{
	char *f = g_build_filename(D, "web", domain, NULL);
	char *s = g_strdup_printf("<clientConfig><emailProvider id=\"x\">%s<outgoingServer type=\"smtp\"><hostname>localhost</hostname><port>%d</port>"
				  "<socketType>SSL</socketType><username>%%EMAILADDRESS%%</username><authentication>password-cleartext</authentication></outgoingServer>"
				  "</emailProvider></clientConfig>", incoming, port_of("smtp"));
	g_file_set_contents(f, s, -1, NULL);
	g_free(s);
	g_free(f);
}

static char *server_xml(const char *type, int port, const char *sock)
{
	return g_strdup_printf("<incomingServer type=\"%s\"><hostname>localhost</hostname><port>%d</port><socketType>%s</socketType>"
			       "<username>%%EMAILLOCALPART%%</username><authentication>password-cleartext</authentication></incomingServer>", type, port, sock);
}

static void t_setup(void)
{
	few(1);
	conf("%s", "");
	char *base = g_strdup_printf("https://localhost:%d/", port_of("web"));
	g_setenv("G4_MAIL_ISPDB", base, TRUE);
	char *pops = server_xml("pop3", port_of("pops"), "SSL"), *pop = server_xml("pop3", port_of("pop"), "STARTTLS"), *imap = server_xml("imap", 993, "SSL");
	char *plain = server_xml("pop3", port_of("bare"), "plain"), *both = g_strconcat(pops, imap, NULL), *two = g_strconcat(plain, pop, NULL);
	web("only.example.invalid", pops);
	web("both.example.invalid", both);
	web("two.example.invalid", two);
	web("plain.example.invalid", plain);
	static const struct { const char *email; int want; gboolean ok, pop; Security sec; } T[] = {
		{"tui@only.example.invalid", IN_ANY, TRUE, TRUE, SEC_TLS}, {"tui@only.example.invalid", IN_IMAP, FALSE, FALSE, SEC_TLS},
		{"tui@both.example.invalid", IN_ANY, TRUE, FALSE, SEC_TLS}, {"tui@both.example.invalid", IN_POP, TRUE, TRUE, SEC_TLS},
		{"tui@two.example.invalid", IN_ANY, TRUE, TRUE, SEC_STARTTLS}, {"tui@plain.example.invalid", IN_ANY, FALSE, FALSE, SEC_TLS},
	};
	for (gsize i = 0; i < G_N_ELEMENTS(T); i++) {
		Account *a = account_new();
		a->email = g_strdup(T[i].email);
		a->want = T[i].want;
		GError *e = NULL;
		gboolean ok = autoconfig_find(a, NULL, &e);
		CHECK(ok == T[i].ok && (!ok || (a->pop == T[i].pop && a->imap_sec == T[i].sec)), "%s (%d): %s, %s", T[i].email, T[i].want,
		      ok ? a->pop ? "POP3" : "IMAP" : "nothing", SAID(e));
		if (ok && a->pop) {
			gboolean none = TRUE;
			CHECK(account_try_in(a, PASSWORD, FALSE, &none, &e) && !none, "...and signed in: %s", SAID(e));
			g_clear_error(&e);
			CHECK(!account_try_in(a, "wrong", FALSE, NULL, &e) && CODE(e) == MAIL_ERR_AUTH, "...a wrong password: %s", SAID(e));
		}
		g_clear_error(&e);
		account_free(a);
	}
	/* typed in: a server where nobody speaks IMAP, at a port of its own */
	static const struct { const char *how; int want; int code; gboolean pop; } P[] = {
		{"pops", IN_ANY, -1, TRUE}, {"pop", IN_ANY, -1, TRUE}, {"pops", IN_POP, -1, TRUE}, {"pop", IN_POP, -1, TRUE},
		{"pops", IN_IMAP, MAIL_ERR_POP3, FALSE}, {"bare", IN_POP, MAIL_ERR_TLS, FALSE}, {"badcert", IN_POP, MAIL_ERR_CERT, TRUE},
	};
	for (gsize i = 0; i < G_N_ELEMENTS(P); i++) {
		Account *a = account_new();
		a->email = g_strdup("tui@example.invalid");
		a->imap_host = g_strdup("localhost");
		a->imap_port = port_of(P[i].how);
		a->want = P[i].want;
		GError *e = NULL;
		gboolean none = TRUE;
		quiet();
		account_try_in(a, PASSWORD, FALSE, &none, &e);
		CHECK(CODE(e) == P[i].code && a->pop == P[i].pop, "typed in, %s (%d): %d %s, %s", P[i].how, P[i].want, CODE(e), SAID(e), a->pop ? "POP3" : "not POP3");
		CHECK(!heard("IN THE CLEAR"), "%s: something was said in the clear", P[i].how);
		g_clear_error(&e);
		account_free(a);
	}
	/* one that can't leave messages there */
	Account *a = account("setup", "pops");
	gboolean none = FALSE;
	conf("no-uidl");
	CHECK(account_try_in(a, PASSWORD, FALSE, &none, NULL) && none, "a server without UIDL is known when the account is set up");
	/* and the settings are kept as they were chosen */
	g_free(a->id);
	a->id = NULL;
	a->pop_leave = FALSE;
	a->pop_days = 14;
	a->pop_follow = TRUE;
	accounts_save();
	Account *b = account("setup2", "pop");
	b->pop = FALSE;
	accounts_save();
	g_ptr_array_set_size(accounts, 0);
	accounts_load();
	a = accounts->pdata[0];
	b = accounts->pdata[1];
	CHECK(accounts->len == 2 && a->pop && !a->pop_leave && a->pop_days == 14 && a->pop_follow && !b->pop && b->pop_leave, "the settings are kept");
	g_free(base);
	g_free(pops);
	g_free(pop);
	g_free(imap);
	g_free(plain);
	g_free(both);
	g_free(two);
}

int main(int argc, char **argv)
{
	if (argc < 3)
		return 2;
	const char *what = argv[1];
	int n = argc > 3 ? atoi(argv[3]) : 0;
	D = argv[2];
	mail_debug = g_getenv("G4_MAIL_DEBUG") != NULL;
	events = g_async_queue_new();
	setvbuf(stdout, NULL, _IOLBF, 0);
	ui_db = store_open();
	quiet();
	if (!strcmp(what, "signing")) t_signing();
	else if (!strcmp(what, "bytes")) t_bytes();
	else if (!strcmp(what, "cut")) t_cut(MAX(n, 1));
	else if (!strcmp(what, "quit")) t_quit();
	else if (!strcmp(what, "names")) t_names();
	else if (!strcmp(what, "trouble")) t_trouble();
	else if (!strcmp(what, "rules")) t_rules();
	else if (!strcmp(what, "disk")) t_disk();
	else if (!strcmp(what, "damage")) t_damage();
	else if (!strcmp(what, "mail")) t_mail();
	else if (!strcmp(what, "run")) t_run();
	else if (!strcmp(what, "ran")) t_ran();
	else if (!strcmp(what, "many")) t_many(n ? n : 4000);
	else if (!strcmp(what, "setup")) t_setup();
	else return 2;
	printf("%s: %d passed, %d failed\n", what, passes, fails);
	return fails ? 1 : 0;
}
