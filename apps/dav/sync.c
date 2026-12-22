/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Two-way sync of vdir folders with CalDAV and CardDAV servers, and the folders
 * themselves.
 *
 * Each folder of an account's has ".g4sync.ini": the collection's address on the
 * server, its ctag when last synced (a tag that changes with anything in it: if it
 * hasn't, and nothing changed here, there's nothing to do), and for each file the
 * server's etag, the file's SHA-1 then, and its address. A file whose SHA-1 differs
 * was changed here and is sent; one whose etag differs on the server was changed there
 * and is fetched; one that's gone was deleted. When both sides changed the same item,
 * the server's copy wins (it's what every other device sees).
 *
 * "Gone" has to be certain before anything is deleted on the server: a file that's there
 * but can't be read, a folder that can't be listed to its end, or one that's being taken
 * away with its account, sends nothing (local_files, absent, still_ours).
 *
 * Changes made here to the folders themselves wait for the next sync: a new calendar
 * on an account is a folder marked "create", a renamed one "rename", a deleted one
 * "deleted" (and hidden until the server is told).
 *
 * It runs in a thread of its own, one sync at a time per program; two programs (the
 * window and the alert daemon) don't sync one account at once: each holds a lock on
 * it (flock) while it works. */
#include "dav.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <glib/gstdio.h>
#include "g4tr.h"

#define STATE ".g4sync.ini"
#define BASE ".g4base"
#define MAX_ITEM (8 * 1024 * 1024)

/* ---- Folders ---- */

char *vdir_root(DavKind kind)
{
	return g_build_filename(g_get_user_data_dir(), "g4linux", kind == DAV_CALDAV ? "calendars" : "contacts", NULL);
}

static char *read_line_file(const char *dir, const char *name)
{
	g_autofree char *path = g_build_filename(dir, name, NULL);
	char *s = NULL;
	if (!g_file_get_contents(path, &s, NULL, NULL))
		return NULL;
	g_strstrip(s);
	if (!*s || !g_utf8_validate(s, -1, NULL)) {
		g_free(s);
		return NULL;
	}
	return s;
}

static gboolean write_line_file(const char *dir, const char *name, const char *value, GError **err)
{
	g_autofree char *path = g_build_filename(dir, name, NULL);
	g_autofree char *data = g_strconcat(value, "\n", NULL);
	return g_file_set_contents_full(path, data, -1, G_FILE_SET_CONTENTS_CONSISTENT, 0600, err);
}

static GKeyFile *state_load(const char *dir)
{
	GKeyFile *k = g_key_file_new();
	g_autofree char *path = g_build_filename(dir, STATE, NULL);
	g_key_file_load_from_file(k, path, G_KEY_FILE_NONE, NULL);
	return k;
}

/* The names in a folder, all of them, or NULL (errno says why): one that can't be read to its end isn't a shorter one.
 * st: the folder itself. */
static GPtrArray *names_in(const char *dir, struct stat *st)
{
	DIR *d = opendir(dir);
	if (!d)
		return NULL;
	GPtrArray *out = g_ptr_array_new_with_free_func(g_free);
	const struct dirent *f = NULL;
	int why = fstat(dirfd(d), st) != 0 ? errno : 0;
	while (!why && (errno = 0, (f = readdir(d))))
		if (f->d_name[0] != '.')
			g_ptr_array_add(out, g_strdup(f->d_name));
	if (!why)
		why = errno;
	closedir(d);
	if (why)
		g_clear_pointer(&out, g_ptr_array_unref);
	errno = why;
	return out;
}

/* Something here can't be read (a failing disk, a file that isn't ours to read): then nothing in the folder is synced, and
 * that's said. */
static void unreadable(GError **err, const char *dir, int why)
{
	g_autofree char *name = read_line_file(dir, "displayname"), *base = g_path_get_basename(dir);
	g_set_error(err, DAV_ERROR, DAV_ERR_HERE, _("“%s” can’t be read on this computer (%s), so nothing in it was sent or deleted."),
		    name ? name : base, g_strerror(why));
}

/* state_load for a sync, which takes a file that the state doesn't have for a new one: if the state is there and can't be
 * read it isn't an empty one, but NULL (and err). */
static GKeyFile *state_read(const char *dir, GError **err)
{
	g_autofree char *path = g_build_filename(dir, STATE, NULL), *data = NULL;
	g_autoptr(GError) e = NULL;
	gsize len = 0;
	if (!g_file_get_contents(path, &data, &len, &e) && !g_error_matches(e, G_FILE_ERROR, G_FILE_ERROR_NOENT)) {
		unreadable(err, dir, g_access(path, R_OK) != 0 ? errno : EIO);
		return NULL;
	}
	GKeyFile *k = g_key_file_new();
	if (data)
		g_key_file_load_from_data(k, data, len, G_KEY_FILE_NONE, NULL);
	return k;
}

static gboolean state_save(const char *dir, GKeyFile *k, GError **err)
{
	g_autofree char *path = g_build_filename(dir, STATE, NULL);
	gsize len;
	g_autofree char *data = g_key_file_to_data(k, &len, NULL);
	return g_file_set_contents_full(path, data, len, G_FILE_SET_CONTENTS_CONSISTENT, 0600, err);
}

static gboolean state_bool(GKeyFile *k, const char *key)
{
	return g_key_file_get_boolean(k, "Collection", key, NULL);
}

void vdir_info_free(VdirInfo *i)
{
	if (!i)
		return;
	g_free(i->dir);
	g_free(i->name);
	g_free(i->color);
	g_free(i->account);
	g_free(i->href);
	g_free(i);
}

VdirInfo *vdir_info(const char *dir)
{
	VdirInfo *i = g_new0(VdirInfo, 1);
	i->dir = g_strdup(dir);
	i->name = read_line_file(dir, "displayname");
	if (!i->name)
		i->name = g_path_get_basename(dir);
	i->color = read_line_file(dir, "color");
	g_autoptr(GKeyFile) k = state_load(dir);
	i->account = g_key_file_get_string(k, "Collection", "account", NULL);
	if (i->account && !*i->account)
		g_clear_pointer(&i->account, g_free);
	i->href = g_key_file_get_string(k, "Collection", "href", NULL);
	i->readonly = state_bool(k, "readonly");
	i->deleted = state_bool(k, "deleted");
	return i;
}

static gint by_name(gconstpointer a, gconstpointer b)
{
	const VdirInfo *x = *(VdirInfo *const *)a, *y = *(VdirInfo *const *)b;
	g_autofree char *kx = g_utf8_collate_key(x->name, -1), *ky = g_utf8_collate_key(y->name, -1);
	return strcmp(kx, ky);
}

GPtrArray *vdir_list(const char *root)
{
	GPtrArray *out = g_ptr_array_new_with_free_func((GDestroyNotify)vdir_info_free);
	GDir *d = g_dir_open(root, 0, NULL);
	const char *name;
	while (d && (name = g_dir_read_name(d))) {
		if (name[0] == '.')
			continue;
		g_autofree char *path = g_build_filename(root, name, NULL);
		if (!g_file_test(path, G_FILE_TEST_IS_DIR) || g_file_test(path, G_FILE_TEST_IS_SYMLINK))
			continue;
		VdirInfo *i = vdir_info(path);
		if (i->deleted)
			vdir_info_free(i);
		else
			g_ptr_array_add(out, i);
	}
	if (d)
		g_dir_close(d);
	g_ptr_array_sort(out, by_name);
	return out;
}

static gboolean safe_name(const char *n)
{
	if (!n || !*n || n[0] == '.' || strlen(n) > 200)
		return FALSE;
	for (const char *p = n; *p; p++)
		if (!g_ascii_isalnum(*p) && !strchr("._@+-", *p))
			return FALSE;
	return TRUE;
}

char *vdir_item_name(const char *uid, const char *ext)
{
	if (uid && safe_name(uid) && strlen(uid) < 120)
		return g_strconcat(uid, ext, NULL);
	g_autofree char *sum = g_compute_checksum_for_string(G_CHECKSUM_SHA1, uid ? uid : "", -1);
	return g_strconcat(sum, ext, NULL);
}

gboolean vdir_write(const char *path, const char *data, gsize len, GError **err)
{
	return g_file_set_contents_full(path, data, (gssize)len, G_FILE_SET_CONTENTS_CONSISTENT, 0600, err);
}

char *vdir_create(const char *root, const char *account, const char *name, const char *color, GError **err)
{
	g_mkdir_with_parents(root, 0700);
	g_autofree char *id = g_uuid_string_random();
	id[8] = 0;
	g_autofree char *base = account ? g_strdup_printf("%s-new-%s", account, id) : g_strdup_printf("local-%s", id);
	char *dir = g_build_filename(root, base, NULL);
	if (g_mkdir(dir, 0700) != 0) {
		g_set_error(err, G_FILE_ERROR, g_file_error_from_errno(errno), _("Couldn't make %s: %s"), dir, g_strerror(errno));
		g_free(dir);
		return NULL;
	}
	if (!write_line_file(dir, "displayname", name, err) || (color && !write_line_file(dir, "color", color, err))) {
		g_free(dir);
		return NULL;
	}
	if (account) {
		g_autoptr(GKeyFile) k = g_key_file_new();
		g_key_file_set_string(k, "Collection", "account", account);
		g_key_file_set_boolean(k, "Collection", "create", TRUE);
		if (!state_save(dir, k, err)) {
			g_free(dir);
			return NULL;
		}
	}
	return dir;
}

gboolean vdir_set_name(const char *dir, const char *name, const char *color, GError **err)
{
	if (name && !write_line_file(dir, "displayname", name, err))
		return FALSE;
	if (color && !write_line_file(dir, "color", color, err))
		return FALSE;
	g_autoptr(GKeyFile) k = state_load(dir);
	if (g_key_file_has_group(k, "Collection") && !state_bool(k, "create")) {
		g_key_file_set_boolean(k, "Collection", "rename", TRUE);
		return state_save(dir, k, err);
	}
	return TRUE;
}

static gboolean unsent(const char *dir);

/* What the server no longer has goes only at the second look, a while after the first: a server in trouble can leave
 * out some of what it has, or all of it. key: when it was first missing. */
#define A_WHILE 300
static gboolean twice(GKeyFile *k, const char *key)
{
	gint64 now = g_get_real_time() / G_USEC_PER_SEC, first = g_key_file_get_int64(k, "Collection", key, NULL);
	if (first > 0 && first <= now - A_WHILE)
		return TRUE;
	if (first <= 0 || first > now)
		g_key_file_set_int64(k, "Collection", key, now);
	return FALSE;
}

/* Remove a folder and what's in it (it holds only files; links aren't followed). */
static void remove_tree(const char *dir)
{
	GDir *d = g_dir_open(dir, 0, NULL);
	const char *name;
	while (d && (name = g_dir_read_name(d))) {
		g_autofree char *p = g_build_filename(dir, name, NULL);
		if (g_file_test(p, G_FILE_TEST_IS_DIR) && !g_file_test(p, G_FILE_TEST_IS_SYMLINK))
			remove_tree(p);
		else
			g_unlink(p);
	}
	if (d)
		g_dir_close(d);
	g_rmdir(dir);
}

/* From now on it's this computer's own: it has what no server does. */
static void make_local(const char *dir)
{
	g_autofree char *state = g_build_filename(dir, STATE, NULL), *base = g_build_filename(dir, BASE, NULL);
	g_unlink(state);
	remove_tree(base);
}

/* A folder that somebody might miss: into the Trash under its own name, as this computer's own (it can be put back from
 * there). Or, if there's no Trash, kept beside the others, out of sight. FALSE: it's still where it was, as it was. */
static gboolean put_away(const char *dir)
{
	g_autofree char *name = read_line_file(dir, "displayname"), *root = g_path_get_dirname(dir);
	g_autofree char *safe = g_strdelimit(g_strdup(name && *name && *name != '.' ? name : _("Removed")), "/", '-');
	if (strlen(safe) > 200)                 /* (a file's name has 255 bytes at most) */
		*g_utf8_find_prev_char(safe, safe + 200) = 0;
	g_autofree char *to = g_build_filename(root, safe, NULL);
	for (int n = 2; g_file_test(to, G_FILE_TEST_EXISTS); n++) {
		g_free(to);
		to = g_strdup_printf("%s/%s %d", root, safe, n);
	}
	if (g_rename(dir, to) != 0)
		return FALSE;
	make_local(to);
	g_autoptr(GFile) f = g_file_new_for_path(to);
	if (g_file_trash(f, NULL, NULL))
		return TRUE;
	g_autofree char *tmp = g_build_filename(root, ".removed-XXXXXX", NULL);
	if (g_mkdtemp(tmp)) {
		g_autofree char *hidden = g_build_filename(tmp, safe, NULL);
		if (g_rename(to, hidden) != 0)
			g_rmdir(tmp);           /* (then it stays in sight) */
	}
	return TRUE;
}

gboolean vdir_delete(const char *dir, GError **err)
{
	g_autoptr(GKeyFile) k = state_load(dir);
	g_autofree char *account = g_key_file_get_string(k, "Collection", "account", NULL);
	if (!account || !*account || state_bool(k, "create")) {
		remove_tree(dir);
		return TRUE;
	}
	g_key_file_set_boolean(k, "Collection", "deleted", TRUE);
	return state_save(dir, k, err);
}

/* The account's folders with changes that weren't sent, as words for people: “Home”, “Work”. NULL: there are none. */
char *vdir_unsent(const char *root, const char *account_id)
{
	GString *out = g_string_new(NULL);
	GDir *d = g_dir_open(root, 0, NULL);
	const char *name;
	while (d && (name = g_dir_read_name(d))) {
		g_autofree char *path = g_build_filename(root, name, NULL);
		if (name[0] == '.' || !g_file_test(path, G_FILE_TEST_IS_DIR))
			continue;
		g_autoptr(GKeyFile) k = state_load(path);
		g_autofree char *acc = g_key_file_get_string(k, "Collection", "account", NULL);
		if (!acc || strcmp(acc, account_id) || !unsent(path))
			continue;
		g_autofree char *called = read_line_file(path, "displayname");
		g_string_append_printf(out, "%s“%s”", out->len ? ", " : "", called && *called ? called : name);
	}
	if (d)
		g_dir_close(d);
	return g_string_free(out, out->len == 0);
}

void vdir_forget_account(const char *root, const char *account_id)
{
	/* (the names first: what's put away comes back into this folder for a moment) */
	g_autoptr(GPtrArray) all = g_ptr_array_new_with_free_func(g_free);
	GDir *d = g_dir_open(root, 0, NULL);
	const char *name;
	while (d && (name = g_dir_read_name(d)))
		if (name[0] != '.')
			g_ptr_array_add(all, g_build_filename(root, name, NULL));
	for (guint i = 0; i < all->len; i++) {
		const char *path = all->pdata[i];
		if (!g_file_test(path, G_FILE_TEST_IS_DIR))
			continue;
		g_autoptr(GKeyFile) k = state_load(path);
		g_autofree char *acc = g_key_file_get_string(k, "Collection", "account", NULL);
		if (!acc || strcmp(acc, account_id))
			continue;
		/* (what the server hasn't got isn't destroyed with the rest: if it can't go into the Trash, it stays) */
		if (unsent(path)) {
			if (!put_away(path))
				make_local(path);
			continue;
		}
		/* Out of sight first, all of it in one step: a sync that's at work in it (this program's, or the other one's)
		 * would take files that go one after another for deleted ones, and delete them on the server too. If it can't
		 * be moved, what makes it the account's goes first: then nothing is sent either (still_ours). */
		g_autofree char *hidden = g_build_filename(root, ".gone-XXXXXX", NULL);
		if (g_mkdtemp(hidden)) {
			if (g_rename(path, hidden) == 0) {
				remove_tree(hidden);
				continue;
			}
			g_rmdir(hidden);
		}
		make_local(path);
		remove_tree(path);
	}
	if (d)
		g_dir_close(d);
	/* (a sync that's still at work holds it, and takes it away itself when it's done) */
	g_autofree char *lock = g_strdup_printf("%s/.sync-%s.lock", root, account_id);
	int fd = g_open(lock, O_RDWR | O_CLOEXEC, 0);
	if (fd >= 0) {
		if (flock(fd, LOCK_EX | LOCK_NB) == 0)
			g_unlink(lock);
		close(fd);
	}
}

/* ---- Syncing one collection ---- */

typedef struct {
	char *etag, *sha, *href;
} ItemState;

static void item_free(ItemState *s)
{
	g_free(s->etag);
	g_free(s->sha);
	g_free(s->href);
	g_free(s);
}

typedef struct {
	const SyncTarget *t;
	DavClient *client;
	const char *dir, *coll;
	GHashTable *items;              /* file -> ItemState */
	GHashTable *file_of;            /* path key -> file */
	gboolean changed;
	int fetched, sent, deleted;
	gboolean readonly;
	GKeyFile *state;                /* its .g4sync.ini, for checkpoints */
	GPtrArray *resend;              /* files to send once the fetching's done: merged, or a second copy */
	GPtrArray *notes;               /* the result's */
	gboolean hold;                  /* nothing more is sent this time: why says it */
	GError *why;
	int trouble;                    /* items in a row it failed at */
	gboolean later;                 /* something couldn't be put in place: the next sync looks again */
	dev_t dev;                      /* the folder, as it was when its files were looked through */
	ino_t ino;
	gboolean fresh;                 /* it had no state then: never synced */
	GHashTable *unread;             /* files that are there, but can't be read */
	GPtrArray *ask;                 /* sent, and the server didn't say which version that made: its hrefs (ask_back) */
} Coll;

static const char *ext_of(const SyncTarget *t) { return t->kind == DAV_CALDAV ? ".ics" : ".vcf"; }
static const char *ctype_of(const SyncTarget *t)
{
	return t->kind == DAV_CALDAV ? "text/calendar; charset=utf-8" : "text/vcard; charset=utf-8";
}

/* The path part of an address, unescaped: how two ways of writing one href compare. */
static char *href_key(const char *coll, const char *href)
{
	g_autofree char *abs = dav_resolve(coll, href);
	g_autoptr(GUri) u = g_uri_parse(abs, G_URI_FLAGS_ENCODED, NULL);
	const char *path = u ? g_uri_get_path(u) : abs;
	char *p = g_uri_unescape_string(path, NULL);
	return p ? p : g_strdup(path);
}

static char *file_sha(const char *dir, const char *file)
{
	g_autofree char *path = g_build_filename(dir, file, NULL);
	g_autofree char *data = NULL;
	gsize len;
	if (!g_file_get_contents(path, &data, &len, NULL))
		return NULL;
	return g_compute_checksum_for_data(G_CHECKSUM_SHA1, (const guchar *)data, len);
}

/* A new file's name, from the server's name for it. */
static char *name_for_href(Coll *c, const char *href)
{
	g_autofree char *key = href_key(c->coll, href);
	const char *slash = strrchr(key, '/');
	const char *base = slash ? slash + 1 : key;
	GString *s = g_string_new("");
	for (const char *p = base; *p && s->len < 100; p++)
		g_string_append_c(s, g_ascii_isalnum(*p) || strchr("._@+-", *p) ? *p : '_');
	while (s->len && s->str[0] == '.')
		g_string_erase(s, 0, 1);
	const char *ext = ext_of(c->t);
	if (!g_str_has_suffix(s->str, ext)) {
		if (s->len > 4 && s->str[s->len - 4] == '.')
			g_string_truncate(s, s->len - 4);
		g_string_append(s, ext);
	}
	if (s->len <= 4) {
		g_autofree char *sum = g_compute_checksum_for_string(G_CHECKSUM_SHA1, key, -1);
		g_string_assign(s, sum);
		g_string_append(s, ext);
	}
	/* Not one already used. */
	g_autofree char *stem = g_strndup(s->str, s->len - 4);
	for (int n = 2; ; n++) {
		g_autofree char *path = g_build_filename(c->dir, s->str, NULL);
		if (!g_hash_table_contains(c->items, s->str) && !g_file_test(path, G_FILE_TEST_EXISTS))
			break;
		g_string_printf(s, "%s-%d%s", stem, n, ext);
	}
	return g_string_free(s, FALSE);
}

static gboolean looks_right(const SyncTarget *t, const char *data, gsize len)
{
	if (len > MAX_ITEM || !g_utf8_validate(data, (gssize)len, NULL))
		return FALSE;
	const char *p = data;
	if (len >= 3 && (guchar)p[0] == 0xef && (guchar)p[1] == 0xbb && (guchar)p[2] == 0xbf)
		p += 3;
	while (*p && g_ascii_isspace(*p))
		p++;
	return !g_ascii_strncasecmp(p, t->kind == DAV_CALDAV ? "BEGIN:VCALENDAR" : "BEGIN:VCARD",
				    t->kind == DAV_CALDAV ? 15 : 11);
}

static void record(Coll *c);

/* Where the tests cut a sync short: G4_SYNC_DIE=N, at the Nth step; G4_SYNC_FULL=N, no room from the Nth write on. */
#ifdef SYNC_TEST
static void sync_step(void)
{
	static int n;
	const char *at = g_getenv("G4_SYNC_DIE");
	if (at && ++n == atoi(at))
		_exit(99);
}
static gboolean sync_full(void)
{
	static int n;
	const char *at = g_getenv("G4_SYNC_FULL");
	return at && ++n >= atoi(at);
}
#define STEP() sync_step()
#else
#define STEP() do { } while (0)
#define sync_full() FALSE
#endif

static gboolean put_file(const char *path, const char *data, gsize len)
{
	gboolean ok = !sync_full() && vdir_write(path, data, len, NULL);
	STEP();
	return ok;
}

/* ---- What each item was at the last sync ----
 *
 * To put two changes together, what it was before either has to be known. It's a second name (a hard link) for the
 * same file, in .g4base: changing an item writes a new file in its place, so the old one stays there, and until
 * then it takes no room. (If a link can't be made, or a program wrote into the file itself, there's nothing to
 * go by, and base_text says so: its sum isn't the one in the state.) */

static char *base_path(Coll *c, const char *file)
{
	return g_build_filename(c->dir, BASE, file, NULL);
}

static void base_forget(Coll *c, const char *file)
{
	g_autofree char *b = base_path(c, file);
	g_unlink(b);
}

static void base_keep(Coll *c, const char *file)
{
	g_autofree char *b = base_path(c, file), *path = g_build_filename(c->dir, file, NULL);
	GStatBuf x, y;
	if (g_stat(path, &x) != 0 || (g_stat(b, &y) == 0 && x.st_ino == y.st_ino && x.st_dev == y.st_dev))
		return;
	g_unlink(b);
	if (link(path, b) != 0 && errno == ENOENT) {
		g_autofree char *d = g_path_get_dirname(b);
		g_mkdir(d, 0700);
		if (link(path, b) != 0)
			return;
	}
	STEP();
}

static char *base_text(Coll *c, const char *file, const ItemState *s)
{
	g_autofree char *b = base_path(c, file);
	char *text = NULL;
	gsize len;
	if (!s || !g_file_get_contents(b, &text, &len, NULL))
		return NULL;
	g_autofree char *sum = g_compute_checksum_for_data(G_CHECKSUM_SHA1, (const guchar *)text, len);
	if (g_strcmp0(sum, s->sha))
		g_clear_pointer(&text, g_free);
	return text;
}

/* Is this text the one .g4base has, whatever the state says? A base is put there only once the file itself has what
 * came of it: then the file is already a change to this very text (the last sync was cut short after that). */
static gboolean base_is(Coll *c, const char *file, const char *text)
{
	g_autofree char *b = base_path(c, file), *was = NULL;
	return g_file_get_contents(b, &was, NULL, NULL) && !strcmp(was, text);
}

/* Ours, as an item of its own beside theirs. Its name comes of what it says: a sync cut short and done again finds
 * it there, and doesn't make another. FALSE: it couldn't be written (a full disk). */
static gboolean keep_beside(Coll *c, const char *file, const char *ours)
{
	g_autofree char *what = g_strconcat(file, "\n", ours, NULL);
	g_autofree char *id = g_compute_checksum_for_string(G_CHECKSUM_SHA1, what, -1);
	for (int n = 0; ; n++) {
		g_autofree char *hex = n ? g_strdup_printf("%s%d", id, n) : g_strdup(id);
		g_autofree char *sum = n ? g_compute_checksum_for_string(G_CHECKSUM_SHA1, hex, -1) : g_strdup(id);
		g_autofree char *low = g_strdup_printf("%.8s-%.4s-5%.3s-8%.3s-%.12s", sum, sum + 8, sum + 13, sum + 17, sum + 20);
		g_autofree char *uid = g_ascii_strup(low, -1), *copy = dav_second_copy(ours, uid);
		g_autofree char *name = vdir_item_name(uid, ext_of(c->t)), *path = g_build_filename(c->dir, name, NULL);
		g_autofree char *there = NULL;
		if (!copy) {
			/* (not a card or event we can read: as it is, but for whose it is) */
			g_autoptr(GRegex) re = g_regex_new("^UID[;:][^\\r\\n]*(\\r?\\n[ \\t][^\\r\\n]*)*", G_REGEX_MULTILINE | G_REGEX_CASELESS, 0, NULL);
			g_autofree char *line = g_strconcat("UID:", uid, NULL);
			copy = g_regex_replace_literal(re, ours, -1, 0, line, 0, NULL);
		}
		const char *text = copy ? copy : ours;
		if (g_file_get_contents(path, &there, NULL, NULL)) {
			if (!dav_same(there, text))     /* (a server may have put it in its own words) */
				continue;       /* (somebody has changed that one since: another) */
		} else if (!put_file(path, text, strlen(text))) {
			return FALSE;
		}
		g_ptr_array_add(c->resend, g_steal_pointer(&name));
		return TRUE;
	}
}

/* An item from the server, put in place. If it was changed here too, both changes are in what's written, or ours is
 * kept beside it. The order matters: the power can fail, or the disk be full, at any step.
 *   1. a second copy, if there's to be one
 *   2. the new base, under another name
 *   3. the file itself, in one go: until then it's all ours, from then on it's what came of both
 *   4. the new base, in the old one's place
 * and then the state (at the end, or here if both had changed). Until 3 nothing but ours counts, and the next sync does
 * it all again. After 3 the old base and state still fit together, and merging again gives the same. After 4 the base
 * isn't the state's, and base_is() knows it. If anything can't be written the file is left as it was. */
static void got_item(const char *href, const char *etag, const char *data, gsize len, gpointer user)
{
	Coll *c = user;
	if (!looks_right(c->t, data, len))
		return;
	g_autofree char *key = href_key(c->coll, href);
	const char *known = g_hash_table_lookup(c->file_of, key);
	g_autofree char *file = known ? g_strdup(known) : name_for_href(c, href);
	g_autofree char *path = g_build_filename(c->dir, file, NULL), *base = base_path(c, file);
	g_autofree char *out = g_strconcat(base, ".out", NULL), *next = g_strconcat(base, ".next", NULL);
	g_autofree char *bdir = g_path_get_dirname(base);
	g_mkdir(bdir, 0700);

	/* What's here now, if it isn't what was last synced: changed since, perhaps while this sync was at work. */
	ItemState *old = g_hash_table_lookup(c->items, file);
	GStatBuf was, now;
	gboolean had = g_stat(path, &was) == 0;
	g_autofree char *ours = NULL, *sum = NULL, *both = NULL, *note = NULL;
	gsize olen = 0;
	if (!had && errno != ENOENT)
		goto later;
	if (had && !c->readonly) {
		if (!g_file_get_contents(path, &ours, &olen, NULL))
			goto later;
		sum = g_compute_checksum_for_data(G_CHECKSUM_SHA1, (const guchar *)ours, olen);
	}
	gboolean changed = sum && (!old || strcmp(sum, old->sha));
	if (changed) {
		g_autofree char *b = base_is(c, file, data) ? g_strdup(data) : base_text(c, file, old);
		both = dav_merge(b, ours, data);
		if (!both) {
			if (!keep_beside(c, file, ours))
				goto later;
			g_autofree char *title = dav_item_title(ours);
			note = g_strdup_printf(_("“%s” was changed here and on another device. Both versions are kept."), title);
		}
	}
	gboolean mixed = both && strcmp(both, data);
	if (mixed && !put_file(next, data, len))
		goto later;
	if (!put_file(out, mixed ? both : data, mixed ? strlen(both) : len))
		goto later;
	/* (saved by somebody in this very moment: theirs waits for the next sync) */
	gboolean has = g_stat(path, &now) == 0;
	if (has != had || (has && (was.st_ino != now.st_ino || was.st_size != now.st_size || was.st_mtime != now.st_mtime)))
		goto later;
	if (g_rename(out, path) != 0)
		goto later;
	STEP();
	if (mixed) {
		if (g_rename(next, base) != 0)
			g_unlink(base);
		STEP();
		g_ptr_array_add(c->resend, g_strdup(file));
	} else {
		base_keep(c, file);
	}
	if (note)
		g_ptr_array_add(c->notes, g_steal_pointer(&note));

	ItemState *s = g_new0(ItemState, 1);
	s->etag = g_strdup(etag);
	s->sha = g_compute_checksum_for_data(G_CHECKSUM_SHA1, (const guchar *)data, len);
	s->href = g_strdup(href);
	g_hash_table_replace(c->items, g_strdup(file), s);
	g_hash_table_replace(c->file_of, g_strdup(key), g_strdup(file));
	c->changed = TRUE;
	c->fetched++;
	if (c->state && (changed || c->fetched % 50 == 0))
		record(c);
	return;
later:
	c->later = TRUE;
	g_unlink(out);
	g_unlink(next);
}

/* The server won't take this change: for good, or for now (a quota, too many requests: they look the same). What
 * somebody typed stays here, and each sync tries again; it's said once, not every time. */
static void refused(Coll *c, const char *file)
{
	g_autofree char *path = g_build_filename(c->dir, file, NULL), *text = NULL;
	g_autofree char *said = g_key_file_get_string(c->state, "Refused", file, NULL), *sha = file_sha(c->dir, file);
	if (!sha || !g_strcmp0(said, sha) || !g_file_get_contents(path, &text, NULL, NULL))
		return;
	g_key_file_set_string(c->state, "Refused", file, sha);
	g_autofree char *title = dav_item_title(text);
	g_ptr_array_add(c->notes, g_strdup_printf(_("The server didn’t accept the change to “%s”. It’s kept on this computer, and will be sent again."), title));
}

/* One item couldn't be sent or deleted (file; e is taken). TRUE: it waits here, and the sync goes on without it. A
 * server that fails at one item (a 500) may be in trouble, or may never take that one: so it isn't said until the second
 * time, it doesn't stop the others, and after three new ones in a row it's the server, and nothing more is sent. */
static gboolean waits(Coll *c, const char *file, GError *e, GError **err)
{
	if (e->domain == G_FILE_ERROR) {        /* (gone, or not to be read any more, since we looked: the next sync sees) */
		c->later = TRUE;
		g_error_free(e);
		return TRUE;
	}
	if (e->domain == DAV_ERROR && e->code == DAV_ERR_REFUSED) {
		refused(c, file);
		g_error_free(e);
		return TRUE;
	}
	if (e->domain == DAV_ERROR && e->code == DAV_ERR_SERVER) {
		g_autofree char *now = file_sha(c->dir, file), *last = g_key_file_get_string(c->state, "Failed", file, NULL);
		const char *is = now ? now : "deleted";
		if (!g_strcmp0(last, is)) {
			refused(c, file);
			g_error_free(e);
			return TRUE;
		}
		g_key_file_set_string(c->state, "Failed", file, is);
		if (++c->trouble < 3) {
			g_error_free(e);
			return TRUE;
		}
	} else if (e->domain != DAV_ERROR || e->code != DAV_ERR_FULL) {
		g_propagate_error(err, e);
		return FALSE;
	}
	c->hold = TRUE;
	c->why = e;
	return TRUE;
}

static void went_well(Coll *c, const char *file)
{
	c->trouble = 0;
	g_key_file_remove_key(c->state, "Refused", file, NULL);
	g_key_file_remove_key(c->state, "Failed", file, NULL);
}

static void load_items(Coll *c, GKeyFile *k)
{
	g_auto(GStrv) keys = g_key_file_get_keys(k, "Items", NULL, NULL);
	for (int i = 0; keys && keys[i]; i++) {
		gsize n = 0;
		g_auto(GStrv) v = g_key_file_get_string_list(k, "Items", keys[i], &n, NULL);
		if (n < 3)
			continue;
		ItemState *s = g_new0(ItemState, 1);
		s->etag = g_strdup(v[0]);
		s->sha = g_strdup(v[1]);
		s->href = g_strdup(v[2]);
		g_hash_table_replace(c->items, g_strdup(keys[i]), s);
		g_hash_table_replace(c->file_of, href_key(c->coll, s->href), g_strdup(keys[i]));
	}
}

static void save_items(Coll *c, GKeyFile *k)
{
	g_key_file_remove_group(k, "Items", NULL);
	GHashTableIter it;
	gpointer key, val;
	g_hash_table_iter_init(&it, c->items);
	while (g_hash_table_iter_next(&it, &key, &val)) {
		ItemState *s = val;
		const char *v[3] = {s->etag ? s->etag : "", s->sha ? s->sha : "", s->href ? s->href : ""};
		g_key_file_set_string_list(k, "Items", key, v, 3);
	}
}

/* What's been done so far, onto the disk. A new name or a deletion that was asked for in the window meanwhile is only written
 * there: it's kept, for the next sync. */
static void record(Coll *c)
{
	static const char *const asked[] = {"rename", "deleted"};
	g_autoptr(GKeyFile) now = state_load(c->dir);
	for (guint i = 0; i < G_N_ELEMENTS(asked); i++)
		if (state_bool(now, asked[i]))
			g_key_file_set_boolean(c->state, "Collection", asked[i], TRUE);
	save_items(c, c->state);
	state_save(c->dir, c->state, NULL);
}

/* It surely isn't there: not that it can't be read, or looked at. */
static gboolean absent(Coll *c, const char *file)
{
	g_autofree char *path = g_build_filename(c->dir, file, NULL);
	GStatBuf st;
	return g_lstat(path, &st) != 0 && errno == ENOENT;
}

/* Is it still the folder that was looked through, and an account's? An account can be removed, or a calendar put away,
 * while we're at work. (After absent(), not before: whoever takes a folder away moves it, or takes its state, before any
 * file in it. Then a file that went with the folder is never taken for one that was deleted.) */
static gboolean still_ours(Coll *c)
{
	g_autofree char *state = g_build_filename(c->dir, STATE, NULL);
	GStatBuf st;
	return g_stat(c->dir, &st) == 0 && st.st_dev == c->dev && st.st_ino == c->ino && (c->fresh || g_access(state, F_OK) == 0);
}

/* The item files here: name -> SHA-1 now. One that isn't in it counts as deleted here, and is deleted on the server too: so
 * it's all of them, or NULL (and err). What's there but can't be read is in c->unread. */
static GHashTable *local_files(Coll *c, GError **err)
{
	struct stat st;
	g_autoptr(GPtrArray) names = names_in(c->dir, &st);
	if (!names) {
		unreadable(err, c->dir, errno);
		return NULL;
	}
	c->dev = st.st_dev;
	c->ino = st.st_ino;
	GHashTable *out = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	for (guint i = 0; i < names->len; i++) {
		const char *name = names->pdata[i];
		if (!safe_name(name) || !g_str_has_suffix(name, ext_of(c->t)))
			continue;
		char *sha = file_sha(c->dir, name);
		if (sha)
			g_hash_table_replace(out, g_strdup(name), sha);
		else if (!absent(c, name))
			g_hash_table_add(c->unread, g_strdup(name));
	}
	return out;
}

static gboolean has_local_changes(Coll *c, GHashTable *files)
{
	GHashTableIter it;
	gpointer key, val;
	g_hash_table_iter_init(&it, files);
	while (g_hash_table_iter_next(&it, &key, &val)) {
		ItemState *s = g_hash_table_lookup(c->items, key);
		if (!s || g_strcmp0(s->sha, val))
			return TRUE;
	}
	g_hash_table_iter_init(&it, c->items);
	while (g_hash_table_iter_next(&it, &key, &val))
		if (!g_hash_table_contains(files, key) || !*((ItemState *)val)->etag)   /* (deleted, or sent and not asked back) */
			return TRUE;
	return FALSE;
}

/* Has a folder anything its server hasn't? (Or something that can't be read: then nobody can say that it hasn't.) */
static gboolean unsent(const char *dir)
{
	SyncTarget t = {.kind = DAV_CALDAV};
	g_autoptr(GKeyFile) k = state_read(dir, NULL);
	if (!k)
		return TRUE;
	g_autofree char *href = g_key_file_get_string(k, "Collection", "href", NULL);
	if (state_bool(k, "readonly"))
		return FALSE;
	gboolean any = FALSE;
	for (int i = 0; i < 2 && !any; i++) {           /* (events, or cards: it's one of the two) */
		t.kind = i ? DAV_CARDDAV : DAV_CALDAV;
		Coll c = {
			.t = &t, .dir = dir, .coll = href ? href : "",
			.items = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)item_free),
			.file_of = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free),
			.unread = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL),
		};
		load_items(&c, k);
		g_autoptr(GHashTable) files = local_files(&c, NULL);
		any = !files || g_hash_table_size(c.unread);
		GHashTableIter it;
		gpointer key, val;
		if (files)
			g_hash_table_iter_init(&it, files);
		while (!any && g_hash_table_iter_next(&it, &key, &val)) {
			ItemState *s = g_hash_table_lookup(c.items, key);
			any = !s || g_strcmp0(s->sha, val);
		}
		g_hash_table_unref(c.items);
		g_hash_table_unref(c.file_of);
		g_hash_table_unref(c.unread);
	}
	return any;
}

static void drop_file(Coll *c, const char *file)
{
	g_autofree char *path = g_build_filename(c->dir, file, NULL);
	/* (changed while this sync was at work: it stays, and is sent as a new one next time) */
	ItemState *s = g_hash_table_lookup(c->items, file);
	g_autofree char *now = file_sha(c->dir, file);
	if (!now && !absent(c, file)) {
		c->later = TRUE;        /* (nobody can say what's in it) */
		return;
	}
	base_forget(c, file);
	STEP();
	if (s && now && !c->readonly && strcmp(now, s->sha)) {
		g_hash_table_remove(c->items, file);
		return;
	}
	if (g_unlink(path) == 0) {
		c->changed = TRUE;
		c->deleted++;
	}
	g_hash_table_remove(c->items, file);
}

static gboolean send_file(Coll *c, const char *file, const char *href, const char *if_match, gboolean create, GError **err)
{
	g_autofree char *path = g_build_filename(c->dir, file, NULL);
	g_autofree char *data = NULL;
	gsize len;
	if (!g_file_get_contents(path, &data, &len, err))
		return FALSE;
	g_autofree char *url = dav_resolve(c->coll, href);
	char *etag = NULL;
	if (!dav_put(c->client, url, ctype_of(c->t), data, len, if_match, create, &etag, err))
		return FALSE;
	STEP();                         /* (the server has it, and nothing here says so) */
	g_autofree char *hk = href_key(c->coll, href);  /* (href may be the old state's, which goes) */
	ItemState *s = g_new0(ItemState, 1);
	/* Without an etag it's fetched back (ask_back): the next change here is only sent over the version we know. */
	if (!etag || !*etag) {
		g_autoptr(GUri) u = g_uri_parse(url, G_URI_FLAGS_ENCODED, NULL);
		g_ptr_array_add(c->ask, g_strdup(u ? g_uri_get_path(u) : url));
	}
	s->etag = etag ? etag : g_strdup("");
	s->sha = g_compute_checksum_for_data(G_CHECKSUM_SHA1, (const guchar *)data, len);
	s->href = g_strdup(href);
	g_hash_table_replace(c->items, g_strdup(file), s);
	g_hash_table_replace(c->file_of, g_steal_pointer(&hk), g_strdup(file));
	base_keep(c, file);
	went_well(c, file);
	c->sent++;
	return TRUE;
}

/* What was sent and got no etag is fetched, with its etag. It's what we sent, perhaps in the server's own words; or somebody
 * has changed it already, and then it's that. */
static gboolean ask_back(Coll *c, GError **err)
{
	if (!c->ask->len)
		return TRUE;
	g_autoptr(GPtrArray) hrefs = c->ask;
	c->ask = g_ptr_array_new_with_free_func(g_free);
	gboolean ok = dav_fetch(c->client, c->t->kind, c->coll, hrefs, got_item, c, err);
	c->later |= !ok || dav_left_out(c->client);
	return ok;
}

/* Record what's been done so far, every so often in a long sync: if it's cut short
 * (the Mac sleeps, the program quits), the next one carries on rather than starts over. */
static void checkpoint(Coll *c)
{
	static int n;
	if (++n % 50 == 0)
		record(c);
}

/* What's gone went with its folder: that's no reason to delete anything there. */
static gboolean went_away(const DavCollection *col, GError **err)
{
	g_set_error(err, DAV_ERROR, DAV_ERR_HERE, _("“%s” was moved or removed on this computer while it was syncing. Nothing more was sent."),
		    col->name ? col->name : "");
	return FALSE;
}

/* The work of a sync, once the folder's state is loaded. FALSE (and err) if it failed
 * part way: what was done so far is still recorded. */
static gboolean sync_items(Coll *c, DavCollection *col, GHashTable *files, gboolean force,
			   const char *old_ctag, GKeyFile *k, GError **err)
{
	const SyncTarget *t = c->t;
	DavClient *client = c->client;
	int unread = (int)g_hash_table_size(c->unread);
	gboolean local = has_local_changes(c, files) || unread;
	if (!force && !local && col->ctag && old_ctag && !strcmp(col->ctag, old_ctag))
		return TRUE;

	g_autoptr(GHashTable) remote = dav_list(client, col->href, err);
	if (!remote)
		return FALSE;
	/* path key -> href, as the server wrote it */
	g_autoptr(GHashTable) rkey = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	GHashTableIter it;
	gpointer key, val;
	g_hash_table_iter_init(&it, remote);
	while (g_hash_table_iter_next(&it, &key, &val))
		g_hash_table_replace(rkey, href_key(col->href, key), key);
	g_autoptr(GHashTable) done_keys = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	g_autoptr(GPtrArray) fetch = g_ptr_array_new_with_free_func(g_free);

	/* What we had at the last sync. */
	g_autoptr(GPtrArray) known = g_ptr_array_new_with_free_func(g_free);
	g_hash_table_iter_init(&it, c->items);
	while (g_hash_table_iter_next(&it, &key, &val))
		g_ptr_array_add(known, g_strdup(key));
	/* Not one of them there any more: perhaps, but it's looked at again before they go from here. (The rest of the sync
	 * goes on: what's new there comes.) */
	gboolean some = !known->len;
	for (guint i = 0; i < known->len && !some; i++) {
		g_autofree char *hk = href_key(col->href, ((ItemState *)g_hash_table_lookup(c->items, known->pdata[i]))->href);
		some = g_hash_table_contains(rkey, hk);
	}
	gboolean wait = !some && !twice(k, "emptied");
	if (wait)
		c->later = TRUE;
	else
		g_key_file_remove_key(k, "Collection", "emptied", NULL);
	/* The same the other way round: several, and not one of them here any more. Somebody may have deleted them all, or
	 * something else took them; nothing is deleted there before a second look, a while later. */
	gboolean all = known->len > 1 && !c->readonly;
	for (guint i = 0; i < known->len && all; i++)
		all = !g_hash_table_contains(files, known->pdata[i]) && !g_hash_table_contains(c->unread, known->pdata[i]);
	if (all && !still_ours(c))
		return went_away(col, err);
	gboolean looked = g_key_file_has_key(k, "Collection", "gone-here", NULL);
	gboolean wait_here = (all || looked) && !twice(k, "gone-here");
	if (wait_here && !looked)
		g_ptr_array_add(c->notes, g_strdup_printf(_("Everything in “%s” is gone from this computer. If it isn’t back at a later sync, "
							    "it’s deleted on the server too."), col->name ? col->name : ""));
	if (wait_here)
		c->later = TRUE;
	else
		g_key_file_remove_key(k, "Collection", "gone-here", NULL);
	for (guint i = 0; i < known->len; i++) {
		const char *file = known->pdata[i];
		ItemState *s = g_hash_table_lookup(c->items, file);
		g_autofree char *hk = href_key(col->href, s->href);
		const char *rhref = g_hash_table_lookup(rkey, hk);
		const char *retag = rhref ? g_hash_table_lookup(remote, rhref) : NULL;
		const char *now = g_hash_table_lookup(files, file);
		g_hash_table_add(done_keys, g_strdup(hk));
		if ((wait && now) || g_hash_table_contains(c->unread, file) || (wait_here && !now))
			continue;
		GError *e = NULL;
		if (!now) {
			/* Deleted here. */
			if (rhref && !c->readonly && !absent(c, file)) {
				c->later = TRUE;        /* (it's back) */
				continue;
			}
			if (rhref && !c->readonly && !still_ours(c))
				return went_away(col, err);
			g_autofree char *url = dav_resolve(col->href, s->href);
			/* (which version it has isn't known: it's as if it had changed there, and comes back) */
			if (rhref && !c->readonly && *s->etag && dav_delete(client, url, s->etag, &e)) {
				c->deleted++;
				went_well(c, file);
				checkpoint(c);
			} else if (rhref) {
				if (e && !(e->domain == DAV_ERROR && (e->code == DAV_ERR_CONFLICT || e->code == DAV_ERR_REFUSED))) {
					if (!waits(c, file, e, err))
						return FALSE;
					continue;               /* (still to be deleted there) */
				}
				if (c->readonly || (e && e->code == DAV_ERR_REFUSED)) {
					g_autofree char *b = base_path(c, file), *text = NULL, *title = NULL;
					if (g_file_get_contents(b, &text, NULL, NULL))
						title = dav_item_title(text);
					g_ptr_array_add(c->notes, title ? g_strdup_printf(_("The server doesn’t allow “%s” to be deleted, so it’s back."), title)
								      : g_strdup(_("The server doesn’t allow something to be deleted, so it’s back.")));
				}
				g_clear_error(&e);
				g_ptr_array_add(fetch, g_strdup(rhref));       /* changed there: keep theirs */
			}
			base_forget(c, file);
			g_hash_table_remove(c->items, file);
		} else if (g_strcmp0(now, s->sha)) {
			/* Changed here. */
			if (!rhref && c->readonly) {
				drop_file(c, file);                             /* and deleted there */
				g_hash_table_remove(files, file);
			} else if (!rhref) {
				/* and deleted there: what somebody has just written isn't thrown away. It goes
				 * back as a new one, below. */
				base_forget(c, file);
				g_hash_table_remove(c->items, file);
			} else if (c->readonly) {
				g_autofree char *path = g_build_filename(c->dir, file, NULL), *text = NULL;
				g_file_get_contents(path, &text, NULL, NULL);
				g_autofree char *title = dav_item_title(text ? text : "");
				g_ptr_array_add(c->notes, g_strdup_printf(_("“%s” can only be read, not changed, so it’s as it was."), title));
				g_ptr_array_add(fetch, g_strdup(rhref));
			} else if (c->hold || !send_file(c, file, s->href, s->etag, FALSE, &e)) {
				gboolean there = e && e->domain == DAV_ERROR && (e->code == DAV_ERR_CONFLICT || e->code == DAV_ERR_NOT_FOUND);
				if (there)
					g_clear_error(&e);
				else if (e && !waits(c, file, e, err))
					return FALSE;
				if (there || g_strcmp0(retag, s->etag))
					g_ptr_array_add(fetch, g_strdup(rhref));        /* (put together with ours: got_item) */
			}
		} else if (!rhref) {
			drop_file(c, file);                                     /* deleted there */
			g_hash_table_remove(files, file);
		} else {
			base_keep(c, file);
			if (g_strcmp0(retag, s->etag) || !*s->etag)
				g_ptr_array_add(fetch, g_strdup(rhref));        /* changed there */
		}
	}
	/* New here. */
	g_hash_table_iter_init(&it, files);
	while (g_hash_table_iter_next(&it, &key, &val)) {
		if (g_hash_table_contains(c->items, key) || c->readonly)
			continue;
		GError *e = NULL;
		g_autofree char *esc = g_uri_escape_string(key, "@+", FALSE);
		g_autofree char *hk = href_key(col->href, esc);
		if (c->hold || !send_file(c, key, esc, NULL, TRUE, &e)) {
			if (e && e->domain == DAV_ERROR && e->code == DAV_ERR_CONFLICT) {
				/* It's there already (an earlier sync was cut short after sending it):
				 * this file is that item. Fetched, and put together with this if they differ. */
				g_clear_error(&e);
				ItemState *s = g_new0(ItemState, 1);
				s->etag = g_strdup("");
				s->sha = g_strdup("");
				s->href = g_strdup(esc);
				g_hash_table_replace(c->items, g_strdup(key), s);
				g_hash_table_replace(c->file_of, g_strdup(hk), g_strdup(key));
			} else {
				if (e && !waits(c, key, e, err))
					return FALSE;
				g_hash_table_add(done_keys, g_strdup(hk));      /* left for the next sync */
			}
		} else {
			g_hash_table_add(done_keys, g_strdup(hk));
			checkpoint(c);
		}
	}
	/* New there. */
	g_hash_table_iter_init(&it, rkey);
	while (g_hash_table_iter_next(&it, &key, &val))
		if (!g_hash_table_contains(done_keys, key))
			g_ptr_array_add(fetch, g_strdup(val));
	if (!ask_back(c, err) || (fetch->len && !dav_fetch(client, t->kind, col->href, fetch, got_item, c, err)))
		return FALSE;
	/* Some it had and couldn't give: asked for again at each sync, and said once. */
	int left = fetch->len ? (int)dav_left_out(client) : 0;
	if (left) {
		c->later = TRUE;
		if (g_key_file_get_integer(k, "Collection", "left-out", NULL) != left)
			g_ptr_array_add(c->notes, left == 1 ? g_strdup_printf(_("The server couldn’t give us one item of “%s”. We’ll ask again."), col->name ? col->name : "")
							    : g_strdup_printf(P_("The server couldn’t give us %d item of “%s”. We’ll ask again.",
										 "The server couldn’t give us %d items of “%s”. We’ll ask again.", left),
									      left, col->name ? col->name : ""));
		g_key_file_set_integer(k, "Collection", "left-out", left);
	} else {
		g_key_file_remove_key(k, "Collection", "left-out", NULL);
	}
	/* And some that are here and can't be read: left as they are here and there, and said once. */
	if (unread) {
		c->later = TRUE;
		if (g_key_file_get_integer(k, "Collection", "unread", NULL) != unread)
			g_ptr_array_add(c->notes, unread == 1 ? g_strdup_printf(_("One item of “%s” can’t be read on this computer, so it isn’t synced."), col->name ? col->name : "")
							      : g_strdup_printf(P_("%d item of “%s” can’t be read on this computer, so it isn’t synced.",
										   "%d items of “%s” can’t be read on this computer, so they aren’t synced.", unread),
										unread, col->name ? col->name : ""));
		g_key_file_set_integer(k, "Collection", "unread", unread);
	} else {
		g_key_file_remove_key(k, "Collection", "unread", NULL);
	}
	/* Both changes in one, and second copies: to the server. (Changed there yet again: the next sync's.) */
	for (guint i = 0; i < c->resend->len && !c->hold; i++) {
		const char *file = c->resend->pdata[i];
		ItemState *s = g_hash_table_lookup(c->items, file);
		g_autofree char *sha = file_sha(c->dir, file);
		if (!sha || (s && !strcmp(sha, s->sha)))
			continue;               /* sent already: a second copy that an earlier sync made */
		if (s && !*s->etag) {           /* (a server that never says which version it has) */
			refused(c, file);
			continue;
		}
		g_autofree char *esc = g_uri_escape_string(file, "@+", FALSE);
		GError *e = NULL;
		if (!send_file(c, file, s ? s->href : esc, s ? s->etag : NULL, !s, &e)) {
			if (e->domain == DAV_ERROR && (e->code == DAV_ERR_CONFLICT || e->code == DAV_ERR_NOT_FOUND))
				g_clear_error(&e);
			else if (!waits(c, file, e, err))
				return FALSE;
		}
	}
	if (!ask_back(c, err))
		return FALSE;
	/* The collection's tag now (it changed if we sent anything). */
	if (c->sent || c->deleted) {
		DavCollection *now = dav_collection_info(client, col->href, NULL);
		if (now) {
			g_free(col->ctag);
			col->ctag = g_strdup(now->ctag);
			dav_collection_free(now);
		}
	}
	if (c->later)
		g_key_file_remove_key(k, "Collection", "ctag", NULL);
	else if (col->ctag)
		g_key_file_set_string(k, "Collection", "ctag", col->ctag);
	return TRUE;
}

static gboolean sync_collection(const SyncTarget *t, DavClient *client, const char *dir, DavCollection *col,
				gboolean force, SyncResult *res, GError **err)
{
	g_autoptr(GKeyFile) k = state_read(dir, err);
	if (!k)
		return FALSE;
	Coll c = {
		.t = t, .client = client, .dir = dir, .coll = col->href, .readonly = col->readonly,
		.items = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)item_free),
		.file_of = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free),
		.resend = g_ptr_array_new_with_free_func(g_free), .notes = res->notes,
		.unread = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL),
		.ask = g_ptr_array_new_with_free_func(g_free),
		.state = k, .fresh = !g_key_file_has_group(k, "Collection"),
	};
	load_items(&c, k);
	g_autoptr(GHashTable) files = local_files(&c, err);
	g_autofree char *old_ctag = g_key_file_get_string(k, "Collection", "ctag", NULL);
	gboolean ok = files && sync_items(&c, col, files, force, old_ctag, k, err);
	if (c.why) {
		if (ok)
			g_propagate_error(err, c.why);
		else
			g_error_free(c.why);
		ok = FALSE;
	}
	STEP();
	if (files && still_ours(&c))
		record(&c);
	STEP();
	if (c.changed)
		g_ptr_array_add(res->changed, g_strdup(dir));
	res->fetched += c.fetched;
	res->sent += c.sent;
	res->deleted += c.deleted;
	g_hash_table_unref(c.items);
	g_hash_table_unref(c.file_of);
	g_hash_table_unref(c.unread);
	g_ptr_array_unref(c.resend);
	g_ptr_array_unref(c.ask);
	return ok;
}

/* ---- Syncing an account ---- */

static gboolean wants(const SyncTarget *t, DavCollection *col)
{
	if (t->kind == DAV_CARDDAV)
		return TRUE;
	return t->component && !strcmp(t->component, "VTODO") ? col->todos : col->events;
}

/* Is the account still there, and used for this? It can be removed or turned off while a sync is at work. */
static gboolean wanted(const SyncTarget *t, const char *id)
{
	g_autoptr(GPtrArray) list = accounts_load();
	Account *a = account_find(list, id);
	return a && (t->kind == DAV_CALDAV ? a->calendars && *a->caldav : a->contacts && *a->carddav);
}

static char *folder_for(const char *root, const Account *a, const char *href)
{
	g_autofree char *sum = g_compute_checksum_for_string(G_CHECKSUM_SHA1, href, -1);
	sum[10] = 0;
	g_autofree char *base = g_strdup_printf("%s-%s", a->id, sum);
	return g_build_filename(root, base, NULL);
}

/* Everything for one account, once signed in. */
static gboolean account_body(const SyncTarget *t, const Account *a, DavClient *client, gboolean force,
			     SyncResult *res, GError **err)
{
	g_autoptr(GPtrArray) cols = dav_discover(client, t->kind, err);
	if (!cols)
		return FALSE;

	/* This account's folders here. */
	g_autoptr(GHashTable) here = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);  /* href key -> dir */
	g_autoptr(GPtrArray) pending = g_ptr_array_new_with_free_func(g_free);
	GError *first = NULL;           /* what went wrong with one: the others are synced all the same */
	gboolean unsure = FALSE;        /* one can't be read: whose it is isn't known */
	struct stat st;
	g_autoptr(GPtrArray) names = names_in(t->root, &st);
	if (!names) {
		unreadable(err, t->root, errno);
		return FALSE;
	}
	for (guint n = 0; n < names->len; n++) {
		g_autofree char *dir = g_build_filename(t->root, names->pdata[n], NULL);
		if (g_stat(dir, &st) == 0 ? !S_ISDIR(st.st_mode) : errno == ENOENT)
			continue;
		g_autoptr(GKeyFile) k = state_read(dir, first ? NULL : &first);
		if (!k) {
			unsure = TRUE;
			continue;
		}
		g_autofree char *acc = g_key_file_get_string(k, "Collection", "account", NULL);
		if (g_strcmp0(acc, a->id))
			continue;
		g_autofree char *href = g_key_file_get_string(k, "Collection", "href", NULL);
		if (state_bool(k, "create") && (!href || !*href)) {
			g_ptr_array_add(pending, g_strdup(dir));
		} else if (state_bool(k, "deleted")) {
			GError *e = NULL;
			if (href && *href && !dav_delete(client, href, NULL, &e) && !(e->domain == DAV_ERROR && e->code == DAV_ERR_NOT_FOUND)) {
				g_clear_error(&e);
				continue;               /* try again next time */
			}
			g_clear_error(&e);
			remove_tree(dir);
			g_ptr_array_add(res->removed, g_strdup(dir));
			for (guint i = 0; i < cols->len; i++)
				if (href && !g_strcmp0(((DavCollection *)cols->pdata[i])->href, href))
					g_ptr_array_remove_index(cols, i--);
		} else if (href && *href) {
			g_hash_table_replace(here, href_key(NULL, href), g_strdup(dir));
		}
	}

	/* Calendars made here: make them on the server. */
	for (guint i = 0; t->kind == DAV_CALDAV && i < pending->len; i++) {
		const char *dir = pending->pdata[i];
		g_autofree char *nm = read_line_file(dir, "displayname");
		g_autofree char *colr = read_line_file(dir, "color");
		g_autofree char *href = NULL;
		GError *e = NULL;
		if (!dav_make_calendar(client, nm ? nm : _("Calendar"), colr, &href, &e)) {
			g_hash_table_replace(res->errors, g_strdup(a->id),
					     g_strdup_printf(_("Couldn't make the calendar \"%s\" on %s: %s"), nm ? nm : "", a->name, e->message));
			g_clear_error(&e);
			continue;
		}
		g_autoptr(GKeyFile) k = state_load(dir);
		g_key_file_set_string(k, "Collection", "href", href);
		g_key_file_remove_key(k, "Collection", "create", NULL);
		state_save(dir, k, NULL);
		g_hash_table_replace(here, href_key(NULL, href), g_strdup(dir));
		DavCollection *col = g_new0(DavCollection, 1);
		col->href = g_strdup(href);
		col->name = g_strdup(nm);
		col->color = g_strdup(colr);
		col->events = TRUE;
		g_ptr_array_add(cols, col);
	}

	g_autoptr(GHashTable) known = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	g_autoptr(GHashTable) seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	for (guint i = 0; i < cols->len; i++) {
		DavCollection *col = cols->pdata[i];
		g_autofree char *hk = href_key(NULL, col->href);
		g_hash_table_add(known, g_strdup(hk));
		if (!wants(t, col))
			continue;
		g_hash_table_add(seen, g_strdup(hk));
		const char *dir = g_hash_table_lookup(here, hk);
		g_autofree char *made = NULL;
		gboolean renamed = FALSE;
		if (!wanted(t, a->id)) {
			g_clear_error(&first);
			return TRUE;
		}
		if (!dir) {
			if (unsure)
				continue;               /* (perhaps that's its folder) */
			made = folder_for(t->root, a, col->href);
			gboolean new = g_mkdir(made, 0700) == 0;
			g_autoptr(GKeyFile) k = g_key_file_new();
			g_key_file_set_string(k, "Collection", "account", a->id);
			g_key_file_set_string(k, "Collection", "href", col->href);
			state_save(made, k, NULL);
			if (!wanted(t, a->id)) {        /* (removed in this very moment: its other folders have gone) */
				if (new)
					remove_tree(made);
				continue;
			}
			dir = made;
			g_ptr_array_add(res->changed, g_strdup(dir));
		}
		g_autoptr(GKeyFile) k = state_read(dir, first ? NULL : &first);
		g_autofree char *whose = k ? g_key_file_get_string(k, "Collection", "account", NULL) : NULL;
		if (g_strcmp0(whose, a->id))
			continue;                       /* (it can't be read, or isn't the account's any more) */
		if (state_bool(k, "rename")) {
			/* Renamed or recoloured here: tell the server. */
			g_autofree char *nm = read_line_file(dir, "displayname");
			g_autofree char *colr = read_line_file(dir, "color");
			GError *e = NULL;
			if (dav_set_props(client, col->href, nm, colr, &e)) {
				g_autofree char *nm2 = read_line_file(dir, "displayname"), *colr2 = read_line_file(dir, "color");
				g_key_file_unref(k);
				k = state_load(dir);            /* (it may have been deleted meanwhile, or named once more) */
				if (!g_strcmp0(nm, nm2) && !g_strcmp0(colr, colr2))
					g_key_file_remove_key(k, "Collection", "rename", NULL);
			}
			g_clear_error(&e);
		} else {
			g_autofree char *nm = read_line_file(dir, "displayname");
			g_autofree char *colr = read_line_file(dir, "color");
			const char *want_name = col->name ? col->name : (t->kind == DAV_CALDAV ? _("Calendar") : _("Contacts"));
			if (g_strcmp0(nm, want_name)) {
				write_line_file(dir, "displayname", want_name, NULL);
				renamed = TRUE;
			}
			if (col->color && g_strcmp0(colr, col->color)) {
				write_line_file(dir, "color", col->color, NULL);
				renamed = TRUE;
			}
		}
		g_key_file_remove_key(k, "Collection", "missing", NULL);
		g_key_file_set_boolean(k, "Collection", "readonly", col->readonly);
		state_save(dir, k, NULL);
		if (renamed)
			g_ptr_array_add(res->changed, g_strdup(dir));
		GError *e = NULL;
		if (!sync_collection(t, client, dir, col, force, res, &e)) {
			if (e->domain != DAV_ERROR || e->code == DAV_ERR_AUTH || e->code == DAV_ERR_BUSY || e->code == DAV_ERR_INSECURE) {
				g_clear_error(&first);
				g_propagate_error(err, e);
				return FALSE;
			}
			if (first)
				g_error_free(e);
			else
				first = e;
		}
	}
	/* Gone from the server: gone from here too, if the server says so itself, twice, and into the Trash. With changes in
	 * it that weren't sent, it stays, as this computer's own. */
	GHashTableIter it;
	gpointer key, val;
	g_hash_table_iter_init(&it, here);
	while (g_hash_table_iter_next(&it, &key, &val)) {
		if (g_hash_table_contains(seen, key))
			continue;
		g_autoptr(GKeyFile) k = state_read(val, first ? NULL : &first);
		if (!k)
			continue;
		g_autofree char *href = g_key_file_get_string(k, "Collection", "href", NULL);
		GError *e = NULL;
		g_autoptr(GHashTable) still = g_hash_table_contains(known, key) || !href ? NULL : dav_list(client, href, &e);
		gboolean gone = g_hash_table_contains(known, key) || (e && e->domain == DAV_ERROR && e->code == DAV_ERR_NOT_FOUND);
		g_clear_error(&e);
		if (!gone || !twice(k, "missing")) {
			if (!gone)
				g_key_file_remove_key(k, "Collection", "missing", NULL);
			state_save(val, k, NULL);
			continue;
		}
		if (unsent(val)) {
			g_autofree char *name = read_line_file(val, "displayname");
			g_ptr_array_add(res->notes, g_strdup_printf(_("“%s” is no longer on the server. It has changes that weren’t sent, "
								    "so it’s kept on this computer."), name ? name : a->name));
			make_local(val);
			g_ptr_array_add(res->changed, g_strdup(val));
		} else if (put_away(val)) {
			g_ptr_array_add(res->removed, g_strdup(val));
		}
	}
	if (first) {
		g_propagate_error(err, first);
		return FALSE;
	}
	return TRUE;
}

/* A server that was busy isn't asked again before it said (both programs, and the one in the background: it's written in
 * the lock's file). */
static gint64 busy_until(int fd)
{
	char s[32] = "";
	if (pread(fd, s, sizeof s - 1, 0) <= 0)
		return 0;
	gint64 at = g_ascii_strtoll(s, NULL, 10), now = g_get_real_time() / G_USEC_PER_SEC;
	return at > now && at <= now + 24 * 3600 ? at : 0;      /* (or the clock was wrong) */
}

static void set_busy(int fd, gint64 at)
{
	char s[32];
	int n = g_snprintf(s, sizeof s, "%" G_GINT64_FORMAT "\n", at);
	if (ftruncate(fd, 0) != 0 || pwrite(fd, s, n, 0) != n)
		return;                 /* (then it's asked at the next sync) */
}

static void say_busy(const Account *a, SyncResult *res, gint64 at)
{
	g_autoptr(GDateTime) d = g_date_time_new_from_unix_local(at + 59);
	g_autofree char *t = g_date_time_format(d, "%H:%M");
	g_ptr_array_add(res->notes, g_strdup_printf(_("%s is busy, and asked us to wait until %s. Your changes are kept on this computer."), a->name, t));
}

static void sync_account(const SyncTarget *t, const Account *a, gboolean force, SyncResult *res)
{
	g_mkdir_with_parents(t->root, 0700);
	g_autofree char *lockpath = g_strdup_printf("%s/.sync-%s.lock", t->root, a->id);
	int lock = open(lockpath, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
	if (lock < 0)
		return;
	GStatBuf ours, there;
	if (flock(lock, LOCK_EX | LOCK_NB) != 0 || fstat(lock, &ours) != 0 || g_stat(lockpath, &there) != 0 || ours.st_ino != there.st_ino) {
		close(lock);                    /* another program is syncing it now (or has just taken the lock away) */
		return;
	}
	if (!wanted(t, a->id)) {                /* (removed while the ones before it were synced) */
		g_unlink(lockpath);
		close(lock);
		return;
	}
	gint64 wait = busy_until(lock);
	if (wait) {
		if (force)
			say_busy(a, res, wait);
		close(lock);
		return;
	}
	g_autofree char *password = password_get(a->id);
	if (!password) {
		g_hash_table_replace(res->errors, g_strdup(a->id),
				     g_strdup_printf(_("No password is saved for %s. Sign in again in Settings, Accounts."), a->name));
		close(lock);
		return;
	}
	DavClient *client = dav_client_new(a, password);
	memset(password, 0, strlen(password));
	GError *err = NULL;
	guint said = res->notes->len;
	gboolean ok = account_body(t, a, client, force, res, &err);
	if (!wanted(t, a->id)) {                /* removed or turned off meanwhile: there's nothing more to say about it */
		g_clear_error(&err);
		g_hash_table_remove(res->errors, a->id);
		g_ptr_array_set_size(res->notes, (gint)said);
		g_unlink(lockpath);
	} else if (!ok && err->domain == DAV_ERROR && err->code == DAV_ERR_BUSY) {
		set_busy(lock, dav_retry_at(client));
		if (force)              /* (somebody asked: otherwise it's nobody's worry) */
			say_busy(a, res, dav_retry_at(client));
		g_error_free(err);
	} else if (err) {
		g_hash_table_replace(res->errors, g_strdup(a->id), g_strdup_printf("%s: %s", a->name, err->message));
		g_error_free(err);
	}
	dav_client_free(client);
	close(lock);
}

void sync_result_free(SyncResult *r)
{
	if (!r)
		return;
	g_ptr_array_unref(r->changed);
	g_ptr_array_unref(r->removed);
	g_hash_table_unref(r->errors);
	g_ptr_array_unref(r->notes);
	g_free(r);
}

SyncResult *sync_now(const SyncTarget *t, const char *account_id, gboolean force)
{
	SyncResult *res = g_new0(SyncResult, 1);
	res->changed = g_ptr_array_new_with_free_func(g_free);
	res->removed = g_ptr_array_new_with_free_func(g_free);
	res->errors = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	res->notes = g_ptr_array_new_with_free_func(g_free);
	g_autoptr(GPtrArray) accounts = accounts_load();
	for (guint i = 0; i < accounts->len; i++) {
		Account *a = accounts->pdata[i];
		if (account_id && strcmp(a->id, account_id))
			continue;
		if (t->kind == DAV_CALDAV ? !a->calendars || !*a->caldav : !a->contacts || !*a->carddav)
			continue;
		sync_account(t, a, force, res);
	}
	return res;
}

/* ---- In a thread ---- */

typedef struct {
	SyncTarget t;
	char *account;
	gboolean force;
	SyncDone done;
	gpointer user;
} Job;

static int running;
static GQueue queued = G_QUEUE_INIT;       /* jobs waiting, one per target */

static void job_free(Job *j)
{
	g_free(j->t.root);
	g_free(j->account);
	g_free(j);
}

static void job_thread(GTask *task, gpointer src, gpointer data, GCancellable *cancel)
{
	(void)src; (void)cancel;
	Job *j = data;
	g_task_return_pointer(task, sync_now(&j->t, j->account, j->force), (GDestroyNotify)sync_result_free);
}

static void run(Job *j);

static void job_done(GObject *src, GAsyncResult *res, gpointer data)
{
	(void)src; (void)data;
	Job *j = g_task_get_task_data(G_TASK(res));
	SyncResult *r = g_task_propagate_pointer(G_TASK(res), NULL);
	running--;
	if (j->done && r)
		j->done(r, j->user);
	sync_result_free(r);
	if (!running && !g_queue_is_empty(&queued))
		run(g_queue_pop_head(&queued));
}

static void run(Job *j)
{
	running++;
	GTask *task = g_task_new(NULL, NULL, job_done, NULL);
	g_task_set_task_data(task, j, (GDestroyNotify)job_free);
	g_task_run_in_thread(task, job_thread);
	g_object_unref(task);
}

gboolean sync_running(void)
{
	return running > 0;
}

void sync_start(const SyncTarget *t, const char *account_id, gboolean force, SyncDone done, gpointer user)
{
	Job *j = g_new0(Job, 1);
	j->t = *t;
	j->t.root = g_strdup(t->root);
	j->account = g_strdup(account_id);
	j->force = force;
	j->done = done;
	j->user = user;
	if (!running) {
		run(j);
		return;
	}
	/* One at a time. A request for a target already waiting is folded into it (as
	 * "every account", if they asked for different ones). */
	for (GList *l = queued.head; l; l = l->next) {
		Job *q = l->data;
		if (q->t.kind != j->t.kind || g_strcmp0(q->t.root, j->t.root) || g_strcmp0(q->t.component, j->t.component))
			continue;
		if (g_strcmp0(q->account, j->account))
			g_clear_pointer(&j->account, g_free);
		j->force |= q->force;
		job_free(q);
		l->data = j;
		return;
	}
	g_queue_push_tail(&queued, j);
}
