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
 * (popbox_prepare), and isn't kept twice when the server offers it again. What's then found to be here already isn't deleted
 * but put into the folder found-again/, for 30 days: nothing that is found is ever thrown away on Mail's own judgement. No file is
 * ever given a name that another one has.
 *
 * What can't be read isn't taken for what isn't there. A list that breaks off (the store damaged, the disk failing for a moment)
 * is no reason to do anything to what it doesn't mention.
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
 * same name) and the server told once more. No message is removed that isn't in a file here and in the list, or was deleted here by
 * hand; nor one that came with another length than the server's list has for it (came_whole): of that, there may be more there.
 * What came shorter is asked for again.
 *
 * A message that Mail can't read, and that ends it. Its file is here by then, so it would end Mail each time it starts. The number
 * of what's being read is therefore in the file "reading" while that lasts; if it's still there when Mail starts, the message is
 * read by a Mail that does nothing else, and if that comes to grief too, the file goes into the folder set-aside/ and stays there
 * (after_a_fall).
 *
 * The file goes before the store forgets it when a message is deleted for good; what's to be done stays written down (store.c's
 * ops) until both have happened. */
#include "mail.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <glib/gstdio.h>
#include <openssl/evp.h>
#include "g4tr.h"

#define BATCH 25                        /* messages saved in one go, */
#define BATCH_BYTES (4 << 20)           /* or so many bytes, */
#define BATCH_US (3 * G_USEC_PER_SEC)   /* or after so long: whichever comes first */
#define DAY 86400
#define REMEMBER (90 * DAY)             /* what's no longer on the server is remembered so long, in case it comes back, */
#define EARLIER_SERVER (3650LL * DAY)   /* and so much longer if it's the account that has another server now */
#define REMOVE_MOST 250                 /* so many are removed there before a QUIT: a line that breaks undoes no more */
#define TELL_MOST 10                    /* a server that keeps what it was told to remove is told so often */
#define TROUBLE_MOST 3                  /* a message that can't be fetched is tried so often, until something else changes there */
#define KEEP_FOUND 30                   /* what was found to be here twice is kept so many days */
#define NEW_DAY (20 * 3600)             /* a visit so long after another is on another day */
#define LOOK_AGAIN ((gint64)3600 * G_USEC_PER_SEC)   /* the whole list, even if nothing seems to have changed */
#define WORDS_MOST (128 << 10)
#define NO_CLOCK 1735689600             /* (2025: a clock that says less hasn't been set) */
#define FOUND "found-again"
#define ASIDE "set-aside"
#define TRY_MOST 180                    /* seconds to read one message (an old Mac that has just started, and a slow disk) */
#define MARK 11                         /* "reading": a line for each number, so long */

/* popped.part: did all of the message come? 0: yes. */
enum {
	PART_ASIDE = -2,        /* (this number is in the SQL below) yes, but Mail can't read it: it's in set-aside/ */
	PART_UNSURE = -1,       /* there's no telling: the server has another length for it, though not a greater one */
	PART_MOST = 10,         /* 1 to 10: no, and it was fetched so often. (Then it isn't asked for any more) */
	PART_LITTLE = 100,      /* that much is added if it's less than a tenth that's missing: */
	LITTLE_MOST = 10,       /* where more messages than these are like that, it's only how the server counts */
};

struct PopBox {
	Account *a;             /* (the caller's) */
	sqlite3 *db, *words;
	gboolean no_words;
	GArray *unread;         /* guint32: messages whose words aren't in yet, the newest last; NULL: not looked at */
	gint64 copy_op;         /* a draft or copy (its op) that's in a file already, */
	guint32 copy_uid;       /* this one, though the store couldn't take it */
	gboolean tidied;
	int slot, mark;         /* its place in "reading" (-1: none), and that file (-1: not open) */
	guint apart, aside;     /* files put into found-again/ and set-aside/ that nobody has been told of yet */
};

/* An account that's started anew (other settings, say) has two workers and two visitors for a moment: the old ones may be held up
 * by the server or the disk. One at a time touches the files, and a visitor that has been stopped doesn't. */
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

/* A folder IN it. */
static char *dir_in(const char *acct, const char *in)
{
	char *d = box_dir(acct), *f = g_build_filename(d, in, NULL);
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

/* A file, all of it. NULL: it isn't there, or can't be read. (Not mapped: a bad place on the disk would be the end of Mail, each
 * time it starts.) */
static GBytes *read_file(const char *f)
{
	struct stat st;
	int fd = open(f, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return NULL;
	gboolean ok = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size < G_MAXINT;
	gsize n = ok ? (gsize)st.st_size : 0, got = 0;
	char *d = ok ? g_try_malloc(n + 1) : NULL;
	while (d && got < n) {
		ssize_t r = read(fd, d + got, n - got);
		if (r < 0 && errno == EINTR)
			continue;
		if (r <= 0)
			break;
		got += (gsize)r;
	}
	close(fd);
	if (!d || got < n) {
		g_free(d);
		return NULL;
	}
	d[n] = 0;                       /* (whoever looks at the first byte of nothing finds a 0) */
	return g_bytes_new_take(d, n);
}

GBytes *popbox_read(const char *acct, guint32 uid)
{
	char *f = file_of(acct, uid, FALSE);
	GBytes *b = read_file(f);
	g_free(f);
	return b;
}

/* The numbers of an account's messages (NUMBER.eml), or of what's left of some that didn't come whole (NUMBER.part); of those in
 * its folder IN, if that isn't NULL. END NULL: whatever comes after the number. FALSE: the folder couldn't be read to its end. */
static gboolean list_files(const char *acct, const char *in, const char *end, GArray *uids)
{
	char *dir = in ? dir_in(acct, in) : box_dir(acct);
	DIR *d = opendir(dir);
	int wrong = d ? 0 : in && errno == ENOENT ? 0 : errno;
	while (d) {
		errno = 0;
		struct dirent *e = readdir(d);
		if (!e) {
			wrong = errno;
			break;
		}
		char *rest = NULL;
		guint64 v = g_ascii_isdigit(*e->d_name) ? g_ascii_strtoull(e->d_name, &rest, 10) : 0;
		guint32 uid = (guint32)v;
		if (v >= 1 && v < LOCAL_UID && (!end || !strcmp(rest, end)))
			g_array_append_val(uids, uid);
	}
	if (d)
		closedir(d);
	g_free(dir);
	return !wrong;
}

/* Is there something by the name F? 1, 0, or -1: that can't be told. */
static int is_there(const char *f)
{
	struct stat st;
	return lstat(f, &st) == 0 ? 1 : errno == ENOENT ? 0 : -1;
}

static int have_file(const char *acct, guint32 uid)
{
	char *f = file_of(acct, uid, FALSE);
	int yes = is_there(f);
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

/* The names in folder D, on the disk. */
static gboolean sync_dir(const char *d)
{
	int fd = open(d, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	gboolean ok = fd >= 0 && fsync(fd) == 0;
	if (fd >= 0)
		close(fd);
	return ok;
}

static gboolean sync_names(const char *acct)
{
	char *d = box_dir(acct);
	gboolean ok = sync_dir(d);
	g_free(d);
	return ok;
}

/* The folder D is there, and its own name is on the disk (or the files in it would be nowhere after a power cut). */
static gboolean make_dir(const char *d)
{
	if (g_file_test(d, G_FILE_TEST_IS_DIR))
		return TRUE;
	char *up = g_path_get_dirname(d);
	gboolean ok = mkdir(d, 0700) == 0;
	if (ok && !sync_dir(up)) {
		rmdir(d);
		ok = FALSE;
	}
	g_free(up);
	return ok;
}

static gboolean make_box_dir(const char *acct)
{
	char *d = box_dir(acct), *up = g_path_get_dirname(d);
	gboolean ok = make_dir(up) && make_dir(d);
	g_free(d);
	g_free(up);
	return ok;
}

/* What came as PART is message UID now. Never in the place of another file: that would be the end of a message. (Nobody else makes
 * files here meanwhile: popbox_ours, and `taking`.) */
static gboolean name_file(const char *acct, guint32 part, guint32 uid)
{
	char *from = file_of(acct, part, TRUE), *to = file_of(acct, uid, FALSE);
	gboolean ok = is_there(to) == 0 && rename(from, to) == 0;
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

static gboolean cant_read(GError **err)
{
	if (err && !*err)
		g_set_error(err, MAIL_ERROR, MAIL_ERR_DISK, _("Mail couldn’t read what it keeps on this computer. It will try again."));
	return FALSE;
}

/* ---- One Mail at a time ---- */

/* An account's messages are seen to by one Mail. A second one that's running (as where there's no session bus by which it would
 * have handed over to the first) shows them, and leaves the rest alone until the first has gone. */
typedef struct {
	int fd, users;
	guint32 slots;          /* the places in "reading" that somebody has */
	gboolean fresh;         /* nobody has looked yet what the last Mail was reading when it ended */
} Hold;
static GHashTable *holds;               /* account -> Hold: this Mail's, whichever thread it's for */
static GMutex holds_lock;

gboolean popbox_ours(PopBox *b, GError **err)
{
	if (!store_on_disk(b->db))      /* (an empty one: everything would be fetched again, and be lost with it) */
		return cant_read(err);
	g_mutex_lock(&holds_lock);
	Hold *h = g_hash_table_lookup(holds, b->a->id);
	gboolean other = FALSE;
	if (h->fd < 0 && make_box_dir(b->a->id)) {
		char *d = box_dir(b->a->id);
		h->fd = open(d, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
		/* (a disk that knows no locks is no reason to do nothing) */
		other = h->fd >= 0 && flock(h->fd, LOCK_EX | LOCK_NB) != 0 && errno == EWOULDBLOCK;
		if (other) {
			close(h->fd);
			h->fd = -1;
		}
		h->fresh = h->fd >= 0;
		g_free(d);
	}
	gboolean ours = h->fd >= 0;
	g_mutex_unlock(&holds_lock);
	if (other)
		g_set_error(err, MAIL_ERROR, MAIL_ERR_BUSY, _("Mail is running twice. The one that was opened first looks after the mail of this account."));
	else if (!ours)
		disk_error(err);
	return ours;
}

static char *mark_file(const char *acct) { return dir_in(acct, "reading"); }

/* B begins, and has a place in "reading"; or it ends. */
static void hold(PopBox *b, gboolean on)
{
	const char *acct = b->a->id;
	g_mutex_lock(&holds_lock);
	if (!holds)
		holds = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	Hold *h = g_hash_table_lookup(holds, acct);
	if (!h) {
		h = g_new0(Hold, 1);
		h->fd = -1;
		g_hash_table_insert(holds, g_strdup(acct), h);
	}
	h->users += on ? 1 : -1;
	if (on) {
		b->slot = g_bit_nth_lsf(~(gulong)h->slots, -1);
		if (b->slot > 31)
			b->slot = -1;
	}
	if (b->slot >= 0)
		h->slots ^= 1u << b->slot;
	if (h->users <= 0) {
		if (h->fd >= 0 && !h->fresh) {
			char *f = mark_file(acct);
			unlink(f);              /* (nobody's reading any more) */
			g_free(f);
		}
		if (h->fd >= 0)
			close(h->fd);
		g_hash_table_remove(holds, acct);
	}
	g_mutex_unlock(&holds_lock);
}

/* ---- A message that ends Mail ---- */

/* From here on message UID is being read, or (0) none. Should Mail end meanwhile, the next one knows by this which it was. (Not put
 * on the disk: a power cut isn't the message's fault.) */
static void reading(PopBox *b, guint32 uid)
{
	if (b->mark < 0 && uid && b->slot >= 0) {
		g_mutex_lock(&holds_lock);
		Hold *h = g_hash_table_lookup(holds, b->a->id);
		gboolean may = h && h->fd >= 0 && !h->fresh;
		g_mutex_unlock(&holds_lock);
		if (may) {
			char *f = mark_file(b->a->id);
			b->mark = open(f, O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
			g_free(f);
		}
	}
	char s[MARK + 1];
	g_snprintf(s, sizeof s, "%*u\n", MARK - 1, uid);
	if (b->mark >= 0 && pwrite(b->mark, s, MARK, MARK * (2 + b->slot)) != MARK)
		dbg("%s: what's being read can't be noted", b->a->id);
}

/* The message in file F read by a Mail that does only that (popbox_try). 1: it went well, or there's no telling (it didn't even
 * begin, say); 0: something ended it, or it wasn't done after TRY_MOST; -1: Mail is to stop. */
static int reads_well(const char *f, gboolean (*go_on)(gpointer u), gpointer u)
{
	char *argv[] = {(char *)"/proc/self/exe", (char *)POPBOX_TRY, (char *)f, NULL};
	GPid pid;
	GError *e = NULL;
	if (!g_spawn_async(NULL, argv, NULL, G_SPAWN_DO_NOT_REAP_CHILD | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, &pid, &e)) {
		dbg("a message can't be tried: %s", e->message);
		g_error_free(e);
		return 1;
	}
	int st = 0;
	pid_t r = 0;
	gboolean on = TRUE;
	for (int i = 0; i < TRY_MOST * 50 && (on = go_on(u)) && ((r = waitpid(pid, &st, WNOHANG)) == 0 || (r < 0 && errno == EINTR)); i++)
		g_usleep(20000);
	gboolean late = r != pid && r >= 0;
	if (late) {
		kill(pid, SIGKILL);
		while (waitpid(pid, &st, 0) < 0 && errno == EINTR)
			;
	}
	g_spawn_close_pid(pid);
	return !on ? -1 : !late && (r < 0 || WIFEXITED(st));
}

/* The last Mail ended while it was reading messages of this account, and didn't get to say that it was done? Each is tried by itself.
 * One that can't be read goes into set-aside/, and so does one that could be, if Mail has ended over it three times all the same.
 * Otherwise it was something else that ended Mail (it was stopped, say). FALSE: this isn't done. */
static gboolean after_a_fall(PopBox *b, gboolean (*go_on)(gpointer u), gpointer u)
{
	const char *acct = b->a->id;
	g_mutex_lock(&holds_lock);
	Hold *h = g_hash_table_lookup(holds, acct);
	gboolean fresh = h->fresh, ok = TRUE;
	g_mutex_unlock(&holds_lock);
	if (!fresh)
		return TRUE;
	char *f = mark_file(acct), *s = NULL;
	gsize n = 0;
	g_file_get_contents(f, &s, &n, NULL);
	/* (the first two lines: one that was tried the last time, and how often in a row Mail has ended over it) */
	guint32 was = n >= 2 * MARK ? (guint32)strtoul(s, NULL, 10) : 0, times = was ? (guint32)strtoul(s + MARK, NULL, 10) : 0, good = 0;
	for (gsize i = 2; ok && (i + 1) * MARK <= n; i++) {
		guint32 uid = (guint32)strtoul(s + i * MARK, NULL, 10);
		if (!uid || have_file(acct, uid) != 1)
			continue;
		char *one = file_of(acct, uid, FALSE);
		guint32 before = uid == was ? times : 0;
		int well = before < 2 ? reads_well(one, go_on, u) : 0;
		if (well > 0) {
			good = was = uid;
			times = before + 1;
		} else if (well < 0) {
			ok = FALSE;
		} else {
			char *d = dir_in(acct, ASIDE), *leaf = g_path_get_basename(one), *to = g_build_filename(d, leaf, NULL);
			dbg("%s: Mail can't read message %u: put aside", acct, uid);
			ok = make_dir(d) && is_there(to) == 0 && rename(one, to) == 0 && sync_dir(d);
			g_free(d);
			g_free(leaf);
			g_free(to);
		}
		g_free(one);
	}
	if (ok && good) {
		char *now = g_strdup_printf("%*u\n%*u\n", MARK - 1, good, MARK - 1, times);
		ok = g_file_set_contents(f, now, -1, NULL);
		g_free(now);
	} else if (ok) {
		unlink(f);
	}
	g_free(f);
	g_free(s);
	if (ok) {
		g_mutex_lock(&holds_lock);
		h->fresh = FALSE;
		g_mutex_unlock(&holds_lock);
	}
	return ok;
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

/* The time that the last server on its way put on a message (0: none did). */
static gint64 received_at(GBytes *raw)
{
	gsize n;
	const char *d = g_bytes_get_data(raw, &n);
	char *r = d ? mime_header(d, MIN(n, 256 << 10), "Received") : NULL, *semi = r ? strrchr(r, ';') : NULL;
	gint64 t = semi ? parse_rfc5322_date(semi + 1) : 0;
	g_free(r);
	return MAX(t, 0);
}

/* When it came, as an IMAP server would say; else the date it bears; else now. */
static gint64 came_at(GBytes *raw)
{
	gsize n;
	const char *d = g_bytes_get_data(raw, &n);
	gint64 now = g_get_real_time() / G_USEC_PER_SEC, t = received_at(raw);
	if (t <= 0 && d) {
		char *r = mime_header(d, MIN(n, 256 << 10), "Date");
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

/* (0 as well if it can't be read: a transaction it's in then fails) */
static gint64 ask_sql(sqlite3 *db, const char *sql, const char *acct, gint64 x, gint64 y, gint64 z)
{
	sqlite3_stmt *s = with(db, sql, acct, x, y, z);
	gint64 r = store_row(s, NULL) ? sqlite3_column_int64(s, 0) : 0;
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
 * store may be older than the files (it was brought back from a backup, say); nor one that a message has had whose file is missing:
 * that one would come back in the new one's place, and be deleted with it. */
static guint32 new_uids(PopBox *b, guint n)
{
	const char *acct = b->a->id;
	while (role_box(b, ROLE_INBOX)) {
		if (!store_begin(b->db))
			return 0;
		gint64 next = MAX(ask_sql(b->db, "SELECT uidnext FROM folders WHERE account=?1 AND role=1", acct, 0, 0, 0),
				  1 + ask_sql(b->db, "SELECT MAX(uid) FROM popped WHERE account=?1", acct, 0, 0, 0));
		do_sql(b->db, "UPDATE folders SET uidnext=?2 WHERE account=?1 AND role=1", acct, next + n, 0, 0);
		if (!store_commit(b->db) || next + n >= LOCAL_UID)
			return 0;
		int taken = 0;
		for (guint i = 0; i < n && !taken; i++)
			taken = have_file(acct, (guint32)next + i);
		if (taken <= 0)
			return taken ? 0 : (guint32)next;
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

/* A message whose file isn't there, or can't be read: the next visit fetches it again, if the server still has it. */
static void is_lost(PopBox *b, guint32 uid)
{
	gboolean alone = sqlite3_get_autocommit(b->db) != 0;
	if (alone && !store_begin(b->db))
		return;
	do_sql(b->db, "UPDATE popseen SET look=1 WHERE account=?1 AND EXISTS (SELECT 1 FROM popped WHERE account=?1 AND uid=?2 AND lost=0)", b->a->id, uid, 0, 0);
	do_sql(b->db, "UPDATE popped SET lost=1 WHERE account=?1 AND uid=?2", b->a->id, uid, 0, 0);
	if (alone)
		store_commit(b->db);
}

/* Somebody wants to read message MSG, and its file isn't there or can't be read. TRUE: the server still has it, and the next visit
 * will fetch it. */
gboolean popbox_unreadable(PopBox *b, gint64 msg)
{
	gint64 uid = ask_sql(b->db, "SELECT uid FROM msgs WHERE id=?1", NULL, msg, 0, 0);
	if (uid <= 0 || uid >= LOCAL_UID)
		return FALSE;
	is_lost(b, (guint32)uid);
	return ask_sql(b->db, "SELECT EXISTS (SELECT 1 FROM popped WHERE account=?1 AND uid=?2 AND gone=0 AND uidl IS NOT NULL AND lost=1)", b->a->id, uid, 0, 0);
}

/* A message's words: its TEXT, or (NULL) read from it, and who it's from and to, what it's about and what's in it. */
static char *words_of(GBytes *raw, const char *text)
{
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
	g_free(own);
	g_string_free(all, TRUE);
	return f;
}

/* The words of message UID: TEXT, or (NULL) read from it. */
static void words_put(PopBox *b, guint32 uid, const char *text)
{
	sqlite3 *w = words_db(b);
	GBytes *raw = w ? popbox_read(b->a->id, uid) : NULL;
	if (!raw) {
		if (w)
			is_lost(b, uid);
		return;
	}
	reading(b, uid);
	char *f = words_of(raw, text);
	reading(b, 0);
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
	g_bytes_unref(raw);
}

/* Only to see whether it can be done: the message in file F is read as it is when it's taken in. (The program's end, in one that
 * was started for it: reads_well.) */
int popbox_try(const char *f)
{
	struct rlimit none = {0, 0};
	setrlimit(RLIMIT_CORE, &none);
	GBytes *raw = read_file(f);
	if (raw) {
		store_try_here(raw, came_at(raw));
		g_free(words_of(raw, NULL));
		g_bytes_unref(raw);
	}
	return 0;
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

/* The numbers that SQL gives. *WHOLE is FALSE if these aren't all, because the rest couldn't be read (else it stays as it is). */
static GArray *uids_from(sqlite3 *db, const char *sql, const char *acct, gboolean *whole)
{
	GArray *a = g_array_new(FALSE, FALSE, sizeof(guint32));
	sqlite3_stmt *s = NULL;
	gboolean failed = !db || sqlite3_prepare_v2(db, sql, -1, &s, NULL) != SQLITE_OK;
	if (!failed)
		sqlite3_bind_text(s, 1, acct, -1, SQLITE_TRANSIENT);
	while (!failed && store_row(s, &failed)) {
		guint32 u = (guint32)sqlite3_column_int64(s, 0);
		g_array_append_val(a, u);
	}
	sqlite3_finalize(s);
	if (failed)
		*whole = FALSE;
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
		gboolean whole = TRUE;
		GArray *here = uids_from(b->db, ALL_UIDS, b->a->id, &whole);
		store_other_file(TRUE);
		GArray *have = uids_from(b->words, "SELECT uid FROM words WHERE account=? ORDER BY uid", b->a->id, &whole);
		store_other_file(FALSE);
		g_array_sort(here, cmp_uid);
		b->unread = g_array_new(FALSE, FALSE, sizeof(guint32));
		/* (not known: when somebody searches, those that are missing are seen to) */
		for (guint i = 0, j = 0; whole && (i < here->len || j < have->len);) {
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
	b->mark = b->slot = -1;
	hold(b, TRUE);
	return b;
}

void popbox_close(PopBox *b)
{
	if (!b)
		return;
	sqlite3_close(b->words);
	if (b->unread)
		g_array_unref(b->unread);
	if (b->mark >= 0)
		close(b->mark);
	hold(b, FALSE);
	g_free(b);
}

/* Written down as fetched: the file UID, that CAME there then (received_at). The time its days on the server are counted from:
 * now, or when it came there if that's later (then it's this Mac's clock that's behind); 0: there's no telling yet. */
static gint64 remember(PopBox *b, const char *uidl, gint64 size, const char *head, const char *whole, guint32 uid, gint64 came, int part)
{
	gint64 now = g_get_real_time() / G_USEC_PER_SEC, at = MAX(now > NO_CLOCK ? now : 0, came);
	sqlite3_stmt *s = with(b->db, "INSERT INTO popped(account, size, uid, at, uidl, head, whole, part, day) VALUES(?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8,"
				      " COALESCE((SELECT days FROM popseen WHERE account=?1), 0))", b->a->id, size, uid, at);
	sqlite3_bind_text(s, 5, uidl, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(s, 6, head, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(s, 7, whole, -1, SQLITE_TRANSIENT);
	sqlite3_bind_int(s, 8, part);
	store_run(s);
	sqlite3_finalize(s);
	return at;
}

/* A file that seems to be another copy of a message that's here, or is what's left of one that has been fetched again: out of the
 * way, into a folder of its own, as NUMBER-DAY.eml (the day is popseen's: the visits there have been on so many). */
static gboolean put_apart(PopBox *b, guint32 uid)
{
	const char *acct = b->a->id;
	int day = (int)ask_sql(b->db, "SELECT days FROM popseen WHERE account=?1", acct, 0, 0, 0), taken;
	char *d = dir_in(acct, FOUND), *from = file_of(acct, uid, FALSE), *to = g_strdup_printf("%s/%u-%d.eml", d, uid, day);
	/* (one of that name is there: this one is kept a day longer) */
	while ((taken = is_there(to)) > 0) {
		g_free(to);
		to = g_strdup_printf("%s/%u-%d.eml", d, uid, ++day);
	}
	gboolean ok = !taken && make_dir(d) && rename(from, to) == 0;
	if (ok)
		b->apart++;
	ok = ok && sync_dir(d);
	g_free(d);
	g_free(from);
	g_free(to);
	return ok;
}

/* Those that have been there long enough go. */
static void clear_found(PopBox *b, int today)
{
	char *d = dir_in(b->a->id, FOUND);
	DIR *dir = opendir(d);
	for (struct dirent *e; dir && (e = readdir(dir));) {
		guint uid;
		int day, n = 0;
		if (sscanf(e->d_name, "%u-%d.eml%n", &uid, &day, &n) == 2 && n && !e->d_name[n] && today - day > KEEP_FOUND) {
			char *f = g_build_filename(d, e->d_name, NULL);
			unlink(f);
			g_free(f);
		}
	}
	if (dir)
		closedir(dir);
	rmdir(d);                       /* (if it's empty) */
	g_free(d);
}

/* What the messages here are known by, for a file that may be one of them: size -> GArray of guint32. NULL: that can't be read. */
static GHashTable *by_size(PopBox *b)
{
	GHashTable *t = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, (GDestroyNotify)g_array_unref);
	gboolean failed = FALSE;
	sqlite3_stmt *s = with(b->db, "SELECT m.uid, m.size FROM msgs m, folders f WHERE f.account=?1 AND m.folder=f.id AND m.uid<4026531840", b->a->id, 0, 0, 0);
	while (store_row(s, &failed)) {
		guint32 uid = (guint32)sqlite3_column_int64(s, 0);
		gint64 size = sqlite3_column_int64(s, 1);
		GArray *a = g_hash_table_lookup(t, &size);
		if (!a)
			g_hash_table_insert(t, g_memdup2(&size, sizeof size), a = g_array_new(FALSE, FALSE, sizeof(guint32)));
		g_array_append_val(a, uid);
	}
	sqlite3_finalize(s);
	if (failed)
		g_clear_pointer(&t, g_hash_table_unref);
	return t;
}

/* Is a message of the store, another than UID and one with a file, the same byte for byte? */
static gboolean kept_already(PopBox *b, GHashTable *sizes, GBytes *raw, guint32 uid)
{
	gint64 size = (gint64)g_bytes_get_size(raw);
	GArray *a = g_hash_table_lookup(sizes, &size);
	gboolean same = FALSE;
	for (guint i = 0; a && i < a->len && !same; i++) {
		guint32 other = g_array_index(a, guint32, i);
		GBytes *o = other != uid ? popbox_read(b->a->id, other) : NULL;
		if (!o && other != uid)         /* (once more: if it really can't be read, this one is taken in, and is seen) */
			o = popbox_read(b->a->id, other);
		same = o && g_bytes_equal(o, raw);
		if (o)
			g_bytes_unref(o);
	}
	return same;
}

/* The message in the file UID, for the store: into MAILBOX (0: it's there already, and only what it's known by is written). */
static gboolean take_in(PopBox *b, guint32 uid, GBytes *raw, gint64 mailbox, int flags)
{
	gsize n;
	const char *data = g_bytes_get_data(raw, &n);
	char head[ID_LEN], whole[ID_LEN];
	if (!store_begin(b->db))
		return FALSE;
	reading(b, uid);
	if (mailbox)
		store_add_here(b->db, mailbox, uid, flags, raw, came_at(raw), NULL);
	ids_of(data ? data : "", n, head, whole);
	if (ask_sql(b->db, "SELECT COUNT(*) FROM popped WHERE account=?1 AND uid=?2", b->a->id, uid, 0, 0)) {
		/* (it's known, and the file isn't what it was: it's to be fetched again, if the server still has it) */
		sqlite3_stmt *s = with(b->db, "SELECT 1 FROM popped WHERE account=?1 AND uid=?2 AND lost=0 AND whole!=?4", b->a->id, uid, 0, 0);
		sqlite3_bind_text(s, 4, whole, -1, SQLITE_TRANSIENT);
		gboolean failed = FALSE, other = store_row(s, &failed);
		sqlite3_finalize(s);
		if (other) {
			dbg("%s: the file of message %u isn't what it was", b->a->id, uid);
			is_lost(b, uid);
		}
	} else {
		remember(b, NULL, -1, head, whole, uid, received_at(raw), 0);
	}
	reading(b, 0);
	return store_commit(b->db);
}

static void drop_known(GArray *uids, GArray *known)
{
	GHashTable *t = g_hash_table_new(NULL, NULL);
	for (guint i = 0; i < known->len; i++)
		g_hash_table_add(t, GUINT_TO_POINTER(g_array_index(known, guint32, i)));
	for (guint i = uids->len; i-- > 0;)
		if (g_hash_table_contains(t, GUINT_TO_POINTER(g_array_index(uids, guint32, i))))
			g_array_remove_index_fast(uids, i);
	g_hash_table_unref(t);
}

/* The messages in UIDS, files that the store doesn't know, into it. FALSE: not all of them. */
static gboolean take_strays(PopBox *b, GArray *uids, gint64 inbox, gint64 sent, gboolean (*go_on)(gpointer u), gpointer u)
{
	/* (a few: they had just come. Many: the store was lost, and most of them had been read) */
	int flags = uids->len > BATCH ? F_SEEN : 0;
	guint taken = 0;
	GHashTable *sizes = by_size(b);
	gboolean ok = sizes != NULL;
	g_array_sort(uids, cmp_uid);
	for (guint i = 0; sizes && i < uids->len && go_on(u); i++) {
		guint32 uid = g_array_index(uids, guint32, i);
		GBytes *raw = popbox_read(b->a->id, uid);
		if (!raw) {
			/* (perhaps it can be the next time: it stays where it is. If it's known, it's fetched again, and put away only then) */
			dbg("%s: file %u isn't in the store, and can't be read", b->a->id, uid);
			is_lost(b, uid);
			ok = FALSE;
			continue;
		}
		reading(b, uid);
		if (kept_already(b, sizes, raw, uid)) {
			dbg("%s: file %u is a message that's here already", b->a->id, uid);
			ok = put_apart(b, uid) && ok;
		} else {
			gsize n;
			const char *data = g_bytes_get_data(raw, &n);
			char *from = mime_header(data ? data : "", n, "From"), *rec = mime_header(data ? data : "", n, "Received");
			gboolean mine = !rec && from && b->a->email && *b->a->email && strstr(from, b->a->email);       /* (written here) */
			if (take_in(b, uid, raw, mine ? sent : inbox, mine ? F_SEEN : flags)) {
				gint64 size = (gint64)n;
				GArray *a = g_hash_table_lookup(sizes, &size);
				if (!a)
					g_hash_table_insert(sizes, g_memdup2(&size, sizeof size), a = g_array_new(FALSE, FALSE, sizeof(guint32)));
				g_array_append_val(a, uid);
				taken++;
			} else {
				ok = FALSE;
			}
			g_free(from);
			g_free(rec);
		}
		g_bytes_unref(raw);
	}
	reading(b, 0);
	if (sizes)
		g_hash_table_unref(sizes);
	dbg("%s: %u messages weren't in the store: %u taken in", b->a->id, uids->len, taken);
	return ok;
}

/* The messages in set-aside/ are nobody's to read: they aren't in the list, and aren't fetched again, nor removed there. FALSE: this
 * couldn't be written down for all of them. */
static gboolean leave_aside(PopBox *b)
{
	const char *acct = b->a->id;
	GArray *uids = g_array_new(FALSE, FALSE, sizeof(guint32));
	gboolean ok = list_files(acct, ASIDE, ".eml", uids);
	for (guint i = 0; i < uids->len; i++) {
		guint32 uid = g_array_index(uids, guint32, i);
		if (ask_sql(b->db, "SELECT COUNT(*) FROM popped WHERE account=?1 AND uid=?2 AND part=?3", acct, uid, PART_ASIDE, 0) || have_file(acct, uid) != 0)
			continue;
		char *d = dir_in(acct, ASIDE), *f = g_strdup_printf("%s/%u.eml", d, uid);
		GBytes *raw = read_file(f);
		gsize n = 0;
		const char *data = raw ? g_bytes_get_data(raw, &n) : NULL;
		char head[ID_LEN], whole[ID_LEN];
		gboolean done = raw && store_begin(b->db);
		if (done) {
			ids_of(data ? data : "", n, head, whole);
			do_sql(b->db, "DELETE FROM msgs WHERE uid=?2 AND folder IN (SELECT id FROM folders WHERE account=?1)", acct, uid, 0, 0);
			do_sql(b->db, "UPDATE popped SET part=?3, lost=0 WHERE account=?1 AND uid=?2", acct, uid, PART_ASIDE, 0);
			if (!ask_sql(b->db, "SELECT COUNT(*) FROM popped WHERE account=?1 AND uid=?2", acct, uid, 0, 0))
				remember(b, NULL, -1, head, whole, uid, 0, PART_ASIDE);
			done = store_commit(b->db);
		}
		if (done) {
			b->aside++;
			words_forget(b, uid);
		}
		ok = ok && done;
		if (raw)
			g_bytes_unref(raw);
		g_free(d);
		g_free(f);
	}
	g_array_unref(uids);
	return ok;
}

/* The numbers of the account's mailboxes, counted anew. */
static gboolean recount(PopBox *b)
{
	gboolean ok = TRUE;
	GPtrArray *all = store_folders(b->db, b->a->id);
	for (guint i = 0; i < all->len; i++) {
		gint64 id = ((Folder *)all->pdata[i])->id;
		ok = (store_folder_recount(b->db, id) || store_folder_recount(b->db, id)) && ok;
	}
	g_ptr_array_free(all, TRUE);
	return ok;
}

/* As the account's worker starts: its mailboxes are there, and its files and the store say the same. What's in a file and not in
 * the store is taken into the Inbox (Mail stopped between the two, or the store was damaged, or is an older one from a backup);
 * a message whose file is missing is fetched again, if the server still has it. Nothing is removed here, whatever is found; and
 * if either can't be read to its end, nothing is concluded from what it doesn't say. FALSE: something couldn't be read or written,
 * and it's to be done again. */
gboolean popbox_prepare(PopBox *b, gboolean (*go_on)(gpointer u), gpointer u, GError **err)
{
	const char *acct = b->a->id;
	if (!popbox_ours(b, err))
		return FALSE;
	g_mutex_lock(&taking);
	gboolean good = after_a_fall(b, go_on, u);
	if (!good && !go_on(u)) {
		g_mutex_unlock(&taking);
		return TRUE;
	}
	store_begin(b->db);
	for (gsize i = 0; i < G_N_ELEMENTS(BOXES) - 1; i++)     /* (the Archive when it's wanted) */
		role_box(b, BOXES[i].role);
	/* (a store that knows nothing of this account may be a new one, after the old one was lost) */
	do_sql(b->db, "INSERT OR IGNORE INTO popseen(account, heal) VALUES(?1, 1)", acct, 0, 0, 0);
	good = store_commit(b->db) && good;
	gint64 inbox = role_box(b, ROLE_INBOX), sent = role_box(b, ROLE_SENT);
	guint aside = b->aside;
	good = leave_aside(b) && good;

	gboolean whole = TRUE, heal = ask_sql(b->db, "SELECT heal FROM popseen WHERE account=?1", acct, 0, 0, 0) != 0, strays = FALSE;
	GArray *files = g_array_new(FALSE, FALSE, sizeof(guint32)), *others = g_array_new(FALSE, FALSE, sizeof(guint32));
	whole = list_files(acct, NULL, ".eml", files);
	list_files(acct, ASIDE, NULL, others);
	list_files(acct, FOUND, NULL, others);
	GArray *rows = uids_from(b->db, ALL_UIDS, acct, &whole);
	/* (also of those that aren't in the list any more: the server may still have them) */
	GArray *missing = uids_from(b->db, "SELECT uid FROM popped WHERE account=? AND uid>0 AND lost=0 AND part!=-2", acct, &whole);
	/* no number is given out that anything has or had, wherever that's known from */
	const GArray *const HAVE[] = {files, others, rows};
	guint32 top = (guint32)ask_sql(b->db, "SELECT MAX(uid) FROM popped NOT INDEXED WHERE account=?1", acct, 0, 0, 0);
	for (gsize k = 0; k < G_N_ELEMENTS(HAVE); k++)
		for (guint i = 0; i < HAVE[k]->len; i++)
			top = MAX(top, g_array_index(HAVE[k], guint32, i));
	drop_known(missing, files);
	store_begin(b->db);
	do_sql(b->db, "UPDATE folders SET uidnext=MAX(uidnext, ?2) WHERE account=?1 AND role=1", acct, (gint64)top + 1, 0, 0);
	/* (they're lost until they have been fetched again: one that's bad has a file) */
	for (guint i = 0; whole && i < missing->len; i++)
		do_sql(b->db, "UPDATE popped SET lost=1 WHERE account=?1 AND uid=?2", acct, g_array_index(missing, guint32, i), 0, 0);
	good = store_commit(b->db) && good;
	drop_known(files, rows);
	if (b->copy_uid) {              /* (still to be written down: keep_copy) */
		GArray *copy = g_array_new(FALSE, FALSE, sizeof(guint32));
		g_array_append_val(copy, b->copy_uid);
		drop_known(files, copy);
		g_array_unref(copy);
	}
	if (whole && files->len) {
		/* (that was by an index. If it has less in it than there is, the messages themselves say so) */
		g_array_unref(rows);
		rows = uids_from(b->db, "SELECT uid FROM msgs NOT INDEXED WHERE folder IN (SELECT id FROM folders WHERE account=?)", acct, &whole);
		drop_known(files, rows);
	}
	if (whole && files->len && inbox && sent) {
		good = take_strays(b, files, inbox, sent, go_on, u) && good;
		strays = TRUE;
	}
	g_array_unref(files);
	g_array_unref(others);
	g_array_unref(rows);
	g_array_unref(missing);
	good = good && whole && inbox && sent;
	good = store_show_hidden(b->db, acct) && good;
	/* after a store that was damaged: of some messages it may not be known any more that they were fetched */
	if (whole && heal) {
		rows = uids_from(b->db, "SELECT m.uid FROM msgs m, folders f WHERE f.account=?1 AND m.folder=f.id AND m.uid<4026531840"
					" AND NOT EXISTS (SELECT 1 FROM popped p WHERE p.account=?1 AND p.uid=m.uid)", acct, &whole);
		for (guint i = 0; i < rows->len && go_on(u); i++) {
			GBytes *raw = popbox_read(acct, g_array_index(rows, guint32, i));
			if (raw) {
				whole = take_in(b, g_array_index(rows, guint32, i), raw, 0, 0) && whole;
				g_bytes_unref(raw);
			}
		}
		g_array_unref(rows);
		whole = recount(b) && whole;
		if (whole && go_on(u))
			do_sql(b->db, "UPDATE popseen SET heal=0 WHERE account=?1", acct, 0, 0, 0);
		good = good && whole;
	} else if (strays || b->aside != aside) {
		good = recount(b) && good;
	}
	g_mutex_unlock(&taking);
	return good || !go_on(u) || cant_read(err);
}

/* What has been put aside, for whoever's at the computer to know: the first line says it, the next one more. NULL: nothing (else).
 * Each is said once. */
char *popbox_told(PopBox *b)
{
	gboolean aside = b->aside > 0;
	guint *n = aside ? &b->aside : &b->apart;
	if (!*n)
		return NULL;
	char *d = dir_in(b->a->id, aside ? ASIDE : FOUND);
	char *more = g_strdup_printf(aside ? _("That’s what made Mail stop the last time. Nothing was deleted, here or on the mail server. The folder is %s")
					   : _("These are second copies of messages you have, or what was left of damaged messages that came again. "
					       "Mail deletes them after 30 days. The folder is %s"), d);
	const char *say = aside ? (*n == 1 ? _("Mail has put a message aside that it can’t read.") : _("Mail has put some messages aside that it can’t read."))
				: *n == 1 ? _("Mail has put a file aside.") : _("Mail has put some files aside.");
	char *t = g_strconcat(say, "\n", more, NULL);
	*n = 0;
	g_free(more);
	g_free(d);
	return t;
}

/* ---- Changes made here ---- */

static void touched(GArray *folders, gint64 id)
{
	for (guint i = 0; i < folders->len; i++)
		if (g_array_index(folders, gint64, i) == id)
			return;
	g_array_append_val(folders, id);
}

/* For good, if it's (still) in FOLDER: the same number in another mailbox is a message that was moved there meanwhile, and stays. In
 * the caller's transaction; GONE gets the number, if there's no such message any more. */
static gboolean delete_uid(PopBox *b, gint64 folder, guint32 uid, GArray *gone)
{
	gboolean failed = FALSE;
	sqlite3_stmt *s = with(b->db, "SELECT (SELECT COUNT(*) FROM msgs WHERE folder=?2 AND uid=?3),"
				      " (SELECT COUNT(*) FROM msgs m, folders f WHERE f.account=?1 AND m.folder=f.id AND m.uid=?3)", b->a->id, folder, uid, 0);
	gboolean row = store_row(s, &failed);
	int in_it = row ? sqlite3_column_int(s, 0) : 0, in_all = row ? sqlite3_column_int(s, 1) : 0;
	sqlite3_finalize(s);
	if (failed)
		return FALSE;
	if (!in_it)
		return TRUE;
	if (in_all == 1 && uid < LOCAL_UID && !remove_file(b->a->id, uid, FALSE))
		return FALSE;
	do_sql(b->db, "DELETE FROM bodies WHERE msg=(SELECT id FROM msgs WHERE folder=?1 AND uid=?2)", NULL, folder, uid, 0);
	do_sql(b->db, "DELETE FROM msgs WHERE folder=?1 AND uid=?2", NULL, folder, uid, 0);
	if (in_all == 1) {
		do_sql(b->db, "UPDATE popped SET uid=0 WHERE account=?1 AND uid=?2", b->a->id, uid, 0, 0);
		g_array_append_val(gone, uid);
	}
	return TRUE;
}

/* (REPLACE: of one number there's one message) */
static void move_uid(PopBox *b, gint64 from, guint32 uid, gint64 to)
{
	do_sql(b->db, "UPDATE OR REPLACE msgs SET folder=?3, flags=flags & ~1024 WHERE folder=?1 AND uid=?2", NULL, from, uid, to);
}

static gboolean no_box(GError **err)
{
	if (!store_well())              /* (it may be there) */
		return cant_read(err);
	g_set_error(err, MAIL_ERROR, MAIL_ERR_PROTO, _("The mailbox to move them to is gone."));
	return FALSE;
}

/* A draft, or the copy of what was sent: a message like the others now. */
static gboolean keep_copy(PopBox *b, const Op *o, GArray *folders, GArray *gone, GError **err)
{
	gint64 box = role_box(b, o->role);
	/* (if the store couldn't take it the last time, its file is there, and isn't written under yet another number) */
	gboolean again = b->copy_uid && b->copy_op == o->id && have_file(b->a->id, b->copy_uid) == 1;
	guint32 uid = again ? b->copy_uid : box && o->raw ? new_uids(b, 1) : 0;
	if (!uid || !box || !o->raw)
		return disk_error(err);
	gsize n;
	const char *d = g_bytes_get_data(o->raw, &n);
	int fd = again ? -1 : new_file(b->a->id, uid);
	gboolean ok = again || (fd >= 0 && write_all(fd, d ? d : "", n) && fsync(fd) == 0);
	if (fd >= 0)
		ok = close(fd) == 0 && ok;
	ok = ok && (again || name_file(b->a->id, uid, uid));
	if (ok) {
		b->copy_op = o->id;
		b->copy_uid = uid;
	}
	ok = ok && sync_names(b->a->id) && store_begin(b->db);
	if (ok) {
		GArray *old = o->role == ROLE_DRAFTS && o->key ? store_uids_of(b->db, box, o->key, TRUE) : NULL;
		if (ask_sql(b->db, "SELECT COUNT(*) FROM msgs WHERE id=?1 AND uid>=4026531840", NULL, o->local, 0, 0)) {
			/* (the same row, so whoever's looking at it still is) */
			do_sql(b->db, "UPDATE msgs SET folder=?1, uid=?2 WHERE id=?3", NULL, box, uid, o->local);
			do_sql(b->db, "DELETE FROM bodies WHERE msg=?1", NULL, o->local, 0, 0);
		} else {
			store_add_here(b->db, box, uid, o->flags, o->raw, 0, NULL);
		}
		for (guint i = 0; old && ok && i < old->len; i++)
			ok = delete_uid(b, box, g_array_index(old, guint32, i), gone);
		if (old)
			g_array_unref(old);
		touched(folders, box);
	}
	if (!ok) {
		remove_file(b->a->id, uid, TRUE);
		return disk_error(err);
	}
	return TRUE;
}

/* What's written down to be done, done: here, at once, whether there's a network or not. FOLDERS gets the mailboxes that have
 * changed. FALSE: not done, and why. */
gboolean popbox_op(PopBox *b, const Op *o, GArray *folders, GError **err)
{
	sqlite3 *db = b->db;
	if (!popbox_ours(b, err))
		return FALSE;
	GArray *gone = g_array_new(FALSE, FALSE, sizeof(guint32));
	Folder *f = NULL, *d = NULL;
	gboolean ok = TRUE;
	/* (a file and its row change together: whoever compares the two waits) */
	g_mutex_lock(&taking);
	/* (durable: what's deleted is gone from the disk first, and mustn't be in the store again after a power cut) */
	store_durable(db, TRUE);
	if (o->kind == OP_APPEND)
		ok = keep_copy(b, o, folders, gone, err);
	else
		ok = store_begin(db) || disk_error(err);
	/* (looked up in here: if one of them can't be read, nothing is done, instead of something else) */
	if (ok) {
		f = o->folder ? store_folder(db, o->folder) : NULL;
		d = o->dest ? store_folder(db, o->dest) : NULL;
	}
	if (!ok || o->kind == OP_APPEND) {
		;
	} else if (o->kind == OP_FLAGS) {
		for (guint i = 0; f && i < o->uids->len; i++)
			store_mark_uid(db, f->id, g_array_index(o->uids, guint32, i), o->add, o->flags);
	} else if (o->kind == OP_DISCARD) {
		gint64 drafts = store_folder_role(db, b->a->id, ROLE_DRAFTS);
		GArray *uids = o->key ? store_uids_of(db, drafts, o->key, TRUE) : g_array_new(FALSE, FALSE, sizeof(guint32));
		if (o->folder == drafts)
			g_array_append_vals(uids, o->uids->data, o->uids->len);
		for (guint i = 0; drafts && ok && i < uids->len; i++)
			ok = delete_uid(b, drafts, g_array_index(uids, guint32, i), gone) || disk_error(err);
		g_array_unref(uids);
		if (drafts)
			touched(folders, drafts);
	} else if (o->kind == OP_MOVE_BACK && f) {
		if (!d || strcmp(d->account, b->a->id))
			ok = no_box(err);
		gchar **keys = g_strsplit(o->key ? o->key : "", "\n", -1);
		for (int k = 0; ok && keys[k]; k++) {
			GArray *uids = store_uids_of(db, f->id, keys[k], TRUE);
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
			if (good)
				ok = delete_uid(b, f->id, uid, gone) || disk_error(err);
			else
				move_uid(b, f->id, uid, to);
		}
		if (to)
			touched(folders, to);
	}
	if (f)
		touched(folders, f->id);
	if (d)
		touched(folders, d->id);
	if (ok) {
		for (guint i = 0; i < folders->len; i++)
			store_folder_recount(db, g_array_index(folders, gint64, i));
		do_sql(db, "DELETE FROM ops WHERE account=?1 AND id=?2", b->a->id, o->id, 0, 0);
		ok = store_commit(db) || disk_error(err);
	} else {
		store_rollback(db);
	}
	store_durable(db, FALSE);
	/* (a copy that the store never took, and that nobody wants any more: known only now that the store has written something else) */
	if (ok && b->copy_uid && b->copy_op != o->id)
		remove_file(b->a->id, b->copy_uid, FALSE);
	if (ok)
		b->copy_uid = 0;
	g_mutex_unlock(&taking);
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
	if (!popbox_ours(b, err))
		return FALSE;
	/* (all in one step, the looking as well: what can't be read isn't taken for what isn't there) */
	g_mutex_lock(&taking);
	if (!store_begin(db)) {
		g_mutex_unlock(&taking);
		return disk_error(err);
	}
	Folder *f = folder ? store_folder(db, folder) : NULL;
	char *leaf = name ? mutf7_encode(name) : NULL, *path = NULL;
	gboolean ok = FALSE;
	gint64 trash = 0;
	if (folder && !f) {
		say(err, _("The mailbox is no longer there."));
	} else if (what != MB_NEW && f->role) {
		say(err, _("Mail needs that mailbox."));
	} else if (what == MB_NEW) {
		path = f ? g_strdup_printf("%s/%s", f->path, leaf) : g_strdup(leaf);
		ok = !box_there(b, path, 0) || say(err, _("There’s already a mailbox with that name there."));
		if (ok)
			make_box(b, path, name, ROLE_NONE);
	} else if (what == MB_RENAME) {
		const char *last = strrchr(f->path, '/');
		char *in = last ? g_strndup(f->path, (gsize)(last - f->path) + 1) : g_strdup("");
		path = g_strconcat(in, leaf, NULL);
		g_free(in);
		ok = !box_there(b, path, f->id) || say(err, _("There’s already a mailbox with that name there."));
		if (ok)
			ok = store_folder_renamed(db, f, path) || disk_error(err);
	} else {
		GPtrArray *all = store_folders(db, b->a->id);
		gsize n = strlen(f->path);
		gboolean inside = FALSE;
		for (guint i = 0; i < all->len; i++) {
			const char *p = ((Folder *)all->pdata[i])->path;
			inside |= !strncmp(p, f->path, n) && p[n] == '/';
		}
		g_ptr_array_free(all, TRUE);
		ok = !inside || say(err, _("There are mailboxes inside it. Delete or move those first."));
		trash = ok ? role_box(b, ROLE_TRASH) : 0;
		ok = ok && (trash || disk_error(err));
		if (ok) {
			/* its messages into the Trash, and it's gone */
			do_sql(db, "UPDATE OR REPLACE msgs SET folder=?2, flags=flags & ~1024 WHERE folder=?1", NULL, f->id, trash, 0);
			do_sql(db, "DELETE FROM ops WHERE account=?1 AND folder=?2 AND kind IN (0, 1, 2)", b->a->id, f->id, 0, 0);
			store_folder_deleted(db, f->id);
			store_folder_recount(db, trash);
		}
	}
	if (ok)
		ok = store_commit(db) || disk_error(err);
	else
		store_rollback(db);
	g_mutex_unlock(&taking);
	if (ok && trash)
		touched(folders, trash);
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
	int part;               /* PART_...: not all of it may be here */
	int day;                /* popseen's days when it came */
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
	guint32 uid, to;        /* its file, and the number it gets in the end */
	int fd;
	gint64 got, row;        /* bytes that came, */
	gint64 ends, bare;      /* the line ends among them, and those without a CR */
	char last;
	int part;               /* PART_... */
	gboolean named, renew;  /* its file has its name; it's more than what was here of it */
	gboolean check;         /* only whether the server's names are still right */
	gboolean again;         /* a part of it is here: only to see whether there's more now */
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
	gboolean numbers;               /* the names there are only the messages' numbers */
	gboolean told;                  /* something's to be removed there: the next visit sees whether it has been */
	gboolean more;                  /* ...and there's more of that */
	gboolean unread;                /* something in the store couldn't be read: nothing is concluded from that */
	int days;                       /* popseen: on how many days the server was seen, */
	gint64 newest;                  /* when the newest message of all came there */
	gboolean look;                  /* the whole list is to be gone through */
	gboolean bad;                   /* ...and the next time again: a file here isn't good any more */
	int parts, unsure;              /* messages that came a good deal shorter than they are; that may be whole or not */
	int little;                     /* how many are here that came a little shorter, */
	gboolean parts_too;             /* and whether it's time to ask for such again */
	gboolean asked;                 /* one that came in part was asked for again: once in a visit is enough */
	GPtrArray *old;                 /* strings that some of the tables may still use */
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

/* Each visit, first: whose names are known, and how many days the server has been seen on. A clock can jump, and "remove after 14
 * days" mustn't believe it: so days are counted as well as calculated, one at most from one visit to the next (remove_there). */
static gboolean begin_visit(Visit *v, GError **err)
{
	PopBox *b = v->b;
	const Account *a = b->a;
	char *who = g_strdup_printf("%s at %s", a->imap_user && *a->imap_user ? a->imap_user : a->email ? a->email : "", a->imap_host ? a->imap_host : "");
	char *server = g_ascii_strdown(who, -1), *was = NULL;
	gboolean failed = FALSE;
	gint64 now = now_s(), day_at = 0;
	sqlite3_stmt *s = with(b->db, "SELECT days, day_at, newest, look, server FROM popseen WHERE account=?1", a->id, 0, 0, 0);
	if (store_row(s, &failed)) {
		v->days = sqlite3_column_int(s, 0);
		day_at = sqlite3_column_int64(s, 1);
		v->newest = sqlite3_column_int64(s, 2);
		v->look = sqlite3_column_int(s, 3) != 0;
		was = g_strdup((const char *)sqlite3_column_text(s, 4));
	}
	sqlite3_finalize(s);
	gboolean day = now > NO_CLOCK && (now >= day_at + NEW_DAY || now < day_at), other = g_strcmp0(was, server) != 0;
	gboolean ok = !failed;
	if (ok && (day || other)) {
		ok = store_begin(b->db);
		do_sql(b->db, "INSERT OR IGNORE INTO popseen(account) VALUES(?1)", a->id, 0, 0, 0);
		if (day) {
			/* (a clock that has gone back: the days go on from there) */
			if (now >= day_at + NEW_DAY)
				v->days = MAX(v->days, (int)ask_sql(b->db, "SELECT MAX(day) FROM popped WHERE account=?1", a->id, 0, 0, 0)) + 1;
			do_sql(b->db, "UPDATE popseen SET days=?2, day_at=?3 WHERE account=?1", a->id, v->days, now, 0);
		}
		if (other) {
			sqlite3_stmt *u = with(b->db, "UPDATE popseen SET server=?2 WHERE account=?1", a->id, 0, 0, 0);
			sqlite3_bind_text(u, 2, server, -1, SQLITE_TRANSIENT);
			store_run(u);
			sqlite3_finalize(u);
			/* (another server's names, or another user's, say nothing: the messages themselves are compared. What was fetched
			 * from the one before isn't forgotten after REMEMBER: there may be a way back to it) */
			if (was) {
				dbg("%s: its server or its user is another one", a->id);
				do_sql(b->db, "UPDATE popped SET uidl=NULL, told=0, gone=CASE WHEN gone>0 THEN gone ELSE ?2 END WHERE account=?1", a->id,
				       MAX(now, 1) + EARLIER_SERVER, 0, 0);
				v->look = TRUE;
			}
		}
		ok = store_commit(b->db) && ok;
		if (ok && day)
			clear_found(b, v->days);
	}
	g_free(who);
	g_free(server);
	g_free(was);
	return ok || (failed ? cant_read(err) : disk_error(err));
}

/* The rule for "after N days", as SQL and in remove_there: N days have gone by since it came; and that isn't only what the clock
 * says, but either Mail has seen the server on N days since, or a message came there N days later. */
#define TOLD_OFTEN "10"
G_STATIC_ASSERT(TELL_MOST == 10);
static gboolean due(Visit *v)
{
	const Account *a = v->b->a;
	sqlite3 *db = v->b->db;
	gint64 now = now_s(), days = (gint64)a->pop_days * DAY;
	if (!a->pop_leave)
		return ask_sql(db, "SELECT EXISTS (SELECT 1 FROM popped WHERE account=?1 AND gone=0 AND (part=0 OR uid=0) AND uidl IS NOT NULL AND told<" TOLD_OFTEN ")", a->id, 0, 0, 0);
	if (a->pop_days > 0 && now > NO_CLOCK &&
	    ask_sql(db, "SELECT EXISTS (SELECT 1 FROM popped WHERE account=?1 AND gone=0 AND at<=?2 AND at>0 AND (part=0 OR uid=0) AND uidl IS NOT NULL AND told<" TOLD_OFTEN
			" AND (at<=?3 OR day<=?4))", a->id, now - days, v->newest - days, v->days - a->pop_days))
		return TRUE;
	return a->pop_follow &&
	       ask_sql(db, "SELECT EXISTS (SELECT 1 FROM popped WHERE account=?1 AND gone=0 AND (part=0 OR uid=0) AND uidl IS NOT NULL AND told<" TOLD_OFTEN " AND (uid=0 OR"
			   " uid IN (SELECT m.uid FROM msgs m, folders f WHERE f.account=?1 AND f.role=5 AND m.folder=f.id)))", a->id, 0, 0, 0);
}

/* All that has been fetched. NULL: it can't be read (and what isn't known would be fetched once more). */
static GPtrArray *load_had(PopBox *b)
{
	GPtrArray *a = g_ptr_array_new_with_free_func(had_free);
	gboolean failed = FALSE;
	sqlite3_stmt *s = with(b->db, "SELECT id, uidl, size, uid, at, told, gone, lost, part, day FROM popped WHERE account=?1 ORDER BY id", b->a->id, 0, 0, 0);
	while (store_row(s, &failed)) {
		Had *h = g_new0(Had, 1);
		h->id = sqlite3_column_int64(s, 0);
		h->uidl = g_strdup((const char *)sqlite3_column_text(s, 1));
		h->size = sqlite3_column_int64(s, 2);
		h->uid = (guint32)sqlite3_column_int64(s, 3);
		h->at = sqlite3_column_int64(s, 4);
		h->told = sqlite3_column_int(s, 5);
		h->gone = sqlite3_column_int64(s, 6);
		h->lost = sqlite3_column_int(s, 7);
		h->part = sqlite3_column_int(s, 8);
		h->day = sqlite3_column_int(s, 9);
		g_ptr_array_add(a, h);
	}
	sqlite3_finalize(s);
	if (failed) {
		g_ptr_array_free(a, TRUE);
		return NULL;
	}
	return a;
}

static gboolean load_ids(Visit *v, Had *h)
{
	if (h->whole)
		return TRUE;
	sqlite3_stmt *s = with(v->b->db, "SELECT head, whole FROM popped WHERE id=?1", NULL, h->id, 0, 0);
	if (store_row(s, &v->unread)) {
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

/* Is H to be fetched once more, because not all of it came? At the next visits, then once in LOOK_AGAIN, and not for ever. */
static gboolean ask_again(const Visit *v, const Had *h)
{
	int times = h->part % PART_LITTLE;
	return h->uid && h->part > 0 && times < PART_MOST && (h->part < PART_LITTLE || v->little <= LITTLE_MOST) && (times < TROUBLE_MOST || v->parts_too)
	       && !v->asked;
}

static int count_little(const Visit *v)
{
	int n = 0;
	for (guint i = 0; i < v->had->len; i++) {
		const Had *h = v->had->pdata[i];
		n += h->uid && h->part > PART_LITTLE;
	}
	return n;
}

/* H came again, and is as it was: so PART goes for it, once more. */
static void still_part(Visit *v, Had *h, int part)
{
	if (part > 0)
		part += h->part > 0 ? MIN(h->part % PART_LITTLE, PART_MOST - 1) : 0;
	if (part == h->part || h->part == PART_ASIDE)
		return;
	if (!store_begin(v->b->db))
		return;
	do_sql(v->b->db, "UPDATE popped SET part=?2 WHERE id=?1", NULL, h->id, part, 0);
	if (store_commit(v->b->db))
		h->part = part;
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
	/* (while it wasn't there, its days there weren't counted) */
	sqlite3_stmt *s = with(db, "UPDATE popped SET size=?2, day=CASE WHEN gone>0 THEN ?3 ELSE day END, gone=0, uidl=?4 WHERE id=?1", NULL, h->id, w->size, v->days);
	sqlite3_bind_text(s, 4, w->uidl, -1, SQLITE_TRANSIENT);
	store_run(s);
	sqlite3_finalize(s);
	if (store_commit(db)) {
		h->day = h->gone ? v->days : h->day;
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
 * the server's names go from one message to the next, and none of them is to be believed. (Where the names are only numbers, one
 * that's wrong is enough.) */
static gboolean names_moved(Visit *v, const Want *w, const char *id)
{
	if (!w->same || v->m->doubt)
		return FALSE;
	if (v->numbers) {
		if (w->same->gone || w->same->told)
			return FALSE;           /* (that one isn't there any more: the numbers begin again, and it's known) */
		dbg("%s: its names for messages are numbers, and they've moved", v->b->a->id);
		return v->m->doubt = v->anew = TRUE;
	}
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

/* H was fetched again. Does it keep its number? Not if its place in the list is gone (then it's as good as new), nor if another
 * message has that number too. -1: that can't be read. */
static int keeps_number(PopBox *b, const Had *h)
{
	gboolean failed = FALSE;
	sqlite3_stmt *s = with(b->db, "SELECT EXISTS (SELECT 1 FROM msgs m, folders f WHERE f.account=?1 AND m.folder=f.id AND m.uid=?2)"
				      " AND NOT EXISTS (SELECT 1 FROM popped WHERE account=?1 AND uid=?2 AND id!=?3)", b->a->id, h->uid, h->id, 0);
	int keeps = store_row(s, &failed) && sqlite3_column_int(s, 0);
	sqlite3_finalize(s);
	return failed ? -1 : keeps;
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
		int keeps = w->is ? keeps_number(b, w->is) : 0;
		w->to = keeps > 0 ? w->is->uid : w->uid;
		/* (what's there of one that was bad, or not all of it: nothing is written over it) */
		ok = keeps >= 0 && (w->to == w->uid || !have_file(acct, w->to) || put_apart(b, w->to));
		ok = ok && (w->named = name_file(acct, w->uid, w->to));
	}
	ok = ok && sync_names(acct);
	GArray *ids = g_array_new(FALSE, FALSE, sizeof(gint64)), *boxes = g_array_new(FALSE, FALSE, sizeof(gint64));
	char **texts = g_new0(char *, n + 1);
	gint64 *at = g_new0(gint64, n), newest = v->newest;
	store_durable(b->db, TRUE);
	if (ok && (ok = store_begin(b->db))) {
		gint64 now = now_s();
		for (guint i = 0; i < n; i++) {
			Want *w = v->batch->pdata[i];
			gboolean here = w->is && w->to == w->is->uid;
			if (!here || w->renew) {
				GBytes *raw = popbox_read(acct, w->to);
				gint64 id = 0, came = 0, box = v->inbox;
				reading(b, w->to);
				if (raw && here)
					id = store_renew_here(b->db, acct, w->to, raw, came_at(raw), &box, &texts[i]);
				else if (raw)
					id = store_add_here(b->db, v->inbox, w->to, 0, raw, came_at(raw), &texts[i]);
				came = raw ? received_at(raw) : 0;
				if (raw)
					g_bytes_unref(raw);
				if (!id) {
					ok = FALSE;
					continue;
				}
				if (here)
					touched(boxes, box);
				else
					g_array_append_val(ids, id);
				if (!w->is) {
					if (w->same && !w->same->num)   /* (that name was another message's before) */
						do_sql(b->db, "UPDATE popped SET uidl=NULL, gone=?2 WHERE id=?1", NULL, w->same->id, now, 0);
					at[i] = remember(b, w->uidl, w->size, w->head, w->whole, w->to, came, w->part);
					w->row = sqlite3_last_insert_rowid(b->db);
				}
				if (came <= now + DAY)  /* (one from the future says nothing about today) */
					newest = MAX(newest, came);
			}
			if (w->is) {            /* (one whose file was missing or bad, or not all of it) */
				if (w->part > 0 && w->is->part > 0)
					w->part += MIN(w->is->part % PART_LITTLE, PART_MOST - 1);
				sqlite3_stmt *s = with(b->db, "UPDATE popped SET uid=?2, lost=0, part=?3, head=?4, whole=?5 WHERE id=?1", NULL, w->is->id, w->to, w->part);
				sqlite3_bind_text(s, 4, w->head, -1, SQLITE_TRANSIENT);
				sqlite3_bind_text(s, 5, w->whole, -1, SQLITE_TRANSIENT);
				store_run(s);
				sqlite3_finalize(s);
			}
		}
		reading(b, 0);
		if (ok) {
			store_folder_grew(b->db, v->inbox, ids->len);
			do_sql(b->db, "UPDATE popseen SET newest=?2 WHERE account=?1", acct, newest, 0, 0);
		} else
			store_rollback(b->db);
		ok = store_commit(b->db) && ok;
	}
	store_durable(b->db, FALSE);
	if (ok) {
		v->newest = newest;
		g_mutex_unlock(&taking);
	}
	for (guint i = 0; i < n; i++) {
		Want *w = v->batch->pdata[i];
		if (!ok) {
			remove_file(acct, w->uid, TRUE);
			if (w->named && w->to == w->uid)
				remove_file(acct, w->uid, FALSE);
			continue;
		}
		w->settled = TRUE;
		Had *h = w->is;
		if (!h) {
			h = g_new0(Had, 1);
			h->id = w->row;
			h->size = w->size;
			h->at = at[i];
			h->day = v->days;
			h->uidl = g_strdup(w->uidl);
			h->num = w->num;
			h->sure = TRUE;
			if (w->same && !w->same->num)
				w->same->gone = now_s();
			g_ptr_array_add(v->had, h);
			v->saved++;
			v->parts += w->part > 0 && w->part < PART_LITTLE;
			v->unsure += w->part < 0 || w->part > PART_LITTLE;
		} else {
			/* (what it was known by is in the tables of this visit still) */
			g_ptr_array_add(v->old, h->head);
			g_ptr_array_add(v->old, h->whole);
			h->head = g_strdup(w->head);
			h->whole = g_strdup(w->whole);
		}
		h->uid = w->to;
		h->part = w->part;
		h->lost = FALSE;
		if (!w->is || w->renew || texts[i])
			words_put(b, w->to, texts[i] ? texts[i] : "");
	}
	if (!ok)
		g_mutex_unlock(&taking);
	for (guint i = 0; i < n; i++)
		g_free(texts[i]);
	g_free(texts);
	g_free(at);
	g_ptr_array_set_size(v->batch, 0);
	v->batch_bytes = 0;
	if (ok && v->w->arrived) {
		GArray *none = g_array_new(FALSE, FALSE, sizeof(gint64));
		v->w->arrived(v->inbox, ids, v->w->u);
		for (guint i = 0; i < boxes->len; i++)
			v->w->arrived(g_array_index(boxes, gint64, i), none, v->w->u);
		g_array_unref(none);
	}
	g_array_unref(ids);
	g_array_unref(boxes);
	return ok || v->cut || disk_error(err);
}

/* ---- The pieces of a message, as they come ---- */

static gboolean to_file(const char *d, gsize n, gpointer u, GError **err)
{
	Want *w = u;
	for (const char *p = d; (p = memchr(p, '\n', (gsize)(d + n - p))); p++) {
		w->ends++;
		w->bare += (p > d ? p[-1] : w->last) != '\r';
	}
	if (n)
		w->last = d[n - 1];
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

/* The headers TOP are those of another message than H, and H's name is on them. Another letter, too? (Some servers change a
 * message's headers each time they send it, and that isn't a reason to have it twice.) Only if both have an ID. */
static gboolean another_letter(Visit *v, const Had *h, const GString *top)
{
	char *is = mime_header(top->str, top->len, "Message-ID");
	sqlite3_stmt *s = with(v->b->db, "SELECT m.msgid FROM msgs m, folders f WHERE f.account=?1 AND m.folder=f.id AND m.uid=?2", v->b->a->id, h->uid, 0, 0);
	const char *was = store_row(s, &v->unread) ? (const char *)sqlite3_column_text(s, 0) : NULL;
	gboolean yes = is && *is && was && *was && !strstr(is, was);
	sqlite3_finalize(s);
	g_free(is);
	return yes;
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
		if (w->check && h != w->same && !another_letter(v, w->same, w->top)) {
			h = w->same;
		} else if (w->check && h != w->same) {
			dbg("%s: its name for message %u was another one's before", v->b->a->id, w->num);
			v->m->doubt = v->anew = TRUE;
		}
		/* (one whose file is missing has to come whole, and so has one that came in part) */
		if (h && !h->lost && !ask_again(v, h))
			is_known(v, w, h);
		*enough = pop_doubtful(v->p) || v->anew || ((!h || (v->numbers && h != w->same)) && names_moved(v, w, w->head));
	} else if (w->check && pop_usable(v->p)) {
		is_known(v, w, w->same);        /* (nothing speaks against it) */
	}
	g_string_free(w->top, TRUE);
	w->top = NULL;
	if (v->unread) {
		g_clear_error(&e);
		return cant_read(err);
	}
	if (!ok && !pop_usable(v->p)) {
		g_propagate_error(err, e);
		return FALSE;
	}
	g_clear_error(&e);              /* (no TOP for this one: it's fetched) */
	return TRUE;
}

/* Has all of it come? The end may be a proper one, though the server couldn't read its own file to the end: so it has to be as long
 * as the server's list says. Some count the line ends as they send them, some two bytes for each and some one, whatever they send;
 * and some put one more line end after the message than they have counted. -> popped.part */
static int came_whole(const Want *w)
{
	const gint64 most = w->got + w->bare, counts[] = {w->got, most, w->got - (w->ends - w->bare)};
	if (!w->got)
		return 1;
	if (w->size < 0)
		return PART_UNSURE;
	for (gsize i = 0; i < G_N_ELEMENTS(counts); i++)
		if (w->size <= counts[i] && w->size >= counts[i] - 2)
			return 0;
	return w->size < most ? PART_UNSURE : most * 10 < w->size * 9 ? 1 : PART_LITTLE + 1;
}

/* One of ours that came only in part (or may have), and has these headers. */
static Had *find_part(Visit *v, const Want *w)
{
	if (w->same && w->same->uid && w->same->part && w->same->part != PART_ASIDE && load_ids(v, w->same) && !g_strcmp0(w->same->head, w->head))
		return w->same;
	GPtrArray *a = v->heads ? g_hash_table_lookup(v->heads, w->head) : NULL;
	for (guint i = 0; a && i < a->len; i++) {
		Had *h = a->pdata[i];
		if (!h->num && h->uid && h->part > 0)
			return h;
	}
	return NULL;
}

/* Is H's file here, and is it still what it was when it came? */
static gboolean file_good(Visit *v, Had *h)
{
	char head[ID_LEN], whole[ID_LEN];
	GBytes *raw = load_ids(v, h) ? popbox_read(v->b->a->id, h->uid) : NULL;
	gsize n = 0;
	const char *d = raw ? g_bytes_get_data(raw, &n) : NULL;
	if (raw)
		ids_of(d ? d : "", n, head, whole);
	gboolean good = raw && !strcmp(whole, h->whole);
	if (raw)
		g_bytes_unref(raw);
	return good;
}

static gint64 bytes_here(const char *acct, guint32 uid)
{
	struct stat st;
	char *f = file_of(acct, uid, FALSE);
	gint64 n = lstat(f, &st) == 0 ? (gint64)st.st_size : -1;
	g_free(f);
	return n;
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
	w->got = w->ends = w->bare = 0;
	w->last = 0;
	gboolean ok = pop_take_message(v->p, to_file, w, &e);
	w->part = came_whole(w);
	/* (a part of it is here: it's no trouble if there isn't more yet) */
	gboolean some = w->same && w->same->uid && w->same->part > 0;
	if (ok && !some && (!w->got || (w->part == 1 && w->got < w->size / 2 && troubled(v, w) < TROUBLE_MOST - 1))) {
		/* (most of it is missing: perhaps it's better the next time) */
		in_trouble(v, w, _("The server sent only a part of it."));
	} else if (ok) {
		char *part = file_of(acct, w->uid, TRUE);
		GBytes *m = read_file(part);
		gsize n = 0;
		const char *d = m ? g_bytes_get_data(m, &n) : NULL;
		ids_of(d ? d : "", n, w->head, w->whole);
		g_free(part);
		if (!m) {
			remove_file(acct, w->uid, TRUE);
			return disk_error(err);
		}
		g_bytes_unref(m);
		Had *h = w->same && load_ids(v, w->same) && !g_strcmp0(w->same->whole, w->whole) ? w->same : find_loose(v->wholes, w->whole, -1);
		if (!h && (h = find_part(v, w)))
			w->renew = TRUE;
		if (v->unread) {
			remove_file(acct, w->uid, TRUE);
			return cant_read(err);
		}
		if (h)
			is_known(v, w, h);
		if (!h || (v->numbers && h != w->same))
			names_moved(v, w, w->whole);
		if (h && h->lost && !w->renew && file_good(v, h)) {
			do_sql(b->db, "UPDATE popped SET lost=0 WHERE id=?1", NULL, h->id, 0, 0);
			h->lost = FALSE;
		}
		if (h && h->lost)               /* (what the list says of it may be from a bad file too) */
			w->renew = TRUE;
		/* (of one that's here in part: this one, if it's more) */
		gboolean save = !h || h->lost || (w->renew && h->num && (!w->part || w->got > bytes_here(acct, h->uid)));
		if (h && !save)
			still_part(v, h, w->part);
		if (!v->anew && save) {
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
		if (!w->same->sure && !v->unread) {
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
	return !v->unread || cant_read(err);
}

/* Is H here for good? Its file can be read, and is still what it was when it came (read once more, all of it, before the only other
 * one is removed: files go bad, and disks); and it's in the list, or nobody would know of it. Deleted here by hand, it needn't be. */
static gboolean safely_here(Visit *v, Had *h)
{
	if (!h->uid)
		return TRUE;
	if (h->lost)
		return FALSE;
	sqlite3_stmt *s = with(v->b->db, "SELECT COUNT(*) FROM msgs m, folders f WHERE f.account=?1 AND m.folder=f.id AND m.uid=?2", v->b->a->id, h->uid, 0, 0);
	gboolean listed = store_row(s, &v->unread) && sqlite3_column_int(s, 0) > 0;
	sqlite3_finalize(s);
	if (!listed) {
		dbg("%s: message %u isn't in the list", v->b->a->id, h->uid);
		return FALSE;
	}
	gboolean good = file_good(v, h);
	if (!good && !v->unread) {
		dbg("%s: the file of message %u isn't what it was", v->b->a->id, h->uid);
		is_lost(v->b, h->uid);
		h->lost = v->bad = TRUE;
	}
	return good;
}

static int last_first(gconstpointer a, gconstpointer b)
{
	guint x = (*(Want *const *)a)->num, y = (*(Want *const *)b)->num;
	return x > y ? -1 : x < y;
}

/* The messages that aren't to be on the server any longer. Only those that are known, on this visit, to be the ones we have. */
static gboolean remove_there(Visit *v, GError **err)
{
	PopBox *b = v->b;
	const Account *a = b->a;
	gint64 now = now_s(), days = (gint64)a->pop_days * DAY;
	gboolean clock = now > NO_CLOCK;
	GHashTable *trash = NULL;
	if (a->pop_leave && a->pop_follow) {
		gboolean whole = TRUE;          /* (or fewer go, this time) */
		GArray *u = uids_from(b->db, "SELECT m.uid FROM msgs m, folders f WHERE f.account=? AND f.role=5 AND m.folder=f.id", a->id, &whole);
		trash = g_hash_table_new(NULL, NULL);
		for (guint i = 0; i < u->len; i++)
			g_hash_table_add(trash, GUINT_TO_POINTER(g_array_index(u, guint32, i)));
		g_array_unref(u);
	}
	GPtrArray *go = g_ptr_array_new_with_free_func(want_free);
	GPtrArray *look = g_ptr_array_new();
	for (guint i = 0; i < v->had->len && !v->more; i++) {
		Had *h = v->had->pdata[i];
		if (!h->num || h->told >= TELL_MOST || (h->part && h->uid))
			continue;
		gboolean time = a->pop_days > 0 && clock && h->at > 0 && h->at <= now - days && (h->at <= v->newest - days || h->day <= v->days - a->pop_days);
		gboolean here = trash && (!h->uid || g_hash_table_contains(trash, GUINT_TO_POINTER(h->uid)));
		if (a->pop_leave && !time && !here)
			continue;
		if (!safely_here(v, h)) {       /* (never the only one there is) */
			if (v->unread)
				break;
			continue;
		}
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
	gboolean ok = !v->unread || cant_read(err);
	ok = ok && (!look->len || in_turn(v, pop_has_top(v->p) ? POP_TOP : POP_RETR, look, take_look, err));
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
		/* (from the highest number down: some servers count anew at once, though they mustn't) */
		g_ptr_array_sort(go, last_first);
		ok = ok && in_turn(v, POP_DELE, go, take_dele, err);
	}
	g_ptr_array_free(go, TRUE);
	if (trash)
		g_hash_table_unref(trash);
	return ok;
}

/* ---- A visit ---- */

/* Are the server's names for its messages only their numbers? (The next message has it, when one before it goes.) */
static gboolean only_numbers(guint count, GPtrArray *names)
{
	char is[16];
	gboolean yes = names && names->len >= count && count > 0;
	for (guint n = 1; yes && n <= count; n++) {
		g_snprintf(is, sizeof is, "%u", n);
		yes = !g_strcmp0(names->pdata[n - 1], is);
	}
	return yes;
}

/* What the server has against what's been fetched: WANTS gets what isn't known, or isn't sure. No comparison is made twice, so
 * a mailbox of many thousands is a matter of its length. EMPTY: the server says that there's nothing at all. FALSE: what's been
 * fetched can't be read. */
static gboolean compare(Visit *v, guint count, gboolean empty, GPtrArray *names, GArray *sizes)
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
	Had *last = NULL, *seen = NULL;
	v->numbers = only_numbers(count, names);
	for (guint n = 1; n <= count; n++) {
		const char *uidl = names && n <= names->len ? names->pdata[n - 1] : NULL;
		gint64 size = sizes && n <= sizes->len ? g_array_index(sizes, gint64, n - 1) : -1;
		/* (one name for two messages: the second has none) */
		if (uidl && !g_hash_table_add(twice, (gpointer)uidl))
			uidl = NULL;
		Had *h = uidl ? g_hash_table_lookup(by_name, uidl) : NULL;
		if (h && !v->m->doubt && !h->gone && !h->told && !h->lost && !ask_again(v, h) && (h->size == size || h->size < 0 || size < 0)) {
			h->num = n;
			last = h;
			seen = h->uid && !h->part ? h : seen;
			continue;
		}
		Want *w = g_new0(Want, 1);
		w->num = n;
		w->uidl = uidl;
		w->size = size;
		w->same = h;
		w->fd = -1;
		w->again = h && !v->m->doubt && !h->lost && h->size == size && ask_again(v, h);
		unsure = TRUE;
		g_ptr_array_add(v->wants, w);
	}
	/* Names that are only numbers: the last one that's known is looked at. If it's still the same message, none before it has gone,
	 * and they all are; if not, names_moved. With other names, too, the last one is looked at, if TOP will do: a server may give a
	 * name again, or go by the message's place, and when the sizes are alike as well nothing else would show it. */
	gboolean check = !v->numbers && seen && pop_has_top(v->p);
	if (check)
		last = seen;
	if ((v->numbers && last) || check) {
		Want *w = g_new0(Want, 1);
		w->num = last->num;
		w->uidl = names->pdata[last->num - 1];
		w->size = last->size;
		w->same = last;
		w->fd = -1;
		w->check = check;
		last->num = 0;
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
		if ((names || empty) && h->uidl && !h->num && !h->gone && !g_hash_table_contains(asked, h)) {
			do_sql(b->db, "UPDATE popped SET gone=?2 WHERE id=?1", NULL, h->id, now, 0);
			h->gone = now;
		}
		if (!h->at && now > NO_CLOCK && (h->num || g_hash_table_contains(asked, h))) {  /* (the clock wasn't set when it came: its days count from now) */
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
		return TRUE;
	/* those that may turn up by another name */
	v->heads = g_hash_table_new_full(g_str_hash, g_str_equal, NULL, (GDestroyNotify)g_ptr_array_unref);
	v->wholes = g_hash_table_new_full(g_str_hash, g_str_equal, NULL, (GDestroyNotify)g_ptr_array_unref);
	sqlite3_stmt *s = with(b->db, "SELECT id, head, whole FROM popped WHERE account=?1 AND (uidl IS NULL OR gone>0 OR ?2) ORDER BY id", acct,
			       v->m->doubt, 0, 0);
	gboolean failed = FALSE;
	for (guint i = 0; store_row(s, &failed);) {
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
	return !failed;
}

/* The next messages first where there are many (what's new is on top at once), those that have made trouble last. */
static GPtrArray *in_order(Visit *v)
{
	GPtrArray *a = g_ptr_array_new();
	guint n = v->wants->len;
	/* (then those of which a part is here, the least often asked for first, and then those there was trouble with: each of them may be
	 * the end of this connection) */
	for (int turn = 0; turn <= PART_MOST + 1; turn++)
		for (guint i = 0; i < n; i++) {
			Want *w = v->wants->pdata[n > 100 ? n - 1 - i : i];
			if (!w->settled && (troubled(v, w) > 0 ? PART_MOST + 1 : w->again ? w->same->part % PART_LITTLE : 0) == turn)
				g_ptr_array_add(a, w);
		}
	return a;
}

/* Worth asking for its headers only: something of that size is known, and they'd tell. */
static gboolean may_be_known(const Want *w, GHashTable *sizes)
{
	return !w->again && (w->check || (w->size > 0 && ((w->same && w->same->size == w->size && !w->same->lost) || g_hash_table_contains(sizes, &w->size))));
}

static gboolean visit(Visit *v, gboolean *again, GError **err)
{
	PopBox *b = v->b;
	PopMemory *m = v->m;
	guint count = 0;
	guint64 size = 0;
	if (!pop_stat(v->p, &count, &size, err) || !begin_visit(v, err))
		return FALSE;
	gboolean must = v->look || due(v);
	if (m->settled && !must && count == m->count && size == m->size && g_get_monotonic_time() - m->looked < LOOK_AGAIN)
		return TRUE;                    /* nothing new, nothing to remove */
	m->settled = FALSE;

	GError *e = NULL;
	guint said = count;
	GPtrArray *names = NULL;
	GArray *sizes = NULL;
	v->had = load_had(b);
	if (!v->had)
		return cant_read(err);
	v->little = count_little(v);
	v->parts_too = !m->parts_at || g_get_monotonic_time() - m->parts_at >= LOOK_AGAIN;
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
		/* (its lists say how many there are, if they come: STAT can claim any number) */
		guint most = MAX(names ? names->len : 0, sizes ? sizes->len : 0);
		count = names && sizes ? most : MAX(most, MIN(count, most + 1000));
	}
	if (!compare(v, count, !said, names, sizes)) {
		if (names)
			g_ptr_array_unref(names);
		if (sizes)
			g_array_unref(sizes);
		return cant_read(err);
	}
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
	if (ok && !v->cut && !*again) {
		/* (all have been looked at, and have their numbers now: if those move again, it shows) */
		if (v->numbers)
			m->doubt = FALSE;
		if (v->look && !v->bad)
			do_sql(b->db, "UPDATE popseen SET look=0 WHERE account=?1", b->a->id, 0, 0, 0);
	}
	gboolean soon = FALSE;          /* (one that came in part is asked for again at the next visit) */
	if (ok && !v->cut && !*again && v->parts_too)
		m->parts_at = g_get_monotonic_time();
	v->parts_too = v->asked = FALSE;
	v->little = count_little(v);
	for (guint i = 0; i < v->had->len && !soon; i++)
		soon = ((Had *)v->had->pdata[i])->num && ask_again(v, v->had->pdata[i]);
	if (ok && !v->cut && !*again && !v->told && v->troubles == v->lasting && !soon) {
		m->settled = TRUE;
		m->count = said;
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
	if (!popbox_ours(b, err))
		return FALSE;
	if (!b->tidied) {
		/* (what's left of messages that didn't come whole, if Mail was stopped just then) */
		GArray *parts = g_array_new(FALSE, FALSE, sizeof(guint32));
		g_mutex_lock(&taking);
		list_files(b->a->id, NULL, ".part", parts);
		for (guint i = 0; i < parts->len; i++)
			remove_file(b->a->id, g_array_index(parts, guint32, i), TRUE);
		g_mutex_unlock(&taking);
		g_array_unref(parts);
		b->tidied = TRUE;
	}
	gboolean asked = FALSE;
	for (int idle = 0; ok && again && idle < 4;) {
		again = FALSE;
		Pop *p = account_pop_connect(b->a, err);
		if (!p)
			return FALSE;
		if (w->using)
			w->using(p, w->u);
		m->delay = pop_login_delay(p);
		Visit v = {.b = b, .p = p, .m = m, .w = w, .inbox = role_box(b, ROLE_INBOX), .asked = asked};
		v.wants = g_ptr_array_new_with_free_func(want_free);
		v.batch = g_ptr_array_new();
		v.old = g_ptr_array_new_with_free_func(g_free);
		ok = v.inbox ? visit(&v, &again, err) : cant_read(err);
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
		if (note && v.parts && !*note)
			*note = g_strdup_printf(v.parts == 1 ? _("A message at %s came shorter than it should be. Mail keeps what came, and will ask for the rest again. Until then the message stays on the server.")
							     : _("Some messages at %s came shorter than they should be. Mail keeps what came, and will ask for the rest again. Until then they stay on the server."),
						b->a->imap_host);
		/* (it matters only where messages are to be removed) */
		if (note && v.unsure && !*note && (!b->a->pop_leave || b->a->pop_days > 0 || b->a->pop_follow))
			*note = g_strdup_printf(v.unsure == 1 ? _("Mail can’t be sure that a message at %s came whole, so it leaves it on the server as well.")
							      : _("Mail can’t be sure that some messages at %s came whole, so it leaves them on the server as well."),
						b->a->imap_host);
		for (guint i = 0; i < v.wants->len; i++)
			asked |= ((Want *)v.wants->pdata[i])->again;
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
		g_ptr_array_free(v.old, TRUE);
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
	char *mark = mark_file(acct);
	unlink(mark);
	g_free(mark);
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
