/* SPDX-License-Identifier: GPL-2.0-or-later */
/* mail-pop3.sh's: Mail and a POP3 server that goes wrong (mail-pop3-server.py). Mail's own code but the window, which this file
 * stands in for. One case for each run:   mail-pop3 CASE DIR   with the server's ports in DIR/ports. */
#include "mail.h"
#include <arpa/inet.h>
#include <glib/gstdio.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/file.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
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

/* ---- What goes wrong underneath: the calls that Mail makes, failing when they're told to (mail-pop3.sh links with --wrap) ---- */

static struct {
	GThread *me;            /* whose calls count (NULL: none) */
	int calls, at;          /* so many so far; the one that fails, */
	int die_at;             /* ...or that Mail is killed at */
	gboolean ever;          /* ...and all after it */
	const char *only;       /* only this kind of call; */
	const char *sql;        /* of statements with this in them */
	const char *file;       /* reading files whose names end so: there's a bad place in them, whoever reads */
	int file_fd;
	gboolean no_list;       /* no folder can be read to its end, whoever reads */
	int slow_ms;            /* an fsync takes so long */
	gint64 ahead;           /* the clock, in seconds */
	char what[200];         /* the last that failed */
	GString *synced;        /* folders whose names were put on the disk, a line for each */
	int ports[4][2];        /* a port that's asked for, and the one that's really there for it (0: nobody) */
} fault = {.file_fd = -1};

static gboolean goes_wrong(const char *what, const char *more)
{
	if (fault.me != g_thread_self() || (fault.only && strcmp(what, fault.only)) || (fault.sql && !(more && strstr(more, fault.sql))))
		return FALSE;
	fault.calls++;
	if (fault.die_at && fault.calls == fault.die_at)
		_exit(9);
	if (fault.calls != fault.at && !(fault.ever && fault.at && fault.calls > fault.at))
		return FALSE;
	if (fault.calls == fault.at)
		g_snprintf(fault.what, sizeof fault.what, "%s %.150s", what, more ? more : "");
	return TRUE;
}

static void faults(int at, gboolean ever, const char *only, const char *in_sql)
{
	fault.me = g_thread_self();
	fault.calls = 0;
	fault.at = at;
	fault.ever = ever;
	fault.only = only;
	fault.sql = in_sql;
	*fault.what = 0;
}

static int no_faults(void)
{
	fault.me = NULL;
	return fault.calls;
}

#define SHIM(type, name, args, pass, what, more, wrong) \
	type __real_##name args; \
	type __wrap_##name args; \
	type __wrap_##name args { if (goes_wrong(what, more)) { wrong; } return __real_##name pass; }

SHIM(int, sqlite3_step, (sqlite3_stmt *s), (s), "step", sqlite3_sql(s), return SQLITE_IOERR)
SHIM(int, sqlite3_exec, (sqlite3 *db, const char *q, int (*f)(void *, int, char **, char **), void *u, char **e), (db, q, f, u, e), "exec", q,
     if (e) *e = NULL; return SQLITE_IOERR)
SHIM(ssize_t, write, (int fd, const void *d, size_t n), (fd, d, n), "write", NULL, errno = ENOSPC; return -1)
SHIM(int, rename, (const char *a, const char *b), (a, b), "rename", b, errno = EIO; return -1)
SHIM(int, unlink, (const char *f), (f), "unlink", f, errno = EIO; return -1)
SHIM(int, mkdir, (const char *f, mode_t m), (f, m), "mkdir", f, errno = ENOSPC; return -1)
SHIM(int, g_rename, (const char *a, const char *b), (a, b), "g_rename", b, errno = EIO; return -1)
SHIM(int, g_unlink, (const char *f), (f), "g_unlink", f, errno = EIO; return -1)

ssize_t __real_read(int fd, void *d, size_t n);
ssize_t __wrap_read(int fd, void *d, size_t n);
ssize_t __wrap_read(int fd, void *d, size_t n)
{
	if (goes_wrong("read", NULL) || (fd >= 0 && fd == fault.file_fd)) {
		errno = EIO;
		return -1;
	}
	return __real_read(fd, d, n);
}

int __real_close(int fd);
int __wrap_close(int fd);
int __wrap_close(int fd)
{
	if (fd >= 0 && fd == fault.file_fd)
		fault.file_fd = -1;
	int r = __real_close(fd);
	if (goes_wrong("close", NULL)) {
		errno = EIO;
		return -1;
	}
	return r;
}

int __real_open(const char *f, int how, ...);
int __real_open64(const char *f, int how, ...);
int __wrap_open(const char *f, int how, ...);
int __wrap_open64(const char *f, int how, ...);
static int opened(const char *f, int fd)
{
	if (fault.file && g_str_has_suffix(f, fault.file))
		fault.file_fd = fd;
	return fd;
}
int __wrap_open(const char *f, int how, ...)
{
	va_list ap;
	va_start(ap, how);
	int mode = how & O_CREAT ? va_arg(ap, int) : 0;
	va_end(ap);
	if (goes_wrong("open", f)) {
		errno = how & O_CREAT ? ENOSPC : EIO;
		return -1;
	}
	return opened(f, __real_open(f, how, mode));
}
int __wrap_open64(const char *f, int how, ...)
{
	va_list ap;
	va_start(ap, how);
	int mode = how & O_CREAT ? va_arg(ap, int) : 0;
	va_end(ap);
	if (goes_wrong("open", f)) {
		errno = how & O_CREAT ? ENOSPC : EIO;
		return -1;
	}
	return opened(f, __real_open64(f, how, mode));
}

int __real_fsync(int fd);
int __wrap_fsync(int fd);
int __wrap_fsync(int fd)
{
	if (fault.slow_ms)
		g_usleep((gulong)fault.slow_ms * 1000);
	if (goes_wrong("fsync", NULL)) {
		errno = EIO;
		return -1;
	}
	if (fault.synced && fault.me == g_thread_self()) {
		char *l = g_strdup_printf("/proc/self/fd/%d", fd), *to = g_file_read_link(l, NULL);
		g_string_append_printf(fault.synced, "%s\n", to ? to : "?");
		g_free(l);
		g_free(to);
	}
	return __real_fsync(fd);
}

struct dirent *__real_readdir(DIR *d);
struct dirent *__wrap_readdir(DIR *d);
struct dirent *__wrap_readdir(DIR *d)
{
	if (goes_wrong("readdir", NULL) || fault.no_list) {
		errno = EIO;
		return NULL;
	}
	return __real_readdir(d);
}
struct dirent64 *__real_readdir64(DIR *d);
struct dirent64 *__wrap_readdir64(DIR *d);
struct dirent64 *__wrap_readdir64(DIR *d)
{
	if (goes_wrong("readdir", NULL) || fault.no_list) {
		errno = EIO;
		return NULL;
	}
	return __real_readdir64(d);
}

int __real_connect(int fd, const struct sockaddr *a, socklen_t n);
int __wrap_connect(int fd, const struct sockaddr *a, socklen_t n);
int __wrap_connect(int fd, const struct sockaddr *a, socklen_t n)
{
	struct sockaddr_storage to = {0};
	in_port_t *port = a->sa_family == AF_INET ? &((struct sockaddr_in *)&to)->sin_port : a->sa_family == AF_INET6 ? &((struct sockaddr_in6 *)&to)->sin6_port : NULL;
	memcpy(&to, a, MIN(n, sizeof to));
	for (gsize i = 0; port && i < G_N_ELEMENTS(fault.ports); i++)
		if (fault.ports[i][0] && ntohs(*port) == fault.ports[i][0]) {
			if (!fault.ports[i][1]) {
				errno = ECONNREFUSED;
				return -1;
			}
			*port = htons((in_port_t)fault.ports[i][1]);
			break;
		}
	return __real_connect(fd, (struct sockaddr *)&to, n);
}

gint64 __real_g_get_real_time(void);
gint64 __wrap_g_get_real_time(void);
gint64 __wrap_g_get_real_time(void) { return __real_g_get_real_time() + fault.ahead * G_USEC_PER_SEC; }

/* Letters that are the end of whoever reads them ("X-Ends-Mail: yes"); or only of the Mail that's used, not of one that tries it
 * ("here"); at the second look ("second"); or once, and it isn't their fault ("once": if there's a file DIR/once). */
static gboolean only_trying;
Message *__real_mime_parse(GBytes *raw);
Message *__wrap_mime_parse(GBytes *raw);
Message *__wrap_mime_parse(GBytes *raw)
{
	static int looks;
	gsize n;
	const char *d = g_bytes_get_data(raw, &n), *x = d ? g_strstr_len(d, (gssize)MIN(n, 2000), "\r\nX-Ends-Mail: ") : NULL;
	if (x) {
		char *how = g_strndup(x + 15, MIN(6, n - (gsize)(x + 15 - d))), *once = g_build_filename(D ? D : "/", "once", NULL);
		if (g_str_has_prefix(how, "yes") || (g_str_has_prefix(how, "here") && !only_trying) || (g_str_has_prefix(how, "second") && ++looks == 2) ||
		    (g_str_has_prefix(how, "once") && unlink(once) == 0))
			raise(SIGKILL);
		g_free(how);
		g_free(once);
	}
	return __real_mime_parse(raw);
}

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

/* The numbers after WHAT in the log: each lower than the one before, or the first after another line? */
static gboolean falling(const char *what)
{
	char *f = g_build_filename(D, "log", NULL), *s = NULL;
	int last = G_MAXINT, n = 0;
	gboolean ok = TRUE;
	g_file_get_contents(f, &s, NULL, NULL);
	gchar **l = g_strsplit(s ? s : "", "\n", -1);
	for (int i = 0; l[i]; i++) {
		int v = g_str_has_prefix(l[i], what) ? atoi(l[i] + strlen(what)) : G_MAXINT;
		ok = ok && (v < last || v == G_MAXINT);
		last = v;
		n += v != G_MAXINT;
	}
	g_strfreev(l);
	g_free(s);
	g_free(f);
	return ok && n > 1;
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
		popbox_prepare(b, yes, NULL, NULL);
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
		if (!strcmp(n, "found-again") || !strcmp(n, "set-aside") || !strcmp(n, "reading"))
			continue;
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

static guint32 uid_at(Account *a, int role, guint i);
static GArray *just(guint32 uid);
static int put_apart(Account *a);
static void wipe(const char *d);
static void copy(const char *from, const char *to);
static void a_day(Account *a, gboolean check);
static Event *wait_for(EventKind kind, int seconds);
static void letter_on(int n, const char *name, const char *subject, gint64 when);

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
				/* (the server may not have noticed yet that the last one is over) */
				for (int w = 0; (r = visit(a, NULL, NULL)) == MAIL_ERR_BUSY && w < 100; w++)
					g_usleep(20000);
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
	CHECK(falling("DELE "), "from the highest number down, should a server count anew at once");
	CHECK(code == -1 && !left_there() && heard("REMOVED 250") == 2 && heard("REMOVED 100") == 1 && !heard("RETR"), "600 removed: %d left, %d and %d", left_there(), code, heard("REMOVED"));
	few(5);
	p = account("quitfew", "pops");
	p->pop_leave = FALSE;
	quiet();
	conf("%s", "");
	visit(p, NULL, NULL);
	CHECK(falling("DELE ") && !left_there(), "...and so it is with a few");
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
	static const char *const KEPT[] = {"quitkept0", "quitkept1", "quitkept2"}, *const BY[] = {"names-are-numbers", "", "no-top"};
	for (int i = 0; i < 3; i++) {
		few(1);
		a = account(KEPT[i], "pops");
		a->pop_leave = FALSE;
		conf("%s;quit-cut", BY[i]);
		visit(a, NULL, NULL);
		letter(9, i ? "U1" : "U9", "KOWHAI");
		a->pop_leave = TRUE;
		conf("%s", BY[i]);
		visit(a, NULL, NULL);
		h = here(a);
		CHECK(h->len == 2 && left_there() == 1, "the new one, as long, by the old one's name (%d): %u here", i, h->len);
		g_ptr_array_free(h, TRUE);
	}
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

	/* one name that's used again, for a message of another length */
	for (int k = 0; k < 2; k++) {
		few(3);
		a = account(k ? "reuse2" : "reuse1", "pops");
		conf("%s", k ? "no-top" : "");
		visit(a, NULL, NULL);
		all = there();
		g_unlink(f);
		letter(7, "U1", "a longer subject than before");
		now = there();
		g_ptr_array_add(all, g_bytes_ref(now->pdata[2]));
		g_ptr_array_free(now, TRUE);
		visit(a, NULL, NULL);
		all_here(a, all, "one name used again");
		g_ptr_array_free(all, TRUE);
	}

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
		CHECK(!heard("RETR") && heard("TOP") <= 1, "and then they're known: %d looked at", heard("TOP"));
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
	for (int k = 0; k < 2; k++) {
		few(1);
		a = account(k ? "twin1" : "twin0", "pops");
		conf("names-twice%s", k ? ";no-top" : "");
		visit(a, NULL, NULL);
		letter(2, "U2", "KOWHAI");
		all = there();
		visit(a, NULL, NULL);
		all_here(a, all, "two of one name and one length");
		g_ptr_array_free(all, TRUE);
	}

	/* names that are only the messages' numbers, and all are of one length: the first go there, others come */
	static const char *const BY[] = {"names-are-numbers", "names-are-numbers;no-top", "names-are-numbers;pipelining"};
	for (gsize i = 0; i < G_N_ELEMENTS(BY); i++) {
		empty_box();
		for (int k = 1; k <= 6; k++) {
			char *n = g_strdup_printf("E%d", k);
			letter(k, n, n);
			g_free(n);
		}
		char *id = g_strdup_printf("numbers%d", (int)i);
		a = account(id, "pops");
		conf("%s", BY[i]);
		visit(a, &m, NULL);
		all = there();
		for (int k = 1; k <= 3; k++) {          /* (one, then two more: a new one isn't always the last) */
			static const char *const GO[] = {"00001,E1", "00002,E2", "00004,E4"};
			char *g = g_build_filename(D, "box", GO[k - 1], NULL), *n = g_strdup_printf("F%d", k);
			g_unlink(g);
			letter(10 + k, n, n);
			g_free(g);
			g_free(n);
			if (k == 2)
				continue;
			now = there();
			for (guint j = now->len - (k == 1 ? 1 : 2); j < now->len; j++)
				g_ptr_array_add(all, g_bytes_ref(now->pdata[j]));
			g_ptr_array_free(now, TRUE);
			popbox_memory_clear(&m);
			visit(a, &m, NULL);
			visit(a, &m, NULL);
			all_here(a, all, "names that are numbers, and messages of one length");
		}
		quiet();
		popbox_memory_clear(&m);
		visit(a, &m, NULL);
		CHECK(heard("TOP") + heard("RETR") <= 1, "%s: nothing new, and %d are looked at", BY[i], heard("TOP") + heard("RETR"));
		popbox_memory_clear(&m);
		g_ptr_array_free(all, TRUE);
		g_free(id);
	}
	/* names that go by the messages' places, though they aren't numbers, and all are of one length: two go there, two others come */
	for (int k = 0; k < 2; k++) {
		few(0);
		static const char *const WAS[] = {"aaaa", "bbbb", "cccc", "dddd"}, *const IS[] = {"cccc", "dddd", "eeee", "ffff"};
		for (int i = 0; i < 4; i++) {
			char *n = g_strdup_printf("place-%d", i);
			letter_on(i + 1, n, WAS[i], 1777881600 + WAS[i][0]);
			g_free(n);
		}
		a = account(k ? "place1" : "place0", "pops");
		conf("%s", k ? "pipelining" : "");
		visit(a, NULL, NULL);
		all = there();
		for (int i = 0; i < 4; i++) {
			char *n = g_strdup_printf("place-%d", i);
			letter_on(i + 1, n, IS[i], 1777881600 + IS[i][0]);
			g_free(n);
		}
		now = there();
		g_ptr_array_add(all, g_bytes_ref(now->pdata[2]));
		g_ptr_array_add(all, g_bytes_ref(now->pdata[3]));
		g_ptr_array_free(now, TRUE);
		quiet();
		visit(a, NULL, NULL);
		all_here(a, all, "names that go by the place");
		CHECK(heard("RETR") == 2, "only the new ones are fetched: %d", heard("RETR"));
		a->pop_leave = FALSE;
		visit(a, NULL, NULL);
		visit(a, NULL, NULL);
		all_here(a, all, "...and when they've gone from there");
		CHECK(!left_there(), "%d left there", left_there());
		g_ptr_array_free(all, TRUE);
	}
	/* a server that changes a message's headers each time: that's no reason to have it twice */
	few(3);
	a = account("restless", "pops");
	conf("%s", "");
	visit(a, NULL, NULL);
	all = there();
	f = (g_free(f), g_build_filename(D, "box", "00003,U3", NULL));
	char *was = NULL;
	g_file_get_contents(f, &was, NULL, NULL);
	was[g_strstr_len(was, -1, "08:0") - was + 3] = '5';
	g_file_set_contents(f, was, -1, NULL);
	g_free(was);
	quiet();
	visit(a, NULL, NULL);
	all_here(a, all, "a message whose headers are others now, but not its ID");
	CHECK(heard("TOP") == 1 && !heard("RETR"), "one was looked at, none fetched: %d, %d", heard("TOP"), heard("RETR"));
	g_ptr_array_free(all, TRUE);

	/* another server, or another user there: its names are its own */
	few(3);
	a = account("moved", "pops");
	conf("%s", "");
	visit(a, NULL, NULL);
	all = there();
	letter(1, "U1", "KOWHAI");
	letter(2, "U2", "RATA");
	now = there();
	g_ptr_array_add(all, g_bytes_ref(now->pdata[0]));
	g_ptr_array_add(all, g_bytes_ref(now->pdata[1]));
	g_ptr_array_free(now, TRUE);
	g_free(a->imap_user);
	a->imap_user = g_strdup("somebody.else");
	quiet();
	visit(a, NULL, NULL);
	all_here(a, all, "another user's messages by the same names");
	CHECK(heard("RETR") == 2, "only those are fetched: %d", heard("RETR"));
	g_ptr_array_free(all, TRUE);
	/* and back to the one before after a long time: what was deleted here stays deleted, and nothing comes twice */
	few(3);
	a = account("back", "pops");
	a->imap_user = g_strdup("tui");
	visit(a, NULL, NULL);
	PopBox *b = popbox_open(a, ui_db);
	GArray *folders = g_array_new(FALSE, FALSE, sizeof(gint64)), *one = store_uids(ui_db, box_of(a, ROLE_INBOX));
	g_array_set_size(one, 1);
	Op o = {.account = a->id, .kind = OP_DELETE, .folder = box_of(a, ROLE_INBOX), .uids = one, .add = TRUE};
	popbox_op(b, &o, folders, NULL);
	popbox_close(b);
	a->imap_user = g_strdup("kea");
	empty_box();
	letter(1, "U1", "another one's");
	visit(a, NULL, NULL);
	few(3);
	a->imap_user = g_strdup("tui");
	fault.ahead = 100 * 86400;
	quiet();
	visit(a, NULL, NULL);
	fault.ahead = 0;
	GPtrArray *h = here(a);
	CHECK(h->len == 3 && !heard("RETR"), "back at the first server after 100 days: %u here, %d fetched again", h->len, heard("RETR"));
	g_ptr_array_free(h, TRUE);
	g_array_unref(one);
	g_array_unref(folders);
	store_forget_account(ui_db, "back");
	CHECK(!sql("SELECT (SELECT COUNT(*) FROM popped WHERE account='back') + (SELECT COUNT(*) FROM popseen WHERE account='back')"), "a removed account is forgotten");

	/* a server that claims two million messages, and lists three */
	few(3);
	a = account("claims", "pops");
	conf("stat 2000000");
	struct rusage r0, r1;
	getrusage(RUSAGE_SELF, &r0);
	CHECK(visit(a, NULL, NULL) == -1, "a server that claims two million messages");
	getrusage(RUSAGE_SELF, &r1);
	CHECK(r1.ru_maxrss - r0.ru_maxrss < 40000, "%ld KB for that", r1.ru_maxrss - r0.ru_maxrss);
	GPtrArray *three = there();
	all_here(a, three, "its three");
	g_ptr_array_free(three, TRUE);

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
	sql("UPDATE popseen SET days=days+10");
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
	sql("UPDATE popped SET at=at-300*86400 WHERE account='swapped'");       /* (longer ago than the last mail) */
	sql("UPDATE popseen SET days=days+1 WHERE account='swapped'");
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
	popbox_prepare(b, yes, NULL, NULL);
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
	CHECK(popbox_prepare(b, yes, NULL, NULL), "files are found that nobody knew");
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

/* ---- Faults from underneath ---- */

static void set_back(Account *a, const char *how)
{
	(void)a;
	conf("%s", how);
	quiet();
}

/* As when Mail is started: the store looked at, what's waiting done, the files held against it, a visit. */
static int start_and_visit(Account *a)
{
	store_close(ui_db);
	char *say = store_check();
	g_free(say);
	ui_db = store_open();
	return visit(a, NULL, NULL);
}

/* How many files are kept apart, because they seemed to be here twice. */
static int put_apart(Account *a)
{
	char *d = g_build_filename(dir_data(), "local", a->id, "found-again", NULL);
	GDir *dir = g_dir_open(d, 0, NULL);
	int n = 0;
	while (dir && g_dir_read_name(dir))
		n++;
	if (dir)
		g_dir_close(dir);
	g_free(d);
	return n;
}

#define ALL_LIST "WHERE f.account=? AND m.folder=f.id AND m.uid<4026531840"

/* The list of what's here breaks off, once: nothing's taken for a stray, or for missing. */
static void t_listing(void)
{
	empty_box();
	Account *a = account("listing", "pops");
	set_back(a, "pipelining;many 200");
	visit(a, NULL, NULL);
	static const struct { const char *only, *sql; int at; } W[] = {
		{"step", ALL_LIST, 1}, {"step", ALL_LIST, 2}, {"step", ALL_LIST, 100}, {"step", ALL_LIST, 201}, {"readdir", NULL, 1}, {"readdir", NULL, 100},
	};
	for (gsize i = 0; i < G_N_ELEMENTS(W); i++) {
		PopBox *b = popbox_open(a, ui_db);
		faults(W[i].at, FALSE, W[i].only, W[i].sql);
		popbox_prepare(b, yes, NULL, NULL);
		no_faults();
		CHECK(*fault.what, "%s %d failed", W[i].only, W[i].at);
		popbox_close(b);
		GPtrArray *h = here(a);
		CHECK(h->len == 200 && !put_apart(a), "the list broke off (%s %d): %u messages are here, %d put apart", W[i].only, W[i].at, h->len, put_apart(a));
		CHECK(!sql("SELECT COUNT(*) FROM popped WHERE lost!=0"), "...and %d are taken for missing", (int)sql("SELECT COUNT(*) FROM popped WHERE lost!=0"));
		g_ptr_array_free(h, TRUE);
		quiet();
		CHECK(start_and_visit(a) == -1 && !heard("RETR"), "none is fetched again: %d", heard("RETR"));
		h = here(a);
		CHECK(h->len == 200, "after the next start: %u", h->len);
		g_ptr_array_free(h, TRUE);
	}
}

static guint32 be(const guchar *p, int n)
{
	guint32 v = 0;
	while (n--)
		v = v << 8 | *p++;
	return v;
}

/* A leaf of the store's index NAME, so far into it, written over: nobody has said yet that the store's damaged. */
static gboolean spoil(const char *name, int percent)
{
	char *q = g_strdup_printf("SELECT rootpage FROM sqlite_master WHERE name='%s'", name), *db = g_build_filename(dir_data(), "cache.db", NULL), *raw = NULL;
	guint32 page = (guint32)sql(q);
	gsize n = 0;
	g_free(q);
	store_close(ui_db);             /* (the last to use it: its log is written into it) */
	g_file_get_contents(db, &raw, &n, NULL);
	const guchar *f = (const guchar *)raw;
	guint32 size = f ? be(f + 16, 2) : 0;
	while (size > 1 && page && (gsize)page * size <= n) {
		const guchar *p = f + (gsize)(page - 1) * size;
		if (p[0] == 10) {
			memset(raw + (gsize)(page - 1) * size, 0xa5, size);
			gboolean ok = g_file_set_contents(db, raw, (gssize)n, NULL);
			g_free(raw);
			g_free(db);
			return ok;
		}
		guint32 cells = be(p + 3, 2), c = cells * (guint32)percent / 100;
		if (p[0] != 2)
			break;
		page = c < cells ? be(p + be(p + 12 + 2 * c, 2), 4) : be(p + 8, 4);
	}
	g_free(raw);
	g_free(db);
	return FALSE;
}

/* A damaged index, and nobody knows it yet: each message is here once, in its mailbox, at the first start, the second and the third. */
/* An index that's in order, but has less in it than there is (one page of the store was written, and another wasn't): it says that
 * messages aren't there that are. */
static void thin_index(void)
{
#define ONE "sqlite_autoindex_msgs_1"
	empty_box();
	Account *a = account("thin", "pops");
	set_back(a, "pipelining;many 200");
	visit(a, NULL, NULL);
	/* (a part of the messages is taken out, and put in again while SQLite doesn't know that it has the index) */
	char *e = NULL;
	sqlite3_exec(ui_db, "CREATE TABLE aside AS SELECT * FROM msgs WHERE uid%4=0; DELETE FROM msgs WHERE uid%4=0;"
			    "CREATE TABLE was AS SELECT * FROM sqlite_master WHERE name IN ('msgs', '" ONE "'); PRAGMA writable_schema=ON;"
			    "UPDATE sqlite_master SET sql=replace(sql, 'UNIQUE(folder, uid)', 'CHECK(1)') WHERE name='msgs';"
			    "DELETE FROM sqlite_master WHERE name='" ONE "'", NULL, NULL, &e);
	CHECK(!e, "%s", e);
	store_close(ui_db);
	ui_db = store_open();
	sqlite3_exec(ui_db, "INSERT INTO msgs SELECT * FROM aside; DROP TABLE aside; PRAGMA writable_schema=ON;"
			    "UPDATE sqlite_master SET sql=(SELECT sql FROM was WHERE name='msgs') WHERE name='msgs';"
			    "INSERT INTO sqlite_master SELECT * FROM was WHERE name='" ONE "'", NULL, NULL, &e);
	CHECK(!e, "%s", e);
	store_close(ui_db);
	ui_db = store_open();
	char *q = g_strdup_printf("SELECT COUNT(*) FROM msgs INDEXED BY " ONE " WHERE folder=%d AND uid>0", (int)box_of(a, ROLE_INBOX));
	CHECK(sql(q) > 100 && sql(q) < 200 && sql("SELECT COUNT(*) FROM msgs NOT INDEXED") == 200, "the index has %d, the table %d", (int)sql(q),
	      (int)sql("SELECT COUNT(*) FROM msgs NOT INDEXED"));
	start_and_visit(a);
	CHECK(sql("SELECT COUNT(*) FROM msgs NOT INDEXED") == 200 && !put_apart(a), "none is taken for a stray: %d, %d put apart",
	      (int)sql("SELECT COUNT(*) FROM msgs NOT INDEXED"), put_apart(a));
	g_free(q);
#undef ONE
}

static void t_index(void)
{
	static const int AT[] = {5, 50, 95};
	for (gsize k = 0; k < G_N_ELEMENTS(AT); k++) {
		empty_box();
		char *id = g_strdup_printf("index%d", (int)k);
		Account *a = account(id, "pops");
		set_back(a, "pipelining;many 1200");
		visit(a, NULL, NULL);
		PopBox *b = popbox_open(a, ui_db);
		GArray *folders = g_array_new(FALSE, FALSE, sizeof(gint64)), *u = store_uids(ui_db, box_of(a, ROLE_INBOX));
		gint64 made = 0;
		popbox_mailbox(b, MB_NEW, 0, "Family", &made, folders, NULL);
		g_array_set_size(u, 800);
		Op o = {.account = a->id, .kind = OP_MOVE, .folder = box_of(a, ROLE_INBOX), .dest = made, .uids = u};
		CHECK(popbox_op(b, &o, folders, NULL) && in_box(a, "Family") == 800, "800 moved");
		popbox_close(b);
		CHECK(spoil("sqlite_autoindex_msgs_1", AT[k]), "a leaf of the index is spoiled");
		/* (a clock that says the same as the last time: damaged stores of these seconds are there already) */
		for (int i = 0; !k && i < 60; i++) {
			GDateTime *t = g_date_time_new_now_local(), *then = g_date_time_add_seconds(t, i);
			char *name = g_date_time_format(then, "cache-damaged-%Y-%m-%d-%H%M%S.db"), *f = g_build_filename(dir_data(), name, NULL);
			g_file_set_contents(f, "an earlier one", -1, NULL);
			g_free(f);
			g_free(name);
			g_date_time_unref(then);
			g_date_time_unref(t);
		}
		ui_db = store_open();
		for (int i = 1; i <= 3; i++) {
			start_and_visit(a);
			char *q = g_strdup_printf("SELECT COUNT(DISTINCT m.subject) FROM msgs m, folders f WHERE m.folder=f.id AND f.account='%s'", id);
			if (i > 1) {            /* (the first start can't see them all) */
				GPtrArray *h = here(a);
				CHECK(h->len == 1200 && sql(q) == 1200, "start %d: %u here, %d different ones", i, h->len, (int)sql(q));
				CHECK(in_box(a, "Family") == 800, "...%d where they were put", in_box(a, "Family"));
				g_ptr_array_free(h, TRUE);
			}
			g_free(q);
		}
		CHECK(!put_apart(a), "%d were put apart", put_apart(a));
		char *mark = g_build_filename(dir_data(), "cache.db.check", NULL);
		CHECK(!g_file_test(mark, G_FILE_TEST_EXISTS), "the damage was seen to");
		g_free(mark);
		g_array_unref(u);
		g_array_unref(folders);
		CHECK(popbox_put_away(a->id, a->id), "an account's end");
		store_forget_account(ui_db, a->id);
		g_free(id);
	}
	thin_index();
}

/* Let the account's workers do what's written down, and stop them. */
static void let_do(Account *a)
{
	sync_start(a);
	CHECK(done(a), "%s: what was to be done is done", a->id);
	sync_stop(a);
	g_usleep(400000);
}

static guint32 uid_at(Account *a, int role, guint i)
{
	GArray *u = store_uids(ui_db, box_of(a, role));
	guint32 v = i < u->len ? g_array_index(u, guint32, i) : 0;
	g_array_unref(u);
	return v;
}

static GArray *just(guint32 uid)
{
	GArray *u = g_array_new(FALSE, FALSE, sizeof(guint32));
	g_array_append_val(u, uid);
	return u;
}

/* Something that's to be deleted where it isn't any more: it's left where it is now. */
static void t_stale(void)
{
	few(4);
	Account *a = account("stale", "pops");
	set_back(a, "");
	visit(a, NULL, NULL);
	gint64 inbox = box_of(a, ROLE_INBOX), drafts = box_of(a, ROLE_DRAFTS), trash = box_of(a, ROLE_TRASH);
	PopBox *b = popbox_open(a, ui_db);
	GArray *folders = g_array_new(FALSE, FALSE, sizeof(gint64));
	gint64 templates = 0;
	popbox_mailbox(b, MB_NEW, 0, "Templates", &templates, folders, NULL);
	popbox_close(b);
	/* a draft that's open, put into another mailbox meanwhile; then the composer throws the old one away */
	GArray *one = just(uid_at(a, ROLE_INBOX, 0));
	sync_move(a, inbox, one, drafts, 0);
	let_do(a);
	sync_move(a, drafts, one, templates, 0);
	let_do(a);
	sync_discard_uid(a, drafts, g_array_index(one, guint32, 0));
	let_do(a);
	CHECK(in_box(a, "Templates") == 1, "a draft that was put elsewhere: %d there", in_box(a, "Templates"));
	g_ptr_array_free(here(a), TRUE);
	/* ...with the move still waiting, and by its Message-ID */
	g_array_unref(one);
	one = just(uid_at(a, ROLE_INBOX, 0));
	sync_move(a, inbox, one, drafts, 0);
	let_do(a);
	sync_move(a, drafts, one, templates, 0);
	store_set_gone(ui_db, drafts, (guint32 *)one->data, 1, TRUE);
	sync_discard_draft(a, "<rata@example.invalid>", drafts, g_array_index(one, guint32, 0));
	let_do(a);
	CHECK(in_box(a, "Templates") == 2, "...while that was still waiting: %d there", in_box(a, "Templates"));
	g_ptr_array_free(here(a), TRUE);
	/* into the Trash, back again by Undo, and Delete there before that is done */
	g_array_unref(one);
	one = just(uid_at(a, ROLE_INBOX, 0));
	sync_delete(a, inbox, one, FALSE);
	let_do(a);
	CHECK(in_box(a, "Trash") == 1, "in the Trash");
	sync_move(a, trash, one, inbox, 0);
	sync_delete(a, trash, one, TRUE);
	store_set_gone(ui_db, trash, (guint32 *)one->data, 1, TRUE);
	let_do(a);
	CHECK(in_box(a, "INBOX") == 2 && in_box(a, "Trash") == 0, "Undo, and then Delete: %d in the Inbox, %d in the Trash", in_box(a, "INBOX"), in_box(a, "Trash"));
	GPtrArray *h = here(a);
	CHECK(h->len == 4, "%u here", h->len);
	g_ptr_array_free(h, TRUE);
	CHECK(!sql("SELECT COUNT(*) FROM msgs WHERE (flags & 1024)!=0"), "none is out of sight");
	/* and the server's aren't taken for deleted ones */
	a->pop_follow = TRUE;
	quiet();
	visit(a, NULL, NULL);
	CHECK(left_there() == 4 && !heard("RETR"), "%d left on the server, %d fetched again", left_there(), heard("RETR"));
	/* an older draft goes when it's saved again, though it's out of sight already; and when it's thrown away */
	char *id = NULL;
	GBytes *m = write_letter(a, "A letter", "one", &id, TRUE);
	sync_save_draft(a, id, m);
	let_do(a);
	g_bytes_unref(m);
	m = write_letter(a, "A letter", "two", &id, TRUE);
	sync_save_draft(a, id, m);
	let_do(a);
	CHECK(in_box(a, "Drafts") == 1, "saved again: %d", in_box(a, "Drafts"));
	g_bytes_unref(m);
	sync_discard_draft(a, id, drafts, 0);
	let_do(a);
	CHECK(in_box(a, "Drafts") == 0, "thrown away: %d", in_box(a, "Drafts"));
	h = here(a);
	CHECK(h->len == 4, "%u here", h->len);
	g_ptr_array_free(h, TRUE);
	g_free(id);
	g_array_unref(one);
	g_array_unref(folders);
}

/* The store is damaged while messages are on their way to another mailbox, or out: they can be seen again. */
static void t_hidden(int step)
{
	few(5);
	Account *a = account("hidden", "pops");
	set_back(a, "");
	visit(a, NULL, NULL);
	GPtrArray *all = there();
	gint64 inbox = box_of(a, ROLE_INBOX);
	GArray *u = just(uid_at(a, ROLE_INBOX, 0)), *v = just(uid_at(a, ROLE_INBOX, 1));
	sync_move(a, inbox, u, 0, ROLE_ARCHIVE);
	store_set_gone(ui_db, inbox, (guint32 *)u->data, 1, TRUE);
	sync_delete(a, inbox, v, FALSE);
	store_set_gone(ui_db, inbox, (guint32 *)v->data, 1, TRUE);
	CHECK(sql("SELECT COUNT(*) FROM msgs WHERE (flags & 1024)!=0") == 2, "two are on their way");
	CHECK(spoil("msgs_date", 50), "the store is damaged");
	char *mark = g_build_filename(dir_data(), "cache.db.check", NULL);
	g_file_set_contents(mark, "", 0, NULL);
	ui_db = store_open();
	start_and_visit(a);
	CHECK(!sql("SELECT COUNT(*) FROM msgs WHERE (flags & 1024)!=0"), "%d are out of sight, with nothing on its way",
	      (int)sql("SELECT COUNT(*) FROM msgs WHERE (flags & 1024)!=0"));
	all_here(a, all, "after that");
	/* what can't be done is seen again, in one step with its being forgotten */
	store_set_gone(ui_db, inbox, (guint32 *)u->data, 1, TRUE);
	sync_move(a, inbox, u, 987654, 0);
	let_do(a);
	CHECK(!sql("SELECT COUNT(*) FROM msgs WHERE (flags & 1024)!=0") && in_box(a, "INBOX") == 5, "to a mailbox that isn't there: it stays, and is seen");
	/* ...and whatever fails while the new store is made: every call of that, one after another */
	visit(a, NULL, NULL);
	g_array_index(u, guint32, 0) = uid_at(a, ROLE_INBOX, 0);
	g_array_index(v, guint32, 0) = uid_at(a, ROLE_INBOX, 1);
	sync_move(a, inbox, u, 0, ROLE_JUNK);
	store_set_gone(ui_db, inbox, (guint32 *)u->data, 1, TRUE);
	sync_delete(a, inbox, v, FALSE);
	store_set_gone(ui_db, inbox, (guint32 *)v->data, 1, TRUE);
	CHECK(spoil("msgs_date", 50), "the store is damaged again");
	ui_db = NULL;
	char *data = g_strdup(dir_data()), *first = g_build_filename(D, "first-home", NULL);
	wipe(first);
	copy(data, first);
	int runs = 0, calls = 1;
	for (int ever = 0; ever < 2; ever++)
		for (int at = 0; at <= calls && fails < 20; at += at ? step : 1, runs++) {
			wipe(data);
			copy(first, data);
			g_file_set_contents(mark, "", 0, NULL);
			faults(at, ever, NULL, NULL);
			g_free(store_check());
			calls = at ? (no_faults(), calls) : no_faults();        /* (nothing fails the first time) */
			char *what = g_strdup(fault.what);
			a_day(a, TRUE);
			a_day(a, TRUE);
			ui_db = store_open();
			int hidden = (int)sql("SELECT COUNT(*) FROM msgs WHERE (flags & 1024)!=0");
			CHECK(!hidden, "%s %d (%s): %d are out of sight for good", ever ? "from call" : "call", at, what, hidden);
			all_here(a, all, what);
			store_close(ui_db);
			ui_db = NULL;
			g_free(what);
		}
	printf("     %d times\n", runs);
	/* one that's out of sight for a reason stays so */
	ui_db = store_open();
	g_array_index(u, guint32, 0) = uid_at(a, ROLE_INBOX, 0);
	g_array_index(v, guint32, 0) = uid_at(a, ROLE_INBOX, 1);
	gint64 op = sync_move(a, inbox, u, 0, ROLE_JUNK);
	store_set_gone(ui_db, inbox, (guint32 *)u->data, 1, TRUE);
	store_set_gone(ui_db, inbox, (guint32 *)v->data, 1, TRUE);
	PopBox *b = popbox_open(a, ui_db);
	popbox_prepare(b, yes, NULL, NULL);
	popbox_close(b);
	CHECK(sql("SELECT COUNT(*) FROM msgs WHERE (flags & 1024)!=0") == 1, "the one that's on its way is out of sight, the other isn't");
	CHECK(store_op_undo(ui_db, op, inbox, u), "and back");
	g_free(data);
	g_free(first);
	g_free(mark);
	g_array_unref(u);
	g_array_unref(v);
	g_ptr_array_free(all, TRUE);
}

/* ---- What a second look at it all brought ---- */

/* The first page of the store's table NAME is written over, and the next start is to look into it. */
static void spoil_table(const char *name)
{
	char *q = g_strdup_printf("SELECT rootpage FROM sqlite_master WHERE name='%s'", name), *db = g_build_filename(dir_data(), "cache.db", NULL);
	char *mark = g_build_filename(dir_data(), "cache.db.check", NULL), *raw = NULL;
	gsize page = (gsize)sql(q), n = 0;
	store_close(ui_db);
	ui_db = NULL;
	g_file_get_contents(db, &raw, &n, NULL);
	CHECK(page > 1 && page * 4096 <= n, "%s is at page %d", name, (int)page);
	memset(raw + (page - 1) * 4096, 0xa5, 4096);
	g_file_set_contents(db, raw, (gssize)n, NULL);
	g_file_set_contents(mark, "", 0, NULL);
	g_free(raw);
	g_free(mark);
	g_free(db);
	g_free(q);
}

static char *path_of(Account *a, guint32 uid) { return g_strdup_printf("%s/local/%s/%u.eml", dir_data(), a->id, uid); }

static guint32 next_was;        /* (0: no file is made) */
static gboolean given_out;
static char *stranger;
/* (called between a message and the next) a file turns up by a number that the next ones are to have, or have been given just now */
static gboolean yes_and_a_file(gpointer u)
{
	Account *a = u;
	char *q = g_strdup_printf("SELECT uidnext FROM folders WHERE account='%s' AND role=1", a->id);
	if (next_was && !stranger && (!given_out || (guint32)sql(q) != next_was)) {
		stranger = path_of(a, next_was + given_out);
		g_file_set_contents(stranger, "Subject: a stranger\r\n\r\nnobody's\r\n", -1, NULL);
	}
	g_free(q);
	return TRUE;
}

/* A number that a message has had is never another one's, and no file is written over. */
static void t_again(void)
{
	/* the newest message's file is lost, and with it the page of the store that knows the next number; then new mail */
	for (int leave = 0; leave < 2; leave++) {
		if (!ui_db)
			ui_db = store_open();
		few(3);
		set_back(NULL, "");
		Account *a = account(leave ? "again1" : "again0", "pops");
		visit(a, NULL, NULL);
		char *f = path_of(a, uid_at(a, ROLE_INBOX, 2));
		g_unlink(f);
		spoil_table("folders");
		letter(4, "U4", "a-new-one");
		letter(5, "U5", "another-new");
		GPtrArray *all = there();
		a->pop_leave = leave;
		a_day(a, TRUE);
		ui_db = store_open();
		CHECK(!sql(leave ? "SELECT COUNT(*)-COUNT(DISTINCT uid) FROM popped WHERE uid!=0 AND account='again1'"
				 : "SELECT COUNT(*)-COUNT(DISTINCT uid) FROM popped WHERE uid!=0 AND account='again0'"), "two messages have one number");
		if (leave) {
			/* the new one is deleted here for good, and by then nothing's to be left there */
			char *q = g_strdup_printf("SELECT m.uid FROM msgs m, folders f WHERE m.folder=f.id AND f.account='%s' AND m.subject='a-new-one'", a->id);
			GArray *u = just((guint32)sql(q));
			sync_delete(a, box_of(a, ROLE_INBOX), u, TRUE);
			g_ptr_array_remove_index(all, 3);
			a->pop_leave = FALSE;
			g_array_unref(u);
			g_free(q);
		}
		store_close(ui_db);
		for (int i = 0; i < 4; i++)
			a_day(a, TRUE);
		ui_db = store_open();
		all_here(a, all, leave ? "one of them deleted" : "the newest one's file and the mailboxes' page were lost");
		CHECK(!left_there(), "%d left there", left_there());
		g_ptr_array_free(all, TRUE);
		g_free(f);
	}
	/* a file that's there by a number Mail was about to use stays what it is */
	for (int k = 0; k < 2; k++) {
		few(3);
		Account *a = account(k ? "again3" : "again2", "pops");
		GPtrArray *all = there();
		PopBox *b = popbox_open(a, ui_db);
		PopWatch w = {yes_and_a_file, NULL, NULL, on_arrived, a};
		PopMemory m = {0};
		popbox_prepare(b, yes, NULL, NULL);
		given_out = k;
		next_was = (guint32)sql(k ? "SELECT uidnext FROM folders WHERE account='again3' AND role=1" : "SELECT uidnext FROM folders WHERE account='again2' AND role=1");
		gboolean ok = popbox_check(b, &m, &w, NULL, NULL);
		CHECK(ok == !k, "a number that's free is found, or it's tried again later: %d", ok);
		next_was = 0;
		char *was = NULL;
		CHECK(stranger && g_file_get_contents(stranger, &was, NULL, NULL) && strstr(was, "a stranger"), "a file that was there is written over");
		g_ptr_array_add(all, g_bytes_new(was ? was : "", was ? strlen(was) : 0));
		popbox_check(b, &m, &w, NULL, NULL);
		popbox_prepare(b, yes, NULL, NULL);
		all_here(a, all, "all, and what was there");
		popbox_memory_clear(&m);
		popbox_close(b);
		g_ptr_array_free(all, TRUE);
		g_free(was);
		g_clear_pointer(&stranger, g_free);
	}
}

/* Messages that are files here, but not in the list, stay on the server: nobody sees them. And it's said that something can't be read. */
static void t_unshown(void)
{
	static const struct { const char *only, *sql; } W[] = {{"readdir", NULL}, {"step", "SELECT m.uid, m.size"}, {"step", "INSERT INTO msgs"}};
	for (gsize i = 0; i < G_N_ELEMENTS(W); i++) {
		few(6);
		char *id = g_strdup_printf("unshown%d", (int)i), *q = g_strdup_printf("DELETE FROM msgs WHERE uid IN (SELECT m.uid FROM msgs m, folders f WHERE m.folder=f.id AND"
				" f.account='%s' ORDER BY uid LIMIT 4) AND folder IN (SELECT id FROM folders WHERE account='%s')", id, id);
		Account *a = account(id, "pops");
		set_back(a, "");
		visit(a, NULL, NULL);
		GPtrArray *all = there();
		sql(q);                         /* (as a damaged store leaves it) */
		a->pop_leave = FALSE;
		PopBox *b = popbox_open(a, ui_db);
		PopWatch w = {yes, NULL, NULL, on_arrived, NULL};
		PopMemory m = {0};
		GError *e = NULL;
		faults(1, TRUE, W[i].only, W[i].sql);
		gboolean good = popbox_prepare(b, yes, NULL, &e);
		no_faults();
		CHECK(!good && CODE(e) == MAIL_ERR_DISK, "%s fails, and it's said: %s", W[i].only, SAID(e));
		g_clear_error(&e);
		popbox_check(b, &m, &w, NULL, NULL);
		popbox_check(b, &m, &w, NULL, NULL);
		CHECK(left_there() == 4, "four aren't in the list, and stay on the server: %d left there", left_there());
		CHECK(popbox_prepare(b, yes, NULL, NULL), "then it can be read");
		popbox_check(b, &m, &w, NULL, NULL);
		all_here(a, all, "all are in the list again");
		CHECK(!left_there(), "and only then they go: %d left there", left_there());
		popbox_memory_clear(&m);
		popbox_close(b);
		g_ptr_array_free(all, TRUE);
		g_free(id);
		g_free(q);
	}
	/* files that nobody knows of, and that can't be opened just now: they stay where they are */
	few(4);
	Account *x = account("unopened", "pops");
	visit(x, NULL, NULL);
	GPtrArray *all = there();
	sql("DELETE FROM msgs WHERE folder IN (SELECT id FROM folders WHERE account='unopened')");
	sql("DELETE FROM popped WHERE account='unopened'");
	PopBox *b = popbox_open(x, ui_db);
	faults(1, TRUE, "open", ".eml");
	CHECK(!popbox_prepare(b, yes, NULL, NULL), "files that can't be opened");
	no_faults();
	CHECK(!put_apart(x), "%d are put away for that", put_apart(x));
	CHECK(popbox_prepare(b, yes, NULL, NULL), "then they can be");
	all_here(x, all, "and all are in the list again");
	popbox_close(b);
	g_ptr_array_free(all, TRUE);

	/* with the workers: said, and still so after the visit has gone well */
	Account *a = accounts->pdata[0];
	fault.no_list = TRUE;
	sync_start(a);
	event_free(wait_for(EV_ONLINE, 20));
	Event *e = wait_for(EV_ERROR, 5);
	CHECK(e && e->code == MAIL_ERR_DISK, "Mail says that it can't read what's here: %s", e ? e->text : "no");
	event_free(e);
	fault.no_list = FALSE;
	sync_stop(a);
	g_usleep(400000);
}

/* The mailbox is emptied by another device: what's here is the only one there is, and Mail knows it. */
static void t_emptied(void)
{
	few(3);
	Account *a = account("emptied", "pops");
	set_back(a, "");
	PopMemory m = {0};
	visit(a, &m, NULL);
	GPtrArray *all = there();
	CHECK(popbox_only_here(ui_db, a->id) == 0, "all are on the server too");
	empty_box();
	visit(a, &m, NULL);
	CHECK(popbox_only_here(ui_db, a->id) == 3, "emptied elsewhere: %d are only here", popbox_only_here(ui_db, a->id));
	/* ...it was only the server's mistake */
	few(3);
	quiet();
	visit(a, &m, NULL);
	all_here(a, all, "they're there again");
	CHECK(popbox_only_here(ui_db, a->id) == 0 && !heard("RETR"), "...and that's known: %d only here, %d fetched", popbox_only_here(ui_db, a->id), heard("RETR"));
	popbox_memory_clear(&m);
	g_ptr_array_free(all, TRUE);
	/* an account without any mail leaves nothing in the Trash, though Mail was killed when it read something */
	char *d = g_build_filename(dir_data(), "local", "nomail", NULL), *f = g_build_filename(d, "reading", NULL);
	g_mkdir_with_parents(d, 0700);
	g_file_set_contents(f, "         0\n         0\n         7\n", -1, NULL);
	CHECK(popbox_put_away("nomail", "nomail") && !g_file_test(d, G_FILE_TEST_EXISTS), "an account without mail is gone");
	char *t = g_build_filename(g_get_user_data_dir(), "Trash", "files", "nomail", NULL);
	CHECK(!g_file_test(t, G_FILE_TEST_EXISTS), "and there's nothing of it in the Trash");
	g_free(t);
	g_free(d);
	g_free(f);
}

/* A file that isn't what it was: fetched again, also by a Mail that's started anew before that; and only then removed there. */
static void t_bad(void)
{
	static const char *const HOW[] = {"a byte changed", "emptied", "gone", "another one's text", "a line more"};
	for (int anew = 0; anew < 2; anew++)
		for (int k = 0; k < (int)G_N_ELEMENTS(HOW); k++) {
			few(3);
			char *id = g_strdup_printf("bad%d%d", anew, k), *raw, *other;
			Account *a = account(id, "pops");
			set_back(a, "");
			visit(a, NULL, NULL);
			GPtrArray *all = there();
			char *f = path_of(a, uid_at(a, ROLE_INBOX, 1)), *g = path_of(a, uid_at(a, ROLE_INBOX, 2));
			gsize n, n2;
			g_file_get_contents(f, &raw, &n, NULL);
			g_file_get_contents(g, &other, &n2, NULL);
			if (k == 0) {
				raw[n - 5] ^= 1;
				g_file_set_contents(f, raw, (gssize)n, NULL);
			} else if (k == 1 || k == 3) {
				g_file_set_contents(f, k == 1 ? "" : other, k == 1 ? 0 : (gssize)n2, NULL);
			} else if (k == 2) {
				g_unlink(f);
			} else {
				char *more = g_strconcat(raw, "a line more\r\n", NULL);
				g_file_set_contents(f, more, -1, NULL);
				g_free(more);
			}
			a->pop_leave = FALSE;
			PopMemory m = {0};
			unprepared = !anew;
			visit(a, anew ? NULL : &m, NULL);
			CHECK(left_there() == (k == 2 && anew ? 0 : 1), "%s: it stays on the server: %d there", HOW[k], left_there());
			for (int i = 0; i < 2; i++)
				visit(a, anew ? NULL : &m, NULL);
			unprepared = FALSE;
			all_here(a, all, HOW[k]);
			CHECK(!left_there(), "%s (%s): then it goes: %d there", HOW[k], anew ? "Mail started anew" : "Mail running", left_there());
			CHECK(put_apart(a) == (k == 2 ? 0 : 1), "%s: what was here is kept a while: %d", HOW[k], put_apart(a));
			popbox_memory_clear(&m);
			g_ptr_array_free(all, TRUE);
			g_free(id);
			g_free(raw);
			g_free(other);
			g_free(f);
			g_free(g);
		}
	/* a bad file, and the store has lost what it knew of that message: it's listed by the file, until the message comes again */
	few(3);
	Account *c = account("badrow", "pops");
	visit(c, NULL, NULL);
	GPtrArray *was = there();
	guint32 uid = uid_at(c, ROLE_INBOX, 1);
	char *bad = path_of(c, uid), *q = g_strdup_printf("DELETE FROM msgs WHERE uid=%u AND folder=%d", uid, (int)box_of(c, ROLE_INBOX));
	g_file_set_contents(bad, "", 0, NULL);
	sql(q);
	visit(c, NULL, NULL);
	all_here(c, was, "a bad file that the store didn't know");
	CHECK(sql("SELECT COUNT(*) FROM msgs m, folders f WHERE f.id=m.folder AND f.account='badrow' AND m.subject='rata'") == 1, "and it's listed by its name again");
	g_ptr_array_free(was, TRUE);
	g_free(bad);
	g_free(q);
	/* nothing is a file, too */
	char *d = g_build_filename(dir_data(), "local", "bad00", NULL), *f = g_build_filename(d, "777.eml", NULL);
	g_file_set_contents(f, "", 0, NULL);
	GBytes *b = popbox_read("bad00", 777);
	gsize n = 1;
	const char *raw = b ? g_bytes_get_data(b, &n) : NULL;
	CHECK(raw && !n && !*raw, "an empty file's first byte: %d", raw ? *raw : -1);
	g_unlink(f);
	/* it's said that something was put aside, once */
	const char *leaf = strrchr(f, '/') + 1;
	Account *a = accounts->pdata[0];
	char *one = path_of(a, uid_at(a, ROLE_INBOX, 0)), *two = g_strconcat(d, "/", leaf, NULL), *text = NULL;
	gsize len;
	g_file_get_contents(one, &text, &len, NULL);
	g_file_set_contents(two, text, (gssize)len, NULL);
	PopBox *box = popbox_open(a, ui_db);
	popbox_prepare(box, yes, NULL, NULL);
	char *t = popbox_told(box);
	CHECK(t && strchr(t, '\n') && strstr(t, "found-again") && strstr(t, "30 days"), "a second copy, put aside: %s", t);
	CHECK(!popbox_told(box), "that's said once");
	popbox_prepare(box, yes, NULL, NULL);
	CHECK(!popbox_told(box), "and not again at the next start");
	popbox_close(box);
	sync_start(a);
	event_free(wait_for(EV_ONLINE, 20));
	g_file_set_contents(two, text, (gssize)len, NULL);
	sync_stop(a);
	g_usleep(400000);
	sync_start(a);
	Event *e = wait_for(EV_NOTE, 20);
	CHECK(e && strstr(e->text, "found-again"), "the window is told: %s", e ? e->text : "no");
	event_free(e);
	sync_stop(a);
	g_usleep(400000);
	g_free(t);
	g_free(one);
	g_free(two);
	g_free(text);
	g_free(d);
	g_free(f);
	if (b)
		g_bytes_unref(b);
}

/* A start of Mail in a process of its own, which may end over it: its signal, or 0. What it tells is added to TOLD. */
static int a_start(Account *a, GString *told)
{
	char *f = g_build_filename(D, "told", NULL), *s = NULL;
	g_unlink(f);
	fflush(stdout);
	pid_t pid = fork();
	if (!pid) {
		g_free(store_check());
		ui_db = store_open();
		PopBox *b = popbox_open(a, ui_db);
		PopWatch w = {yes, NULL, NULL, on_arrived, NULL};
		PopMemory m = {0};
		popbox_prepare(b, yes, NULL, NULL);
		char *t = popbox_told(b);
		if (t)
			g_file_set_contents(f, t, -1, NULL);
		while (popbox_words(b, 3))
			;
		popbox_check(b, &m, &w, NULL, NULL);
		popbox_check(b, &m, &w, NULL, NULL);
		popbox_close(b);
		store_close(ui_db);
		_exit(0);
	}
	int st = 0;
	waitpid(pid, &st, 0);
	if (g_file_get_contents(f, &s, NULL, NULL))
		g_string_append_printf(told, "%s|", s);
	g_free(s);
	g_free(f);
	return WIFSIGNALED(st) ? WTERMSIG(st) : 0;
}

/* A letter that ends Mail when it's read ends it once, not at every start; and one that has nothing to do with it isn't put aside. */
static void t_ends(void)
{
	static const struct { const char *how; int ends; gboolean aside; } W[] = {{"yes", 1, TRUE}, {"second", 1, TRUE}, {"here", 3, TRUE}, {"once", 1, FALSE}};
	for (gsize i = 0; i < G_N_ELEMENTS(W); i++) {
		few(3);
		char *raw = g_strdup_printf("Received: from a.example.invalid; Mon, 04 May 2026 08:00:00 +0000\r\nSubject: a hard one\r\nX-Ends-Mail: %s\r\n\r\nhello\r\n", W[i].how);
		put(2, "U2", raw, -1);
		char *old = g_build_filename(D, "box", "00002,U2", NULL), *id = g_strdup_printf("ends%d", (int)i), *once = g_build_filename(D, "once", NULL);
		GPtrArray *all = there();
		all = (g_ptr_array_free(all, TRUE), empty_box(), letter(1, "U1", "kowhai"), put(2, "U2", raw, -1), letter(3, "U3", "rimu"), there());
		g_file_set_contents(once, "", 0, NULL);
		set_back(NULL, "");
		Account *a = account(id, "pops");
		a->pop_leave = FALSE;
		store_close(ui_db);
		ui_db = NULL;
		GString *told = g_string_new(NULL);
		int ends = 0;
		for (int k = 0; k < 6; k++)
			ends += a_start(a, told) != 0;
		CHECK(ends == W[i].ends, "“%s”: Mail has ended over it %d times, not %d", W[i].how, ends, W[i].ends);
		ui_db = store_open();
		if (W[i].aside)
			g_ptr_array_remove_index(all, 1);
		all_here(a, all, W[i].how);
		CHECK(left_there() == W[i].aside, "“%s”: %d left on the server", W[i].how, left_there());
		char *d = g_build_filename(dir_data(), "local", id, "set-aside", NULL), *kept = NULL;
		GDir *dir = g_dir_open(d, 0, NULL);
		const char *n = dir ? g_dir_read_name(dir) : NULL;
		char *f = n ? g_build_filename(d, n, NULL) : NULL;
		CHECK((n != NULL) == W[i].aside && (!n || (g_file_get_contents(f, &kept, NULL, NULL) && !strcmp(kept, raw) && !g_dir_read_name(dir))),
		      "“%s”: set aside: %s", W[i].how, n ? n : "nothing");
		if (dir)
			g_dir_close(dir);
		const char *said = strstr(told->str, "set-aside");
		CHECK((said != NULL) == W[i].aside && !(said && strstr(said + 9, "set-aside")), "“%s”: it's said once: %s", W[i].how, told->str);
		/* it isn't fetched again, nor removed there by any rule; and its number isn't given to another */
		letter(4, "U4", "since then");
		quiet();
		a->pop_follow = TRUE;
		visit(a, NULL, NULL);
		CHECK(heard("RETR") == 1 && left_there() == W[i].aside, "“%s”: only the new one is fetched: %d; %d left there", W[i].how, heard("RETR"), left_there());
		char *q = g_strdup_printf("SELECT COUNT(*)-COUNT(DISTINCT uid) FROM popped WHERE account='%s'", id);
		CHECK(!sql(q), "“%s”: two have one number", W[i].how);
		g_free(q);
		g_ptr_array_free(all, TRUE);
		g_string_free(told, TRUE);
		g_free(kept);
		g_free(f);
		g_free(d);
		g_free(raw);
		g_free(old);
		g_free(once);
		g_free(id);
	}
}

/* A message that comes shorter than the server said, though with a proper end: kept, never removed there, and asked for again. */
static void t_short(void)
{
	GString *s = g_string_new("Subject: lines\r\n\r\n");
	for (int i = 0; i < 400; i++)
		g_string_append(s, "abc\r\n");
	/* (THERE, HERE: how many are, however often it's tried; and whether that's said) */
	static const struct { const char *how; int there, here; gboolean said; } W[] = {
		{"short 60", 1, 3, TRUE}, {"short 89", 1, 3, TRUE}, {"short 97", 1, 3, TRUE}, {"short 99", 1, 3, TRUE}, {"bare-lf;short 97", 1, 3, TRUE},
		{"lf-sizes;short 97", 1, 3, TRUE}, {"extra-end;short 97", 1, 3, TRUE}, {"short 30", 1, 3, TRUE}, {"empty 1", 1, 2, TRUE},
		{"no-sizes;empty 1", 3, 2, TRUE}, {"no-sizes", 3, 3, TRUE}, {"more 40", 3, 3, TRUE}, {"more -40", 3, 3, TRUE}, {"no-uidl;short 60", 1, 3, TRUE},
		{"bare-lf", 0, 3, FALSE}, {"bare-lf;no-top", 0, 3, FALSE}, {"lf-sizes", 0, 3, FALSE}, {"extra-end", 0, 3, FALSE}, {"lf-sizes;extra-end", 0, 3, FALSE},
		{"bare-lf;lf-sizes", 0, 3, FALSE},
	};
	for (gsize i = 0; i < G_N_ELEMENTS(W); i++) {
		empty_box();
		put(1, "U1", s->str, (gssize)s->len);
		letter(2, "U2", "rata");
		letter(3, "U3", "rimu");
		GPtrArray *all = there();
		char *id = g_strdup_printf("short%d", (int)i), *said = NULL;
		Account *a = account(id, "pops");
		a->pop_leave = FALSE;
		conf("%s", W[i].how);
		PopMemory m = {0};
		int told = 0, r = -1;
		for (int k = 0; k < 5; k++) {
			g_clear_pointer(&said, g_free);
			r = visit(a, &m, &said);
			told += said != NULL;
			CHECK(k || in_box(a, "INBOX") >= 2, "“%s”: the others don't wait for it: %d here after the first visit", W[i].how, in_box(a, "INBOX"));
		}
		GPtrArray *h = here(a);
		CHECK(r == -1 && left_there() == W[i].there && (int)h->len == W[i].here, "“%s”: %d here and %d there, not %d and %d", W[i].how, h->len, left_there(), W[i].here,
		      W[i].there);
		CHECK((told > 0) == W[i].said, "“%s”: it's said %d times", W[i].how, told);
		CHECK(strstr(W[i].how, "empty") || told <= 1, "“%s”: ...once: %d", W[i].how, told);
		/* nor later, by any rule: and Mail knows that it isn't on the server only here */
		a->pop_leave = TRUE;
		a->pop_follow = TRUE;
		char *q = g_strdup_printf("UPDATE msgs SET folder=%d WHERE folder=%d", (int)box_of(a, ROLE_TRASH), (int)box_of(a, ROLE_INBOX));
		sql(q);
		g_free(q);
		store_folder_recount(ui_db, box_of(a, ROLE_INBOX));
		store_folder_recount(ui_db, box_of(a, ROLE_TRASH));
		visit(a, &m, NULL);
		CHECK(left_there() == W[i].there, "“%s”: nor when it's in the Trash: %d there", W[i].how, left_there());
		/* the server is well again */
		if (strstr(W[i].how, "short")) {
			a->pop_leave = FALSE;
			a->pop_follow = FALSE;
			conf("%s", "");
			visit(a, NULL, NULL);
			visit(a, NULL, NULL);
			GPtrArray *now = here(a);
			gboolean whole = FALSE;
			for (guint k = 0; k < now->len; k++)
				whole |= g_bytes_equal(now->pdata[k], all->pdata[0]);
			CHECK(whole && (int)now->len == W[i].here && !left_there(), "“%s”: then the rest of it comes (%d), and it goes there: %u here, %d there", W[i].how, whole, now->len, left_there());
			g_ptr_array_free(now, TRUE);
		}
		g_ptr_array_free(h, TRUE);
		g_ptr_array_free(all, TRUE);
		popbox_memory_clear(&m);
		g_free(said);
		g_free(id);
	}

	/* what was done with the part of it that was here stays done */
	empty_box();
	g_string_append(s, "kererū at the end\r\n");
	put(1, "U1", s->str, (gssize)s->len);
	GPtrArray *all = there();
	Account *a = account("shorten", "pops");
	conf("short 60");
	PopMemory m = {0};
	visit(a, &m, NULL);
	gint64 inbox = box_of(a, ROLE_INBOX), id = sql("SELECT m.id FROM msgs m, folders f WHERE m.folder=f.id AND f.account='shorten'");
	guint32 uid = uid_at(a, ROLE_INBOX, 0);
	store_mark_uid(ui_db, inbox, uid, TRUE, F_SEEN | F_FLAGGED);
	GArray *one = just(uid), *folders = g_array_new(FALSE, FALSE, sizeof(gint64));
	PopBox *b = popbox_open(a, ui_db);
	Op o = {.account = a->id, .kind = OP_MOVE, .folder = inbox, .dest = box_of(a, ROLE_JUNK), .uids = one};
	popbox_op(b, &o, folders, NULL);
	conf("%s", "");
	visit(a, &m, NULL);
	all_here(a, all, "all of it, at the next visit");
	Msg *x = store_msg(ui_db, id);
	CHECK(x && x->uid == uid && x->folder == box_of(a, ROLE_JUNK) && (x->flags & (F_SEEN | F_FLAGGED)) == (F_SEEN | F_FLAGGED) && x->size == (gint64)s->len,
	      "the same message, where it was put, with its marks: %d, %d bytes", x ? x->flags : -1, x ? (int)x->size : -1);
	msg_free(x);
	GArray *ids = g_array_new(FALSE, FALSE, sizeof(gint64));
	popbox_search(b, box_of(a, ROLE_JUNK), "kererū", ids, yes, NULL);
	CHECK(ids->len == 1, "and the end of it is found: %u", ids->len);
	quiet();
	visit(a, NULL, NULL);
	CHECK(!heard("RETR"), "it's known to be whole now: %d fetched again", heard("RETR"));
	CHECK(put_apart(a) == 1, "what was here before is kept a while: %d", put_apart(a));
	popbox_close(b);
	g_ptr_array_free(all, TRUE);
	popbox_memory_clear(&m);

	/* not for ever, and not from a server whose sizes are only about right */
	empty_box();
	put(1, "U1", s->str, (gssize)s->len);
	a = account("shortever", "pops");
	conf("short 60");
	quiet();
	for (int i = 0; i < 15; i++)
		visit(a, NULL, NULL);
	CHECK(heard("RETR") == 10, "a message that never comes whole is fetched ten times: %d", heard("RETR"));
	empty_box();
	for (int i = 1; i <= 20; i++) {
		char *n = g_strdup_printf("L%d", i);
		letter(i, n, n);
		g_free(n);
	}
	a = account("shortish", "pops");
	conf("more 7");
	visit(a, &m, NULL);
	quiet();
	visit(a, &m, NULL);
	CHECK(!heard("RETR") && !heard("UIDL"), "20 that are a little shorter than they should be: %d fetched again", heard("RETR"));
	popbox_memory_clear(&m);
	g_array_unref(one);
	g_array_unref(folders);
	g_array_unref(ids);
	g_string_free(s, TRUE);
}

static void letter_on(int n, const char *name, const char *subject, gint64 when)
{
	GDateTime *t = g_date_time_new_from_unix_utc(when);
	char *d = g_date_time_format(t, "%a, %d %b %Y %H:%M:%S +0000");
	char *s = g_strdup_printf("Received: from a.example.invalid; %s\r\nFrom: Kea <kea@example.invalid>\r\nSubject: %s\r\nMessage-ID: <%s@example.invalid>\r\n\r\nx\r\n", d, subject, subject);
	put(n, name, s, -1);
	g_free(s);
	g_free(d);
	g_date_time_unref(t);
}

#define DAYS(n) ((gint64)(n) * 86400)
/* "Remove after 14 days", and the Mac's clock is wrong for a while. */
static void t_clock(void)
{
	gint64 now = time(NULL);
	set_back(NULL, "");
	/* ahead, for one visit */
	empty_box();
	for (int i = 1; i <= 3; i++) {
		char *n = g_strdup_printf("A%d", i);
		letter_on(i, n, n, now);
		g_free(n);
	}
	Account *a = account("ahead", "pops");
	a->pop_days = 14;
	PopMemory m = {0};
	visit(a, &m, NULL);
	fault.ahead = DAYS(20);
	visit(a, &m, NULL);
	CHECK(left_there() == 3, "a clock that's 20 days ahead: %d left", left_there());
	visit(a, NULL, NULL);           /* (Mail started anew) */
	CHECK(left_there() == 3, "...and again: %d left", left_there());
	fault.ahead = 0;
	visit(a, &m, NULL);
	CHECK(left_there() == 3, "and right again: %d left", left_there());
	/* ...and then day after day */
	for (int d = 1; d <= 13; d++) {
		fault.ahead = DAYS(d);
		visit(a, &m, NULL);
		visit(a, &m, NULL);
	}
	CHECK(left_there() == 3, "13 days: %d left", left_there());
	for (int d = 14; d <= 15; d++) {
		fault.ahead = DAYS(d) + 60;
		visit(a, &m, NULL);
	}
	CHECK(!left_there(), "15 days: %d left", left_there());
	/* behind when they're fetched, and then set right */
	for (int i = 1; i <= 3; i++) {
		char *n = g_strdup_printf("B%d", i);
		letter_on(i, n, n, now);
		g_free(n);
	}
	popbox_memory_clear(&m);
	a = account("behind", "pops");
	a->pop_days = 14;
	fault.ahead = DAYS(-20);
	visit(a, &m, NULL);
	fault.ahead = 0;
	visit(a, &m, NULL);
	visit(a, &m, NULL);
	CHECK(left_there() == 3, "a clock that was behind when they came: %d left", left_there());
	/* a Mac that's used once a week: new mail tells that the days have really gone by */
	empty_box();
	popbox_memory_clear(&m);
	a = account("weekly", "pops");
	a->pop_days = 14;
	for (int w = 0; w < 4; w++) {
		char *n = g_strdup_printf("C%d", w);
		fault.ahead = DAYS(7 * w);
		letter_on(w + 1, n, n, now + fault.ahead);
		visit(a, &m, NULL);
		g_free(n);
	}
	GPtrArray *s = there();
	CHECK(s->len >= 2 && s->len <= 3, "once a week, 21 days: %u left", s->len);
	CHECK(s->len && !g_strstr_len(g_bytes_get_data(s->pdata[0], NULL), 150, "C0"), "the first is gone");
	g_ptr_array_free(s, TRUE);
	/* no clock at all when they come */
	empty_box();
	popbox_memory_clear(&m);
	a = account("noclock", "pops");
	a->pop_days = 14;
	letter_on(1, "D1", "D1", now);
	fault.ahead = -now + 1000;
	visit(a, &m, NULL);
	fault.ahead = 0;
	visit(a, &m, NULL);
	visit(a, &m, NULL);
	CHECK(left_there() == 1, "a clock that wasn't set: %d left", left_there());
	popbox_memory_clear(&m);
}

/* Drafts saved while the account is started anew, on a slow disk: each is here, once. */
static void t_twice(void)
{
	empty_box();
	set_back(NULL, "");
	Account *a = account("twice", "pops");
	sync_start(a);
	event_free(wait_for(EV_ONLINE, 20));
	fault.slow_ms = 25;
	for (int i = 0; i < 40; i++) {
		char *id = NULL, *what = g_strdup_printf("draft %d", i);
		GBytes *b = write_letter(a, what, what, &id, TRUE);
		CHECK(sync_save_draft(a, id, b), "%s", what);
		g_bytes_unref(b);
		g_free(id);
		g_free(what);
		g_usleep((gulong)g_random_int_range(1000, 40000));
		sync_restart(a);
	}
	CHECK(done(a) || done(a) || done(a) || done(a), "all are saved");
	fault.slow_ms = 0;
	sync_restart(a);
	g_usleep(700000);
	sync_stop(a);
	g_usleep(500000);
	GPtrArray *h = here(a);
	CHECK(h->len == 40 && in_box(a, "Drafts") == 40 && sql("SELECT COUNT(DISTINCT subject) FROM msgs") == 40, "40 drafts: %u messages, %d in Drafts, %d different ones",
	      h->len, in_box(a, "Drafts"), (int)sql("SELECT COUNT(DISTINCT subject) FROM msgs"));
	CHECK(!put_apart(a), "%d were put apart", put_apart(a));
	g_ptr_array_free(h, TRUE);
}

/* A second Mail (there's no session bus that would hand over to the first): it leaves this account's files to that one. */
static void t_alone(void)
{
	few(3);
	set_back(NULL, "");
	Account *a = account("alone", "pops");
	visit(a, NULL, NULL);
	GPtrArray *all = there();
	letter(4, "U4", "since");
	char *d = g_build_filename(dir_data(), "local", a->id, NULL), *say = NULL;
	int fd = open(d, O_RDONLY | O_DIRECTORY);
	CHECK(fd >= 0 && flock(fd, LOCK_EX | LOCK_NB) == 0, "another Mail has it");
	quiet();
	int r = visit(a, NULL, &say);
	CHECK(r == MAIL_ERR_BUSY && say && !heard("CONNECT"), "it's left alone: %d, %s", r, say);
	gint64 inbox = box_of(a, ROLE_INBOX);
	GArray *u = just(uid_at(a, ROLE_INBOX, 0));
	sync_delete(a, inbox, u, TRUE);
	sync_start(a);
	Event *e = wait_for(EV_ERROR, 10);
	CHECK(e && e->code == MAIL_ERR_BUSY, "that's said: %s", e ? e->text : "no");
	event_free(e);
	gint64 one = sql("SELECT id FROM msgs WHERE uid<4026531840 ORDER BY uid DESC LIMIT 1");
	sync_fetch_body(a, one);
	e = wait_for(EV_BODY, 10);
	CHECK(e && e->bytes, "a message can be read all the same");
	event_free(e);
	CHECK(store_ops_waiting(ui_db, a->id, FALSE) == 1, "what's to be done waits");
	all_here(a, all, "nothing's touched");
	close(fd);
	CHECK(done(a) || done(a) || done(a), "the other one has gone: it's done");
	event_free(wait_for(EV_ONLINE, 20));
	sync_stop(a);
	g_usleep(400000);
	GPtrArray *h = here(a);
	CHECK(h->len == 3, "one deleted, one new: %u", h->len);
	g_ptr_array_free(h, TRUE);
	g_ptr_array_free(all, TRUE);
	g_array_unref(u);
	g_free(d);
	g_free(say);
}

/* A file with a place that can't be read: Mail goes on, and fetches it again where that can be done. */
static void t_unread(void)
{
	few(5);
	set_back(NULL, "");
	Account *a = account("unread", "pops");
	visit(a, NULL, NULL);
	GPtrArray *all = there();
	guint32 uid = uid_at(a, ROLE_INBOX, 2);
	char *leaf = g_strdup_printf("/unread/%u.eml", uid), *words = g_build_filename(g_get_user_cache_dir(), "g4linux", "mail", "words.db", NULL);
	g_unlink(words);
	fault.file = leaf;
	/* it isn't here, so it stays there */
	a->pop_leave = FALSE;
	unprepared = TRUE;
	visit(a, NULL, NULL);
	unprepared = FALSE;
	CHECK(left_there() == 1, "it stays on the server: %d left", left_there());
	PopBox *b = popbox_open(a, ui_db);
	CHECK(popbox_prepare(b, yes, NULL, NULL) && !popbox_told(b), "nothing is put aside");
	int turns = 0;
	while (popbox_words(b, 3) && turns < 50)
		turns++;
	CHECK(turns < 50, "the words of the others are looked at, and that's that");
	GArray *ids = g_array_new(FALSE, FALSE, sizeof(gint64));
	popbox_search(b, box_of(a, ROLE_INBOX), "dear tui", ids, yes, NULL);
	CHECK(ids->len == 4, "%u are found", ids->len);
	g_array_unref(ids);
	popbox_close(b);
	char *q = g_strdup_printf("SELECT id FROM msgs WHERE uid=%u", uid);
	sync_start(a);
	sync_fetch_body(a, sql(q));
	Event *e = wait_for(EV_BODY, 20);
	CHECK(e && !e->bytes && e->text && strstr(e->text, "read"), "it's said: %s", e ? e->text : "no");
	event_free(e);
	fault.file = NULL;
	sync_get_mail(a);
	for (int i = 0; i < 100 && left_there(); i++) {
		sync_get_mail(a);
		g_usleep(100000);
	}
	sync_stop(a);
	g_usleep(400000);
	CHECK(!left_there(), "fetched again, and only then removed there: %d left", left_there());
	all_here(a, all, "all are here");
	g_ptr_array_free(all, TRUE);
	g_free(q);
	g_free(leaf);
	g_free(words);
}

/* ---- Every call failing once ---- */

static void wipe(const char *d)
{
	GDir *dir = g_dir_open(d, 0, NULL);
	for (const char *n; dir && (n = g_dir_read_name(dir));) {
		char *f = g_build_filename(d, n, NULL);
		if (g_file_test(f, G_FILE_TEST_IS_DIR) && !g_file_test(f, G_FILE_TEST_IS_SYMLINK))
			wipe(f);
		else
			g_unlink(f);
		g_free(f);
	}
	if (dir)
		g_dir_close(dir);
	g_rmdir(d);
}

static void copy(const char *from, const char *to)
{
	GDir *dir = g_dir_open(from, 0, NULL);
	g_mkdir_with_parents(to, 0700);
	for (const char *n; dir && (n = g_dir_read_name(dir));) {
		char *f = g_build_filename(from, n, NULL), *t = g_build_filename(to, n, NULL), *s;
		gsize len;
		if (g_file_test(f, G_FILE_TEST_IS_DIR))
			copy(f, t);
		else if (g_file_get_contents(f, &s, &len, NULL)) {
			int fd = __real_open(t, O_WRONLY | O_CREAT | O_TRUNC, 0600);
			if (__real_write(fd, s, len) != (ssize_t)len)
				CHECK(0, "%s can't be written", t);
			__real_close(fd);
			g_free(s);
		}
		g_free(f);
		g_free(t);
	}
	if (dir)
		g_dir_close(dir);
}

/* Which message is where, and what's on the server: a line for each. */
static char *state(Account *a)
{
	GString *o = g_string_new(NULL);
	sqlite3_stmt *s;
	sqlite3_prepare_v2(ui_db, "SELECT f.path, m.subject, m.flags, m.id FROM msgs m, folders f WHERE m.folder=f.id AND f.account=? ORDER BY f.path, m.subject, m.size", -1, &s, NULL);
	sqlite3_bind_text(s, 1, a->id, -1, SQLITE_TRANSIENT);
	while (sqlite3_step(s) == SQLITE_ROW) {
		GBytes *b = store_body(ui_db, sqlite3_column_int64(s, 3));
		char *sum = b ? g_compute_checksum_for_bytes(G_CHECKSUM_MD5, b) : g_strdup("no text");
		g_string_append_printf(o, "%s: %s (%d) %.8s\n", sqlite3_column_text(s, 0), sqlite3_column_text(s, 1), sqlite3_column_int(s, 2), sum);
		g_free(sum);
		if (b)
			g_bytes_unref(b);
	}
	sqlite3_finalize(s);
	g_string_append_printf(o, "on the server: %d\nto do: %d\nin no mailbox: %d\n", left_there(), store_ops_waiting(ui_db, a->id, FALSE),
			       (int)sql("SELECT COUNT(*) FROM msgs WHERE folder NOT IN (SELECT id FROM folders)"));
	return g_string_free(o, FALSE);
}

/* What's in GOT and not in WANT ("+"), and the other way round ("-"); NULL: they're the same. ANYWHERE: whatever mailbox a message
 * is in, and however it's marked. */
static char *unlike(const char *got, const char *want, gboolean anywhere)
{
	GString *o = g_string_new(NULL);
	GPtrArray *l[2];
	for (int k = 0; k < 2; k++) {
		gchar **v = g_strsplit(k ? want : got, "\n", -1);
		l[k] = g_ptr_array_new_with_free_func(g_free);
		for (int i = 0; v[i]; i++) {
			const char *p = anywhere ? strrchr(v[i], ')') : NULL;
			g_ptr_array_add(l[k], g_strdup(p ? p : v[i]));
		}
		g_strfreev(v);
	}
	for (int k = 0; k < 2; k++)
		for (guint i = 0; i < l[k]->len; i++) {
			guint j = 0;
			while (j < l[!k]->len && strcmp(l[!k]->pdata[j], l[k]->pdata[i]))
				j++;
			if (j == l[!k]->len)
				g_string_append_printf(o, " %c%s", k ? '-' : '+', (char *)l[k]->pdata[i]);
			else if (!k)
				g_ptr_array_remove_index(l[1], j), g_ptr_array_remove_index(l[0], i--);
		}
	g_ptr_array_free(l[0], TRUE);
	g_ptr_array_free(l[1], TRUE);
	return g_string_free(o, !o->len);
}

/* What Mail does with an account from its start on, on one thread and in one order. */
static void a_day(Account *a, gboolean check)
{
	if (check) {
		char *say = store_check();
		g_free(say);
	}
	ui_db = store_open();
	PopBox *b = popbox_open(a, ui_db);
	Op *o;
	for (gboolean on = TRUE; on && (o = store_op_next(ui_db, a->id, FALSE, 0)); op_free(o)) {
		GArray *folders = g_array_new(FALSE, FALSE, sizeof(gint64));
		GError *e = NULL;
		if (!popbox_op(b, o, folders, &e))
			on = CODE(e) != MAIL_ERR_DISK && CODE(e) != MAIL_ERR_BUSY && store_op_undo(ui_db, o->id, o->folder, o->uids);
		g_clear_error(&e);
		g_array_unref(folders);
	}
	popbox_prepare(b, yes, NULL, NULL);
	for (int i = 0; i < 40 && popbox_words(b, 3); i++)
		;
	GArray *ids = g_array_new(FALSE, FALSE, sizeof(gint64));
	popbox_search(b, box_of(a, ROLE_INBOX), "dear", ids, yes, NULL);
	g_array_set_size(ids, 0);
	PopMemory m = {0};
	PopWatch w = {yes, NULL, NULL, on_arrived, NULL};
	popbox_check(b, &m, &w, NULL, NULL);
	Folder *f = store_folder_by_path(ui_db, a->id, "Old");
	gint64 made;
	if (f)
		popbox_mailbox(b, MB_DELETE, f->id, NULL, &made, ids, NULL);
	folder_free(f);
	popbox_check(b, &m, &w, NULL, NULL);
	popbox_memory_clear(&m);
	g_array_unref(ids);
	popbox_close(b);
	store_close(ui_db);
	ui_db = NULL;
}

static void t_faults(int step)
{
	char *data = g_strdup(dir_data()), *first = g_build_filename(D, "first-home", NULL), *box = g_build_filename(D, "box", NULL);
	char *first_box = g_build_filename(D, "first-box", NULL), *words = g_build_filename(g_get_user_cache_dir(), "g4linux", "mail", NULL);
	for (int round = 0; round < 3; round++) {
		/* 0: messages stay on the server until they're deleted here. 1: they're removed there. 2: ...and the store is damaged */
		few(6);
		letter(7, "U7", "tawa");
		letter(8, "U8", "karaka");
		conf("pipelining");
		if (!ui_db)
			ui_db = store_open();
		char *id = g_strdup_printf("faults%d", round);
		Account *a = account(id, "pops");
		visit(a, NULL, NULL);
		PopBox *b = popbox_open(a, ui_db);
		GArray *folders = g_array_new(FALSE, FALSE, sizeof(gint64)), *u = store_uids(ui_db, box_of(a, ROLE_INBOX));
		gint64 family = 0, old = 0, inbox = box_of(a, ROLE_INBOX);
		popbox_mailbox(b, MB_NEW, 0, "Family", &family, folders, NULL);
		popbox_mailbox(b, MB_NEW, 0, "Old", &old, folders, NULL);
#define MOVE(i, k, to, good) do { GArray *x = just(g_array_index(u, guint32, i)); \
			Op o = {.account = a->id, .kind = k, .folder = inbox, .dest = to, .uids = x, .add = good}; popbox_op(b, &o, folders, NULL); g_array_unref(x); } while (0)
		MOVE(0, OP_MOVE, family, FALSE);
		MOVE(1, OP_MOVE, old, FALSE);
		char *key = NULL;
		GBytes *m1 = write_letter(a, "A draft", "first thoughts", &key, TRUE), *m2 = write_letter(a, "A draft", "second thoughts", &key, TRUE);
		Op d = {.account = a->id, .kind = OP_APPEND, .role = ROLE_DRAFTS, .flags = F_SEEN | F_DRAFT, .key = key, .raw = m1};
		popbox_op(b, &d, folders, NULL);
		popbox_close(b);
		/* waiting to be done: */
		GArray *x = just(g_array_index(u, guint32, 2)), *y = just(g_array_index(u, guint32, 3)), *z = just(g_array_index(u, guint32, 4)), *t = just(g_array_index(u, guint32, 5));
		sync_move(a, inbox, x, family, 0);
		store_set_gone(ui_db, inbox, (guint32 *)x->data, 1, TRUE);
		sync_delete(a, inbox, y, FALSE);
		store_set_gone(ui_db, inbox, (guint32 *)y->data, 1, TRUE);
		if (round < 2)          /* (the damaged one forgets what was waiting, so none is to be deleted for good there) */
			sync_delete(a, inbox, z, TRUE), store_set_gone(ui_db, inbox, (guint32 *)z->data, 1, TRUE);
		sync_set_flags(a, inbox, t, TRUE, F_FLAGGED);
		sync_save_draft(a, key, m2);
		/* a file that the store hasn't heard of, and one that's here twice */
		char *mine = g_build_filename(data, "local", id, NULL), *f1 = g_strdup_printf("%s/901.eml", mine), *f2 = g_strdup_printf("%s/902.eml", mine);
		char *f0 = g_strdup_printf("%s/%u.eml", mine, g_array_index(u, guint32, 0)), *s;
		gsize n;
		g_file_get_contents(f0, &s, &n, NULL);
		g_file_set_contents(f2, s, (gssize)n, NULL);
		g_free(s);
		g_file_set_contents(f1, "Received: from here; Mon, 04 May 2026 08:00:00 +0000\r\nFrom: Kea <kea@example.invalid>\r\nSubject: a stray\r\n\r\nDear Tui\r\n", -1, NULL);
		/* and new mail */
		letter(9, "U9", "miro two");
		letter(10, "U10", "matai two");
		a->pop_leave = !round;
		a->pop_follow = !round;
		char *mark = g_build_filename(data, "cache.db.check", NULL);
		if (round == 2) {
			CHECK(spoil("popped_uid", 0), "the store is damaged");
			g_file_set_contents(mark, "", 0, NULL);
		} else {
			store_close(ui_db);
		}
		ui_db = NULL;
		wipe(first);
		wipe(first_box);
		copy(data, first);
		copy(box, first_box);
#define AS_IT_WAS do { wipe(data); wipe(words); wipe(box); copy(first, data); copy(first_box, box); } while (0)
		/* how it should be */
		faults(0, FALSE, NULL, NULL);
		a_day(a, round == 2);
		int calls = no_faults();
		for (int i = 0; i < 2; i++)
			a_day(a, TRUE);
		ui_db = store_open();
		char *want = state(a);
		GPtrArray *h = here(a);
		CHECK(h->len == (round == 2 ? 12u : 11u), "%u here, as it should be", h->len);
		g_ptr_array_free(h, TRUE);
		store_close(ui_db);
		printf("     %s: %d calls\n%s", !round ? "messages stay on the server" : round == 1 ? "removed there" : "removed there, and a damaged store", calls, g_getenv("SHOW") ? want : "");
		int runs = 0;
		for (int ever = 0; ever < 2; ever++)
			for (int at = 1; at <= calls && fails < 30; at += ever ? 7 * step : step, runs++) {
				AS_IT_WAS;
				faults(at, ever, NULL, NULL);
				a_day(a, round == 2);
				no_faults();
				char *what = g_strdup(fault.what);
				a_day(a, TRUE);
				a_day(a, TRUE);
				a_day(a, TRUE);
				ui_db = store_open();
				char *got = state(a);
				char *odd = unlike(got, want, round == 2);
				CHECK(!odd, "%d, %s %d (%s):%s", round, ever ? "nothing worked from call" : "one call failed, number", at, what, odd);
				/* (the file that's here twice; and there may be a draft that the store didn't take at once) */
				CHECK(put_apart(a) == 1 || put_apart(a) == 2, "%d are put apart after %s", put_apart(a), what);
				g_free(odd);
				h = here(a);
				g_ptr_array_free(h, TRUE);
				store_close(ui_db);
				g_free(what);
				g_free(got);
			}
		printf("     %d times\n", runs);
		AS_IT_WAS;
		ui_db = store_open();
		popbox_put_away(a->id, a->id);
		store_forget_account(ui_db, a->id);
		g_unlink(mark);
		g_free(want);
		g_free(id);
		g_free(key);
		g_free(mine);
		g_free(mark);
		g_free(f0);
		g_free(f1);
		g_free(f2);
		g_bytes_unref(m1);
		g_bytes_unref(m2);
		g_array_unref(x);
		g_array_unref(y);
		g_array_unref(z);
		g_array_unref(t);
		g_array_unref(u);
		g_array_unref(folders);
	}
	g_free(data);
	g_free(first);
	g_free(box);
	g_free(first_box);
	g_free(words);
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

static double timed(PopBox *b, PopMemory *m, const char *what, int n)
{
	PopWatch w = {yes, NULL, NULL, on_arrived, NULL};
	GError *e = NULL;
	double c = cpu_ms();
	gint64 t = g_get_monotonic_time();
	popbox_check(b, m, &w, NULL, &e);
	c = cpu_ms() - c;
	CHECK(!e, "%s: %s", what, SAID(e));
	printf("     %6d messages, %s: %.1f ms of the processor, %.1f ms in all\n", n, what, c, (double)(g_get_monotonic_time() - t) / 1000);
	g_clear_error(&e);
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
		popbox_prepare(b, yes, NULL, NULL);
		arrived_n = 0;
		timed(b, &m, "fetched", N[k]);
		CHECK(arrived_n == N[k], "%d of %d arrived", arrived_n, N[k]);
		timed(b, &m, "nothing new", N[k]);
		quiet();
		timed(b, &m, "nothing new", N[k]);
		CHECK(!heard("UIDL"), "then the list isn't even asked for");
		full[k] = timed(b, &none, "the whole list compared", N[k]);
		conf("pipelining;many %d", N[k] + 1);
		timed(b, &m, "one new one", N[k]);
		CHECK(arrived_n == N[k] + 1, "one more: %d", arrived_n);
		if (!k) {
			conf("pipelining;many %d;names X", N[k] + 1);
			quiet();
			popbox_memory_clear(&m);
			timed(b, &m, "all by new names", N[k]);
			CHECK(arrived_n == N[k] + 1 && !heard("RETR"), "none is fetched again: %d, %d", arrived_n, heard("RETR"));
		}
		popbox_memory_clear(&m);
		popbox_memory_clear(&none);
		popbox_close(b);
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
	/* (POP3 that wants more than a password, and IMAP that isn't mentioned: Mail looks for it, and doesn't say the wrong thing) */
	char *odd = g_strdup_printf("<incomingServer type=\"pop3\"><hostname>localhost</hostname><port>%d</port><socketType>SSL</socketType>"
				    "<username>x</username><authentication>password-encrypted</authentication></incomingServer>", port_of("pops"));
	web("odd.example.invalid", odd);
	Account *o = account_new();
	GError *oe = NULL;
	o->email = g_strdup("tui@odd.example.invalid");
	CHECK(!autoconfig_find(o, NULL, &oe) && !strstr(SAID(oe), "OAuth2"), "POP3 that Mail can't sign in to: %s", SAID(oe));
	g_clear_error(&oe);
	account_free(o);
	g_free(odd);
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
	/* typed in with IMAP's port: it stays IMAP whatever the server says or does, as long as anybody is there */
	static const struct { const char *imap; const char *at143; int code; gboolean pop; } I[] = {
		{"ok", NULL, -1, FALSE}, {"NO [INUSE] in use", NULL, MAIL_ERR_NET, FALSE}, {"NO [LIMIT] too often", NULL, MAIL_ERR_NET, FALSE},
		{"NO [UNAVAILABLE] later", NULL, MAIL_ERR_NET, FALSE}, {"NO [SERVERBUG] sorry", NULL, MAIL_ERR_NET, FALSE},
		{"NO [AUTHENTICATIONFAILED] no", NULL, MAIL_ERR_AUTH, FALSE}, {"bye", NULL, MAIL_ERR_NET, FALSE}, {"hangs-up", NULL, MAIL_ERR_NET, FALSE},
		{NULL, NULL, -1, TRUE}, {NULL, "smtp", MAIL_ERR_NET, FALSE},
	};
	for (gsize i = 0; i < G_N_ELEMENTS(I) * 2; i++) {
		int old = i >= G_N_ELEMENTS(I);         /* (the same with 143 typed in, and 993 closed or not) */
		gsize k = i % G_N_ELEMENTS(I);
		if (old && I[k].imap)
			continue;
		Account *a = account_new();
		a->email = g_strdup("tui@example.invalid");
		a->imap_host = g_strdup("localhost");
		a->imap_port = old ? 143 : 993;
		conf("imap %s", I[k].imap ? I[k].imap : "ok");
		int ports[4][2] = {{993, I[k].imap ? port_of("imaps") : 0}, {143, I[k].at143 ? port_of(I[k].at143) : 0}, {995, port_of("pops")}, {110, port_of("pop")}};
		memcpy(fault.ports, ports, sizeof ports);
		GError *e = NULL;
		gboolean none = TRUE;
		if (!old || !I[k].at143) {
			account_try_in(a, PASSWORD, FALSE, &none, &e);
			CHECK(CODE(e) == I[k].code && a->pop == I[k].pop && a->imap_port == (I[k].pop ? 995 : old ? 143 : 993), "IMAP at port %d says «%s»: %d %s, %s at %d",
			      old ? 143 : 993, I[k].imap ? I[k].imap : "nothing", CODE(e), SAID(e), a->pop ? "POP3" : "IMAP", a->imap_port);
			CHECK(a->pop_alone == a->pop, "it's known why it's POP3");
		}
		g_clear_error(&e);
		account_free(a);
	}
	/* one Mail knows has IMAP, whatever it looks like today */
	Account *known = account_new();
	known->email = g_strdup("tui@outlook.com");
	known->provider = g_strdup("outlook");
	known->imap_host = g_strdup("localhost");
	GError *ke = NULL;
	int closed[4][2] = {{993, 0}, {143, 0}, {995, port_of("pops")}, {110, port_of("pop")}};
	memcpy(fault.ports, closed, sizeof closed);
	CHECK(!account_try_in(known, PASSWORD, FALSE, NULL, &ke) && CODE(ke) == MAIL_ERR_NET && !known->pop, "a provider that has IMAP: %d %s", CODE(ke), SAID(ke));
	g_clear_error(&ke);
	account_free(known);
	memset(fault.ports, 0, sizeof fault.ports);
	conf("%s", "");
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
	if (!strcmp(what, POPBOX_TRY)) {
		only_trying = TRUE;
		return popbox_try(argv[2]);
	}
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
	else if (!strcmp(what, "listing")) t_listing();
	else if (!strcmp(what, "index")) t_index();
	else if (!strcmp(what, "stale")) t_stale();
	else if (!strcmp(what, "hidden")) t_hidden(MAX(n, 1));
	else if (!strcmp(what, "again")) t_again();
	else if (!strcmp(what, "unshown")) t_unshown();
	else if (!strcmp(what, "emptied")) t_emptied();
	else if (!strcmp(what, "bad")) t_bad();
	else if (!strcmp(what, "ends")) t_ends();
	else if (!strcmp(what, "short")) t_short();
	else if (!strcmp(what, "clock")) t_clock();
	else if (!strcmp(what, "twice")) t_twice();
	else if (!strcmp(what, "alone")) t_alone();
	else if (!strcmp(what, "unread")) t_unread();
	else if (!strcmp(what, "faults")) t_faults(MAX(n, 1));
	else if (!strcmp(what, "run")) t_run();
	else if (!strcmp(what, "ran")) t_ran();
	else if (!strcmp(what, "many")) t_many(n ? n : 4000);
	else if (!strcmp(what, "setup")) t_setup();
	else return 2;
	printf("%s: %d passed, %d failed\n", what, passes, fails);
	return fails ? 1 : 0;
}
