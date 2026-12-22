/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Import, from a camera's card or a phone that mounts as a disk (it has a DCIM folder),
 * or any folder: its pictures in a grid, those already in the library dimmed. "Import All
 * New Items" (or the chosen ones) copies them into ~/Pictures/Photos/YYYY/MM, by when
 * each was taken, keeping their times, and adds them to the library as one import.
 *
 * Already in the library means the same contents: a picture on the card the same size as
 * one in the library is hashed (MD5), and the library's too (once: the index keeps it).
 * Pictures of a size the library hasn't got can't be the same, so most aren't read whole.
 * The copying hashes as it goes, so what's imported needs no reading again.
 *
 * What Photos doesn't take in (videos, RAW photos, pictures it can't read) is counted, and said: somebody will empty the card.
 *
 * Cards are found in /proc/self/mounts (mounted under /media, /run/media or /mnt, with a
 * DCIM folder), watched without polling: the kernel marks that file when mounts change.
 */
#include "photos.h"
#include "db.h"

#include <errno.h>
#include <fcntl.h>
#include <glib/gstdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>
#include "g4tr.h"

static GtkWidget *page, *head, *note, *btn_all, *btn_chosen, *bar, *cancel_btn, *progress;
static Grid *grid;
static GPtrArray *items;       /* Photo, owned */
static int others;             /* files on the card that can't be imported */
static gboolean partly;        /* some of the card couldn't be read: there may be more on it */
static char *source, *source_name;
static GCancellable *cancel;
static gboolean busy, closing;         /* photos are being copied; the window closes when that has stopped */

/* ---- Cards ---- */

GPtrArray *import_cards(void)
{
	GPtrArray *a = g_ptr_array_new_with_free_func(g_free);
	const char *test = g_getenv("G4_PHOTOS_CARDS");   /* (the tests': folders, by colons) */
	if (test) {
		g_auto(GStrv) v = g_strsplit(test, ":", -1);
		for (int i = 0; v[i]; i++)
			if (*v[i])
				g_ptr_array_add(a, g_strdup(v[i]));
		return a;
	}
	g_autofree char *text = NULL;
	if (!g_file_get_contents("/proc/self/mounts", &text, NULL, NULL))
		return a;
	g_auto(GStrv) lines = g_strsplit(text, "\n", -1);
	for (int i = 0; lines[i]; i++) {
		g_auto(GStrv) f = g_strsplit(lines[i], " ", 4);
		if (g_strv_length(f) < 3)
			continue;
		/* (the mount point, with \040 for spaces) */
		g_autofree char *mp = g_strcompress(f[1]);
		if (!g_str_has_prefix(mp, "/media/") && !g_str_has_prefix(mp, "/run/media/") && !g_str_has_prefix(mp, "/mnt/"))
			continue;
		g_autofree char *dcim = g_build_filename(mp, "DCIM", NULL);
		if (g_file_test(dcim, G_FILE_TEST_IS_DIR))
			g_ptr_array_add(a, g_strdup(mp));
	}
	return a;
}

static void (*on_cards)(void);
static char *cards_were;

static char *cards_key(void)
{
	g_autoptr(GPtrArray) a = import_cards();
	g_ptr_array_add(a, NULL);
	return g_strjoinv("\n", (char **)a->pdata);
}

/* Something was mounted or unmounted (anything: a USB stick, a network share...): the
 * sidebar changes only if the cards did. */
static gboolean mounts_changed(GIOChannel *ch, GIOCondition c, gpointer u)
{
	(void)ch; (void)c; (void)u;
	char *now = cards_key();
	if (g_strcmp0(now, cards_were)) {
		g_free(cards_were);
		cards_were = now;
		if (on_cards)
			on_cards();
	} else
		g_free(now);
	return G_SOURCE_CONTINUE;
}

void import_watch(void (*changed)(void))
{
	on_cards = changed;
	cards_were = cards_key();
	if (g_getenv("G4_PHOTOS_CARDS"))
		return;   /* (the tests' own cards: nothing to watch) */
	int fd = open("/proc/self/mounts", O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return;
	GIOChannel *ch = g_io_channel_unix_new(fd);
	g_io_channel_set_close_on_unref(ch, TRUE);
	g_io_add_watch(ch, G_IO_PRI | G_IO_ERR, mounts_changed, NULL);
	g_io_channel_unref(ch);
}

/* ---- Reading a card ---- */

typedef struct {
	char *folder;
	GPtrArray *found;
	int others;
	gboolean partly;
} Read;

static gboolean ends_in(const char *name, const char *const *ends)
{
	const char *dot = strrchr(name, '.');
	for (int i = 0; dot && ends[i]; i++)
		if (!g_ascii_strcasecmp(dot + 1, ends[i]))
			return TRUE;
	return FALSE;
}

/* What a camera writes for itself, or beside a video: nobody will miss it */
static const char *const FOR_THE_CAMERA[] = {"thm", "ctg", "lrv", "lrf", "dsc", "xml", "dat", "ind", "int", "inp", "bin", "mrk", "db", "ini", NULL};
static const char *const VIDEOS[] = {"mts", "m2ts", "mp4", "mov", "avi", "mpg", "3gp", "mod", NULL};

/* The videos that some cameras keep beside DCIM, in folders of their own */
static const char *const VIDEO_FOLDERS[] = {"PRIVATE", "AVCHD", "MP_ROOT", "SD_VIDEO", NULL};

/* (A folder's list can break off at a bad place on the card, which g_dir_read_name() only tells by errno: that isn't its end.) */
static int videos_in(const char *dir, int depth, Read *r)
{
	g_autoptr(GError) e = NULL;
	GDir *d = depth <= 8 && !g_file_test(dir, G_FILE_TEST_IS_SYMLINK) ? g_dir_open(dir, 0, &e) : NULL;
	int k = 0;
	for (const char *n; d && (errno = 0, n = g_dir_read_name(d));) {
		g_autofree char *p = g_build_filename(dir, n, NULL);
		k += g_file_test(p, G_FILE_TEST_IS_DIR) ? videos_in(p, depth + 1, r) : ends_in(n, VIDEOS);
	}
	if (d ? errno : e && !g_error_matches(e, G_FILE_ERROR, G_FILE_ERROR_NOENT) && !g_error_matches(e, G_FILE_ERROR, G_FILE_ERROR_NOTDIR))
		r->partly = TRUE;
	if (d)
		g_dir_close(d);
	return k;
}

static void walk(const char *dir, Read *r, int depth)
{
	if (depth > 8)
		return;
	GDir *d = g_dir_open(dir, 0, NULL);
	if (!d) {
		r->partly = TRUE;
		return;
	}
	const char *n;
	while ((errno = 0, n = g_dir_read_name(d))) {
		if (n[0] == '.')
			continue;
		char *p = g_build_filename(dir, n, NULL);
		GStatBuf st;
		if (g_stat(p, &st) == 0) {
			if (S_ISDIR(st.st_mode))
				walk(p, r, depth + 1);
			else if (S_ISREG(st.st_mode) && st.st_size > 0) {
				Exif x;
				if (!image_is_picture(n) || !exif_read(p, &x)) {
					r->others += !ends_in(n, FOR_THE_CAMERA);
				} else {
					Photo *ph = photo_new();
					ph->path = p;
					p = NULL;
					ph->mtime = st.st_mtime;
					ph->size = st.st_size;
					ph->taken = x.taken ? x.taken : st.st_mtime;
					ph->orient = (guint8)x.orient;
					ph->w = x.orient >= 5 ? x.h : x.w;
					ph->h = x.orient >= 5 ? x.w : x.h;
					g_ptr_array_add(r->found, ph);
				}
			}
		} else if (errno == ENOENT) {
			r->others++;
		} else {
			r->partly = TRUE;      /* (it may be a folder) */
		}
		g_free(p);
	}
	if (errno)
		r->partly = TRUE;
	g_dir_close(d);
}

static int by_taken(gconstpointer a, gconstpointer b)
{
	const Photo *x = *(Photo *const *)a, *y = *(Photo *const *)b;
	return (x->taken > y->taken) - (x->taken < y->taken);
}

/* Already in the library? Only those the same size as one there are read. */
static gboolean is_dupe(Db *d, const Photo *p)
{
	GArray *same = db_same_size(d, p->size);
	gboolean dupe = FALSE;
	if (same->len) {
		g_autofree char *mine = file_md5(p->path);
		for (guint i = 0; mine && i < same->len && !dupe; i++) {
			g_autofree char *theirs = db_hash(d, g_array_index(same, gint64, i));
			dupe = theirs && !strcmp(theirs, mine);
		}
	}
	g_array_unref(same);
	return dupe;
}

static void read_thread(GTask *t, gpointer src, gpointer data, GCancellable *c)
{
	(void)src; (void)c;
	Read *r = data;
	r->found = g_ptr_array_new_with_free_func((GDestroyNotify)photo_free);
	g_autofree char *dcim = g_build_filename(r->folder, "DCIM", NULL);
	if (g_file_test(dcim, G_FILE_TEST_IS_DIR)) {
		walk(dcim, r, 0);
		for (int i = 0; VIDEO_FOLDERS[i]; i++) {
			g_autofree char *beside = g_build_filename(r->folder, VIDEO_FOLDERS[i], NULL);
			r->others += videos_in(beside, 0, r);
		}
	} else {
		walk(r->folder, r, 0);
	}
	g_ptr_array_sort(r->found, by_taken);
	Db *d = db_thread_open();
	for (guint i = 0; d && i < r->found->len; i++) {
		Photo *p = r->found->pdata[i];
		p->dupe = is_dupe(d, p);
	}
	db_thread_close(d);
	g_task_return_boolean(t, TRUE);
}

static void read_free(Read *r)
{
	g_free(r->folder);
	if (r->found)
		g_ptr_array_unref(r->found);
	g_free(r);
}

static int count_new(void)
{
	int n = 0;
	for (guint i = 0; items && i < items->len; i++)
		n += !((Photo *)items->pdata[i])->dupe;
	return n;
}

static void update_buttons(void)
{
	int fresh = count_new();
	g_autoptr(GPtrArray) sel = grid_selection(grid);
	int chosen = 0;
	for (guint i = 0; i < sel->len; i++)
		chosen += !((Photo *)sel->pdata[i])->dupe;
	g_autofree char *a = g_strdup_printf(_("Import All New Items (%d)"), fresh);
	g_autofree char *b = g_strdup_printf(_("Import %d Chosen"), chosen);
	gtk_button_set_label(GTK_BUTTON(btn_all), a);
	gtk_button_set_label(GTK_BUTTON(btn_chosen), b);
	gtk_widget_set_sensitive(btn_all, fresh > 0 && !busy);
	gtk_widget_set_visible(btn_chosen, chosen > 0);
	gtk_widget_set_sensitive(btn_chosen, !busy);
	GdkWindow *w = gtk_widget_get_window(btn_all);
	if (g_getenv("G4_PHOTOS_TEST") && w && gtk_widget_get_mapped(btn_all)) {
		/* (where its button is, for the tests' click) */
		int ox, oy, x, y;
		GtkAllocation a;
		gdk_window_get_origin(gtk_widget_get_window(main_window), &ox, &oy);
		gtk_widget_translate_coordinates(btn_all, main_window, 0, 0, &x, &y);
		gtk_widget_get_allocation(btn_all, &a);
		g_printerr("g4-photos: import button at %d,%d (%d new)\n", ox + x + a.width / 2, oy + y + a.height / 2, fresh);
	}
}

static char *others_words(const char *card, int n)
{
	return g_strdup_printf(P_("“%s” has %d other file that can’t be imported, such as a video or a RAW photo. To keep it, copy it with Files.",
				  "“%s” has %d other files that can’t be imported, such as videos and RAW photos. To keep them, copy them with Files.", n),
			       card, n);
}

/* (Said in place of the others, which it has them keep too, and of "in your library already": somebody empties the card after it) */
static char *partly_words(const char *card)
{
	return g_strdup_printf(_("Part of “%s” couldn’t be read, so it may have more photos than you see here. Keep everything that’s on it."), card);
}

static void show_items(void)
{
	int n = items ? (int)items->len : 0, fresh = count_new();
	g_autofree char *sub = !items ? g_strdup(_("Reading…"))
			       : n == 0 ? g_strdup(_("No photos here"))
			       : g_strdup_printf(P_("%d Item, %d New", "%d Items, %d New", n), n, fresh);
	grid_set(grid, items, G_SOURCE, source_name, sub);
	update_buttons();
	g_autofree char *more = partly ? partly_words(source_name) : others ? others_words(source_name, others) : NULL;
	gtk_label_set_text(GTK_LABEL(note), more ? more : n && !fresh ? _("Everything here is in your library already.") : "");
}

static void read_done(GObject *o, GAsyncResult *res, gpointer u)
{
	(void)o; (void)u;
	Read *r = g_task_get_task_data(G_TASK(res));
	if (g_strcmp0(r->folder, source))
		return;   /* (another card since) */
	if (items)
		g_ptr_array_unref(items);
	items = g_ptr_array_ref(r->found);
	others = r->others;
	partly = r->partly;
	show_items();
}

void import_open(const char *folder)
{
	char *again = g_strdup(folder);      /* (FOLDER may be source itself: the card read again after an import) */
	g_free(source);
	g_free(source_name);
	folder = source = again;
	/* A card's name: its folder's (a camera's EOS_DIGITAL, a phone's...). */
	g_autofree char *base = g_path_get_basename(folder);
	source_name = g_strdup(!strcmp(base, "DCIM") ? _("Camera") : base);
	if (items)
		g_ptr_array_unref(items);
	items = NULL;
	others = 0;
	partly = FALSE;
	show_items();
	Read *r = g_new0(Read, 1);
	r->folder = g_strdup(folder);
	GTask *t = g_task_new(NULL, NULL, read_done, NULL);
	g_task_set_task_data(t, r, (GDestroyNotify)read_free);
	g_task_run_in_thread(t, read_thread);
	g_object_unref(t);
}

/* ---- Importing ---- */

typedef struct {
	GPtrArray *photos;     /* Photo copies */
	char *source;
	gint64 import_id;
	int done, total, copied, failed, others;
	gboolean partly;
	char *error;
} Job;

static void job_free(Job *j)
{
	g_ptr_array_unref(j->photos);
	g_free(j->source);
	g_free(j->error);
	g_free(j);
}

/* Copies, hashing as it goes; the copy keeps the original's time. */
static char *copy_hashing(const char *from, const char *to, gint64 mtime, GCancellable *c, GError **err)
{
	int in = open(from, O_RDONLY | O_CLOEXEC);
	if (in < 0) {
		int e = errno;
		g_set_error_literal(err, G_IO_ERROR, g_io_error_from_errno(e), g_strerror(e));
		return NULL;
	}
	g_autofree char *part = g_strconcat(to, ".part", NULL);
	g_remove(part);    /* (left when the power went during an import: this photo could never be imported again) */
	int out = open(part, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
	if (out < 0) {
		int e = errno;
		close(in);
		g_set_error_literal(err, G_IO_ERROR, g_io_error_from_errno(e), g_strerror(e));
		return NULL;
	}
	GChecksum *sum = g_checksum_new(G_CHECKSUM_MD5);
	guint8 *buf = g_malloc(256 * 1024);
	gboolean ok = TRUE;
	for (;;) {
		if (g_cancellable_is_cancelled(c)) {
			ok = FALSE;
			break;
		}
		ssize_t n = read(in, buf, 256 * 1024);
		if (n < 0 && errno == EINTR)
			continue;
		if (n < 0) {
			int e = errno;
			g_set_error_literal(err, G_IO_ERROR, g_io_error_from_errno(e), g_strerror(e));
			ok = FALSE;
			break;
		}
		if (n == 0)
			break;
		g_checksum_update(sum, buf, n);
		for (ssize_t w = 0; w < n;) {
			ssize_t k = write(out, buf + w, (size_t)(n - w));
			if (k < 0 && errno == EINTR)
				continue;
			if (k <= 0) {
				int e = errno;
				g_set_error_literal(err, G_IO_ERROR, g_io_error_from_errno(e), g_strerror(e));
				ok = FALSE;
				break;
			}
			w += k;
		}
		if (!ok)
			break;
	}
	g_free(buf);
	close(in);
	int bad = fsync(out) < 0 ? errno : 0;
	if (close(out) < 0 && !bad)
		bad = errno;
	if (ok && bad) {
		g_set_error_literal(err, G_IO_ERROR, g_io_error_from_errno(bad), g_strerror(bad));
		ok = FALSE;
	}
	if (ok) {
		struct timespec ts[2] = {{.tv_nsec = UTIME_OMIT}, {.tv_sec = (time_t)mtime}};
		utimensat(AT_FDCWD, part, ts, 0);
		ok = g_rename(part, to) == 0;
		if (!ok) {
			int e = errno;
			g_set_error_literal(err, G_IO_ERROR, g_io_error_from_errno(e), g_strerror(e));
		}
	}
	if (!ok)
		g_remove(part);   /* only the copy made here */
	char *r = ok ? g_strdup(g_checksum_get_string(sum)) : NULL;
	g_checksum_free(sum);
	return r;
}

/* Where it goes: ~/Pictures/Photos/YYYY/MM/its name (with " 2"... if that's taken). */
static char *destination(const Photo *p)
{
	struct tm tm;
	time_t tt = (time_t)p->taken;
	localtime_r(&tt, &tm);
	g_autofree char *dir = g_strdup_printf("%s/Photos/%04d/%02d", library_root(), tm.tm_year + 1900, tm.tm_mon + 1);
	if (g_mkdir_with_parents(dir, 0755) < 0)
		return NULL;
	const char *name = photo_name(p);
	char *to = g_build_filename(dir, name, NULL);
	const char *dot = strrchr(name, '.');
	g_autofree char *stem = g_strndup(name, dot ? (gsize)(dot - name) : strlen(name));
	for (int n = 2; g_file_test(to, G_FILE_TEST_EXISTS) && n < 10000; n++) {
		g_free(to);
		g_autofree char *alt = g_strdup_printf("%s %d%s", stem, n, dot ? dot : "");
		to = g_build_filename(dir, alt, NULL);
	}
	return to;
}

typedef struct {
	int done, total;
} Step;

static gboolean step_shown(gpointer u)
{
	Step *s = u;
	if (s->total) {
		gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(progress), (double)s->done / s->total);
		g_autofree char *t = g_strdup_printf(_("Importing %d of %d…"), MIN(s->done + 1, s->total), s->total);
		gtk_progress_bar_set_text(GTK_PROGRESS_BAR(progress), t);
	}
	g_free(s);
	return G_SOURCE_REMOVE;
}

static void import_thread(GTask *t, gpointer src, gpointer data, GCancellable *c)
{
	(void)src;
	Job *j = data;
	Db *d = db_thread_open();
	if (!d) {
		j->error = g_strdup(_("The library couldn’t be opened."));
		g_task_return_boolean(t, FALSE);
		return;
	}
	j->import_id = db_import_begin(d, j->source);
	for (guint i = 0; i < j->photos->len && !g_cancellable_is_cancelled(c); i++) {
		Photo *p = j->photos->pdata[i];
		Step *s = g_new(Step, 1);
		*s = (Step){(int)i, (int)j->photos->len};
		g_idle_add(step_shown, s);
		/* (still not in the library: two of the same on the card, or imported meanwhile) */
		if (is_dupe(d, p))
			continue;
		g_autofree char *to = destination(p);
		GError *err = NULL;
		g_autofree char *md5 = to ? copy_hashing(p->path, to, p->mtime, c, &err) : NULL;
		if (!md5) {
			if (g_cancellable_is_cancelled(c)) {
				g_clear_error(&err);
				break;
			}
			j->failed++;
			if (!j->error)
				j->error = g_error_matches(err, G_IO_ERROR, G_IO_ERROR_NO_SPACE)
						   ? g_strdup(_("Your disk is full."))
						   : g_strdup_printf("“%s”: %s", photo_name(p), err ? err->message : _("Its folder in Pictures couldn’t be made."));
			g_clear_error(&err);
			continue;
		}
		Exif x;
		GStatBuf st;
		if (exif_read(to, &x) && g_stat(to, &st) == 0) {
			db_put_full(d, to, (gint64)st.st_mtime, (gint64)st.st_size, &x, j->import_id, md5);
			j->copied++;
		}
	}
	db_import_end(d, j->import_id, j->copied);
	db_thread_close(d);
	g_task_return_boolean(t, TRUE);
}

static void import_done(GObject *o, GAsyncResult *res, gpointer u)
{
	(void)o; (void)u;
	Job *j = g_task_get_task_data(G_TASK(res));
	busy = FALSE;
	gtk_widget_hide(bar);
	g_clear_object(&cancel);
	if (closing) {
		closing = FALSE;
		gtk_window_close(GTK_WINDOW(main_window));
		return;
	}
	/* (read again: those now in the library are dimmed, those that failed are still new) */
	if (source)
		import_open(source);
	if (j->copied)
		window_after_import(j->import_id);
	else
		update_buttons();
	g_autofree char *part = j->partly ? partly_words(j->source) : NULL;
	if (j->failed) {
		/* In a window of its own: whoever empties the card next has to know. */
		g_autofree char *what = g_strdup_printf(P_("%d photo wasn’t imported", "%d photos weren’t imported", j->failed), j->failed);
		g_autofree char *why = g_strdup_printf(P_("%s\n\nKeep it on the card until you’ve imported it.",
							  "%s\n\nKeep them on the card until you’ve imported them.", j->failed), j->error);
		g_autofree char *both = part ? g_strconcat(why, "\n\n", part, NULL) : NULL;
		window_alert(what, both ? both : why);
	} else if (j->error) {
		window_alert(_("The photos weren’t imported"), j->error);
	} else if (part && j->copied) {
		window_alert(_("Some photos may be missing"), part);
	} else if (j->others && j->copied) {
		g_autofree char *more = others_words(j->source, j->others);
		window_toast(more);
	}
}

static void start(gboolean chosen_only)
{
	if (busy || !items)
		return;
	g_autoptr(GPtrArray) sel = chosen_only ? grid_selection(grid) : NULL;
	GPtrArray *from = sel ? sel : items;
	Job *j = g_new0(Job, 1);
	j->photos = g_ptr_array_new_with_free_func((GDestroyNotify)photo_free);
	for (guint i = 0; i < from->len; i++) {
		const Photo *p = from->pdata[i];
		if (p->dupe)
			continue;
		Photo *c = photo_new();
		*c = *p;
		c->ref = 1;
		c->path = g_strdup(p->path);
		c->trash = NULL;
		g_ptr_array_add(j->photos, c);
	}
	if (!j->photos->len) {
		job_free(j);
		return;
	}
	/* Is there room for them? (and some to spare: the library and its thumbnails) */
	guint64 need = 50 << 20;
	for (guint i = 0; i < j->photos->len; i++)
		need += (guint64)((Photo *)j->photos->pdata[i])->size;
	struct statvfs v;
	guint64 room = !statvfs(library_root(), &v) ? (guint64)v.f_bavail * v.f_frsize : G_MAXUINT64;
	if (need > room) {
		g_autofree char *a = g_format_size(need), *b = g_format_size(room);
		g_autofree char *why = g_strdup_printf(_("They need %s, and your disk has %s free. Make some room, or choose fewer."), a, b);
		window_alert(_("There isn’t room for these photos"), why);
		job_free(j);
		return;
	}
	j->source = g_strdup(source_name);
	j->others = others;
	j->partly = partly;
	j->total = (int)j->photos->len;
	busy = TRUE;
	cancel = g_cancellable_new();
	gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(progress), 0);
	gtk_widget_show_all(bar);
	update_buttons();
	GTask *t = g_task_new(NULL, cancel, import_done, NULL);
	g_task_set_task_data(t, j, (GDestroyNotify)job_free);
	g_task_run_in_thread(t, import_thread);
	g_object_unref(t);
}

static void on_all(GtkButton *b, gpointer u)
{
	(void)b; (void)u;
	start(FALSE);
}

static void on_chosen(GtkButton *b, gpointer u)
{
	(void)b; (void)u;
	start(TRUE);
}

static void on_cancel(GtkButton *b, gpointer u)
{
	(void)b; (void)u;
	if (cancel)
		g_cancellable_cancel(cancel);
}

gboolean import_busy(void) { return busy; }

void import_stop_and_close(void)
{
	closing = TRUE;
	g_cancellable_cancel(cancel);
}

static void sel_changed(Grid *g)
{
	(void)g;
	update_buttons();
}

static void on_folder(GtkButton *b, gpointer u)
{
	(void)b; (void)u;
	GtkFileChooserNative *fc = gtk_file_chooser_native_new(_("Import From"), GTK_WINDOW(main_window),
							       GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER, _("Choose"), _("Cancel"));
	if (gtk_native_dialog_run(GTK_NATIVE_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
		g_autofree char *f = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
		if (f)
			import_open(f);
	}
	g_object_unref(fc);
}

GtkWidget *import_page(void)
{
	if (page)
		return page;
	page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	head = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	gtk_style_context_add_class(gtk_widget_get_style_context(head), "import-bar");
	GtkWidget *other = gtk_button_new_with_label(_("Other Folder…"));
	gtk_widget_set_tooltip_text(other, _("Import from a folder that isn’t a camera’s card"));
	g_signal_connect(other, "clicked", G_CALLBACK(on_folder), NULL);
	gtk_box_pack_start(GTK_BOX(head), other, FALSE, FALSE, 0);
	note = gtk_label_new("");
	gtk_label_set_xalign(GTK_LABEL(note), 0);
	gtk_label_set_ellipsize(GTK_LABEL(note), PANGO_ELLIPSIZE_END);
	gtk_label_set_line_wrap(GTK_LABEL(note), TRUE);
	gtk_label_set_lines(GTK_LABEL(note), 4);
	gtk_style_context_add_class(gtk_widget_get_style_context(note), "dim-label");
	gtk_box_pack_start(GTK_BOX(head), note, TRUE, TRUE, 0);
	btn_all = gtk_button_new_with_label(_("Import All New Items"));
	gtk_style_context_add_class(gtk_widget_get_style_context(btn_all), "suggested-action");
	g_signal_connect(btn_all, "clicked", G_CALLBACK(on_all), NULL);
	btn_chosen = gtk_button_new_with_label(_("Import Chosen"));
	g_signal_connect(btn_chosen, "clicked", G_CALLBACK(on_chosen), NULL);
	gtk_widget_set_no_show_all(btn_chosen, TRUE);
	gtk_box_pack_end(GTK_BOX(head), btn_all, FALSE, FALSE, 0);
	gtk_box_pack_end(GTK_BOX(head), btn_chosen, FALSE, FALSE, 0);
	/* (the words beside them can be three lines) */
	gtk_widget_set_valign(other, GTK_ALIGN_CENTER);
	gtk_widget_set_valign(btn_all, GTK_ALIGN_CENTER);
	gtk_widget_set_valign(btn_chosen, GTK_ALIGN_CENTER);
	gtk_box_pack_start(GTK_BOX(page), head, FALSE, FALSE, 0);
	bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	gtk_style_context_add_class(gtk_widget_get_style_context(bar), "import-bar");
	progress = gtk_progress_bar_new();
	gtk_progress_bar_set_show_text(GTK_PROGRESS_BAR(progress), TRUE);
	gtk_widget_set_valign(progress, GTK_ALIGN_CENTER);
	cancel_btn = gtk_button_new_with_label(_("Stop"));
	g_signal_connect(cancel_btn, "clicked", G_CALLBACK(on_cancel), NULL);
	gtk_box_pack_start(GTK_BOX(bar), progress, TRUE, TRUE, 0);
	gtk_box_pack_end(GTK_BOX(bar), cancel_btn, FALSE, FALSE, 0);
	gtk_widget_set_no_show_all(bar, TRUE);
	gtk_box_pack_start(GTK_BOX(page), bar, FALSE, FALSE, 0);
	grid = grid_new();
	GridCalls calls = {.changed = sel_changed};
	grid_set_calls(grid, &calls);
	gtk_box_pack_start(GTK_BOX(page), grid_widget(grid), TRUE, TRUE, 0);
	return page;
}
