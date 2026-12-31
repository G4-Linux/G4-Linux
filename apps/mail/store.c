/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The local cache: one SQLite file, ~/.local/share/g4linux/mail/cache.db, readable
 * only by its owner. It keeps each folder's message headers (for the list, search and
 * threads) and the messages read recently (the last 300, so going back to one is
 * instant and works without the network).
 *
 * It also keeps what Mail has still to do (ops): messages to send, drafts and Sent copies
 * to put on the server, flags, moves and deletions made here that the server hasn't been
 * told of yet. So nothing is lost if the network is away, Mail quits or the Mac loses
 * power; each is done, in the order it was made, when the server can be reached. A
 * message that's only here so far (in the Outbox, or a draft not on the server yet) is a
 * row like any other, with a UID from LOCAL_UID up; one moved or deleted here is hidden
 * (F_GONE) until the server has done it.
 *
 * A POP3 account's mail isn't a copy of a server's: its messages are files of their own
 * (popbox.c), and only what the list shows of them is here.
 *
 * Each thread opens its own connection; WAL lets the window read while a worker
 * writes. */
#include "mail.h"
#include <errno.h>
#include <glib/gstdio.h>
#include "g4tr.h"

#define KEEP_BODIES "300"
#define MAX_BODY (24 << 20)
#define KEEP_AT 253402300799   /* (a message only here: its text is never the oldest) */

static const char *SCHEMA =
	"CREATE TABLE IF NOT EXISTS folders(id INTEGER PRIMARY KEY, account TEXT NOT NULL, path TEXT NOT NULL,"
	" name TEXT, delim TEXT, role INTEGER DEFAULT 0, flags INTEGER DEFAULT 0, uidvalidity INTEGER DEFAULT 0,"
	" uidnext INTEGER DEFAULT 0, modseq INTEGER DEFAULT 0, unseen INTEGER DEFAULT 0, total INTEGER DEFAULT 0,"
	" UNIQUE(account, path));"
	"CREATE TABLE IF NOT EXISTS msgs(id INTEGER PRIMARY KEY, folder INTEGER NOT NULL, uid INTEGER NOT NULL,"
	" flags INTEGER DEFAULT 0, date INTEGER DEFAULT 0, size INTEGER DEFAULT 0, from_name TEXT, from_addr TEXT,"
	" to_list TEXT, cc_list TEXT, reply_to TEXT, subject TEXT, msgid TEXT, in_reply_to TEXT, refs TEXT,"
	" thread INTEGER DEFAULT 0, preview TEXT, attach INTEGER DEFAULT 0, UNIQUE(folder, uid));"
	"CREATE INDEX IF NOT EXISTS msgs_date ON msgs(folder, date);"
	"CREATE INDEX IF NOT EXISTS msgs_thread ON msgs(thread);"
	"CREATE INDEX IF NOT EXISTS msgs_msgid ON msgs(msgid);"
	"CREATE TABLE IF NOT EXISTS bodies(msg INTEGER PRIMARY KEY, raw BLOB, at INTEGER);"
	"CREATE TABLE IF NOT EXISTS ops(id INTEGER PRIMARY KEY AUTOINCREMENT, account TEXT NOT NULL, kind INTEGER NOT NULL,"
	" folder INTEGER DEFAULT 0, dest INTEGER DEFAULT 0, uids TEXT, adding INTEGER DEFAULT 0, flags INTEGER DEFAULT 0,"
	" role INTEGER DEFAULT 0, local INTEGER DEFAULT 0, key TEXT, rcpts TEXT, raw BLOB, orig INTEGER DEFAULT 0,"
	" orig_flag INTEGER DEFAULT 0, busy INTEGER DEFAULT 0, error TEXT, state INTEGER DEFAULT 0, tries INTEGER DEFAULT 0,"
	" next_at INTEGER DEFAULT 0, since INTEGER DEFAULT 0, note TEXT, told INTEGER DEFAULT 0);"
	"CREATE TABLE IF NOT EXISTS missing(folder INTEGER PRIMARY KEY, since INTEGER);"
	/* what has been fetched by POP3 (popbox.c) */
	"CREATE TABLE IF NOT EXISTS popped(id INTEGER PRIMARY KEY, account TEXT NOT NULL, uidl TEXT, size INTEGER DEFAULT -1,"
	" head TEXT, whole TEXT, uid INTEGER DEFAULT 0, gone INTEGER DEFAULT 0, lost INTEGER DEFAULT 0, part INTEGER DEFAULT 0,"
	" told INTEGER DEFAULT 0);"
	"CREATE INDEX IF NOT EXISTS popped_gone ON popped(account, gone);"
	"CREATE INDEX IF NOT EXISTS popped_uid ON popped(account, uid);"
	/* ...and what's known of each account: whose names those are, on how many days its server was seen, what's to be looked at */
	"CREATE TABLE IF NOT EXISTS popboxes(id INTEGER PRIMARY KEY, account TEXT NOT NULL UNIQUE, server TEXT, days INTEGER DEFAULT 0,"
	" day_at INTEGER DEFAULT 0, look INTEGER DEFAULT 0, heal INTEGER DEFAULT 0, told INTEGER DEFAULT -1, cuts INTEGER DEFAULT 0);"
	"PRAGMA user_version = 1;";

void folder_free(Folder *f)
{
	if (!f)
		return;
	g_free(f->account);
	g_free(f->path);
	g_free(f->name);
	g_free(f);
}

void msg_free(Msg *m)
{
	if (!m)
		return;
	g_free(m->from_name);
	g_free(m->from_addr);
	g_free(m->to_list);
	g_free(m->cc_list);
	g_free(m->reply_to);
	g_free(m->subject);
	g_free(m->msgid);
	g_free(m->in_reply_to);
	g_free(m->refs);
	g_free(m->preview);
	g_free(m);
}

/* (each thread has its own connection) something in the transaction it's in has failed: none of it is kept */
static __thread gboolean tx_failed;

static gboolean exec(sqlite3 *db, const char *sql)
{
	char *e = NULL;
	if (sqlite3_exec(db, sql, NULL, NULL, &e) == SQLITE_OK)
		return TRUE;
	g_printerr("g4-mail: cache: %s\n", e ? e : "?");
	sqlite3_free(e);
	return FALSE;
}

/* A statement that writes. FALSE: it didn't (the disk is full, say), and store_commit will say so too. */
static gboolean run(sqlite3_stmt *s)
{
	int rc = s ? sqlite3_step(s) : SQLITE_ERROR;
	if (rc == SQLITE_DONE || rc == SQLITE_ROW)
		return TRUE;
	tx_failed = TRUE;
	g_printerr("g4-mail: cache: %s\n", s ? sqlite3_errmsg(sqlite3_db_handle(s)) : "?");
	return FALSE;
}

/* The next row of a statement that reads. FALSE: there are no more, or it can't be read: then *FAILED is TRUE, and nothing of the
 * transaction it's in is kept (what isn't known mustn't be taken for what isn't there). */
gboolean store_row(sqlite3_stmt *s, gboolean *failed)
{
	int rc = s ? sqlite3_step(s) : SQLITE_ERROR;
	if (rc == SQLITE_ROW)
		return TRUE;
	if (rc != SQLITE_DONE) {
		tx_failed = TRUE;
		if (failed)
			*failed = TRUE;
		g_printerr("g4-mail: cache: %s\n", s ? sqlite3_errmsg(sqlite3_db_handle(s)) : "?");
	}
	return FALSE;
}

/* The window's connection has no locks (NOMUTEX): used by a second thread, SQLite's memory of the store is damaged,
 * and Mail can crash, or find that "file is not a database". */
static void one_thread(sqlite3 *db)
{
	static GThread *ui;
	if (db != ui_db || !db)
		return;
	if (!g_atomic_pointer_get(&ui))
		g_atomic_pointer_set(&ui, g_thread_self());
	else if (g_atomic_pointer_get(&ui) != g_thread_self())
		g_critical("the window's store used by another thread");
}

static sqlite3_stmt *prep(sqlite3 *db, const char *sql)
{
	sqlite3_stmt *s = NULL;
	one_thread(db);
	if (sqlite3_prepare_v2(db, sql, -1, &s, NULL) != SQLITE_OK)
		g_printerr("g4-mail: cache: %s\n", sqlite3_errmsg(db));
	return s;
}

/* (popbox.c's) */
gboolean store_run(sqlite3_stmt *s) { return run(s); }
gboolean store_well(void) { return !tx_failed; }
sqlite3_stmt *store_prep(sqlite3 *db, const char *sql) { return prep(db, sql); }

static char *col_str(sqlite3_stmt *s, int i)
{
	const unsigned char *t = sqlite3_column_text(s, i);
	return t ? g_strdup((const char *)t) : NULL;
}

/* ---- A damaged store ---- */

void (*store_damaged_hook)(void);
static gint salvaging, damage_seen;
static __thread gboolean other_file;    /* (it isn't the store that this thread is at) */

void store_other_file(gboolean on) { other_file = on; }

static char *check_mark(void) { return g_build_filename(dir_data(), "cache.db.check", NULL); }

static gboolean tell_damaged(gpointer u)
{
	(void)u;
	if (store_damaged_hook)
		store_damaged_hook();
	return G_SOURCE_REMOVE;
}

/* SQLite says what goes wrong here, on whichever thread. Damage is noted on the disk, for the next start to look into. */
static void on_sqlite_log(void *u, int rc, const char *text)
{
	(void)u;
	rc &= 0xff;
	if ((rc != SQLITE_CORRUPT && rc != SQLITE_NOTADB) || other_file || g_atomic_int_get(&salvaging) || !g_atomic_int_compare_and_exchange(&damage_seen, 0, 1))
		return;
	g_printerr("g4-mail: the cache is damaged: %s\n", text);
	char *m = check_mark();
	g_file_set_contents(m, "", 0, NULL);
	g_free(m);
	on_main(tell_damaged, NULL);
}

static void store_init(void)
{
	static gsize once;
	if (g_once_init_enter(&once)) {
		sqlite3_config(SQLITE_CONFIG_LOG, on_sqlite_log, NULL);
		g_once_init_leave(&once, 1);
	}
}

/* Is the store in PATH damaged? THOROUGH reads all of it. (Not to be opened, or busy, isn't damaged. *KNOWN is FALSE then: the next
 * start has to look again.) */
static gboolean is_damaged(const char *path, gboolean thorough, gboolean *known)
{
	sqlite3 *db = NULL;
	sqlite3_stmt *s = NULL;
	gboolean bad = FALSE;
	int rc = sqlite3_open_v2(path, &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_NOMUTEX, NULL);
	if (rc == SQLITE_OK) {
		sqlite3_busy_timeout(db, 15000);
		rc = sqlite3_prepare_v2(db, thorough ? "PRAGMA quick_check(1)" : "SELECT COUNT(*) FROM sqlite_master", -1, &s, NULL);
		if (rc == SQLITE_OK) {
			rc = sqlite3_step(s);
			if (rc == SQLITE_ROW && thorough)
				bad = g_strcmp0((const char *)sqlite3_column_text(s, 0), "ok") != 0;
			sqlite3_finalize(s);
		}
	}
	rc &= 0xff;
	sqlite3_close(db);
	*known = bad || rc == SQLITE_ROW || rc == SQLITE_CORRUPT || rc == SQLITE_NOTADB;
	return bad || rc == SQLITE_CORRUPT || rc == SQLITE_NOTADB;
}

/* What's changed of a row on its way from a damaged store, whatever fails afterwards: what was to be done to the messages isn't known
 * any more, so none is on its way anywhere, and all are to be seen; and popbox.c looks whether all of them are known to it. */
static gboolean salvaged(const char *table, sqlite3_stmt *row, int c, gint64 *v)
{
	const char *column = sqlite3_column_name(row, c);
	if (!strcmp(table, "msgs") && !strcmp(column, "flags"))
		*v = sqlite3_column_int64(row, c) & ~F_GONE;
	else if (!strcmp(table, "popboxes") && !strcmp(column, "heal"))
		*v = 1;
	else
		return FALSE;
	return TRUE;
}

/* The rows of TABLE that can be read, as they are (but for that), from OLD to DB: those of ACCTS' (NULL: of the mailboxes that are
 * there). */
static void salvage_rows(sqlite3 *old, sqlite3 *db, const char *table, GHashTable *accts)
{
	/* (from both ends: what's damaged may be in the middle) */
	for (int pass = 0; pass < 2; pass++) {
		sqlite3_stmt *s = NULL, *in = NULL, *known = NULL;
		char *q = g_strdup_printf("SELECT * FROM %s ORDER BY id%s", table, pass ? " DESC" : "");
		sqlite3_prepare_v2(old, q, -1, &s, NULL);
		g_free(q);
		sqlite3_prepare_v2(db, "SELECT 1 FROM folders WHERE id=?", -1, &known, NULL);
		int n = s ? sqlite3_column_count(s) : 0;
		if (n) {
			GString *i = g_string_new(NULL);
			g_string_append_printf(i, "INSERT OR IGNORE INTO %s VALUES(?", table);
			for (int c = 1; c < n; c++)
				g_string_append(i, ",?");
			g_string_append(i, ")");
			sqlite3_prepare_v2(db, i->str, -1, &in, NULL);  /* (NULL: another Mail's store, with other columns) */
			g_string_free(i, TRUE);
		}
		store_begin(db);
		while (in && known && sqlite3_step(s) == SQLITE_ROW) {
			gboolean want;
			if (accts) {
				const char *a = (const char *)sqlite3_column_text(s, 1);
				want = a && g_hash_table_contains(accts, a);
			} else {
				sqlite3_reset(known);
				sqlite3_bind_int64(known, 1, sqlite3_column_int64(s, 1));
				want = sqlite3_step(known) == SQLITE_ROW && sqlite3_column_int64(s, 2) < LOCAL_UID;
			}
			if (!want)
				continue;
			sqlite3_reset(in);
			for (int c = 0; c < n; c++) {
				gint64 v;
				if (salvaged(table, s, c, &v))
					sqlite3_bind_int64(in, c + 1, v);
				else
					sqlite3_bind_value(in, c + 1, sqlite3_column_value(s, c));
			}
			sqlite3_step(in);
		}
		store_commit(db);
		sqlite3_finalize(s);
		sqlite3_finalize(in);
		sqlite3_finalize(known);
	}
}

/* What the damaged store says of mail that's only on this Mac: which mailbox each message is in, whether it's been read, and what
 * has been fetched. (The messages are files, and those that aren't in the store any more are found again: popbox.c.) */
static gboolean salvage_here(sqlite3 *old, sqlite3 *db)
{
	GHashTable *accts = popbox_accounts();
	gboolean any = g_hash_table_size(accts) > 0;
	if (any && old) {
		salvage_rows(old, db, "folders", accts);
		salvage_rows(old, db, "msgs", NULL);
		salvage_rows(old, db, "popped", accts);
		salvage_rows(old, db, "popboxes", accts);
	}
	/* (if this fails, popbox_prepare does it: a line of popboxes that isn't there says as much as one that's marked) */
	if (any)
		exec(db, "UPDATE folders SET unseen=(SELECT COUNT(*) FROM msgs WHERE folder=folders.id AND (flags & 9)=0),"
			 " total=(SELECT COUNT(*) FROM msgs WHERE folder=folders.id)");
	g_hash_table_unref(accts);
	return any;
}

/* The messages in the Outbox, and drafts and copies on their way to the server, from OLD to DB: those that can be read
 * (and written: the disk may be full). How many of them were to be sent; KEPT: how many in all. */
static int salvage(sqlite3 *old, sqlite3 *db, int *kept)
{
	int sends = 0;
	GArray *ids = g_array_new(FALSE, FALSE, sizeof(gint64));
	/* (from both ends: what's damaged may be in the middle) */
	static const char *const LISTS[] = {"SELECT id FROM ops WHERE kind IN (3, 5) ORDER BY id",
					    "SELECT id FROM ops WHERE kind IN (3, 5) ORDER BY id DESC"};
	for (int pass = 0; pass < 2; pass++) {
		sqlite3_stmt *s = NULL;
		sqlite3_prepare_v2(old, LISTS[pass], -1, &s, NULL);
		while (s && sqlite3_step(s) == SQLITE_ROW) {
			gint64 id = sqlite3_column_int64(s, 0);
			gboolean known = FALSE;
			for (guint i = 0; i < ids->len; i++)
				known |= g_array_index(ids, gint64, i) == id;
			if (!known)
				g_array_append_val(ids, id);
		}
		sqlite3_finalize(s);
	}
	/* (each a second time, if it couldn't be read or written at the first: it's the only one there is) */
	for (guint i = 0, again = 0; i < ids->len; i += again == 0) {
		int before = *kept;
		sqlite3_stmt *s = NULL;
		sqlite3_prepare_v2(old, "SELECT account, kind, flags, role, key, rcpts, raw FROM ops WHERE id=?", -1, &s, NULL);
		sqlite3_bind_int64(s, 1, g_array_index(ids, gint64, i));
		if (s && sqlite3_step(s) == SQLITE_ROW && sqlite3_column_bytes(s, 6) > 0 && sqlite3_column_text(s, 0)) {
			Op o = {.kind = sqlite3_column_int(s, 1), .flags = sqlite3_column_int(s, 2), .role = sqlite3_column_int(s, 3)};
			o.account = col_str(s, 0);
			o.key = col_str(s, 4);
			o.rcpts = col_str(s, 5);
			int n = sqlite3_column_bytes(s, 6);
			const void *raw = sqlite3_column_blob(s, 6);
			o.raw = raw ? g_bytes_new(raw, (gsize)n) : NULL;
			if (o.raw && o.kind == OP_SEND && o.rcpts) {
				/* (what the store says of it can be out of date: nothing goes twice without asking) */
				o.state = OP_UNKNOWN;
				o.note = SALVAGED;
				if (store_op_add(db, &o, store_outbox(db, o.account, TRUE), F_SEEN)) {
					sends++;
					(*kept)++;
				}
			} else if (o.raw && o.kind == OP_APPEND && o.role) {
				*kept += store_op_add(db, &o, 0, 0) != 0;
			}
			if (o.raw)
				g_bytes_unref(o.raw);
			g_free(o.account);
			g_free(o.key);
			g_free(o.rcpts);
		}
		sqlite3_finalize(s);
		again = !again && *kept == before;
	}
	g_array_unref(ids);
	return sends;
}

static const char *const PARTS[] = {"-wal", "-shm", ""};      /* (the store itself last) */

static gboolean there(const char *path, const char *part)
{
	char *p = g_strconcat(path, part, NULL);
	gboolean yes = g_file_test(p, G_FILE_TEST_EXISTS);
	g_free(p);
	return yes;
}

/* The store and its log out of the way, to ASIDE. The newest messages may be only in the log, and Mail can be stopped
 * between the two: where they go is written in the mark first, and the next start comes here again with it. */
static gboolean put_aside(const char *path, const char *aside)
{
	gboolean done = there(aside, "");
	for (gsize i = 0; i < G_N_ELEMENTS(PARTS); i++) {
		char *a = g_strconcat(path, PARTS[i], NULL), *b = g_strconcat(aside, PARTS[i], NULL);
		/* (all moved the last time: what's here is the new one, not finished, and nobody has used it) */
		if (done)
			g_unlink(a);
		else if (g_rename(a, b) != 0 && g_file_test(a, G_FILE_TEST_EXISTS)) {
			g_free(a);
			g_free(b);
			return FALSE;
		}
		g_free(a);
		g_free(b);
	}
	return there(aside, "");
}

char *store_check(void)
{
	store_init();
	char *path = g_build_filename(dir_data(), "cache.db", NULL), *mark = check_mark(), *say = NULL, *name = NULL;
	gboolean marked = g_file_get_contents(mark, &name, NULL, NULL), stuck = FALSE, known = TRUE;
	gboolean begun = marked && g_str_has_prefix(name, "cache-damaged-") && !strchr(name, '/');
	g_atomic_int_set(&salvaging, 1);
	if (begun || (there(path, "") && is_damaged(path, marked, &known))) {
		if (!begun) {
			GDateTime *t = g_date_time_new_now_local();
			char *when = g_date_time_format(t, "%Y-%m-%d-%H%M%S");
			g_free(name);
			name = g_strdup_printf("cache-damaged-%s.db", when);
			/* (never the name of an earlier one, whatever the clock says: put_aside would take that for this one, and this one
			 * for what's left of it) */
			for (int i = 2;; i++) {
				char *was = g_build_filename(dir_data(), name, NULL);
				gboolean taken = there(was, "") || there(was, "-wal");
				g_free(was);
				if (!taken)
					break;
				g_free(name);
				name = g_strdup_printf("cache-damaged-%s-%d.db", when, i);
			}
			g_free(when);
			g_date_time_unref(t);
			/* (on the disk before anything's moved) */
			marked = g_file_set_contents_full(mark, name, -1, G_FILE_SET_CONTENTS_CONSISTENT | G_FILE_SET_CONTENTS_DURABLE, 0600, NULL);
		}
		char *aside = g_build_filename(dir_data(), name, NULL);
		if (put_aside(path, aside)) {
			sqlite3 *old = NULL, *db = store_open();
			int n = 0, kept = 0, all = -1;   /* (all: what was only here; -1: there's no telling) */
			gboolean here;
			if (sqlite3_open_v2(aside, &old, SQLITE_OPEN_READWRITE | SQLITE_OPEN_NOMUTEX, NULL) == SQLITE_OK) {
				sqlite3_stmt *s = NULL;
				if (sqlite3_prepare_v2(old, "SELECT COUNT(*) FROM ops WHERE kind IN (3, 5)", -1, &s, NULL) == SQLITE_OK && sqlite3_step(s) == SQLITE_ROW)
					all = sqlite3_column_int(s, 0);
				sqlite3_finalize(s);
				here = salvage_here(old, db);
				n = salvage(old, db, &kept);
			} else {
				here = salvage_here(NULL, db);
			}
			sqlite3_close(old);
			store_close(db);
			int lost = all - kept;
			char *box = n == 1 ? g_strdup(_("One message was kept from the Outbox. Mail can’t tell whether it was sent, so it will ask you."))
				  : n ? g_strdup_printf(_("%d messages were kept from the Outbox. Mail can’t tell whether they were sent, so it will ask you about each."), n)
				  : all < 0 ? g_strdup(_("The Outbox couldn’t be read. If you’ve just sent something, check that it’s in Sent."))
				  : lost <= 0 ? g_strdup(_("The Outbox was empty. If you’ve just sent something, check that it’s in Sent."))
				  : g_strdup("");
			if (lost > 0) {
				char *l = lost == 1 ? g_strdup(_("One message that was only on this computer, in the Outbox or a draft, couldn’t be kept. If you’ve just sent something, check that it’s in Sent."))
						    : g_strdup_printf(_("%d messages that were only on this computer, in the Outbox or drafts, couldn’t be kept. If you’ve just sent something, check that it’s in Sent."), lost);
				char *both = g_strconcat(box, *box ? " " : "", l, NULL);
				g_free(l);
				g_free(box);
				box = both;
			} else if (all < 0 && n) {
				char *both = g_strconcat(box, " ", _("There may have been more that couldn’t be read."), NULL);
				g_free(box);
				box = both;
			}
			say = g_strdup_printf(here ? _("Your messages aren’t lost. Those of POP3 accounts are kept on this computer, in files that weren’t damaged; the others "
						       "are still on the mail server, and Mail will fetch them again. %s\n\nThe damaged file was kept: %s")
						   : _("Your messages are still on the mail server, and Mail will fetch them again. %s\n\n"
						       "The damaged file was kept: %s"), box, aside);
			g_free(box);
		} else {
			stuck = TRUE;
			say = g_strdup_printf(_("Mail couldn’t move the damaged file out of the way: %s"), path);
		}
		g_free(aside);
	}
	if (marked && !stuck && known)
		g_unlink(mark);
	g_atomic_int_set(&damage_seen, 0);
	g_atomic_int_set(&salvaging, 0);
	g_free(name);
	g_free(mark);
	g_free(path);
	return say;
}

/* The store can't be opened: since when (0: it can), and why. Whichever thread has seen it last. */
static GMutex away_lock;
static gint64 away_since, away_last;
static int away_why;
#define AWAY_LASTS (60 * G_USEC_PER_SEC)

static void note_away(gboolean away, int why)
{
	const gint64 now = g_get_monotonic_time();
	g_mutex_lock(&away_lock);
	if (!away)
		away_since = 0;
	else if (!away_since || now - away_last > 2 * AWAY_LASTS)       /* (once, an hour ago, is no beginning of this) */
		away_since = now;
	away_last = now;
	away_why = why;
	g_mutex_unlock(&away_lock);
}

static gboolean away_lasts(int *why)
{
	g_mutex_lock(&away_lock);
	const gboolean lasts = away_since && g_get_monotonic_time() - away_since >= AWAY_LASTS;
	if (why)
		*why = away_why;
	g_mutex_unlock(&away_lock);
	return lasts;
}

/* For a moment, too many files may be open, or too little memory left. If it lasts, somebody has to see to the file (it may be
 * another user's, after Mail was started as root): so it's named, and tried less often. */
int store_again(void) { return away_lasts(NULL) ? 60 : 5; }

char *store_away(void)
{
	int why;
	if (!away_lasts(&why))
		return g_strdup(_("Mail can’t open your mail just now. It will try again."));
	char *path = g_build_filename(dir_data(), "cache.db", NULL);
	char *t = g_strdup_printf(_("Mail can’t open this file, and can’t show your mail without it: %s (%s). It tries again every minute."), path, g_strerror(why ? why : EIO));
	g_free(path);
	return t;
}

sqlite3 *store_open(void)
{
	store_init();
	char *path = g_build_filename(dir_data(), "cache.db", NULL);
	sqlite3 *db = NULL;
	const gboolean opened = sqlite3_open_v2(path, &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOMUTEX, NULL) == SQLITE_OK;
	note_away(!opened, opened ? 0 : db ? sqlite3_system_errno(db) : ENOMEM);
	if (!opened) {
		g_printerr("g4-mail: can't open the cache %s: %s\n", path, db ? sqlite3_errmsg(db) : "?");
		sqlite3_close(db);
		/* one in memory, then: nothing's kept in it, and no other thread sees it (store_on_disk) */
		sqlite3_open(":memory:", &db);
	}
	g_chmod(path, 0600);
	g_free(path);
	sqlite3_busy_timeout(db, 15000);
	exec(db, "PRAGMA journal_mode=WAL; PRAGMA synchronous=NORMAL; PRAGMA cache_size=-3000; PRAGMA temp_store=MEMORY;");
	/* (without its tables nothing can be kept in it: once more, then) */
	if (!exec(db, SCHEMA))
		exec(db, SCHEMA);
	return db;
}

void store_close(sqlite3 *db)
{
	if (db)
		sqlite3_close(db);
}

gboolean store_begin(sqlite3 *db)
{
	tx_failed = FALSE;
	return exec(db, "BEGIN IMMEDIATE");
}

/* TRUE: everything since store_begin is kept. FALSE: something failed, and none of it is. */
gboolean store_commit(sqlite3 *db)
{
	gboolean open = !sqlite3_get_autocommit(db);       /* (a full disk can have ended it already) */
	if (open && !tx_failed && exec(db, "COMMIT"))
		return TRUE;
	if (!sqlite3_get_autocommit(db))
		exec(db, "ROLLBACK");
	return FALSE;
}

void store_rollback(sqlite3 *db)
{
	if (!sqlite3_get_autocommit(db))
		exec(db, "ROLLBACK");
}

/* What's written between these is on the disk when it's said to be, a power cut or not. (Not in a transaction.) */
static void durable(sqlite3 *db, gboolean on)
{
	exec(db, on ? "PRAGMA synchronous=FULL" : "PRAGMA synchronous=NORMAL");
}

void store_durable(sqlite3 *db, gboolean on) { durable(db, on); }

/* FALSE: it couldn't be opened, and is only in memory (store_open): nothing can be promised, and what's really there isn't known. */
gboolean store_on_disk(sqlite3 *db)
{
	const char *f = sqlite3_db_filename(db, "main");
	return f && *f;
}

/* ---- Folders ---- */

#define FOLDER_COLS "id, account, path, name, delim, role, flags, uidvalidity, uidnext, modseq, unseen, total"

static Folder *folder_row(sqlite3_stmt *s)
{
	Folder *f = g_new0(Folder, 1);
	f->id = sqlite3_column_int64(s, 0);
	f->account = col_str(s, 1);
	f->path = col_str(s, 2);
	f->name = col_str(s, 3);
	const unsigned char *d = sqlite3_column_text(s, 4);
	f->delim = d ? (char)d[0] : 0;
	f->role = sqlite3_column_int(s, 5);
	f->flags = sqlite3_column_int(s, 6);
	f->uidvalidity = sqlite3_column_int64(s, 7);
	f->uidnext = sqlite3_column_int64(s, 8);
	f->modseq = sqlite3_column_int64(s, 9);
	f->unseen = sqlite3_column_int(s, 10);
	f->total = sqlite3_column_int(s, 11);
	return f;
}

Folder *store_folder(sqlite3 *db, gint64 id)
{
	sqlite3_stmt *s = prep(db, "SELECT " FOLDER_COLS " FROM folders WHERE id=?");
	sqlite3_bind_int64(s, 1, id);
	Folder *f = store_row(s, NULL) ? folder_row(s) : NULL;
	sqlite3_finalize(s);
	return f;
}

Folder *store_folder_by_path(sqlite3 *db, const char *acct, const char *path)
{
	sqlite3_stmt *s = prep(db, "SELECT " FOLDER_COLS " FROM folders WHERE account=? AND path=?");
	sqlite3_bind_text(s, 1, acct, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(s, 2, path, -1, SQLITE_TRANSIENT);
	Folder *f = store_row(s, NULL) ? folder_row(s) : NULL;
	sqlite3_finalize(s);
	return f;
}

GPtrArray *store_folders(sqlite3 *db, const char *acct)
{
	GPtrArray *out = g_ptr_array_new_with_free_func((GDestroyNotify)folder_free);
	sqlite3_stmt *s = prep(db, acct ? "SELECT " FOLDER_COLS " FROM folders WHERE account=? ORDER BY path COLLATE NOCASE"
					: "SELECT " FOLDER_COLS " FROM folders ORDER BY account, path COLLATE NOCASE");
	if (acct)
		sqlite3_bind_text(s, 1, acct, -1, SQLITE_TRANSIENT);
	while (store_row(s, NULL))
		g_ptr_array_add(out, folder_row(s));
	sqlite3_finalize(s);
	return out;
}

gint64 store_folder_role(sqlite3 *db, const char *acct, int role)
{
	sqlite3_stmt *s = prep(db, "SELECT id FROM folders WHERE account=? AND role=? LIMIT 1");
	sqlite3_bind_text(s, 1, acct, -1, SQLITE_TRANSIENT);
	sqlite3_bind_int(s, 2, role);
	gint64 id = store_row(s, NULL) ? sqlite3_column_int64(s, 0) : 0;
	sqlite3_finalize(s);
	return id;
}

/* (up to: UIDs below it, so LOCAL_UID keeps what's only here) */
static void forget_folder(sqlite3 *db, gint64 id, gint64 up_to)
{
	sqlite3_stmt *s = prep(db, "DELETE FROM bodies WHERE msg IN (SELECT id FROM msgs WHERE folder=? AND uid<?)");
	sqlite3_bind_int64(s, 1, id);
	sqlite3_bind_int64(s, 2, up_to);
	run(s);
	sqlite3_finalize(s);
	s = prep(db, "DELETE FROM msgs WHERE folder=? AND uid<?");
	sqlite3_bind_int64(s, 1, id);
	sqlite3_bind_int64(s, 2, up_to);
	run(s);
	sqlite3_finalize(s);
}

static gint64 ask1(sqlite3 *db, const char *sql, gint64 id)
{
	sqlite3_stmt *s = prep(db, sql);
	sqlite3_bind_int64(s, 1, id);
	gint64 n = sqlite3_step(s) == SQLITE_ROW ? sqlite3_column_int64(s, 0) : 0;
	sqlite3_finalize(s);
	return n;
}

gboolean store_folder_unsent(sqlite3 *db, gint64 id)
{
	return ask1(db, "SELECT COUNT(*) FROM msgs WHERE folder=? AND uid>=4026531840", id) ||
	       ask1(db, "SELECT COUNT(*) FROM ops WHERE ?1 IN (folder, dest)", id);
}

/* A mailbox that wasn't in the server's list: gone? Only at the second look, a while after the first (a server in trouble
 * can leave some out), and not while there's something in it, or on its way there, that the server hasn't got. */
#define A_WHILE 300
static gboolean is_gone(sqlite3 *db, gint64 id)
{
	gint64 now = g_get_real_time() / G_USEC_PER_SEC, since = ask1(db, "SELECT since FROM missing WHERE folder=?", id);
	if (since <= 0 || since > now) {
		sqlite3_stmt *s = prep(db, "INSERT OR REPLACE INTO missing(folder, since) VALUES(?,?)");
		sqlite3_bind_int64(s, 1, id);
		sqlite3_bind_int64(s, 2, now);
		run(s);
		sqlite3_finalize(s);
		return FALSE;
	}
	return since <= now - A_WHILE && !store_folder_unsent(db, id);
}

/* Its row, and its messages'. */
void store_folder_deleted(sqlite3 *db, gint64 id)
{
	static const char *const sql[] = {"DELETE FROM missing WHERE folder=?", "DELETE FROM folders WHERE id=?"};
	forget_folder(db, id, G_MAXINT64);
	for (guint i = 0; i < G_N_ELEMENTS(sql); i++) {
		sqlite3_stmt *d = prep(db, sql[i]);
		sqlite3_bind_int64(d, 1, id);
		run(d);
		sqlite3_finalize(d);
	}
}

gboolean store_folder_renamed(sqlite3 *db, const Folder *f, const char *path)
{
	/* (one of that name that's no longer on the server, or it couldn't have been called that) */
	Folder *old = store_folder_by_path(db, f->account, path);
	if (old && old->id != f->id)
		store_folder_deleted(db, old->id);
	folder_free(old);
	char *in = f->delim ? g_strdup_printf("%s%c", f->path, f->delim) : NULL;
	char *name = mutf7_decode(f->delim && strrchr(path, f->delim) ? strrchr(path, f->delim) + 1 : path);
	sqlite3_stmt *s = prep(db, "UPDATE folders SET path=?1 || substr(path, length(?2) + 1) WHERE account=?3 AND "
				   "(id=?4 OR (?5 IS NOT NULL AND substr(path, 1, length(?5))=?5))");
	sqlite3_bind_text(s, 1, path, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(s, 2, f->path, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(s, 3, f->account, -1, SQLITE_TRANSIENT);
	sqlite3_bind_int64(s, 4, f->id);
	if (in)
		sqlite3_bind_text(s, 5, in, -1, SQLITE_TRANSIENT);
	gboolean ok = sqlite3_step(s) == SQLITE_DONE;
	sqlite3_finalize(s);
	s = prep(db, "UPDATE folders SET name=? WHERE id=?");
	sqlite3_bind_text(s, 1, name, -1, SQLITE_TRANSIENT);
	sqlite3_bind_int64(s, 2, f->id);
	run(s);
	sqlite3_finalize(s);
	g_free(name);
	g_free(in);
	return ok;
}

void store_sync_folders(sqlite3 *db, const char *acct, GPtrArray *list)
{
	store_begin(db);
	GPtrArray *old = store_folders(db, acct);
	sqlite3_stmt *up = prep(db, "INSERT INTO folders(account, path, name, delim, role, flags) VALUES(?,?,?,?,?,?) "
				"ON CONFLICT(account, path) DO UPDATE SET name=excluded.name, delim=excluded.delim, "
				"role=excluded.role, flags=excluded.flags");
	sqlite3_stmt *cnt = prep(db, "UPDATE folders SET unseen=?, total=? WHERE account=? AND path=?");
	for (guint i = 0; i < list->len; i++) {
		ImapFolder *f = list->pdata[i];
		char d[2] = {f->delim, 0};
		sqlite3_reset(up);
		sqlite3_bind_text(up, 1, acct, -1, SQLITE_TRANSIENT);
		sqlite3_bind_text(up, 2, f->path, -1, SQLITE_TRANSIENT);
		sqlite3_bind_text(up, 3, f->name, -1, SQLITE_TRANSIENT);
		sqlite3_bind_text(up, 4, d, -1, SQLITE_TRANSIENT);
		sqlite3_bind_int(up, 5, f->role);
		sqlite3_bind_int(up, 6, f->flags);
		run(up);
		if (f->unseen >= 0 && f->total >= 0) {
			sqlite3_reset(cnt);
			sqlite3_bind_int(cnt, 1, f->unseen);
			sqlite3_bind_int(cnt, 2, f->total);
			sqlite3_bind_text(cnt, 3, acct, -1, SQLITE_TRANSIENT);
			sqlite3_bind_text(cnt, 4, f->path, -1, SQLITE_TRANSIENT);
			run(cnt);
		}
	}
	sqlite3_finalize(up);
	sqlite3_finalize(cnt);
	/* folders gone from the server go from the cache */
	for (guint i = 0; i < old->len; i++) {
		Folder *f = old->pdata[i];
		gboolean still = f->role == ROLE_OUTBOX;   /* (Mail's own, never the server's) */
		for (guint j = 0; j < list->len && !still; j++)
			still = !strcmp(((ImapFolder *)list->pdata[j])->path, f->path);
		gboolean gone = !still && is_gone(db, f->id);
		if (gone) {
			store_folder_deleted(db, f->id);
		} else if (still) {
			sqlite3_stmt *d = prep(db, "DELETE FROM missing WHERE folder=?");
			sqlite3_bind_int64(d, 1, f->id);
			run(d);
			sqlite3_finalize(d);
		}
	}
	g_ptr_array_free(old, TRUE);
	store_commit(db);
}

void store_folder_set_state(sqlite3 *db, gint64 id, gint64 uidvalidity, gint64 uidnext, gint64 modseq)
{
	sqlite3_stmt *s = prep(db, "UPDATE folders SET uidvalidity=?, uidnext=?, modseq=? WHERE id=?");
	sqlite3_bind_int64(s, 1, uidvalidity);
	sqlite3_bind_int64(s, 2, uidnext);
	sqlite3_bind_int64(s, 3, modseq);
	sqlite3_bind_int64(s, 4, id);
	run(s);
	sqlite3_finalize(s);
}

void store_folder_set_counts(sqlite3 *db, gint64 id, int unseen, int total)
{
	sqlite3_stmt *s = prep(db, "UPDATE folders SET unseen=?, total=? WHERE id=?");
	sqlite3_bind_int(s, 1, unseen);
	sqlite3_bind_int(s, 2, total);
	sqlite3_bind_int64(s, 3, id);
	run(s);
	sqlite3_finalize(s);
}

gboolean store_folder_recount(sqlite3 *db, gint64 id)
{
	sqlite3_stmt *s = prep(db, "UPDATE folders SET unseen=(SELECT COUNT(*) FROM msgs WHERE folder=?1 AND (flags & 1033)=0),"
				   " total=(SELECT COUNT(*) FROM msgs WHERE folder=?1 AND (flags & 1024)=0) WHERE id=?1");
	sqlite3_bind_int64(s, 1, id);
	gboolean ok = run(s);
	sqlite3_finalize(s);
	return ok;
}

/* N new unread messages have come into mailbox ID (counting them all again each time would take longer and longer). */
void store_folder_grew(sqlite3 *db, gint64 id, guint n)
{
	sqlite3_stmt *s = prep(db, "UPDATE folders SET unseen=unseen+?2, total=total+?2 WHERE id=?1");
	sqlite3_bind_int64(s, 1, id);
	sqlite3_bind_int64(s, 2, n);
	run(s);
	sqlite3_finalize(s);
}

static void op_exec(sqlite3 *db, const char *sql, gint64 id);

/* The server has numbered this mailbox's messages again. What waited to be done to them by number goes too: it would be
 * done to others (they stay as they are on the server). A draft's older copies are found by its Message-ID, and the
 * last is kept. */
void store_folder_clear(sqlite3 *db, gint64 id)
{
	store_begin(db);
	forget_folder(db, id, LOCAL_UID);
	op_exec(db, "DELETE FROM ops WHERE folder=? AND kind IN (0, 1, 2)", id);
	op_exec(db, "UPDATE ops SET uids='', flags=0 WHERE folder=? AND kind=4", id);
	store_commit(db);
}

void store_forget_account(sqlite3 *db, const char *acct)
{
	GPtrArray *fs = store_folders(db, acct);
	store_begin(db);
	for (guint i = 0; i < fs->len; i++)
		forget_folder(db, ((Folder *)fs->pdata[i])->id, G_MAXINT64);
	sqlite3_stmt *s = prep(db, "DELETE FROM folders WHERE account=?");
	sqlite3_bind_text(s, 1, acct, -1, SQLITE_TRANSIENT);
	run(s);
	sqlite3_finalize(s);
	static const char *const also[] = {"DELETE FROM ops WHERE account=?", "DELETE FROM popped WHERE account=?", "DELETE FROM popboxes WHERE account=?"};
	for (guint i = 0; i < G_N_ELEMENTS(also); i++) {
		s = prep(db, also[i]);
		sqlite3_bind_text(s, 1, acct, -1, SQLITE_TRANSIENT);
		run(s);
		sqlite3_finalize(s);
	}
	store_commit(db);
	g_ptr_array_free(fs, TRUE);
}

/* ---- Messages ---- */

GArray *store_uids(sqlite3 *db, gint64 folder)
{
	GArray *a = g_array_new(FALSE, FALSE, sizeof(guint32));
	sqlite3_stmt *s = prep(db, "SELECT uid FROM msgs WHERE folder=? AND uid<4026531840 ORDER BY uid");
	sqlite3_bind_int64(s, 1, folder);
	while (sqlite3_step(s) == SQLITE_ROW) {
		guint32 u = (guint32)sqlite3_column_int64(s, 0);
		g_array_append_val(a, u);
	}
	sqlite3_finalize(s);
	return a;
}

guint32 store_max_uid(sqlite3 *db, gint64 folder)
{
	sqlite3_stmt *s = prep(db, "SELECT MAX(uid) FROM msgs WHERE folder=? AND uid<4026531840");
	sqlite3_bind_int64(s, 1, folder);
	guint32 u = sqlite3_step(s) == SQLITE_ROW ? (guint32)sqlite3_column_int64(s, 0) : 0;
	sqlite3_finalize(s);
	return u;
}

/* The conversation a message belongs to: the first of its References (the thread's
 * first message), or what it replies to, or itself. A reply that only says what it
 * replies to joins its parent's conversation if we have the parent. */
static gint64 thread_of(sqlite3 *db, sqlite3_stmt *by_id, ImapHeader *h, gint64 folder)
{
	if (h->in_reply_to && *h->in_reply_to && (!h->refs || !*h->refs)) {
		sqlite3_reset(by_id);
		sqlite3_bind_text(by_id, 1, h->in_reply_to, -1, SQLITE_TRANSIENT);
		if (sqlite3_step(by_id) == SQLITE_ROW)
			return sqlite3_column_int64(by_id, 0);
	}
	(void)db;
	char *key = NULL;
	if (h->refs && *h->refs) {
		const char *a = strchr(h->refs, '<'), *b = a ? strchr(a, '>') : NULL;
		if (a && b)
			key = g_strndup(a, b - a + 1);
	}
	if (!key && h->in_reply_to && *h->in_reply_to)
		key = g_strdup(h->in_reply_to);
	if (!key && h->msgid && *h->msgid)
		key = g_strdup(h->msgid);
	if (!key)
		key = g_strdup_printf("uid:%" G_GINT64_FORMAT ":%u", folder, h->uid);
	gint64 t = (gint64)hash64(key);
	g_free(key);
	return t;
}

/* (in the caller's transaction) */
static void add_headers(sqlite3 *db, gint64 folder, GPtrArray *hs)
{
	sqlite3_stmt *ins = prep(db, "INSERT INTO msgs(folder, uid, flags, date, size, from_name, from_addr, to_list, cc_list,"
				 " reply_to, subject, msgid, in_reply_to, refs, thread, preview, attach)"
				 " VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)"
				 " ON CONFLICT(folder, uid) DO UPDATE SET flags=excluded.flags | (msgs.flags & 1024),"
				 " preview=COALESCE(excluded.preview, msgs.preview)");
	sqlite3_stmt *by_id = prep(db, "SELECT thread FROM msgs WHERE msgid=? LIMIT 1");
	for (guint i = 0; i < hs->len; i++) {
		ImapHeader *h = hs->pdata[i];
		sqlite3_reset(ins);
		sqlite3_bind_int64(ins, 1, folder);
		sqlite3_bind_int64(ins, 2, h->uid);
		sqlite3_bind_int(ins, 3, h->flags);
		sqlite3_bind_int64(ins, 4, h->date);
		sqlite3_bind_int64(ins, 5, h->size);
		sqlite3_bind_text(ins, 6, h->from_name, -1, SQLITE_TRANSIENT);
		sqlite3_bind_text(ins, 7, h->from_addr, -1, SQLITE_TRANSIENT);
		sqlite3_bind_text(ins, 8, h->to_list, -1, SQLITE_TRANSIENT);
		sqlite3_bind_text(ins, 9, h->cc_list, -1, SQLITE_TRANSIENT);
		sqlite3_bind_text(ins, 10, h->reply_to, -1, SQLITE_TRANSIENT);
		sqlite3_bind_text(ins, 11, h->subject, -1, SQLITE_TRANSIENT);
		sqlite3_bind_text(ins, 12, h->msgid, -1, SQLITE_TRANSIENT);
		sqlite3_bind_text(ins, 13, h->in_reply_to, -1, SQLITE_TRANSIENT);
		sqlite3_bind_text(ins, 14, h->refs, -1, SQLITE_TRANSIENT);
		sqlite3_bind_int64(ins, 15, thread_of(db, by_id, h, folder));
		sqlite3_bind_text(ins, 16, h->preview, -1, SQLITE_TRANSIENT);
		sqlite3_bind_int(ins, 17, h->attach);
		run(ins);
	}
	sqlite3_finalize(ins);
	sqlite3_finalize(by_id);
}

void store_add_headers(sqlite3 *db, gint64 folder, GPtrArray *hs)
{
	store_begin(db);
	add_headers(db, folder, hs);
	store_commit(db);
}

void store_set_preview(sqlite3 *db, gint64 folder, guint32 uid, const char *preview)
{
	sqlite3_stmt *s = prep(db, "UPDATE msgs SET preview=? WHERE folder=? AND uid=?");
	sqlite3_bind_text(s, 1, preview, -1, SQLITE_TRANSIENT);
	sqlite3_bind_int64(s, 2, folder);
	sqlite3_bind_int64(s, 3, uid);
	run(s);
	sqlite3_finalize(s);
}

void store_remove_uids(sqlite3 *db, gint64 folder, const guint32 *uids, guint n)
{
	store_begin(db);
	sqlite3_stmt *b = prep(db, "DELETE FROM bodies WHERE msg=(SELECT id FROM msgs WHERE folder=? AND uid=?)");
	sqlite3_stmt *m = prep(db, "DELETE FROM msgs WHERE folder=? AND uid=?");
	for (guint i = 0; i < n; i++) {
		sqlite3_reset(b);
		sqlite3_bind_int64(b, 1, folder);
		sqlite3_bind_int64(b, 2, uids[i]);
		run(b);
		sqlite3_reset(m);
		sqlite3_bind_int64(m, 1, folder);
		sqlite3_bind_int64(m, 2, uids[i]);
		run(m);
	}
	sqlite3_finalize(b);
	sqlite3_finalize(m);
	store_commit(db);
}

void store_mark_uid(sqlite3 *db, gint64 folder, guint32 uid, gboolean add, int flags)
{
	sqlite3_stmt *s = prep(db, add ? "UPDATE msgs SET flags=flags | ? WHERE folder=? AND uid=?"
				       : "UPDATE msgs SET flags=flags & ~? WHERE folder=? AND uid=?");
	sqlite3_bind_int(s, 1, flags);
	sqlite3_bind_int64(s, 2, folder);
	sqlite3_bind_int64(s, 3, uid);
	run(s);
	sqlite3_finalize(s);
}

void store_set_flags_uid(sqlite3 *db, gint64 folder, guint32 uid, int flags)
{
	sqlite3_stmt *s = prep(db, "UPDATE msgs SET flags=? | (flags & 1024) WHERE folder=? AND uid=?");
	sqlite3_bind_int(s, 1, flags);
	sqlite3_bind_int64(s, 2, folder);
	sqlite3_bind_int64(s, 3, uid);
	run(s);
	sqlite3_finalize(s);
}

void store_set_flags(sqlite3 *db, gint64 msg, int flags)
{
	sqlite3_stmt *s = prep(db, "UPDATE msgs SET flags=? WHERE id=?");
	sqlite3_bind_int(s, 1, flags);
	sqlite3_bind_int64(s, 2, msg);
	run(s);
	sqlite3_finalize(s);
}

void store_remove_msg(sqlite3 *db, gint64 msg)
{
	sqlite3_stmt *s = prep(db, "DELETE FROM bodies WHERE msg=?");
	sqlite3_bind_int64(s, 1, msg);
	run(s);
	sqlite3_finalize(s);
	s = prep(db, "DELETE FROM msgs WHERE id=?");
	sqlite3_bind_int64(s, 1, msg);
	run(s);
	sqlite3_finalize(s);
}

Msg *store_msg(sqlite3 *db, gint64 id)
{
	sqlite3_stmt *s = prep(db, "SELECT id, folder, uid, flags, date, size, thread, from_name, from_addr, to_list, cc_list,"
				   " reply_to, subject, msgid, in_reply_to, refs, preview, attach FROM msgs WHERE id=?");
	sqlite3_bind_int64(s, 1, id);
	Msg *m = NULL;
	if (sqlite3_step(s) == SQLITE_ROW) {
		m = g_new0(Msg, 1);
		m->id = sqlite3_column_int64(s, 0);
		m->folder = sqlite3_column_int64(s, 1);
		m->uid = (guint32)sqlite3_column_int64(s, 2);
		m->flags = sqlite3_column_int(s, 3);
		m->date = sqlite3_column_int64(s, 4);
		m->size = sqlite3_column_int64(s, 5);
		m->thread = sqlite3_column_int64(s, 6);
		m->from_name = col_str(s, 7);
		m->from_addr = col_str(s, 8);
		m->to_list = col_str(s, 9);
		m->cc_list = col_str(s, 10);
		m->reply_to = col_str(s, 11);
		m->subject = col_str(s, 12);
		m->msgid = col_str(s, 13);
		m->in_reply_to = col_str(s, 14);
		m->refs = col_str(s, 15);
		m->preview = col_str(s, 16);
		m->attach = sqlite3_column_int(s, 17);
	}
	sqlite3_finalize(s);
	return m;
}

GBytes *store_body(sqlite3 *db, gint64 msg)
{
	sqlite3_stmt *s = prep(db, "SELECT raw FROM bodies WHERE msg=?");
	sqlite3_bind_int64(s, 1, msg);
	GBytes *b = NULL;
	if (sqlite3_step(s) == SQLITE_ROW)
		b = g_bytes_new(sqlite3_column_blob(s, 0), sqlite3_column_bytes(s, 0));
	sqlite3_finalize(s);
	if (!b) {
		/* (a POP3 account's: in its file) */
		s = prep(db, "SELECT f.account, m.uid FROM msgs m, folders f WHERE m.id=? AND f.id=m.folder AND m.uid<4026531840");
		sqlite3_bind_int64(s, 1, msg);
		if (sqlite3_step(s) == SQLITE_ROW)
			b = popbox_read((const char *)sqlite3_column_text(s, 0), (guint32)sqlite3_column_int64(s, 1));
		sqlite3_finalize(s);
		return b;
	}
	if (b) {
		s = prep(db, "UPDATE bodies SET at=? WHERE msg=? AND at<253402300799");
		sqlite3_bind_int64(s, 1, g_get_real_time() / G_USEC_PER_SEC);
		sqlite3_bind_int64(s, 2, msg);
		run(s);
		sqlite3_finalize(s);
	}
	return b;
}

static void put_body(sqlite3 *db, gint64 msg, GBytes *raw, gint64 at)
{
	gsize n;
	const void *d = g_bytes_get_data(raw, &n);
	sqlite3_stmt *s = prep(db, "INSERT OR REPLACE INTO bodies(msg, raw, at) VALUES(?,?,?)");
	sqlite3_bind_int64(s, 1, msg);
	sqlite3_bind_blob(s, 2, d ? d : "", (int)n, SQLITE_TRANSIENT);
	sqlite3_bind_int64(s, 3, at);
	run(s);
	sqlite3_finalize(s);
}

void store_put_body(sqlite3 *db, gint64 msg, GBytes *raw)
{
	if (g_bytes_get_size(raw) > MAX_BODY)
		return;
	put_body(db, msg, raw, g_get_real_time() / G_USEC_PER_SEC);
	exec(db, "DELETE FROM bodies WHERE msg NOT IN (SELECT msg FROM bodies ORDER BY at DESC LIMIT " KEEP_BODIES ")");
}

GArray *store_thread(sqlite3 *db, gint64 thread, const gint64 *folders, int n)
{
	GArray *a = g_array_new(FALSE, FALSE, sizeof(gint64));
	GString *q = g_string_new("SELECT id FROM msgs WHERE thread=? AND (flags & 1024)=0 AND folder IN (");
	for (int i = 0; i < n; i++)
		g_string_append_printf(q, "%s%" G_GINT64_FORMAT, i ? "," : "", folders[i]);
	g_string_append(q, ") ORDER BY date DESC, uid DESC LIMIT 200");
	sqlite3_stmt *s = prep(db, q->str);
	sqlite3_bind_int64(s, 1, thread);
	while (s && sqlite3_step(s) == SQLITE_ROW) {
		gint64 id = sqlite3_column_int64(s, 0);
		g_array_append_val(a, id);
	}
	sqlite3_finalize(s);
	g_string_free(q, TRUE);
	return a;
}

int store_unseen(sqlite3 *db, const gint64 *folders, int n)
{
	int total = 0;
	sqlite3_stmt *s = prep(db, "SELECT unseen FROM folders WHERE id=?");
	for (int i = 0; i < n; i++) {
		sqlite3_reset(s);
		sqlite3_bind_int64(s, 1, folders[i]);
		if (sqlite3_step(s) == SQLITE_ROW)
			total += sqlite3_column_int(s, 0);
	}
	sqlite3_finalize(s);
	return total;
}

GPtrArray *store_recent_addresses(sqlite3 *db, int max)
{
	GPtrArray *out = g_ptr_array_new_with_free_func(g_free);
	GHashTable *seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	/* the people written to first, then those who wrote */
	sqlite3_stmt *s = prep(db, "SELECT to_list, cc_list FROM msgs WHERE folder IN (SELECT id FROM folders WHERE role=3)"
				   " ORDER BY date DESC LIMIT 2000");
	while (sqlite3_step(s) == SQLITE_ROW && (int)out->len < max) {
		for (int c = 0; c < 2; c++) {
			const char *t = (const char *)sqlite3_column_text(s, c);
			GPtrArray *l = addr_parse(t);
			for (guint i = 0; i < l->len; i++) {
				Addr *a = l->pdata[i];
				char *k = g_ascii_strdown(a->addr, -1);
				if (!g_hash_table_contains(seen, k)) {
					g_hash_table_add(seen, k);
					g_ptr_array_add(out, addr_format(a));
				} else {
					g_free(k);
				}
			}
			addr_list_free(l);
		}
	}
	sqlite3_finalize(s);
	s = prep(db, "SELECT from_name, from_addr FROM msgs WHERE from_addr IS NOT NULL GROUP BY lower(from_addr)"
		     " ORDER BY COUNT(*) DESC LIMIT ?");
	sqlite3_bind_int(s, 1, max);
	while (sqlite3_step(s) == SQLITE_ROW && (int)out->len < max) {
		Addr a = {(char *)sqlite3_column_text(s, 0), (char *)sqlite3_column_text(s, 1)};
		char *k = g_ascii_strdown(a.addr, -1);
		if (!g_hash_table_contains(seen, k)) {
			g_hash_table_add(seen, k);
			g_ptr_array_add(out, addr_format(&a));
		} else {
			g_free(k);
		}
	}
	sqlite3_finalize(s);
	g_hash_table_unref(seen);
	return out;
}

/* ---- What Mail has still to do ---- */

/* A message as a row of FOLDER: what the list shows, read from the message itself (in the caller's transaction). DATE: when it
 * came, or 0 for the date it bears. TEXT, if it's asked for: its words. */
gint64 store_add_here(sqlite3 *db, gint64 folder, guint32 uid, int flags, GBytes *raw, gint64 date, char **text)
{
	Message *m = mime_parse(raw);
	ImapHeader *h = g_new0(ImapHeader, 1);
	h->uid = uid;
	h->flags = flags;
	h->date = date ? date : m->date;
	h->size = (gint64)g_bytes_get_size(raw);
	GPtrArray *from = addr_parse(m->from);
	if (from->len) {
		h->from_name = g_strdup(((Addr *)from->pdata[0])->name);
		h->from_addr = g_strdup(((Addr *)from->pdata[0])->addr);
	}
	addr_list_free(from);
	h->to_list = g_strdup(m->to);
	h->cc_list = g_strdup(m->cc);
	h->reply_to = g_strdup(m->reply_to);
	h->subject = g_strdup(m->subject);
	h->msgid = g_strdup(m->msgid);
	h->in_reply_to = g_strdup(m->in_reply_to);
	h->refs = g_strdup(m->refs);
	gboolean html = FALSE;
	const Part *p = mime_best_text(m, FALSE, &html);
	char *t = p ? mime_part_text(p) : NULL;
	if (t && html) {
		char *x = html_to_text(t, strlen(t));
		g_free(t);
		t = x;
	}
	h->preview = t ? make_preview(t, 220) : NULL;
	if (text)
		*text = g_steal_pointer(&t);
	g_free(t);
	GPtrArray *att = g_ptr_array_new(), *hs = g_ptr_array_new_with_free_func((GDestroyNotify)imap_header_free);
	mime_attachments(m, att);
	h->attach = att->len > 0;
	g_ptr_array_free(att, TRUE);
	mime_free(m);
	g_ptr_array_add(hs, h);
	add_headers(db, folder, hs);
	g_ptr_array_free(hs, TRUE);
	sqlite3_stmt *s = prep(db, "SELECT id FROM msgs WHERE folder=? AND uid=?");
	sqlite3_bind_int64(s, 1, folder);
	sqlite3_bind_int64(s, 2, uid);
	gint64 id = sqlite3_step(s) == SQLITE_ROW ? sqlite3_column_int64(s, 0) : 0;
	sqlite3_finalize(s);
	return id;
}

/* The message UID of ACCT has come again, and there's more of it than was here: its row says so, in the mailbox it's in (FOLDER), with
 * its marks. -> store_add_here */
gint64 store_renew_here(sqlite3 *db, const char *acct, guint32 uid, GBytes *raw, gint64 date, gint64 *folder, char **text)
{
	sqlite3_stmt *s = prep(db, "SELECT m.id, m.folder, m.flags FROM msgs m, folders f WHERE f.account=? AND m.folder=f.id AND m.uid=?");
	sqlite3_bind_text(s, 1, acct, -1, SQLITE_TRANSIENT);
	sqlite3_bind_int64(s, 2, uid);
	gint64 id = store_row(s, NULL) ? sqlite3_column_int64(s, 0) : 0;
	*folder = id ? sqlite3_column_int64(s, 1) : 0;
	int flags = id ? sqlite3_column_int(s, 2) : 0;
	sqlite3_finalize(s);
	if (!id)
		return 0;
	op_exec(db, "DELETE FROM bodies WHERE msg=?", id);
	op_exec(db, "DELETE FROM msgs WHERE id=?", id);
	gint64 made = store_add_here(db, *folder, uid, flags, raw, date, text);
	/* (the same row, so whoever's looking at it still is) */
	s = prep(db, "UPDATE msgs SET id=? WHERE id=?");
	sqlite3_bind_int64(s, 1, id);
	sqlite3_bind_int64(s, 2, made);
	run(s);
	sqlite3_finalize(s);
	return made ? id : 0;
}

/* As store_add_here, and nothing is kept: only to see whether RAW can be read. */
void store_try_here(GBytes *raw, gint64 date)
{
	sqlite3 *db = NULL;
	char *text = NULL;
	if (sqlite3_open(":memory:", &db) == SQLITE_OK && exec(db, SCHEMA))
		store_add_here(db, 1, 1, 0, raw, date, &text);
	g_free(text);
	sqlite3_close(db);
}

/* Messages of ACCT that are out of sight, as if on their way somewhere, though nothing that's to be done says so (something went
 * wrong at the wrong moment), are seen again. FALSE: that couldn't be done. */
gboolean store_show_hidden(sqlite3 *db, const char *acct)
{
	if (!store_begin(db))
		return FALSE;
	/* (3, 4 and 6 are about messages by what they're called: whatever they mean, they're done first) */
	sqlite3_stmt *s = prep(db, "SELECT m.id, m.folder FROM msgs m, folders f WHERE f.account=?1 AND m.folder=f.id AND (m.flags & 1024)!=0"
				   " AND m.uid<4026531840 AND NOT EXISTS (SELECT 1 FROM ops o WHERE o.account=?1 AND (o.kind IN (3, 4, 6)"
				   " OR (o.folder=m.folder AND instr(',' || o.uids || ',', ',' || m.uid || ','))))");
	sqlite3_bind_text(s, 1, acct, -1, SQLITE_TRANSIENT);
	GArray *ids = g_array_new(FALSE, FALSE, sizeof(gint64)), *in = g_array_new(FALSE, FALSE, sizeof(gint64));
	while (store_row(s, NULL)) {
		gint64 id = sqlite3_column_int64(s, 0), folder = sqlite3_column_int64(s, 1);
		g_array_append_val(ids, id);
		g_array_append_val(in, folder);
	}
	sqlite3_finalize(s);
	for (guint i = 0; i < ids->len; i++) {
		op_exec(db, "UPDATE msgs SET flags=flags & ~1024 WHERE id=?", g_array_index(ids, gint64, i));
		if (i + 1 == ids->len || g_array_index(in, gint64, i) != g_array_index(in, gint64, i + 1))
			store_folder_recount(db, g_array_index(in, gint64, i));
	}
	if (ids->len)
		dbg("%s: %u messages were out of sight for no reason", acct, ids->len);
	g_array_unref(ids);
	g_array_unref(in);
	return store_commit(db);
}

/* A message that's only here so far, its text in the store with it. */
static gint64 add_local(sqlite3 *db, gint64 folder, guint32 uid, int flags, GBytes *raw)
{
	gint64 id = store_add_here(db, folder, uid, flags, raw, 0, NULL);
	if (id)
		put_body(db, id, raw, KEEP_AT);
	return id;
}

gint64 store_outbox(sqlite3 *db, const char *acct, gboolean make)
{
	gint64 id = store_folder_role(db, acct, ROLE_OUTBOX);
	if (id || !make)
		return id;
	/* ("*" can't be in a mailbox's name: never one of the server's) */
	sqlite3_stmt *s = prep(db, "INSERT OR IGNORE INTO folders(account, path, name, delim, role) VALUES(?,'*outbox*','Outbox','',?)");
	sqlite3_bind_text(s, 1, acct, -1, SQLITE_TRANSIENT);
	sqlite3_bind_int(s, 2, ROLE_OUTBOX);
	run(s);
	sqlite3_finalize(s);
	return store_folder_role(db, acct, ROLE_OUTBOX);
}

void op_free(Op *o)
{
	if (!o)
		return;
	g_free(o->account);
	if (o->uids)
		g_array_unref(o->uids);
	g_free(o->key);
	g_free(o->rcpts);
	g_free(o->error);
	g_free(o->note);
	if (o->raw)
		g_bytes_unref(o->raw);
	g_free(o);
}

#define OP_COLS "id, account, kind, folder, dest, uids, adding, flags, role, local, key, rcpts, raw, orig, orig_flag, error, state, tries, next_at, since, note, told"

static Op *op_row(sqlite3_stmt *s)
{
	Op *o = g_new0(Op, 1);
	o->id = sqlite3_column_int64(s, 0);
	o->account = col_str(s, 1);
	o->kind = sqlite3_column_int(s, 2);
	o->folder = sqlite3_column_int64(s, 3);
	o->dest = sqlite3_column_int64(s, 4);
	const char *u = (const char *)sqlite3_column_text(s, 5);
	o->uids = g_array_new(FALSE, FALSE, sizeof(guint32));
	while (u && *u) {
		char *end;
		guint32 v = (guint32)g_ascii_strtoull(u, &end, 10);
		if (end == u)
			break;
		g_array_append_val(o->uids, v);
		u = *end ? end + 1 : end;
	}
	o->add = sqlite3_column_int(s, 6);
	o->flags = sqlite3_column_int(s, 7);
	o->role = sqlite3_column_int(s, 8);
	o->local = sqlite3_column_int64(s, 9);
	o->key = col_str(s, 10);
	o->rcpts = col_str(s, 11);
	if (sqlite3_column_type(s, 12) == SQLITE_BLOB)
		o->raw = g_bytes_new(sqlite3_column_blob(s, 12), sqlite3_column_bytes(s, 12));
	o->orig = sqlite3_column_int64(s, 13);
	o->orig_flag = sqlite3_column_int(s, 14);
	o->error = col_str(s, 15);
	o->state = sqlite3_column_int(s, 16);
	o->tries = sqlite3_column_int(s, 17);
	o->next_at = sqlite3_column_int64(s, 18);
	o->since = sqlite3_column_int64(s, 19);
	o->note = col_str(s, 20);
	o->told = sqlite3_column_int(s, 21);
	return o;
}

/* The first thing to do for an account that hasn't been refused: a message to send after the op AFTER, whose
 * time to be tried again has come, that isn't being sent and can't have been already; or anything else (one
 * being done as well: they go in order). */
Op *store_op_next(sqlite3 *db, const char *acct, gboolean send, gint64 after)
{
	sqlite3_stmt *s = prep(db, send ? "SELECT " OP_COLS " FROM ops WHERE account=? AND kind=5 AND error IS NULL AND busy=0"
					  " AND state=0 AND id>? AND next_at<=? ORDER BY id LIMIT 1"
					: "SELECT " OP_COLS " FROM ops WHERE account=? AND kind!=5 AND error IS NULL AND id>?"
					  " AND next_at<=? ORDER BY id LIMIT 1");
	sqlite3_bind_text(s, 1, acct, -1, SQLITE_TRANSIENT);
	sqlite3_bind_int64(s, 2, after);
	sqlite3_bind_int64(s, 3, g_get_real_time() / G_USEC_PER_SEC);
	Op *o = sqlite3_step(s) == SQLITE_ROW ? op_row(s) : NULL;
	sqlite3_finalize(s);
	return o;
}

/* When the next message to send is due to be tried (0: there's none waiting; the past: now). */
gint64 store_send_due(sqlite3 *db, const char *acct)
{
	sqlite3_stmt *s = prep(db, "SELECT MIN(MAX(next_at, 1)) FROM ops WHERE account=? AND kind=5 AND error IS NULL AND busy=0 AND state=0");
	sqlite3_bind_text(s, 1, acct, -1, SQLITE_TRANSIENT);
	gint64 at = sqlite3_step(s) == SQLITE_ROW ? sqlite3_column_int64(s, 0) : 0;
	sqlite3_finalize(s);
	return at;
}

Op *store_op(sqlite3 *db, gint64 id)
{
	sqlite3_stmt *s = prep(db, "SELECT " OP_COLS " FROM ops WHERE id=?");
	sqlite3_bind_int64(s, 1, id);
	Op *o = sqlite3_step(s) == SQLITE_ROW ? op_row(s) : NULL;
	sqlite3_finalize(s);
	return o;
}

Op *store_op_for_local(sqlite3 *db, gint64 msg)
{
	sqlite3_stmt *s = prep(db, "SELECT " OP_COLS " FROM ops WHERE local=? LIMIT 1");
	sqlite3_bind_int64(s, 1, msg);
	Op *o = sqlite3_step(s) == SQLITE_ROW ? op_row(s) : NULL;
	sqlite3_finalize(s);
	return o;
}

static int count_ops(sqlite3 *db, const char *sql, const char *acct)
{
	sqlite3_stmt *s = prep(db, sql);
	if (acct)
		sqlite3_bind_text(s, 1, acct, -1, SQLITE_TRANSIENT);
	int n = sqlite3_step(s) == SQLITE_ROW ? sqlite3_column_int(s, 0) : 0;
	sqlite3_finalize(s);
	return n;
}

int store_only_here(sqlite3 *db, const char *acct)
{
	return count_ops(db, "SELECT COUNT(*) FROM ops WHERE account=? AND kind IN (3, 5)", acct);
}

gboolean store_knows_account(sqlite3 *db, const char *acct)
{
	return count_ops(db, "SELECT EXISTS (SELECT 1 FROM folders WHERE account=?1) + EXISTS (SELECT 1 FROM ops WHERE account=?1)", acct) > 0 || popbox_has(acct);
}

int store_ops_waiting(sqlite3 *db, const char *acct, gboolean send)
{
	if (acct)
		return count_ops(db, send ? "SELECT COUNT(*) FROM ops WHERE account=? AND kind=5 AND error IS NULL AND state=0"
					  : "SELECT COUNT(*) FROM ops WHERE account=? AND kind!=5 AND error IS NULL", acct);
	return count_ops(db, send ? "SELECT COUNT(*) FROM ops WHERE kind=5 AND error IS NULL AND state=0"
				  : "SELECT COUNT(*) FROM ops WHERE kind!=5 AND error IS NULL", NULL);
}

static gint64 insert_op(sqlite3 *db, const Op *o)
{
	GString *u = g_string_new(NULL);
	for (guint i = 0; o->uids && i < o->uids->len; i++)
		g_string_append_printf(u, "%s%u", i ? "," : "", g_array_index(o->uids, guint32, i));
	sqlite3_stmt *s = prep(db, "INSERT INTO ops(account, kind, folder, dest, uids, adding, flags, role, local, key, rcpts, raw,"
				   " orig, orig_flag, since, state, note) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)");
	sqlite3_bind_text(s, 1, o->account, -1, SQLITE_TRANSIENT);
	sqlite3_bind_int(s, 2, o->kind);
	sqlite3_bind_int64(s, 3, o->folder);
	sqlite3_bind_int64(s, 4, o->dest);
	sqlite3_bind_text(s, 5, u->str, -1, SQLITE_TRANSIENT);
	sqlite3_bind_int(s, 6, o->add);
	sqlite3_bind_int(s, 7, o->flags);
	sqlite3_bind_int(s, 8, o->role);
	sqlite3_bind_int64(s, 9, o->local);
	sqlite3_bind_text(s, 10, o->key, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(s, 11, o->rcpts, -1, SQLITE_TRANSIENT);
	if (o->raw) {
		gsize n;
		const void *d = g_bytes_get_data(o->raw, &n);
		sqlite3_bind_blob(s, 12, d ? d : "", (int)n, SQLITE_TRANSIENT);
	}
	sqlite3_bind_int64(s, 13, o->orig);
	sqlite3_bind_int(s, 14, o->orig_flag);
	sqlite3_bind_int64(s, 15, g_get_real_time() / G_USEC_PER_SEC);
	sqlite3_bind_int(s, 16, o->state);
	sqlite3_bind_text(s, 17, o->note, -1, SQLITE_TRANSIENT);
	gboolean ok = run(s);
	sqlite3_finalize(s);
	g_string_free(u, TRUE);
	return ok ? sqlite3_last_insert_rowid(db) : 0;
}

/* A thing to do, kept. One with a message of its own (to send, or a draft) shows it in FOLDER until it's
 * done. 0: it couldn't be kept (the disk is full, say), and nothing has changed. */
gint64 store_op_add(sqlite3 *db, Op *o, gint64 show_in, int show_flags)
{
	if (!store_on_disk(db))
		return 0;
	durable(db, TRUE);
	gint64 id = 0;
	if (store_begin(db)) {
		/* (the message goes in with LOCAL, below: the whole of a row that changes is written, and this one can be 20 MB) */
		GBytes *raw = o->raw;
		if (show_in)
			o->raw = NULL;
		id = insert_op(db, o);
		o->raw = raw;
		if (id && show_in && raw) {
			gsize n;
			const void *d = g_bytes_get_data(raw, &n);
			o->local = add_local(db, show_in, LOCAL_UID + (guint32)(id & 0x0fffffff), show_flags, raw);
			sqlite3_stmt *s = prep(db, "UPDATE ops SET local=?, raw=? WHERE id=?");
			sqlite3_bind_int64(s, 1, o->local);
			sqlite3_bind_blob(s, 2, d ? d : "", (int)n, SQLITE_STATIC);
			sqlite3_bind_int64(s, 3, id);
			run(s);
			sqlite3_finalize(s);
			if (!o->local)
				tx_failed = TRUE;
			store_folder_recount(db, show_in);
		}
		if (!store_commit(db))
			id = 0;
	}
	durable(db, FALSE);
	return id;
}

static void op_exec(sqlite3 *db, const char *sql, gint64 id)
{
	sqlite3_stmt *s = prep(db, sql);
	sqlite3_bind_int64(s, 1, id);
	run(s);
	sqlite3_finalize(s);
}

/* Done (or not wanted any more): the op, and the message that was only here for it. FALSE: it wasn't there any
 * more, or it still is (it couldn't be written). */
gboolean store_op_done(sqlite3 *db, gint64 id)
{
	if (!store_begin(db))
		return FALSE;
	op_exec(db, "DELETE FROM bodies WHERE msg IN (SELECT m.id FROM msgs m, ops o WHERE o.id=? AND m.id=o.local AND m.uid>=4026531840)", id);
	op_exec(db, "DELETE FROM msgs WHERE uid>=4026531840 AND id=(SELECT local FROM ops WHERE id=? AND local!=0)", id);
	op_exec(db, "DELETE FROM ops WHERE id=?", id);
	gboolean was = sqlite3_changes(db) > 0;
	return store_commit(db) && was;
}

/* Taken back, or refused: it's forgotten, and the messages of it that were out of sight are seen again, in one step. FALSE: it
 * couldn't be written, and all is as it was. */
gboolean store_op_undo(sqlite3 *db, gint64 id, gint64 folder, const GArray *uids)
{
	if (!store_begin(db))
		return FALSE;
	op_exec(db, "DELETE FROM ops WHERE id=?", id);
	sqlite3_stmt *s = prep(db, "UPDATE msgs SET flags=flags&~1024 WHERE folder=? AND uid=?");
	for (guint i = 0; uids && i < uids->len; i++) {
		sqlite3_reset(s);
		sqlite3_bind_int64(s, 1, folder);
		sqlite3_bind_int64(s, 2, g_array_index(uids, guint32, i));
		run(s);
	}
	sqlite3_finalize(s);
	if (!store_commit(db))
		return FALSE;
	store_folder_recount(db, folder);
	return TRUE;
}

/* A draft is on the server: what's left to do is to take its earlier savings away (all but UID). */
gboolean store_op_tidy(sqlite3 *db, gint64 id, gint64 folder, guint32 uid)
{
	if (!store_begin(db))
		return FALSE;
	op_exec(db, "DELETE FROM bodies WHERE msg IN (SELECT m.id FROM msgs m, ops o WHERE o.id=? AND m.id=o.local AND m.uid>=4026531840)", id);
	op_exec(db, "DELETE FROM msgs WHERE uid>=4026531840 AND id=(SELECT local FROM ops WHERE id=? AND local!=0)", id);
	sqlite3_stmt *s = prep(db, "UPDATE ops SET kind=4, adding=1, uids='', local=0, raw=NULL, busy=0, state=0, folder=?, flags=? WHERE id=?");
	sqlite3_bind_int64(s, 1, folder);
	sqlite3_bind_int64(s, 2, uid);
	sqlite3_bind_int64(s, 3, id);
	run(s);
	sqlite3_finalize(s);
	return store_commit(db);
}

/* The server refused it: kept, with its words, until it's tried again (or taken away). */
void store_op_error(sqlite3 *db, gint64 id, const char *error)
{
	sqlite3_stmt *s = prep(db, "UPDATE ops SET error=?, busy=0 WHERE id=?");
	sqlite3_bind_text(s, 1, error, -1, SQLITE_TRANSIENT);
	sqlite3_bind_int64(s, 2, id);
	run(s);
	sqlite3_finalize(s);
}

/* What was refused, or put off, once more. Not a message that may have been sent already: that's for a person
 * to say (store_op_resend). */
void store_ops_retry(sqlite3 *db, const char *acct)
{
	sqlite3_stmt *s = prep(db, "UPDATE ops SET error=NULL, next_at=0 WHERE account=? AND state!=2");
	sqlite3_bind_text(s, 1, acct, -1, SQLITE_TRANSIENT);
	run(s);
	sqlite3_finalize(s);
}

/* It's about to be the server's: a message whose last line goes next, or a copy to be put in a mailbox. On
 * the disk before it is, so that if we never hear whether the server took it, that's known. FALSE: it
 * couldn't be written, and it mustn't go. */
gboolean store_op_handing(sqlite3 *db, gint64 id)
{
	durable(db, TRUE);
	gboolean ok = FALSE;
	if (store_begin(db)) {
		op_exec(db, "UPDATE ops SET state=1 WHERE id=?", id);
		gboolean was = sqlite3_changes(db) > 0;
		ok = store_commit(db) && was;
	}
	durable(db, FALSE);
	return ok;
}

/* The server said no after all: it hasn't got it. FALSE: that couldn't be written (it stays "may have been"). */
gboolean store_op_not_handed(sqlite3 *db, gint64 id)
{
	tx_failed = FALSE;
	op_exec(db, "UPDATE ops SET state=0 WHERE id=?", id);
	return !tx_failed;
}

/* It may have been sent, and nobody can tell from here. It's never sent again by itself. */
gboolean store_op_unknown(sqlite3 *db, gint64 id, const char *why)
{
	tx_failed = FALSE;
	sqlite3_stmt *s = prep(db, "UPDATE ops SET state=2, busy=0, note=? WHERE id=?");
	sqlite3_bind_text(s, 1, why, -1, SQLITE_TRANSIENT);
	sqlite3_bind_int64(s, 2, id);
	run(s);
	sqlite3_finalize(s);
	return !tx_failed;
}

/* (someone has said so) the same message, with the same Message-ID, once more */
gboolean store_op_resend(sqlite3 *db, gint64 id)
{
	tx_failed = FALSE;
	op_exec(db, "UPDATE ops SET state=0, busy=0, error=NULL, note=NULL, next_at=0, tries=0 WHERE id=? AND state=2", id);
	return !tx_failed;
}

/* Not now, the server says (its reason: WHY): again after a while, longer each time. The message stays. */
void store_op_later(sqlite3 *db, const Op *o, const char *why)
{
	static const int minutes[] = {1, 5, 15, 30, 60, 120, 240};
	gint64 wait = minutes[MIN(o->tries, (int)G_N_ELEMENTS(minutes) - 1)] * 60;
	sqlite3_stmt *s = prep(db, "UPDATE ops SET busy=0, tries=tries+1, next_at=?, note=? WHERE id=?");
	sqlite3_bind_int64(s, 1, g_get_real_time() / G_USEC_PER_SEC + wait);
	sqlite3_bind_text(s, 2, why, -1, SQLITE_TRANSIENT);
	sqlite3_bind_int64(s, 3, o->id);
	run(s);
	sqlite3_finalize(s);
}

void store_op_told(sqlite3 *db, gint64 id)
{
	op_exec(db, "UPDATE ops SET told=1 WHERE id=?", id);
}

/* Being sent (so it can't be edited or taken back). FALSE: it's gone, or it is already. */
gboolean store_op_busy(sqlite3 *db, gint64 id, gboolean busy)
{
	sqlite3_stmt *s = prep(db, busy ? "UPDATE ops SET busy=1 WHERE id=? AND busy=0" : "UPDATE ops SET busy=0 WHERE id=?");
	sqlite3_bind_int64(s, 1, id);
	run(s);
	gboolean ok = sqlite3_changes(db) > 0;
	sqlite3_finalize(s);
	return ok;
}

/* As Mail starts: nothing is being sent. A message that was being handed over when Mail stopped may have
 * been sent, so it waits for a word; anything else that was refused is tried once more. (If this can't be
 * written, one half handed over is still never picked: store_op_next wants state 0.) */
void store_ops_idle(sqlite3 *db)
{
	if (!store_begin(db))
		return;
	tx_failed |= !exec(db, "UPDATE ops SET state=2, note='Mail stopped just as this message was handed to the mail server.'"
			       " WHERE kind=5 AND state=1");
	tx_failed |= !exec(db, "UPDATE ops SET busy=0, error=NULL");
	store_commit(db);
}

/* A message that may have been sent, that nobody has been asked about yet (its row, or 0). */
gint64 store_ask_about(sqlite3 *db)
{
	sqlite3_stmt *s = prep(db, "SELECT local FROM ops WHERE kind=5 AND state=2 AND told=0 ORDER BY id LIMIT 1");
	gint64 id = sqlite3_step(s) == SQLITE_ROW ? sqlite3_column_int64(s, 0) : 0;
	sqlite3_finalize(s);
	return id;
}

/* The drafts KEY (a Message-ID) not on the server yet, but the op BUT: forgotten, for a newer one or because
 * it's sent. */
void store_drop_drafts(sqlite3 *db, const char *acct, const char *key, gint64 but)
{
	GArray *ids = g_array_new(FALSE, FALSE, sizeof(gint64));
	sqlite3_stmt *s = prep(db, "SELECT id FROM ops WHERE account=? AND key=? AND kind=3 AND role=2 AND id!=?");
	sqlite3_bind_text(s, 1, acct, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(s, 2, key, -1, SQLITE_TRANSIENT);
	sqlite3_bind_int64(s, 3, but);
	while (sqlite3_step(s) == SQLITE_ROW) {
		gint64 id = sqlite3_column_int64(s, 0);
		g_array_append_val(ids, id);
	}
	sqlite3_finalize(s);
	for (guint i = 0; i < ids->len; i++)
		store_op_done(db, g_array_index(ids, gint64, i));
	g_array_unref(ids);
}

/* A message that was only here is on the server now: the same row, with its UID there. */
void store_local_arrived(sqlite3 *db, gint64 msg, gint64 folder, guint32 uid)
{
	store_begin(db);
	/* (the server's own row may have come first) */
	sqlite3_stmt *s = prep(db, "DELETE FROM msgs WHERE folder=? AND uid=? AND id!=?");
	sqlite3_bind_int64(s, 1, folder);
	sqlite3_bind_int64(s, 2, uid);
	sqlite3_bind_int64(s, 3, msg);
	run(s);
	sqlite3_finalize(s);
	s = prep(db, "UPDATE msgs SET folder=?, uid=? WHERE id=?");
	sqlite3_bind_int64(s, 1, folder);
	sqlite3_bind_int64(s, 2, uid);
	sqlite3_bind_int64(s, 3, msg);
	run(s);
	sqlite3_finalize(s);
	s = prep(db, "UPDATE bodies SET at=? WHERE msg=?");
	sqlite3_bind_int64(s, 1, g_get_real_time() / G_USEC_PER_SEC);
	sqlite3_bind_int64(s, 2, msg);
	run(s);
	sqlite3_finalize(s);
	store_commit(db);
}

/* Moved or deleted here (or not, after all: undone, or refused): out of sight till the server has done it. */
void store_set_gone(sqlite3 *db, gint64 folder, const guint32 *uids, guint n, gboolean gone)
{
	store_begin(db);
	sqlite3_stmt *s = prep(db, gone ? "UPDATE msgs SET flags=flags|1024 WHERE folder=? AND uid=?"
				       : "UPDATE msgs SET flags=flags&~1024 WHERE folder=? AND uid=?");
	for (guint i = 0; i < n; i++) {
		sqlite3_reset(s);
		sqlite3_bind_int64(s, 1, folder);
		sqlite3_bind_int64(s, 2, uids[i]);
		run(s);
	}
	sqlite3_finalize(s);
	store_commit(db);
	store_folder_recount(db, folder);
}

/* The server's copies of the message with this Message-ID, in FOLDER. HIDDEN: those as well that are out of sight, because they're
 * on their way out of it. */
GArray *store_uids_of(sqlite3 *db, gint64 folder, const char *msgid, gboolean hidden)
{
	GArray *a = g_array_new(FALSE, FALSE, sizeof(guint32));
	sqlite3_stmt *s = prep(db, hidden ? "SELECT uid FROM msgs WHERE msgid=? AND folder=? AND uid<4026531840 ORDER BY uid"
					  : "SELECT uid FROM msgs WHERE msgid=? AND folder=? AND uid<4026531840 AND (flags & 1024)=0 ORDER BY uid");
	sqlite3_bind_text(s, 1, msgid, -1, SQLITE_TRANSIENT);
	sqlite3_bind_int64(s, 2, folder);
	while (msgid && *msgid && store_row(s, NULL)) {
		guint32 u = (guint32)sqlite3_column_int64(s, 0);
		g_array_append_val(a, u);
	}
	sqlite3_finalize(s);
	return a;
}

/* Sent. In one step, so it's never sent twice and never lost: it leaves the Outbox, and becomes a copy to put
 * in Sent (KEEP_COPY; not where the provider keeps its own) and a mark on the message it answers. FALSE: that
 * couldn't be written, and it's in the Outbox as it was, to be treated as one that may have been sent. */
gboolean store_op_sent(sqlite3 *db, Op *o, gboolean keep_copy)
{
	gint64 outbox = store_folder_role(db, o->account, ROLE_OUTBOX), sent = store_folder_role(db, o->account, ROLE_SENT);
	Msg *m = o->orig ? store_msg(db, o->orig) : NULL;
	durable(db, TRUE);
	if (!store_begin(db)) {
		durable(db, FALSE);
		msg_free(m);
		return FALSE;
	}
	if (keep_copy) {
		sqlite3_stmt *s = prep(db, "UPDATE ops SET kind=3, role=3, flags=1, busy=0, state=0, tries=0, next_at=0, note=NULL, error=NULL WHERE id=?");
		sqlite3_bind_int64(s, 1, o->id);
		run(s);
		sqlite3_finalize(s);
		if (sent) {
			s = prep(db, "UPDATE msgs SET folder=? WHERE id=?");
			sqlite3_bind_int64(s, 1, sent);
			sqlite3_bind_int64(s, 2, o->local);
			run(s);
			sqlite3_finalize(s);
		}
	} else {
		op_exec(db, "DELETE FROM bodies WHERE msg=(SELECT local FROM ops WHERE id=? AND local!=0)", o->id);
		op_exec(db, "DELETE FROM msgs WHERE uid>=4026531840 AND id=(SELECT local FROM ops WHERE id=? AND local!=0)", o->id);
		op_exec(db, "DELETE FROM ops WHERE id=?", o->id);
	}
	if (m) {
		store_set_flags(db, m->id, m->flags | o->orig_flag);
		if (m->uid < LOCAL_UID) {
			Op mark = {.account = o->account, .kind = OP_FLAGS, .folder = m->folder, .add = TRUE, .flags = o->orig_flag};
			mark.uids = g_array_new(FALSE, FALSE, sizeof(guint32));
			g_array_append_val(mark.uids, m->uid);
			insert_op(db, &mark);
			g_array_unref(mark.uids);
		}
	}
	gboolean ok = store_commit(db);
	durable(db, FALSE);
	msg_free(m);
	if (outbox)
		store_folder_recount(db, outbox);
	if (sent)
		store_folder_recount(db, sent);
	return ok;
}
