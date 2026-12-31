/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Operations: everything that changes files, and only through GIO.
 *
 * Rules, because these are people's files:
 *  - Copy, move, rename, new folder, trash, put back and empty trash are GIO calls
 *    (g_file_copy, g_file_move, g_file_set_display_name, g_file_make_directory,
 *    g_file_trash, g_file_delete); a folder is copied by making its folders and
 *    copying its files one by one with them. No bytes are copied here.
 *  - Nothing is ever overwritten without asking: copies and moves are made without
 *    G_FILE_COPY_OVERWRITE, and when a name is taken the person chooses Replace, Keep
 *    Both or Stop. Replace moves the old item to the Trash first; only where a disk
 *    has no Trash, and only for a file replacing a file, is it overwritten.
 *    Two folders can be merged: only the files in both are asked about.
 *  - Nothing is deleted but by Empty Trash and Delete Immediately, which ask first; and
 *    the originals of a move to another disk, once all of the copy is on that disk
 *    (syncfs) and matches, and nothing has touched them since they were read (twin_whole),
 *    and it has their tags and Mac details too (details_kept).
 *    A disk mounted inside a folder is never emptied with it.
 *  - Nothing half copied ever has the item's name, even after a crash: a copy is made in a
 *    hidden folder beside where it goes and renamed when it is whole (copy_whole). A
 *    server that can't rename gets it in place, taken away if it fails or is stopped.
 *    One item that can't be copied doesn't stop the others; it is named at the end.
 *  - What a job did is kept as steps that undo it (undo.c). Undoing a copy moves it to
 *    the Trash, never deletes it, and nothing is ever written over by Undo or Redo.
 *  - Put Back, and dragging out of the Trash, move the item's file out of the Trash
 *    folder on the disk and remove its .trashinfo here, as gvfs would, rather than
 *    through trash:///. gvfs (1.60.3, trash_item_restore) drops an item it moves out
 *    from its list of items but not from its list of names, so while nothing watches
 *    trash:/// an item trashed again under that name is never listed or emptied.
 *  - A file's AppleDouble companion, "._NAME" beside it (the classic Mac's resource
 *    fork and Finder details, as macOS and Archive Utility write them), goes where
 *    the file goes: moved, copied, duplicated, renamed, sent to the Trash and put
 *    back with it. A stray one where the file is going belongs
 *    to nothing (or to what was replaced), so it goes to the Trash first.
 * Long operations run in a thread with a progress window and a Stop button.
 *
 * Two more that change files, at the person's asking:
 *  - Tags are the user.xdg.tags extended attribute, set through GIO's xattr::
 *    namespace (and taken away with removexattr when none are left).
 *  - Rotate Left turns a picture a quarter turn. A JPEG is turned by jpegtran, which
 *    moves the compressed blocks without decoding them, so nothing is lost (its EXIF
 *    orientation is taken into account and then set upright). One whose size isn't a
 *    whole number of blocks has only its EXIF orientation changed, if it has one;
 *    otherwise the part blocks at its edges go (jpegtran -trim). A PNG of 8 bits a
 *    channel is turned by gdk-pixbuf, which keeps every pixel. Either is written beside
 *    the original and moved over it only once it is complete.
 */
#include "files.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <gio/gunixmounts.h>
#include <glib/gstdio.h>
#include <signal.h>
#include <stdarg.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/vfs.h>
#include <sys/xattr.h>
#include <unistd.h>
#include "g4tr.h"

const GtkTargetEntry uri_targets[] = {{"text/uri-list", 0, 0}};
const int n_uri_targets = 1;
GList *dnd_own;

typedef enum { ASK_NONE, ASK_REPLACE, ASK_KEEP, ASK_STOP, ASK_MERGE, ASK_SKIP } Answer;

typedef struct Job {
	OpKind kind;
	GList *sources;
	GFile *dest;
	GCancellable *cancel;
	GtkWindow *parent;
	GMutex lock;
	GCond cond;
	char *what;
	guint64 done_bytes, total_bytes, file_base;
	int done_items, total_items;
	gboolean finished, counting;
	Answer answer, all, all_dirs;   /* (for every clash to come; for two folders, apart) */
	gboolean waiting, ask_dirs;
	gint64 waited;                  /* how long questions were up, so the time left leaves it out */
	GFile *ask_src, *ask_dst;
	GString *errors, *notes;
	int n_errors;                   /* items that failed (some named in errors) */
	int merging;                    /* folders deep in a merge */
	gboolean dest_fat, dest_dos;    /* its disk is FAT; is any format with DOS's rules for names */
	gboolean flushing;
	GHashTable *seen;               /* a move to another disk: each file read, as it was (see seen_note) */
	GHashTable *seen_there;         /* ... and each read from a server: its date, by its address */
	char **mounts;                  /* where disks are mounted, as the job began */
	GPtrArray *settle;              /* Pending: moved to another disk, their originals still to go */
	GArray *disks;                  /* DiskFd: the disks written to by a move */
	guint64 stage_dev, stage_ino;   /* the hidden folder a copy is being made in */
	char *stage_name;               /* ... on a server */
	GFile *apart[2];                /* two folders last seen to be two (one_there) */
	struct {
		int n;
		char *name, *disk;      /* the first of them, and where it was going */
	} bare[2];                      /* originals kept: their copies lack details, or may lack (1) a part we can't see */
	char *mac_name, *mac_disk, *mac_id;     /* the first file copied off a Mac disk not spoken of yet (see mac_note) */
	int renames;                    /* the server there can rename: 1 yes, -1 no, 0 not asked */
	GFile *swept;                   /* the folder last cleared of what a crash left */
	gboolean ask_inside;
	GList *created;
	GList *steps;                   /* what undoes it, the last first */
	GList *todo;                    /* OP_STEPS: the steps to run */
	char *undo_name;                /* "Move of “X”" */
	gboolean redo;
	GList *no_trash;                /* items whose disk has no Trash */
	GHashTable *asked;              /* OP_DELETE, OP_EMPTY_TRASH: GFile -> Asked, what the person said yes to (NULL: not asked) */
	GtkWidget *row, *label, *sub, *bar;
	gint64 started;
	GThread *thread;
} Job;

static GList *jobs;
static GtkWidget *progress_win, *progress_box;
static guint progress_timer;

/* ---- Names ---- */

static char *item_name(GFile *f)
{
	if (g_file_is_native(f)) {
		char *b = g_file_get_basename(f);
		char *u = g_filename_display_name(b);
		g_free(b);
		return u;
	}
	GFileInfo *i = g_file_query_info(f, G_FILE_ATTRIBUTE_STANDARD_DISPLAY_NAME, 0, NULL, NULL);
	char *n = i && g_file_info_get_display_name(i) ? g_strdup(g_file_info_get_display_name(i)) : g_file_get_basename(f);
	g_clear_object(&i);
	if (n)
		g_strdelimit(n, "/", '-');
	return n ? n : g_strdup("item");
}

/* "photo.jpg" -> "photo", ".jpg"; folders and names without one have no extension. */
static void split_ext(const char *name, gboolean is_dir, char **stem, const char **ext)
{
	const char *dot = is_dir ? NULL : strrchr(name, '.');
	if (dot && dot != name && strlen(dot) <= 8 && !strchr(dot, ' ')) {
		const char *tar = dot - 4 >= name && dot - 4 > name ? dot - 4 : NULL;
		if (tar && !g_ascii_strncasecmp(tar, ".tar", 4))
			dot = tar;
		*stem = g_strndup(name, dot - name);
		*ext = dot;
	} else {
		*stem = g_strdup(name);
		*ext = "";
	}
}

/* A free name in dir: "name 2.ext", or for copies "name copy.ext", "name copy 2.ext". */
static GFile *unique_child(GFile *dir, const char *name, gboolean is_dir, gboolean copy)
{
	char *stem;
	const char *ext;
	split_ext(name, is_dir, &stem, &ext);
	GFile *f = NULL;
	for (int n = 1; n < 100000; n++) {
		char *cand = copy ? (n == 1 ? g_strdup_printf(_("%s copy%s"), stem, ext) : g_strdup_printf(_("%s copy %d%s"), stem, n, ext))
				  : g_strdup_printf("%s %d%s", stem, n + 1, ext);
		f = g_file_get_child_for_display_name(dir, cand, NULL);
		if (!f)
			f = g_file_get_child(dir, cand);
		g_free(cand);
		if (!g_file_query_exists(f, NULL))
			break;
		g_clear_object(&f);
	}
	g_free(stem);
	return f;
}

/* Where src goes in dir: under its own name, byte for byte, when it has one on disk
 * (a name that isn't valid UTF-8 survives); else under the name it shows. */
static GFile *child_for(GFile *dir, GFile *src, const char *display)
{
	if (g_file_is_native(src) && g_file_is_native(dir)) {
		char *b = g_file_get_basename(src);
		GFile *f = b ? g_file_get_child(dir, b) : NULL;
		g_free(b);
		if (f)
			return f;
	}
	GFile *f = g_file_get_child_for_display_name(dir, display, NULL);
	return f ? f : g_file_get_child(dir, display);
}

static GFile *child_named(GFile *dir, const char *name)
{
	GFile *f = g_file_get_child_for_display_name(dir, name, NULL);
	return f ? f : g_file_get_child(dir, name);
}

/* ---- The thread's side ---- */

static void set_what(Job *j, const char *fmt, ...) G_GNUC_PRINTF(2, 3);
static void set_what(Job *j, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	char *s = g_strdup_vprintf(fmt, ap);
	va_end(ap);
	g_mutex_lock(&j->lock);
	g_free(j->what);
	j->what = s;
	g_mutex_unlock(&j->lock);
}

static void add_error(Job *j, const char *fmt, ...) G_GNUC_PRINTF(2, 3);
static void add_error(Job *j, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	char *s = g_strdup_vprintf(fmt, ap);
	va_end(ap);
	g_mutex_lock(&j->lock);
	if (j->errors->len)
		g_string_append_c(j->errors, '\n');
	g_string_append(j->errors, s);
	g_mutex_unlock(&j->lock);
	g_free(s);
}

static void add_note(Job *j, const char *s)
{
	g_mutex_lock(&j->lock);
	if (j->notes->len)
		g_string_append_c(j->notes, '\n');
	g_string_append(j->notes, s);
	g_mutex_unlock(&j->lock);
}

/* ---- AppleDouble companions ("._NAME") ---- */

gboolean ops_test_mode;                 /* g4-files --op: no dialogs, answers from the environment */
static Answer test_answer = ASK_NONE, test_answer_dirs = ASK_NONE;

/* Where F's companion is, or would be: "._NAME" in F's folder. NULL for the Trash's
 * own items (theirs are found by where they came from) and for companions. */
static GFile *appledouble_path(GFile *f)
{
	if (!f || file_is_trash(f) || file_is_virtual(f))
		return NULL;
	GFile *dir = g_file_get_parent(f);
	char *base = g_file_get_basename(f);
	GFile *c = NULL;
	if (dir && base && !name_is_appledouble(base) && strcmp(base, "/")) {
		char *n = g_strconcat("._", base, NULL);
		c = g_file_get_child(dir, n);
		g_free(n);
	}
	g_free(base);
	g_clear_object(&dir);
	return c;
}

GFile *appledouble_of(GFile *f)
{
	GFile *c = appledouble_path(f);
	if (c && g_file_query_file_type(c, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL) != G_FILE_TYPE_REGULAR)
		g_clear_object(&c);
	return c;
}

/* The item in the Trash that came from ORIG (the newest, if there are several). */
GFile *ops_trash_item_from(const char *orig, GCancellable *cancel)
{
	GFile *trash = g_file_new_for_uri("trash:///"), *best = NULL;
	char *best_date = NULL;
	GFileEnumerator *en = g_file_enumerate_children(trash, "standard::name,trash::orig-path,trash::deletion-date",
							G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, cancel, NULL);
	GFileInfo *ci;
	GFile *child;
	while (en && g_file_enumerator_iterate(en, &ci, &child, cancel, NULL) && ci) {
		const char *o = g_file_info_get_attribute_byte_string(ci, G_FILE_ATTRIBUTE_TRASH_ORIG_PATH);
		const char *d = g_file_info_get_attribute_string(ci, G_FILE_ATTRIBUTE_TRASH_DELETION_DATE);
		if (o && !strcmp(o, orig) && (!best || g_strcmp0(d, best_date) > 0)) {
			g_set_object(&best, child);
			g_free(best_date);
			best_date = g_strdup(d);
		}
	}
	g_clear_object(&en);
	g_object_unref(trash);
	g_free(best_date);
	return best;
}

/* FAT and exFAT make inode numbers up as they go: they don't tell one item from another. */
static gboolean no_inodes(const char *path)
{
	struct statfs fs;
	return !statfs(path, &fs) && ((guint32)fs.f_type == 0x4d44 || (guint32)fs.f_type == 0x2011BAB0);
}

/* The Trash folder holding what was at WANT, read from the disk as the freedesktop.org
 * Trash spec has it: TDIR/info/NAME.trashinfo says where TDIR/files/NAME came from
 * (relative to TOPDIR for a disk's own Trash). gvfs's trash:/// can miss an item put
 * back and trashed again under the same name, so companions aren't looked for there.
 * With INO, the very item with that inode (a file keeps it as it goes to the Trash), not
 * another that was at WANT before or since; without, the newest file. */
static void trash_dir_find(const char *tdir, const char *topdir, const char *want, guint64 ino, char **file, char **info, char **date)
{
	char *idir = g_build_filename(tdir, "info", NULL);
	GDir *d = g_dir_open(idir, 0, NULL);
	const char *n;
	while (d && (n = g_dir_read_name(d))) {
		if (!g_str_has_suffix(n, ".trashinfo"))
			continue;
		char *ip = g_build_filename(idir, n, NULL);
		GKeyFile *kf = g_key_file_new();
		char *path = NULL, *when = NULL, *u = NULL, *abs = NULL;
		if (g_key_file_load_from_file(kf, ip, G_KEY_FILE_NONE, NULL)) {
			path = g_key_file_get_string(kf, "Trash Info", "Path", NULL);
			when = g_key_file_get_string(kf, "Trash Info", "DeletionDate", NULL);
			u = path ? g_uri_unescape_string(path, NULL) : NULL;
			abs = !u ? NULL : u[0] == '/' ? g_strdup(u) : topdir ? g_build_filename(topdir, u, NULL) : NULL;
		}
		struct stat st;
		char *name = g_strndup(n, strlen(n) - strlen(".trashinfo"));
		char *fp = g_build_filename(tdir, "files", name, NULL);
		if (abs && !strcmp(abs, want) && !lstat(fp, &st) &&
		    (ino ? (guint64)st.st_ino == ino || (no_inodes(fp) && (!*info || g_strcmp0(when, *date) > 0))
			 : S_ISREG(st.st_mode) && (!*info || g_strcmp0(when, *date) > 0))) {
			g_free(*file);
			g_free(*info);
			g_free(*date);
			*file = g_steal_pointer(&fp);
			*info = g_steal_pointer(&ip);
			*date = g_strdup(when);
		}
		g_free(fp);
		g_free(name);
		g_free(abs);
		g_free(u);
		g_free(when);
		g_free(path);
		g_free(ip);
		g_key_file_free(kf);
	}
	if (d)
		g_dir_close(d);
	g_free(idir);
}

/* What was trashed from WANT (see trash_dir_find): in the home Trash, then the disk's own. */
static GFile *trashed_from(const char *want, guint64 ino, char **info)
{
	if (!want)
		return NULL;
	char *file = NULL, *date = NULL;
	char *home = g_build_filename(g_get_user_data_dir(), "Trash", NULL);
	trash_dir_find(home, NULL, want, ino, &file, info, &date);
	g_free(home);
	/* The disk's top: the last folder up from WANT's that is still on its disk. */
	char *top = g_path_get_dirname(want);
	struct stat st, pst;
	if (!stat(top, &st)) {
		for (;;) {
			char *up = g_path_get_dirname(top);
			if (!strcmp(up, top) || stat(up, &pst) || pst.st_dev != st.st_dev) {
				g_free(up);
				break;
			}
			g_free(top);
			top = up;
		}
		char *uid = g_strdup_printf("%u", (unsigned)getuid()), *dash = g_strconcat(".Trash-", uid, NULL);
		char *t1 = g_build_filename(top, ".Trash", uid, NULL), *t2 = g_build_filename(top, dash, NULL);
		trash_dir_find(t1, top, want, ino, &file, info, &date);
		trash_dir_find(t2, top, want, ino, &file, info, &date);
		g_free(t1);
		g_free(t2);
		g_free(dash);
		g_free(uid);
	}
	g_free(top);
	g_free(date);
	GFile *f = file ? g_file_new_for_path(file) : NULL;
	g_free(file);
	return f;
}

static GFile *trashed_companion(const char *want, char **info)
{
	return trashed_from(want, 0, info);
}

/* The file on the disk behind ITEM, an item at the top of trash:///, with INFO set to
 * its .trashinfo; NULL for anything else. gvfs names an item in the home Trash after
 * its file there ("`" first if the name starts with "\" or "`"), and one in a disk's
 * own Trash by its file:// URI's path with each "/" as "\" ("`" before a "\" or "`"
 * of its own): trashlib's trash_item_escape_name. */
static GFile *trash_item_on_disk(GFile *item, char **info)
{
	*info = NULL;
	if (!file_is_trash(item))
		return NULL;
	GFile *parent = g_file_get_parent(item);
	char *puri = parent ? g_file_get_uri(parent) : NULL;
	gboolean top = puri && !strcmp(puri, "trash:///");
	g_free(puri);
	g_clear_object(&parent);
	char *name = top ? g_file_get_basename(item) : NULL;
	if (!name || !name[0]) {
		g_free(name);
		return NULL;
	}
	char *path;
	if (name[0] == '\\') {
		GString *p = g_string_new(NULL);
		for (const char *c = name; *c; c++) {
			if (*c == '`' && (c[1] == '\\' || c[1] == '`'))
				g_string_append_c(p, *++c);
			else
				g_string_append_c(p, *c == '\\' ? '/' : *c);
		}
		path = g_uri_unescape_string(p->str, NULL);   /* NULL if it isn't a URI's path */
		g_string_free(p, TRUE);
	} else
		path = g_build_filename(g_get_user_data_dir(), "Trash", "files", name[0] == '`' ? name + 1 : name, NULL);
	g_free(name);
	if (!path)
		return NULL;
	/* .../files/NAME, with .../info/NAME.trashinfo beside it. */
	char *files = g_path_get_dirname(path), *base = g_path_get_basename(path);
	char *trashdir = g_path_get_dirname(files), *fbase = g_path_get_basename(files);
	char *iname = g_strconcat(base, ".trashinfo", NULL);
	char *ipath = g_build_filename(trashdir, "info", iname, NULL);
	struct stat st;
	GFile *f = NULL;
	if (!strcmp(fbase, "files") && !lstat(path, &st) && !lstat(ipath, &st) && S_ISREG(st.st_mode)) {
		f = g_file_new_for_path(path);
		*info = g_steal_pointer(&ipath);
	}
	g_free(ipath);
	g_free(iname);
	g_free(fbase);
	g_free(trashdir);
	g_free(base);
	g_free(files);
	g_free(path);
	return f;
}

/* SRC's companion: beside it, or (for an item in the Trash) the one trashed from
 * beside where it came from, with INFO set to its .trashinfo. */
static GFile *companion_of_source(GFile *src, GCancellable *cancel, char **info)
{
	*info = NULL;
	if (!file_is_trash(src))
		return appledouble_of(src);
	GFileInfo *i = g_file_query_info(src, G_FILE_ATTRIBUTE_TRASH_ORIG_PATH, 0, cancel, NULL);
	const char *orig = i ? g_file_info_get_attribute_byte_string(i, G_FILE_ATTRIBUTE_TRASH_ORIG_PATH) : NULL;
	GFile *c = NULL;
	if (orig) {
		char *dir = g_path_get_dirname(orig), *base = g_path_get_basename(orig);
		char *name = g_strconcat("._", base, NULL), *want = g_build_filename(dir, name, NULL);
		if (!name_is_appledouble(base))
			c = trashed_companion(want, info);
		g_free(dir);
		g_free(base);
		g_free(name);
		g_free(want);
	}
	g_clear_object(&i);
	return c;
}

/* Bring FROM, the companion of what is now DST, beside it: moved with a move, copied
 * with a copy (out of the Trash, its INFO goes too). With none, a stray one there goes. */
static gboolean copy_whole(Job *j, GFile *src, GFile *dst, gboolean overwrite, GError **err);
static gboolean carry_appledouble(Job *j, GFile *from, const char *info, GFile *dst, gboolean move)
{
	GFile *to = appledouble_path(dst);
	if (!to || (from && g_file_equal(from, to))) {
		g_clear_object(&to);
		return TRUE;
	}
	GFileCopyFlags fl = G_FILE_COPY_NOFOLLOW_SYMLINKS | G_FILE_COPY_ALL_METADATA;
	if (g_file_query_file_type(to, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL) == G_FILE_TYPE_REGULAR) {
		/* A stray one there belonged to nothing, and would now seem to be the new
		 * item's: to the Trash, or (a disk with no Trash) replaced by the real one. */
		if (!g_file_trash(to, NULL, NULL) && from)
			fl |= G_FILE_COPY_OVERWRITE;
	}
	if (!from) {
		g_object_unref(to);
		return TRUE;
	}
	GError *err = NULL;
	gboolean ok = move ? g_file_move(from, to, fl, NULL, NULL, NULL, &err) : copy_whole(j, from, to, fl & G_FILE_COPY_OVERWRITE, &err);
	if (ok && move && info)
		g_unlink(info);
	if (!ok) {
		char *name = item_name(dst);
		add_error(j, _("“%s” lost its classic Mac details (its resource fork, type and creator): %s"), name, err->message);
		g_free(name);
		g_error_free(err);
	}
	g_object_unref(to);
	return ok;
}

static guint32 be32(const guint8 *p)
{
	return (guint32)p[0] << 24 | (guint32)p[1] << 16 | (guint32)p[2] << 8 | p[3];
}

/* The Finder's details from F's companion (see files.h): its entries are an id, an
 * offset and a length each; 9 is the Finder's info (type, creator, flags first), 2 the
 * resource fork. */
gboolean appledouble_read(GFile *f, MacInfo *mi)
{
	memset(mi, 0, sizeof *mi);
	GFile *c = appledouble_of(f);
	const char *path = c ? g_file_peek_path(c) : NULL;
	int fd = path ? open(path, O_RDONLY | O_CLOEXEC) : -1;
	g_clear_object(&c);
	if (fd < 0)
		return FALSE;
	guint8 h[26 + 12 * 16];
	ssize_t n = pread(fd, h, sizeof h, 0);
	gboolean ok = FALSE;
	guint32 magic = n >= 26 ? be32(h) : 0;
	if (magic == 0x00051607 || magic == 0x00051600) {   /* AppleDouble, AppleSingle */
		int count = MIN((h[24] << 8) | h[25], 16);
		for (int k = 0; k < count && 26 + 12 * (k + 1) <= n; k++) {
			const guint8 *e = h + 26 + 12 * k;
			guint32 id = be32(e), off = be32(e + 4), len = be32(e + 8);
			guint8 fi[10];
			if (id == 9 && len >= 10 && pread(fd, fi, 10, off) == 10) {
				memcpy(mi->type, fi, 4);
				memcpy(mi->creator, fi + 4, 4);
				mi->flags = (fi[8] << 8) | fi[9];
				ok = TRUE;
			} else if (id == 2) {
				mi->rsrc = len;
				ok = TRUE;
			}
		}
	}
	close(fd);
	return ok;
}

/* (tests: the program dies at AT, as if the power had gone or it had been killed) */
static void test_kill(const char *at)
{
	if (ops_test_mode && !g_strcmp0(g_getenv("G4_FILES_TEST_KILL"), at))
		kill(getpid(), SIGKILL);
}

static guint64 test_stop_at;            /* (tests: Stop, once this much is copied) */

static void progress_cb(goffset cur, goffset total, gpointer p)
{
	(void)total;
	Job *j = p;
	g_mutex_lock(&j->lock);
	j->done_bytes = j->file_base + cur;
	if (test_stop_at && j->done_bytes > test_stop_at) {
		test_kill("part");
		g_cancellable_cancel(j->cancel);
	}
	g_mutex_unlock(&j->lock);
}

static gboolean ask_main(gpointer p);

/* A name is taken: the person decides, the thread waits. */
static Answer ask(Job *j, GFile *src, GFile *dst, gboolean dirs, gboolean inside)
{
	if (ops_test_mode)
		return dirs && test_answer_dirs != ASK_NONE ? test_answer_dirs : test_answer != ASK_NONE ? test_answer : ASK_STOP;
	Answer all = dirs ? j->all_dirs : j->all;
	if (all != ASK_NONE && !(inside && (all == ASK_REPLACE || all == ASK_MERGE)))
		return all;
	gint64 from = g_get_monotonic_time();
	g_mutex_lock(&j->lock);
	j->ask_src = src;
	j->ask_dst = dst;
	j->ask_dirs = dirs;
	j->ask_inside = inside;
	j->answer = ASK_NONE;
	j->waiting = TRUE;
	g_idle_add(ask_main, j);
	while (j->answer == ASK_NONE && !g_cancellable_is_cancelled(j->cancel))
		g_cond_wait(&j->cond, &j->lock);
	Answer a = j->answer == ASK_NONE ? ASK_STOP : j->answer;
	j->waiting = FALSE;
	j->waited += g_get_monotonic_time() - from;
	g_mutex_unlock(&j->lock);
	return a;
}

static void count_file(Job *j, goffset size)
{
	j->total_items++;
	j->total_bytes += size;
}

static void count_tree(Job *j, GFile *f)
{
	if (g_cancellable_is_cancelled(j->cancel))
		return;
	GFileInfo *i = g_file_query_info(f, "standard::type,standard::size", G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, j->cancel, NULL);
	if (!i)
		return;
	if (g_file_info_get_file_type(i) == G_FILE_TYPE_DIRECTORY) {
		j->total_items++;
		GFileEnumerator *en = g_file_enumerate_children(f, "standard::name,standard::type,standard::size",
								G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, j->cancel, NULL);
		GFileInfo *ci;
		GFile *child;
		while (en && g_file_enumerator_iterate(en, &ci, &child, j->cancel, NULL) && ci) {
			if (g_file_info_get_file_type(ci) == G_FILE_TYPE_DIRECTORY)
				count_tree(j, child);
			else
				count_file(j, g_file_info_get_size(ci));
		}
		g_clear_object(&en);
	} else
		count_file(j, g_file_info_get_size(i));
	g_object_unref(i);
}

/* Errors after which nothing more can be copied there: the job ends, and what it was
 * half way through is taken away again. */
static gboolean is_fatal(const GError *e)
{
	return e && e->domain == G_IO_ERROR &&
	       (e->code == G_IO_ERROR_CANCELLED || e->code == G_IO_ERROR_NO_SPACE || e->code == G_IO_ERROR_READ_ONLY ||
		e->code == G_IO_ERROR_NOT_MOUNTED || e->code == G_IO_ERROR_CONNECTION_CLOSED || e->code == G_IO_ERROR_TIMED_OUT ||
		e->code == G_IO_ERROR_HOST_UNREACHABLE || e->code == G_IO_ERROR_NETWORK_UNREACHABLE);
}

/* The system's word for what went wrong, as a person would say it. */
static char *explain(Job *j, const GError *e, const char *name)
{
	if (e->domain == G_IO_ERROR)
		switch (e->code) {
		case G_IO_ERROR_NO_SPACE:
			return g_strdup(_("the disk is full."));
		case G_IO_ERROR_PERMISSION_DENIED:
			return g_strdup(_("you don’t have permission."));
		case G_IO_ERROR_READ_ONLY:
			return g_strdup(_("the disk can only be read, not changed."));
		case G_IO_ERROR_NOT_FOUND:
			/* (a stick that's pulled out takes its folder with it: what was being copied is there still) */
			return g_strdup(j->dest && !g_file_query_exists(j->dest, NULL) ? _("the place it was going to isn’t there any more.")
										       : _("it isn’t there any more."));
		case G_IO_ERROR_FILENAME_TOO_LONG:
			return g_strdup(_("its name is too long for that disk."));
		case G_IO_ERROR_NOT_MOUNTED:
			return g_strdup(_("the disk was disconnected."));
		case G_IO_ERROR_TIMED_OUT:
		case G_IO_ERROR_CONNECTION_CLOSED:
		case G_IO_ERROR_HOST_UNREACHABLE:
		case G_IO_ERROR_NETWORK_UNREACHABLE:
			return g_strdup(_("the connection to the server was lost."));
		case G_IO_ERROR_INVALID_ARGUMENT:
		case G_IO_ERROR_INVALID_FILENAME:
			if (j->dest_dos && (strpbrk(name, "\\:*?\"<>|") || g_str_has_suffix(name, ".") || g_str_has_suffix(name, " ")))
				return g_strdup(_("that disk’s format (FAT or exFAT) can’t have \\ : * ? \" < > or | in a name. Rename it, then try again."));
			break;
		}
	return g_strdup(e->message);
}

/* Said of one item (WHAT is one of the sentences below), and the job goes on. Many alike would make a wall of words: ten. */
#define NOT_COPIED N_("“%s” couldn’t be copied: %s")
#define NOT_MOVED N_("“%s” couldn’t be moved: %s")
#define NOT_TRASHED N_("“%s” couldn’t be moved to the Trash: %s")
#define NOT_PUT_BACK N_("“%s” couldn’t be put back: %s")
#define NOT_DELETED N_("“%s” couldn’t be deleted: %s")
#define NOT_ALL_READ N_("Not everything in “%s” could be read: %s")
static void item_error(Job *j, const char *name, const char *what, const GError *e)
{
	if (++j->n_errors > 10)
		return;
	char *why = explain(j, e, name);
	add_error(j, _(what), name, why);
	g_free(why);
}

/* What is at F: its size and time, to know a copy by. */
static gboolean same_file(GFile *a, GFile *b)
{
	const char *q = "standard::type,standard::size,time::modified";
	GFileInfo *x = g_file_query_info(a, q, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
	GFileInfo *y = g_file_query_info(b, q, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
	gboolean same = x && y && g_file_info_get_file_type(x) == g_file_info_get_file_type(y);
	if (same && g_file_info_get_file_type(x) == G_FILE_TYPE_REGULAR) {
		gint64 dt = (gint64)g_file_info_get_attribute_uint64(x, G_FILE_ATTRIBUTE_TIME_MODIFIED) -
			    (gint64)g_file_info_get_attribute_uint64(y, G_FILE_ATTRIBUTE_TIME_MODIFIED);
		/* (FAT keeps times to two seconds,
		 * and a server may not let them be set at all) */
		same = g_file_info_get_size(x) == g_file_info_get_size(y) && (ABS(dt) <= 2 || !g_file_is_native(a) || !g_file_is_native(b));
	}
	g_clear_object(&x);
	g_clear_object(&y);
	return same;
}

static gboolean is_dir(GFile *f)
{
	return g_file_query_file_type(f, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL) == G_FILE_TYPE_DIRECTORY;
}

/* F's path, where F is on a disk of this computer; else NULL. g_file_peek_path isn't enough:
 * gvfs shows each server it is connected to as a folder as well (its FUSE, under
 * /run/user/UID/gvfs), and there a lock is seen by this computer alone, a file's number can
 * change while nothing happens to it, and syncfs says yes to everything. */
static const char *disk_path(GFile *f)
{
	return g_file_is_native(f) ? g_file_peek_path(f) : NULL;
}

typedef struct {
	guint64 ino;
	GFile *file;
} Name;

static int by_ino(gconstpointer a, gconstpointer b)
{
	const Name *x = a, *y = b;
	return (x->ino > y->ino) - (x->ino < y->ino);
}

/* The names in DIR, into KIDS. FALSE with ERR if they can't be read, or not all: KIDS has
 * those that could be. Straight from the disk where DIR is on one: GIO takes an error in the
 * middle of the list (a bad place on an old disk, a stick pulled out) for the end of it, and
 * a copy without the rest would pass for the whole. */
static gboolean read_names(GFile *dir, GPtrArray *kids, GCancellable *cancel, GError **err)
{
	const char *path = disk_path(dir);
	if (!path) {
		GFileEnumerator *en = g_file_enumerate_children(dir, "standard::name", G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, cancel, err);
		GFileInfo *ci;
		GFile *child;
		gboolean ok = en != NULL;
		while (ok && (ok = g_file_enumerator_iterate(en, &ci, &child, cancel, err)) && ci)
			g_ptr_array_add(kids, g_object_ref(child));
		g_clear_object(&en);
		return ok;
	}
	GArray *found = g_array_new(FALSE, FALSE, sizeof(Name));
	DIR *d = opendir(path);
	int why = d ? 0 : errno;
	while (d) {
		errno = 0;
		struct dirent *e = readdir(d);
		if (!e) {
			why = errno;
			break;
		}
		if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) {
			Name n = {e->d_ino, g_file_get_child(dir, e->d_name)};
			g_array_append_val(found, n);
		}
	}
	if (d)
		closedir(d);
	g_array_sort(found, by_ino);            /* (about as they lie on the disk: less seeking) */
	for (guint i = 0; i < found->len; i++)
		g_ptr_array_add(kids, g_array_index(found, Name, i).file);
	g_array_free(found, TRUE);
	if (why)
		g_set_error_literal(err, G_IO_ERROR, g_io_error_from_errno(why), g_strerror(why));
	return !why;
}

/* The names in DIR, read whole before anything in it is changed; NULL if they can't all be. */
static GPtrArray *children_of(GFile *dir, GCancellable *cancel, GError **err)
{
	GPtrArray *a = g_ptr_array_new_with_free_func(g_object_unref);
	if (!read_names(dir, a, cancel, err))
		g_clear_pointer(&a, g_ptr_array_unref);
	return a;
}

/* g_file_delete, but straight to the disk where F is on one: through GIO each file would
 * also be told, over D-Bus, to gvfs's store of metadata:: attributes, which nothing here
 * uses. In a job of thousands of small files that is nearly all of the time. */
static gboolean remove_file(GFile *f, GCancellable *cancel, GError **err)
{
	const char *p = disk_path(f);
	if (!p)
		return g_file_delete(f, cancel, err);
	if (g_cancellable_set_error_if_cancelled(cancel, err))
		return FALSE;
	if (!remove(p))
		return TRUE;
	int e = errno;
	g_set_error_literal(err, G_IO_ERROR, e == ENOTEMPTY || e == EEXIST ? G_IO_ERROR_NOT_EMPTY : g_io_error_from_errno(e), g_strerror(e));
	return FALSE;
}

/* ---- A file as it was when the copying of it began ----
 *
 * Its original goes only if nothing has touched it since: its change time (which any write,
 * or change of its details, sets, and no program can set back) is the same to the
 * nanosecond. Compared with itself, never with the clock, which may be years out on a Mac
 * whose battery has died. */
typedef struct {
	guint64 dev, ino;
	gint64 sec, nsec;               /* sec G_MININT64: changed by us (another link to it went) */
} Seen;

static guint seen_hash(gconstpointer p)
{
	const Seen *s = p;
	return (guint)(s->ino ^ (s->ino >> 32) ^ (s->dev << 7));
}

static gboolean seen_equal(gconstpointer a, gconstpointer b)
{
	const Seen *x = a, *y = b;
	return x->ino == y->ino && x->dev == y->dev;
}

static guint64 modified_at(GFile *f)
{
	GFileInfo *i = g_file_query_info(f, "time::modified", G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
	guint64 t = i ? g_file_info_get_attribute_uint64(i, G_FILE_ATTRIBUTE_TIME_MODIFIED) : 0;
	g_clear_object(&i);
	return t;
}

static void seen_note(Job *j, GFile *f)
{
	const char *p = disk_path(f);
	struct stat st;
	struct timespec now;
	if (!j->seen)
		return;
	if (!p) {                       /* (on a server: its date is all there is to go by) */
		g_hash_table_insert(j->seen_there, g_file_get_uri(f), GUINT_TO_POINTER((guint)modified_at(f)));
		return;
	}
	if (lstat(p, &st))
		return;
	/* Changed this very moment: another change in the same tick of the kernel's clock
	 * would look the same, so let it pass. */
	clock_gettime(CLOCK_REALTIME, &now);
	gint64 age = (now.tv_sec - st.st_ctim.tv_sec) * G_GINT64_CONSTANT(1000000000) + now.tv_nsec - st.st_ctim.tv_nsec;
	if (age >= 0 && age < 20000000) {
		g_usleep(20000);
		if (lstat(p, &st))
			return;
	}
	Seen *s = g_new0(Seen, 1);
	s->dev = st.st_dev;
	s->ino = st.st_ino;
	s->sec = st.st_ctim.tv_sec;
	s->nsec = st.st_ctim.tv_nsec;
	Seen *had = g_hash_table_lookup(j->seen, s);    /* (another link to it: as first read) */
	if (had)
		g_free(s);
	else
		g_hash_table_add(j->seen, s);
}

static gboolean seen_unchanged(Job *j, GFile *f)
{
	const char *p = disk_path(f);
	struct stat st;
	if (!j->seen)
		return FALSE;
	if (!p) {
		char *uri = g_file_get_uri(f);
		gpointer date;
		gboolean same = g_hash_table_lookup_extended(j->seen_there, uri, NULL, &date) && GPOINTER_TO_UINT(date) == (guint)modified_at(f);
		g_free(uri);
		return same;
	}
	if (lstat(p, &st))
		return FALSE;
	Seen k = {.dev = st.st_dev, .ino = st.st_ino}, *s = g_hash_table_lookup(j->seen, &k);
	return s && (s->sec == G_MININT64 || (s->sec == st.st_ctim.tv_sec && s->nsec == st.st_ctim.tv_nsec));
}

static GFile *twin_of(GFile *kid, GFile *dir)
{
	char *n = g_file_get_basename(kid);
	GFile *t = g_file_get_child(dir, n);
	g_free(n);
	return t;
}

static guint64 dev_of(GFile *f)
{
	struct stat st;
	const char *p = disk_path(f);
	return p && !lstat(p, &st) ? (guint64)st.st_dev : 0;
}

/* A, just copied to B, can go: every file in it has its copy there and is as it was when
 * read, nothing has come into it since, it is all on one disk (DEV), and it can all be
 * removed. Asked of the whole of it before any of it goes. */
static gboolean twin_whole(Job *j, GFile *a, GFile *b, guint64 dev)
{
	if (dev_of(a) != dev)
		return FALSE;
	if (!is_dir(a))
		return same_file(a, b) && seen_unchanged(j, a);
	if (!is_dir(b))
		return FALSE;
	GPtrArray *kids = children_of(a, NULL, NULL);
	const char *p = disk_path(a);
	gboolean all = kids && (!kids->len || !p || !access(p, W_OK | X_OK));
	for (guint i = 0; all && i < kids->len; i++) {
		GFile *t = twin_of(kids->pdata[i], b);
		all = twin_whole(j, kids->pdata[i], t, dev);
		g_object_unref(t);
	}
	g_clear_pointer(&kids, g_ptr_array_unref);
	return all;
}

/* Take it away, each file looked at once more. FALSE if anything of A is left. */
static gboolean remove_twin(Job *j, GFile *a, GFile *b, guint64 dev)
{
	if (dev_of(a) != dev)
		return FALSE;
	if (!is_dir(a)) {
		struct stat st = {0};
		const char *p = disk_path(a);
		if (!same_file(a, b) || !seen_unchanged(j, a) || (p && lstat(p, &st)) || !remove_file(a, NULL, NULL))
			return FALSE;
		if (st.st_nlink > 1) {  /* (which changed the file's other links' time) */
			Seen k = {.dev = st.st_dev, .ino = st.st_ino}, *s = g_hash_table_lookup(j->seen, &k);
			if (s)
				s->sec = G_MININT64;
		}
		test_kill("removing");
		return TRUE;
	}
	GPtrArray *kids = children_of(a, NULL, NULL);
	gboolean all = kids != NULL;
	for (guint i = 0; kids && i < kids->len; i++) {
		GFile *t = twin_of(kids->pdata[i], b);
		all &= remove_twin(j, kids->pdata[i], t, dev);
		g_object_unref(t);
	}
	g_clear_pointer(&kids, g_ptr_array_unref);
	return all && remove_file(a, NULL, NULL);     /* (a folder goes only when it is empty) */
}

/* ---- What a disk can't keep ----
 *
 * Tags and other extended attributes, and a classic Mac file's Finder details,
 * don't fit on every disk (FAT and exFAT keep none, nor do most servers),
 * and nothing says so when a file is copied there. An original goes only when its copy
 * has all of them. Owners and permissions don't count: every disk has its own. */

/* Finder details worth keeping, from an HFS+ disk's 32 bytes of them: a file's type,
 * creator and flags (a label, a custom icon), a folder's flags. Not where its icon was. */
static gboolean finder_matters(const guint8 *fi, ssize_t n, gboolean dir)
{
	static const guint8 none[8];
	/* (Flags 0x100, the Finder has seen it, and 0x10, its extension is hidden, are on most files.) */
	return n >= 10 && ((!dir && memcmp(fi, none, 8)) || (fi[8] & ~1) || (fi[9] & ~0x10));
}

/* Its Finder details are in the copy's companion ("._NAME"), as on a disk that can't have
 * them any other way. */
static gboolean in_companion(GFile *b, const guint8 *type, const guint8 *creator, const guint8 *flags)
{
	MacInfo mi;
	return appledouble_read(b, &mi) && (!type || !memcmp(mi.type, type, 4)) && (!creator || !memcmp(mi.creator, creator, 4)) &&
	       (!flags || (mi.flags & ~0x110) == (((flags[0] << 8) | flags[1]) & ~0x110));
}

/* Attributes nobody would miss: where a file came from, that it was, when it was last
 * opened, what can be worked out again. Any other counts as the person's. */
static gboolean attr_trivial(const char *name, const char *v, ssize_t n)
{
	static const char *const mac[] = {
		"quarantine", "metadata:kMDItemWhereFroms", "metadata:kMDItemDownloadedDate", "lastuseddate#PS", "provenance", "macl",
		"diskimages.recentcksum", "diskimages.fsck", "system.Security",         /* (the last: permissions) */
	}, *const other[] = {"xdg.origin.url", "xdg.referrer.url", "mime_type", "DOSATTRIB"};
	name = strchr(name, '.') + 1;           /* (after "osx." or "user.") */
	if (g_str_has_prefix(name, "com.apple.")) {
		for (guint i = 0; i < G_N_ELEMENTS(mac); i++)
			if (!strcmp(name + 10, mac[i]))
				return TRUE;
		/* (TextEdit's, on every text it saves: what we'd take it for anyway) */
		return !strcmp(name + 10, "TextEncoding") && n >= 5 && !g_ascii_strncasecmp(v, "utf-8", 5);
	}
	for (guint i = 0; i < G_N_ELEMENTS(other); i++)
		if (!strcmp(name, other[i]))
			return TRUE;
	return FALSE;
}

/* ---- A newer Mac's tags ----
 *
 * On an HFS+ or APFS disk they are an attribute of their own, holding a binary property
 * list: an array of strings, "Red\n6" (the name, and its colour's number). */
#define MAC_TAGS "osx.com.apple.metadata:_kMDItemUserTags"

static guint64 big_endian(const guint8 *p, guint n)
{
	guint64 v = 0;
	while (n--)
		v = v << 8 | *p++;
	return v;
}

/* Where object REF of the list B, N bytes, starts, how many it holds, and its kind. */
static const guint8 *plist_object(const guint8 *b, gsize n, guint64 ref, guint *kind, guint64 *count)
{
	const guint8 *t = b + n - 32;
	guint size = t[6];
	guint64 table = big_endian(t + 24, 8);
	if (size < 1 || size > 8 || table > n - 32 || ref >= (n - 32 - table) / size)
		return NULL;
	guint64 at = big_endian(b + table + ref * size, size);
	if (at < 8 || at >= table)
		return NULL;
	*kind = b[at] >> 4;
	*count = b[at++] & 15;
	if (*count == 15) {                     /* (15 or more: the number follows, as an integer) */
		if (at >= table || b[at] >> 4 != 1 || (b[at] & 15) > 3 || at + 1 + (1u << (b[at] & 15)) > table)
			return NULL;
		guint len = 1u << (b[at] & 15);
		*count = big_endian(b + at + 1, len);
		at += 1 + len;
	}
	guint each = *kind == 10 ? t[7] : *kind == 6 ? 2 : 1;
	return *count <= (table - at) / MAX(each, 1) ? b + at : NULL;
}

/* The names of the tags a Mac gave the file at PATH, spelled as ours; NULL: none, or not
 * to be made out (*BAD). */
static GPtrArray *mac_tags(const char *path, gboolean *bad)
{
	guint8 b[4096];
	ssize_t n = lgetxattr(path, MAC_TAGS, b, sizeof b);
	*bad = n < 0 && errno != ENODATA && errno != ENOTSUP;
	if (n < 0)
		return NULL;
	*bad = TRUE;
	guint kind = 0, ref = n >= 40 ? b[n - 32 + 7] : 0;
	guint64 count = 0;
	const guint8 *a = ref >= 1 && ref <= 8 && !memcmp(b, "bplist00", 8) ? plist_object(b, n, big_endian(b + n - 16, 8), &kind, &count) : NULL;
	if (!a || kind != 10)
		return NULL;
	GPtrArray *out = g_ptr_array_new_with_free_func(g_free);
	for (guint64 i = 0; i < count; i++) {
		guint64 len;
		const guint8 *s = plist_object(b, n, big_endian(a + i * ref, ref), &kind, &len);
		GString *u = g_string_new(NULL);
		if (s && kind == 5)
			g_string_append_len(u, (const char *)s, len);
		else if (s && kind == 6) {
			char *t = g_convert((const char *)s, len * 2, "UTF-8", "UTF-16BE", NULL, NULL, NULL);
			g_string_append(u, t ? t : "");
			g_free(t);
		}
		char *name = g_string_free(u, FALSE);
		name[strcspn(name, "\n")] = 0;
		g_strdelimit(name, ",", ' ');           /* (a comma ends a tag, in ours) */
		g_strstrip(name);
		if (!*name || !g_utf8_validate(name, -1, NULL)) {
			g_free(name);
			g_ptr_array_unref(out);
			return NULL;
		}
		int k = tag_index(name);
		if (k >= 0) {
			g_free(name);
			name = g_strdup(tag_names[k]);
		}
		g_ptr_array_add(out, name);
	}
	*bad = FALSE;
	return out;
}

/* The tags of the file at PATH, as Files keeps them. */
static char **own_tags(const char *path)
{
	char v[4096];
	ssize_t n = lgetxattr(path, "user.xdg.tags", v, sizeof v - 1);
	if (n < 0 && errno == ERANGE)
		return NULL;                    /* (more than anyone has: left alone) */
	v[MAX(n, 0)] = 0;
	return g_strsplit(v, ",", -1);
}

static gboolean has_tag(char **tags, const char *name)
{
	for (; tags && *tags; tags++)
		if (!strcmp(g_strstrip(*tags), name))
			return TRUE;
	return FALSE;
}

/* A Mac's tags on SRC become ours on its copy, DST (where the disk can keep them). */
static void carry_mac_tags(GFile *src, GFile *dst)
{
	const char *p = disk_path(src), *q = disk_path(dst);
	gboolean bad;
	GPtrArray *tags = p && q ? mac_tags(p, &bad) : NULL;
	if (!tags)
		return;
	char **have = own_tags(q);
	if (!have) {
		g_ptr_array_unref(tags);
		return;
	}
	GString *all = g_string_new(NULL);
	for (char **t = have; *t; t++)
		if (*g_strstrip(*t))
			g_string_append_printf(all, "%s%s", all->len ? "," : "", *t);
	gsize before = all->len;
	for (guint i = 0; i < tags->len; i++)
		if (!has_tag(have, tags->pdata[i]))
			g_string_append_printf(all, "%s%s", all->len ? "," : "", (char *)tags->pdata[i]);
	struct stat st;
	/* (If they can't be set, details_kept sees that they aren't there.) */
	if (all->len > before && lsetxattr(q, "user.xdg.tags", all->str, all->len, 0) != 0 && errno == EACCES &&
	    !lstat(q, &st) && !S_ISLNK(st.st_mode) && !chmod(q, (st.st_mode & 07777) | S_IWUSR)) {
		/* (a copy of a file that's read-only is, too) */
		if (lsetxattr(q, "user.xdg.tags", all->str, all->len, 0) != 0)
			g_debug("no tags on %s: %s", q, g_strerror(errno));
		if (chmod(q, st.st_mode & 07777) != 0)
			g_debug("%s stays writable: %s", q, g_strerror(errno));
	}
	g_string_free(all, TRUE);
	g_strfreev(have);
	g_ptr_array_unref(tags);
}

/* The attribute NAME of the file at PATH, A, is B's too (or needn't be). */
static gboolean attr_kept(const char *path, GFile *b, const char *name, gboolean dir)
{
	gboolean finder = !strcmp(name, "osx.com.apple.FinderInfo");
	if (!g_str_has_prefix(name, "user.") && !g_str_has_prefix(name, "osx."))
		return TRUE;                    /* (security., system., trusted.: this Mac's own) */
	if (attr_trivial(name, "", 0))
		return TRUE;
	const char *bp = disk_path(b);
	if (!strcmp(name, MAC_TAGS)) {
		gboolean bad;
		GPtrArray *tags = mac_tags(path, &bad);
		char **have = bp ? own_tags(bp) : g_new0(char *, 1);
		for (guint i = 0; tags && i < tags->len; i++)
			bad |= !has_tag(have, tags->pdata[i]);
		g_strfreev(have);
		g_clear_pointer(&tags, g_ptr_array_unref);
		if (!bad)
			return TRUE;            /* (else: as it is, on a disk of the same kind?) */
	}
	ssize_t n = lgetxattr(path, name, NULL, 0);
	if (n < 0)
		return errno == ENODATA;        /* (gone since; or it can't be read, so can't have been copied) */
	char *v = g_malloc(n + 1), *w = g_malloc(n + 1);
	gboolean kept = FALSE;
	if (lgetxattr(path, name, v, n) != n)
		;
	else if ((finder && !finder_matters((guint8 *)v, n, dir)) || attr_trivial(name, v, n))
		kept = TRUE;
	else if (bp && lgetxattr(bp, name, w, n) == n && lgetxattr(bp, name, NULL, 0) == n && !memcmp(v, w, n))
		kept = TRUE;
	else if (finder && n >= 10)
		kept = in_companion(b, dir ? NULL : (guint8 *)v, dir ? NULL : (guint8 *)v + 4, (guint8 *)v + 8);
	g_free(v);
	g_free(w);
	return kept;
}

/* The file at PATH is on a Mac OS Standard or Extended disk (HFS, HFS+). Linux shows
 * nothing there of a file's resource fork, not even whether it has one, and for old
 * programs and fonts that is where everything is. (Nor of a file a newer Mac compressed:
 * it looks empty.) So no copy from such a disk can be known to be whole. */
static gboolean part_unseen(const char *path)
{
	struct stat st;
	struct statfs fs;
	return !lstat(path, &st) && S_ISREG(st.st_mode) && !statfs(path, &fs) && (fs.f_type == 0x4244 || fs.f_type == 0x482b);
}

/* ---- Copies off a Mac's disk ----
 *
 * A copy lacks what can't be seen just as a move does, and whoever erases the old disk
 * next loses it. So it is said, once for each disk: mac-disks in the settings folder has
 * a line "told ID" for each, and "made ID" for those Disk Utility formatted here. */

static char *mac_disks_file(void)
{
	return g_build_filename(g_get_user_config_dir(), "g4linux", "mac-disks", NULL);
}

/* What the disk of the file at PATH is known by: its UUID, else its size (a CD's has none).
 * *ROOT: the folder it is mounted on. */
static char *mac_disk_id(const char *path, char **root)
{
	struct stat st, up;
	*root = realpath(path, NULL);
	if (!*root || stat(*root, &st)) {
		g_clear_pointer(root, free);
		return NULL;
	}
	for (;;) {
		char *dir = g_path_get_dirname(*root);
		gboolean top = !strcmp(dir, *root) || stat(dir, &up) || up.st_dev != st.st_dev;
		if (!top) {
			free(*root);
			*root = strdup(dir);
		}
		g_free(dir);
		if (top)
			break;
	}
	char *id = NULL;
	const char *by = "/dev/disk/by-uuid", *n;
	GDir *d = g_dir_open(by, 0, NULL);
	while (d && !id && (n = g_dir_read_name(d))) {
		char *link = g_build_filename(by, n, NULL);
		if (!stat(link, &up) && S_ISBLK(up.st_mode) && up.st_rdev == st.st_dev)
			id = g_strdup(n);
		g_free(link);
	}
	if (d)
		g_dir_close(d);
	struct statfs fs;
	if (!id && !statfs(*root, &fs))
		id = g_strdup_printf("size-%" G_GUINT64_FORMAT, (guint64)fs.f_blocks * (guint64)fs.f_bsize);
	return id;
}

static gboolean mac_disk_listed(const char *what, const char *id)
{
	char *file = mac_disks_file(), *all = NULL, *line = g_strconcat(what, " ", id, NULL);
	gboolean yes = FALSE;
	if (g_file_get_contents(file, &all, NULL, NULL)) {
		char **lines = g_strsplit(all, "\n", -1);
		yes = g_strv_contains((const char *const *)lines, line);
		g_strfreev(lines);
	}
	g_free(all);
	g_free(line);
	g_free(file);
	return yes;
}

/* No old program or font is on it: G4 Linux's own disc, or a disk formatted here that no
 * Mac has had since (a Mac leaves one of these folders on each disk it can write to). */
static gboolean mac_disk_ours(const char *root, const char *id)
{
	static const char *const mac[] = {".fseventsd", ".Spotlight-V100", ".Trashes", ".DS_Store", "Desktop DB", "TheVolumeSettingsFolder"};   /* no-tr */
	char *p = g_build_filename(root, "g4linux", "root.sfs", NULL);
	gboolean ours = !access(p, F_OK);
	g_free(p);
	if (ours || !mac_disk_listed("made", id))
		return ours;
	ours = TRUE;
	for (guint i = 0; ours && i < G_N_ELEMENTS(mac); i++) {
		p = g_build_filename(root, mac[i], NULL);
		ours = access(p, F_OK) != 0;
		g_free(p);
	}
	return ours;
}

/* SRC has been copied to DST: if that was off a Mac disk, for mac_note at the end. */
static void mac_copied(Job *j, GFile *src, GFile *dst)
{
	const char *p = disk_path(src);
	if (j->mac_id || j->kind != OP_COPY || !p || !part_unseen(p))
		return;
	GFile *to = g_file_get_parent(dst);
	if (to && dev_of(to) != dev_of(src)) {
		char *root = NULL;
		j->mac_id = mac_disk_id(p, &root);
		if (j->mac_id && !mac_disk_ours(root, j->mac_id) && !mac_disk_listed("told", j->mac_id)) {
			j->mac_name = item_name(src);
			j->mac_disk = file_display_name(j->dest ? j->dest : to);
		}
		free(root);
	}
	g_clear_object(&to);
}

static void mac_note(Job *j)
{
	if (!j->mac_name)
		return;
	char *n = g_strdup_printf(_("“%s” was copied to “%s”, but G4 Linux can’t see whether it has a hidden part (a resource fork), which old Mac "
				  "programs and fonts need. Keep the original disk until you’ve checked them."), j->mac_name, j->mac_disk);
	add_note(j, n);
	g_free(n);
	char *file = mac_disks_file(), *dir = g_path_get_dirname(file);
	g_mkdir_with_parents(dir, 0700);
	FILE *f = fopen(file, "ae");
	if (f) {
		fprintf(f, "told %s\n", j->mac_id);
		fclose(f);
	}
	g_free(dir);
	g_free(file);
}

/* B, the copy of A, has everything A has besides what is in it: for a folder, all through.
 * *UNSEEN: it may lack a part of A that can't be seen. */
static gboolean details_kept(GFile *a, GFile *b, gboolean *unseen)
{
	const char *p = disk_path(a);
	if (!p)
		return TRUE;                    /* (on a server: none that could be asked for) */
	if (part_unseen(p)) {
		*unseen = TRUE;
		return FALSE;
	}
	gboolean dir = is_dir(a), kept = TRUE;
	ssize_t n = llistxattr(p, NULL, 0);
	if (n < 0)
		kept = errno == ENOTSUP;
	else if (n > 0) {
		char *names = g_malloc(n + 1);
		n = llistxattr(p, names, n);
		kept = n >= 0;                  /* (longer than a moment ago: being changed) */
		names[MAX(n, 0)] = 0;
		for (char *k = names; kept && k < names + n; k += strlen(k) + 1)
			kept = attr_kept(p, b, k, dir);
		g_free(names);
	}
	if (!kept || !dir)
		return kept;
	GPtrArray *kids = children_of(a, NULL, NULL);
	kept = kids != NULL;
	for (guint i = 0; kept && i < kids->len; i++) {
		GFile *t = twin_of(kids->pdata[i], b);
		kept = details_kept(kids->pdata[i], t, unseen);
		g_object_unref(t);
	}
	g_clear_pointer(&kids, g_ptr_array_unref);
	return kept;
}

/* ---- Disks mounted inside folders ---- */

static char **mounts_now(void)
{
	GPtrArray *a = g_ptr_array_new();
	char *all = NULL;
	if (g_file_get_contents("/proc/self/mountinfo", &all, NULL, NULL)) {
		char **lines = g_strsplit(all, "\n", -1);
		for (int i = 0; lines[i]; i++) {
			char **f = g_strsplit(lines[i], " ", 6);
			if (g_strv_length(f) == 6)
				g_ptr_array_add(a, g_strcompress(f[4]));        /* (a space is \040) */
			g_strfreev(f);
		}
		g_strfreev(lines);
		g_free(all);
	}
	g_ptr_array_add(a, NULL);
	return (char **)g_ptr_array_free(a, FALSE);
}

/* F's path with no links in the folders above it, as mounts are listed. */
static char *true_path(GFile *f)
{
	const char *p = disk_path(f);
	char *dir = p ? g_path_get_dirname(p) : NULL, *b = p ? g_path_get_basename(p) : NULL;
	char *real = dir ? realpath(dir, NULL) : NULL, *r = real ? g_build_filename(real, b, NULL) : NULL;
	free(real);
	g_free(dir);
	g_free(b);
	return r;
}

/* F is where a disk is mounted (AT), or there is one somewhere in it: its path, or NULL. */
static const char *mount_in(Job *j, GFile *f, gboolean at)
{
	char *p = true_path(f);
	const char *found = NULL;
	for (int i = 0; p && j->mounts && j->mounts[i] && !found; i++) {
		const char *m = j->mounts[i];
		if (at ? !strcmp(m, p) : g_str_has_prefix(m, p) && m[strlen(p)] == '/')
			found = m;
	}
	g_free(p);
	return found;
}

/* The folder A holds F, at any depth, by whatever path. */
static gboolean holds(GFile *a, GFile *f)
{
	struct stat want, st;
	const char *ap = disk_path(a);
	char *p = true_path(f);
	gboolean yes = g_file_equal(a, f) || g_file_has_prefix(f, a);
	if (!yes && ap && p && !stat(ap, &want))
		while (!yes && strcmp(p, "/")) {
			char *up = g_path_get_dirname(p);
			g_free(p);
			p = up;
			yes = !stat(p, &st) && st.st_ino == want.st_ino && st.st_dev == want.st_dev;
		}
	g_free(p);
	return yes;
}

/* DIR is the folder SRC, or somewhere in it, whatever way each is reached: a link to a
 * folder inside SRC is inside SRC. (SRC itself a link: a link is all that is copied.) */
static gboolean into_itself(GFile *src, GFile *dir)
{
	if (g_file_equal(src, dir) || g_file_has_prefix(dir, src))
		return TRUE;
	struct stat want, st;
	const char *sp = disk_path(src), *dp = disk_path(dir);
	if (!sp || !dp || lstat(sp, &want) || !S_ISDIR(want.st_mode))
		return FALSE;
	char *real = realpath(dp, NULL), *p = real ? g_strdup(real) : NULL;
	free(real);
	gboolean yes = FALSE;
	while (p && !yes) {
		yes = !stat(p, &st) && st.st_ino == want.st_ino && st.st_dev == want.st_dev;
		if (!strcmp(p, "/"))
			break;
		char *up = g_path_get_dirname(p);
		g_free(p);
		p = up;
	}
	g_free(p);
	return yes;
}

/* A and B are one folder, whatever way each is reached. */
static gboolean same_dir(GFile *a, GFile *b)
{
	struct stat x, y;
	const char *p = disk_path(a), *q = disk_path(b);
	return g_file_equal(a, b) || (p && q && !stat(p, &x) && !stat(q, &y) && x.st_ino == y.st_ino && x.st_dev == y.st_dev);
}

/* A and B are one item, reached two ways: not two copies, nor two hard links to a file
 * (one of those can go and the other still has it). */
static gboolean same_item(GFile *a, GFile *b)
{
	struct stat x, y;
	const char *p = disk_path(a), *q = disk_path(b);
	if (g_file_equal(a, b))
		return TRUE;
	if (!p || !q || lstat(p, &x) || lstat(q, &y) || x.st_ino != y.st_ino || x.st_dev != y.st_dev)
		return FALSE;
	if (S_ISDIR(x.st_mode) || x.st_nlink < 2)
		return TRUE;
	GFile *da = g_file_get_parent(a), *db = g_file_get_parent(b);
	char *na = g_file_get_basename(a), *nb = g_file_get_basename(b);
	gboolean same = da && db && same_dir(da, db) && !strcmp(na, nb);
	g_clear_object(&da);
	g_clear_object(&db);
	g_free(na);
	g_free(nb);
	return same;
}

/* What was copied of B to A, on a server, when the job is stopped: only what is the same in
 * both, and only folders left empty by that. */
static void remove_copy(GFile *a, GFile *b)
{
	if (is_dir(a) && is_dir(b)) {
		GPtrArray *kids = children_of(a, NULL, NULL);
		for (guint i = 0; kids && i < kids->len; i++) {
			GFile *t = twin_of(kids->pdata[i], b);
			remove_copy(kids->pdata[i], t);
			g_object_unref(t);
		}
		g_clear_pointer(&kids, g_ptr_array_unref);
	} else if (!same_file(a, b))
		return;
	remove_file(a, NULL, NULL);
}

/* One file. If it can't be copied whole, no part of it is left at DST. */
static gboolean copy_file(Job *j, GFile *src, GFile *dst, goffset size, GFileCopyFlags fl, GError **err)
{
	if (j->dest_fat && size > 0xffffffffLL) {
		g_set_error_literal(err, G_IO_ERROR, G_IO_ERROR_FAILED,
				    _("it is bigger than 4 GB, the most a file can be on that disk (its format is FAT). "
				    "Erased as exFAT in Disk Utility, the disk can hold it."));
		return FALSE;
	}
	GFileType there = g_file_query_file_type(dst, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL);
	GError *e = NULL;
	seen_note(j, src);
	gboolean ok = g_file_copy(src, dst, fl | G_FILE_COPY_NOFOLLOW_SYMLINKS | G_FILE_COPY_ALL_METADATA, j->cancel, progress_cb, j, &e);
	if (!ok && there == G_FILE_TYPE_UNKNOWN && !g_error_matches(e, G_IO_ERROR, G_IO_ERROR_EXISTS))
		remove_file(dst, NULL, NULL);         /* (the part of it written here) */
	if (ok) {
		carry_mac_tags(src, dst);
		mac_copied(j, src, dst);
	}
	g_mutex_lock(&j->lock);
	j->file_base += size;
	j->done_bytes = j->file_base;
	j->done_items++;
	g_mutex_unlock(&j->lock);
	if (e)
		g_propagate_error(err, e);
	return ok;
}

/* Copy src to dst (which must not exist): a file with copy_file, a folder by making it
 * and copying what is in it. Something in a folder that can't be copied is named, counted
 * in j->n_errors, and the rest goes on; FALSE with ERR only when nothing was put at dst, or
 * nothing more can be (is_fatal). */
static gboolean copy_tree(Job *j, GFile *src, GFile *dst, GError **err)
{
	if (g_cancellable_set_error_if_cancelled(j->cancel, err))
		return FALSE;
	GFileInfo *info = g_file_query_info(src, "standard::type,standard::size", G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, j->cancel, err);
	if (!info)
		return FALSE;
	GFileType type = g_file_info_get_file_type(info);
	goffset size = g_file_info_get_size(info);
	g_object_unref(info);
	if (type == G_FILE_TYPE_SPECIAL) {      /* (to a server, gvfs would read a pipe, and wait for ever) */
		g_set_error_literal(err, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED, _("it is a pipe or a socket, which only the program that made it can use."));
		return FALSE;
	}
	if (type != G_FILE_TYPE_DIRECTORY)
		return copy_file(j, src, dst, size, 0, err);
	/* The folder this very copy is being made in, met by a way that couldn't be seen
	 * beforehand (a folder of it mounted elsewhere): not part of what is copied. */
	struct stat st;
	const char *sp = disk_path(src);
	if (j->stage_ino && sp && !lstat(sp, &st) && st.st_ino == j->stage_ino && st.st_dev == j->stage_dev)
		return TRUE;
	char *b = j->stage_name ? g_file_get_basename(src) : NULL;
	gboolean own = b && !strcmp(b, j->stage_name);
	g_free(b);
	if (own)
		return TRUE;
	if (!g_file_make_directory(dst, j->cancel, err))
		return FALSE;
	GPtrArray *kids = g_ptr_array_new_with_free_func(g_object_unref);
	GError *cut = NULL;
	if (!read_names(src, kids, j->cancel, &cut)) {
		if (!kids->len || is_fatal(cut)) {
			g_propagate_error(err, cut);
			g_ptr_array_unref(kids);
			remove_file(dst, NULL, NULL);
			return FALSE;
		}
		char *name = item_name(src);    /* (what can be read of it is copied) */
		item_error(j, name, NOT_ALL_READ, cut);
		g_free(name);
		g_error_free(cut);
	}
	gboolean ok = TRUE;
	for (guint i = 0; ok && i < kids->len; i++) {
		char *n = g_file_get_basename(kids->pdata[i]);
		GFile *cd = g_file_get_child(dst, n);
		GError *e = NULL;
		if (!copy_tree(j, kids->pdata[i], cd, &e)) {
			if (is_fatal(e)) {
				g_propagate_error(err, e);
				ok = FALSE;
			} else {
				char *name = item_name(kids->pdata[i]);
				item_error(j, name, NOT_COPIED, e);
				g_free(name);
				g_error_free(e);
			}
		}
		g_object_unref(cd);
		g_free(n);
	}
	g_ptr_array_unref(kids);
	/* The folder's dates and permissions last, so a read-only one is filled first. */
	if (ok) {
		g_file_copy_attributes(src, dst, G_FILE_COPY_NOFOLLOW_SYMLINKS | G_FILE_COPY_ALL_METADATA, j->cancel, NULL);
		carry_mac_tags(src, dst);
	}
	g_mutex_lock(&j->lock);
	j->done_items++;
	g_mutex_unlock(&j->lock);
	return ok;
}

static gboolean is_regular(GFile *f)
{
	return g_file_query_file_type(f, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL) == G_FILE_TYPE_REGULAR;
}

/* The folder DIR, to flush its disk by (flush_disk). Opened before anything is written, for
 * syncfs tells of the errors in writing since then, even one another program was told of. */
static int disk_open(GFile *dir)
{
	const char *path = dir ? disk_path(dir) : NULL;
	return path ? open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC) : -1;
}

/* What was written to the disk is really on it: before the originals of a move go, and
 * before a copy to a stick is called done (it may be pulled out). DIR is on it, FD is
 * from disk_open. */
static gboolean flush_disk(Job *j, GFile *dir, int fd)
{
	if (!disk_path(dir))
		return TRUE;            /* (a server: GIO waited for each file's close) */
	if (fd < 0)
		return FALSE;
	g_mutex_lock(&j->lock);
	j->flushing = TRUE;
	g_mutex_unlock(&j->lock);
	gboolean ok = syncfs(fd) == 0;
	if (ops_test_mode && g_getenv("G4_FILES_TEST_FLUSHES"))
		g_printerr("flushed\n");
	g_mutex_lock(&j->lock);
	j->flushing = FALSE;
	g_mutex_unlock(&j->lock);
	return ok;
}

/* A disk written to by a move, opened before the first write to it (see disk_open). */
typedef struct {
	guint64 dev;
	int fd;
	GFile *dir;
	gboolean ok;
} DiskFd;

static void disk_note(Job *j, GFile *dir)
{
	DiskFd d = {.dev = dev_of(dir)};
	if (!j->disks)
		j->disks = g_array_new(FALSE, TRUE, sizeof(DiskFd));
	for (guint i = 0; i < j->disks->len; i++) {
		DiskFd *o = &g_array_index(j->disks, DiskFd, i);
		if (o->dev == d.dev && (d.dev || g_file_equal(o->dir, dir)))
			return;
	}
	d.fd = disk_open(dir);
	d.dir = g_object_ref(dir);
	g_array_append_val(j->disks, d);
}

/* ---- Copies are made out of sight, and appear whole ----
 *
 * An item is copied into a folder of its own beside where it goes, ".g4-copying-XXXXXX",
 * then renamed into place: whatever happens half way (a crash, a flat battery, a stick
 * pulled out), nothing half copied has the item's name. The folder is locked while in use;
 * one that isn't is what a crash left, and is cleared by the next copy to the same place. */
#define STAGE ".g4-copying-"

/* A read-only folder can't be emptied, or moved to another. */
static void open_up(GFile *dir)
{
	const char *p = disk_path(dir);
	if (p)
		chmod(p, 0700);
	else
		g_file_set_attribute_uint32(dir, G_FILE_ATTRIBUTE_UNIX_MODE, 0700, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
}

static void discard(GFile *f)
{
	if (is_dir(f)) {
		open_up(f);
		GPtrArray *kids = children_of(f, NULL, NULL);
		for (guint i = 0; kids && i < kids->len; i++)
			discard(kids->pdata[i]);
		g_clear_pointer(&kids, g_ptr_array_unref);
	}
	remove_file(f, NULL, NULL);
}

static void sweep(Job *j, GFile *dir)
{
	const char *path = disk_path(dir);
	struct statfs fs;
	if (!path || (j->swept && g_file_equal(j->swept, dir)))
		return;
	g_set_object(&j->swept, dir);
	/* (On a server mounted as a disk, by SMB or a FUSE such as sshfs, another computer's lock
	 * may not be seen either: what a crash left there stays.) */
	if (statfs(path, &fs) || (guint32)fs.f_type == 0xff534d42 || (guint32)fs.f_type == 0xfe534d42 || (guint32)fs.f_type == 0x65735546)
		return;
	GDir *d = g_dir_open(path, 0, NULL);
	const char *n;
	while (d && (n = g_dir_read_name(d))) {
		if (!g_str_has_prefix(n, STAGE) || strlen(n) != strlen(STAGE) + 6)
			continue;
		char *p = g_build_filename(path, n, NULL);
		int fd = open(p, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
		struct stat st;
		if (fd >= 0 && !fstat(fd, &st) && st.st_uid == getuid() && !flock(fd, LOCK_EX | LOCK_NB)) {
			GFile *f = g_file_new_for_path(p);
			discard(f);
			g_object_unref(f);
		}
		if (fd >= 0)
			close(fd);
		g_free(p);
	}
	if (d)
		g_dir_close(d);
}

/* What crashes left in DIR, on a server. No lock tells whether another computer is still at
 * work there, so only what is a week older than MINE, just made: by the server's clock. */
static void server_sweep(Job *j, GFile *dir, GFile *mine)
{
	guint64 now = modified_at(mine);
	if (!now || (j->swept && g_file_equal(j->swept, dir)))
		return;
	g_set_object(&j->swept, dir);
	GPtrArray *kids = children_of(dir, j->cancel, NULL);
	for (guint i = 0; kids && i < kids->len; i++) {
		char *n = g_file_get_basename(kids->pdata[i]);
		guint64 t = g_str_has_prefix(n, STAGE) && strlen(n) == strlen(STAGE) + 6 ? modified_at(kids->pdata[i]) : 0;
		if (t && t + 7 * 24 * 3600 < now)
			discard(kids->pdata[i]);
		g_free(n);
	}
	g_clear_pointer(&kids, g_ptr_array_unref);
}

/* A folder of our own in DIR, on a server; NULL if it can't be made (ERR), or if the server
 * can't rename (no ERR: tried on the empty folder, before anything is copied into it). */
static GFile *server_stage(Job *j, GFile *dir, GError **err)
{
	GFile *made = NULL;
	for (int i = 0; i < 2 && j->renames >= 0; i++) {
		char *n = g_strdup_printf(STAGE "%06x", g_random_int() & 0xffffff);
		GFile *f = g_file_get_child(dir, n);
		g_free(n);
		if (!made) {
			if (!g_file_make_directory(f, j->cancel, err)) {
				g_object_unref(f);
				return NULL;
			}
			made = f;
			if (j->renames > 0)
				break;
			continue;
		}
		if (g_file_move(made, f, G_FILE_COPY_NO_FALLBACK_FOR_MOVE, j->cancel, NULL, NULL, NULL)) {
			j->renames = 1;
			g_object_unref(made);
			made = f;
		} else {
			j->renames = -1;
			remove_file(made, NULL, NULL);
			g_clear_object(&made);
			g_object_unref(f);
		}
	}
	return made;
}

/* copy_whole, onto a server: out of sight and renamed, as on a disk, where it can rename. */
static gboolean server_copy(Job *j, GFile *src, GFile *dst, GFile *dir, gboolean overwrite, GError **err)
{
	GError *e = NULL;
	gboolean ok, folder = is_dir(src);
	GFile *stage = server_stage(j, dir, &e);
	if (e)
		ok = FALSE;
	else if (stage) {
		server_sweep(j, dir, stage);
		GFile *part = twin_of(dst, stage);
		j->stage_name = g_file_get_basename(stage);
		ok = copy_tree(j, src, part, &e);
		g_clear_pointer(&j->stage_name, g_free);
		if (ok) {
			test_kill("copied");
			if (folder)
				open_up(part);
			ok = g_file_move(part, dst, G_FILE_COPY_NOFOLLOW_SYMLINKS | G_FILE_COPY_NO_FALLBACK_FOR_MOVE | (overwrite ? G_FILE_COPY_OVERWRITE : 0),
					 j->cancel, NULL, NULL, &e);
			if (ok && folder)
				g_file_copy_attributes(src, dst, G_FILE_COPY_NOFOLLOW_SYMLINKS | G_FILE_COPY_ALL_METADATA, NULL, NULL);
		}
		discard(stage);
		g_object_unref(part);
		g_object_unref(stage);
	} else {
		if (folder)
			ok = copy_tree(j, src, dst, &e);
		else {
			GFileInfo *i = g_file_query_info(src, "standard::size", G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
			ok = copy_file(j, src, dst, i ? g_file_info_get_size(i) : 0, overwrite ? G_FILE_COPY_OVERWRITE : 0, &e);
			g_clear_object(&i);
		}
		if (!ok && folder && is_fatal(e))
			remove_copy(dst, src);
	}
	if (e)
		g_propagate_error(err, e);
	return ok;
}

/* SRC to DST, which isn't there (or, to OVERWRITE, is a file): all of it, or ERR. */
static gboolean copy_whole(Job *j, GFile *src, GFile *dst, gboolean overwrite, GError **err)
{
	GFile *dir = g_file_get_parent(dst);
	const char *path = dir ? disk_path(dir) : NULL;
	if (!path) {
		gboolean ok = dir && server_copy(j, src, dst, dir, overwrite, err);
		g_clear_object(&dir);
		return ok;
	}
	sweep(j, dir);
	char *tmp = g_build_filename(path, STAGE "XXXXXX", NULL);
	if (!g_mkdtemp(tmp)) {
		int e = errno;
		g_set_error_literal(err, G_IO_ERROR, g_io_error_from_errno(e), g_strerror(e));
		g_free(tmp);
		g_object_unref(dir);
		return FALSE;
	}
	int lock = open(tmp, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (lock >= 0)
		flock(lock, LOCK_EX | LOCK_NB);
	struct stat sst;
	if (!lstat(tmp, &sst)) {
		j->stage_dev = sst.st_dev;
		j->stage_ino = sst.st_ino;
	}
	GFile *stage = g_file_new_for_path(tmp), *part = twin_of(dst, stage);
	gboolean ok = copy_tree(j, src, part, err), folder = ok && is_dir(part);
	if (ok) {
		test_kill("copied");
		const char *from = disk_path(part), *to = disk_path(dst);
		if (folder)
			chmod(from, 0700);      /* (a read-only folder can't be moved to another) */
		int e = 0;
		if (overwrite ? rename(from, to) : renameat2(AT_FDCWD, from, AT_FDCWD, to, RENAME_NOREPLACE)) {
			e = errno;
			struct stat st;
			if (!overwrite && (e == EINVAL || e == ENOSYS))         /* (a disk that can't promise that) */
				e = !lstat(to, &st) ? EEXIST : rename(from, to) ? errno : 0;
		}
		if (e) {
			ok = FALSE;
			g_set_error_literal(err, G_IO_ERROR, g_io_error_from_errno(e), g_strerror(e));
		} else if (folder)
			g_file_copy_attributes(src, dst, G_FILE_COPY_NOFOLLOW_SYMLINKS | G_FILE_COPY_ALL_METADATA, NULL, NULL);
	}
	discard(stage);
	j->stage_ino = 0;
	if (lock >= 0)
		close(lock);
	g_object_unref(part);
	g_object_unref(stage);
	g_object_unref(dir);
	g_free(tmp);
	return ok;
}

/* ---- What to do to undo it: steps, each with an opposite (undo.c keeps them) ---- */

static guint64 file_ino(GFile *f)
{
	struct stat st;
	const char *p = disk_path(f);
	return p && !lstat(p, &st) ? (guint64)st.st_ino : 0;
}

Which which_item(GFile *f)
{
	Which w = {0};
	struct statx x;
	const char *p = disk_path(f);
	if (p) {
		if (statx(AT_FDCWD, p, AT_SYMLINK_NOFOLLOW, STATX_BASIC_STATS | STATX_BTIME, &x))
			return w;
		w.known = TRUE;
		w.ino = no_inodes(p) ? 0 : x.stx_ino;
		if (x.stx_mask & STATX_BTIME) {
			w.born_sec = x.stx_btime.tv_sec;
			w.born_nsec = x.stx_btime.tv_nsec;
		}
		w.sized = !w.ino && !(x.stx_mask & STATX_BTIME);
		w.size = S_ISDIR(x.stx_mode) ? 0 : (gint64)x.stx_size;
		w.changed = S_ISDIR(x.stx_mode) ? 0 : x.stx_mtime.tv_sec;
	} else if (!g_main_context_is_owner(NULL)) {    /* (a server is never waited for by the windows) */
		GFileInfo *i = g_file_query_info(f, "standard::type,standard::size,time::modified", G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
		if (i) {
			gboolean dir = g_file_info_get_file_type(i) == G_FILE_TYPE_DIRECTORY;
			w.known = w.sized = TRUE;
			w.size = dir ? 0 : g_file_info_get_size(i);
			w.changed = dir ? 0 : (gint64)g_file_info_get_attribute_uint64(i, G_FILE_ATTRIBUTE_TIME_MODIFIED);
			g_object_unref(i);
		}
	}
	return w;
}

/* What is at F is W still (its contents may have been changed: it is the same item). */
gboolean still_item(GFile *f, const Which *w)
{
	if (!w->known)
		return TRUE;
	Which n = which_item(f);
	return n.known && n.ino == w->ino && n.born_sec == w->born_sec && n.born_nsec == w->born_nsec &&
	       (!w->sized || (n.size == w->size && n.changed == w->changed));
}

/* ---- What a question about deleting was about ---- */

/* An item as it was when the question came up. By the answer another may be at its place: a disk of the same name was
 * put in, or in the Trash it was put back, and another of its name thrown away. */
typedef struct {
	Which which;
	guint64 dev;
	char *trashed;          /* in the Trash: when it went there, and from where */
} Asked;

static void asked_free(gpointer p)
{
	g_free(((Asked *)p)->trashed);
	g_free(p);
}

static GHashTable *asked_table(void) { return g_hash_table_new_full(g_file_hash, (GEqualFunc)g_file_equal, g_object_unref, asked_free); }

/* What is in the Trash now. SHOWN: how many of them its window shows ("._" companions are part of theirs). */
static GHashTable *trash_now(GCancellable *cancel, guint *shown, GError **err)
{
	GHashTable *t = asked_table();
	GFile *trash = g_file_new_for_uri("trash:///"), *child;
	GFileEnumerator *en = g_file_enumerate_children(trash, "standard::name,standard::display-name,trash::deletion-date,trash::orig-path",
							G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, cancel, err);
	GFileInfo *i;
	while (en && g_file_enumerator_iterate(en, &i, &child, cancel, err) && i)
		if (g_file_has_parent(child, trash)) {
			Asked *a = g_new0(Asked, 1);
			char *when = g_file_info_get_attribute_as_string(i, "trash::deletion-date"), *from = g_file_info_get_attribute_as_string(i, "trash::orig-path");
			a->trashed = g_strdup_printf("%s %s", when ? when : "", from ? from : "");
			g_free(when);
			g_free(from);
			if (shown && !name_is_appledouble(g_file_info_get_display_name(i)))
				++*shown;
			g_hash_table_insert(t, g_object_ref(child), a);
		}
	g_clear_object(&en);
	g_object_unref(trash);
	return t;
}

static GHashTable *asked_items(GList *files)
{
	GHashTable *t = asked_table(), *trash = NULL;
	for (GList *l = files; l; l = l->next) {
		Asked *a = g_new0(Asked, 1);
		const char *p = disk_path(l->data);
		struct stat st;
		if (file_is_trash(l->data)) {
			if (!trash)
				trash = trash_now(NULL, NULL, NULL);
			const Asked *is = g_hash_table_lookup(trash, l->data);
			a->trashed = is ? g_strdup(is->trashed) : NULL;
		} else if (p && !lstat(p, &st)) {
			a->dev = st.st_dev;
			a->which = which_item(l->data);
		}
		g_hash_table_replace(t, g_object_ref(l->data), a);
	}
	g_clear_pointer(&trash, g_hash_table_unref);
	return t;
}

/* F isn't what was asked about: something else is at its place. (Nothing there: FALSE, it's said that it couldn't be deleted.) TRASH: what is
 * in the Trash now, read when it's first needed. */
static gboolean another_now(Job *j, GFile *f, GHashTable **trash)
{
	const Asked *a = j->asked ? g_hash_table_lookup(j->asked, f) : NULL;
	struct stat st;
	if (a && a->trashed) {
		if (!*trash)
			*trash = trash_now(j->cancel, NULL, NULL);
		const Asked *is = g_hash_table_lookup(*trash, f);
		return is && strcmp(is->trashed, a->trashed);
	}
	const char *p = a && a->which.known ? disk_path(f) : NULL;     /* (a server's items have no number: by their names, as ever) */
	return p && !lstat(p, &st) && ((guint64)st.st_dev != a->dev || !still_item(f, &a->which));
}

static void job_step(Job *j, StepKind kind, GFile *a, GFile *b, guint64 ino)
{
	j->steps = g_list_prepend(j->steps, step_new(kind, a, b, ino));
}

/* To the Trash, with its companion; its step (to be undone: brought back) noted. */
static gboolean trash_noted(Job *j, GFile *f, GError **err)
{
	/* With a disk mounted in it, emptying the Trash would empty that disk too. */
	const char *m = mount_in(j, f, TRUE);
	if (!m)
		m = mount_in(j, f, FALSE);
	if (m) {
		char *b = g_filename_display_basename(m);
		g_set_error(err, G_IO_ERROR, G_IO_ERROR_FAILED, _("another disk, “%s”, is connected there. Eject it first."), b);
		g_free(b);
		return FALSE;
	}
	guint64 ino = file_ino(f);
	GFile *ad = appledouble_of(f);
	gboolean ok = g_file_trash(f, j->cancel, err);
	if (ok) {
		job_step(j, STEP_RESTORE, f, NULL, ino);
		/* Its companion with it, to come back with it on Put Back. */
		if (ad && !g_file_trash(ad, NULL, NULL)) {
			char *name = item_name(f);
			add_error(j, _("“%s” went to the Trash, but its classic Mac details (its “._” file) couldn’t, and were left where it was."), name);
			g_free(name);
		}
	}
	g_clear_object(&ad);
	return ok;
}

/* FROM, in the Trash, goes back to TO, where INFO says it was, and its companion with it. */
static gboolean bring_back(Job *j, GFile *from, const char *info, GFile *to, GError **err)
{
	if (!g_file_move(from, to, G_FILE_COPY_NOFOLLOW_SYMLINKS | G_FILE_COPY_NO_FALLBACK_FOR_MOVE, NULL, NULL, NULL, err))
		return FALSE;
	g_unlink(info);
	GFile *ad = appledouble_path(to);
	char *ad_info = NULL;
	GFile *from_ad = ad ? trashed_companion(g_file_peek_path(ad), &ad_info) : NULL;
	if (from_ad)
		carry_appledouble(j, from_ad, ad_info, to, TRUE);
	g_clear_object(&from_ad);
	g_clear_object(&ad);
	g_free(ad_info);
	return TRUE;
}

/* What was at DST went to the Trash for Replace (trash_noted's step is the last), and the new
 * one couldn't be put there (a full disk, Stop): it comes back. */
static void unreplace(Job *j, GFile *dst)
{
	Step *s = j->steps ? j->steps->data : NULL;
	char *info = NULL;
	GFile *from = s && s->kind == STEP_RESTORE && g_file_equal(s->a, dst) ? trashed_from(g_file_peek_path(dst), s->ino, &info) : NULL;
	if (from && bring_back(j, from, info, dst, NULL)) {
		GList *l = j->steps;
		j->steps = g_list_remove_link(j->steps, l);
		steps_free(l);
	}
	g_clear_object(&from);
	g_free(info);
}

/* ---- The originals of a move to another disk ----
 *
 * Each is kept until its copy is known to be on that disk. The disk is flushed for many of
 * them at once, not for each: a stick takes a good part of a second over every flush,
 * however little there is to write. */
typedef struct {
	GFile *src, *dst, *dir;         /* dst NULL: a folder merged, to go if it is empty now */
	GFile *ad;
	char *ad_info, *src_info, *name;
	guint64 dev;
	gboolean whole;
} Pending;

static void pending_free(gpointer v)
{
	Pending *p = v;
	g_object_unref(p->src);
	g_clear_object(&p->dst);
	g_clear_object(&p->dir);
	g_clear_object(&p->ad);
	g_free(p->ad_info);
	g_free(p->src_info);
	g_free(p->name);
	g_free(p);
}

static void settle_one(Job *j, Pending *p, int *kept)
{
	if (!p->dst) {
		if (remove_file(p->src, NULL, NULL))          /* (only if nothing is left in it) */
			job_step(j, STEP_MKDIR, p->src, NULL, 0);
		return;
	}
	gboolean flushed = FALSE, native = disk_path(p->dir) != NULL;
	guint64 dev = dev_of(p->dir);
	for (guint i = 0; i < j->disks->len; i++) {
		DiskFd *d = &g_array_index(j->disks, DiskFd, i);
		if (native ? d->dev == dev : g_file_equal(d->dir, p->dir))
			flushed = d->ok;
	}
	gboolean same = p->whole && flushed && twin_whole(j, p->src, p->dst, p->dev);
	gboolean unseen = FALSE, bare = same && !details_kept(p->src, p->dst, &unseen);
	if (bare) {                     /* (said once for them all, by say_bare) */
		if (!j->bare[unseen].n++) {
			j->bare[unseen].name = g_strdup(p->name);
			j->bare[unseen].disk = file_display_name(p->dir);
		}
		same = FALSE;
	}
	gboolean gone = same && remove_twin(j, p->src, p->dst, p->dev);
	if (gone && p->ad) {
		GFile *to = appledouble_path(p->dst);
		if (to && !g_file_equal(p->ad, to) && same_file(p->ad, to) && seen_unchanged(j, p->ad) && remove_file(p->ad, NULL, NULL) && p->ad_info)
			g_unlink(p->ad_info);
		g_clear_object(&to);
	}
	if (!gone && !bare && ++*kept <= 5) {
		char *n = g_strdup_printf(!p->whole ? _("“%s” is still where it was, whole, because not everything in it could be copied.")
					  : !flushed ? _("“%s” is still where it was, because the disk didn’t confirm it has the copy.")
					  : !same ? _("“%s” was copied, but the original is still where it was: it was changed meanwhile, or can’t be removed.")
					  : _("“%s” was copied, but not all of the original could be taken away."), p->name);
		add_note(j, n);
		g_free(n);
	}
	if (gone && p->src_info)
		g_unlink(p->src_info);
	if (gone && !p->src_info)
		job_step(j, STEP_MOVE, p->dst, p->src, 0);
	else if (gone || !same)         /* (else some of it may be only in the copy: Undo mustn't trash that) */
		job_step(j, STEP_TRASH, p->dst, NULL, file_ino(p->dst));
}

static void settle(Job *j)
{
	if (!j->settle || !j->settle->len)
		return;
	int kept = 0;
	for (guint i = 0; j->disks && i < j->disks->len; i++) {
		DiskFd *d = &g_array_index(j->disks, DiskFd, i);
		d->ok = flush_disk(j, d->dir, d->fd);
	}
	test_kill("flushed");
	if (ops_test_mode && g_getenv("G4_FILES_TEST_MEANWHILE") && system(g_getenv("G4_FILES_TEST_MEANWHILE")))
		g_printerr("g4-files --op: G4_FILES_TEST_MEANWHILE failed\n");
	for (guint i = 0; i < j->settle->len; i++)
		settle_one(j, j->settle->pdata[i], &kept);
	if (kept > 5) {
		char *n = g_strdup_printf(_("%d more originals are still where they were."), kept - 5);
		add_note(j, n);
		g_free(n);
	}
	g_ptr_array_set_size(j->settle, 0);
	g_clear_pointer(&j->seen, g_hash_table_unref);
	g_clear_pointer(&j->seen_there, g_hash_table_unref);
}

static void say_bare(Job *j)
{
	static const char *const one[] = {
		N_("“%s” was copied to “%s”, but the original is still where it was, because its tags or Mac details can’t be kept there."),
		N_("“%s” was copied to “%s”, but the original is still on the Mac disk: G4 Linux can’t see whether it has a hidden part "
		"(a resource fork), which old Mac programs and fonts need."),
	}, *const many[] = {
		N_("%d items were copied to “%s”, but the originals are still where they were, because their tags or Mac details can’t be kept there."),
		N_("%d items were copied to “%s”, but the originals are still on the Mac disk: G4 Linux can’t see whether they have a hidden part "
		"(a resource fork), which old Mac programs and fonts need."),
	};
	for (guint i = 0; i < G_N_ELEMENTS(j->bare); i++) {
		if (!j->bare[i].n)
			continue;
		char *n = j->bare[i].n == 1 ? g_strdup_printf(_(one[i]), j->bare[i].name, j->bare[i].disk)
					    : g_strdup_printf(_(many[i]), j->bare[i].n, j->bare[i].disk);
		add_note(j, n);
		g_free(n);
	}
}

static void settle_add(Job *j, Pending *p)
{
	if (!j->settle)
		j->settle = g_ptr_array_new_with_free_func(pending_free);
	g_ptr_array_add(j->settle, p);
	if (j->settle->len >= 1000)     /* (so a crash leaves few in both places, and memory is bounded) */
		settle(j);
}

static gboolean transfer(Job *j, GFile *src, GFile *dst_in, gboolean move);

/* Folder SRC into the folder DST: what is only in SRC goes there, a folder in both is
 * merged in its turn, and each file whose name is taken is asked about. */
static void merge_tree(Job *j, GFile *src, GFile *dst, gboolean move)
{
	GError *err = NULL;
	GPtrArray *kids = g_ptr_array_new_with_free_func(g_object_unref);
	if (!read_names(src, kids, j->cancel, &err)) {
		char *name = item_name(src);
		item_error(j, name, kids->len ? NOT_ALL_READ : move ? NOT_MOVED : NOT_COPIED, err);
		g_free(name);
		g_error_free(err);
		if (!kids->len) {
			g_ptr_array_unref(kids);
			return;
		}
	}
	for (guint i = 0; i < kids->len; i++) {
		GFile *child = kids->pdata[i];
		char *n = g_file_get_basename(child);
		gboolean with_owner = FALSE;
		if (name_is_appledouble(n)) {   /* (it goes with its file) */
			GFile *owner = g_file_get_child(src, n + 2), *there = g_file_get_child(dst, n + 2);
			with_owner = g_file_query_exists(owner, NULL) || (g_file_query_exists(there, NULL) && !g_file_query_exists(child, NULL));
			g_object_unref(owner);
			g_object_unref(there);
		}
		GFile *cd = g_file_get_child(dst, n);
		gboolean go = with_owner || transfer(j, child, cd, move);
		g_object_unref(cd);
		g_free(n);
		if (!go)
			break;
	}
	g_ptr_array_unref(kids);
	if (move) {                     /* the folder itself, after what was in it */
		Pending *p = g_new0(Pending, 1);
		p->src = g_object_ref(src);
		settle_add(j, p);
	}
}

/* A move on one disk (or server). In a merge, which may be thousands, straight to the disk,
 * for the same reason as remove_file. */
static gboolean move_file(Job *j, GFile *src, GFile *dst, GError **err)
{
	const char *a = disk_path(src), *b = disk_path(dst);
	if (j->merging && a && b) {
		if (g_cancellable_set_error_if_cancelled(j->cancel, err))
			return FALSE;
		if (!renameat2(AT_FDCWD, a, AT_FDCWD, b, RENAME_NOREPLACE))
			return TRUE;
	}                               /* (anything amiss: GIO finds what, and says so) */
	return g_file_move(src, dst, G_FILE_COPY_NOFOLLOW_SYMLINKS | G_FILE_COPY_ALL_METADATA | G_FILE_COPY_NO_FALLBACK_FOR_MOVE,
			   j->cancel, progress_cb, j, err);
}

/* A and B, of one name, are one item, though same_item can't tell on a server: their folders
 * are one, reached by a link there or by the server's other address. Then what is made in the
 * one is in the other. (To replace A by itself and take A away would leave neither.) */
static gboolean one_there(Job *j, GFile *a, GFile *b)
{
	GFile *da = g_file_get_parent(a), *db = g_file_get_parent(b);
	gboolean one = FALSE;
	if (da && db && !(disk_path(a) && disk_path(b)) &&
	    !(j->apart[0] && g_file_equal(j->apart[0], da) && g_file_equal(j->apart[1], db))) {
		char *n = g_strdup_printf(STAGE "%06x", g_random_int() & 0xffffff);
		GFile *f = g_file_get_child(db, n);
		if (g_file_make_directory(f, NULL, NULL)) {     /* (else nothing can be put there, nor replaced) */
			GPtrArray *kids = children_of(da, NULL, NULL);
			for (guint i = 0; kids && i < kids->len; i++) {
				char *k = g_file_get_basename(kids->pdata[i]);
				one |= !strcmp(k, n);
				g_free(k);
			}
			if (kids && !one) {
				g_set_object(&j->apart[0], da);
				g_set_object(&j->apart[1], db);
			}
			g_clear_pointer(&kids, g_ptr_array_unref);
			remove_file(f, NULL, NULL);
		}
		g_object_unref(f);
		g_free(n);
	}
	g_clear_object(&da);
	g_clear_object(&db);
	return one;
}

/* One item to dst, asking when the name is taken. Returns FALSE to stop the job. */
static gboolean transfer(Job *j, GFile *src, GFile *dst_in, gboolean move)
{
	GFile *dst = g_object_ref(dst_in), *replaced = NULL;
	gboolean overwrite = FALSE, go = TRUE;
	char *name = item_name(src);
	/* Found first: an item's companion in the Trash is known by where they both came
	 * from, which is forgotten once the item is out. */
	char *ad_info;
	GFile *ad = companion_of_source(src, j->cancel, &ad_info);
	/* Out of the Trash: its file on the disk, and the .trashinfo to remove after. */
	char *src_info = NULL;
	GFile *disk = move ? trash_item_on_disk(src, &src_info) : NULL;
	GFile *const orig_src = src;
	if (disk)
		src = disk;
	/* A move to another disk copies, then removes: never from a disk mounted in the folder. */
	GFile *dst_dir = g_file_get_parent(dst);
	const char *mounted = move ? mount_in(j, src, TRUE) : NULL;
	/* Onto itself, by a link or another mount: Replace would send the only one to the
	 * Trash, and a move would take away what it had just "copied". */
	gboolean itself = same_item(src, dst);
	if (itself)
		add_error(j, _("“%s” is already there: both are the same item."), name);
	else if (mounted)
		add_error(j, _("“%s” is a disk, so it can’t be moved. Copy it instead."), name);
	else if (move && dst_dir && !ops_same_fs(src, dst_dir) && (mounted = mount_in(j, src, FALSE))) {
		char *b = g_filename_display_basename(mounted);
		add_error(j, _("“%s” can’t be moved to another disk, because the disk “%s” is connected inside it. Eject “%s” first."), name, b, b);
		g_free(b);
	}
	for (; !mounted && !itself;) {
		GError *err = NULL;
		gboolean ok, across = FALSE;
		int errors = j->n_errors;
		if (g_file_query_file_type(dst, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL) != G_FILE_TYPE_UNKNOWN && !overwrite) {
			ok = FALSE;
			err = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_EXISTS, "");
		} else {
			ok = FALSE;
			if (move && !overwrite) {
				ok = move_file(j, src, dst, &err);
				across = !ok && (g_error_matches(err, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED) ||
						 g_error_matches(err, G_IO_ERROR, G_IO_ERROR_WOULD_RECURSE));
				if (ok) {
					g_mutex_lock(&j->lock);
					j->done_items++;
					g_mutex_unlock(&j->lock);
				}
			} else
				across = TRUE;
			if (across) {           /* a copy; or a move to another disk, a copy first */
				g_clear_error(&err);
				if (move) {
					if (dst_dir)
						disk_note(j, dst_dir);
					if (!j->seen) {
						j->seen = g_hash_table_new_full(seen_hash, seen_equal, g_free, NULL);
						j->seen_there = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
					}
				}
				/* (the same folder mounted twice is one disk to ops_same_fs, two to rename) */
				if (move && mount_in(j, src, FALSE))
					err = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_FAILED, _("another disk is connected inside it. Eject it first."));
				else
					ok = copy_whole(j, src, dst, overwrite, &err);
			}
		}
		if (ok) {
			g_clear_object(&replaced);
			g_mutex_lock(&j->lock);
			if (!j->merging)
				j->created = g_list_append(j->created, g_object_ref(dst));
			g_mutex_unlock(&j->lock);
			if (across && move) {
				/* The original goes once the copy is known to be on the disk (settle). */
				test_kill("placed");
				if (ad)
					seen_note(j, ad);
				Pending *p = g_new0(Pending, 1);
				p->src = g_object_ref(src);
				p->dst = g_object_ref(dst);
				p->dir = g_object_ref(dst_dir);
				p->dev = dev_of(src);
				p->name = g_strdup(name);
				p->whole = j->n_errors == errors;
				p->ad = ad ? g_object_ref(ad) : NULL;
				p->ad_info = g_strdup(ad_info);
				p->src_info = g_strdup(src_info);
				p->whole &= carry_appledouble(j, ad, NULL, dst, FALSE);
				settle_add(j, p);
				break;
			}
			carry_appledouble(j, ad, ad_info, dst, move);
			if (src_info)
				g_unlink(src_info);
			if (move && !disk)
				job_step(j, STEP_MOVE, dst, src, 0);
			else
				job_step(j, STEP_TRASH, dst, NULL, file_ino(dst));
			break;
		}
		if (is_fatal(err)) {            /* stopped, or the disk is full or gone */
			if (!g_error_matches(err, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
				item_error(j, name, move ? NOT_MOVED : NOT_COPIED, err);
				g_cancellable_cancel(j->cancel);        /* (the rest would fail alike) */
			}
			g_error_free(err);
			go = FALSE;
			break;
		}
		if (g_error_matches(err, G_IO_ERROR, G_IO_ERROR_EXISTS) && !overwrite) {
			g_error_free(err);
			if (one_there(j, src, dst)) {
				add_error(j, _("“%s” is already there: both are the same item."), name);
				break;
			}
			gboolean both = is_dir(src) && is_dir(dst), inside = holds(dst, src);
			Answer a = both && j->merging ? ASK_MERGE : ask(j, orig_src, dst, both, inside);
			if (a == ASK_STOP) {
				g_cancellable_cancel(j->cancel);
				go = FALSE;
				break;
			}
			if (a == ASK_SKIP)
				break;
			if (a == ASK_KEEP) {
				GFile *parent = g_file_get_parent(dst);
				char *dn = item_name(dst);
				GFile *n = unique_child(parent, dn, is_dir(src), FALSE);
				g_free(dn);
				g_object_unref(parent);
				if (!n)
					break;
				g_object_unref(dst);
				dst = n;
				continue;
			}
			if (inside) {
				/* The one there would go to the Trash with this one in it. */
				add_error(j, _("“%s” can’t replace “%s” or be merged with it, because it is inside it. Choose Keep Both, or move it somewhere else first."), name, name);
				break;
			}
			if (a == ASK_MERGE) {
				j->merging++;
				merge_tree(j, src, dst, move);
				j->merging--;
				if (!j->merging)
					j->created = g_list_append(j->created, g_object_ref(dst));
				if (src_info) {
					settle(j);
					if (!g_file_query_exists(src, NULL))
						g_unlink(src_info);
				}
				go = !g_cancellable_is_cancelled(j->cancel);
				break;
			}
			/* Replace: the old one goes to the Trash, where it can be got back. */
			GError *te = NULL;
			if (trash_noted(j, dst, &te)) {
				g_set_object(&replaced, dst);
				continue;
			}
			gboolean no_trash = g_error_matches(te, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED);
			if (no_trash && is_regular(src) && is_regular(dst)) {
				/* This disk keeps no Trash: the person chose Replace, so overwrite the file. */
				g_clear_error(&te);
				overwrite = TRUE;
				continue;
			}
			add_error(j, _("“%s” couldn’t be replaced: %s"), name,
				  no_trash ? _("the disk has no Trash to keep the old one in, so both were left as they were.") : te->message);
			g_clear_error(&te);
			break;
		}
		item_error(j, name, move ? NOT_MOVED : NOT_COPIED, err);
		g_error_free(err);
		break;
	}
	if (replaced)
		unreplace(j, replaced);
	g_clear_object(&replaced);
	g_free(name);
	g_clear_object(&ad);
	g_free(ad_info);
	g_clear_object(&disk);
	g_free(src_info);
	g_clear_object(&dst_dir);
	g_object_unref(dst);
	return go && !g_cancellable_is_cancelled(j->cancel);
}

/* ---- Undo and Redo: a job of steps, whose opposites are the next one's ---- */

static void run_step(Job *j, Step *s)
{
	char *name = item_name(s->a);
	GError *err = NULL;
	if (s->kind != STEP_MOVE)       /* (what it does may need the place of something moved) */
		settle(j);
	if (s->kind == STEP_MKDIR || s->kind == STEP_RMDIR) {
		gboolean make = s->kind == STEP_MKDIR;
		if (make ? g_file_make_directory(s->a, NULL, NULL) : remove_file(s->a, NULL, NULL))
			job_step(j, make ? STEP_RMDIR : STEP_MKDIR, s->a, NULL, 0);
		g_free(name);           /* (not there to make, or not empty: nothing lost either way) */
		return;
	}
	if (s->kind == STEP_TRASH) {
		if (!g_file_query_exists(s->a, NULL))
			add_error(j, _("“%s” isn’t there any more."), name);
		else if (!still_item(s->a, &s->which))
			add_error(j, _("“%s” was left where it is, because it isn’t the same item any more."), name);
		else if (!trash_noted(j, s->a, &err)) {
			item_error(j, name, NOT_TRASHED, err);
			g_error_free(err);
		}
		g_free(name);
		return;
	}
	GFile *from = s->a, *to = s->b;
	char *info = NULL;
	if (s->kind == STEP_RESTORE) {
		to = s->a;
		from = trashed_from(g_file_peek_path(s->a), s->ino, &info);
	}
	GFile *dir = g_file_get_parent(to);
	if (!from || !g_file_query_exists(from, NULL))
		add_error(j, s->kind == STEP_RESTORE ? _("“%s” isn’t in the Trash any more.") : _("“%s” isn’t there any more."), name);
	else if (s->kind == STEP_MOVE && !still_item(from, &s->which))
		add_error(j, _("“%s” was left where it is, because it isn’t the same item any more."), name);
	else if (!dir || !g_file_query_exists(dir, NULL))
		add_error(j, _("“%s” couldn’t go back, because the folder it was in is gone."), name);
	else if (g_file_query_file_type(to, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL) != G_FILE_TYPE_UNKNOWN) {
		char *tn = item_name(to);
		add_error(j, _("“%s” couldn’t go back, because there is now another item named “%s” there."), name, tn);
		g_free(tn);
	} else if (s->kind == STEP_MOVE)
		transfer(j, from, to, TRUE);
	else if (bring_back(j, from, info, to, &err)) {
		job_step(j, STEP_TRASH, to, NULL, s->ino);
		j->created = g_list_append(j->created, g_object_ref(to));
	} else {
		item_error(j, name, NOT_PUT_BACK, err);
		g_error_free(err);
	}
	if (s->kind == STEP_RESTORE)
		g_clear_object(&from);
	g_clear_object(&dir);
	g_free(info);
	g_free(name);
}

/* ---- Deleting for good (Delete Immediately, once the person has said so) ---- */

static void delete_tree(Job *j, GFile *f)
{
	if (g_cancellable_is_cancelled(j->cancel))
		return;
	GError *err = NULL;
	const char *path = g_file_peek_path(f);
	if (!file_is_trash(f) && is_dir(f)) {   /* (gvfs erases the Trash's own folders whole) */
		GFileInfo *i = g_file_query_info(f, "unix::is-mountpoint", G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
		gboolean mount = (i && g_file_info_get_attribute_boolean(i, "unix::is-mountpoint")) || mount_in(j, f, TRUE);
		g_clear_object(&i);
		if (mount) {
			char *name = item_name(f);
			add_error(j, _("“%s” wasn’t deleted: it is another disk. Eject it first."), name);
			g_free(name);
			return;
		}
		if (path)
			chmod(path, 0700);      /* (a read-only folder of one's own can't be emptied) */
		GPtrArray *kids = children_of(f, j->cancel, &err);
		for (guint k = 0; kids && k < kids->len; k++)
			delete_tree(j, kids->pdata[k]);
		g_clear_pointer(&kids, g_ptr_array_unref);
	}
	int before = j->n_errors;
	if (!g_cancellable_is_cancelled(j->cancel) && (err || !remove_file(f, j->cancel, &err)) && err) {
		/* (a folder with something left in it: what is left has been named) */
		if (!g_error_matches(err, G_IO_ERROR, G_IO_ERROR_CANCELLED) && !(before && g_error_matches(err, G_IO_ERROR, G_IO_ERROR_NOT_EMPTY))) {
			char *name = item_name(f);
			item_error(j, name, NOT_DELETED, err);
			g_free(name);
		}
	}
	g_clear_error(&err);
	g_mutex_lock(&j->lock);
	j->done_items++;
	g_mutex_unlock(&j->lock);
}

/* What kind of disk DEST is, and whether what is coming fits: said before anything is
 * copied, rather than when the disk is full. */
static gboolean check_dest(Job *j)
{
	if (!j->dest)
		return TRUE;
	sweep(j, j->dest);      /* (what a crash left there takes up room) */
	GFileInfo *i = g_file_query_filesystem_info(j->dest, "filesystem::free,filesystem::type,filesystem::size", j->cancel, NULL);
	if (!i)
		return TRUE;
	const char *type = g_file_info_get_attribute_string(i, G_FILE_ATTRIBUTE_FILESYSTEM_TYPE);
	j->dest_fat = !g_strcmp0(type, "msdos") || !g_strcmp0(type, "vfat");
	j->dest_dos = j->dest_fat || !g_strcmp0(type, "exfat") || !g_strcmp0(type, "ntfs") || !g_strcmp0(type, "ntfs3");
	guint64 room = g_file_info_get_attribute_uint64(i, G_FILE_ATTRIBUTE_FILESYSTEM_FREE);
	gboolean known = g_file_info_has_attribute(i, G_FILE_ATTRIBUTE_FILESYSTEM_FREE) &&
			 g_file_info_get_attribute_uint64(i, G_FILE_ATTRIBUTE_FILESYSTEM_SIZE) > 0;
	g_object_unref(i);
	if (!known || j->total_bytes <= room || g_cancellable_is_cancelled(j->cancel) ||
	    (ops_test_mode && g_getenv("G4_FILES_TEST_NO_ROOM_CHECK")))
		return TRUE;
	/* A file too big for the format is refused by itself; it needn't stop the others. */
	char *need = g4_size(j->total_bytes), *have = g4_size(room), *dn = file_display_name(j->dest);
	add_error(j, _("There isn’t enough room in “%s”: %s is needed and %s is free. Nothing was copied."), dn, need, have);
	g_free(need);
	g_free(have);
	g_free(dn);
	return FALSE;
}

static gboolean job_finished(gpointer p);
static void test_then(void);

static gpointer job_thread(gpointer p)
{
	Job *j = p;
	int n = g_list_length(j->sources), sync_fd = -1;
	j->mounts = mounts_now();
	switch (j->kind) {
	case OP_COPY:
	case OP_DUPLICATE: {
		j->counting = TRUE;
		for (GList *l = j->sources; l; l = l->next)
			count_tree(j, l->data);
		j->counting = FALSE;
		if (!check_dest(j))
			break;
		sync_fd = disk_open(j->dest);
		for (GList *l = j->sources; l && !g_cancellable_is_cancelled(j->cancel); l = l->next) {
			GFile *src = l->data;
			char *name = item_name(src);
			GFile *parent = g_file_get_parent(src);
			GFile *dir = j->kind == OP_DUPLICATE ? parent : j->dest;
			gboolean go = TRUE;
			if (dir && into_itself(src, dir)) {
				add_error(j, _("“%s” can’t be copied into itself."), name);
			} else if (dir) {
				/* Into its own folder: "name copy", never a question. */
				gboolean same = parent && same_dir(parent, dir);
				GFile *dst = same ? unique_child(dir, name, is_dir(src), TRUE) : child_for(dir, src, name);
				char *dn = file_display_name(dir);
				if (n > 1)
					set_what(j, _("Copying %d items to “%s”"), n, dn);
				else
					set_what(j, _("Copying “%s” to “%s”"), name, dn);
				g_free(dn);
				go = dst && transfer(j, src, dst, FALSE);
				g_clear_object(&dst);
			}
			g_clear_object(&parent);
			g_free(name);
			if (!go)
				break;
		}
		if (j->created && j->dest && !ops_same_fs(j->sources->data, j->dest))
			if (!flush_disk(j, j->dest, sync_fd)) {
				char *dn = file_display_name(j->dest);
				add_error(j, _("“%s” reported an error in writing, so what was just copied there may be damaged. The originals are as they were."), dn);
				g_free(dn);
			}
		break;
	}
	case OP_MOVE:
	case OP_PUT_BACK: {
		/* Bytes are counted for what must be copied: another disk's. */
		if (j->dest) {
			j->counting = TRUE;
			for (GList *l = j->sources; l; l = l->next)
				if (!ops_same_fs(l->data, j->dest) && !file_is_trash(l->data))
					count_tree(j, l->data);
				else
					j->total_items++;
			j->counting = FALSE;
			if (!check_dest(j))
				break;
		} else
			j->total_items = n;
		for (GList *l = j->sources; l && !g_cancellable_is_cancelled(j->cancel); l = l->next) {
			GFile *src = l->data, *dst = NULL;
			char *name = item_name(src);
			if (j->kind == OP_PUT_BACK) {
				GFileInfo *i = g_file_query_info(src, "trash::orig-path", 0, j->cancel, NULL);
				const char *orig = i ? g_file_info_get_attribute_byte_string(i, "trash::orig-path") : NULL;
				if (orig)
					dst = g_file_new_for_path(orig);
				g_clear_object(&i);
				GFile *pp = dst ? g_file_get_parent(dst) : NULL;
				if (!dst || !pp || !g_file_query_exists(pp, NULL)) {
					add_error(j, _("“%s” can’t be put back, because the folder it came from is gone. Drag it out of the Trash instead."), name);
					g_clear_object(&dst);
				}
				g_clear_object(&pp);
			} else {
				GFile *parent = g_file_get_parent(src);
				if (into_itself(src, j->dest))
					add_error(j, _("“%s” can’t be moved into itself."), name);
				else if (!(parent && same_dir(parent, j->dest)))
					dst = child_for(j->dest, src, name);
				g_clear_object(&parent);
			}
			gboolean go = TRUE;
			if (dst) {
				char *dn = j->dest ? file_display_name(j->dest) : NULL;
				if (j->kind == OP_PUT_BACK)
					set_what(j, _("Putting back “%s”"), name);
				else
					set_what(j, _("Moving “%s” to “%s”"), name, dn);
				g_free(dn);
				go = transfer(j, src, dst, TRUE);
				g_object_unref(dst);
			}
			g_free(name);
			if (!go)
				break;
		}
		break;
	}
	case OP_TRASH: {
		j->total_items = n;
		for (GList *l = j->sources; l && !g_cancellable_is_cancelled(j->cancel); l = l->next) {
			GFile *src = l->data;
			char *name = item_name(src);
			if (n > 1)
				set_what(j, _("Moving %d items to the Trash"), n);
			else
				set_what(j, _("Moving “%s” to the Trash"), name);
			GError *err = NULL;
			if (!trash_noted(j, src, &err)) {
				if (g_error_matches(err, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED))
					j->no_trash = g_list_append(j->no_trash, g_object_ref(src));    /* (asked about, once this is done) */
				else if (!g_error_matches(err, G_IO_ERROR, G_IO_ERROR_CANCELLED))
					item_error(j, name, NOT_TRASHED, err);
				g_error_free(err);
			}
			g_mutex_lock(&j->lock);
			j->done_items++;
			g_mutex_unlock(&j->lock);
			g_free(name);
		}
		break;
	}
	case OP_DELETE: {
		j->counting = TRUE;
		for (GList *l = j->sources; l; l = l->next)
			count_tree(j, l->data);
		j->total_bytes = 0;
		j->counting = FALSE;
		set_what(j, n == 1 ? _("Deleting") : P_("Deleting %d item", "Deleting %d items", n), n);
		GHashTable *trash = NULL;
		for (GList *l = j->sources; l; l = l->next) {
			if (another_now(j, l->data, &trash)) {
				char *name = item_name(l->data);
				add_error(j, _("“%s” was left where it is, because it isn’t the same item any more."), name);
				g_free(name);
				continue;
			}
			GFile *ad = appledouble_of(l->data);
			delete_tree(j, l->data);
			if (ad && !g_file_query_exists(l->data, NULL))
				g_file_delete(ad, NULL, NULL);
			g_clear_object(&ad);
		}
		g_clear_pointer(&trash, g_hash_table_unref);
		break;
	}
	case OP_STEPS:
		j->total_items = g_list_length(j->todo);
		set_what(j, j->redo ? _("Redoing %s") : _("Undoing %s"), j->undo_name);
		for (GList *l = j->todo; l && !g_cancellable_is_cancelled(j->cancel); l = l->next)
			run_step(j, l->data);
		break;
	case OP_EMPTY_TRASH: {
		/* Only ever the items in trash:///; the trash backend erases folders whole. And only those the question was about: what came
		 * since, or is in the Trash of a disk plugged in since, stays. */
		GPtrArray *items = g_ptr_array_new_with_free_func(g_object_unref);
		GError *err = NULL;
		GHashTable *now = trash_now(j->cancel, NULL, &err);
		GHashTableIter each;
		gpointer child, is;
		g_hash_table_iter_init(&each, now);
		while (g_hash_table_iter_next(&each, &child, &is)) {
			const Asked *a = j->asked ? g_hash_table_lookup(j->asked, child) : is;
			if (a && !g_strcmp0(a->trashed, ((Asked *)is)->trashed))
				g_ptr_array_add(items, g_object_ref(child));
		}
		g_hash_table_unref(now);
		if (err && !g_error_matches(err, G_IO_ERROR, G_IO_ERROR_CANCELLED))
			add_error(j, _("The Trash couldn’t be read: %s"), err->message);
		g_clear_error(&err);
		j->total_items = items->len;
		set_what(j, _("Emptying the Trash"));
		for (guint i = 0; i < items->len && !g_cancellable_is_cancelled(j->cancel); i++) {
			GFile *it = items->pdata[i];
			if (!file_is_trash(it))
				continue;
			if (!g_file_delete(it, j->cancel, &err)) {
				if (!g_error_matches(err, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
					char *nm = item_name(it);
					add_error(j, _("“%s” couldn’t be erased: %s"), nm, err->message);
					g_free(nm);
				}
				g_clear_error(&err);
			}
			g_mutex_lock(&j->lock);
			j->done_items++;
			g_mutex_unlock(&j->lock);
		}
		g_ptr_array_unref(items);
		break;
	}
	}
	settle(j);
	say_bare(j);
	mac_note(j);
	if (sync_fd >= 0)
		close(sync_fd);
	g_mutex_lock(&j->lock);
	j->finished = TRUE;
	g_mutex_unlock(&j->lock);
	g_idle_add(job_finished, j);
	return NULL;
}

/* ---- The window's side ---- */

static void ask_answer(Job *j, Answer a, gboolean all)
{
	g_mutex_lock(&j->lock);
	j->answer = a;
	if (all && a != ASK_STOP)
		*(j->ask_dirs ? &j->all_dirs : &j->all) = a;
	g_cond_signal(&j->cond);
	g_mutex_unlock(&j->lock);
}

static char *describe(GFile *f)
{
	GFileInfo *i = g_file_query_info(f, "standard::type,standard::size,time::modified", 0, NULL, NULL);
	if (!i)
		return g_strdup("");
	char *d = format_date((gint64)g_file_info_get_attribute_uint64(i, G_FILE_ATTRIBUTE_TIME_MODIFIED));
	char *r;
	if (g_file_info_get_file_type(i) == G_FILE_TYPE_DIRECTORY)
		r = g_strdup_printf(_("folder, modified %s"), d);
	else {
		char *s = g4_size(g_file_info_get_size(i));
		r = g_strdup_printf(_("%s, modified %s"), s, d);
		g_free(s);
	}
	g_free(d);
	g_object_unref(i);
	return r;
}

/* Its window closed under it (Close Window, from the menu bar): that's Stop, or the job would wait for ever. */
static void on_ask_gone(GtkWidget *d, Job *j)
{
	(void)d;
	ask_answer(j, ASK_STOP, FALSE);
}

static void on_ask_response(GtkDialog *d, int resp, Job *j)
{
	GtkWidget *all = g_object_get_data(G_OBJECT(d), "all");
	gboolean every = all && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(all));
	Answer a = resp == 1 ? ASK_KEEP : resp == 2 ? ASK_REPLACE : resp == 3 ? ASK_MERGE : resp == 4 ? ASK_SKIP : ASK_STOP;
	g_signal_handlers_disconnect_by_func(d, on_ask_gone, j);
	gtk_widget_destroy(GTK_WIDGET(d));
	ask_answer(j, a, every);
}

static gboolean ask_main(gpointer p)
{
	Job *j = p;
	if (g_cancellable_is_cancelled(j->cancel))      /* (Stop, just before: it isn't waiting any more) */
		return G_SOURCE_REMOVE;
	char *name = item_name(j->ask_dst);
	char *dir = NULL;
	GFile *parent = g_file_get_parent(j->ask_dst);
	if (parent) {
		dir = file_display_name(parent);
		g_object_unref(parent);
	}
	gboolean move = j->kind == OP_MOVE || j->kind == OP_PUT_BACK, many = j->merging || g_list_length(j->sources) > 1;
	char *ask = j->ask_inside ? g_strdup(_("Do you want to keep both?"))
				  : g_strdup(move ? _("Do you want to replace it with the one you’re moving?")
						  : _("Do you want to replace it with the one you’re copying?"));
	GtkWidget *d = gtk_message_dialog_new(j->parent, GTK_DIALOG_DESTROY_WITH_PARENT, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE,
					      _("An item named “%s” already exists in “%s”. %s"), name, dir ? dir : _("this location"), ask);
	g_free(ask);
	char *old = describe(j->ask_dst), *new = describe(j->ask_src);
	gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d),
						 move ? _("The one there: %s.\nThe one you’re moving: %s.\n\n%s%s")
						 : _("The one there: %s.\nThe one you’re copying: %s.\n\n%s%s"),
						 old, new,
						 j->ask_inside ? _("The one there can’t be replaced, because this one is inside it.")
						 : j->ask_dirs ? _("Merging puts what is in both into one folder, asking about files with the same name. ") : "",
						 j->ask_inside ? "" : _("Replacing moves the one there to the Trash."));
	g_free(old);
	g_free(new);
	gtk_window_set_title(GTK_WINDOW(d), _("Files"));
	gtk_dialog_add_button(GTK_DIALOG(d), _("Stop"), 0);
	if (many)
		gtk_dialog_add_button(GTK_DIALOG(d), _("Skip"), 4);
	if (!j->ask_inside)
		gtk_dialog_add_button(GTK_DIALOG(d), _("Replace"), 2);
	if (j->ask_dirs && !j->ask_inside)
		gtk_dialog_add_button(GTK_DIALOG(d), _("Merge"), 3);
	gtk_dialog_add_button(GTK_DIALOG(d), _("Keep Both"), 1);
	message_ready(d, 1);
	if (many) {
		GtkWidget *all = gtk_check_button_new_with_label(_("Apply to all"));
		gtk_box_pack_start(GTK_BOX(gtk_message_dialog_get_message_area(GTK_MESSAGE_DIALOG(d))), all, FALSE, FALSE, 0);
		gtk_widget_show(all);
		g_object_set_data(G_OBJECT(d), "all", all);
	}
	g_signal_connect(d, "response", G_CALLBACK(on_ask_response), j);
	g_signal_connect(d, "destroy", G_CALLBACK(on_ask_gone), j);
	gtk_window_set_modal(GTK_WINDOW(d), TRUE);
	gtk_widget_show(d);
	g_free(name);
	g_free(dir);
	return G_SOURCE_REMOVE;
}

static void on_stop(GtkButton *b, Job *j)
{
	(void)b;
	g_cancellable_cancel(j->cancel);
	g_mutex_lock(&j->lock);
	g_cond_signal(&j->cond);
	g_mutex_unlock(&j->lock);
}

static gboolean on_progress_delete(GtkWidget *w, GdkEvent *e, gpointer u)
{
	(void)e;
	(void)u;
	gtk_window_iconify(GTK_WINDOW(w));      /* (to the Dock: hidden, there would be no way back to Stop) */
	return TRUE;
}

static void make_row(Job *j)
{
	if (!progress_win) {
		progress_win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
		gtk_window_set_title(GTK_WINDOW(progress_win), _("Copy"));
		gtk_window_set_default_size(GTK_WINDOW(progress_win), 440, -1);
		gtk_window_set_resizable(GTK_WINDOW(progress_win), FALSE);
		add_class(progress_win, "g4-files-aux");
		add_class(progress_win, "progress");
		gtk_window_set_type_hint(GTK_WINDOW(progress_win), GDK_WINDOW_TYPE_HINT_DIALOG);
		progress_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
		gtk_container_add(GTK_CONTAINER(progress_win), progress_box);
		g_signal_connect(progress_win, "delete-event", G_CALLBACK(on_progress_delete), NULL);
		gtk_application_add_window(app, GTK_WINDOW(progress_win));
	}
	j->row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
	add_class(j->row, "job");
	GtkWidget *v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
	j->label = label_new("", NULL, 0);
	gtk_label_set_ellipsize(GTK_LABEL(j->label), PANGO_ELLIPSIZE_MIDDLE);
	j->bar = gtk_progress_bar_new();
	j->sub = label_new("", "small", 0);
	gtk_style_context_add_class(gtk_widget_get_style_context(j->sub), "key");
	gtk_box_pack_start(GTK_BOX(v), j->label, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(v), j->bar, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(v), j->sub, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(j->row), v, TRUE, TRUE, 0);
	GtkWidget *stop = gtk_button_new_with_label(_("Stop"));
	gtk_widget_set_valign(stop, GTK_ALIGN_CENTER);
	g_signal_connect(stop, "clicked", G_CALLBACK(on_stop), j);
	gtk_box_pack_start(GTK_BOX(j->row), stop, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(progress_box), j->row, FALSE, FALSE, 0);
	gtk_widget_show_all(progress_win);
	gtk_window_present(GTK_WINDOW(progress_win));
}

static gboolean progress_tick(gpointer u)
{
	(void)u;
	gint64 now = g_get_monotonic_time();
	for (GList *l = jobs; l; l = l->next) {
		Job *j = l->data;
		g_mutex_lock(&j->lock);
		if (!j->row && !j->finished && now - j->started > 700000 && !j->waiting)
			make_row(j);
		if (j->row) {
			gtk_label_set_text(GTK_LABEL(j->label), j->what ? j->what : _("Preparing…"));
			char *sub;
			if (j->flushing) {
				gtk_progress_bar_pulse(GTK_PROGRESS_BAR(j->bar));
				sub = g_strdup(_("Finishing writing to the disk. Don’t unplug it yet…"));
			} else if (j->counting)
				sub = g_strdup_printf(_("Preparing (%d items so far)…"), j->total_items);
			else if (j->total_bytes) {
				double f = (double)j->done_bytes / j->total_bytes;
				gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(j->bar), CLAMP(f, 0, 1));
				char *a = g4_size(j->done_bytes), *b = g4_size(j->total_bytes);
				double secs = (now - j->started - j->waited) / 1e6;
				int left = f > .02 ? (int)(secs / f - secs) : -1;
				if (left >= 60)
					sub = g_strdup_printf(_("%s of %s — about %d minutes"), a, b, left / 60 + 1);
				else if (left >= 0)
					sub = g_strdup_printf(_("%s of %s — about %d seconds"), a, b, MAX(1, left));
				else
					sub = g_strdup_printf(_("%s of %s"), a, b);
				g_free(a);
				g_free(b);
			} else {
				if (j->total_items)
					gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(j->bar), (double)j->done_items / j->total_items);
				else
					gtk_progress_bar_pulse(GTK_PROGRESS_BAR(j->bar));
				sub = g_strdup_printf(_("%d of %d items"), j->done_items, j->total_items);
			}
			gtk_label_set_text(GTK_LABEL(j->sub), sub);
			g_free(sub);
		}
		g_mutex_unlock(&j->lock);
	}
	if (!jobs) {
		progress_timer = 0;
		return G_SOURCE_REMOVE;
	}
	return G_SOURCE_CONTINUE;
}

/* "Move of “X”", "Copy of 3 Items": what Edit > Undo says it undoes. */
static char *undo_name(Job *j)
{
	/* (whole phrases, so that each language can word its own) */
	static const struct { const char *one, *many, *bare; } said[] = {
		{N_("Copy of “%s”"), N_("Copy of %d Items"), N_("Copy")}, {N_("Duplicate of “%s”"), N_("Duplicate of %d Items"), N_("Duplicate")},
		{N_("Move to Trash of “%s”"), N_("Move to Trash of %d Items"), N_("Move to Trash")},
		{N_("Put Back of “%s”"), N_("Put Back of %d Items"), N_("Put Back")}, {N_("Move of “%s”"), N_("Move of %d Items"), N_("Move")},
	};
	int k = j->kind == OP_COPY ? 0 : j->kind == OP_DUPLICATE ? 1 : j->kind == OP_TRASH ? 2 : j->kind == OP_PUT_BACK ? 3 : 4;
	int n = g_list_length(j->sources);
	if (n > 1)
		return g_strdup_printf(_(said[k].many), n);
	char *b = file_is_trash(j->sources->data) ? NULL : g_file_get_basename(j->sources->data), *u = b ? g_filename_display_name(b) : NULL;
	char *r = u ? g_strdup_printf(_(said[k].one), u) : g_strdup(_(said[k].bare));
	g_free(b);
	g_free(u);
	return r;
}

static gboolean job_finished(gpointer p)
{
	Job *j = p;
	g_thread_join(j->thread);
	jobs = g_list_remove(jobs, j);
	if (j->row)
		gtk_widget_destroy(j->row);
	if (progress_win && !jobs)
		gtk_widget_hide(progress_win);
	if (ops_test_mode) {
		if (j->errors->len)
			g_printerr("g4-files --op: %s\n", j->errors->str);
		if (j->notes->len)
			g_printerr("g4-files --op: %s\n", j->notes->str);
		for (GList *l = j->created; l; l = l->next) {
			char *p = g_file_get_parse_name(l->data);
			g_print("made %s\n", p);
			g_free(p);
		}
	} else if (j->errors->len) {
		if (j->n_errors > 10)
			g_string_append_printf(j->errors, _("\n…and %d more."), j->n_errors - 10);
		if (j->notes->len)
			g_string_append_printf(j->errors, "\n%s", j->notes->str);
		const char *title = j->kind == OP_TRASH ? _("Some items couldn’t be moved to the Trash.")
				    : j->kind == OP_EMPTY_TRASH ? _("The Trash couldn’t be emptied completely.")
				    : j->kind == OP_DELETE ? _("Some items couldn’t be deleted.")
				    : j->kind == OP_STEPS ? (j->redo ? _("Not everything could be done again.") : _("Not everything could be undone."))
				    : j->created ? _("Some items couldn’t be copied or moved.") : _("Nothing was copied or moved.");
		show_error(j->parent, title, j->errors->str);
	} else if (j->notes->len)
		show_error(j->parent, _("Some originals are still where they were."), j->notes->str);
	if (j->kind == OP_STEPS)
		undo_done(j->redo, g_steal_pointer(&j->steps), j->undo_name);
	else if (j->steps)
		undo_push(g_steal_pointer(&j->steps), undo_name(j));
	if (j->no_trash)
		ops_delete_ask(j->parent, j->no_trash, TRUE);
	if (ops_test_mode)
		test_then();
	/* Show the results chosen in the windows looking at where they went. */
	if (j->created) {
		GFile *dir = g_file_get_parent(j->created->data);
		if (dir) {
			win_after_op(dir, j->created, FALSE);
			g_object_unref(dir);
		}
	}
	g_list_free_full(j->created, g_object_unref);
	g_list_free_full(j->sources, g_object_unref);
	g_list_free_full(j->no_trash, g_object_unref);
	g_clear_pointer(&j->asked, g_hash_table_unref);
	g_strfreev(j->mounts);
	for (guint i = 0; j->disks && i < j->disks->len; i++) {
		DiskFd *d = &g_array_index(j->disks, DiskFd, i);
		if (d->fd >= 0)
			close(d->fd);
		g_object_unref(d->dir);
	}
	g_clear_pointer(&j->disks, g_array_unref);
	g_clear_pointer(&j->settle, g_ptr_array_unref);
	g_clear_pointer(&j->seen, g_hash_table_unref);
	g_clear_pointer(&j->seen_there, g_hash_table_unref);
	g_clear_object(&j->swept);
	g_clear_object(&j->apart[0]);
	g_clear_object(&j->apart[1]);
	g_free(j->mac_name);
	g_free(j->mac_disk);
	g_free(j->mac_id);
	for (guint i = 0; i < G_N_ELEMENTS(j->bare); i++) {
		g_free(j->bare[i].name);
		g_free(j->bare[i].disk);
	}
	steps_free(j->steps);
	steps_free(j->todo);
	g_free(j->undo_name);
	g_clear_object(&j->dest);
	g_object_unref(j->cancel);
	if (j->parent)
		g_object_remove_weak_pointer(G_OBJECT(j->parent), (gpointer *)&j->parent);
	g_string_free(j->errors, TRUE);
	g_string_free(j->notes, TRUE);
	g_free(j->what);
	g_mutex_clear(&j->lock);
	g_cond_clear(&j->cond);
	g_free(j);
	g_application_release(G_APPLICATION(app));
	return G_SOURCE_REMOVE;
}

static void job_start(Job *j, GtkWindow *parent)
{
	j->cancel = g_cancellable_new();
	j->parent = parent;
	if (parent)
		g_object_add_weak_pointer(G_OBJECT(parent), (gpointer *)&j->parent);
	g_mutex_init(&j->lock);
	g_cond_init(&j->cond);
	j->errors = g_string_new(NULL);
	j->notes = g_string_new(NULL);
	j->started = g_get_monotonic_time();
	jobs = g_list_append(jobs, j);
	g_application_hold(G_APPLICATION(app));
	j->thread = g_thread_new("files-op", job_thread, j);
	if (!progress_timer && !ops_test_mode)          /* (a window, even hidden, would keep --op from ending) */
		progress_timer = g_timeout_add(200, progress_tick, NULL);
}

/* Undo or Redo (undo.c): STEPS run in order, and handed back turned round. */
void ops_run_steps(GtkWindow *parent, GList *steps, const char *name, gboolean redo)
{
	Job *j = g_new0(Job, 1);
	j->kind = OP_STEPS;
	j->todo = steps;
	j->undo_name = g_strdup(name);
	j->redo = redo;
	job_start(j, parent);
}

/* ASKED (taken): what a question before it was about, for OP_DELETE and OP_EMPTY_TRASH; else NULL. */
static void run_asked(GtkWindow *parent, OpKind kind, GList *sources, GFile *dest, GHashTable *asked)
{
	if (kind != OP_EMPTY_TRASH && !sources) {
		g_clear_pointer(&asked, g_hash_table_unref);
		return;
	}
	if ((kind == OP_COPY || kind == OP_MOVE) && (!dest || file_is_trash(dest))) {
		if (dest && file_is_trash(dest))
			kind = OP_TRASH;
		else
			return;
	}
	Job *j = g_new0(Job, 1);
	j->kind = kind;
	for (GList *l = sources; l; l = l->next) {
		/* A companion given with its file (dragged in from elsewhere) goes with it. */
		char *base = g_file_get_basename(l->data);
		gboolean with_owner = FALSE;
		if (name_is_appledouble(base) && !file_is_trash(l->data)) {
			GFile *dir = g_file_get_parent(l->data), *owner = dir ? g_file_get_child(dir, base + 2) : NULL;
			for (GList *m = sources; owner && m && !with_owner; m = m->next)
				with_owner = g_file_equal(m->data, owner);
			g_clear_object(&owner);
			g_clear_object(&dir);
		}
		g_free(base);
		if (!with_owner)
			j->sources = g_list_append(j->sources, g_object_ref(l->data));
	}
	if (kind != OP_EMPTY_TRASH && !j->sources) {
		g_clear_pointer(&asked, g_hash_table_unref);
		g_free(j);
		return;
	}
	j->dest = dest ? g_object_ref(dest) : NULL;
	j->asked = asked;
	job_start(j, parent);
}

void ops_run(GtkWindow *parent, OpKind kind, GList *sources, GFile *dest)
{
	run_asked(parent, kind, sources, dest, NULL);
}

/* For tests (g4-files --op, main.c): what to answer when a name is taken. */
static Answer answer_named(const char *a)
{
	return !g_strcmp0(a, "keep") ? ASK_KEEP : !g_strcmp0(a, "replace") ? ASK_REPLACE : !g_strcmp0(a, "stop") ? ASK_STOP
	       : !g_strcmp0(a, "merge") ? ASK_MERGE : !g_strcmp0(a, "skip") ? ASK_SKIP : ASK_NONE;
}

void ops_test_answer(const char *answer)
{
	/* "keep", or "merge,keep": for two folders, then for anything else. */
	char **a = g_strsplit(answer ? answer : "", ",", 2);
	test_answer = answer_named(a[0] && a[1] ? a[1] : a[0]);
	test_answer_dirs = a[0] && a[1] ? answer_named(a[0]) : ASK_NONE;
	g_strfreev(a);
	const char *at = g_getenv("G4_FILES_TEST_STOP_AT");
	test_stop_at = at ? g_ascii_strtoull(at, NULL, 10) : 0;
}

/* (tests: "undo", then "redo", when the operation is done) */
static void test_then(void)
{
	static char **then;
	static int at;
	if (!then) {
		then = g_strsplit(g_getenv("G4_FILES_TEST_THEN") ? g_getenv("G4_FILES_TEST_THEN") : "", ",", -1);
		const char *between = g_getenv("G4_FILES_TEST_BETWEEN");
		if (between && system(between) != 0)
			g_printerr("g4-files --op: G4_FILES_TEST_BETWEEN failed\n");
	}
	if (then[at])
		undo_run(NULL, !strcmp(then[at++], "redo"));
}

/* ---- Single quick operations ---- */

typedef struct {
	GtkWindow *parent;
	GFile *dir;
} RenameCtx;

static void rename_done(GObject *src, GAsyncResult *res, gpointer p)
{
	RenameCtx *c = p;
	GError *err = NULL;
	GFile *n = g_file_set_display_name_finish(G_FILE(src), res, &err);
	if (n) {
		/* Its companion takes the new name too. */
		GFile *ad = appledouble_of(G_FILE(src)), *to = ad ? appledouble_path(n) : NULL;
		if (ad && to && !g_file_equal(ad, to)) {
			GFileCopyFlags fl = G_FILE_COPY_NOFOLLOW_SYMLINKS | G_FILE_COPY_ALL_METADATA;
			if (g_file_query_exists(to, NULL) && !g_file_trash(to, NULL, NULL))
				fl |= G_FILE_COPY_OVERWRITE;
			GError *ae = NULL;
			if (!g_file_move(ad, to, fl, NULL, NULL, NULL, &ae)) {
				char *name = item_name(n);
				char *msg = g_strdup_printf(_("“%s” was renamed, but its classic Mac details couldn’t follow."), name);
				if (ops_test_mode)
					g_printerr("g4-files --op: %s %s\n", msg, ae->message);
				else
					show_error(c->parent, msg, ae->message);
				g_free(msg);
				g_free(name);
				g_error_free(ae);
			}
		}
		g_clear_object(&ad);
		g_clear_object(&to);
		if (ops_test_mode) {
			char *pn = g_file_get_parse_name(n);
			g_print("made %s\n", pn);
			g_free(pn);
		}
		char *was = item_name(G_FILE(src)), *what = g_strdup_printf(_("Rename of “%s”"), was);
		undo_push(g_list_prepend(NULL, step_new(STEP_MOVE, n, G_FILE(src), 0)), what);
		g_free(was);
		if (ops_test_mode)
			test_then();
		GList *l = g_list_prepend(NULL, n);
		win_after_op(c->dir, l, FALSE);
		g_list_free_full(l, g_object_unref);
	} else {
		char *name = item_name(G_FILE(src));
		char *msg = g_strdup_printf(_("“%s” couldn’t be renamed."), name);
		if (ops_test_mode)
			g_printerr("g4-files --op: %s %s\n", msg, err->message);
		else
			show_error(c->parent, msg, g_error_matches(err, G_IO_ERROR, G_IO_ERROR_EXISTS)
						     ? _("That name is already taken. Please choose a different name.")
						     : err->message);
		g_free(msg);
		g_free(name);
		g_error_free(err);
	}
	if (c->parent)
		g_object_remove_weak_pointer(G_OBJECT(c->parent), (gpointer *)&c->parent);
	g_clear_object(&c->dir);
	g_free(c);
	g_application_release(G_APPLICATION(app));
}

/* Asked for with a name typed: an extension is kept when hidden, or a change of it asked about (Preferences). */
void ops_rename(GtkWindow *parent, GFile *file, const char *typed)
{
	gboolean name = typed && *typed && !strchr(typed, '/') && strcmp(typed, ".") && strcmp(typed, "..");
	char *final = name ? prefs_rename_name(parent, file, typed) : g_strdup(typed);
	if (final)
		ops_rename_to(parent, file, final);
	g_free(final);
}

/* The same without a question: NEW_NAME is the name it's to have. */
void ops_rename_to(GtkWindow *parent, GFile *file, const char *new_name)
{
	if (!new_name || !*new_name || !strcmp(new_name, ".") || !strcmp(new_name, ".."))
		return;
	if (strchr(new_name, '/')) {
		show_error(parent, _("Names can’t contain “/”."), _("Please choose a different name."));
		return;
	}
	char *base = g_file_get_basename(file);
	gboolean same = !g_strcmp0(base, new_name);
	g_free(base);
	if (same)
		return;
	GFile *dir = g_file_get_parent(file);
	if (!dir)
		return;
	GFile *target = g_file_get_child_for_display_name(dir, new_name, NULL);
	if (target && !g_file_equal(target, file) && g_file_query_exists(target, NULL)) {
		char *msg = g_strdup_printf(_("The name “%s” is already taken."), new_name);
		show_error(parent, msg, _("Please choose a different name."));
		g_free(msg);
		g_object_unref(target);
		g_object_unref(dir);
		return;
	}
	g_clear_object(&target);
	RenameCtx *c = g_new0(RenameCtx, 1);
	c->parent = parent;
	if (parent)
		g_object_add_weak_pointer(G_OBJECT(parent), (gpointer *)&c->parent);
	c->dir = dir;
	/* GIO refuses when the name is taken by then; it never replaces. */
	g_application_hold(G_APPLICATION(app));
	g_file_set_display_name_async(file, new_name, G_PRIORITY_DEFAULT, NULL, rename_done, c);
}

void ops_new_folder(Win *w)
{
	GFile *dir = win_target_dir(w);
	if (!dir || file_is_trash(dir) || file_is_virtual(dir))
		return;
	for (int n = 1; n < 10000; n++) {
		char *name = n == 1 ? g_strdup(_("untitled folder")) : g_strdup_printf(_("untitled folder %d"), n);
		GFile *f = child_named(dir, name);
		g_free(name);
		GError *err = NULL;
		if (g_file_make_directory(f, NULL, &err)) {
			undo_push(g_list_prepend(NULL, step_new(STEP_TRASH, f, NULL, file_ino(f))), g_strdup(_("New Folder")));
			GList *l = g_list_prepend(NULL, f);
			win_after_op(dir, l, TRUE);
			g_list_free_full(l, g_object_unref);
			return;
		}
		g_object_unref(f);
		if (!g_error_matches(err, G_IO_ERROR, G_IO_ERROR_EXISTS)) {
			show_error(GTK_WINDOW(w->window), _("A new folder couldn’t be made here."), err->message);
			g_error_free(err);
			return;
		}
		g_error_free(err);
	}
}

static void on_empty_response(GtkDialog *d, int resp, gpointer asked)
{
	if (resp == GTK_RESPONSE_ACCEPT)
		run_asked(gtk_window_get_transient_for(GTK_WINDOW(d)), OP_EMPTY_TRASH, NULL, NULL, g_hash_table_ref(asked));
	gtk_widget_destroy(GTK_WIDGET(d));
}

void ops_empty_trash(GtkWindow *parent)
{
	guint shown = 0;
	GError *err = NULL;
	GHashTable *asked = trash_now(NULL, &shown, &err);
	guint n = shown ? shown : g_hash_table_size(asked);
	if (!n) {
		if (err) {
			char *why = g_strdup_printf(_("The Trash couldn’t be read: %s"), err->message);
			show_error(parent, _("The Trash couldn’t be emptied completely."), why);
			g_free(why);
		}
		g_clear_error(&err);
		g_hash_table_unref(asked);
		return;
	}
	g_clear_error(&err);
	if (!prefs.warn_trash) {    /* (Preferences > Advanced: no warning) */
		run_asked(parent, OP_EMPTY_TRASH, NULL, NULL, asked);
		return;
	}
	GtkWidget *d = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, GTK_MESSAGE_WARNING, GTK_BUTTONS_NONE,
					      "%s", P_("Are you sure you want to permanently erase the item in the Trash?",
							   "Are you sure you want to permanently erase the items in the Trash?", n));
	gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), P_("%u item will be erased. You can’t undo this.", "%u items will be erased. You can’t undo this.", n), n);
	gtk_window_set_title(GTK_WINDOW(d), _("Empty Trash"));
	gtk_dialog_add_button(GTK_DIALOG(d), _("Cancel"), GTK_RESPONSE_CANCEL);
	GtkWidget *b = gtk_dialog_add_button(GTK_DIALOG(d), _("Empty Trash"), GTK_RESPONSE_ACCEPT);
	gtk_style_context_add_class(gtk_widget_get_style_context(b), "destructive-action");
	gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_CANCEL);
	g_signal_connect_data(d, "response", G_CALLBACK(on_empty_response), asked, (GClosureNotify)(void *)g_hash_table_unref, 0);
	gtk_widget_show(d);
}

/* Delete Immediately: asked every time, for there is no way back. NO_TRASH: Move to Trash
 * was wanted, on a disk or server that has none. */
static void on_delete_response(GtkDialog *d, int resp, gpointer files)
{
	if (resp == GTK_RESPONSE_ACCEPT)
		run_asked(gtk_window_get_transient_for(GTK_WINDOW(d)), OP_DELETE, files, NULL, g_hash_table_ref(g_object_get_data(G_OBJECT(d), "asked")));
	gtk_widget_destroy(GTK_WIDGET(d));
}

static void files_free(gpointer files, GClosure *c)
{
	(void)c;
	g_list_free_full(files, g_object_unref);
}

void ops_delete_ask(GtkWindow *parent, GList *files, gboolean no_trash)
{
	if (!files)
		return;
	int n = g_list_length(files);
	char *name = item_name(files->data);
	if (ops_test_mode) {
		g_printerr("g4-files --op: “%s”: there is no Trash there\n", name);
		g_free(name);
		return;
	}
	char *ask = n == 1 ? g_strdup_printf(_("Are you sure you want to delete “%s”?"), name)
			   : g_strdup_printf(P_("Are you sure you want to delete the %d item?", "Are you sure you want to delete the %d items?", n), n);
	GtkWidget *d = gtk_message_dialog_new(parent, (parent ? GTK_DIALOG_MODAL : 0) | GTK_DIALOG_DESTROY_WITH_PARENT, GTK_MESSAGE_WARNING,
					      GTK_BUTTONS_NONE, "%s", ask);
	gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s%s",
						 no_trash ? _("There is no Trash where this is. ") : "",
						 n == 1 ? _("This item will be deleted immediately. You can’t undo this.")
							: _("These items will be deleted immediately. You can’t undo this."));
	gtk_window_set_title(GTK_WINDOW(d), _("Files"));
	gtk_dialog_add_button(GTK_DIALOG(d), _("Cancel"), GTK_RESPONSE_CANCEL);
	GtkWidget *b = gtk_dialog_add_button(GTK_DIALOG(d), _("Delete"), GTK_RESPONSE_ACCEPT);
	gtk_style_context_add_class(gtk_widget_get_style_context(b), "destructive-action");
	message_ready(d, GTK_RESPONSE_CANCEL);
	GList *own = g_list_copy_deep(files, (GCopyFunc)(void *)g_object_ref, NULL);
	g_object_set_data_full(G_OBJECT(d), "asked", asked_items(files), (GDestroyNotify)g_hash_table_unref);
	g_signal_connect_data(d, "response", G_CALLBACK(on_delete_response), own, files_free, 0);
	gtk_widget_show(d);
	g_free(ask);
	g_free(name);
}

typedef struct {
	GtkWindow *parent;
	char *path;
	GDrive *drive;
	gboolean disc;                  /* a CD or DVD: it has to come out as well */
	gboolean eject;                 /* which was begun: once the disk is gone, g_mount_can_eject says no */
} Eject;

/* Told that it failed: is the disk still there? Its files are put away first, and what can fail after that is only the
 * drive being asked to push it out, which a USB disk, a stick or a disk image has no way to do. Once it's no longer
 * mounted it can be unplugged; a disc is gone when the drive is empty. */
static gboolean eject_failed(const Eject *e)
{
	if (!e->path)
		return TRUE;
	G_GNUC_BEGIN_IGNORE_DEPRECATIONS
	GUnixMountEntry *still = g_unix_mount_at(e->path, NULL);
	gboolean mounted = still != NULL;
	if (still)
		g_unix_mount_free(still);
	G_GNUC_END_IGNORE_DEPRECATIONS
	return mounted || (e->disc && e->drive && g_drive_has_media(e->drive));
}

static void eject_done(GObject *src, GAsyncResult *res, gpointer p)
{
	Eject *e = p;
	GMount *m = G_MOUNT(src);
	GError *err = NULL;
	gboolean ok = e->eject ? g_mount_eject_with_operation_finish(m, res, &err) : g_mount_unmount_with_operation_finish(m, res, &err);
	if (!ok && !g_error_matches(err, G_IO_ERROR, G_IO_ERROR_FAILED_HANDLED) && eject_failed(e)) {
		char *name = g_mount_get_name(m);
		char *msg = g_strdup_printf(_("The disk “%s” wasn’t ejected."), name);
		show_error(e->parent, msg, err ? err->message : NULL);
		g_free(msg);
		g_free(name);
	} else if (e->eject && !eject_failed(e)) {
		drive_put_away(e->drive);
		rebuild_sidebars();
	}
	g_clear_error(&err);
	g_clear_object(&e->parent);
	g_clear_object(&e->drive);
	g_free(e->path);
	g_free(e);
}

void ops_eject_mount(GtkWindow *parent, GMount *m)
{
	if (!g_mount_can_eject(m) && !g_mount_can_unmount(m))
		return;
	Eject *e = g_new0(Eject, 1);
	e->parent = parent ? g_object_ref(parent) : NULL;
	GFile *root = g_mount_get_root(m);
	e->path = g_file_get_path(root);
	g_object_unref(root);
	e->drive = g_mount_get_drive(m);
	char *dev = e->drive ? g_drive_get_identifier(e->drive, G_DRIVE_IDENTIFIER_KIND_UNIX_DEVICE) : NULL;
	e->disc = dev && g_str_has_prefix(dev, "/dev/sr");
	g_free(dev);
	GMountOperation *op = gtk_mount_operation_new(parent);
	e->eject = g_mount_can_eject(m);
	if (e->eject)
		g_mount_eject_with_operation(m, G_MOUNT_UNMOUNT_NONE, op, NULL, eject_done, e);
	else
		g_mount_unmount_with_operation(m, G_MOUNT_UNMOUNT_NONE, op, NULL, eject_done, e);
	g_object_unref(op);
}

gboolean ops_same_fs(GFile *a, GFile *b)
{
	if (!g_file_is_native(a) || !g_file_is_native(b))
		return FALSE;
	GFileInfo *x = g_file_query_info(a, G_FILE_ATTRIBUTE_ID_FILESYSTEM, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
	GFileInfo *y = g_file_query_info(b, G_FILE_ATTRIBUTE_ID_FILESYSTEM, 0, NULL, NULL);
	gboolean same = x && y &&
			!g_strcmp0(g_file_info_get_attribute_string(x, G_FILE_ATTRIBUTE_ID_FILESYSTEM),
				   g_file_info_get_attribute_string(y, G_FILE_ATTRIBUTE_ID_FILESYSTEM));
	g_clear_object(&x);
	g_clear_object(&y);
	return same;
}

/* ---- Clipboard: Cmd-C and Cmd-V, understood by other file browsers too ---- */

static const GtkTargetEntry clip_targets[] = {
	{"x-special/gnome-copied-files", 0, 0},
	{"text/uri-list", 0, 1},
	{"UTF8_STRING", 0, 2},
	{"text/plain;charset=utf-8", 0, 2},
	{"text/plain", 0, 2},
};

static void clip_get(GtkClipboard *cb, GtkSelectionData *sel, guint info, gpointer data)
{
	(void)cb;
	GList *files = data;
	if (info == 0) {
		GString *s = g_string_new("copy");
		for (GList *l = files; l; l = l->next) {
			char *u = g_file_get_uri(l->data);
			g_string_append_printf(s, "\n%s", u);
			g_free(u);
		}
		gtk_selection_data_set(sel, gtk_selection_data_get_target(sel), 8, (guchar *)s->str, s->len);
		g_string_free(s, TRUE);
	} else if (info == 1) {
		dnd_set_uris(sel, files);
	} else {
		GString *s = g_string_new(NULL);
		for (GList *l = files; l; l = l->next) {
			char *p = g_file_get_parse_name(l->data);
			g_string_append_printf(s, "%s%s", s->len ? "\n" : "", p);
			g_free(p);
		}
		gtk_selection_data_set_text(sel, s->str, -1);
		g_string_free(s, TRUE);
	}
}

static void clip_clear(GtkClipboard *cb, gpointer data)
{
	(void)cb;
	g_list_free_full(data, g_object_unref);
}

void ops_copy_clipboard(GList *files)
{
	if (!files)
		return;
	GList *copy = NULL;
	for (GList *l = files; l; l = l->next)
		copy = g_list_append(copy, g_object_ref(l->data));
	GtkClipboard *cb = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
	if (!gtk_clipboard_set_with_data(cb, clip_targets, G_N_ELEMENTS(clip_targets), clip_get, clip_clear, copy))
		g_list_free_full(copy, g_object_unref);
	else
		gtk_clipboard_set_can_store(cb, NULL, 0);
}

typedef struct {
	GtkWindow *parent;
	GFile *dest;
	gboolean move;          /* Move Item Here */
} PasteCtx;

static void paste_free(PasteCtx *c)
{
	if (c->parent)
		g_object_remove_weak_pointer(G_OBJECT(c->parent), (gpointer *)&c->parent);
	g_object_unref(c->dest);
	g_free(c);
}

static void paste_uris(GtkClipboard *cb, char **uris, gpointer p)
{
	(void)cb;
	PasteCtx *c = p;
	GList *files = NULL;
	for (char **u = uris; u && *u; u++)
		files = g_list_append(files, g_file_new_for_uri(*u));
	if (files)
		ops_run(c->parent, c->move ? OP_MOVE : OP_COPY, files, c->dest);
	g_list_free_full(files, g_object_unref);
	paste_free(c);
}

static void paste_gnome(GtkClipboard *cb, GtkSelectionData *sel, gpointer p)
{
	PasteCtx *c = p;
	int len = sel ? gtk_selection_data_get_length(sel) : -1;
	if (len <= 0) {
		gtk_clipboard_request_uris(cb, paste_uris, c);
		return;
	}
	char *text = g_strndup((const char *)gtk_selection_data_get_data(sel), len);
	char **lines = g_strsplit(text, "\n", -1);
	gboolean cut = lines[0] && !strcmp(g_strstrip(lines[0]), "cut");
	GList *files = NULL;
	for (int i = 1; lines[i]; i++) {
		char *u = g_strstrip(lines[i]);
		if (*u)
			files = g_list_append(files, g_file_new_for_uri(u));
	}
	if (files)
		ops_run(c->parent, cut || c->move ? OP_MOVE : OP_COPY, files, c->dest);
	g_list_free_full(files, g_object_unref);
	g_strfreev(lines);
	g_free(text);
	paste_free(c);
}

void ops_paste(Win *w, gboolean move)
{
	GFile *dest = win_target_dir(w);
	if (!dest || file_is_trash(dest) || file_is_virtual(dest))
		return;
	PasteCtx *c = g_new0(PasteCtx, 1);
	c->parent = GTK_WINDOW(w->window);
	g_object_add_weak_pointer(G_OBJECT(c->parent), (gpointer *)&c->parent);
	c->dest = g_object_ref(dest);
	c->move = move;
	gtk_clipboard_request_contents(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), gdk_atom_intern_static_string("x-special/gnome-copied-files"),
				       paste_gnome, c);
}

gboolean ops_can_paste(void)
{
	return TRUE;
}

/* ---- Drag and drop ---- */

GList *dnd_files(GtkSelectionData *data)
{
	GList *files = NULL;
	char **uris = gtk_selection_data_get_uris(data);
	for (char **u = uris; u && *u; u++)
		files = g_list_append(files, g_file_new_for_uri(*u));
	g_strfreev(uris);
	return files;
}

void dnd_set_uris(GtkSelectionData *data, GList *files)
{
	GPtrArray *a = g_ptr_array_new_with_free_func(g_free);
	for (GList *l = files; l; l = l->next)
		g_ptr_array_add(a, g_file_get_uri(l->data));
	g_ptr_array_add(a, NULL);
	gtk_selection_data_set_uris(data, (char **)a->pdata);
	g_ptr_array_unref(a);
}

/* What a drag does: on the same disk a drag moves, to another disk it copies, Option
 * (Alt) copies; into the Trash it trashes, out of the Trash it moves back. */
GdkDragAction dnd_action(GtkWidget *w, GdkDragContext *ctx, GFile *dest, GList *srcs)
{
	if (!srcs || !dest)
		return 0;
	GdkDragAction allowed = gdk_drag_context_get_actions(ctx);
	if (file_is_virtual(dest))   /* onto a tag: tags them; Recents takes nothing */
		return virtual_tag(dest) >= 0 && g_file_peek_path(srcs->data) ? (allowed & GDK_ACTION_COPY ? GDK_ACTION_COPY : allowed) : 0;
	GdkModifierType mods = 0;
	GdkWindow *win = gtk_widget_get_window(w);
	GdkDevice *dev = gdk_drag_context_get_device(ctx);
	if (win && dev)
		gdk_window_get_device_position(win, dev, NULL, NULL, &mods);
	gboolean all_here = TRUE, from_trash = FALSE;
	for (GList *l = srcs; l; l = l->next) {
		GFile *s = l->data;
		if (g_file_equal(s, dest) || g_file_has_prefix(dest, s))
			return 0;
		GFile *p = g_file_get_parent(s);
		if (!p || !g_file_equal(p, dest))
			all_here = FALSE;
		g_clear_object(&p);
		if (file_is_trash(s))
			from_trash = TRUE;
	}
	if (file_is_trash(dest))
		return from_trash ? 0 : (allowed & GDK_ACTION_MOVE ? GDK_ACTION_MOVE : allowed & GDK_ACTION_COPY);
	if (from_trash)
		return all_here ? 0 : (allowed & GDK_ACTION_MOVE);
	if ((mods & GDK_MOD1_MASK) && (allowed & GDK_ACTION_COPY))
		return GDK_ACTION_COPY;
	if (all_here)
		return 0;
	if ((mods & CMD_MASK) && (allowed & GDK_ACTION_MOVE))   /* (Command moves, to another disk too) */
		return GDK_ACTION_MOVE;
	if ((allowed & GDK_ACTION_MOVE) && ops_same_fs(srcs->data, dest))
		return GDK_ACTION_MOVE;
	if (allowed & GDK_ACTION_COPY)
		return GDK_ACTION_COPY;
	return allowed & GDK_ACTION_MOVE;
}

void dnd_drop(GtkWindow *parent, GtkSelectionData *data, GFile *dest, GdkDragAction action)
{
	GList *files = dnd_files(data);
	if (files && dest && action) {
		if (file_is_virtual(dest))
			ops_tag_drop(parent, files, dest);
		else if (file_is_trash(dest))
			ops_run(parent, OP_TRASH, files, NULL);
		else
			ops_run(parent, action == GDK_ACTION_MOVE ? OP_MOVE : OP_COPY, files, dest);
	}
	g_list_free_full(files, g_object_unref);
}

typedef struct {
	GFile *(*dest)(GtkWidget *, int, int, gpointer);
	void (*hl)(GtkWidget *, int, int, gboolean, gpointer);
	gpointer data;
	GdkDragContext *peek_ctx;
	GList *peek;
	int x, y;
	guint time;
	gboolean dropping;
} Drop;

static void drop_free(Drop *d)
{
	g_clear_object(&d->peek_ctx);
	g_list_free_full(d->peek, g_object_unref);
	g_free(d);
}

static GdkDragAction drop_decide(GtkWidget *w, Drop *d, GdkDragContext *ctx, GList *srcs, GFile **out)
{
	GFile *dest = d->dest(w, d->x, d->y, d->data);
	if (!dest)
		return 0;
	GdkDragAction a = dnd_action(w, ctx, dest, srcs);
	if (out)
		*out = dest;
	else
		g_object_unref(dest);
	return a;
}

static gboolean on_drag_motion(GtkWidget *w, GdkDragContext *ctx, int x, int y, guint time, Drop *d)
{
	d->x = x;
	d->y = y;
	d->time = time;
	GList *srcs = dnd_own;
	if (!srcs) {
		if (d->peek_ctx != ctx) {
			g_clear_object(&d->peek_ctx);
			g_list_free_full(d->peek, g_object_unref);
			d->peek = NULL;
			d->peek_ctx = g_object_ref(ctx);
			d->dropping = FALSE;
			GdkAtom t = gtk_drag_dest_find_target(w, ctx, NULL);
			gdk_drag_status(ctx, 0, time);
			if (t != GDK_NONE)
				gtk_drag_get_data(w, ctx, t, time);
			return TRUE;
		}
		srcs = d->peek;
	}
	GdkDragAction a = drop_decide(w, d, ctx, srcs, NULL);
	gdk_drag_status(ctx, a, time);
	if (d->hl)
		d->hl(w, x, y, a != 0, d->data);
	return TRUE;
}

static void on_drag_leave(GtkWidget *w, GdkDragContext *ctx, guint time, Drop *d)
{
	(void)ctx;
	(void)time;
	if (d->hl)
		d->hl(w, 0, 0, FALSE, d->data);
	g_signal_stop_emission_by_name(w, "drag-leave");
}

static gboolean on_drag_drop(GtkWidget *w, GdkDragContext *ctx, int x, int y, guint time, Drop *d)
{
	d->x = x;
	d->y = y;
	d->dropping = TRUE;
	GdkAtom t = gtk_drag_dest_find_target(w, ctx, NULL);
	if (t == GDK_NONE) {
		gtk_drag_finish(ctx, FALSE, FALSE, time);
		return TRUE;
	}
	gtk_drag_get_data(w, ctx, t, time);
	return TRUE;
}

static void on_drag_received(GtkWidget *w, GdkDragContext *ctx, int x, int y, GtkSelectionData *data, guint info, guint time, Drop *d)
{
	(void)x;
	(void)y;
	(void)info;
	g_signal_stop_emission_by_name(w, "drag-data-received");
	GList *files = dnd_files(data);
	if (!d->dropping) {
		g_list_free_full(d->peek, g_object_unref);
		d->peek = files;
		GdkDragAction a = drop_decide(w, d, ctx, files, NULL);
		gdk_drag_status(ctx, a, d->time);
		if (d->hl)
			d->hl(w, d->x, d->y, a != 0, d->data);
		return;
	}
	d->dropping = FALSE;
	GFile *dest = NULL;
	GdkDragAction a = files ? drop_decide(w, d, ctx, files, &dest) : 0;
	if (d->hl)
		d->hl(w, 0, 0, FALSE, d->data);
	if (a && dest) {
		GtkWidget *top = gtk_widget_get_toplevel(w);
		GtkWindow *parent = GTK_IS_WINDOW(top) ? GTK_WINDOW(top) : NULL;
		if (file_is_virtual(dest))
			ops_tag_drop(parent, files, dest);
		else if (file_is_trash(dest))
			ops_run(parent, OP_TRASH, files, NULL);
		else
			ops_run(parent, a == GDK_ACTION_MOVE ? OP_MOVE : OP_COPY, files, dest);
	}
	/* Never let the program the drag came from delete anything: moves are done here. */
	gtk_drag_finish(ctx, a != 0, FALSE, time);
	g_clear_object(&dest);
	g_list_free_full(files, g_object_unref);
	g_clear_object(&d->peek_ctx);
	g_list_free_full(d->peek, g_object_unref);
	d->peek = NULL;
}

void drop_setup(GtkWidget *w, GFile *(*dest)(GtkWidget *, int, int, gpointer),
		void (*highlight)(GtkWidget *, int, int, gboolean, gpointer), gpointer data)
{
	Drop *d = g_new0(Drop, 1);
	d->dest = dest;
	d->hl = highlight;
	d->data = data;
	g_object_set_data_full(G_OBJECT(w), "g4-drop", d, (GDestroyNotify)drop_free);
	gtk_drag_dest_set(w, 0, uri_targets, n_uri_targets, GDK_ACTION_COPY | GDK_ACTION_MOVE);
	g_signal_connect(w, "drag-motion", G_CALLBACK(on_drag_motion), d);
	g_signal_connect(w, "drag-leave", G_CALLBACK(on_drag_leave), d);
	g_signal_connect(w, "drag-drop", G_CALLBACK(on_drag_drop), d);
	g_signal_connect(w, "drag-data-received", G_CALLBACK(on_drag_received), d);
}

/* ---- Tags ---- */

static gboolean remove_tags(GFile *f, GError **err)
{
	const char *p = g_file_peek_path(f);
	if (!p)
		return g_file_set_attribute_string(f, TAGS_ATTR, "", 0, NULL, err);
	if (removexattr(p, "user.xdg.tags") == 0 || errno == ENODATA)
		return TRUE;
	int e = errno;
	g_set_error_literal(err, G_IO_ERROR, g_io_error_from_errno(e), g_strerror(e));
	return FALSE;
}

/* Puts tag on every file, or takes it off; other tags (and other programs' names for
 * them) stay as they are. */
void ops_set_tag(GtkWindow *parent, GList *files, int tag, gboolean on)
{
	if (tag < 0 || tag >= N_TAGS || !files)
		return;
	int n = g_list_length(files), k = 0;
	guint8 *masks = g_new0(guint8, n);
	GError *first = NULL;
	char *first_name = NULL;
	for (GList *l = files; l; l = l->next, k++) {
		GFile *f = l->data;
		GFileInfo *i = g_file_query_info(f, TAGS_ATTR, 0, NULL, NULL);
		char **names = tags_split(i ? g_file_info_get_attribute_string(i, TAGS_ATTR) : NULL);
		g_clear_object(&i);
		GPtrArray *keep = g_ptr_array_new();
		gboolean had = FALSE;
		for (char **p = names; *p; p++) {
			if (tag_index(*p) == tag) {
				if (had || !on)
					continue;   /* gone, or said twice ("Grey" and "Gray") */
				had = TRUE;
			}
			g_ptr_array_add(keep, *p);
		}
		if (on && !had)
			g_ptr_array_add(keep, (char *)tag_names[tag]);
		g_ptr_array_add(keep, NULL);
		char *value = tags_join((char **)keep->pdata);
		masks[k] = tags_from_string(value);
		GError *err = NULL;
		gboolean ok = *value ? g_file_set_attribute_string(f, TAGS_ATTR, value, 0, NULL, &err) : remove_tags(f, &err);
		if (ok)
			entries_set_tags(f, masks[k]);
		else if (!first) {
			first = err;
			first_name = file_display_name(f);
			err = NULL;
		}
		g_clear_error(&err);
		g_free(value);
		g_ptr_array_free(keep, TRUE);
		g_strfreev(names);
	}
	search_tags_changed(files, masks);
	if (first) {
		char *msg = g_strdup_printf(g_error_matches(first, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED) ? _("Tags can’t be kept on “%s”.")
													  : _("The tags of “%s” couldn’t be changed."),
					    first_name);
		show_error(parent, msg,
			   g_error_matches(first, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED)
				   ? _("The disk it is on has no room for them: its kind of file system doesn’t keep extended attributes.")
				   : first->message);
		g_free(msg);
		g_error_free(first);
		g_free(first_name);
	}
	g_free(masks);
}

void ops_tag_drop(GtkWindow *parent, GList *files, GFile *tag_place)
{
	ops_set_tag(parent, files, virtual_tag(tag_place), TRUE);
}

/* ---- Rotate Left ---- */

int media_jpeg_orientation(const char *path, goffset *where, gboolean *big_endian);

gboolean ops_can_rotate(Entry *e)
{
	if (!e || e->is_dir || e->is_link || !g_file_peek_path(e->file) || file_is_trash(e->file))
		return FALSE;
	if (!strcmp(e->type, "image/jpeg"))
		return have_jpegtran;
	return !strcmp(e->type, "image/png");
}

/* What jpegtran must do so the picture, as shown, turns left and needs no orientation
 * any more: by the EXIF orientation it had (1 to 8). */
static const char *const jpeg_turn[9][2] = {
	{"-rotate", "270"}, {"-rotate", "270"}, {"-transpose", NULL}, {"-rotate", "90"}, {"-transverse", NULL},
	{"-flip", "vertical"}, {NULL, NULL}, {"-flip", "horizontal"}, {"-rotate", "180"},
};

static gboolean run_jpegtran(const char *src, const char *dst, int orient, const char *edge, GError **err)
{
	const char *argv[12];
	int n = 0;
	argv[n++] = "jpegtran";
	argv[n++] = "-copy";
	argv[n++] = "all";
	argv[n++] = edge;
	if (jpeg_turn[orient][0]) {
		argv[n++] = jpeg_turn[orient][0];
		if (jpeg_turn[orient][1])
			argv[n++] = jpeg_turn[orient][1];
	}
	argv[n++] = "-outfile";
	argv[n++] = dst;
	argv[n++] = src;
	argv[n] = NULL;
	char *errout = NULL;
	int status = -1;
	if (!g_spawn_sync(NULL, (char **)argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL, NULL, NULL, NULL, &errout, &status, err))
		return FALSE;
	gboolean ok = g_spawn_check_wait_status(status, NULL);
	if (!ok)
		g_set_error(err, G_IO_ERROR, G_IO_ERROR_FAILED, "%s", errout && *errout ? g_strstrip(errout) : _("jpegtran couldn’t turn it."));
	g_free(errout);
	return ok;
}

/* Writes a JPEG's EXIF orientation (which must be there already). */
static gboolean set_orientation(const char *path, int value)
{
	goffset at = 0;
	gboolean be = FALSE;
	if (media_jpeg_orientation(path, &at, &be) < 1 || at <= 0)
		return FALSE;
	FILE *f = fopen(path, "r+b");
	if (!f)
		return FALSE;
	unsigned char v[2] = {be ? 0 : (unsigned char)value, be ? (unsigned char)value : 0};
	gboolean ok = fseeko(f, at, SEEK_SET) == 0 && fwrite(v, 1, 2, f) == 2;
	return fclose(f) == 0 && ok;
}

/* The orientation that shows a picture turned left from how orientation o shows it. */
static const int turned_left[9] = {8, 8, 5, 6, 7, 4, 1, 2, 3};

static gboolean png_deep(const char *path)
{
	guint8 h[26] = {0};
	FILE *f = fopen(path, "rb");
	if (!f)
		return FALSE;
	size_t n = fread(h, 1, sizeof h, f);
	fclose(f);
	return n == sizeof h && !memcmp(h + 12, "IHDR", 4) && h[24] > 8;
}

static gboolean rotate_one(const char *path, const char *type, GError **err)
{
	struct stat st;
	if (stat(path, &st) < 0) {
		int e = errno;
		g_set_error_literal(err, G_IO_ERROR, g_io_error_from_errno(e), g_strerror(e));
		return FALSE;
	}
	char *dir = g_path_get_dirname(path), *base = g_path_get_basename(path);
	char *tmpl = g_strdup_printf("%s/.%s.turning-XXXXXX", dir, base);
	int fd = g_mkstemp_full(tmpl, O_RDWR | O_CLOEXEC, 0600);
	gboolean ok = fd >= 0;
	if (!ok) {
		int e = errno;
		g_set_error(err, G_IO_ERROR, g_io_error_from_errno(e), _("A copy couldn’t be made beside it: %s"), g_strerror(e));
	} else
		close(fd);
	if (ok && !strcmp(type, "image/jpeg")) {
		int o = CLAMP(media_jpeg_orientation(path, NULL, NULL), 0, 8);
		if (run_jpegtran(path, tmpl, o, "-perfect", NULL)) {
			if (o > 1)
				set_orientation(tmpl, 1);   /* the copy kept the old one: it is upright now */
		} else if (o >= 1) {
			/* Its size isn't a whole number of blocks, so the blocks can't all be moved;
			 * but it says which way up it goes, and that alone changes: nothing lost. */
			GFile *from = g_file_new_for_path(path), *to = g_file_new_for_path(tmpl);
			ok = g_file_copy(from, to, G_FILE_COPY_OVERWRITE, NULL, NULL, NULL, err) && set_orientation(tmpl, turned_left[o]);
			g_object_unref(from);
			g_object_unref(to);
		} else
			/* Neither: the part blocks at the edges go, as every lossless turn must. */
			ok = run_jpegtran(path, tmpl, o, "-trim", err);
	} else if (ok) {
		if (png_deep(path)) {
			g_set_error_literal(err, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
					    _("It has 16 bits a colour, and turning it here would lose half of them."));
			ok = FALSE;
		}
		GdkPixbuf *pb = ok ? gdk_pixbuf_new_from_file(path, err) : NULL;
		GdkPixbuf *r = pb ? gdk_pixbuf_rotate_simple(pb, GDK_PIXBUF_ROTATE_COUNTERCLOCKWISE) : NULL;
		ok = r && gdk_pixbuf_save(r, tmpl, "png", err, NULL);
		g_clear_object(&pb);
		g_clear_object(&r);
	}
	if (ok) {
		chmod(tmpl, st.st_mode & 07777);
		GFile *from = g_file_new_for_path(tmpl), *to = g_file_new_for_path(path);
		ok = g_file_move(from, to, G_FILE_COPY_OVERWRITE | G_FILE_COPY_NO_FALLBACK_FOR_MOVE, NULL, NULL, NULL, err);
		/* A second turn within the same second must still look changed (previews go by
		 * the time to the second). */
		GFileInfo *i = ok ? g_file_query_info(to, G_FILE_ATTRIBUTE_TIME_MODIFIED, 0, NULL, NULL) : NULL;
		if (i && (gint64)g_file_info_get_attribute_uint64(i, G_FILE_ATTRIBUTE_TIME_MODIFIED) <= (gint64)st.st_mtime)
			g_file_set_attribute_uint64(to, G_FILE_ATTRIBUTE_TIME_MODIFIED, (guint64)st.st_mtime + 1, 0, NULL, NULL);
		g_clear_object(&i);
		g_object_unref(from);
		g_object_unref(to);
	}
	if (!ok && fd >= 0)
		g_remove(tmpl);   /* only the copy made here */
	g_free(tmpl);
	g_free(dir);
	g_free(base);
	return ok;
}

typedef struct {
	GPtrArray *paths, *types;
	GString *errors;
	GtkWindow *parent;
} Turn;

static void turn_thread(GTask *t, gpointer src, gpointer data, GCancellable *c)
{
	(void)src;
	(void)c;
	Turn *j = data;
	for (guint i = 0; i < j->paths->len; i++) {
		GError *err = NULL;
		if (!rotate_one(j->paths->pdata[i], j->types->pdata[i], &err)) {
			char *name = g_filename_display_basename(j->paths->pdata[i]);
			g_string_append_printf(j->errors, "%s%s: %s", j->errors->len ? "\n" : "", name, err ? err->message : "");
			g_free(name);
		}
		g_clear_error(&err);
	}
	g_task_return_boolean(t, TRUE);
}

static void turn_done(GObject *src, GAsyncResult *res, gpointer p)
{
	(void)src;
	(void)res;
	Turn *j = p;
	if (j->errors->len)
		show_error(j->parent, _("Some pictures couldn’t be turned."), j->errors->str);
	if (j->parent)
		g_object_remove_weak_pointer(G_OBJECT(j->parent), (gpointer *)&j->parent);
	g_ptr_array_unref(j->paths);
	g_ptr_array_unref(j->types);
	g_string_free(j->errors, TRUE);
	g_free(j);
}

/* Entries, as the views give them: only those that can be turned are. */
void ops_rotate_left(GtkWindow *parent, GList *entries)
{
	Turn *j = g_new0(Turn, 1);
	j->paths = g_ptr_array_new_with_free_func(g_free);
	j->types = g_ptr_array_new();
	j->errors = g_string_new(NULL);
	for (GList *l = entries; l; l = l->next) {
		Entry *e = l->data;
		if (!ops_can_rotate(e))
			continue;
		g_ptr_array_add(j->paths, g_file_get_path(e->file));
		g_ptr_array_add(j->types, (gpointer)e->type);
	}
	j->parent = parent;
	if (parent)
		g_object_add_weak_pointer(G_OBJECT(parent), (gpointer *)&j->parent);
	GTask *t = g_task_new(NULL, NULL, turn_done, j);
	g_task_set_task_data(t, j, NULL);
	g_task_run_in_thread(t, turn_thread);
	g_object_unref(t);
}
