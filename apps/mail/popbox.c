/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A POP3 account's mail. The server is only where messages arrive; they live on this Mac, so they're kept with more care than
 * the store's copies of what an IMAP server has:
 *
 *   ~/.local/share/g4linux/mail/local/ACCOUNT/NUMBER.eml    each message as it came, a file of its own that's never changed.
 *                                Its number is its UID in the store, and stays the same whatever mailbox it's moved to.
 *   the store (cache.db)         which mailbox a message is in, its flags, what the list shows; and in the table "popped" what
 *                                has been fetched from the server
 *   ~/.cache/g4linux/mail/words.db    each message's words, to search. It can be made again from the files.
 *
 * Backups copies the first two with the rest of the home folder, not the cache.
 *
 * Fetching. A message is written to NUMBER.part, and when all of it has come, to the disk, then given its name, then written
 * in the store: only after that may the server be told anything. A connection cut at any byte leaves only a .part, which
 * nobody looks at and which is removed; one cut later leaves a file the store doesn't know, which is taken in when Mail starts
 * (popbox_prepare), and isn't kept twice when the server offers it again.
 *
 * Fetched before, or not? By the server's own name for each message (UIDL). That's believed as long as the message is as big
 * as it was and has been in every list since. Otherwise (a name used again for another message, a mailbox that was gone and is
 * back, a server that has given all its messages new names) the message itself is compared, its headers first where TOP will
 * do, so nothing is fetched into the mailbox twice and nothing new is taken for old. Where a name turns up at another of our
 * messages, none of that server's names is believed any more; and nothing is removed there on the strength of its name alone.
 *
 * Removing from the server (never by itself: only as the account's settings say). DELE is only a wish until the server has
 * answered QUIT, and if that answer is lost there's no telling. So what it was told is written down first, and the next visit's
 * list says how it went: a message that's gone is gone, one that's still there is looked at again (it may be another with the
 * same name) and the server told once more. No message is removed that isn't in a file here, or was deleted here by hand.
 *
 * The file goes before the store forgets it when a message is deleted for good; what's to be done stays written down (store.c's
 * ops) until both have happened. */
#include "mail.h"
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <glib/gstdio.h>
#include <openssl/evp.h>
#include "g4tr.h"

#define BATCH 25                        /* messages saved in one go, */
#define BATCH_BYTES (4 << 20)           /* or so many bytes, */
#define BATCH_US (3 * G_USEC_PER_SEC)   /* or after so long: whichever comes first */
#define DAY 86400
#define REMEMBER (90 * DAY)             /* what's no longer on the server is remembered so long, in case it comes back */
#define REMOVE_MOST 250                 /* so many are removed there before a QUIT: a line that breaks undoes no more */
#define TELL_MOST 10                    /* a server that keeps what it was told to remove is told so often */
#define TROUBLE_MOST 3                  /* a message that can't be fetched is tried so often, until something else changes there */
#define LOOK_AGAIN ((gint64)3600 * G_USEC_PER_SEC)   /* the whole list, even if nothing seems to have changed */
#define WORDS_MOST (128 << 10)
#define NO_CLOCK 1735689600             /* (2025: a clock that says less hasn't been set) */

struct PopBox {
	Account *a;             /* (the caller's) */
	sqlite3 *db, *words;
	gboolean no_words;
	GArray *unread;         /* guint32: messages whose words aren't in yet, the newest last; NULL: not looked at */
};

/* An account that's started anew (other settings, say) has two visitors for a moment: the old one may be held up by the server.
 * One at a time puts files in the store, and one that has been stopped doesn't. */
static GMutex taking;

/* ---- Files ---- */

static char *box_dir(const char *acct)
{
	char *id = g_strcanon(g_strdup(acct ? acct : ""), G_CSET_A_2_Z G_CSET_a_2_z G_CSET_DIGITS "-", '_');
	char *d = g_build_filename(dir_data(), "local", *id ? id : "_", NULL);
	g_free(id);
	return d;
}

static char *file_of(const char *acct, guint32 uid, gboolean part)
{
	char *d = box_dir(acct), *f = g_strdup_printf("%s/%u.%s", d, uid, part ? "part" : "eml");
	g_free(d);
	return f;
}

/* Does this account have mail here? */
gboolean popbox_has(const char *acct)
{
	char *d = box_dir(acct);
	gboolean yes = g_file_test(d, G_FILE_TEST_IS_DIR);
	g_free(d);
	return yes;
}

/* The ids of all that have. */
GHashTable *popbox_accounts(void)
{
	GHashTable *t = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	char *d = g_build_filename(dir_data(), "local", NULL);
	GDir *dir = g_dir_open(d, 0, NULL);
	for (const char *n; dir && (n = g_dir_read_name(dir));)
		g_hash_table_add(t, g_strdup(n));
	if (dir)
		g_dir_close(dir);
	g_free(d);
	return t;
}

GBytes *popbox_read(const char *acct, guint32 uid)
{
	char *f = file_of(acct, uid, FALSE);
	GMappedFile *m = g_mapped_file_new(f, FALSE, NULL);
	GBytes *b = m ? g_mapped_file_get_bytes(m) : NULL;
	if (m)
		g_mapped_file_unref(m);
	g_free(f);
	return b;
}

static gboolean have_file(const char *acct, guint32 uid)
{
	char *f = file_of(acct, uid, FALSE);
	gboolean yes = g_file_test(f, G_FILE_TEST_IS_REGULAR);
	g_free(f);
	return yes;
}

/* TRUE once there's no such file. */
static gboolean remove_file(const char *acct, guint32 uid, gboolean part)
{
	char *f = file_of(acct, uid, part);
	gboolean ok = unlink(f) == 0 || errno == ENOENT;
	g_free(f);
	return ok;
}

/* The files' names, on the disk. */
static gboolean sync_names(const char *acct)
{
	char *d = box_dir(acct);
	int fd = open(d, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	gboolean ok = fd >= 0 && fsync(fd) == 0;
	if (fd >= 0)
		close(fd);
	g_free(d);
	return ok;
}

static gboolean name_file(const char *acct, guint32 part, guint32 uid)
{
	char *from = file_of(acct, part, TRUE), *to = file_of(acct, uid, FALSE);
	gboolean ok = rename(from, to) == 0;
	g_free(from);
	g_free(to);
	return ok;
}

static int new_file(const char *acct, guint32 uid)
{
	char *f = file_of(acct, uid, TRUE);
	int fd = open(f, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
	g_free(f);
	return fd;
}

static gboolean write_all(int fd, const char *d, gsize n)
{
	while (n > 0) {
		ssize_t r = write(fd, d, n);
		if (r < 0 && errno == EINTR)
			continue;
		if (r <= 0)
			return FALSE;
		d += r;
		n -= (gsize)r;
	}
	return TRUE;
}

static gboolean disk_error(GError **err)
{
	if (err && !*err)
		g_set_error(err, MAIL_ERROR, MAIL_ERR_DISK, _("Mail couldn’t save a message. The disk may be full."));
	return FALSE;
}

/* ---- What a message is known by ---- */

#define ID_LEN 41
/* Its headers (as TOP gives them), and those with all the rest. Of the headers only the lines that its writer and the servers on
 * its way have given it, however they end: some servers, and what looks for viruses before them, put others in while they send
 * it, and not the same each time. (Where it has none of those that tell messages apart, every line counts.) */
static gboolean line_is(const char *d, gsize len, const char *const *names, gsize n)
{
	for (gsize k = 0; k < n; k++)
		if (len >= strlen(names[k]) && !g_ascii_strncasecmp(d, names[k], strlen(names[k])))
			return TRUE;
	return FALSE;
}

static void ids_of(const char *d, gsize n, char head[ID_LEN], char whole[ID_LEN])
{
	static const char *const OWN[] = {"Message-ID:", "Received:", "Date:", "From:", "To:", "Cc:", "Subject:"};      /* (the first two tell) */
	guchar md[EVP_MAX_MD_SIZE];
	EVP_MD_CTX *c = EVP_MD_CTX_new(), *h = EVP_MD_CTX_new();
	EVP_DigestInit_ex(c, EVP_sha256(), NULL);
	gsize i = 0;
	gboolean skip = FALSE, tells = FALSE;
	for (const char *l = d, *nl; !tells && l < d + n && *l != '\n' && *l != '\r' && (nl = memchr(l, '\n', (gsize)(d + n - l))); l = nl + 1)
		tells = line_is(l, (gsize)(nl - l), OWN, 2);
	while (i < n) {
		const char *nl = memchr(d + i, '\n', n - i);
		gsize next = nl ? (gsize)(nl - d) + 1 : n, len = next - i - (nl != NULL);
		if (len && d[i + len - 1] == '\r')
			len--;
		if (!len)
			break;
		if (d[i] != ' ' && d[i] != '\t')
			skip = tells && !line_is(d + i, len, OWN, G_N_ELEMENTS(OWN));
		if (!skip) {
			EVP_DigestUpdate(c, d + i, len);
			EVP_DigestUpdate(c, "\n", 1);
		}
		i = next;
	}
	EVP_MD_CTX_copy_ex(h, c);
	EVP_DigestFinal_ex(h, md, NULL);
	for (int k = 0; k < (ID_LEN - 1) / 2; k++)
		g_snprintf(head + 2 * k, 3, "%02x", md[k]);
	EVP_DigestUpdate(c, d + i, n - i);
	EVP_DigestFinal_ex(c, md, NULL);
	for (int k = 0; k < (ID_LEN - 1) / 2; k++)
		g_snprintf(whole + 2 * k, 3, "%02x", md[k]);
	EVP_MD_CTX_free(c);
	EVP_MD_CTX_free(h);
}

/* When it came: the time the last server on its way put on it, as an IMAP server would say; else the date it bears; else now. */
static gint64 came_at(GBytes *raw)
{
	gsize n;
	const char *d = g_bytes_get_data(raw, &n);
	gint64 now = g_get_real_time() / G_USEC_PER_SEC, t = 0;
	gsize head = MIN(n, 256 << 10);
	char *r = d ? mime_header(d, head, "Received") : NULL, *semi = r ? strrchr(r, ';') : NULL;
	if (semi)
		t = parse_rfc5322_date(semi + 1);
	g_free(r);
	if (t <= 0 && d) {
		r = mime_header(d, head, "Date");
		t = r ? parse_rfc5322_date(r) : 0;
		g_free(r);
	}
	/* (one from the future would be on top for ever) */
	return t <= 0 || (now > NO_CLOCK && t > now + DAY) ? now : t;
}

/* ---- The store ---- */

/* SQL with the account as ?1 and up to three numbers as ?2, ?3, ?4; or (ACCT NULL) the numbers from ?1 */
static sqlite3_stmt *with(sqlite3 *db, const char *sql, const char *acct, gint64 x, gint64 y, gint64 z)
{
	sqlite3_stmt *s = store_prep(db, sql);
	int n = s ? sqlite3_bind_parameter_count(s) : 0;
	gint64 v[] = {x, y, z};
	int first = acct ? 2 : 1;
	if (n > 0 && acct)
		sqlite3_bind_text(s, 1, acct, -1, SQLITE_TRANSIENT);
	for (int i = 0; i < 3 && first + i <= n; i++)
		sqlite3_bind_int64(s, first + i, v[i]);
	return s;
}

static void do_sql(sqlite3 *db, const char *sql, const char *acct, gint64 x, gint64 y, gint64 z)
{
	sqlite3_stmt *s = with(db, sql, acct, x, y, z);
	store_run(s);
	sqlite3_finalize(s);
}

static gint64 ask_sql(sqlite3 *db, const char *sql, const char *acct, gint64 x, gint64 y, gint64 z)
{
	sqlite3_stmt *s = with(db, sql, acct, x, y, z);
	gint64 r = s && sqlite3_step(s) == SQLITE_ROW ? sqlite3_column_int64(s, 0) : 0;
	sqlite3_finalize(s);
	return r;
}

/* A mailbox of this account, there from now on. */
static gint64 make_box(PopBox *b, const char *path, const char *name, int role)
{
	sqlite3_stmt *s = with(b->db, "INSERT OR IGNORE INTO folders(account, role, flags, uidvalidity, uidnext, path, name, delim)"
				      " VALUES(?1, ?2, ?3, 1, 1, ?5, ?6, '/')", b->a->id, role, role ? FOLDER_SPECIAL : 0, 0);
	sqlite3_bind_text(s, 5, path, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(s, 6, name, -1, SQLITE_TRANSIENT);
	store_run(s);
	sqlite3_finalize(s);
	Folder *f = store_folder_by_path(b->db, b->a->id, path);
	gint64 id = f ? f->id : 0;
	folder_free(f);
	return id;
}

static const struct { int role; const char *path, *name; } BOXES[] = {
	{ROLE_INBOX, "INBOX", "Inbox"}, {ROLE_DRAFTS, "Drafts", "Drafts"}, {ROLE_SENT, "Sent", "Sent"},
	{ROLE_JUNK, "Junk", "Junk"}, {ROLE_TRASH, "Trash", "Trash"}, {ROLE_ARCHIVE, "Archive", "Archive"},
};

static gint64 role_box(PopBox *b, int role)
{
	gint64 id = store_folder_role(b->db, b->a->id, role);
	for (gsize i = 0; i < G_N_ELEMENTS(BOXES) && !id; i++)
		if (BOXES[i].role == role)
			id = make_box(b, BOXES[i].path, BOXES[i].name, role);
	return id;
}

/* N numbers in a row for new messages, the first of them (0: it can't be written down). Never one that's a file's already: the
 * store may be older than the files (it was brought back from a backup, say). */
static guint32 new_uids(PopBox *b, guint n)
{
	const char *acct = b->a->id;
	while (role_box(b, ROLE_INBOX)) {
		if (!store_begin(b->db))
			return 0;
		gint64 next = MAX(ask_sql(b->db, "SELECT uidnext FROM folders WHERE account=?1 AND role=1", acct, 0, 0, 0), 1);
		do_sql(b->db, "UPDATE folders SET uidnext=?2 WHERE account=?1 AND role=1", acct, next + n, 0, 0);
		if (!store_commit(b->db) || next + n >= LOCAL_UID)
			return 0;
		gboolean taken = FALSE;
		for (guint i = 0; i < n && !taken; i++)
			taken = have_file(acct, (guint32)next + i);
		if (!taken)
			return (guint32)next;
	}
	return 0;
}

/* ---- Words, to search ---- */

static char *words_path(void) { return g_build_filename(g_get_user_cache_dir(), "g4linux", "mail", "words.db", NULL); }

static sqlite3 *words_try(const char *path)
{
	sqlite3 *w = NULL;
	if (sqlite3_open_v2(path, &w, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOMUTEX, NULL) == SQLITE_OK) {
		sqlite3_busy_timeout(w, 5000);
		if (sqlite3_exec(w, "PRAGMA journal_mode=WAL; PRAGMA synchronous=NORMAL; PRAGMA cache_size=-1000;"
				    "CREATE TABLE IF NOT EXISTS words(account TEXT NOT NULL, uid INTEGER NOT NULL, words TEXT,"
				    " PRIMARY KEY(account, uid)) WITHOUT ROWID;", NULL, NULL, NULL) == SQLITE_OK)
			return w;
	}
	sqlite3_close(w);
	return NULL;
}

static sqlite3 *words_db(PopBox *b)
{
	if (b->words || b->no_words)
		return b->words;
	char *path = words_path(), *dir = g_path_get_dirname(path);
	g_mkdir_with_parents(dir, 0700);
	g_chmod(dir, 0700);
	store_other_file(TRUE);
	b->words = words_try(path);
	if (!b->words) {
		/* (damaged: it's made again) */
		static const char *const PARTS[] = {"", "-wal", "-shm"};
		for (gsize i = 0; i < G_N_ELEMENTS(PARTS); i++) {
			char *p = g_strconcat(path, PARTS[i], NULL);
			g_unlink(p);
			g_free(p);
		}
		b->words = words_try(path);
	}
	store_other_file(FALSE);
	b->no_words = !b->words;
	g_chmod(path, 0600);
	g_free(dir);
	g_free(path);
	return b->words;
}

/* As they're compared: capitals and small letters alike, and an accented letter however it's written. */
static char *fold(const char *s, gssize n)
{
	char *v = g_utf8_make_valid(s, n), *c = g_utf8_casefold(v, -1), *o = g_utf8_normalize(c, -1, G_NORMALIZE_NFC);
	g_free(v);
	if (!o)
		return c;
	g_free(c);
	return o;
}

/* The words of message UID: TEXT, or (NULL) read from it. */
static void words_put(PopBox *b, guint32 uid, const char *text)
{
	sqlite3 *w = words_db(b);
	GBytes *raw = w ? popbox_read(b->a->id, uid) : NULL;
	if (!raw)
		return;
	GString *all = g_string_new(NULL);
	char *own = NULL;
	Message *m = mime_parse(raw);
	const char *const HEAD[] = {m->subject, m->from, m->to, m->cc};
	for (gsize i = 0; i < G_N_ELEMENTS(HEAD); i++)
		g_string_append_printf(all, "%s\n", HEAD[i] ? HEAD[i] : "");
	GPtrArray *att = g_ptr_array_new();
	mime_attachments(m, att);
	for (guint i = 0; i < att->len; i++)
		if (((Part *)att->pdata[i])->filename)
			g_string_append_printf(all, "%s\n", ((Part *)att->pdata[i])->filename);
	g_ptr_array_free(att, TRUE);
	if (!text) {
		gboolean html = FALSE;
		const Part *p = mime_best_text(m, FALSE, &html);
		text = own = p ? mime_part_text(p) : NULL;
		if (own && html) {
			text = html_to_text(own, strlen(own));
			g_free(own);
			own = (char *)text;
		}
	}
	mime_free(m);
	if (text)
		g_string_append_len(all, text, (gssize)MIN(strlen(text), WORDS_MOST));
	char *f = fold(all->str, (gssize)all->len);
	store_other_file(TRUE);
	sqlite3_stmt *s = NULL;
	if (sqlite3_prepare_v2(w, "INSERT OR REPLACE INTO words(account, uid, words) VALUES(?,?,?)", -1, &s, NULL) == SQLITE_OK) {
		sqlite3_bind_text(s, 1, b->a->id, -1, SQLITE_TRANSIENT);
		sqlite3_bind_int64(s, 2, uid);
		sqlite3_bind_text(s, 3, f, -1, SQLITE_TRANSIENT);
		sqlite3_step(s);        /* (if it can't be written, the message itself is read when somebody searches) */
	}
	sqlite3_finalize(s);
	store_other_file(FALSE);
	g_free(f);
	g_free(own);
	g_string_free(all, TRUE);
	g_bytes_unref(raw);
}

/* (UID 0: all of the account's) */
static void words_forget(PopBox *b, guint32 uid)
{
	sqlite3 *w = words_db(b);
	if (!w)
		return;
	store_other_file(TRUE);
	sqlite3_stmt *s = NULL;
	if (sqlite3_prepare_v2(w, "DELETE FROM words WHERE account=?1 AND (uid=?2 OR ?2=0)", -1, &s, NULL) == SQLITE_OK) {
		sqlite3_bind_text(s, 1, b->a->id, -1, SQLITE_TRANSIENT);
		sqlite3_bind_int64(s, 2, uid);
		sqlite3_step(s);
	}
	sqlite3_finalize(s);
	store_other_file(FALSE);
}

static GArray *uids_from(sqlite3 *db, const char *sql, const char *acct)
{
	GArray *a = g_array_new(FALSE, FALSE, sizeof(guint32));
	sqlite3_stmt *s = NULL;
	if (db && sqlite3_prepare_v2(db, sql, -1, &s, NULL) == SQLITE_OK) {
		sqlite3_bind_text(s, 1, acct, -1, SQLITE_TRANSIENT);
		while (sqlite3_step(s) == SQLITE_ROW) {
			guint32 u = (guint32)sqlite3_column_int64(s, 0);
			g_array_append_val(a, u);
		}
	}
	sqlite3_finalize(s);
	return a;
}

static int cmp_uid(gconstpointer a, gconstpointer b)
{
	guint32 x = *(const guint32 *)a, y = *(const guint32 *)b;
	return x < y ? -1 : x > y;
}

#define ALL_UIDS "SELECT m.uid FROM msgs m, folders f WHERE f.account=? AND m.folder=f.id AND m.uid<4026531840"

/* The words of some messages that haven't got any yet. FALSE: they all have. */
gboolean popbox_words(PopBox *b, guint most)
{
	if (!words_db(b))
		return FALSE;
	if (!b->unread) {
		GArray *here = uids_from(b->db, ALL_UIDS, b->a->id);
		store_other_file(TRUE);
		GArray *have = uids_from(b->words, "SELECT uid FROM words WHERE account=? ORDER BY uid", b->a->id);
		store_other_file(FALSE);
		g_array_sort(here, cmp_uid);
		b->unread = g_array_new(FALSE, FALSE, sizeof(guint32));
		for (guint i = 0, j = 0; i < here->len || j < have->len;) {
			guint32 h = i < here->len ? g_array_index(here, guint32, i) : G_MAXUINT32;
			guint32 w = j < have->len ? g_array_index(have, guint32, j) : G_MAXUINT32;
			if (h == w)
				i++, j++;
			else if (h < w)
				g_array_append_val(b->unread, h), i++;
			else
				words_forget(b, w), j++;
		}
		g_array_unref(here);
		g_array_unref(have);
	}
	for (guint i = 0; i < most && b->unread->len; i++) {
		guint32 uid = g_array_index(b->unread, guint32, b->unread->len - 1);
		g_array_set_size(b->unread, b->unread->len - 1);
		words_put(b, uid, NULL);
	}
	return b->unread->len > 0;
}

/* The messages of FOLDER with TEXT somewhere in them (their ids). GO_ON says whether anybody still wants to know. */
void popbox_search(PopBox *b, gint64 folder, const char *text, GArray *ids, gboolean (*go_on)(gpointer u), gpointer u)
{
	char *want = fold(text, -1);
	sqlite3 *w = words_db(b);
	sqlite3_stmt *has = NULL;
	store_other_file(TRUE);
	if (w)
		sqlite3_prepare_v2(w, "SELECT instr(words, ?3) FROM words WHERE account=?1 AND uid=?2", -1, &has, NULL);
	if (has) {
		sqlite3_bind_text(has, 1, b->a->id, -1, SQLITE_TRANSIENT);
		sqlite3_bind_text(has, 3, want, -1, SQLITE_TRANSIENT);
	}
	store_other_file(FALSE);
	sqlite3_stmt *s = with(b->db, "SELECT m.id, m.uid FROM msgs m, folders f WHERE f.account=?1 AND f.id=?2 AND m.folder=f.id"
				      " AND m.uid<4026531840 AND (m.flags & 1024)=0 ORDER BY m.date DESC", b->a->id, folder, 0, 0);
	while (has && *want && ids->len < 20000 && go_on(u) && sqlite3_step(s) == SQLITE_ROW) {
		gint64 id = sqlite3_column_int64(s, 0);
		guint32 uid = (guint32)sqlite3_column_int64(s, 1);
		gboolean known = FALSE, yes = FALSE;
		for (int i = 0; i < 2 && !known; i++) {
			if (i)
				words_put(b, uid, NULL);        /* (not in yet) */
			store_other_file(TRUE);
			sqlite3_reset(has);
			sqlite3_bind_int64(has, 2, uid);
			known = sqlite3_step(has) == SQLITE_ROW;
			yes = known && sqlite3_column_int(has, 0) > 0;
			sqlite3_reset(has);
			store_other_file(FALSE);
		}
		if (yes)
			g_array_append_val(ids, id);
	}
	sqlite3_finalize(s);
	sqlite3_finalize(has);
	g_free(want);
}

/* ---- Opening, and putting right ---- */

PopBox *popbox_open(Account *a, sqlite3 *db)
{
	PopBox *b = g_new0(PopBox, 1);
	b->a = a;
	b->db = db;
	char *dir = box_dir(a->id);
	g_mkdir_with_parents(dir, 0700);
	g_free(dir);
	return b;
}

void popbox_close(PopBox *b)
{
	if (!b)
		return;
	sqlite3_close(b->words);
	if (b->unread)
		g_array_unref(b->unread);
	g_free(b);
}

static void remember(PopBox *b, const char *uidl, gint64 size, const char *head, const char *whole, guint32 uid)
{
	gint64 now = g_get_real_time() / G_USEC_PER_SEC;
	sqlite3_stmt *s = with(b->db, "INSERT INTO popped(account, size, uid, at, uidl, head, whole) VALUES(?1, ?2, ?3, ?4, ?5, ?6, ?7)",
			       b->a->id, size, uid, now > NO_CLOCK ? now : 0);
	sqlite3_bind_text(s, 5, uidl, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(s, 6, head, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(s, 7, whole, -1, SQLITE_TRANSIENT);
	store_run(s);
	sqlite3_finalize(s);
}

/* Is a message of the store, one with a file, the same byte for byte? */
static gboolean kept_already(PopBox *b, GBytes *raw)
{
	gboolean same = FALSE;
	sqlite3_stmt *s = with(b->db, "SELECT m.uid FROM msgs m, folders f WHERE f.account=?1 AND m.folder=f.id AND m.uid<4026531840 AND m.size=?2",
			       b->a->id, (gint64)g_bytes_get_size(raw), 0, 0);
	while (!same && sqlite3_step(s) == SQLITE_ROW) {
		GBytes *other = popbox_read(b->a->id, (guint32)sqlite3_column_int64(s, 0));
		same = other && g_bytes_equal(other, raw);
		if (other)
			g_bytes_unref(other);
	}
	sqlite3_finalize(s);
	return same;
}

/* As the account's worker starts: its mailboxes are there, and its files and the store say the same. What's in a file and not in
 * the store is taken into the Inbox (Mail stopped between the two, or the store was damaged, or is an older one from a backup);
 * a message whose file is missing is fetched again, if the server still has it. TRUE: something was taken in. */
gboolean popbox_prepare(PopBox *b, gboolean (*go_on)(gpointer u), gpointer u)
{
	const char *acct = b->a->id;
	char *dir = box_dir(acct);
	store_begin(b->db);
	for (gsize i = 0; i < G_N_ELEMENTS(BOXES) - 1; i++)     /* (the Archive when it's wanted) */
		role_box(b, BOXES[i].role);
	store_commit(b->db);
	gint64 inbox = role_box(b, ROLE_INBOX), sent = role_box(b, ROLE_SENT);

	g_mutex_lock(&taking);
	GArray *rows = uids_from(b->db, ALL_UIDS, acct), *strays = g_array_new(FALSE, FALSE, sizeof(guint32));
	GHashTable *in_store = g_hash_table_new(NULL, NULL), *files = g_hash_table_new(NULL, NULL);
	for (guint i = 0; i < rows->len; i++)
		g_hash_table_add(in_store, GUINT_TO_POINTER(g_array_index(rows, guint32, i)));
	GDir *d = g_dir_open(dir, 0, NULL);
	guint32 top = 0;
	for (const char *n; d && (n = g_dir_read_name(d));) {
		char *end = NULL;
		guint64 v = g_ascii_isdigit(*n) ? g_ascii_strtoull(n, &end, 10) : 0;
		if (v < 1 || v >= LOCAL_UID)
			continue;
		if (!strcmp(end, ".part")) {
			remove_file(acct, (guint32)v, TRUE);
		} else if (!strcmp(end, ".eml")) {
			guint32 uid = (guint32)v;
			top = MAX(top, uid);
			g_hash_table_add(files, GUINT_TO_POINTER(uid));
			if (!g_hash_table_contains(in_store, GUINT_TO_POINTER(uid)))
				g_array_append_val(strays, uid);
		}
	}
	if (d)
		g_dir_close(d);
	store_begin(b->db);
	do_sql(b->db, "UPDATE folders SET uidnext=MAX(uidnext, ?2) WHERE account=?1 AND role=1", acct, (gint64)top + 1, 0, 0);
	do_sql(b->db, "UPDATE popped SET lost=0 WHERE account=?1 AND lost!=0", acct, 0, 0, 0);
	for (guint i = 0; d && i < rows->len; i++) {
		guint32 uid = g_array_index(rows, guint32, i);
		if (!g_hash_table_contains(files, GUINT_TO_POINTER(uid)))
			do_sql(b->db, "UPDATE popped SET lost=1 WHERE account=?1 AND uid=?2", acct, uid, 0, 0);
	}
	store_commit(b->db);
	g_hash_table_unref(files);
	g_hash_table_unref(in_store);
	g_array_unref(rows);

	/* (a few: they had just come. Many: the store was lost, and most of them had been read) */
	int flags = strays->len > BATCH ? F_SEEN : 0;
	guint taken = 0;
	g_array_sort(strays, cmp_uid);
	for (guint i = 0; i < strays->len && go_on(u); i++) {
		guint32 uid = g_array_index(strays, guint32, i);
		GBytes *raw = popbox_read(acct, uid);
		if (!raw)
			continue;
		if (kept_already(b, raw)) {
			remove_file(acct, uid, FALSE);
		} else {
			gsize n;
			const char *data = g_bytes_get_data(raw, &n);
			char head[ID_LEN], whole[ID_LEN], *from = mime_header(data ? data : "", n, "From"), *rec = mime_header(data ? data : "", n, "Received");
			gboolean mine = !rec && from && b->a->email && strstr(from, b->a->email);       /* (written here) */
			ids_of(data ? data : "", n, head, whole);
			store_begin(b->db);
			store_add_here(b->db, mine ? sent : inbox, uid, mine ? F_SEEN : flags, raw, came_at(raw), NULL);
			remember(b, NULL, -1, head, whole, uid);
			taken += store_commit(b->db);
			g_free(from);
			g_free(rec);
		}
		g_bytes_unref(raw);
	}
	if (strays->len) {
		dbg("%s: %u messages weren't in the store: %u taken in", acct, strays->len, taken);
		store_folder_recount(b->db, inbox);
		store_folder_recount(b->db, sent);
	}
	g_mutex_unlock(&taking);
	g_array_unref(strays);
	g_free(dir);
	return taken > 0;
}

/* ---- Changes made here ---- */

static void touched(GArray *folders, gint64 id)
{
	for (guint i = 0; i < folders->len; i++)
		if (g_array_index(folders, gint64, i) == id)
			return;
	g_array_append_val(folders, id);
}

/* For good (in the caller's transaction). */
static gboolean delete_uid(PopBox *b, gint64 folder, guint32 uid)
{
	if (uid < LOCAL_UID && (!remove_file(b->a->id, uid, FALSE)))
		return FALSE;
	do_sql(b->db, "DELETE FROM bodies WHERE msg=(SELECT id FROM msgs WHERE folder=?1 AND uid=?2)", NULL, folder, uid, 0);
	do_sql(b->db, "DELETE FROM msgs WHERE folder=?1 AND uid=?2", NULL, folder, uid, 0);
	do_sql(b->db, "UPDATE popped SET uid=0 WHERE account=?1 AND uid=?2", b->a->id, uid, 0, 0);
	return TRUE;
}

static void move_uid(PopBox *b, gint64 from, guint32 uid, gint64 to)
{
	do_sql(b->db, "UPDATE msgs SET folder=?3, flags=flags & ~1024 WHERE folder=?1 AND uid=?2", NULL, from, uid, to);
}

static gboolean no_box(GError **err)
{
	g_set_error(err, MAIL_ERROR, MAIL_ERR_PROTO, _("The mailbox to move them to is gone."));
	return FALSE;
}

/* A draft, or the copy of what was sent: a message like the others now. */
static gboolean keep_copy(PopBox *b, const Op *o, GArray *folders, GArray *gone, GError **err)
{
	gint64 box = role_box(b, o->role);
	guint32 uid = box && o->raw ? new_uids(b, 1) : 0;
	if (!uid)
		return disk_error(err);
	gsize n;
	const char *d = g_bytes_get_data(o->raw, &n);
	int fd = new_file(b->a->id, uid);
	gboolean ok = fd >= 0 && write_all(fd, d ? d : "", n) && fsync(fd) == 0;
	if (fd >= 0)
		ok = close(fd) == 0 && ok;
	ok = ok && name_file(b->a->id, uid, uid) && sync_names(b->a->id) && store_begin(b->db);
	if (ok) {
		GArray *old = o->role == ROLE_DRAFTS && o->key ? store_uids_of(b->db, box, o->key) : NULL;
		if (ask_sql(b->db, "SELECT COUNT(*) FROM msgs WHERE id=?1 AND uid>=4026531840", NULL, o->local, 0, 0)) {
			/* (the same row, so whoever's looking at it still is) */
			do_sql(b->db, "UPDATE msgs SET folder=?1, uid=?2 WHERE id=?3", NULL, box, uid, o->local);
			do_sql(b->db, "DELETE FROM bodies WHERE msg=?1", NULL, o->local, 0, 0);
		} else {
			store_add_here(b->db, box, uid, o->flags, o->raw, 0, NULL);
		}
		for (guint i = 0; old && ok && i < old->len; i++) {
			guint32 was = g_array_index(old, guint32, i);
			ok = delete_uid(b, box, was);
			g_array_append_val(gone, was);
		}
		if (old)
			g_array_unref(old);
		touched(folders, box);
	}
	if (!ok) {
		remove_file(b->a->id, uid, TRUE);
		remove_file(b->a->id, uid, FALSE);
		return disk_error(err);
	}
	return TRUE;
}

/* What's written down to be done, done: here, at once, whether there's a network or not. FOLDERS gets the mailboxes that have
 * changed. FALSE: not done, and why. */
gboolean popbox_op(PopBox *b, const Op *o, GArray *folders, GError **err)
{
	sqlite3 *db = b->db;
	GArray *gone = g_array_new(FALSE, FALSE, sizeof(guint32));
	Folder *f = o->folder ? store_folder(db, o->folder) : NULL, *d = o->dest ? store_folder(db, o->dest) : NULL;
	gboolean ok = TRUE;
	/* (durable: what's deleted is gone from the disk first, and mustn't be in the store again after a power cut) */
	store_durable(db, TRUE);
	if (o->kind == OP_APPEND) {
		ok = keep_copy(b, o, folders, gone, err);
	} else if (!store_begin(db)) {
		ok = disk_error(err);
	} else if (o->kind == OP_FLAGS) {
		for (guint i = 0; f && i < o->uids->len; i++)
			store_mark_uid(db, f->id, g_array_index(o->uids, guint32, i), o->add, o->flags);
	} else if (o->kind == OP_DISCARD) {
		gint64 drafts = store_folder_role(db, b->a->id, ROLE_DRAFTS);
		GArray *uids = o->key ? store_uids_of(db, drafts, o->key) : g_array_new(FALSE, FALSE, sizeof(guint32));
		if (o->folder == drafts)
			g_array_append_vals(uids, o->uids->data, o->uids->len);
		for (guint i = 0; drafts && ok && i < uids->len; i++) {
			guint32 uid = g_array_index(uids, guint32, i);
			ok = delete_uid(b, drafts, uid) || disk_error(err);
			g_array_append_val(gone, uid);
		}
		g_array_unref(uids);
		if (drafts)
			touched(folders, drafts);
	} else if (o->kind == OP_MOVE_BACK && f) {
		if (!d || strcmp(d->account, b->a->id))
			ok = no_box(err);
		gchar **keys = g_strsplit(o->key ? o->key : "", "\n", -1);
		for (int k = 0; ok && keys[k]; k++) {
			GArray *uids = store_uids_of(db, f->id, keys[k]);
			for (guint i = 0; i < uids->len; i++)
				move_uid(b, f->id, g_array_index(uids, guint32, i), d->id);
			g_array_unref(uids);
		}
		g_strfreev(keys);
	} else if ((o->kind == OP_MOVE || o->kind == OP_DELETE) && f) {
		gboolean good = o->kind == OP_DELETE && (o->add || f->role == ROLE_TRASH);
		gint64 to = good ? 0 : o->kind == OP_DELETE ? role_box(b, ROLE_TRASH) : o->dest ? (d && !strcmp(d->account, b->a->id) ? d->id : 0)
										     : role_box(b, o->role);
		if (!good && !to)       /* (never deleted for good instead) */
			ok = no_box(err);
		for (guint i = 0; ok && i < o->uids->len; i++) {
			guint32 uid = g_array_index(o->uids, guint32, i);
			if (good) {
				ok = delete_uid(b, f->id, uid) || disk_error(err);
				g_array_append_val(gone, uid);
			} else {
				move_uid(b, f->id, uid, to);
			}
		}
		if (to)
			touched(folders, to);
	}
	if (f)
		touched(folders, f->id);
	if (d)
		touched(folders, d->id);
	if (ok) {
		do_sql(db, "DELETE FROM ops WHERE account=?1 AND id=?2", b->a->id, o->id, 0, 0);
		ok = store_commit(db) || disk_error(err);
	} else {
		store_rollback(db);
	}
	store_durable(db, FALSE);
	for (guint i = 0; i < folders->len; i++)
		store_folder_recount(db, g_array_index(folders, gint64, i));
	for (guint i = 0; ok && i < gone->len; i++)
		words_forget(b, g_array_index(gone, guint32, i));
	if (ok && o->kind == OP_APPEND && b->unread)
		g_clear_pointer(&b->unread, g_array_unref);     /* (its words: looked through again) */
	g_array_unref(gone);
	folder_free(f);
	folder_free(d);
	return ok;
}

/* ---- Mailboxes made, renamed and deleted ---- */

static gboolean say(GError **err, const char *text)
{
	g_set_error_literal(err, MAIL_ERROR, MAIL_ERR_PROTO, text);
	return FALSE;
}

static gboolean box_there(PopBox *b, const char *path, gint64 but)
{
	GPtrArray *all = store_folders(b->db, b->a->id);
	char *want = mutf7_decode(path), *w = g_utf8_casefold(want, -1);
	gboolean yes = FALSE;
	for (guint i = 0; i < all->len && !yes; i++) {
		Folder *f = all->pdata[i];
		char *p = mutf7_decode(f->path), *c = g_utf8_casefold(p, -1);
		yes = f->id != but && !strcmp(c, w);
		g_free(c);
		g_free(p);
	}
	g_free(w);
	g_free(want);
	g_ptr_array_free(all, TRUE);
	return yes;
}

gboolean popbox_mailbox(PopBox *b, MailboxDo what, gint64 folder, const char *name, gint64 *made, GArray *folders, GError **err)
{
	sqlite3 *db = b->db;
	Folder *f = folder ? store_folder(db, folder) : NULL;
	char *leaf = name ? mutf7_encode(name) : NULL, *path = NULL;
	gboolean ok = FALSE;
	if (folder && !f) {
		say(err, _("The mailbox is no longer there."));
	} else if (what != MB_NEW && f->role) {
		say(err, _("Mail needs that mailbox."));
	} else if (what == MB_NEW) {
		path = f ? g_strdup_printf("%s/%s", f->path, leaf) : g_strdup(leaf);
		if (box_there(b, path, 0)) {
			say(err, _("There’s already a mailbox with that name there."));
		} else {
			store_begin(db);
			make_box(b, path, name, ROLE_NONE);
			ok = store_commit(db) || disk_error(err);
		}
	} else if (what == MB_RENAME) {
		const char *last = strrchr(f->path, '/');
		char *in = last ? g_strndup(f->path, (gsize)(last - f->path) + 1) : g_strdup("");
		path = g_strconcat(in, leaf, NULL);
		g_free(in);
		if (box_there(b, path, f->id)) {
			say(err, _("There’s already a mailbox with that name there."));
		} else {
			store_begin(db);
			store_folder_renamed(db, f, path);
			ok = store_commit(db) || disk_error(err);
		}
	} else {
		GPtrArray *all = store_folders(db, b->a->id);
		gsize n = strlen(f->path);
		gboolean inside = FALSE;
		for (guint i = 0; i < all->len; i++) {
			const char *p = ((Folder *)all->pdata[i])->path;
			inside |= !strncmp(p, f->path, n) && p[n] == '/';
		}
		g_ptr_array_free(all, TRUE);
		if (inside) {
			say(err, _("There are mailboxes inside it. Delete or move those first."));
		} else if (store_begin(db)) {
			/* its messages into the Trash, and it's gone, in one step */
			gint64 trash = role_box(b, ROLE_TRASH);
			do_sql(db, "UPDATE msgs SET folder=?2, flags=flags & ~1024 WHERE folder=?1", NULL, f->id, trash, 0);
			do_sql(db, "DELETE FROM ops WHERE account=?1 AND folder=?2 AND kind IN (0, 1, 2)", b->a->id, f->id, 0, 0);
			store_folder_deleted(db, f->id);
			ok = trash && store_commit(db);
			if (!ok) {
				store_rollback(db);
				disk_error(err);
			}
			store_folder_recount(db, trash);
			touched(folders, trash);
		}
	}
	if (ok && path) {
		Folder *n = store_folder_by_path(db, b->a->id, path);
		if (n)
			*made = n->id;
		folder_free(n);
	}
	g_free(path);
	g_free(leaf);
	folder_free(f);
	return ok;
}

/* ---- Fetching ---- */

/* A message that has been fetched. */
typedef struct {
	gint64 id, size, at, gone;
	char *uidl;             /* the server's name for it (NULL: not known) */
	char *head, *whole;     /* what it's known by: only of those that may have to be compared */
	guint32 uid;            /* its file here, or 0 (deleted) */
	int told;               /* the server was told to remove it, and has said goodbye to that so often, less one */
	gboolean telling;       /* ...on this visit */
	gboolean lost;          /* its file isn't here, though it should be */
	guint num;              /* its number on the server on this visit, by its name there */
	gboolean sure;          /* ...and by a look at the message itself */
} Had;

/* One to fetch, or to look at. */
typedef struct {
	guint num;
	const char *uidl;
	gint64 size;
	Had *same;              /* the one it should be, by its name */
	Had *is;                /* the one it is */
	guint32 uid;
	int fd;
	gint64 got, row;
	GString *top;
	char head[ID_LEN], whole[ID_LEN];
	gboolean settled;
} Want;

typedef struct {
	PopBox *b;
	Pop *p;
	PopMemory *m;
	const PopWatch *w;
	gint64 inbox;
	GPtrArray *had;                 /* Had*, by id */
	GHashTable *heads, *wholes;     /* the loose ones (seen by another name, or none): id string -> GPtrArray of Had* */
	GPtrArray *wants, *batch;       /* Want* */
	gint64 batch_bytes, batch_since;
	guint32 uid, uids;              /* numbers for new messages: the next, and how many are left */
	char *trouble;
	int troubles, lasting, saved;
	gboolean cut;                   /* stopped before the end */
	gboolean anew;                  /* the names there have turned out to be wrong: all over again, without believing them */
	GHashTable *named;              /* what the messages found by their names are known by: head or whole -> Had* */
	gboolean told;                  /* something's to be removed there: the next visit sees whether it has been */
	gboolean more;                  /* ...and there's more of that */
} Visit;

static void had_free(gpointer p)
{
	Had *h = p;
	g_free(h->uidl);
	g_free(h->head);
	g_free(h->whole);
	g_free(h);
}

static void want_free(gpointer p)
{
	Want *w = p;
	if (w->fd >= 0)
		close(w->fd);
	if (w->top)
		g_string_free(w->top, TRUE);
	g_free(w);
}

void popbox_memory_clear(PopMemory *m)
{
	if (m->trouble)
		g_hash_table_unref(m->trouble);
	memset(m, 0, sizeof *m);
}

static gint64 now_s(void) { return g_get_real_time() / G_USEC_PER_SEC; }

/* Is there something here that's to be removed from the server now? */
static gboolean due(PopBox *b)
{
	const Account *a = b->a;
	const char *acct = a->id;
	gint64 now = now_s();
	if (!a->pop_leave)
		return ask_sql(b->db, "SELECT EXISTS (SELECT 1 FROM popped WHERE account=?1 AND gone=0 AND uidl IS NOT NULL AND told<?2)", acct, TELL_MOST, 0, 0);
	if (a->pop_days > 0 && now > NO_CLOCK &&
	    ask_sql(b->db, "SELECT EXISTS (SELECT 1 FROM popped WHERE account=?1 AND gone=0 AND at<=?2 AND uidl IS NOT NULL AND told<?3)", acct,
		    now - (gint64)a->pop_days * DAY, TELL_MOST, 0))
		return TRUE;
	return a->pop_follow &&
	       ask_sql(b->db, "SELECT EXISTS (SELECT 1 FROM popped WHERE account=?1 AND gone=0 AND uidl IS NOT NULL AND told<?2 AND (uid=0 OR"
			      " uid IN (SELECT m.uid FROM msgs m, folders f WHERE f.account=?1 AND f.role=5 AND m.folder=f.id)))", acct, TELL_MOST, 0, 0);
}

static GPtrArray *load_had(PopBox *b)
{
	GPtrArray *a = g_ptr_array_new_with_free_func(had_free);
	sqlite3_stmt *s = with(b->db, "SELECT id, uidl, size, uid, at, told, gone, lost FROM popped WHERE account=?1 ORDER BY id", b->a->id, 0, 0, 0);
	while (s && sqlite3_step(s) == SQLITE_ROW) {
		Had *h = g_new0(Had, 1);
		h->id = sqlite3_column_int64(s, 0);
		h->uidl = g_strdup((const char *)sqlite3_column_text(s, 1));
		h->size = sqlite3_column_int64(s, 2);
		h->uid = (guint32)sqlite3_column_int64(s, 3);
		h->at = sqlite3_column_int64(s, 4);
		h->told = sqlite3_column_int(s, 5);
		h->gone = sqlite3_column_int64(s, 6);
		h->lost = sqlite3_column_int(s, 7);
		g_ptr_array_add(a, h);
	}
	sqlite3_finalize(s);
	return a;
}

static gboolean load_ids(Visit *v, Had *h)
{
	if (h->whole)
		return TRUE;
	sqlite3_stmt *s = with(v->b->db, "SELECT head, whole FROM popped WHERE id=?1", NULL, h->id, 0, 0);
	if (s && sqlite3_step(s) == SQLITE_ROW) {
		h->head = g_strdup((const char *)sqlite3_column_text(s, 0));
		h->whole = g_strdup((const char *)sqlite3_column_text(s, 1));
	}
	sqlite3_finalize(s);
	return h->whole != NULL;
}

static void put_loose(GHashTable *t, const char *id, Had *h)
{
	GPtrArray *a = id ? g_hash_table_lookup(t, id) : NULL;
	if (!a && id)
		g_hash_table_insert(t, (gpointer)id, a = g_ptr_array_new());
	if (a)
		g_ptr_array_add(a, h);
}

/* One of the loose ones that's this message, and hasn't been found on this visit yet. SIZE -1: whatever its size. */
static Had *find_loose(GHashTable *t, const char *id, gint64 size)
{
	GPtrArray *a = t ? g_hash_table_lookup(t, id) : NULL;
	for (guint i = 0; a && i < a->len; i++) {
		Had *h = a->pdata[i];
		if (!h->num && (size < 0 || h->size == size))
			return h;
	}
	return NULL;
}

/* It's one that was fetched before: under this name now. */
static void is_known(Visit *v, Want *w, Had *h)
{
	sqlite3 *db = v->b->db;
	w->is = h;
	w->settled = TRUE;
	h->num = w->num;
	h->sure = TRUE;
	store_begin(db);
	if (w->same && w->same != h && !w->same->num) {
		do_sql(db, "UPDATE popped SET uidl=NULL, gone=?2 WHERE id=?1", NULL, w->same->id, now_s(), 0);
		w->same->gone = now_s();
	}
	sqlite3_stmt *s = with(db, "UPDATE popped SET size=?2, gone=0, uidl=?3 WHERE id=?1", NULL, h->id, w->size, 0);
	sqlite3_bind_text(s, 3, w->uidl, -1, SQLITE_TRANSIENT);
	store_run(s);
	sqlite3_finalize(s);
	if (store_commit(db)) {
		h->gone = 0;
		h->size = w->size;
		if (g_strcmp0(h->uidl, w->uidl)) {
			g_free(h->uidl);
			h->uidl = g_strdup(w->uidl);
		}
	} else {
		h->num = 0;             /* (nothing's removed on the strength of it) */
	}
}

/* W isn't the message that had its name before. Is it another one of ours, that has been taken for one with ITS old name? Then
 * the server's names go from one message to the next (its numbers, say), and none of them is to be believed. */
static gboolean names_moved(Visit *v, const Want *w, const char *id)
{
	if (!w->same || v->m->doubt)
		return FALSE;
	if (!v->named) {
		v->named = g_hash_table_new(g_str_hash, g_str_equal);
		for (guint i = 0; i < v->had->len; i++) {
			Had *h = v->had->pdata[i];
			if (h->num && !h->sure && load_ids(v, h)) {
				g_hash_table_add(v->named, h->head);
				g_hash_table_add(v->named, h->whole);
			}
		}
	}
	if (!g_hash_table_contains(v->named, id))
		return FALSE;
	dbg("%s: its names for messages move from one to the next", v->b->a->id);
	v->m->doubt = v->anew = TRUE;
	return TRUE;
}

/* The message of W couldn't be had, though the connection is good. The others go on. */
static void in_trouble(Visit *v, Want *w, const char *why)
{
	if (!v->m->trouble)
		v->m->trouble = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	char *key = w->uidl ? g_strdup(w->uidl) : g_strdup_printf("%u:%" G_GINT64_FORMAT, w->num, w->size);
	int n = GPOINTER_TO_INT(g_hash_table_lookup(v->m->trouble, key)) + 1;
	g_hash_table_replace(v->m->trouble, key, GINT_TO_POINTER(n));
	dbg("message %u can't be fetched (%d): %s", w->num, n, why);
	v->troubles++;
	if (n >= TROUBLE_MOST) {
		v->lasting++;
		g_free(v->trouble);
		v->trouble = g_strdup(why);
	}
}

static int troubled(Visit *v, const Want *w)
{
	char *key = w->uidl ? g_strdup(w->uidl) : g_strdup_printf("%u:%" G_GINT64_FORMAT, w->num, w->size);
	int n = v->m->trouble ? GPOINTER_TO_INT(g_hash_table_lookup(v->m->trouble, key)) : 0;
	g_free(key);
	return n;
}

/* All that has come whole, on the disk and then in the store. FALSE: it isn't, and it's as if it hadn't been fetched. */
static gboolean save_batch(Visit *v, GError **err)
{
	PopBox *b = v->b;
	const char *acct = b->a->id;
	guint n = v->batch->len;
	if (!n)
		return TRUE;
	gboolean ok = TRUE;
	for (guint i = 0; i < n; i++) {
		Want *w = v->batch->pdata[i];
		ok = ok && fsync(w->fd) == 0;
		ok = close(w->fd) == 0 && ok;
		w->fd = -1;
	}
	g_mutex_lock(&taking);
	if (v->w->go_on && !v->w->go_on(v->w->u)) {
		v->cut = TRUE;
		ok = FALSE;
	}
	for (guint i = 0; ok && i < n; i++) {
		Want *w = v->batch->pdata[i];
		ok = name_file(acct, w->uid, w->is ? w->is->uid : w->uid);
	}
	ok = ok && sync_names(acct);
	GArray *ids = g_array_new(FALSE, FALSE, sizeof(gint64));
	char **texts = g_new0(char *, n + 1);
	store_durable(b->db, TRUE);
	if (ok && (ok = store_begin(b->db))) {
		gint64 now = now_s();
		for (guint i = 0; i < n; i++) {
			Want *w = v->batch->pdata[i];
			if (w->is) {            /* (one whose file was missing) */
				do_sql(b->db, "UPDATE popped SET lost=0 WHERE id=?1", NULL, w->is->id, 0, 0);
				continue;
			}
			GBytes *raw = popbox_read(acct, w->uid);
			gint64 id = raw ? store_add_here(b->db, v->inbox, w->uid, 0, raw, came_at(raw), &texts[i]) : 0;
			if (!id) {
				ok = FALSE;
			} else {
				g_array_append_val(ids, id);
				if (w->same && !w->same->num)   /* (that name was another message's before) */
					do_sql(b->db, "UPDATE popped SET uidl=NULL, gone=?2 WHERE id=?1", NULL, w->same->id, now, 0);
				remember(b, w->uidl, w->size, w->head, w->whole, w->uid);
				w->row = sqlite3_last_insert_rowid(b->db);
			}
			if (raw)
				g_bytes_unref(raw);
		}
		if (ok)
			store_folder_grew(b->db, v->inbox, ids->len);
		else
			store_rollback(b->db);
		ok = store_commit(b->db) && ok;
	}
	store_durable(b->db, FALSE);
	if (ok)
		g_mutex_unlock(&taking);
	for (guint i = 0; i < n; i++) {
		Want *w = v->batch->pdata[i];
		if (!ok) {
			remove_file(acct, w->uid, TRUE);
			if (!w->is && !v->cut)
				remove_file(acct, w->uid, FALSE);
			continue;
		}
		w->settled = TRUE;
		if (w->is) {
			w->is->lost = FALSE;
			continue;
		}
		Had *h = g_new0(Had, 1);
		h->id = w->row;
		h->size = w->size;
		h->at = now_s() > NO_CLOCK ? now_s() : 0;
		h->uidl = g_strdup(w->uidl);
		h->uid = w->uid;
		h->num = w->num;
		h->sure = TRUE;
		if (w->same && !w->same->num)
			w->same->gone = now_s();
		g_ptr_array_add(v->had, h);
		v->saved++;
		words_put(b, w->uid, texts[i] ? texts[i] : "");
	}
	if (!ok)
		g_mutex_unlock(&taking);
	for (guint i = 0; i < n; i++)
		g_free(texts[i]);
	g_free(texts);
	g_ptr_array_set_size(v->batch, 0);
	v->batch_bytes = 0;
	if (ok && v->w->arrived)
		v->w->arrived(v->inbox, ids, v->w->u);
	g_array_unref(ids);
	return ok || v->cut || disk_error(err);
}

/* ---- The pieces of a message, as they come ---- */

static gboolean to_file(const char *d, gsize n, gpointer u, GError **err)
{
	Want *w = u;
	w->got += (gint64)n;
	return write_all(w->fd, d, n) || disk_error(err);
}

static gboolean to_all(const char *d, gsize n, gpointer u, GError **err)
{
	(void)err;
	g_string_append_len(((Want *)u)->top, d, (gssize)n);
	return TRUE;
}

static gboolean to_top(const char *d, gsize n, gpointer u, GError **err)
{
	Want *w = u;
	(void)err;
	if (w->top->len < (1 << 20))    /* (more isn't headers) */
		g_string_append_len(w->top, d, (gssize)n);
	return TRUE;
}

/* Asks for WANTS' messages, as many at a time as the server takes, and hands each to TAKE. FALSE: the connection is gone, or
 * they can't be written. */
static gboolean in_turn(Visit *v, PopVerb verb, GPtrArray *wants, gboolean (*take)(Visit *v, Want *w, gboolean *enough, GError **err), GError **err)
{
	guint asked = 0;
	gboolean enough = FALSE;
	for (guint i = 0; i < wants->len && !enough; i++) {
		if (v->w->go_on && !v->w->go_on(v->w->u)) {
			v->cut = TRUE;
			return TRUE;            /* (answers may be on their way still: this connection isn't used any more) */
		}
		for (; asked < wants->len && asked - i < pop_window(v->p); asked++)
			if (!pop_ask(v->p, verb, ((Want *)wants->pdata[asked])->num, err))
				return FALSE;
		if (!take(v, wants->pdata[i], &enough, err))
			return FALSE;
	}
	return TRUE;
}

/* By its headers: is it one we have? */
static gboolean take_top(Visit *v, Want *w, gboolean *enough, GError **err)
{
	GError *e = NULL;
	char whole[ID_LEN];
	w->top = g_string_new(NULL);
	gboolean ok = pop_take_message(v->p, to_top, w, &e);
	if (ok) {
		ids_of(w->top->str, w->top->len, w->head, whole);
		Had *h = w->same && load_ids(v, w->same) && w->same->size == w->size && !g_strcmp0(w->same->head, w->head) ? w->same
			 : find_loose(v->heads, w->head, w->size);
		/* (one whose file is missing has to come whole) */
		if (h && !h->lost)
			is_known(v, w, h);
		*enough = pop_doubtful(v->p) || (!h && names_moved(v, w, w->head));
	}
	g_string_free(w->top, TRUE);
	w->top = NULL;
	if (!ok && !pop_usable(v->p)) {
		g_propagate_error(err, e);
		return FALSE;
	}
	g_clear_error(&e);              /* (no TOP for this one: it's fetched) */
	return TRUE;
}

static gboolean take_message(Visit *v, Want *w, gboolean *enough, GError **err)
{
	PopBox *b = v->b;
	const char *acct = b->a->id;
	GError *e = NULL;
	if (!v->uids) {
		v->uids = BATCH;
		v->uid = new_uids(b, v->uids);
		if (!v->uid)
			return disk_error(err);
	}
	w->uid = v->uid++;
	v->uids--;
	w->fd = new_file(acct, w->uid);
	if (w->fd < 0)
		return disk_error(err);
	w->got = 0;
	gboolean ok = pop_take_message(v->p, to_file, w, &e);
	if (ok && w->size > 0 && w->got < w->size / 2) {
		/* (a server that can't read the message now, and says so by sending nothing) */
		in_trouble(v, w, _("The server sent only a part of it."));
	} else if (ok) {
		char *part = file_of(acct, w->uid, TRUE);
		GMappedFile *m = g_mapped_file_new(part, FALSE, NULL);
		const char *d = m ? g_mapped_file_get_contents(m) : NULL;
		ids_of(d ? d : "", m ? g_mapped_file_get_length(m) : 0, w->head, w->whole);
		if (m)
			g_mapped_file_unref(m);
		else
			ok = FALSE;
		g_free(part);
		if (!ok) {
			remove_file(acct, w->uid, TRUE);
			return disk_error(err);
		}
		Had *h = w->same && load_ids(v, w->same) && !g_strcmp0(w->same->whole, w->whole) ? w->same : find_loose(v->wholes, w->whole, -1);
		if (h)
			is_known(v, w, h);
		else if (names_moved(v, w, w->whole))
			*enough = TRUE;
		if (!v->anew && (!h || h->lost)) {
			if (!v->batch->len)
				v->batch_since = g_get_monotonic_time();
			g_ptr_array_add(v->batch, w);
			v->batch_bytes += w->got;
		}
	}
	gboolean kept = v->batch->len && v->batch->pdata[v->batch->len - 1] == w;
	if (!kept) {
		close(w->fd);
		w->fd = -1;
		remove_file(acct, w->uid, TRUE);
	}
	if (e) {
		if (!pop_usable(v->p)) {
			g_propagate_error(err, e);
			return FALSE;
		}
		in_trouble(v, w, e->message);
		g_error_free(e);
	}
	*enough = pop_doubtful(v->p) || v->anew;
	if (v->batch->len >= BATCH || v->batch_bytes >= BATCH_BYTES || (v->batch->len && g_get_monotonic_time() - v->batch_since > BATCH_US))
		return save_batch(v, err);
	return TRUE;
}

static gboolean take_dele(Visit *v, Want *w, gboolean *enough, GError **err)
{
	(void)w;
	(void)enough;
	GError *e = NULL;
	if (pop_take_ok(v->p, &e))
		return TRUE;
	if (!pop_usable(v->p)) {
		g_propagate_error(err, e);
		return FALSE;
	}
	g_error_free(e);        /* (the next visit's list says what's still there) */
	return TRUE;
}

/* A last look at one that's to be removed, where only its name has told so far. */
static gboolean take_look(Visit *v, Want *w, gboolean *enough, GError **err)
{
	GError *e = NULL;
	char head[ID_LEN], whole[ID_LEN];
	gboolean top = pop_has_top(v->p);
	w->top = g_string_new(NULL);
	if (pop_take_message(v->p, top ? to_top : to_all, w, &e)) {
		ids_of(w->top->str, w->top->len, head, whole);
		w->same->sure = load_ids(v, w->same) && !g_strcmp0(top ? head : whole, top ? w->same->head : w->same->whole);
		if (!w->same->sure) {
			dbg("%s: message %u isn't the one that had its name", v->b->a->id, w->num);
			do_sql(v->b->db, "UPDATE popped SET told=MAX(told, 1) WHERE id=?1", NULL, w->same->id, 0, 0);
			v->anew = TRUE;         /* (it's a new one, then) */
		}
		*enough = pop_doubtful(v->p);
	}
	g_string_free(w->top, TRUE);
	w->top = NULL;
	if (e && !pop_usable(v->p)) {
		g_propagate_error(err, e);
		return FALSE;
	}
	g_clear_error(&e);
	return TRUE;
}

/* The messages that aren't to be on the server any longer. Only those that are known, on this visit, to be the ones we have. */
static gboolean remove_there(Visit *v, GError **err)
{
	PopBox *b = v->b;
	const Account *a = b->a;
	gint64 now = now_s();
	gboolean clock = now > NO_CLOCK;
	GHashTable *trash = NULL;
	if (a->pop_leave && a->pop_follow) {
		GArray *u = uids_from(b->db, "SELECT m.uid FROM msgs m, folders f WHERE f.account=? AND f.role=5 AND m.folder=f.id", a->id);
		trash = g_hash_table_new(NULL, NULL);
		for (guint i = 0; i < u->len; i++)
			g_hash_table_add(trash, GUINT_TO_POINTER(g_array_index(u, guint32, i)));
		g_array_unref(u);
	}
	GPtrArray *go = g_ptr_array_new_with_free_func(want_free);
	GPtrArray *look = g_ptr_array_new();
	for (guint i = 0; i < v->had->len && !v->more; i++) {
		Had *h = v->had->pdata[i];
		if (!h->num || h->told >= TELL_MOST)
			continue;
		gboolean time = a->pop_days > 0 && clock && h->at > 0 && h->at <= now - (gint64)a->pop_days * DAY;
		gboolean here = trash && (!h->uid || g_hash_table_contains(trash, GUINT_TO_POINTER(h->uid)));
		if (a->pop_leave && !time && !here)
			continue;
		if (h->uid && (h->lost || !have_file(a->id, h->uid)))
			continue;               /* (never the only one there is) */
		if (go->len >= REMOVE_MOST && !v->m->delay) {
			v->more = TRUE;
			break;
		}
		Want *w = g_new0(Want, 1);
		w->num = h->num;
		w->same = h;
		w->fd = -1;
		g_ptr_array_add(go, w);
		if (!h->sure)
			g_ptr_array_add(look, w);
	}
	gboolean ok = !look->len || in_turn(v, pop_has_top(v->p) ? POP_TOP : POP_RETR, look, take_look, err);
	g_ptr_array_free(look, TRUE);
	for (guint i = go->len; i-- > 0;)
		if (!((Want *)go->pdata[i])->same->sure)
			g_ptr_array_remove_index(go, i);
	if (ok && go->len && !v->cut && !v->anew && !pop_doubtful(v->p)) {
		store_durable(b->db, TRUE);
		ok = store_begin(b->db);
		for (guint i = 0; ok && i < go->len; i++)
			do_sql(b->db, "UPDATE popped SET told=MAX(told, 1) WHERE id=?1", NULL, ((Want *)go->pdata[i])->same->id, 0, 0);
		for (guint i = 0; ok && i < go->len; i++)
			((Want *)go->pdata[i])->same->telling = TRUE;
		ok = (ok && store_commit(b->db)) || disk_error(err);
		store_durable(b->db, FALSE);
		dbg("%s: %u to be removed from the server", a->id, go->len);
		v->told = TRUE;
		ok = ok && in_turn(v, POP_DELE, go, take_dele, err);
	}
	g_ptr_array_free(go, TRUE);
	if (trash)
		g_hash_table_unref(trash);
	return ok;
}

/* ---- A visit ---- */

/* What the server has against what's been fetched: WANTS gets what isn't known, or isn't sure. No comparison is made twice, so
 * a mailbox of many thousands is a matter of its length. */
static void compare(Visit *v, guint count, GPtrArray *names, GArray *sizes)
{
	PopBox *b = v->b;
	const char *acct = b->a->id;
	GHashTable *by_name = g_hash_table_new(g_str_hash, g_str_equal), *twice = g_hash_table_new(g_str_hash, g_str_equal);
	for (guint i = 0; i < v->had->len; i++) {
		Had *h = v->had->pdata[i];
		if (h->uidl)
			g_hash_table_insert(by_name, h->uidl, h);
	}
	gboolean unsure = FALSE;
	for (guint n = 1; n <= count; n++) {
		const char *uidl = names && n <= names->len ? names->pdata[n - 1] : NULL;
		gint64 size = sizes && n <= sizes->len ? g_array_index(sizes, gint64, n - 1) : -1;
		/* (one name for two messages: the second has none) */
		if (uidl && !g_hash_table_add(twice, (gpointer)uidl))
			uidl = NULL;
		Had *h = uidl ? g_hash_table_lookup(by_name, uidl) : NULL;
		if (h && !v->m->doubt && !h->gone && !h->told && !h->lost && (h->size == size || h->size < 0 || size < 0)) {
			h->num = n;
			continue;
		}
		Want *w = g_new0(Want, 1);
		w->num = n;
		w->uidl = uidl;
		w->size = size;
		w->same = h;
		w->fd = -1;
		unsure = TRUE;
		g_ptr_array_add(v->wants, w);
	}
	/* what isn't in the list any more, and isn't in question */
	GHashTable *asked = g_hash_table_new(NULL, NULL);
	for (guint i = 0; i < v->wants->len; i++)
		if (((Want *)v->wants->pdata[i])->same)
			g_hash_table_add(asked, ((Want *)v->wants->pdata[i])->same);
	gint64 now = now_s();
	store_begin(b->db);
	for (guint i = 0; i < v->had->len; i++) {
		Had *h = v->had->pdata[i];
		if (names && h->uidl && !h->num && !h->gone && !g_hash_table_contains(asked, h)) {
			do_sql(b->db, "UPDATE popped SET gone=?2 WHERE id=?1", NULL, h->id, now, 0);
			h->gone = now;
		}
		if (!h->at && now > NO_CLOCK && h->num) {       /* (the clock wasn't set when it came: its days count from now) */
			do_sql(b->db, "UPDATE popped SET at=?2 WHERE id=?1", NULL, h->id, now, 0);
			h->at = now;
		}
	}
	if (now > NO_CLOCK)
		do_sql(b->db, "DELETE FROM popped WHERE account=?1 AND gone>?3 AND gone<?2", acct, now - REMEMBER, NO_CLOCK, 0);
	store_commit(b->db);
	g_hash_table_unref(asked);
	g_hash_table_unref(by_name);
	g_hash_table_unref(twice);
	if (!unsure)
		return;
	/* those that may turn up by another name */
	v->heads = g_hash_table_new_full(g_str_hash, g_str_equal, NULL, (GDestroyNotify)g_ptr_array_unref);
	v->wholes = g_hash_table_new_full(g_str_hash, g_str_equal, NULL, (GDestroyNotify)g_ptr_array_unref);
	sqlite3_stmt *s = with(b->db, "SELECT id, head, whole FROM popped WHERE account=?1 AND (uidl IS NULL OR gone>0 OR ?2) ORDER BY id", acct,
			       v->m->doubt, 0, 0);
	for (guint i = 0; s && sqlite3_step(s) == SQLITE_ROW;) {
		gint64 id = sqlite3_column_int64(s, 0);
		while (i < v->had->len && ((Had *)v->had->pdata[i])->id < id)
			i++;
		Had *h = i < v->had->len ? v->had->pdata[i] : NULL;
		if (!h || h->id != id)
			continue;
		h->head = g_strdup((const char *)sqlite3_column_text(s, 1));
		h->whole = g_strdup((const char *)sqlite3_column_text(s, 2));
		put_loose(v->heads, h->head, h);
		put_loose(v->wholes, h->whole, h);
	}
	sqlite3_finalize(s);
}

/* The next messages first where there are many (what's new is on top at once), those that have made trouble last. */
static GPtrArray *in_order(Visit *v)
{
	GPtrArray *a = g_ptr_array_new();
	guint n = v->wants->len;
	for (int bad = 0; bad < 2; bad++)
		for (guint i = 0; i < n; i++) {
			Want *w = v->wants->pdata[n > 100 ? n - 1 - i : i];
			if (!w->settled && (troubled(v, w) > 0) == bad)
				g_ptr_array_add(a, w);
		}
	return a;
}

/* Worth asking for its headers only: something of that size is known, and they'd tell. */
static gboolean may_be_known(const Want *w, GHashTable *sizes)
{
	return w->size > 0 && ((w->same && w->same->size == w->size && !w->same->lost) || g_hash_table_contains(sizes, &w->size));
}

static gboolean visit(Visit *v, gboolean *again, GError **err)
{
	PopBox *b = v->b;
	PopMemory *m = v->m;
	guint count = 0;
	guint64 size = 0;
	if (!pop_stat(v->p, &count, &size, err))
		return FALSE;
	gboolean must = due(b);
	if (m->settled && !must && count == m->count && size == m->size && g_get_monotonic_time() - m->looked < LOOK_AGAIN)
		return TRUE;                    /* nothing new, nothing to remove */
	m->settled = FALSE;

	GError *e = NULL;
	GPtrArray *names = NULL;
	GArray *sizes = NULL;
	v->had = load_had(b);
	if (count) {
		names = pop_uidl(v->p, &e);
		if (!names && !pop_usable(v->p)) {
			g_propagate_error(err, e);
			return FALSE;
		}
		gboolean any = FALSE, before = FALSE;
		for (guint i = 0; names && i < names->len && !any; i++)
			any = names->pdata[i] != NULL;
		if (names && !any)              /* (a list with nothing in it that makes sense) */
			g_clear_pointer(&names, g_ptr_array_unref);
		for (guint i = 0; !names && i < v->had->len && !before; i++)
			before = ((Had *)v->had->pdata[i])->uidl != NULL;
		if (!names && before) {         /* (it could before) */
			if (e)
				g_propagate_error(err, e);
			else
				g_set_error(err, MAIL_ERROR, MAIL_ERR_PROTO, _("%s gave an answer Mail doesn’t understand."), b->a->imap_host);
			return FALSE;
		}
		g_clear_error(&e);
		if (!names && b->a->pop_leave) {
			g_set_error(err, MAIL_ERROR, MAIL_ERR_NO_UIDL,
				    _("%s can’t tell Mail which messages are new, so they can’t be left there. Turn off “Leave messages on the server” "
				      "for this account in Mail’s Preferences to receive its mail."), b->a->imap_host);
			return FALSE;
		}
		sizes = pop_list(v->p, &e);
		if (!sizes && !pop_usable(v->p)) {
			if (names)
				g_ptr_array_unref(names);
			g_propagate_error(err, e);
			return FALSE;
		}
		g_clear_error(&e);
		if (names)
			count = MAX(count, names->len);
	}
	compare(v, count, names, sizes);
	if (count && !names)
		dbg("%s has no UIDL", b->a->imap_host);
	if (v->wants->len)
		dbg("%s: %u messages there, %u to look at", b->a->id, count, v->wants->len);

	gboolean ok = TRUE;
	/* the headers will do for some */
	if (pop_has_top(v->p) && v->wants->len) {
		GHashTable *known = g_hash_table_new(g_int64_hash, g_int64_equal);
		for (guint i = 0; i < v->had->len; i++) {
			Had *h = v->had->pdata[i];
			if (h->head && h->size > 0 && !h->lost)
				g_hash_table_add(known, &h->size);
		}
		GPtrArray *tops = g_ptr_array_new();
		for (guint i = 0; i < v->wants->len; i++)
			if (may_be_known(v->wants->pdata[i], known))
				g_ptr_array_add(tops, v->wants->pdata[i]);
		ok = in_turn(v, POP_TOP, tops, take_top, err);
		g_ptr_array_free(tops, TRUE);
		g_hash_table_unref(known);
	}
	/* the rest whole; and whatever has come whole is kept, however the rest went */
	if (ok && !v->cut && !v->anew && !pop_doubtful(v->p)) {
		GPtrArray *go = in_order(v);
		ok = in_turn(v, POP_RETR, go, take_message, err);
		g_ptr_array_free(go, TRUE);
		GError *e2 = NULL;
		if (!save_batch(v, &e2)) {
			if (ok)
				g_propagate_error(err, g_steal_pointer(&e2));
			ok = FALSE;
		}
		g_clear_error(&e2);
	}
	if (ok && !v->cut && !v->anew && !pop_doubtful(v->p))
		ok = remove_there(v, err);
	*again = ok && !v->cut && (v->anew || (pop_doubtful(v->p) && !v->told));
	if (ok && !v->cut && !*again && !v->told && v->troubles == v->lasting) {
		m->settled = TRUE;
		m->count = count;
		m->size = size;
		m->looked = g_get_monotonic_time();
	}
	if (names)
		g_ptr_array_unref(names);
	if (sizes)
		g_array_unref(sizes);
	return ok;
}

/* The server looked at, once: what's new is fetched, and what's to be removed there is. No connection stays open. M is the
 * account's, all zeros at first, and says between two visits how it was. NOTE: something to tell though it went well. */
gboolean popbox_check(PopBox *b, PopMemory *m, const PopWatch *w, char **note, GError **err)
{
	gboolean ok = TRUE, again = TRUE;
	for (int idle = 0; ok && again && idle < 4;) {
		again = FALSE;
		Pop *p = account_pop_connect(b->a, err);
		if (!p)
			return FALSE;
		if (w->using)
			w->using(p, w->u);
		m->delay = pop_login_delay(p);
		Visit v = {.b = b, .p = p, .m = m, .w = w, .inbox = role_box(b, ROLE_INBOX)};
		v.wants = g_ptr_array_new_with_free_func(want_free);
		v.batch = g_ptr_array_new();
		ok = visit(&v, &again, err);
		if (ok && w->online)
			w->online(pop_tls_summary(p), w->u);
		if (w->using)
			w->using(NULL, w->u);
		if (v.saved)
			store_folder_recount(b->db, v.inbox);
		if (!ok || again || v.cut) {
			pop_close(p);
		} else if (pop_quit(p) && v.told) {
			/* (how it went, the next list says; one that a server keeps in spite of it isn't asked for for ever. A line
			 * that breaks before that isn't the server's fault) */
			store_begin(b->db);
			for (guint k = 0; k < v.had->len; k++)
				if (((Had *)v.had->pdata[k])->telling)
					do_sql(b->db, "UPDATE popped SET told=told+1 WHERE id=?1", NULL, ((Had *)v.had->pdata[k])->id, 0, 0);
			store_commit(b->db);
			again = v.more;
		}
		if (note && v.trouble && !*note)
			*note = g_strdup_printf(v.lasting == 1 ? _("A message at %s couldn’t be fetched: %s") : _("Some messages at %s couldn’t be fetched: %s"),
						b->a->imap_host, v.trouble);
		idle = v.saved || v.more ? 0 : idle + 1;
		g_free(v.trouble);
		g_ptr_array_free(v.batch, TRUE);
		g_ptr_array_free(v.wants, TRUE);
		if (v.named)
			g_hash_table_unref(v.named);
		if (v.heads)
			g_hash_table_unref(v.heads);
		if (v.wholes)
			g_hash_table_unref(v.wholes);
		if (v.had)
			g_ptr_array_free(v.had, TRUE);
		if (v.cut)
			break;
	}
	return ok;
}

/* ---- The end of an account ---- */

/* How many of its messages are only here, not on the server (as far as is known). */
int popbox_only_here(sqlite3 *db, const char *acct)
{
	return (int)ask_sql(db, "SELECT COUNT(*) FROM msgs m, folders f WHERE f.account=?1 AND f.role!=9 AND m.folder=f.id AND m.uid<4026531840"
				" AND NOT EXISTS (SELECT 1 FROM popped p WHERE p.account=?1 AND p.uid=m.uid AND p.uidl IS NOT NULL AND p.gone=0 AND p.told=0)", acct, 0, 0, 0);
}

/* Its messages into the Trash of this Mac, as a folder NAME, so that a mistake can be put right. FALSE: they're still there. */
gboolean popbox_put_away(const char *acct, const char *name)
{
	char *from = box_dir(acct), *up = g_path_get_dirname(from), *leaf = g_strdelimit(g_strdup(name), "/", '-'), *to = g_build_filename(up, leaf, NULL);
	gboolean ok = !popbox_has(acct);
	if (!ok && g_rmdir(from) == 0)
		ok = TRUE;                      /* (there were none) */
	if (!ok && g_rename(from, to) == 0) {
		GFile *f = g_file_new_for_path(to);
		ok = g_file_trash(f, NULL, NULL);
		if (!ok)
			g_rename(to, from);
		g_object_unref(f);
	}
	Account a = {.id = (char *)acct};
	PopBox b = {.a = &a};
	words_forget(&b, 0);
	sqlite3_close(b.words);
	g_free(from);
	g_free(up);
	g_free(leaf);
	g_free(to);
	return ok;
}
