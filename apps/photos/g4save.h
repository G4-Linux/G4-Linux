/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Saving over a file someone has, so that it's either the new one, whole, or still the old one: whatever fails
 * (a full disk, a crash, the battery), and whatever failed is told. The new one is written beside the old,
 * then:
 *
 *   char *tmp = g4_save_begin(dest, &err);       a name beside it to write to (NULL: it can't be saved there)
 *   ...write tmp...
 *   if (written) ok = g4_save_commit(tmp, dest, &err); else g4_save_abandon(tmp);        (both free tmp)
 *
 *   g4_save_data(dest, data, len, &err)          all of it, for something in memory
 *
 * The old file's permissions, group and extended attributes are kept. A link is followed: the file it leads to is
 * replaced, not the link. A locked (read-only) file, and one that belongs to someone else, is refused. (A
 * file with a second name, a hard link: the other name keeps the old contents.)
 */
#pragma once
#include <errno.h>
#include <fcntl.h>
#include <gio/gio.h>
#include <signal.h>
#include <stdio.h>
#include <time.h>
#include <glib/gstdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/xattr.h>
#include <unistd.h>
#include "g4tr.h"

static inline gboolean g4_save_fail(GError **err, int e)
{
	if (err && *err)
		return FALSE;
	const char *why = e == ENOSPC || e == EDQUOT ? _("The disk is full.")
			: e == EROFS		     ? _("This disk can only be read.")
			: e == EACCES || e == EPERM  ? _("You can't change this file, or save in its folder.")
						     : g_strerror(e);
	g_set_error_literal(err, G_IO_ERROR, g_io_error_from_errno(e), why);
	return FALSE;
}

/* What DEST is really called (through links), whether or not it's there yet. */
static inline char *g4_save_real(const char *dest)
{
	char *r = realpath(dest, NULL);
	char *out = g_strdup(r ? r : dest);
	free(r);
	return out;
}

static inline char *g4_save_begin(const char *dest, GError **err)
{
	g_autofree char *real = g4_save_real(dest);
	struct stat st;
	if (stat(real, &st) == 0) {
		if (!S_ISREG(st.st_mode) || access(real, W_OK) || (st.st_uid != geteuid() && geteuid() != 0)) {
			g4_save_fail(err, EACCES);
			return NULL;
		}
	}
	g_autofree char *dir = g_path_get_dirname(real), *base = g_path_get_basename(real);
	/* (its ending stays: some writers go by it. A long name is cut, so the whole isn't too long.) */
	const char *dot = strrchr(base, '.');
	g_autofree char *name = g_strdup_printf(".g4-saving-%d-%08x%.20s", (int)getpid(), g_random_int(), dot ? dot : "");
	char *tmp = g_build_filename(dir, name, NULL);
	int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
	if (fd < 0) {
		g4_save_fail(err, errno);
		g_free(tmp);
		return NULL;
	}
	close(fd);
	return tmp;
}

static inline void g4_save_abandon(char *tmp)
{
	if (tmp)
		g_unlink(tmp);
	g_free(tmp);
}

static inline gboolean g4_save_commit(char *tmp, const char *dest, GError **err)
{
	g_autofree char *real = g4_save_real(dest);
	struct stat st;
	gboolean had = stat(real, &st) == 0;
	int e = 0, fd = open(tmp, O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		e = errno;
	} else {
		if (had) {
			char names[4096], value[4096];
			ssize_t n = listxattr(real, names, sizeof names);
			for (char *a = names; n > 0 && a < names + n; a += strlen(a) + 1) {
				ssize_t v = getxattr(real, a, value, sizeof value);
				if (v >= 0 && fsetxattr(fd, a, value, (size_t)v, 0) != 0)
					continue;       /* (one of the system's own) */
			}
			struct stat now;
			if (fstat(fd, &now) == 0 && now.st_gid != st.st_gid && fchown(fd, (uid_t)-1, st.st_gid) != 0)
				st.st_mode &= ~(mode_t)070;    /* (not a group it wasn't for) */
			if (fchmod(fd, st.st_mode & 07777) != 0)
				e = errno;
		} else {
			mode_t m = umask(022);
			umask(m);
			fchmod(fd, 0666 & ~m);
		}
		/* (a full disk may only be found now, when it's really written) */
		if (!e && fsync(fd) != 0)
			e = errno;
		if (close(fd) != 0 && !e)
			e = errno;
	}
	if (!e && rename(tmp, real) != 0)
		e = errno;
	if (e) {
		g4_save_abandon(tmp);
		return g4_save_fail(err, e);
	}
	g_free(tmp);
	g_autofree char *dir = g_path_get_dirname(real);
	int d = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (d >= 0) {
		fsync(d);        /* (so the new name outlasts the battery too) */
		close(d);
	}
	return TRUE;
}

static inline gboolean g4_save_data(const char *dest, const void *data, gssize len, GError **err)
{
	char *tmp = g4_save_begin(dest, err);
	if (!tmp)
		return FALSE;
	const char *p = data;
	gsize left = len < 0 ? strlen(p) : (gsize)len;
	int e = 0, fd = open(tmp, O_WRONLY | O_CLOEXEC);
	if (fd < 0)
		e = errno;
	while (!e && left) {
		ssize_t n = write(fd, p, left);
		if (n < 0 && errno != EINTR)
			e = errno;
		else if (n > 0)
			p += n, left -= (gsize)n;
	}
	if (fd >= 0 && close(fd) != 0 && !e)
		e = errno;
	if (e) {
		g4_save_abandon(tmp);
		return g4_save_fail(err, e);
	}
	return g4_save_commit(tmp, dest, err);
}

/* For a library that writes TMP itself and doesn't say when a write fell short: called after it (and best before
 * it too). TMP could still grow by MORE bytes, so what was written had room. */
static inline gboolean g4_save_room(const char *tmp, goffset more, GError **err)
{
	struct stat st;
	int fd = open(tmp, O_WRONLY | O_CLOEXEC);
	if (fd < 0)
		return g4_save_fail(err, errno);
	int e = 0;
	if (fstat(fd, &st) != 0)
		e = errno;
	else if ((e = posix_fallocate(fd, st.st_size, more)) == 0 && ftruncate(fd, st.st_size) != 0)
		e = errno;
	close(fd);
	return e ? g4_save_fail(err, e == EFBIG ? ENOSPC : e) : TRUE;
}

/* A copy left by a save that was cut short (killed, or the power went)? Its program is gone and it isn't new. */
static inline gboolean g4_save_leftover(const char *name, const struct stat *st)
{
	int pid = 0;
	if (sscanf(name, ".g4-saving-%d-", &pid) != 1 || pid <= 0 || st->st_uid != geteuid())
		return FALSE;
	return time(NULL) - st->st_mtime > 600 && (pid == getpid() || (kill(pid, 0) != 0 && errno == ESRCH));
}
