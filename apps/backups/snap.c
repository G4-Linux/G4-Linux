/* SPDX-License-Identifier: GPL-2.0-or-later */
/* snap.c: the backups on the disk: listing them, deleting them, making room, and their manifests. */
#include "engine.h"

#include <sys/file.h>
#include <sys/statvfs.h>

/* 000012_2026-12-22_10-15-00, and nothing else, is a finished backup */
int snap_seq(const char *name, unsigned long *seq)
{
	static const char shape[] = "dddddd_dddd-dd-dd_dd-dd-dd";
	if (strlen(name) != sizeof shape - 1)
		return 0;
	for (int i = 0; shape[i]; i++)
		if (shape[i] == 'd' ? name[i] < '0' || name[i] > '9' : name[i] != shape[i])
			return 0;
	if (seq)
		*seq = strtoul(name, NULL, 10);
	return 1;
}

static int by_seq(const void *a, const void *b)
{
	const Snap *x = a, *y = b;
	return x->seq < y->seq ? -1 : x->seq > y->seq;
}

static DIR *dir_again(int fd)
{
	int d = openat(fd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	return d < 0 ? NULL : fdopendir(d);
}

int snaps_list(int mac, Snap **out)
{
	DIR *d = dir_again(mac);
	struct dirent *e;
	int n = 0;
	*out = NULL;
	while (d && (e = readdir(d))) {
		Snap s;
		memset(&s, 0, sizeof s);
		if (!snap_seq(e->d_name, &s.seq))
			continue;
		int own = open_ours(mac, e->d_name);     /* (root's own folder, or nothing to do with us) */
		if (own < 0)
			continue;
		close(own);
		memcpy(s.name, e->d_name, 26);
		char *p = xasprintf("%s/info", s.name);
		Keys k;
		if (!keys_read_at(mac, p, &k)) {
			s.time = keys_num(&k, "time", 0);
			s.problems = (int)keys_num(&k, "problems", 0);
		} else {
			s.problems = 1;
		}
		keys_free(&k);
		free(p);
		p = xasprintf("%s/damaged", s.name);
		struct stat st;
		s.damaged = !fstatat(mac, p, &st, AT_SYMLINK_NOFOLLOW) && st.st_size > 0;
		free(p);
		*out = xrealloc(*out, sizeof s * (size_t)(n + 1));
		(*out)[n++] = s;
	}
	if (d)
		closedir(d);
	if (n)
		qsort(*out, (size_t)n, sizeof **out, by_seq);
	return n;
}

unsigned long next_seq(int mac)
{
	DIR *d = dir_again(mac);
	struct dirent *e;
	unsigned long top = 0, s;
	while (d && (e = readdir(d))) {
		const char *p = e->d_name;
		if (!strncmp(p, ".try-", 5))
			s = strtoul(p + 5, NULL, 10);
		else if (!strncmp(p, ".deleting-", 10))
			s = strtoul(p + 10, NULL, 10);
		else if (!snap_seq(p, &s))
			continue;
		if (s > top)
			top = s;
	}
	if (d)
		closedir(d);
	return top + 1;
}

/* While somebody's files are being got out of a backup, it isn't deleted. A lock on its info file says so: shared, for
 * those who read; alone, for whoever deletes. Its fd, which lets go when it's closed. -1: the others have it (or it has just
 * been deleted). NO_HOLD: there's no info file to lock, and nothing against going on. */
int snap_hold(int mac, const char *name, int alone)
{
	char *p = xasprintf("%s/info", name);
	int fd = openat(mac, p, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK), r = fd;
	struct stat held, st;
	if (fd < 0)
		r = NO_HOLD;
	else if (flock(fd, (alone ? LOCK_EX : LOCK_SH) | LOCK_NB))
		r = errno == EWOULDBLOCK ? -1 : NO_HOLD;
	else if (fstat(fd, &held) || fstatat(mac, p, &st, AT_SYMLINK_NOFOLLOW) || held.st_ino != st.st_ino || held.st_dev != st.st_dev)
		r = -1;
	if (r < 0 && fd >= 0)
		close(fd);
	free(p);
	return r;
}

/* Renamed first, so a backup half deleted never looks like a whole one */
int snap_delete(int mac, const char *name)
{
	char gone[48];
	if (!strncmp(name, ".deleting-", 10))
		snprintf(gone, sizeof gone, "%.40s", name);
	else
		snprintf(gone, sizeof gone, ".deleting-%.6s", name[0] == '.' ? name + 5 : name);
	if (strcmp(gone, name)) {
		remove_tree_at(mac, gone);
		if (renameat(mac, name, mac, gone))
			return -1;
		fsync(mac);
	}
	return remove_tree_at(mac, gone);
}

/* ---- how much deleting some backups would give back: what no other backup links to ---- */

typedef struct { uint64_t ino; uint32_t left; } Shared;
typedef struct { Shared *v; size_t n, cap; unsigned long long bytes, inodes; } SharedMap;

static Shared *shared_slot(Shared *v, size_t cap, uint64_t ino)
{
	size_t i = (size_t)((ino * 0x9E3779B97F4A7C15ull) >> 20) & (cap - 1);
	while (v[i].left && v[i].ino != ino)
		i = (i + 1) & (cap - 1);
	return v + i;
}

static void freed(SharedMap *m, const struct stat *st)
{
	m->bytes += (unsigned long long)st->st_blocks * 512;
	m->inodes++;
}

/* (by whole paths, so that only one folder is open at a time, however deep they go) */
static void freed_by(int mac, const char *path, SharedMap *m)
{
	int fd = openat(mac, path, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	DIR *d = fd < 0 ? NULL : fdopendir(fd);
	struct dirent *e;
	Strs subs = {0};
	while (d && (e = readdir(d))) {
		struct stat st;
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || fstatat(fd, e->d_name, &st, AT_SYMLINK_NOFOLLOW))
			continue;
		if (S_ISDIR(st.st_mode))
			strs_add(&subs, "%s/%s", path, e->d_name);
		if (S_ISDIR(st.st_mode) || st.st_nlink == 1) {
			freed(m, &st);
			continue;
		}
		if ((m->n + 1) * 4 > m->cap * 3) {
			size_t cap = m->cap ? m->cap * 2 : 4096;
			Shared *v = xmalloc(cap * sizeof *v);
			for (size_t i = 0; i < m->cap; i++)
				if (m->v[i].left)
					*shared_slot(v, cap, m->v[i].ino) = m->v[i];
			free(m->v);
			m->v = v;
			m->cap = cap;
		}
		/* (left counts down to 1: a slot at 0 is an empty one) */
		Shared *s = shared_slot(m->v, m->cap, st.st_ino);
		if (!s->left) {
			m->n++;
			s->ino = st.st_ino;
			s->left = (uint32_t)st.st_nlink;
		} else if (s->left > 1 && --s->left == 1) {
			freed(m, &st);
		}
	}
	if (d)
		closedir(d);
	else if (fd >= 0)
		close(fd);
	for (int i = 0; i < subs.n; i++)
		freed_by(mac, subs.v[i], m);
	strs_free(&subs);
}

/* Is there room for so many bytes, in so many files and folders? (more: what deleting something would add) */
static int room(int mac, unsigned long long need, unsigned long long files, const SharedMap *more, unsigned long long *lack)
{
	struct statvfs v;
	if (fstatvfs(mac, &v))
		return 0;
	unsigned long long b = (unsigned long long)v.f_bavail * v.f_frsize + (more ? more->bytes : 0), n = v.f_favail + (more ? more->inodes : 0);
	if (!v.f_files)                /* (a disk that makes places for files as it needs them) */
		n = files;
	if (lack) {
		lack[0] = need > b ? need - b : 0;
		lack[1] = files > n ? files - n : 0;
	}
	return b >= need && n >= files;
}

int has_room(int mac, unsigned long long need, unsigned long long files)
{
	return room(mac, need, files, NULL, NULL);
}

/* How many people's home folders weren't there when it was made */
static int homes_missing(int mac, const char *name)
{
	char *p = xasprintf("%s/problems", name), *l = NULL;
	int fd = openat(mac, p, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK), n = 0;
	FILE *f = fd < 0 ? NULL : fdopen(fd, "r");
	size_t cap = 0;
	while (f && getline(&l, &cap, f) > 0)
		n += !strncmp(l, HOME_MISSING, sizeof HOME_MISSING - 1);
	free(l);
	free(p);
	if (f)
		fclose(f);
	return n;
}

/* The rule when the disk is full: the oldest backup goes first, then the next oldest, until there's room.
 * Never the newest, and never the newest of those with the fewest problems. A home folder that wasn't there is the worst of
 * those: after somebody's own disk has died, it's the last backup with their files that stays. One that files are being got out of
 * just now is waited for, but not for good: whoever's doing that can have left it standing. If even all the others wouldn't make
 * enough room, none is deleted. 0: there's room (*deleted: how many went); -1: there can't be (lack: by how many bytes and files);
 * -2: not before those files are out. */
int make_room(int mac, unsigned long long need, unsigned long long files, int *deleted, unsigned long long lack[2])
{
	Snap *s;
	int n = snaps_list(mac, &s), clean = -1, over = 0, r, now = n ? homes_missing(mac, s[n - 1].name) : 0;
	long long least = 0;
	*deleted = 0;
	for (int i = 0; i < n; i++) {
		int gone = homes_missing(mac, s[i].name);
		/* (a damaged one is only kept for somebody's files that the newest hasn't got) */
		long long bad = ((long long)gone << 33) + ((long long)!!s[i].damaged << 32) + s[i].problems;
		if ((!s[i].damaged || gone < now) && (clean < 0 || bad <= least)) {
			clean = i;
			least = bad;
		}
	}
	r = room(mac, need, files, NULL, lack);
	if (!r) {
		SharedMap m = {0};
		for (int i = 0; i < n - 1; i++)
			if (i != clean)
				freed_by(mac, s[i].name, &m);
		free(m.v);
		r = room(mac, need, files, &m, lack);
	}
	if (r) {
		for (int i = 0; i < n - 1 && !room(mac, need, files, NULL, NULL) && !tick(); i++)
			if (i != clean) {
				int hold, said = 0;
				double since = now_s();
				while ((hold = snap_hold(mac, s[i].name, 1)) == -1 && !tick() && now_s() - since < (TESTING ? 20 : 600)) {
					if (!said++)
						say("the disk is full, and files are being restored from the oldest backup, %s: waiting", s[i].name);
					sleep(1);
				}
				if (tick()) {
					if (hold >= 0)
						close(hold);
					break;
				}
				if (hold == -1) {
					say("they still are: passing over %s", s[i].name);
					over = 1;
					SharedMap m = {0};      /* (without that one, would the rest still do? If not, they stay) */
					for (int k = i + 1; k < n - 1; k++)
						if (k != clean)
							freed_by(mac, s[k].name, &m);
					free(m.v);
					if (!room(mac, need, files, &m, NULL))
						break;
					continue;
				}
				say("the disk is full: deleting the oldest backup, %s", s[i].name);
				int bad = snap_delete(mac, s[i].name);
				if (hold >= 0)
					close(hold);
				if (bad)
					break;
				syncfs(mac);   /* (ext4 gives the space back once it has written that down) */
				++*deleted;
			}
		r = room(mac, need, files, NULL, lack);
	}
	free(s);
	return r ? 0 : over ? -2 : -1;
}

/* ---- manifests: a line for each thing in a backup, in path_order, and a last line that says it's whole:
 *   f MD5 SIZE PATH    l MD5-OF-TARGET LENGTH PATH    d - 0 PATH    o - 0 PATH    end LINES MD5-OF-ALL-ABOVE ---- */

int manifest_open(Manifest *m, int dir, const char *path)
{
	memset(m, 0, sizeof *m);
	int fd = openat(dir, path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
	m->f = fd < 0 ? NULL : fdopen(fd, "r");
	md5_init(&m->sum);
	return m->f ? 0 : -1;
}

int manifest_next(Manifest *m)
{
	if (!m->f || m->ended)
		return m->ended == 1 ? 0 : -1;
	ssize_t n = getline(&m->line, &m->cap, m->f);
	m->ended = 2;
	if (n < 5 || m->line[n - 1] != '\n' || strlen(m->line) != (size_t)n)
		return -1;
	if (!strncmp(m->line, "end ", 4)) {
		unsigned char d[16];
		char hex[33], *h = strrchr(m->line, ' ') + 1;
		md5_end(&m->sum, d);
		md5_hex(d, hex);
		if (strncmp(h, hex, 32))
			return -1;
		m->ended = 1;
		return 0;
	}
	md5_add(&m->sum, m->line, (size_t)n);
	m->line[n - 1] = 0;
	char *p = m->line + 2, *q;
	m->type = m->line[0];
	if (m->line[1] != ' ' || !strchr("fldo", m->type))
		return -1;
	if (*p == '-')
		p++;
	else if (strlen(p) < 34 || md5_unhex(p, m->md5))
		return -1;
	else
		p += 32;
	if (*p++ != ' ')
		return -1;
	m->size = strtoll(p, &q, 10);
	if (q == p || *q != ' ')
		return -1;
	m->path = q + 1;
	path_unescape(m->path);
	if (!safe_rel(m->path))
		return -1;
	m->ended = 0;
	return 1;
}

void manifest_close(Manifest *m)
{
	if (m->f)
		fclose(m->f);
	free(m->line);
	memset(m, 0, sizeof *m);
}
