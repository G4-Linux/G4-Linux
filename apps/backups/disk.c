/* SPDX-License-Identifier: GPL-2.0-or-later */
/* disk.c: which disks can hold backups, and mounting the one that does, privately.
 *
 * The disk is mounted again for g4-backup alone, in a mount namespace of its own: it doesn't matter whether
 * the desktop has it mounted, or where; nobody else sees the mount; and however g4-backup ends, the mount
 * goes with it. Nothing here formats, repairs or relabels anything. */
#include "engine.h"
#include "ident.h"

#include <sched.h>
#include <sys/mount.h>
#include <sys/statvfs.h>
#include <sys/sysmacros.h>

/* The kernel follows no link on the backup disk (Linux 5.10). A disk can be anyone's work, and a link in a backup is
 * something to copy, not a way to somewhere. (rsync reads links and follows them by itself: run.c's "alone".) */
#ifndef MS_NOSYMFOLLOW
#define MS_NOSYMFOLLOW 256
#endif

static dev_t attached;
static char attached_name[64];
Disk disk_used;

__attribute__((format(printf, 1, 2))) static char *slurp(const char *fmt, ...)
{
	char path[PATH_MAX];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(path, sizeof path, fmt, ap);
	va_end(ap);
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return NULL;
	char *b = xmalloc(16385);
	size_t n = 0;
	ssize_t r;
	while (n < 16384 && (r = read(fd, b + n, 16384 - n)) > 0)
		n += (size_t)r;
	close(fd);
	while (n && (b[n - 1] == '\n' || b[n - 1] == ' '))
		b[--n] = 0;
	return b;
}

/* udev's record: E:KEY=value, with \x20 and the like in the _ENC ones */
static void udev_value(const char *db, const char *key, char *out, size_t n)
{
	char *want = xasprintf("E:%s=", key);
	const char *p = db;
	out[0] = 0;
	while (p && strncmp(p, want, strlen(want)))
		p = (p = strchr(p, '\n')) ? p + 1 : NULL;
	if (p) {
		p += strlen(want);
		size_t o = 0;
		while (*p && *p != '\n' && o + 1 < n) {
			unsigned v;
			if (p[0] == '\\' && p[1] == 'x' && sscanf(p + 2, "%2x", &v) == 1) {
				out[o++] = (char)(v < 32 ? ' ' : v);
				p += 4;
			} else {
				out[o++] = *p++;
			}
		}
		out[o] = 0;
	}
	free(want);
}

/* The whole disk a device is on: sda for sda3 */
static char *whole(dev_t dev)
{
	char link[64], *real, *base = NULL;
	snprintf(link, sizeof link, "/sys/dev/block/%u:%u", major(dev), minor(dev));
	if (!major(dev) || !(real = realpath(link, NULL)))
		return NULL;
	char *part = xasprintf("%s/partition", real);
	if (!access(part, F_OK))
		*strrchr(real, '/') = 0;
	base = xstrdup(strrchr(real, '/') + 1);
	free(part);
	free(real);
	return base;
}

char *system_disk(void)
{
	struct stat st;
	return stat("/", &st) ? NULL : whole(st.st_dev);
}

/* The filesystem's own words, from the disk itself: udev's can be out of date */
static int ext_uuid(const char *dev, char *out)     /* (OUT: 37 at least) */
{
	unsigned char sb[1024];
	int fd = open(dev, O_RDONLY | O_CLOEXEC), ok = fd >= 0 && pread(fd, sb, sizeof sb, 1024) == (ssize_t)sizeof sb;
	if (fd >= 0)
		close(fd);
	if (!ok || sb[0x38] != 0x53 || sb[0x39] != 0xEF)
		return -1;
	for (int i = 0, o = 0; i < 16; i++)
		o += sprintf(out + o, "%s%02x", i == 4 || i == 6 || i == 8 || i == 10 ? "-" : "", sb[0x68 + i]);
	return 0;
}

/* Is udev's record of the disk with this identity? /dev/sdb's can still be of the stick that was there before. 1: yes;
 * 0: of another; -1: it doesn't say */
static int record_of(const char *db, const char *ident)
{
	static const char at[] = "S:disk/by-diskseq/";
	size_t n = strcspn(ident, ":");
	int r = -1;
	for (const char *p = db; n && p; p = (p = strchr(p, '\n')) ? p + 1 : NULL)
		if (!strncmp(p, at, sizeof at - 1)) {
			p += sizeof at - 1;
			if (!strncmp(p, ident, n) && (!p[n] || p[n] == '\n' || p[n] == '-'))
				return 1;
			r = 0;
		}
	return r;
}

/* (REAL: where /sys has it) */
static int external(const char *real)
{
	return strstr(real, "/usb") || strstr(real, "/fw") || strstr(real, "/firewire");
}

int disks_list(Disk **out)
{
	int n = 0;
	*out = NULL;
	struct stat root, home;
	char *sys = NULL;
	Strs homes = {0};              /* the disks with home folders on them, wherever those are */
	if (!stat("/", &root))
		sys = whole(root.st_dev);
	User *u;
	int nu = users_list(&u);
	for (int i = -1; i < nu; i++) {
		char *disk = stat(i < 0 ? P("/home") : u[i].home, &home) ? NULL : whole(home.st_dev);
		if (disk)
			strs_push(&homes, disk);
	}
	DIR *d = opendir("/sys/class/block");
	struct dirent *e;
	while (d && (e = readdir(d))) {
		const char *b = e->d_name;
		if (b[0] == '.' || !strncmp(b, "ram", 3) || !strncmp(b, "zram", 4) || !strncmp(b, "sr", 2) ||
		    (!TESTING && (!strncmp(b, "loop", 4) || !strncmp(b, "dm-", 3))))
			continue;
		/* (which disk it is, before anything's read about it, and again after) */
		char before[IDENT_MAX], after[IDENT_MAX], node[300];
		snprintf(node, sizeof node, "/dev/%s", b);
		ident_of(node, before, sizeof before);
		char *num = slurp("/sys/class/block/%s/dev", b), *db = num ? slurp("/run/udev/data/b%s", num) : NULL;
		char *size = slurp("/sys/class/block/%s/size", b);
		Disk k;
		memset(&k, 0, sizeof k);
		unsigned ma = 0, mi = 0;
		if (db && num && sscanf(num, "%u:%u", &ma, &mi) == 2) {
			udev_value(db, "ID_FS_TYPE", k.type, sizeof k.type);
			udev_value(db, "ID_FS_UUID", k.uuid, sizeof k.uuid);
			udev_value(db, "ID_FS_LABEL_ENC", k.label, sizeof k.label);
			if (!k.label[0])
				udev_value(db, "ID_FS_LABEL", k.label, sizeof k.label);
		}
		k.size = size ? strtoull(size, NULL, 10) * 512 : 0;
		if (k.type[0] && k.uuid[0] && k.size && strcmp(k.type, "swap")) {
			char *disk = whole(makedev(ma, mi)), link[300];
			snprintf(k.dev, sizeof k.dev, "/dev/%.50s", b);
			snprintf(link, sizeof link, "/sys/class/block/%s", b);
			char *real = realpath(link, NULL);
			k.external = real && external(real);
			int runs = disk && sys && !strcmp(disk, sys);
			k.is_system = runs;
			for (int i = 0; disk && i < homes.n; i++)
				k.is_system |= !strcmp(disk, homes.v[i]);
			char *vendor = slurp("/sys/class/block/%s/device/vendor", disk ? disk : b);
			char *model = slurp("/sys/class/block/%s/device/model", disk ? disk : b);
			snprintf(k.name, sizeof k.name, "%.40s%s%.80s", vendor && strcmp(vendor, "ATA") ? vendor : "",
				 vendor && strcmp(vendor, "ATA") ? " " : "", model ? model : "");
			free(vendor);
			free(model);
			free(real);
			free(disk);
			k.usable = !k.is_system && (!strcmp(k.type, "ext4") || !strcmp(k.type, "ext3"));
			if (k.is_system)
				snprintf(k.why, sizeof k.why, "%s A backup has to be on another one.",
					 runs ? "This is the disk your Mac runs from." : "There's a home folder on this disk.");
			else if (!k.usable)
				snprintf(k.why, sizeof k.why, "Its format can't keep backups. It would have to be erased first, which deletes "
					 "everything on it.");
			int same = ident_of(node, after, sizeof after) && !strcmp(before, after), of = same ? record_of(db, after) : 0;
			k.old_words = !of;
			snprintf(k.ident, sizeof k.ident, "%s", of == 1 ? after : "");
			*out = xrealloc(*out, sizeof k * (size_t)(n + 1));
			(*out)[n++] = k;
		}
		free(num);
		free(db);
		free(size);
	}
	if (d)
		closedir(d);
	free(sys);
	strs_free(&homes);
	return n;
}

int disk_find(const char *uuid, Disk *out)
{
	Disk *v;
	int n = disks_list(&v), found = 0;
	for (int i = 0; i < n; i++) {
		char own[64];
		if (strcasecmp(v[i].uuid, uuid) ||
		    (v[i].usable && geteuid() == 0 && (ext_uuid(v[i].dev, own) || strcasecmp(own, uuid))))
			continue;
		/* (a whole disk and a device made of it can both show the same filesystem: the tests' dm on loop) */
		if (TESTING && found && !strncmp(v[i].dev, "/dev/loop", 9))
			continue;
		if (TESTING && found && !strncmp(out->dev, "/dev/loop", 9))
			found = 0;
		*out = v[i];
		found++;
	}
	free(v);
	return found == 1 ? 0 : found ? -2 : -1;
}

/* ---- a view of its own of what's mounted, for the backup disk ---- */

/* The Mac's own list of what's mounted. Opened before there's a view of our own, it goes on being the Mac's. */
static int macs_mounts = -1;

FILE *mounts_open(void)
{
	int fd = macs_mounts < 0 ? -1 : fcntl(macs_mounts, F_DUPFD_CLOEXEC, 0);
	if (fd < 0)
		return fopen("/proc/self/mountinfo", "re");
	lseek(fd, 0, SEEK_SET);
	return fdopen(fd, "r");
}

/* A folder of the Mac's that this works in: the disk it's on is in use for as long as this runs, and can't be ejected
 * from under it (so what's opened here stays open). To be said before the backup disk is attached. */
static Strs kept;
void mounts_keep(const char *path)
{
	char *p = xstrdup(path), *slash, *real;
	while (open(p, O_PATH | O_CLOEXEC) < 0 && (slash = strrchr(p, '/')) && slash > p)
		*slash = 0;            /* (the folder may still have to be made) */
	if ((real = realpath(p, NULL)))
		strs_push(&kept, real);
	free(p);
}

/* And each disk that's mounted in it: what's put back in a home folder can belong on one */
void mounts_keep_in(const char *path)
{
	Mounted *m;
	char *real = realpath(path, NULL);
	int n = mounts_list(&m);
	mounts_keep(path);
	for (int i = 0; i < n && real; i++)
		if (under(m[i].at, real))
			mounts_keep(m[i].at);
	mounts_free(m, n);
	free(real);
}

/* A disk that somebody could eject or pull out: by where it's mounted, or by what it is */
static int comes_off(const Mounted *m, const Strs *homes)
{
	char link[64], *real;
	int r = under(m->at, "/run/media") || under(m->at, "/media") || under(m->at, "/mnt");
	for (int i = 0; i < homes->n; i++)
		r |= under(m->at, homes->v[i]);
	snprintf(link, sizeof link, "/sys/dev/block/%u:%u", major(m->dev), minor(m->dev));
	if (!r && (real = realpath(link, NULL))) {
		r = external(real) || strstr(real, "/virtual/");      /* (an image, say) */
		free(real);
	}
	return r && !strncmp(m->from, "/dev/", 5);
}

/* Every mount in our view is a copy. A disk that's ejected from the Mac wouldn't be let go of before this has ended, nor
 * all of what was copied to it written: so the copies of disks that aren't needed here go at once. (Where the Mac tells its
 * mounts to other views, they'd go with the Mac's. Not every Mac does.) */
static void disks_let_go(void)
{
	Mounted *m;
	User *u;
	Strs homes = {0};
	int n = mounts_list(&m), nu = users_list(&u);
	for (int i = 0; i < nu; i++) {
		char *real = u[i].gone ? NULL : realpath(u[i].home, NULL);
		strs_push(&homes, real ? real : xstrdup(u[i].home));
	}
	strs_add(&homes, "/home");
	for (int i = n - 1; i >= 0; i--) {
		int needed = !comes_off(m + i, &homes) || !m[i].at[1] || under(RUN_DIR, m[i].at) || under(STATE_DIR, m[i].at) ||
			     under("/usr/bin", m[i].at) || under("/usr/lib", m[i].at) || under("/var/log", m[i].at);
		for (int k = 0; k < SYSTEM_PATHS; k++)
			needed |= under(system_paths[k], m[i].at);
		/* (nor a second mount of a disk that's in use anyway) */
		struct stat st;
		for (int k = 0; k < homes.n; k++)
			needed |= under(homes.v[k], m[i].at) || (!stat(homes.v[k], &st) && st.st_dev == m[i].dev);
		for (int k = 0; k < kept.n; k++)
			needed |= under(kept.v[k], m[i].at) || (!stat(kept.v[k], &st) && st.st_dev == m[i].dev);
		char p[40];
		int fd = needed ? -1 : open(m[i].at, O_PATH | O_CLOEXEC | O_NOFOLLOW);
		if (fd >= 0 && !fstat(fd, &st) && st.st_dev == m[i].dev) {       /* (that disk, and nothing put in its place) */
			snprintf(p, sizeof p, "/proc/self/fd/%d", fd);
			umount2(p, MNT_DETACH);
		}
		if (fd >= 0)
			close(fd);
	}
	mounts_free(m, n);
	strs_free(&homes);
	free(u);
}

int private_mounts(void)
{
	if (macs_mounts < 0)
		macs_mounts = open("/proc/self/mountinfo", O_RDONLY | O_CLOEXEC);
	if (unshare(CLONE_NEWNS) || mount(NULL, "/", NULL, MS_REC | MS_SLAVE, NULL)) {
		complain("Can't make a private place for the backup disk: %s", strerror(errno));
		return -1;
	}
	disks_let_go();
	return 0;
}

/* Something on it couldn't be opened: because the disk itself went away? (Then nothing's wrong with what's on it.) */
int disk_reads_still(void)
{
	Disk k;
	snprintf(k.dev, sizeof k.dev, "/dev/%.50s", attached_name);
	return !attached || disk_reads(&k);
}

static int disk_lost_said;
int disk_lost(void)
{
	if (disk_reads_still())
		return 0;
	if (disk_lost_said++)
		return 1;
	complain("The backup disk isn't connected any more.");
	return 1;
}

/* A folder of root's own, with nothing in it but the beginning of its first word: made as the power went */
static int half_made(int fd)
{
	struct stat st;
	int d = openat(fd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC), other = 0;
	DIR *dir = d < 0 ? NULL : fdopendir(d);
	struct dirent *e;
	while (dir && (e = readdir(dir)))
		if (strcmp(e->d_name, ".") && strcmp(e->d_name, ".."))
			other |= strcmp(e->d_name, "format") || fstatat(fd, "format", &st, AT_SYMLINK_NOFOLLOW) || !S_ISREG(st.st_mode) ||
				 st.st_size >= (off_t)strlen(FORMAT);
	if (dir)
		closedir(dir);
	return dir && !other && !fstat(fd, &st) && !st.st_uid && !(st.st_mode & 077);
}

int folder_open(int root, int make)
{
	struct stat rs, st;
	int made = 0;
	if (make) {
		made = !mkdirat(root, FOLDER, 0700);
		if (!made && errno != EEXIST) {
			if (errno == EROFS)
				complain("This disk is locked: it can be read but not written to.");
			else
				complain("Can't make the backup folder on this disk: %s", strerror(errno));
			return -1;
		}
	}
	int fd = openat(root, FOLDER, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	if (fd < 0) {
		int e = errno;
		if (!disk_lost())
			complain("%s", e == ENOENT ? "There are no backups on this disk." : "The backup folder on this disk isn't one g4-backup made.");
		return -1;
	}
	char b[32] = "";
	int f = -1;
	if (make && !made && half_made(fd))
		made = !unlinkat(fd, "format", 0) || errno == ENOENT;
	if (made && ((f = openat(fd, "format", O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644)) < 0 ||
		     write_all(f, FORMAT, strlen(FORMAT)) || fsync(f))) {
		complain("Can't write to this disk: %s", strerror(errno));
		if (f >= 0)
			close(f);
		unlinkat(fd, "format", 0);
		close(fd);
		unlinkat(root, FOLDER, AT_REMOVEDIR);
		return -1;
	}
	if (f >= 0)
		close(f);
	/* Ours, and nobody else can have changed what's in it: the disk's top folder can belong to anyone. */
	f = openat(fd, "format", O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
	int ok = f >= 0 && read(f, b, sizeof b - 1) == (ssize_t)strlen(FORMAT) && !strcmp(b, FORMAT);
	if (f >= 0)
		close(f);
	if (!ok || fstat(root, &rs) || fstat(fd, &st) || st.st_dev != rs.st_dev || st.st_uid != 0 || (st.st_mode & 077)) {
		if (!disk_lost())
			complain("The folder \"%s\" on this disk isn't one g4-backup made, so it was left alone.", FOLDER);
		close(fd);
		return -1;
	}
	return fd;
}

/* Is what's been mounted the disk that was found? Its name can have become another disk's in between. (Once it's mounted, the name
 * is kept for it.) */
static int right_one(const Disk *k)
{
	char own[IDENT_MAX];
	if (!strncmp(k->type, "ext", 3))
		return !ext_uuid(k->dev, own) && !strcasecmp(own, k->uuid);
	return !k->ident[0] || (ident_of(k->dev, own, sizeof own) && !strcmp(own, k->ident));
}

int disk_attach(const char *uuid, int *readonly)
{
	Disk k;
	int r = disk_find(uuid, &k);
	if (r == -2)
		complain("Two disks here are copies of each other (the same UUID). Unplug one of them.");
	else if (r)
		complain("The backup disk isn't connected.");
	else if (!k.usable)
		complain("%s", k.why);
	if (r || !k.usable)
		return -1;
	mkdirs(RUN_DIR "/disk", 0755);
	if (private_mounts())
		return -1;
	/* Another mount of the same disk decides whether this one can write: try to, then settle for reading. */
	unsigned long fl = MS_NOSUID | MS_NODEV | MS_NOEXEC | MS_NOATIME | MS_NOSYMFOLLOW;
	*readonly = 0;
	if (mount(k.dev, RUN_DIR "/disk", "ext4", fl, NULL)) {
		*readonly = 1;
		if (mount(k.dev, RUN_DIR "/disk", "ext4", fl | MS_RDONLY, NULL)) {
			complain("The backup disk can't be opened (%s). Try First Aid in Disk Utility.", strerror(errno));
			return -1;
		}
	}
	if (!right_one(&k)) {
		umount2(RUN_DIR "/disk", MNT_DETACH);
		complain("The backup disk isn't connected.");
		return -1;
	}
	disk_used = k;
	int root = open(RUN_DIR "/disk", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	struct stat st;
	struct statvfs vfs;
	if (root < 0 || fstat(root, &st) || fstatvfs(root, &vfs)) {
		complain("The backup disk can't be read: %s", strerror(errno));
		return -1;
	}
	if (vfs.f_flag & ST_RDONLY)
		*readonly = 1;
	attached = st.st_dev;
	snprintf(attached_name, sizeof attached_name, "%.60s", k.dev + 5);
	return root;
}

/* A disk to bring files from: any format, and never written to */
int disk_readable(const Disk *k)
{
	return !strcmp(k->type, "ext4") || !strcmp(k->type, "ext3") || !strcmp(k->type, "ext2") || !strcmp(k->type, "vfat") ||
	       !strcmp(k->type, "exfat") || !strcmp(k->type, "hfsplus");
}

int disk_open_ro(const Disk *k)
{
	static int private;
	const char *fs = !strncmp(k->type, "ext", 3) ? "ext4" : k->type;
	/* (FAT and exFAT keep no permissions: what comes off one is its new owner's alone) */
	const char *opt = !strcmp(fs, "vfat") ? "utf8=1,shortname=mixed,fmask=0177,dmask=0077" : !strcmp(fs, "exfat") ? "fmask=0177,dmask=0077" : NULL;
	unsigned long fl = MS_NOSUID | MS_NODEV | MS_NOEXEC | MS_NOATIME | MS_NOSYMFOLLOW;
	mkdirs(RUN_DIR "/disk", 0755);
	if (!private && private_mounts())
		return -1;
	private = 1;
	if (mount(k->dev, RUN_DIR "/disk", fs, fl | MS_RDONLY, opt)) {
		/* (mounted to write by the desktop already: then this view of it is what's read-only) */
		if (errno != EBUSY || mount(k->dev, RUN_DIR "/disk", fs, fl, opt))
			return -1;
		if (mount(NULL, RUN_DIR "/disk", NULL, MS_BIND | MS_REMOUNT | MS_RDONLY | fl, NULL)) {
			umount2(RUN_DIR "/disk", MNT_DETACH);
			return -1;
		}
	}
	int root = open(RUN_DIR "/disk", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	struct stat st;
	if (root < 0 || fstat(root, &st) || !right_one(k)) {
		if (root >= 0)
			close(root);
		umount2(RUN_DIR "/disk", MNT_DETACH);
		return -1;
	}
	attached = st.st_dev;
	snprintf(attached_name, sizeof attached_name, "%.60s", k->dev + 5);
	return root;
}

void disk_close_ro(void)
{
	if (umount2(RUN_DIR "/disk", 0))
		umount2(RUN_DIR "/disk", MNT_DETACH);
	attached = 0;
}

int disk_reads(const Disk *k)
{
	/* (from the disk itself: its first block is always in memory while it's mounted) */
	char b[8192], *at = b + (4096 - (uintptr_t)b % 4096) % 4096;
	int fd = open(k->dev, O_RDONLY | O_CLOEXEC | O_DIRECT);
	int ok = fd >= 0 && !disk_gone() && pread(fd, at, 4096, 0) == 4096;
	if (fd >= 0)
		close(fd);
	return ok;
}

/* At the end: the disk let go of before g4-backup exits (a namespace's own end comes a moment after, and
 * someone may be waiting to unplug it). Nothing can be done with the backups after this. */
void disk_detach(void)
{
	if (!attached || geteuid() != 0 || chdir("/"))
		return;
	for (int fd = 3; fd < 256; fd++)
		close(fd);
	macs_mounts = -1;
	umount2(VIEW, MNT_DETACH);
	if (umount2(RUN_DIR "/disk", 0))
		umount2(RUN_DIR "/disk", MNT_DETACH);
}

int disk_gone(void)
{
	struct stat st;
	if (!attached)
		return 0;
	if (TESTING && !stat(P("/disk-gone"), &st))        /* (a disk that's pulled out for a test keeps its size) */
		return 1;
	char *size = slurp("/sys/dev/block/%u:%u/size", major(attached), minor(attached));
	int gone = !size || !strcmp(size, "0");
	free(size);
	return gone;
}

int fs_errors(void)
{
	char *n = attached_name[0] ? slurp("/sys/fs/ext4/%s/errors_count", attached_name) : NULL;
	int e = n ? atoi(n) : 0;
	free(n);
	return e;
}

/* Does the disk still take what's written to it? A full one does. */
int disk_alive(int dir)
{
	if (disk_gone() || !disk_reads_still())
		return 0;
	int fd = openat(dir, ".check", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
	int ok = fd >= 0 ? (!write_all(fd, "g4", 2) && !fsync(fd)) || errno == ENOSPC : errno == ENOSPC;
	if (fd >= 0)
		close(fd);
	unlinkat(dir, ".check", 0);
	return ok;
}
