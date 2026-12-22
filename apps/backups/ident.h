/* SPDX-License-Identifier: GPL-2.0-or-later */
/* ident.h: which disk a name like /dev/sdb stands for just now. The kernel gives a name
 * out again: unplug one stick, put in another, and the second is /dev/sdb too. So Disk
 * Utility notes a disk's identity when it shows it, and it and its helper compare it with
 * the disk there just before each change. libc only: the helper includes this as well.
 *
 *   DISKSEQ:BYTES:SERIAL              a disk (DISKSEQ: the kernel counts every disk, and
 *                                     every card or disc put in, and never reuses a number)
 *   DISKSEQ::SERIAL                   a disc drive (its size changes as a disc is burned)
 *   DISKSEQ:BYTES:SERIAL@START+SIZE   a partition, in 512-byte sectors */
#ifndef DU_IDENT_H
#define DU_IDENT_H
#include <ctype.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>

#define IDENT_MAX 320

/* The first line of dir/name, without the spaces around it. */
static __attribute__((unused)) bool ident_read(const char *dir, const char *name, char *out, size_t n)
{
	char p[PATH_MAX + 32];
	snprintf(p, sizeof p, "%s/%s", dir, name);
	out[0] = 0;
	FILE *f = fopen(p, "re");
	if (!f)
		return false;
	bool ok = fgets(out, (int)n, f) != NULL;
	fclose(f);
	size_t a = strspn(out, " \t"), l = strlen(out);
	while (l > a && isspace((unsigned char)out[l - 1]))
		l--;
	memmove(out, out + a, l - a);
	out[l - a] = 0;
	return ok && out[0];
}

/* What the device at path is now, in out; false if there's none. */
static __attribute__((unused)) bool ident_of(const char *path, char *out, size_t n)
{
	struct stat st;
	out[0] = 0;
	if (lstat(path, &st))
		return false;
#if defined TEST_DIR || defined TEST_HOOKS
	/* A test build's stand-in disc drive is a file. */
	if (S_ISREG(st.st_mode)) {
		snprintf(out, n, "file-%llu", (unsigned long long)st.st_ino);
		return true;
	}
#endif
	if (!S_ISBLK(st.st_mode))
		return false;
	char link[64], dir[PATH_MAX], part[80] = "", num[32], size[32], seq[32], serial[128] = "";
	snprintf(link, sizeof link, "/sys/dev/block/%u:%u", major(st.st_rdev), minor(st.st_rdev));
	if (!realpath(link, dir))
		return false;
	if (ident_read(dir, "partition", num, sizeof num)) {
		if (!ident_read(dir, "start", num, sizeof num) || !ident_read(dir, "size", size, sizeof size))
			return false;
		snprintf(part, sizeof part, "@%s+%s", num, size);
		char *slash = strrchr(dir, '/');
		if (!slash)
			return false;
		*slash = 0;
	}
	if (!ident_read(dir, "size", size, sizeof size) || !ident_read(dir, "diskseq", seq, sizeof seq))
		return false;
	const char *base = strrchr(dir, '/');
	if (base && !strncmp(base, "/sr", 3))
		size[0] = 0;
	else
		snprintf(size, sizeof size, "%llu", strtoull(size, NULL, 10) * 512ULL);
	/* The serial number: the disk's own, or that of what it's plugged in as (a USB stick's) */
	char dev[PATH_MAX], at[PATH_MAX + 16];
	snprintf(at, sizeof at, "%s/device", dir);
	if (realpath(at, dev))
		while (strlen(dev) > strlen("/sys/devices") && !ident_read(dev, "serial", serial, sizeof serial))
			*strrchr(dev, '/') = 0;
	for (char *c = serial; *c; c++)
		if (!isalnum((unsigned char)*c) && !strchr("._-", *c))
			*c = '_';
	int l = snprintf(out, n, "%s:%s:%s%s", seq, size, serial, part);
	if (l < 0 || (size_t)l >= n) {
		out[0] = 0;
		return false;
	}
	return true;
}

/* Whether the device at path is still the one noted as ident. resized: its size as a
 * partition may have changed since (Disk Utility just resized it), its start not. */
static __attribute__((unused)) bool ident_same(const char *path, const char *ident, bool resized)
{
	char now[IDENT_MAX];
	if (!ident || !*ident || !ident_of(path, now, sizeof now))
		return false;
	if (!resized)
		return !strcmp(now, ident);
	const char *at = strchr(ident, '@'), *plus = at ? strchr(at, '+') : NULL;
	return plus && !strncmp(now, ident, (size_t)(plus - ident) + 1);
}
#endif
