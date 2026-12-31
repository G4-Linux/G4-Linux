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
#include <sys/statvfs.h>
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
	gint no_store;          /* the store can't be opened, whoever tries (that many times; -1: never) */
	int slow_ms;            /* an fsync takes so long */
	gint64 ahead;           /* the clock, in seconds */
	gint64 later;           /* ...and the one that only goes on, in microseconds */
	gboolean full;          /* there's no room on the disk */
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
SHIM(int, link, (const char *a, const char *b), (a, b), "link", b, errno = EPERM; return -1)
SHIM(int, sqlite3_prepare_v2, (sqlite3 *db, const char *q, int n, sqlite3_stmt **s, const char **t), (db, q, n, s, t), "prepare", q, *s = NULL; return SQLITE_IOERR)
SHIM(int, lstat, (const char *f, struct stat *s), (f, s), "lstat", f, errno = EIO; return -1)
SHIM(int, unlink, (const char *f), (f), "unlink", f, errno = EIO; return -1)
SHIM(int, mkdir, (const char *f, mode_t m), (f, m), "mkdir", f, errno = ENOSPC; return -1)
SHIM(int, g_rename, (const char *a, const char *b), (a, b), "g_rename", b, errno = EIO; return -1)
SHIM(int, g_unlink, (const char *f), (f), "g_unlink", f, errno = EIO; return -1)

int __real_sqlite3_open_v2(const char *f, sqlite3 **db, int how, const char *vfs);
int __wrap_sqlite3_open_v2(const char *f, sqlite3 **db, int how, const char *vfs);
int __wrap_sqlite3_open_v2(const char *f, sqlite3 **db, int how, const char *vfs)
{
	if (g_str_has_suffix(f, "/cache.db") && g_atomic_int_get(&fault.no_store)) {
		if (fault.no_store > 0)
			g_atomic_int_add(&fault.no_store, -1);
		*db = NULL;
		return SQLITE_CANTOPEN;
	}
	return __real_sqlite3_open_v2(f, db, how, vfs);
}

int __real_statvfs(const char *f, struct statvfs *s);
int __wrap_statvfs(const char *f, struct statvfs *s);
int __wrap_statvfs(const char *f, struct statvfs *s)
{
	int r = __real_statvfs(f, s);
	if (fault.full)
		s->f_bavail = 3;
	return r;
}

gint64 __real_g_get_monotonic_time(void);
gint64 __wrap_g_get_monotonic_time(void);
gint64 __wrap_g_get_monotonic_time(void) { return __real_g_get_monotonic_time() + fault.later; }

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
 * ("here"); at the second look ("second"). Or it isn't their fault: as long as there's a file DIR/once, Mail is stopped by somebody
 * else, whoever reads ("killed"), or quits just then ("quits"); once if the file is empty. */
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
		struct stat st;
		gboolean on = lstat(once, &st) == 0;
		if (g_str_has_prefix(how, "yes") || (g_str_has_prefix(how, "here") && !only_trying) || (g_str_has_prefix(how, "second") && ++looks == 2)) {
			signal(SIGILL, SIG_DFL);        /* (what looks for memory errors has a mind of its own about it) */
			raise(SIGILL);
		}
		if (on && !st.st_size)
			unlink(once);
		if (g_str_has_prefix(how, "killed") && (on || only_trying))
			raise(SIGKILL);
		if (g_str_has_prefix(how, "quits") && on && !only_trying) {
			popbox_leave();
			_exit(0);
		}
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

static int removed;             /* how often the server was told to remove a message: Mail never does that */

static void quiet(void)
{
	removed += heard("DELE");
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

/* The line cut after every single byte that the server says: nothing half, nothing twice, nothing lost. */
static void t_cut(int step)
{
	static const struct { const char *with, *how; } W[] = {{"", "pops"}, {"pipelining", "pop"}, {"no-top", "pops"}, {"names-are-numbers", "pops"}};
	for (gsize k = 0; k < G_N_ELEMENTS(W); k++) {
		if (k == 2)             /* (the last two at every third byte: it's the same talk) */
			step *= 3;
		few(3);
		char *id = g_strdup_printf("cut%d", (int)k);
		Account *a = account(id, W[k].how);
		g_free(id);
		GPtrArray *want = there();
		quiet();
		conf("%s", W[k].with);
		visit(a, NULL, NULL);
		int all = whole_visit(), cuts = 0;
		CHECK(all > 500, "a whole visit: %d bytes", all);
		for (int n = (int)k % MAX(step, 1); n <= all && fails < 20; n += step, cuts++) {
			id = g_strdup_printf("cut%d-%d", (int)k, n);
			a = account(id, W[k].how);
			g_free(id);
			conf("%s;cut %d", W[k].with, n);
			int r = visit(a, NULL, NULL);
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
			CHECK(left_there() == 3, "cut at %d (%s): %d left on the server", n, W[k].with, left_there());
			CHECK(popbox_put_away(a->id, a->id), "an account's end");
			store_forget_account(ui_db, a->id);
			secret_forget(a->id);
			g_ptr_array_remove(accounts, a);
			account_free(a);
		}
		printf("     %s: %d bytes, cut %d times\n", *W[k].with ? W[k].with : "a good server", all, cuts);
		g_ptr_array_free(want, TRUE);
	}
}

/* QUIT's answer, lost or a no: it makes no difference. */
static void t_quit(void)
{
	static const char *const HOW[] = {"quit-err", "quit-cut", "quit-err;no-top", "quit-cut;names-are-numbers"};
	for (gsize i = 0; i < G_N_ELEMENTS(HOW); i++) {
		few(3);
		GPtrArray *want = there();
		char *id = g_strdup_printf("quit%d", (int)i), *say = NULL;
		Account *a = account(id, "pops");
		PopMemory m = {0};
		conf("%s", HOW[i]);
		for (int k = 0; k < 3; k++) {
			CHECK(visit(a, &m, &say) == -1 && !say, "%s: %s", HOW[i], say);
			g_clear_pointer(&say, g_free);
			all_here(a, want, HOW[i]);
			CHECK(left_there() == 3, "%s: %d left on the server", HOW[i], left_there());
			CHECK(!k || !heard("RETR"), "%s: %d fetched again", HOW[i], heard("RETR"));
			quiet();
		}
		popbox_memory_clear(&m);
		g_free(id);
		g_ptr_array_free(want, TRUE);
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
		empty_box();
		visit(a, NULL, NULL);
		visit(a, NULL, NULL);
		all_here(a, all, "...and when they've gone from there");
		g_ptr_array_free(all, TRUE);
	}
	/* names that go by the place, and each letter has its own length: the first go there, one after another, and nothing comes twice */
	for (int k = 0; k < 6; k++) {
		const int n = k < 4 ? 8 : 120;
		empty_box();
		for (int i = 1; i <= n; i++) {
			char *u = g_strdup_printf("at-%d", i), *l = g_strdup_printf("%sFrom: kea\r\nSubject: letter %d\r\n\r\n%0*d\r\n", k & 1 ? "" : "Received: from a; Mon, 04 May 2026 08:00:00 +0000\r\n", i, 5 + i, i);
			put(i, u, l, -1);
			g_free(u);
			g_free(l);
		}
		char *id = g_strdup_printf("places%d", k), *box = g_build_filename(D, "box", NULL);
		a = account(id, "pops");
		conf("%s", k & 2 ? "no-top" : "");
		visit(a, NULL, NULL);
		all = there();
		for (int go = 1; go <= 3; go++) {
			empty_box();
			for (int i = 1 + go; i <= n; i++) {
				GBytes *l = all->pdata[i - 1];
				char *u = g_strdup_printf("at-%d", i - go);
				put(i - go, u, g_bytes_get_data(l, NULL), (gssize)g_bytes_get_size(l));
				g_free(u);
			}
			quiet();
			visit(a, NULL, NULL);
			all_here(a, all, "names that go by the place, for letters of all lengths");
			CHECK(k || !heard("RETR"), "their headers tell: %d are fetched", heard("RETR"));
		}
		quiet();
		visit(a, NULL, NULL);
		CHECK(heard("TOP") + heard("RETR") <= 1, "and then they're known: %d are looked at", heard("TOP") + heard("RETR"));
		g_ptr_array_free(all, TRUE);
		g_free(id);
		g_free(box);
	}

	/* one name used again at once, for a letter as long: by its ID, or where there's none by what's written on it */
	static const char *const AS_LONG[][2] = {
		{"Message-ID: <one@example.invalid>\r\nSubject: a letter\r\n\r\nabc\r\n", "Message-ID: <two@example.invalid>\r\nSubject: a letter\r\n\r\nabc\r\n"},
		{"Date: Mon, 04 May 2026 07:00:00 +0000\r\nFrom: kea\r\nSubject: backup\r\n\r\nabc\r\n", "Date: Tue, 05 May 2026 07:00:00 +0000\r\nFrom: kea\r\nSubject: backup\r\n\r\nabd\r\n"},
		{"Received: from a; Mon, 04 May 2026 08:00:00 +0000\r\nSubject: one\r\n\r\nabc\r\n", "Received: from a; Mon, 04 May 2026 09:00:00 +0000\r\nSubject: two\r\n\r\nabc\r\n"},
		{"Message-ID: <one@example.invalid>\r\nSubject: a letter\r\n\r\nabc\r\n", "Subject: a letter without an ID, but as long as that\r\n\r\nabc\r\n"},
	};
	for (gsize i = 0; i < G_N_ELEMENTS(AS_LONG) * 2; i++) {
		empty_box();
		const char *const *l = AS_LONG[i / 2];
		put(1, "only", l[0], -1);
		char *id = g_strdup_printf("aslong%d", (int)i);
		a = account(id, "pops");
		conf("%s", i % 2 ? "names-are-numbers" : "");
		CHECK(strlen(l[0]) == strlen(l[1]), "as long: %d, %d", (int)strlen(l[0]), (int)strlen(l[1]));
		visit(a, NULL, NULL);
		all = there();
		put(1, "only", l[1], -1);
		now = there();
		g_ptr_array_add(all, g_bytes_ref(now->pdata[0]));
		g_ptr_array_free(now, TRUE);
		visit(a, NULL, NULL);
		all_here(a, all, "a letter by an old one's name, and as long");
		quiet();
		visit(a, NULL, NULL);
		CHECK(heard("RETR") <= (int)i % 2, "and then both are known: %d fetched again", heard("RETR"));     /* (numbers: the last is looked at) */
		g_ptr_array_free(all, TRUE);
		g_free(id);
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
	CHECK(!sql("SELECT (SELECT COUNT(*) FROM popped WHERE account='back') + (SELECT COUNT(*) FROM popboxes WHERE account='back')"), "a removed account is forgotten");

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

	/* no names: that's said, and nothing is fetched twice */
	few(2);
	a = account("noname", "pops");
	conf("no-uidl");
	char *say = NULL;
	quiet();
	CHECK(visit(a, NULL, &say) == MAIL_ERR_NO_UIDL && say && strstr(say, "can’t tell Mail which messages are new"), "without UIDL: %s", say);
	CHECK(!heard("RETR") && left_there() == 2, "nothing is done then");
	g_free(say);
	/* a server that has them, and refuses for once, isn't one without */
	conf("%s", "");
	visit(a, NULL, NULL);
	conf("no-uidl");
	quiet();
	int r = visit(a, NULL, NULL);
	CHECK(r != -1 && r != MAIL_ERR_NO_UIDL && !heard("RETR"), "UIDL refused for once: %d", r);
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
		PopMemory m = {0};
		conf("%s", HOW[i]);
		for (int k = 0; k < 3; k++) {
			g_clear_pointer(&say, g_free);
			CHECK(visit(a, &m, &say) == -1, "%s: a visit", HOW[i]);
			CHECK((say != NULL) == (k == 2), "%s, visit %d: %s", HOW[i], k + 1, say);
		}
		GPtrArray *h = here(a);
		CHECK(h->len == 3, "%s: %u here", HOW[i], h->len);
		g_ptr_array_free(h, TRUE);
		conf("%s", "");
		quiet();
		visit(a, &m, NULL);
		CHECK(!heard("RETR"), "it isn't tried at every visit");
		m.looked -= (gint64)3601 * G_USEC_PER_SEC;
		visit(a, &m, NULL);
		all_here(a, all, "when it can be read again");
		popbox_memory_clear(&m);
		g_free(id);
		g_free(say);
		g_ptr_array_free(all, TRUE);
	}
}

/* Whatever is done here, and whatever an account's file says from an earlier try: nothing is ever removed there. */
static void t_reads(void)
{
	few(4);
	GPtrArray *all = there();
	char *f = g_build_filename(dir_config(), "accounts.conf", NULL), *s = NULL;
	char *was = g_strdup_printf("[Account reads]\nEmail=tui@example.invalid\nIncomingType=pop3\nIncomingServer=localhost\nIncomingPort=%d\nIncomingSecurity=tls\nOutgoingServer=localhost\n"
				    "LeaveOnServer=false\nRemoveAfterDays=1\nRemoveWhenDeleted=true\nEnabled=true\n", port_of("pops"));
	g_file_set_contents(f, was, -1, NULL);
	accounts_load();
	Account *a = accounts->len ? accounts->pdata[0] : NULL;
	CHECK(a && a->pop && !strcmp(a->id, "reads"), "an account from an earlier try: %s, %d", a ? a->id : "none", a && a->pop);
	if (!a)
		return;
	secret_store(a->id, PASSWORD, NULL);
	PopMemory m = {0};
	conf("%s", "");
	visit(a, &m, NULL);
	quiet();
	visit(a, &m, NULL);
	CHECK(heard("STAT") == 1 && !heard("UIDL") && !heard("LIST") && !heard("RETR"), "nothing new: only STAT is asked");
	/* day after day */
	for (int d = 1; d <= 5; d++) {
		fault.ahead = d * 86400 + 60 * d;
		visit(a, d % 2 ? &m : NULL, NULL);
	}
	fault.ahead = 0;
	all_here(a, all, "all are here");
	/* into the Trash, and out; and for good */
	gint64 inbox = box_of(a, ROLE_INBOX);
	GArray *u = store_uids(ui_db, inbox), *folders = g_array_new(FALSE, FALSE, sizeof(gint64)), *one = just(g_array_index(u, guint32, 0));
	PopBox *b = popbox_open(a, ui_db);
	Op o = {.account = a->id, .kind = OP_DELETE, .folder = inbox, .uids = one};
	CHECK(popbox_op(b, &o, folders, NULL), "into the Trash");
	visit(a, NULL, NULL);
	Op back = {.account = a->id, .kind = OP_MOVE, .folder = box_of(a, ROLE_TRASH), .dest = inbox, .uids = one};
	CHECK(popbox_op(b, &back, folders, NULL), "and back");
	visit(a, NULL, NULL);
	all_here(a, all, "it's still here");
	o.add = TRUE;
	CHECK(popbox_op(b, &o, folders, NULL), "deleted for good");
	visit(a, NULL, NULL);
	quiet();
	visit(a, NULL, NULL);
	GPtrArray *h = here(a);
	CHECK(h->len == 3 && !heard("RETR"), "for good: %u here, %d fetched again", h->len, heard("RETR"));
	g_ptr_array_free(h, TRUE);
	/* a file that's lost: it's fetched again; but not if the message is deleted before that */
	for (int k = 1; k < 3; k++) {
		g_array_index(one, guint32, 0) = g_array_index(u, guint32, k);
		char *file = g_strdup_printf("%s/local/reads/%u.eml", dir_data(), g_array_index(u, guint32, k));
		CHECK(g_unlink(file) == 0, "a file is lost");
		popbox_prepare(b, yes, NULL, NULL);
		if (k == 2)
			CHECK(popbox_op(b, &o, folders, NULL), "its message is deleted");
		quiet();
		visit(a, NULL, NULL);
		CHECK(heard("RETR") == (k == 1), "%s: %d fetched", k == 1 ? "it's fetched again" : "it isn't any more", heard("RETR"));
		h = here(a);
		CHECK((int)h->len == 4 - k, "%u here", h->len);
		g_ptr_array_free(h, TRUE);
		g_free(file);
	}
	CHECK(left_there() == 4, "all are still on the server: %d", left_there());
	CHECK(popbox_only_here(ui_db, a->id) == 0, "%d are only here", popbox_only_here(ui_db, a->id));
	accounts_save();
	g_file_get_contents(f, &s, NULL, NULL);
	CHECK(s && strstr(s, "pop3") && !strstr(s, "Leave") && !strstr(s, "Remove"), "what the earlier one said is gone: %s", s);
	popbox_close(b);
	popbox_memory_clear(&m);
	g_array_unref(folders);
	g_array_unref(one);
	g_array_unref(u);
	g_ptr_array_free(all, TRUE);
	g_free(f);
	g_free(s);
	g_free(was);
}

/* A full disk: that's said, and later everything is fetched, once. (No file may be longer than so much.) */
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
		g_ptr_array_free(here(a), TRUE);
	}
	CHECK(bad >= 6, "a full disk is told: %d times", bad);
	/* that's what is said then, whatever it is that couldn't be done */
	char *say = NULL;
	GError *e = NULL;
	fault.full = TRUE;
	r.rlim_cur = 100;
	setrlimit(RLIMIT_FSIZE, &r);
	visit(a, NULL, &say);
	setrlimit(RLIMIT_FSIZE, &was);
	CHECK(say && strstr(say, "disk is full"), "a message couldn't be saved: %s", say);
	CHECK(!popbox_cant_read(&e) && strstr(e->message, "disk is full"), "something couldn't be read: %s", e->message);
	g_clear_error(&e);
	fault.full = FALSE;
	CHECK(!popbox_cant_read(&e) && !strstr(e->message, "disk is full"), "...and there's room: %s", e->message);
	g_clear_error(&e);
	g_free(say);
	visit(a, NULL, NULL);
	visit(a, NULL, NULL);
	all_here(a, all, "when there's room again");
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
	quiet();
	visit(a, NULL, NULL);
	CHECK(!heard("RETR"), "%d fetched again", heard("RETR"));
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
	for (int one = 0; one < 2; one++) {
		if (!ui_db)
			ui_db = store_open();
		few(3);
		set_back(NULL, "");
		Account *a = account(one ? "again1" : "again0", "pops");
		visit(a, NULL, NULL);
		char *f = path_of(a, uid_at(a, ROLE_INBOX, 2));
		g_unlink(f);
		spoil_table("folders");
		letter(4, "U4", "a-new-one");
		letter(5, "U5", "another-new");
		GPtrArray *all = there();
		a_day(a, TRUE);
		ui_db = store_open();
		CHECK(!sql(one ? "SELECT COUNT(*)-COUNT(DISTINCT uid) FROM popped WHERE uid!=0 AND account='again1'"
				 : "SELECT COUNT(*)-COUNT(DISTINCT uid) FROM popped WHERE uid!=0 AND account='again0'"), "two messages have one number");
		if (one) {              /* the new one is deleted here for good */
			char *q = g_strdup_printf("SELECT m.uid FROM msgs m, folders f WHERE m.folder=f.id AND f.account='%s' AND m.subject='a-new-one'", a->id);
			GArray *u = just((guint32)sql(q));
			sync_delete(a, box_of(a, ROLE_INBOX), u, TRUE);
			g_ptr_array_remove_index(all, 3);
			g_array_unref(u);
			g_free(q);
		}
		store_close(ui_db);
		for (int i = 0; i < 4; i++)
			a_day(a, TRUE);
		ui_db = store_open();
		all_here(a, all, one ? "one of them deleted" : "the newest one's file and the mailboxes' page were lost");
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

/* Messages that are files here, but not in the list: they're in it again as soon as that can be done, and until then it's said. */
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
		CHECK(popbox_prepare(b, yes, NULL, NULL), "then it can be read");
		popbox_check(b, &m, &w, NULL, NULL);
		all_here(a, all, "all are in the list again");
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

/* The account's server has been seen on one more day. */
static void a_new_day(Account *a)
{
	char *q = g_strdup_printf("UPDATE popboxes SET days=days+1 WHERE account='%s'", a->id);
	sql(q);
	g_free(q);
}

/* A file that isn't what it was, and the store has lost what it knew of that message: it's listed by the file, until the message comes
 * again. A file that's gone, whether Mail finds that as it starts or somebody wants to read it: the same. */
static void t_bad(void)
{
	static const char *const HOW[] = {"a byte changed", "emptied", "another one's text", "a line more", "gone", "gone while Mail runs"};
	for (int k = 0; k < (int)G_N_ELEMENTS(HOW); k++) {
		few(3);
		char *id = g_strdup_printf("bad%d", k), *raw, *other;
		Account *a = account(id, "pops");
		set_back(a, "");
		visit(a, NULL, NULL);
		GPtrArray *all = there();
		guint32 uid = uid_at(a, ROLE_INBOX, 1);
		char *f = path_of(a, uid), *g = path_of(a, uid_at(a, ROLE_INBOX, 2)), *q = g_strdup_printf("DELETE FROM msgs WHERE uid=%u AND folder=%d", uid, (int)box_of(a, ROLE_INBOX));
		gsize n, n2;
		g_file_get_contents(f, &raw, &n, NULL);
		g_file_get_contents(g, &other, &n2, NULL);
		if (k == 0) {
			raw[n - 5] ^= 1;
			g_file_set_contents(f, raw, (gssize)n, NULL);
		} else if (k == 1 || k == 2) {
			g_file_set_contents(f, k == 1 ? "" : other, k == 1 ? 0 : (gssize)n2, NULL);
		} else if (k == 3) {
			char *more = g_strconcat(raw, "a line more\r\n", NULL);
			g_file_set_contents(f, more, -1, NULL);
			g_free(more);
		} else {
			g_unlink(f);
		}
		if (k < 4) {
			sql(q);
			/* (Mail's started once without a network: it's known at the next start too) */
			PopBox *b = popbox_open(a, ui_db);
			CHECK(popbox_prepare(b, yes, NULL, NULL), "%s: a start without a network", HOW[k]);
			popbox_close(b);
		} else if (k == 5) {
			char *q2 = g_strdup_printf("SELECT id FROM msgs WHERE uid=%u AND folder=%d", uid, (int)box_of(a, ROLE_INBOX));
			PopBox *b = popbox_open(a, ui_db);
			CHECK(popbox_unreadable(b, sql(q2)), "the server still has it");
			popbox_close(b);
			g_free(q2);
			unprepared = TRUE;
		}
		visit(a, NULL, NULL);
		unprepared = FALSE;
		all_here(a, all, HOW[k]);
		CHECK(in_box(a, "INBOX") == 3 && sql("SELECT COUNT(DISTINCT subject) FROM msgs") == 3, "%s: each is listed by its name", HOW[k]);
		CHECK(put_apart(a) == (k < 4), "%s: what was here is kept a while: %d", HOW[k], put_apart(a));
		quiet();
		visit(a, NULL, NULL);
		CHECK(!heard("RETR"), "%s: and that's that: %d fetched again", HOW[k], heard("RETR"));
		g_ptr_array_free(all, TRUE);
		g_free(id);
		g_free(raw);
		g_free(other);
		g_free(f);
		g_free(g);
		g_free(q);
	}
	/* nothing is a file, too */
	char *d = g_build_filename(dir_data(), "local", "bad4", NULL), *f = g_build_filename(d, "777.eml", NULL);
	g_file_set_contents(f, "", 0, NULL);
	GBytes *b = popbox_read("bad4", 777);
	gsize n = 1;
	const char *raw = b ? g_bytes_get_data(b, &n) : NULL;
	CHECK(raw && !n && !*raw, "an empty file's first byte: %d", raw ? *raw : -1);
	g_unlink(f);
	/* it's said that something was put aside: once, or until somebody has read that */
	const char *leaf = strrchr(f, '/') + 1;
	Account *a = accounts->pdata[4];
	char *one = path_of(a, uid_at(a, ROLE_INBOX, 0)), *two = g_strconcat(d, "/", leaf, NULL), *text = NULL;
	gsize len;
	int day = 0;
	g_file_get_contents(one, &text, &len, NULL);
	PopBox *box = popbox_open(a, ui_db);
	popbox_prepare(box, yes, NULL, NULL);
	CHECK(!popbox_told(box, &day), "nothing to tell");
	g_file_set_contents(two, text, (gssize)len, NULL);
	popbox_prepare(box, yes, NULL, NULL);
	char *t = popbox_told(box, &day);
	CHECK(t && strchr(t, '\n') && strstr(t, "found-again") && strstr(t, "30 days"), "a second copy, put aside: %s", t);
	CHECK(!popbox_told(box, &day), "that's said once");
	popbox_close(box);
	g_free(t);
	box = popbox_open(a, ui_db);
	popbox_prepare(box, yes, NULL, NULL);
	t = popbox_told(box, &day);
	CHECK(t, "Mail was stopped before anybody read it: it's said again");
	popbox_was_told(ui_db, a->id, day);
	popbox_close(box);
	box = popbox_open(a, ui_db);
	popbox_prepare(box, yes, NULL, NULL);
	CHECK(!popbox_told(box, &day), "somebody has read it: not again at the next start");
	popbox_close(box);
	a_new_day(a);
	g_file_set_contents(two, text, (gssize)len, NULL);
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
		int day;
		char *t = popbox_told(b, &day);
		if (t) {
			g_file_set_contents(f, t, -1, NULL);
			popbox_was_told(ui_db, a->id, day);
		}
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
	/* (ONCE: what's in the file of that name; five starts, then it's taken away) */
	static const struct { const char *how, *once; int ends; gboolean aside; } W[] = {
		{"yes", NULL, 1, TRUE}, {"second", NULL, 1, TRUE}, {"here", NULL, 3, TRUE}, {"killed", "", 1, FALSE}, {"killed", "always", 3, TRUE}, {"quits", "always", 0, FALSE},
	};
	for (gsize i = 0; i < G_N_ELEMENTS(W); i++) {
		char *raw = g_strdup_printf("Received: from a.example.invalid; Mon, 04 May 2026 08:00:00 +0000\r\nSubject: a hard one\r\nX-Ends-Mail: %s\r\n\r\nhello\r\n", W[i].how);
		char *id = g_strdup_printf("ends%d", (int)i), *once = g_build_filename(D, "once", NULL);
		empty_box();
		letter(1, "U1", "kowhai");
		put(2, "U2", raw, -1);
		letter(3, "U3", "rimu");
		GPtrArray *all = there();
		g_unlink(once);
		if (W[i].once)
			g_file_set_contents(once, W[i].once, -1, NULL);
		set_back(NULL, "");
		Account *a = account(id, "pops");
		store_close(ui_db);
		ui_db = NULL;
		GString *told = g_string_new(NULL);
		int ends = 0;
		for (int k = 0; k < 7; k++) {
			if (k == 5)
				g_unlink(once);
			ends += a_start(a, told) != 0;
		}
		CHECK(ends == W[i].ends, "“%s”: Mail has ended over it %d times, not %d", W[i].how, ends, W[i].ends);
		ui_db = store_open();
		if (W[i].aside)
			g_ptr_array_remove_index(all, 1);
		all_here(a, all, W[i].how);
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
		/* it isn't fetched again; and its number isn't given to another */
		letter(4, "U4", "since then");
		quiet();
		visit(a, NULL, NULL);
		CHECK(heard("RETR") == 1, "“%s”: only the new one is fetched: %d", W[i].how, heard("RETR"));
		char *q = g_strdup_printf("SELECT COUNT(*)-COUNT(DISTINCT uid) FROM popped WHERE account='%s'", id);
		CHECK(!sql(q), "“%s”: two have one number", W[i].how);
		g_free(q);
		g_ptr_array_free(all, TRUE);
		g_string_free(told, TRUE);
		g_free(kept);
		g_free(f);
		g_free(d);
		g_free(raw);
		g_free(once);
		g_free(id);
	}

	/* Mail has two threads, and ends each time while they read two messages (either can be read by itself): one of them is put aside
	 * in the end, and Mail doesn't end at every start for ever */
	{
		empty_box();
		for (int i = 1; i <= 3; i++)
			letter(i, (char[]){'U', (char)('0' + i), 0}, "kowhai");
		set_back(NULL, "");
		Account *a = account("two", "pops");
		visit(a, NULL, NULL);
		char *f = g_build_filename(dir_data(), "local", "two", "reading", NULL), *d = g_build_filename(dir_data(), "local", "two", "set-aside", NULL);
		int starts = 0;
		for (; starts < 9 && !g_file_test(d, G_FILE_TEST_EXISTS); starts++) {
			PopBox *b = popbox_open(a, ui_db);
			CHECK(popbox_prepare(b, yes, NULL, NULL), "a start");
			char *s = NULL;
			g_file_get_contents(f, &s, NULL, NULL);
			popbox_close(b);
			char *t = g_strdup_printf("%.22s%10u\n%10u\n", s && *s ? s : "         0\n         0\n", 1u + starts % 2, 2u - starts % 2);
			g_file_set_contents(f, t, -1, NULL);
			g_free(t);
			g_free(s);
		}
		CHECK(starts == 4, "two at once: one is put aside after three ends: at start %d", starts);
		g_free(d);
		g_free(f);
	}

	/* it can't be put aside at first, or that can't be written down: until it is, nobody reads anything (this program would end) */
	static const struct { const char *only, *with; } F[] = {
		{"mkdir", "set-aside"}, {"rename", "set-aside"}, {"step", "UPDATE popped SET part"}, {"step", "DELETE FROM msgs WHERE uid"}, {"step", "INSERT INTO popped"},
	};
	for (gsize i = 0; i < G_N_ELEMENTS(F); i++) {
		char *id = g_strdup_printf("stuck%d", (int)i);
		empty_box();
		letter(1, "U1", "kowhai");
		put(2, "U2", "Received: from a.example.invalid; Mon, 04 May 2026 08:00:00 +0000\r\nSubject: a hard one\r\nX-Ends-Mail: yes\r\n\r\nhello\r\n", -1);
		set_back(NULL, "");
		GPtrArray *all = there();
		g_ptr_array_remove_index(all, 1);
		Account *a = account(id, "pops");
		store_close(ui_db);
		GString *told = g_string_new(NULL);
		CHECK(a_start(a, told) == SIGILL, "it ends Mail");
		ui_db = store_open();
		PopBox *b = popbox_open(a, ui_db);
		PopWatch w = {yes, NULL, NULL, on_arrived, NULL};
		PopMemory m = {0};
		for (int k = 0; k < 3; k++) {
			GError *e = NULL;
			faults(1, TRUE, F[i].only, F[i].with);
			gboolean ok = popbox_prepare(b, yes, NULL, &e);
			no_faults();
			CHECK(!ok && CODE(e) == MAIL_ERR_DISK, "%s fails (%s): %d, %s", F[i].only, F[i].with, ok, SAID(e));
			g_clear_error(&e);
			quiet();
			while (popbox_words(b, 3))
				;
			ok = popbox_check(b, &m, &w, NULL, &e);
			CHECK(!ok && !heard("CONNECT"), "...and nobody reads anything meanwhile: %d, %s", ok, SAID(e));
			g_clear_error(&e);
		}
		CHECK(popbox_prepare(b, yes, NULL, NULL), "then it's put aside");
		popbox_words(b, 3);
		CHECK(popbox_check(b, &m, &w, NULL, NULL), "and mail is fetched");
		all_here(a, all, "the other one is here");
		int day;
		char *t = popbox_told(b, &day);
		CHECK(t && strstr(t, "set-aside"), "and it's said: %s", t);
		g_free(t);
		popbox_close(b);
		popbox_memory_clear(&m);
		g_string_free(told, TRUE);
		g_ptr_array_free(all, TRUE);
		g_free(id);
	}
}

/* The hours go by between two visits. */
static void hours(PopMemory *m, int n)
{
	m->looked -= (gint64)n * 3601 * G_USEC_PER_SEC;
	m->hour_at -= (gint64)n * 3601 * G_USEC_PER_SEC;
	m->day_at -= (gint64)n * 3601 * G_USEC_PER_SEC;
}

/* Something that's done here while a visit is under way. */
static struct { PopBox *b; const Op *o; GArray *folders; } meanwhile;
static gboolean yes_and_do_it(gpointer u)
{
	(void)u;
	const Op *o = g_steal_pointer(&meanwhile.o);
	if (o)
		CHECK(popbox_op(meanwhile.b, o, meanwhile.folders, NULL), "done while a visit is under way");
	return TRUE;
}

/* A letter of LINES lines; with PARTS, one that says where it ends. */
static char *long_letter(const char *subject, int lines, gboolean parts)
{
	GString *s = g_string_new(NULL);
	g_string_append_printf(s, "Received: from a.example.invalid; Mon, 04 May 2026 08:00:00 +0000\r\nMessage-ID: <%s@example.invalid>\r\nSubject: %s\r\n%s\r\n", subject, subject,
			       parts ? "Content-Type: multipart/mixed;\r\n boundary=\"=_a+b?\"\r\n" : "");
	if (parts)
		g_string_append(s, "--=_a+b?\r\nContent-Type: text/plain\r\n\r\n");
	for (int i = 0; i < lines; i++)
		g_string_append_printf(s, "line %d of it\r\n", i);
	if (parts)
		g_string_append(s, "--=_a+b?--\r\n");
	return g_string_free(s, FALSE);
}

/* A message that comes shorter than the server said, though with a proper end: kept, and asked for again. */
static void t_short(void)
{
	/* (HERE: how many are, however often it's tried; FETCHED: how often the first one is, in five visits; and whether that's said) */
	static const struct { const char *how; gboolean parts; int here, fetched; gboolean said; } W[] = {
		{"short 97", FALSE, 3, 3, TRUE}, {"short 60", FALSE, 3, 3, TRUE}, {"short 30", FALSE, 3, 3, TRUE}, {"short 4", FALSE, 3, 3, TRUE}, {"short 1", FALSE, 3, 3, TRUE}, {"short 2", FALSE, 3, 3, TRUE},
		{"short 97", TRUE, 3, 3, TRUE},
		{"bare-lf;short 97", FALSE, 3, 3, TRUE}, {"extra-end;short 97", FALSE, 3, 3, TRUE}, {"short 60;no-top", FALSE, 3, 3, TRUE}, {"short 60;names-are-numbers", FALSE, 3, 3, TRUE},
		{"empty 1", FALSE, 2, 3, TRUE}, {"no-sizes;empty 1", FALSE, 2, 3, TRUE},
		{"no-sizes", FALSE, 3, 1, FALSE}, {"more -40", FALSE, 3, 1, FALSE}, {"bare-lf", FALSE, 3, 1, FALSE}, {"bare-lf;no-top", FALSE, 3, 1, FALSE}, {"lf-sizes", FALSE, 3, 1, FALSE},
		{"extra-end", FALSE, 3, 1, FALSE}, {"lf-sizes;extra-end", FALSE, 3, 1, FALSE}, {"bare-lf;lf-sizes", FALSE, 3, 1, FALSE},
		{"more 40", FALSE, 3, 3, TRUE}, {"more 40", TRUE, 3, 1, FALSE},      /* (a server that only estimates: one that says where it ends is believed) */
	};
	for (gsize i = 0; i < G_N_ELEMENTS(W); i++) {
		empty_box();
		for (int k = 1; k <= 3; k++) {
			char *u = g_strdup_printf("U%d", k), *n = g_strdup_printf("letter-%d", k), *l = long_letter(n, k == 1 ? 300 : 5, W[i].parts);
			put(k, u, l, -1);
			g_free(u);
			g_free(n);
			g_free(l);
		}
		GPtrArray *all = there();
		char *id = g_strdup_printf("short%d", (int)i), *said = NULL;
		Account *a = account(id, "pops");
		conf("%s", W[i].how);
		quiet();
		PopMemory m = {0};
		int told = 0, r = -1;
		GString *words = g_string_new(NULL);
		for (int k = 0; k < 5; k++) {
			g_clear_pointer(&said, g_free);
			r = visit(a, &m, &said);
			told += said != NULL;
			g_string_append_printf(words, "[%s] ", said ? said : "");
			CHECK(r == -1, "“%s”: visit %d: %s", W[i].how, k, words->str);
			CHECK(k || in_box(a, "INBOX") >= 2, "“%s”: the others don't wait for it: %d here after the first visit", W[i].how, in_box(a, "INBOX"));
		}
		GPtrArray *h = here(a);
		CHECK(r == -1 && (int)h->len == W[i].here, "“%s”: %d here, not %d", W[i].how, h->len, W[i].here);
		CHECK(heard("RETR 1\n") == W[i].fetched, "“%s”: fetched %d times, not %d", W[i].how, heard("RETR 1\n"), W[i].fetched);
		CHECK((told > 0) == W[i].said, "“%s”: it's said %d times", W[i].how, told);
		CHECK(strstr(W[i].how, "empty") || told <= 1, "“%s”: ...once: %d, %s", W[i].how, told, words->str);
		g_string_free(words, TRUE);
		/* the server is well again */
		if (strstr(W[i].how, "short") || strstr(W[i].how, "empty")) {
			conf("%s", strstr(W[i].how, "names-") ? "names-are-numbers" : strstr(W[i].how, "bare-lf") ? "bare-lf" : "");
			hours(&m, 1);
			visit(a, &m, NULL);
			GPtrArray *now = here(a);
			gboolean whole = strstr(W[i].how, "bare-lf") != NULL;
			for (guint k = 0; k < now->len; k++)
				whole |= g_bytes_equal(now->pdata[k], all->pdata[0]);
			CHECK(whole && now->len == 3, "“%s”: an hour later the rest of it comes (%d): %u here", W[i].how, whole, now->len);
			CHECK(!sql("SELECT COUNT(*) FROM popped WHERE part!=0 AND gone=0 AND account=(SELECT account FROM popped ORDER BY id DESC LIMIT 1)"), "...and that's known");
			g_ptr_array_free(now, TRUE);
			quiet();
			hours(&m, 30);
			visit(a, &m, NULL);
			CHECK(!heard("RETR"), "“%s”: it isn't fetched again then", W[i].how);
		}
		g_ptr_array_free(h, TRUE);
		g_ptr_array_free(all, TRUE);
		popbox_memory_clear(&m);
		g_free(said);
		g_free(id);
	}

	/* what was done with the part of it that was here stays done */
	empty_box();
	char *l = long_letter("shorten", 400, FALSE), *with = g_strconcat(l, "kererū at the end\r\n", NULL);
	put(1, "U1", with, -1);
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
	/* by now there's even less of it there, and the server takes that for all: what's here is better */
	char *less = g_strndup(with, strlen(with) / 3);
	put(1, "U1", less, -1);
	conf("%s", "");
	visit(a, &m, NULL);
	GPtrArray *h = here(a);
	CHECK(h->len == 1 && g_bytes_get_size(h->pdata[0]) > strlen(with) / 2, "a shorter one doesn't take the place of a longer one: %d bytes",
	      h->len ? (int)g_bytes_get_size(h->pdata[0]) : -1);
	CHECK(sql("SELECT part FROM popped WHERE account='shorten'") > 0 && !put_apart(a), "nor is it taken for the whole");
	g_ptr_array_free(h, TRUE);
	put(1, "U1", with, -1);
	visit(a, &m, NULL);
	all_here(a, all, "all of it, at the next visit");
	Msg *x = store_msg(ui_db, id);
	CHECK(x && x->uid == uid && x->folder == box_of(a, ROLE_JUNK) && (x->flags & (F_SEEN | F_FLAGGED)) == (F_SEEN | F_FLAGGED) && x->size == (gint64)strlen(with),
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
	popbox_memory_clear(&m);

	/* deleted here, and whatever was the matter with it: it doesn't come again. Nor if it's deleted just while the rest of it comes */
	for (int k = 0; k < 2; k++) {
		a = account(k ? "shortgone2" : "shortgone", "pops");
		conf("short 60");
		visit(a, NULL, NULL);
		g_array_index(one, guint32, 0) = uid_at(a, ROLE_INBOX, 0);
		b = popbox_open(a, ui_db);
		Op del = {.account = a->id, .kind = OP_DELETE, .folder = box_of(a, ROLE_INBOX), .uids = one, .add = TRUE};
		conf("%s", "");
		quiet();
		if (k) {
			PopBox *v = popbox_open(a, ui_db);
			PopMemory none = {0};
			const PopWatch w = {yes_and_do_it, NULL, NULL, on_arrived, NULL};
			meanwhile.b = b;
			meanwhile.o = &del;
			meanwhile.folders = folders;
			GError *e = NULL;
			popbox_check(v, &none, &w, NULL, &e);
			CHECK(!e && !meanwhile.o && heard("RETR") == 1, "the rest of it comes: %d, %s", heard("RETR"), SAID(e));
			g_clear_error(&e);
			popbox_memory_clear(&none);
			popbox_close(v);
		} else {
			CHECK(popbox_op(b, &del, folders, NULL), "deleted");
		}
		popbox_close(b);
		visit(a, NULL, NULL);
		visit(a, NULL, NULL);
		h = here(a);
		CHECK(!h->len, "deleted (%d), and here again", k);
		g_ptr_array_free(h, TRUE);
	}

	/* often at first, then once an hour, and in the end once a day, for as long as it's there */
	a = account("shortever", "pops");
	conf("short 60");
	quiet();
	int asked[60];
	for (int i = 0; i < 60; i++) {          /* (two visits in each hour) */
		visit(a, &m, NULL);
		asked[i] = heard("RETR");
		if (i % 2)
			hours(&m, 1);
	}
	CHECK(asked[2] == 3 && asked[3] == 3 && asked[5] == 4 && asked[18] == 10 && asked[30] == 10 && asked[59] == 11,
	      "a message that never comes whole is asked for %d times in 3 visits, %d in 3 hours, %d in 15, %d in 30", asked[2], asked[5], asked[30], asked[59]);
	popbox_memory_clear(&m);
	g_ptr_array_free(all, TRUE);

	/* Mail is killed at any moment: 0: while the whole one takes the place of the short one (a copy is in the mailbox all the time).
	 * 1: while the short one comes. 2, 3: when a file has been found that's only a part of it, and it comes short again, or whole */
	int deaths = 0;
	for (int how = 0; how < 4; how++)
		for (int at = 1; at < 4000 && fails < 20; at += 2, deaths++) {
			char *name = g_strdup_printf("shortkill%d-%d", how, at), *what = g_strdup_printf("%d, killed at call %d", how, at);
			a = account(name, "pops");
			char *file = path_of(a, how ? 700 : 1);
			conf("short 60");
			if (!how) {
				visit(a, NULL, NULL);
				g_free(file);
				file = path_of(a, uid_at(a, ROLE_INBOX, 0));
			} else if (how > 1) {
				b = popbox_open(a, ui_db);
				popbox_prepare(b, yes, NULL, NULL);
				char *part = g_strndup(with, strlen(with) * 6 / 10), *as_sent = g_strconcat(part, g_str_has_suffix(part, "\r\n") ? "" : "\r\n", NULL);
				g_file_set_contents(file, as_sent, -1, NULL);
				popbox_prepare(b, yes, NULL, NULL);
				popbox_close(b);
				g_free(part);
				g_free(as_sent);
			}
			conf("%s", how == 1 || how == 2 ? "short 60" : "");
			store_close(ui_db);
			fflush(stdout);
			pid_t pid = fork();
			if (!pid) {
				ui_db = store_open();
				faults(0, FALSE, NULL, NULL);
				fault.die_at = at;
				visit(a, NULL, NULL);
				_exit(0);
			}
			int st = 0;
			waitpid(pid, &st, 0);
			ui_db = store_open();
			CHECK(how == 1 || g_file_test(file, G_FILE_TEST_IS_REGULAR), "%s: the message isn't where it was", what);
			conf("%s", "");
			all = there();
			for (int w = 0; visit(a, NULL, NULL) == MAIL_ERR_BUSY && w < 100; w++)
				g_usleep(20000);
			all_here(a, all, what);
			/* (killed just after that: the same file has two names there) */
			CHECK((how == 1 && !put_apart(a)) || put_apart(a) == 1 || put_apart(a) == 2, "%s: what was here before is kept a while: %d", what, put_apart(a));
			g_ptr_array_free(all, TRUE);
			g_free(what);
			popbox_put_away(a->id, a->id);
			store_forget_account(ui_db, a->id);
			secret_forget(a->id);
			g_ptr_array_remove(accounts, a);
			account_free(a);
			g_free(file);
			g_free(name);
			if (WIFEXITED(st) && !WEXITSTATUS(st))
				break;
		}
	printf("     killed %d times\n", deaths);

	/* where many come a little short, it's how the server counts; a few among many aren't */
	for (int k = 0; k < 2; k++) {
		empty_box();
		for (int i = 1; i <= (k ? 80 : 20); i++) {
			char *n = g_strdup_printf("L%d", i);
			letter(i, n, n);
			g_free(n);
		}
		a = account(k ? "shortfew" : "shortish", "pops");
		char *said = NULL, *q = g_strdup_printf("UPDATE popped SET part=1 WHERE account='%s' AND id%%7=0", a->id);
		conf("%s", k ? "" : "more 7");
		visit(a, &m, &said);
		CHECK(!said, "how a server counts isn't worth a word: %s", said);
		if (k)
			sql(q);                 /* (11 or 12 of 80) */
		m.settled = FALSE;
		quiet();
		visit(a, &m, NULL);
		CHECK(k ? heard("RETR") > 10 : !heard("RETR"), "%s that are a little shorter than they should be: %d fetched again", k ? "12 of 80" : "20", heard("RETR"));
		popbox_memory_clear(&m);
		g_free(said);
		g_free(q);
	}
	/* ...or so it seems: one is asked for each day, and when that comes whole, the others are too */
	a = account("shortall", "pops");
	all = there();
	conf("short-all 90");
	for (int i = 0; i < 50; i++) {
		if (i == 1)
			quiet();
		visit(a, &m, NULL);
		hours(&m, 1);
	}
	CHECK(heard("RETR") <= 3, "80 that all come short: %d fetched again in two days", heard("RETR"));
	conf("%s", "");
	hours(&m, 25);
	visit(a, &m, NULL);
	visit(a, &m, NULL);
	all_here(a, all, "they came short, and the server is well again");
	quiet();
	hours(&m, 25);
	visit(a, &m, NULL);
	CHECK(!heard("RETR"), "and then they're all known to be whole: %d", heard("RETR"));
	popbox_memory_clear(&m);
	g_ptr_array_free(all, TRUE);
	/* Mail doesn't forget that about the server when it ends; but it does in a month (what its messages say may be only an estimate by then) */
	for (int k = 0; k < 2; k++) {
		for (int i = 1; i <= 80; i++) {
			char *n = g_strdup_printf("M%d-%d", k, i);
			letter(200 + 100 * k + i, n, n);
			g_free(n);
		}
		if (k)
			sql("UPDATE popboxes SET days=days+31 WHERE account='shortall'");
		conf("short-all 90");
		visit(a, NULL, NULL);
		quiet();
		conf("%s", "");
		visit(a, NULL, NULL);
		CHECK(k ? heard("RETR") == 1 : heard("RETR") == 80, "%s: %d are asked for again", k ? "a month later" : "Mail's next start", heard("RETR"));
	}
	/* lengths that are all too long, and then the right one for a single message, whose file may be missing: that it's the same as before,
	 * or that there's nothing to compare it with, doesn't show that the server had cut anything */
	for (int k = 0; k < 2; k++) {
		empty_box();
		for (int i = 1; i <= 60; i++) {
			char *n = g_strdup_printf("E%d", i);
			letter(i, n, n);
			g_free(n);
		}
		char *id = g_strdup_printf("exact%d", k), *q = g_strdup_printf("SELECT cuts FROM popboxes WHERE account='%s'", id);
		a = account(id, "pops");
		all = there();
		conf("more 40");
		visit(a, &m, NULL);
		char *f = path_of(a, uid_at(a, ROLE_INBOX, 6));
		if (k)
			g_unlink(f);
		g_free(f);
		quiet();
		conf("more 40;exact E7");
		for (int i = 0; i < 30; i++) {
			visit(a, &m, NULL);
			hours(&m, 1);
		}
		CHECK(heard("RETR") && heard("RETR") <= 4 + k, "one right length among 60%s: %d fetched again in 30 hours", k ? ", and its file is missing" : "", heard("RETR"));
		CHECK(!sql(q), "...and the server isn't taken for one that cuts");
		all_here(a, all, "one right length among 60");
		popbox_memory_clear(&m);
		g_ptr_array_free(all, TRUE);
		g_free(id);
		g_free(q);
	}
	/* a lot is missing, of all of them: that isn't how anybody counts, and it's said, once */
	static const int LINES[] = {1200, 60, 1200, 2500};
	for (int k = 0; k < 4; k++) {
		empty_box();
		for (int i = 1; i <= 20; i++) {
			char *n = g_strdup_printf("N%d", i), *l = long_letter(n, LINES[k], FALSE);
			put(i, n, l, -1);
			g_free(l);
			g_free(n);
		}
		char *id = g_strdup_printf("much%d", k), *said = NULL;
		a = account(id, "pops");
		conf("short-all %d", k > 1 ? 80 : 60);          /* (1: 400 bytes of each; 2, 3: a fifth, 3 KB and 8 KB) */
		visit(a, &m, &said);
		CHECK((said != NULL) == !k, "“%s”: %s", id, said);
		g_clear_pointer(&said, g_free);
		visit(a, &m, &said);
		CHECK(!said, "“%s”, again: %s", id, said);
		popbox_memory_clear(&m);
		g_free(said);
		g_free(id);
	}
	g_array_unref(one);
	g_array_unref(folders);
	g_array_unref(ids);
	g_free(l);
	g_free(less);
	g_free(with);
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

/* The store is lost: what's here is known by its files only. */
static void lose_store(void)
{
	static const char *const NAMES[] = {"cache.db", "cache.db-wal", "cache.db-shm"};
	store_close(ui_db);
	for (gsize i = 0; i < G_N_ELEMENTS(NAMES); i++) {
		char *f = g_build_filename(dir_data(), NAMES[i], NULL);
		g_unlink(f);
		g_free(f);
	}
	ui_db = store_open();
}

static gint64 length_of(Account *a, guint32 uid)
{
	struct stat st;
	char *f = path_of(a, uid);
	gint64 n = stat(f, &st) == 0 ? (gint64)st.st_size : -1;
	g_free(f);
	return n;
}

/* One byte in the text of a message is another one now. */
static void damage_file(Account *a, guint32 uid)
{
	char *f = path_of(a, uid), *d = NULL;
	gsize n = 0;
	g_file_get_contents(f, &d, &n, NULL);
	d[n - 5] ^= 1;
	g_file_set_contents(f, d, (gssize)n, NULL);
	g_free(d);
	g_free(f);
}

/* What's here of a message, and what comes: the better one stays, and nobody takes a part or a damaged one for the message. */
static void t_found(void)
{
	/* the store is lost, and the server isn't well at once */
	static const struct { const char *first, *then; gboolean damaged; int apart; } W[] = {
		{"", "", FALSE, 0}, {"", "", TRUE, 1}, {"no-top", "no-top", TRUE, 1}, {"", "short 60", FALSE, 0}, {"", "short 60", TRUE, 1},
		{"short 60", "", FALSE, 1}, {"short 60", "short 60", FALSE, 1}, {"short 60", "short 30", FALSE, 1}, {"short 60", "short 70", FALSE, 2},
		{"short 60;no-top", "short 30;no-top", FALSE, 1},
	};
	for (gsize i = 0; i < G_N_ELEMENTS(W); i++) {
		few(3);
		char *l = long_letter("found", 300, FALSE), *id = g_strdup_printf("found%d", (int)i), *what = g_strdup_printf("“%s”, then “%s”%s", W[i].first, W[i].then, W[i].damaged ? ", damaged" : "");
		put(1, "U1", l, -1);
		GPtrArray *all = there();
		Account *a = account(id, "pops");
		conf("%s", W[i].first);
		visit(a, NULL, NULL);
		guint32 uid = uid_at(a, ROLE_INBOX, 0);
		gint64 was = length_of(a, uid);
		if (W[i].damaged)
			damage_file(a, uid);
		lose_store();
		conf("%s", W[i].then);
		visit(a, NULL, NULL);
		visit(a, NULL, NULL);
		CHECK(length_of(a, uid) >= was, "%s: %d bytes were here, now %d", what, (int)was, (int)length_of(a, uid));
		char *q = g_strdup_printf("SELECT part FROM popped WHERE account='%s' AND uid=%u", id, uid);
		CHECK((sql(q) > 0) == (strstr(W[i].then, "short") != NULL), "%s: is it known that this may not be all? %d", what, (int)sql(q));
		conf("%s", "");
		visit(a, NULL, NULL);
		all_here(a, all, what);
		CHECK(!sql(q), "%s: and that's known", what);
		int apart = 0;
		char *d = g_build_filename(dir_data(), "local", id, "found-again", NULL);
		GDir *dir = g_dir_open(d, 0, NULL);
		while (dir && g_dir_read_name(dir))
			apart++;
		if (dir)
			g_dir_close(dir);
		CHECK(apart == W[i].apart, "%s: %d copies put aside, not %d", what, apart, W[i].apart);
		quiet();
		visit(a, NULL, NULL);
		CHECK(!heard("RETR"), "%s: it's fetched again", what);
		g_ptr_array_free(all, TRUE);
		g_free(l);
		g_free(id);
		g_free(what);
		g_free(q);
		g_free(d);
	}

	/* a damaged one, and Mail is killed while the good one takes its place */
	int deaths = 0;
	for (int at = 1; at < 4000 && fails < 20; at += 3, deaths++) {
		few(2);
		GPtrArray *all = there();
		char *id = g_strdup_printf("foundkill%d", at), *what = g_strdup_printf("a damaged one, and killed at call %d", at);
		Account *a = account(id, "pops");
		visit(a, NULL, NULL);
		damage_file(a, uid_at(a, ROLE_INBOX, 0));
		lose_store();
		store_close(ui_db);
		fflush(stdout);
		pid_t pid = fork();
		if (!pid) {
			ui_db = store_open();
			faults(0, FALSE, NULL, NULL);
			fault.die_at = at;
			visit(a, NULL, NULL);
			_exit(0);
		}
		int st = 0;
		waitpid(pid, &st, 0);
		ui_db = store_open();
		visit(a, NULL, NULL);
		all_here(a, all, what);
		g_ptr_array_free(all, TRUE);
		g_free(id);
		g_free(what);
		if (WIFEXITED(st) && !WEXITSTATUS(st))
			break;
	}
	printf("     killed %d times\n", deaths);

	/* its file couldn't be read, or how long it is can't be told, and now it can; meanwhile the server sends even less of it */
	for (int at = -1; at < 200; at++) {
		few(3);
		char *l = long_letter("backagain", 300, FALSE), *id = g_strdup_printf("backagain%d", at);
		put(1, "U1", l, -1);
		GPtrArray *all = there();
		Account *a = account(id, "pops");
		conf("%s", at ? "short 60" : "");
		visit(a, NULL, NULL);
		guint32 uid = uid_at(a, ROLE_INBOX, 0);
		gint64 was = length_of(a, uid);
		char *lost = g_strdup_printf("UPDATE popped SET lost=1 WHERE account='%s' AND uid=%u", id, uid), *q = g_strdup_printf("SELECT lost*100+part FROM popped WHERE account='%s' AND uid=%u", id, uid);
		if (at < 1)
			sql(lost);
		conf("short 30");
		if (at > 0)
			faults(at, FALSE, "lstat", NULL);
		visit(a, NULL, NULL);
		const gboolean last = at > 0 && no_faults() < at;
		CHECK(length_of(a, uid) == was, "%d bytes were here, now %d (%d)", (int)was, (int)length_of(a, uid), at);
		if (at < 1)
			CHECK(sql(q) == (at ? 2 : 1), "it isn't lost any more, but may not be all: %d", (int)sql(q));
		conf("%s", "");
		visit(a, NULL, NULL);
		visit(a, NULL, NULL);
		all_here(a, all, "then all of it comes");
		CHECK(!sql(q), "and that's known: %d", (int)sql(q));
		g_ptr_array_free(all, TRUE);
		g_free(l);
		g_free(id);
		g_free(lost);
		g_free(q);
		if (last)
			break;
	}

	/* one that Mail can't read, and has put aside: it stays there, though the server sends a part of it now */
	empty_box();
	char *l = long_letter("aside", 300, FALSE);
	put(1, "U1", l, -1);
	Account *a = account("foundaside", "pops");
	conf("short 60");
	visit(a, NULL, NULL);
	guint32 uid = uid_at(a, ROLE_INBOX, 0);
	char *from = path_of(a, uid), *d = g_build_filename(dir_data(), "local", "foundaside", "set-aside", NULL), *to = g_strdup_printf("%s/%u.eml", d, uid);
	g_mkdir(d, 0700);
	CHECK(g_rename(from, to) == 0, "put aside");
	lose_store();
	for (int i = 0; i < 3; i++) {
		quiet();
		visit(a, NULL, NULL);
		CHECK(!in_box(a, "INBOX") && sql("SELECT part FROM popped WHERE account='foundaside'") == -2, "visit %d: %d in the list, %d", i, in_box(a, "INBOX"),
		      (int)sql("SELECT part FROM popped WHERE account='foundaside'"));
	}
	CHECK(!heard("RETR"), "and it isn't fetched again");

	/* the server had only the beginning of a letter, and said so; later it has all of it; then less again */
	for (int k = 0; k < 2; k++) {
		char *less = g_strndup(l, strlen(l) / 3), *id = g_strdup_printf("later%d", k);
		put(1, "U1", less, -1);
		conf("%s", k ? "no-top" : "");
		a = account(id, "pops");
		visit(a, NULL, NULL);
		uid = uid_at(a, ROLE_INBOX, 0);
		put(1, "U1", l, -1);
		GPtrArray *all = there();
		visit(a, NULL, NULL);
		all_here(a, all, "all of it, once, in the place of the beginning");
		CHECK(uid_at(a, ROLE_INBOX, 0) == uid && put_apart(a) == 1, "it's the same message, and the beginning is kept a while: %d", put_apart(a));
		put(1, "U1", less, -1);
		visit(a, NULL, NULL);
		all_here(a, all, "the beginning doesn't take its place");
		/* deleted here: it doesn't come back because it's longer */
		PopBox *b = popbox_open(a, ui_db);
		GArray *one = just(uid), *folders = g_array_new(FALSE, FALSE, sizeof(gint64));
		Op o = {.account = a->id, .kind = OP_DELETE, .folder = box_of(a, ROLE_INBOX), .uids = one, .add = TRUE};
		popbox_op(b, &o, folders, NULL);
		popbox_close(b);
		char *longer = g_strconcat(l, "and one more line\r\n", NULL);
		put(1, "U1", longer, -1);
		visit(a, NULL, NULL);
		visit(a, NULL, NULL);
		CHECK(!in_box(a, "INBOX"), "deleted, and here again");
		g_free(longer);
		g_array_unref(one);
		g_array_unref(folders);
		g_ptr_array_free(all, TRUE);
		g_free(less);
		g_free(id);
	}
	g_free(l);
	g_free(d);
	g_free(from);
	g_free(to);
}

#define DAYS(n) ((gint64)(n) * 86400)
/* What was put aside is kept for 30 days on which the server was seen, however the Mac's clock jumps. */
static void t_clock(void)
{
	few(1);
	set_back(NULL, "");
	Account *a = account("clock", "pops");
	PopMemory m = {0};
	visit(a, &m, NULL);
	char *f = g_strdup_printf("%s/local/clock/%u.eml", dir_data(), 700), *one = path_of(a, uid_at(a, ROLE_INBOX, 0)), *text = NULL;
	g_file_get_contents(one, &text, NULL, NULL);
	g_file_set_contents(f, text, -1, NULL);
	PopBox *b = popbox_open(a, ui_db);
	popbox_prepare(b, yes, NULL, NULL);
	popbox_close(b);
	CHECK(put_apart(a) == 1, "a second copy is put aside");
	static const int JUMP[] = {400, 0, 4000, -300, 0};
	for (gsize i = 0; i < G_N_ELEMENTS(JUMP); i++) {
		fault.ahead = DAYS(JUMP[i]);
		visit(a, &m, NULL);
	}
	fault.ahead = -(gint64)time(NULL) + 1000;       /* (not set at all) */
	visit(a, &m, NULL);
	fault.ahead = 0;
	visit(a, &m, NULL);
	CHECK(put_apart(a) == 1, "a clock that jumps by years: it's still there");
	int days = 0;
	for (int d = 1; d <= 40; d++) {
		fault.ahead = DAYS(d) + d * 10;
		visit(a, &m, NULL);
		days += put_apart(a);
	}
	CHECK(days >= 24 && days <= 31, "it's kept for %d days more, and then it's gone", days);
	fault.ahead = 0;
	GPtrArray *all = there();
	all_here(a, all, "the message itself is there");
	g_ptr_array_free(all, TRUE);
	popbox_memory_clear(&m);
	g_free(f);
	g_free(one);
	g_free(text);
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
	quiet();
	fault.file = leaf;
	PopBox *b = popbox_open(a, ui_db);
	int day;
	CHECK(popbox_prepare(b, yes, NULL, NULL) && !popbox_told(b, &day), "nothing is put aside");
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
	for (int i = 0; i < 100 && sql("SELECT COUNT(*) FROM popped WHERE lost!=0"); i++) {
		sync_get_mail(a);
		g_usleep(100000);
	}
	sync_stop(a);
	g_usleep(400000);
	CHECK(heard("RETR") > 0, "it's fetched again");
	all_here(a, all, "all are here");
	g_ptr_array_free(all, TRUE);
	g_free(q);
	g_free(leaf);
	g_free(words);
}

/* The store can't be opened for a while (no memory, too many files): Mail doesn't work on an empty one instead, and fetches nothing
 * into it. An IMAP account's worker neither. */
static void t_away(void)
{
	few(3);
	set_back(NULL, "");
	Account *a = account("away", "pops"), *i = account("awayimap", "imaps");
	i->pop = FALSE;
	i->imap_sec = SEC_TLS;
	visit(a, NULL, NULL);
	GPtrArray *all = there();
	quiet();
	fault.no_store = -1;
	sqlite3 *good = ui_db;
	ui_db = store_open();
	CHECK(!store_on_disk(ui_db) && store_on_disk(good), "an empty one in memory");
	char *say = NULL;
	CHECK(visit(a, NULL, &say) == MAIL_ERR_DISK && say, "a visit with that: %s", say);
	store_close(ui_db);
	ui_db = good;
	sync_start(a);
	sync_start(i);
	Event *e = wait_for(EV_ERROR, 10);
	CHECK(e && e->code == MAIL_ERR_DISK && strstr(e->text, "try again"), "it's said: %s", e ? e->text : "no");
	event_free(e);
	letter(4, "U4", "meanwhile");
	sync_get_mail(a);
	g_usleep(6500000);
	/* (IMAP's other half, which only waits for news, has no need of the store) */
	CHECK(!heard("CONNECT") && !heard("IMAP LIST"), "nobody fetches anything meanwhile: %d, %d", heard("CONNECT"), heard("IMAP LIST"));
	fault.no_store = 0;
	e = wait_for(EV_ONLINE, 20);
	CHECK(e, "then it can be opened, and Mail goes on");
	event_free(e);
	for (int k = 0; k < 200 && !(heard("IMAP LIST") && heard("QUIT")); k++)
		g_usleep(50000);
	CHECK(heard("IMAP LIST") && heard("RETR") == 1, "only what's new is fetched: %d", heard("RETR"));
	sync_stop(a);
	sync_stop(i);
	g_usleep(400000);
	GPtrArray *now = there();
	all_here(a, now, "all are here, once");
	/* ...and one that's stopped while it waits, ends */
	fault.no_store = -1;
	sync_start(a);
	g_usleep(300000);
	sync_stop(a);
	g_usleep(700000);
	char *d = g_build_filename(dir_data(), "local", "away", NULL);
	int fd = open(d, O_RDONLY | O_DIRECTORY);
	CHECK(fd >= 0 && flock(fd, LOCK_EX | LOCK_NB) == 0, "it has let go of the account");
	close(fd);
	fault.no_store = 0;
	g_free(d);

	/* it lasts: then it's tried less often, and what's the matter is said, and with which file */
	fault.no_store = -1;
	good = ui_db;
	ui_db = store_open();
	while (g_main_context_iteration(NULL, FALSE))   /* (what the one before said) */
		;
	while ((e = g_async_queue_try_pop(events)))
		event_free(e);
	char *first = store_away();
	CHECK(!strstr(first, "cache.db") && store_again() == 5, "at first: %s Again in %d s", first, store_again());
	sync_start(a);
	e = wait_for(EV_ERROR, 10);
	CHECK(e && !strcmp(e->text, first), "an account says the same: %s", e ? e->text : "nothing");
	event_free(e);
	fault.later = 61 * G_USEC_PER_SEC;
	d = store_away();
	CHECK(strstr(d, "/mail/cache.db (") && store_again() == 60, "after a minute: %s Again in %d s", d, store_again());
	e = wait_for(EV_ERROR, 10);
	CHECK(e && !strcmp(e->text, d), "an account says that, too: %s", e ? e->text : "nothing");
	event_free(e);
	sync_stop(a);
	fault.no_store = 0;
	store_close(ui_db);
	ui_db = store_open();
	CHECK(store_on_disk(ui_db) && store_again() == 5, "it can be opened, and the next time it can't is another time");
	/* once now and once in an hour is no hour of it; but once a minute, as it's tried then, is */
	static const struct { int after; gboolean lasts; } TRIES[] = {{0, FALSE}, {3600, FALSE}, {3630, FALSE}, {3661, TRUE}, {3722, TRUE}, {3783, TRUE}, {7200, FALSE}};
	fault.no_store = -1;
	for (gsize k = 0; k < G_N_ELEMENTS(TRIES); k++) {
		fault.later = (gint64)(100 + TRIES[k].after) * G_USEC_PER_SEC;
		store_close(store_open());
		char *t = store_away();
		CHECK((strstr(t, "cache.db") != NULL) == TRIES[k].lasts && store_again() == (TRIES[k].lasts ? 60 : 5), "%d s after the first time: %s", TRIES[k].after, t);
		g_free(t);
	}
	fault.no_store = 0;
	store_close(store_open());
	store_close(good);
	g_usleep(300000);
	fault.later = 0;
	g_free(first);
	g_ptr_array_free(all, TRUE);
	g_ptr_array_free(now, TRUE);
	g_free(say);
	g_free(d);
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
	for (int round = 0; round < 2; round++) {               /* 1: ...and the store is damaged */
		few(6);
		letter(7, "U7", "tawa");
		letter(8, "U8", "karaka");
		conf("pipelining;short 60");            /* (the first of them comes whole only later) */
		if (!ui_db)
			ui_db = store_open();
		char *id = g_strdup_printf("faults%d", round);
		Account *a = account(id, "pops");
		visit(a, NULL, NULL);
		conf("pipelining");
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
		if (!round)             /* (the damaged one forgets what was waiting, so none is to be deleted for good there) */
			sync_delete(a, inbox, z, TRUE), store_set_gone(ui_db, inbox, (guint32 *)z->data, 1, TRUE);
		sync_set_flags(a, inbox, t, TRUE, F_FLAGGED);
		sync_save_draft(a, key, m2);
		/* a file that the store hasn't heard of, and one that's here twice */
		char *mine = g_build_filename(data, "local", id, NULL), *f1 = g_strdup_printf("%s/901.eml", mine), *f2 = g_strdup_printf("%s/902.eml", mine);
		char *f0 = g_strdup_printf("%s/%u.eml", mine, g_array_index(u, guint32, 6)), *s;
		gsize n;
		g_file_get_contents(f0, &s, &n, NULL);
		g_file_set_contents(f2, s, (gssize)n, NULL);
		g_free(s);
		g_file_set_contents(f1, "Received: from here; Mon, 04 May 2026 08:00:00 +0000\r\nFrom: Kea <kea@example.invalid>\r\nSubject: a stray\r\n\r\nDear Tui\r\n", -1, NULL);
		/* and new mail */
		letter(9, "U9", "miro two");
		letter(10, "U10", "matai two");
		char *mark = g_build_filename(data, "cache.db.check", NULL);
		if (round) {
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
		a_day(a, round);
		int calls = no_faults();
		for (int i = 0; i < 2; i++)
			a_day(a, TRUE);
		ui_db = store_open();
		char *want = state(a);
		GPtrArray *h = here(a);
		CHECK(h->len == (round ? 12u : 11u), "%u here, as it should be", h->len);
		g_ptr_array_free(h, TRUE);
		store_close(ui_db);
		printf("     %s: %d calls\n%s", round ? "a damaged store" : "a good store", calls, g_getenv("SHOW") ? want : "");
		int runs = 0;
		for (int ever = 0; ever < 2; ever++)
			for (int at = 1; at <= calls && fails < 30; at += ever ? 7 * step : step, runs++) {
				AS_IT_WAS;
				faults(at, ever, NULL, NULL);
				a_day(a, round);
				no_faults();
				char *what = g_strdup(fault.what);
				a_day(a, TRUE);
				a_day(a, TRUE);
				a_day(a, TRUE);
				ui_db = store_open();
				char *got = state(a);
				char *odd = unlike(got, want, round);
				CHECK(!odd, "%d, %s %d (%s):%s", round, ever ? "nothing worked from call" : "one call failed, number", at, what, odd);
				/* (the file that's here twice, and what had come of the first one; and there may be a draft that the store didn't take at once) */
				CHECK(put_apart(a) >= 2 && put_apart(a) <= 4, "%d are put apart after %s", put_apart(a), what);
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

/* Run until it's killed (mail-pop3.sh does), or everything has been fetched; then "finished". */
static void t_run(void)
{
	Account *a = account("run", "pops");
	for (int i = 0; i < 50; i++) {
		int r = visit(a, NULL, NULL);
		if (r == -1 && sql("SELECT COUNT(*) FROM popped WHERE gone=0") >= left_there())
			break;
	}
	printf("finished\n");
}

/* ...and afterwards. */
static void t_ran(void)
{
	Account *a = account("run", "pops");
	GPtrArray *all = there();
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
			CHECK(account_try_in(a, PASSWORD, FALSE, &e), "...and signed in: %s", SAID(e));
			g_clear_error(&e);
			CHECK(!account_try_in(a, "wrong", FALSE, &e) && CODE(e) == MAIL_ERR_AUTH, "...a wrong password: %s", SAID(e));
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
		quiet();
		account_try_in(a, PASSWORD, FALSE, &e);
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
		if (!old || !I[k].at143) {
			account_try_in(a, PASSWORD, FALSE, &e);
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
	CHECK(!account_try_in(known, PASSWORD, FALSE, &ke) && CODE(ke) == MAIL_ERR_NET && !known->pop, "a provider that has IMAP: %d %s", CODE(ke), SAID(ke));
	g_clear_error(&ke);
	account_free(known);
	memset(fault.ports, 0, sizeof fault.ports);
	conf("%s", "");
	/* one that can't say what's new: that's found when the account is set up. But an empty mailbox's list may be refused */
	Account *a = account("setup", "pops");
	GError *e = NULL;
	conf("no-uidl");
	CHECK(!account_try_in(a, PASSWORD, FALSE, &e) && CODE(e) == MAIL_ERR_NO_UIDL && strstr(SAID(e), "which messages are new"), "a server without UIDL: %s", SAID(e));
	g_clear_error(&e);
	empty_box();
	CHECK(account_try_in(a, PASSWORD, FALSE, &e), "...and an empty mailbox: %s", SAID(e));
	g_clear_error(&e);
	/* and the kind of each is kept */
	g_free(a->id);
	a->id = NULL;
	accounts_save();
	Account *b = account("setup2", "pop");
	b->pop = FALSE;
	accounts_save();
	g_ptr_array_set_size(accounts, 0);
	accounts_load();
	a = accounts->pdata[0];
	b = accounts->pdata[1];
	CHECK(accounts->len == 2 && a->pop && !b->pop, "the settings are kept");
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
	else if (!strcmp(what, "reads")) t_reads();
	else if (!strcmp(what, "away")) t_away();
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
	else if (!strcmp(what, "found")) t_found();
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
	quiet();
	CHECK(!removed, "the server was told to remove a message: %d times", removed);
	printf("%s: %d passed, %d failed\n", what, passes, fails);
	return fails ? 1 : 0;
}
