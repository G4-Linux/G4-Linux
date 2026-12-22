/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Where photos and videos go: a photo to ~/Pictures/Photos/YEAR/MONTH, where Photos puts
 * what it imports, so it's in the library by its day; a video to ~/Videos. */
#include "camera.h"
#include "g4save.h"

#include <stdio.h>
#include <sys/statvfs.h>
#include "g4tr.h"

char *save_path(gboolean video, gint64 when, GError **error)
{
	g_autoptr(GDateTime) d = g_date_time_new_from_unix_local(when);
	const char *root = g_get_user_special_dir(video ? G_USER_DIRECTORY_VIDEOS : G_USER_DIRECTORY_PICTURES);
	g_autofree char *base = root ? g_strdup(root) : g_build_filename(g_get_home_dir(), video ? "Videos" : "Pictures", NULL);
	g_autofree char *sub = video ? g_strdup("") : g_date_time_format(d, "Photos/%Y/%m");
	g_autofree char *dir = g_build_filename(base, sub, NULL);
	if (g_mkdir_with_parents(dir, 0755) < 0) {
		g4_save_fail(error, errno);
		return NULL;
	}
	g_autofree char *day = g_date_time_format(d, "%Y-%m-%d"), *hour = g_date_time_format(d, "%H.%M.%S"); /* no-tr */
	/* TR: a file's name: the day (2026-12-22) and the time (15.05.09) */
	g_autofree char *base_name = g_strdup_printf(video ? _("Video %s at %s") : _("Photo %s at %s"), day, hour);
	g_strdelimit(base_name, "/", '-');
	for (int n = 1; n < 10000; n++) {
		g_autofree char *more = n > 1 ? g_strdup_printf(" %d", n) : g_strdup("");
		g_autofree char *name = g_strdup_printf("%s%s.%s", base_name, more, video ? "mov" : "jpg");
		char *path = g_build_filename(dir, name, NULL);
		if (!g_file_test(path, G_FILE_TEST_EXISTS))
			return path;
		g_free(path);
	}
	g4_save_fail(error, EEXIST);
	return NULL;
}

/* ---- Videos ---- */

static char *videos_dir(void)
{
	const char *root = g_get_user_special_dir(G_USER_DIRECTORY_VIDEOS);
	return root ? g_strdup(root) : g_build_filename(g_get_home_dir(), "Videos", NULL);
}

goffset video_room(void)
{
	g_autofree char *d = videos_dir();
	struct statvfs v;
	return statvfs(d, &v) == 0 ? (goffset)v.f_bavail * (goffset)v.f_frsize : G_MAXINT64;
}

char *video_begin(const char *path, GError **error) { return g4_save_begin(path, error); }

/* Its boxes, one after another: there must be an index (moov) that isn't cut off, and pictures (mdat). */
gboolean video_whole(const char *file)
{
	FILE *f = fopen(file, "rbe");
	if (!f)
		return FALSE;
	guint8 h[8];
	gboolean moov = FALSE, mdat = FALSE;
	goffset at = 0, end = fseeko(f, 0, SEEK_END) == 0 ? ftello(f) : 0;
	while (at + 8 <= end && fseeko(f, at, SEEK_SET) == 0 && fread(h, 1, 8, f) == 8) {
		guint32 four;
		memcpy(&four, h, 4);
		guint64 n = GUINT32_FROM_BE(four);
		if (n == 1) {                   /* (a longer number follows) */
			if (fread(&n, 1, 8, f) != 8)
				break;
			n = GUINT64_FROM_BE(n);
		}
		gboolean is_moov = !memcmp(h + 4, "moov", 4), is_mdat = !memcmp(h + 4, "mdat", 4);
		if (is_mdat && at + 16 < end)
			mdat = TRUE;
		if (n == 0 && is_mdat)          /* (never finished: it goes on to the end) */
			break;
		if (n < 8 || n > (guint64)(end - at))
			break;
		moov |= is_moov && n > 200;
		at += (goffset)n;
	}
	fclose(f);
	return moov && mdat;
}

gboolean video_finish(char *file, const char *path, GError **error)
{
	if (video_whole(file))
		return g4_save_commit(file, path, error);
	g4_save_abandon(file);
	g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, _("It wasn’t written whole, and can’t be played."));
	return FALSE;
}

int video_rescue(void)
{
	g_autofree char *dir = videos_dir();
	GDir *d = g_dir_open(dir, 0, NULL);
	const char *n;
	int kept = 0;
	while (d && (n = g_dir_read_name(d))) {
		struct stat st;
		int pid = 0;
		g_autofree char *p = g_build_filename(dir, n, NULL);
		if (!g_str_has_suffix(n, ".mov") || sscanf(n, ".g4-saving-%d-", &pid) != 1 || pid <= 0 || pid == getpid() ||
		    lstat(p, &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != geteuid() || kill(pid, 0) == 0 || errno != ESRCH)
			continue;
		g_autofree char *to = video_whole(p) ? save_path(TRUE, st.st_mtime, NULL) : NULL;
		if (to)
			kept += g4_save_commit(g_strdup(p), to, NULL);
		else if (g4_save_leftover(n, &st))
			unlink(p);
	}
	if (d)
		g_dir_close(d);
	return kept;
}

/* ---- EXIF: a small TIFF, big-endian ("MM") whatever the processor ---- */

static void be16(GByteArray *a, guint v) { guint8 b[2] = {(guint8)(v >> 8), (guint8)v}; g_byte_array_append(a, b, 2); }
static void be32(GByteArray *a, guint32 v) { be16(a, v >> 16); be16(a, v & 0xffff); }

static void entry(GByteArray *a, guint tag, guint type, guint32 count, guint32 value)
{
	be16(a, tag);
	be16(a, type);
	be32(a, count);
	if (type == 3) {                /* (a short sits in the first half) */
		be16(a, value);
		be16(a, 0);
	} else {
		be32(a, value);
	}
}

guint8 *exif_make(int w, int h, gint64 when, gsize *len)
{
	static const char make[] = "G4 Linux", model[] = "Camera";     /* no-tr */
	g_autoptr(GDateTime) d = g_date_time_new_from_unix_local(when);
	g_autofree char *date = g_date_time_format(d, "%Y:%m:%d %H:%M:%S");     /* no-tr: 19 letters and a nought */
	g_autofree char *zone = g_date_time_format(d, "%:z");                    /* 6 and a nought */
	GByteArray *t = g_byte_array_new();
	const guint32 ifd0 = 8, n0 = 5, data0 = ifd0 + 2 + n0 * 12 + 4;
	const guint32 at_make = data0, at_model = at_make + 10, at_date = at_model + 8, ifd1 = at_date + 20;
	const guint32 n1 = 6, at_zone = ifd1 + 2 + n1 * 12 + 4;
	g_byte_array_append(t, (const guint8 *)"MM\0\52", 4);
	be32(t, ifd0);
	be16(t, n0);
	entry(t, 0x010f, 2, sizeof make, at_make);
	entry(t, 0x0110, 2, sizeof model, at_model);
	entry(t, 0x0112, 3, 1, 1);
	entry(t, 0x0132, 2, 20, at_date);
	entry(t, 0x8769, 4, 1, ifd1);
	be32(t, 0);
	g_byte_array_append(t, (const guint8 *)make, sizeof make);
	be16(t, 0);
	g_byte_array_set_size(t, at_make + 10);
	g_byte_array_append(t, (const guint8 *)model, sizeof model);
	guint8 z = 0;
	g_byte_array_append(t, &z, 1);
	g_byte_array_append(t, (const guint8 *)date, 20);
	be16(t, n1);
	entry(t, 0x9000, 7, 4, 0x30323331);     /* "0231" */
	entry(t, 0x9003, 2, 20, at_date);
	entry(t, 0x9004, 2, 20, at_date);
	entry(t, 0x9011, 2, 7, at_zone);
	entry(t, 0xa002, 4, 1, (guint32)w);
	entry(t, 0xa003, 4, 1, (guint32)h);
	be32(t, 0);
	g_byte_array_append(t, (const guint8 *)zone, 7);
	g_byte_array_append(t, &z, 1);
	GByteArray *a = g_byte_array_new();
	g_byte_array_append(a, (const guint8 *)"\xff\xe1", 2);
	be16(a, t->len + 8);
	g_byte_array_append(a, (const guint8 *)"Exif\0", 6);
	g_byte_array_append(a, t->data, t->len);
	g_byte_array_unref(t);
	*len = a->len;
	return g_byte_array_free(a, FALSE);
}

gboolean save_photo(const char *path, const Pic *p, gint64 when, GError **error)
{
	gsize n, xn;
	guint8 *j = pic_to_jpeg(p, 92, &n);
	if (!j)
		return g4_save_fail(error, ENOMEM);
	g_autofree guint8 *x = exif_make(p->w, p->h, when, &xn);
	g_autoptr(GByteArray) a = g_byte_array_sized_new((guint)(n + xn));
	/* After the start mark, and in place of JFIF's own header: EXIF comes first. */
	gsize skip = 2;
	if (n > 6 && j[2] == 0xff && j[3] == 0xe0)
		skip += 2 + ((gsize)j[4] << 8 | j[5]);
	g_byte_array_append(a, j, 2);
	g_byte_array_append(a, x, (guint)xn);
	g_byte_array_append(a, j + MIN(skip, n), (guint)(n - MIN(skip, n)));
	free(j);
	return g4_save_data(path, a->data, a->len, error);
}
