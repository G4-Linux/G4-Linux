/* SPDX-License-Identifier: GPL-2.0-or-later */
/* import.c: somebody's files, off a disk that's plugged in, into a new account (the Setup Assistant's "Bring
 * your files from a backup", or an administrator in Terminal).
 *
 * Two kinds of thing are found on a disk: backups made by g4-backup, and a plain copy of a home folder, dragged
 * there by hand, on any disk G4 Linux reads (ext4, FAT32, exFAT, Mac OS Extended).
 *
 * The disk may be anyone's, and may have been made to do harm. So: it's mounted read-only, for g4-backup alone;
 * links on it are copied, never followed; nothing on another disk mounted in it is taken; no device files, no
 * set-user-ID programs and no powers on programs come across; and all of it is copied by a process that is the new
 * account's own, not root's, with one power more: to read what's on the disk, whoever's it was (bring).
 *
 * The account must be a new one: a home folder with anything of anyone's in it is left alone. */
#include "engine.h"

#include <grp.h>
#include <pwd.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/statvfs.h>
#include <sys/wait.h>

/* Room left on the Mac's disk whatever comes: a full one can't even log in. */
#define KEEP_FREE (TESTING ? 1ull << 20 : 1ull << 30)
#define PARTIAL STATE_DIR "/importing"
#define PENDING P("/etc/g4linux/setup-pending")
#define NOT_BROUGHT "Not Brought From the Backup.txt"

/* What never comes: caches, the Trash, what belongs to the session that was running, and the marks of what's been done for the old
 * account already ("welcomed": the desktop has greeted them, and asked how it should look) */
static const char *const never[] = {".cache", ".thumbnails", ".local/share/Trash", ".Xauthority", ".ICEauthority", ".dbus", ".gvfs",
				    ".config/g4linux/setup-user", ".config/g4linux/migrated", ".config/g4linux/welcomed", NULL};
/* Nor, out of a plain copy (which may be of an older G4 Linux, or another system): how its desktop was started
 * and drawn, which this one has its own of. It stays where it is, on the disk. */
static const char *const not_from_copy[] = {".bash_profile", ".bash_login", ".profile", ".xinitrc", ".xsession", ".xsessionrc", ".xprofile",
	".xsession-errors", ".Xresources", ".Xdefaults", ".gtkrc-2.0", ".config/autostart", ".config/systemd", ".config/windowmaker", "GNUstep",
	".config/xfce4", ".config/dunst", ".config/gtk-3.0/settings.ini", ".config/gtk-3.0/gtk.css", ".config/dconf", ".xscreensaver",
	".local/share/applications/mimeinfo.cache", FOLDER, "lost+found", "System Volume Information", "$RECYCLE.BIN", ".Trashes", ".Trash",
	".Spotlight-V100", ".fseventsd", ".TemporaryItems", ".DocumentRevisions-V100", NULL};

static int listed(const char *const *v, const char *rel)
{
	for (; *v; v++) {
		size_t n = strlen(*v);
		if (!strncmp(rel, *v, n) && (!rel[n] || rel[n] == '/'))
			return 1;
	}
	return 0;
}

typedef struct {
	int copy;                      /* a plain copy; else a backup of g4-backup's */
	int unix_fs;                   /* the disk keeps permissions */
	int root;                      /* the disk's top folder */
	int from;                      /* the home folder to bring */
	int mac;                       /* the Mac's folder, and SNAP in it (a backup) */
	char snap[32];
	const char *login;             /* whose it was */
	Disk disk;
	char *id;                      /* what was chosen, in a line */
} Origin;

static int left_out(const Origin *o, const char *rel)
{
	const char *base = strrchr(rel, '/');
	base = base ? base + 1 : rel;
	return listed(never, rel) || (o->copy && (listed(not_from_copy, rel) || !strcmp(base, ".DS_Store") || !strncmp(base, "._.", 3)));
}

/* ---- looking through a folder ---- */

/* Every name under DIR, a folder before what's in it; never through a link or onto another disk. FN says 1 to leave
 * a folder's contents out, or less than 0 to stop. */
int walk(int dir, const char *rel, dev_t dev, int depth, Each fn, void *u)
{
	int fd = openat(dir, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW), r = 0;
	DIR *d = fd < 0 ? NULL : fdopendir(fd);
	struct dirent *e;
	if (!d) {
		if (fd >= 0)
			close(fd);
		return 0;
	}
	while (r >= 0 && (e = readdir(d))) {
		struct stat st;
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || fstatat(fd, e->d_name, &st, AT_SYMLINK_NOFOLLOW) || st.st_dev != dev)
			continue;
		if (stop_asked) {
			r = -1;
			break;
		}
		char *p = *rel ? xasprintf("%s/%s", rel, e->d_name) : xstrdup(e->d_name);
		r = fn(fd, e->d_name, p, &st, u);
		if (!r && S_ISDIR(st.st_mode) && depth > 1 && strlen(p) < PATH_MAX - 300) {
			int sub = openat(fd, e->d_name, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
			if (sub >= 0) {
				r = walk(sub, p, dev, depth - 1, fn, u);
				close(sub);
			}
		}
		free(p);
	}
	closedir(d);
	return r < 0 ? r : 0;
}

/* Does a folder look like somebody's home? */
static int homelike(int dir)
{
	static const char *const folders[] = {"Desktop", "Documents", "Downloads", "Music", "Pictures", "Videos", "Movies"};
	static const char *const dots[] = {".bashrc", ".bash_profile", ".bash_history", ".config", ".local"};
	struct stat st;
	int n = 0, m = 0;
	for (size_t i = 0; i < sizeof folders / sizeof *folders; i++)
		n += !fstatat(dir, folders[i], &st, AT_SYMLINK_NOFOLLOW) && S_ISDIR(st.st_mode);
	for (size_t i = 0; i < sizeof dots / sizeof *dots; i++)
		m += !fstatat(dir, dots[i], &st, AT_SYMLINK_NOFOLLOW);
	return n >= 2 || (n && m) || m >= 3;
}

/* ---- scan ---- */

static void entry(const Disk *k, const char *kind)
{
	char *l = path_escape(k->label[0] ? k->label : k->name);
	printf("\nkind=%s\ndisk=%s\nlabel=%s\nformat=%s\n", kind, k->uuid, l, k->type);
	free(l);
}

static void put(const char *key, const char *raw)
{
	char *e = path_escape(raw);
	printf("%s=%s\n", key, e);
	free(e);
}

static void scan_backups(const Disk *k, int root)
{
	struct stat st;
	if (fstatat(root, FOLDER, &st, AT_SYMLINK_NOFOLLOW))
		return;
	int folder = folder_open(root, 0);
	DIR *d = folder < 0 ? NULL : fdopendir(folder);
	struct dirent *e;
	while (d && (e = readdir(d))) {
		Keys m;
		int mac = e->d_name[0] == '.' ? -1 : openat(folder, e->d_name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
		if (mac < 0)
			continue;
		if (keys_read_at(mac, "mac", &m)) {
			close(mac);
			continue;
		}
		Snap *s;
		int ns = snaps_list(mac, &s);
		char *p = ns ? xasprintf("%s/accounts", s[ns - 1].name) : NULL, l[1024];
		int fd = p ? openat(mac, p, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK) : -1;
		FILE *a = fd < 0 ? NULL : fdopen(fd, "r");
		while (a && fgets(l, sizeof l, a)) {
			/* LOGIN:UID:GID:NAME, and only those whose home is in it */
			char *f[4] = {l, "", "", ""};
			l[strcspn(l, "\n")] = 0;
			for (int i = 1; i < 4 && (f[i] = strchr(f[i - 1], ':')); i++)
				*f[i]++ = 0;
			char *h = xasprintf("%s/home/%s", s[ns - 1].name, l);
			if (safe_rel(l) && !strchr(l, '/') && !fstatat(mac, h, &st, AT_SYMLINK_NOFOLLOW) && S_ISDIR(st.st_mode)) {
				entry(k, "backup");
				put("mac", e->d_name);
				put("mac-name", keys_get(&m, "name", e->d_name));
				put("login", l);
				put("name", f[1] && f[2] && f[3] ? f[3] : "");
				printf("snap=%s\ntime=%lld\nbackups=%d\nproblems=%d\ndamaged=%d\n", s[ns - 1].name, s[ns - 1].time, ns, s[ns - 1].problems,
				       s[ns - 1].damaged);
			}
			free(h);
		}
		if (a)
			fclose(a);
		else if (fd >= 0)
			close(fd);
		free(p);
		free(s);
		keys_free(&m);
		close(mac);
	}
	if (d)
		closedir(d);
}

typedef struct { const Disk *k; int seen, found; } Look;

static void copy_entry(const Disk *k, int fd, const char *rel)
{
	const char *base = strrchr(rel, '/');
	struct stat st;
	entry(k, "copy");
	put("path", rel);
	put("login", !strcmp(rel, ".") ? "" : base ? base + 1 : rel);
	if (!fstat(fd, &st))
		printf("time=%lld\n", (long long)st.st_mtime);
}

static int copy_look(int dir, const char *name, const char *rel, const struct stat *st, void *u)
{
	Look *l = u;
	static const char *const skip[] = {FOLDER, "System", "Library", "Applications", "Windows", "Program Files", "proc", "sys", "usr", "var", "etc",
					   "bin", "lib", "opt", "Shared", NULL};
	if (++l->seen > 5000 || l->found >= 20)
		return -1;                     /* (a disk full of folders: a home folder is near the top) */
	if (!S_ISDIR(st->st_mode))
		return 0;
	if (name[0] == '.' || listed(skip, name))
		return 1;
	int fd = openat(dir, name, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW), is = fd >= 0 && homelike(fd);
	if (is) {
		copy_entry(l->k, fd, rel);
		l->found++;
	}
	if (fd >= 0)
		close(fd);
	return is;
}

/* What there is to bring, on every disk but the one this Mac runs from: a blank line and key=value lines for each */
int cmd_scan(void)
{
	Disk *v;
	int n = disks_list(&v);
	puts("g4-backup scan 1");
	for (int i = 0; i < n; i++) {
		struct stat st;
		if (v[i].is_system || !disk_readable(&v[i]))
			continue;
		int root = disk_open_ro(&v[i]);
		if (root < 0)
			continue;
		scan_backups(&v[i], root);
		Look l = {&v[i], 0, 0};
		if (!fstat(root, &st)) {
			if (homelike(root))
				copy_entry(&v[i], root, ".");
			else
				walk(root, "", st.st_dev, 3, copy_look, &l);
		}
		close(root);
		disk_close_ro();
	}
	free(v);
	return 0;
}

/* ---- import ---- */

/* A folder under another, a step at a time, so that no part of the way can be a link */
static int open_under(int dir, const char *rel)
{
	int fd = openat(dir, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (!strcmp(rel, "."))
		return fd;
	char *c = xstrdup(rel), *save = NULL;
	for (char *s = strtok_r(c, "/", &save); s && fd >= 0; s = strtok_r(NULL, "/", &save)) {
		int next = openat(fd, s, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
		close(fd);
		fd = next;
	}
	free(c);
	return fd;
}

/* backup UUID MAC SNAP|latest LOGIN, or copy UUID PATH: how many of ARGV it took, or minus an exit status */
static int origin_open(Origin *o, int argc, char **argv)
{
	memset(o, 0, sizeof *o);
	o->mac = o->root = o->from = -1;
	o->copy = argc > 0 && !strcmp(argv[0], "copy");
	int took = o->copy ? 3 : 5;
	if (argc < took || (!o->copy && strcmp(argv[0], "backup")))
		return -X_USAGE;
	if (o->copy ? strcmp(argv[2], ".") && !safe_rel(argv[2])
		    : !safe_rel(argv[2]) || strchr(argv[2], '/') || !safe_rel(argv[4]) || strchr(argv[4], '/') ||
		      (strcmp(argv[3], "latest") && !snap_seq(argv[3], NULL)))
		return -X_USAGE;
	int r = disk_find(argv[1], &o->disk);
	if (r || o->disk.is_system) {
		complain(r == -2 ? "Two disks here are copies of each other (the same UUID). Unplug one of them." : "The disk isn't connected.");
		return -X_NODISK;
	}
	if (!disk_readable(&o->disk) || (o->root = disk_open_ro(&o->disk)) < 0) {
		complain("The disk can't be read.");
		return -X_NODISK;
	}
	o->unix_fs = !strncmp(o->disk.type, "ext", 3) || !strcmp(o->disk.type, "hfsplus");
	if (o->copy) {
		const char *base = strrchr(argv[2], '/');
		o->login = !strcmp(argv[2], ".") ? "" : base ? base + 1 : argv[2];
		o->from = open_under(o->root, argv[2]);
	} else {
		int folder = folder_open(o->root, 0);
		o->login = argv[4];
		o->mac = folder < 0 ? -1 : openat(folder, argv[2], O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
		Snap *s = NULL;
		int n = o->mac < 0 ? 0 : snaps_list(o->mac, &s);
		for (int i = 0; i < n; i++)
			if (!strcmp(argv[3], s[i].name) || (i == n - 1 && !strcmp(argv[3], "latest")))
				memcpy(o->snap, s[i].name, sizeof o->snap);
		free(s);
		char *p = xasprintf("%s/home/%s", o->snap, o->login);
		/* (kept while it's read, by a lock that's let go when g4-backup ends) */
		o->from = o->snap[0] && snap_hold(o->mac, o->snap, 0) != -1 ? open_under(o->mac, p) : -1;
		free(p);
	}
	struct stat a, b;
	if (o->from < 0 || fstat(o->from, &a) || fstat(o->root, &b) || a.st_dev != b.st_dev) {
		complain("Those files aren't on the disk any more.");
		return -X_FAIL;
	}
	char *e = path_escape(o->copy ? argv[2] : argv[4]);
	o->id = xasprintf("%s %s %s %s", argv[0], o->disk.uuid, o->copy ? "-" : argv[2], e);
	free(e);
	return took;
}

typedef struct { const Origin *o; InoMap links; unsigned long long bytes, files; } Need;

static int need_add(int dir, const char *name, const char *rel, const struct stat *st, void *u)
{
	Need *n = u;
	(void)dir; (void)name;
	static const unsigned char none[16];
	if (left_out(n->o, rel))
		return 1;
	n->bytes += 4096;                      /* (its place in a folder, and what's left of its last block) */
	if (!S_ISREG(st->st_mode))
		return 0;
	if (st->st_nlink > 1) {
		if (ino_get(&n->links, st->st_ino))
			return 0;
		ino_put(&n->links, st->st_ino, none);
	}
	unsigned long long size = (unsigned long long)st->st_size, held = (unsigned long long)st->st_blocks * 512;
	n->bytes += held < size ? held : size; /* (holes stay holes) */
	n->files++;
	return 0;
}

/* Is a home folder as a new account's is: folders, what /etc/skel gives, and what the Setup Assistant wrote? */
typedef struct { int skel; char *what; } Fresh;
static int fresh_look(int dir, const char *name, const char *rel, const struct stat *st, void *u)
{
	Fresh *f = u;
	unsigned char a[16], b[16];
	if (S_ISDIR(st->st_mode))
		return 0;
	if (S_ISREG(st->st_mode) && (!strcmp(rel, ".face") || !strcmp(rel, ".config/g4linux/setup-user") ||
				     (f->skel >= 0 && !hash_file(f->skel, rel, a, NULL, 0) && !hash_file(dir, name, b, NULL, 0) && !memcmp(a, b, 16))))
		return 0;
	f->what = xstrdup(rel);
	return -1;
}

/* A name in one folder to another. (A folder its owner can't write in can't be moved either.) */
static int move_name(int from, const char *name, int to)
{
	struct stat st;
	if (!renameat2(from, name, to, name, RENAME_NOREPLACE))
		return 0;
	if (errno != EACCES || fstatat(from, name, &st, AT_SYMLINK_NOFOLLOW) || !S_ISDIR(st.st_mode) || fchmodat(from, name, 0700, 0))
		return -1;
	int r = renameat2(from, name, to, name, RENAME_NOREPLACE);
	if (fchmodat(r ? from : to, name, st.st_mode & 07777, 0))
		say("%s's own permissions: %s", name, strerror(errno));
	return r;
}

/* An import was cut short, and now it's another one. What the first brought may be all there is of it by now, if its disk is
 * failing: so nothing's deleted, it goes in a folder of its own. As the person. The assistant's marker stays; FACE: so
 * does the account's picture. Returns the folder's name, or NULL. */
static char *set_aside(int home, int source, int face)
{
	static const char *const places[] = {"", ".config", ".config/g4linux"}, *const stay[] = {".config", "g4linux", "setup-user"};
	struct stat st;
	char *into = NULL;
	int bad = 0;
	if (fstat(home, &st) || fchmod(home, (st.st_mode & 07777) | 0700))
		return NULL;
	for (int i = 1; i < 1000 && !into; i++) {
		into = i > 1 ? xasprintf("Brought Before %d", i) : xstrdup("Brought Before");
		if (!fstatat(source, into, &st, AT_SYMLINK_NOFOLLOW) || mkdirat(home, into, 0700)) {
			free(into);
			into = NULL;
		}
	}
	int top = into ? openat(home, into, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW) : -1;
	if (top < 0)
		return NULL;
	for (int i = 0; i < 3; i++) {
		int from = open_beneath(home, i ? places[i] : ".", O_RDONLY | O_DIRECTORY), to = -1;
		DIR *d = from < 0 ? NULL : fdopendir(openat(from, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC));
		struct dirent *e;
		Strs names = {0};
		while (d && (e = readdir(d)))
			if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..") && strcmp(e->d_name, stay[i]) &&
			    (i || (strcmp(e->d_name, into) && !(face && !strcmp(e->d_name, ".face")))))
				strs_add(&names, "%s", e->d_name);
		if (d)
			closedir(d);
		if (i && names.n) {
			mkdirat(top, ".config", 0700);
			mkdirat(top, places[i], 0700);
		}
		if (names.n)
			to = open_beneath(top, i ? places[i] : ".", O_RDONLY | O_DIRECTORY);
		for (int k = 0; k < names.n; k++)
			bad |= to < 0 || move_name(from, names.v[k], to);
		if (from >= 0)
			close(from);
		if (to >= 0)
			close(to);
		strs_free(&names);
	}
	close(top);
	return bad ? NULL : into;
}

/* Was an import into the same account cut short, before anybody could log in? 1: this one; 2: another */
static int resuming(const char *id, const char *to)
{
	Keys k;
	if (access(PENDING, F_OK) || keys_read_at(AT_FDCWD, PARTIAL, &k))
		return 0;
	int same = to && strcmp(keys_get(&k, "to", ""), to) ? 0 : strcmp(keys_get(&k, "import", ""), id) ? 2 : 1;
	keys_free(&k);
	return same;
}

/* Every file rsync says it copied (SUMS), read back from the Mac's disk: the ones that aren't right. READ, if that's wanted: which
 * they were. Not 0: it had to stop (tick) before it had read them all. The file it was at then isn't a bad one, nor are those after it. */
static int copies_check(int home, FILE *sums, InoMap *read, Strs *bad)
{
	char *line = NULL;
	size_t cap = 0;
	ssize_t n;
	int x = 0;
	rewind(sums);
	while (!x && (n = getline(&line, &cap, sums)) > 0) {
		unsigned char want[16], got[16];
		line[n - 1] = 0;
		if (n < 35 || md5_unhex(line, want) || line[32] != ' ')
			continue;
		path_unescape(line + 33);
		struct stat st;
		if (fstatat(home, line + 33, &st, AT_SYMLINK_NOFOLLOW) || !S_ISREG(st.st_mode))
			continue;              /* (a link, or not brought: said already) */
		int wrong = hash_file(home, line + 33, got, NULL, 1) || memcmp(want, got, 16);
		if (!(x = tick()) && wrong)
			strs_add(bad, "%s", line + 33);
		if (read)
			ino_put(read, st.st_ino, want);
	}
	free(line);
	return x;
}

/* Is REL, beneath DIR, a file? (never through a link) */
static int file_at(int dir, const char *rel, struct stat *st)
{
	int fd = open_beneath(dir, rel, O_PATH), r = fd >= 0 && !fstat(fd, st) && S_ISREG(st->st_mode);
	if (fd >= 0)
		close(fd);
	return r;
}

/* What rsync was at when the power went (told to stop, it clears that away itself): a half copy, as big as the biggest file there is.
 * ".NAME.a1B2c3" is one only where the disk has a NAME, or a .NAME, that's no smaller, and nothing (it says so: it can be read) of just
 * this name; nor is a new account given that. */
typedef struct { const Origin *o; int cleared; } Halves;
static int half_clear(int dir, const char *name, const char *rel, const struct stat *st, void *u)
{
	Halves *h = u;
	struct stat a;
	errno = 0;
	if (!S_ISREG(st->st_mode) || st->st_nlink != 1 || !temp_name(name) || file_at(h->o->from, rel, &a) || errno != ENOENT)
		return 0;
	char *skel = xasprintf("%s/%s", P("/etc/skel"), rel), *of = xstrdup(rel), *dot = of + strlen(rel) - strlen(name);
	int half = 0;
	of[strlen(rel) - 7] = 0;
	for (int i = 0; i < 2 && !half; i++) {
		half = !left_out(h->o, of) && file_at(h->o->from, of, &a) && st->st_size <= a.st_size;
		memmove(dot, dot + 1, strlen(dot));
	}
	if (half && lstat(skel, &a) && !unlinkat(dir, name, 0))
		h->cleared++;
	free(skel);
	free(of);
	return 0;
}

/* What an import that was cut short had brought isn't in this one's SUMS: rsync saw a file of the right size and date, and left it. A
 * backup has a list of its own to go by (manifest_check). Of a copy made by hand, both sides are read. One that can't be read on its
 * disk any more stays as it is: UNSURE. */
typedef struct { const Origin *o; int home, own_face; InoMap *read; Strs *bad, *unsure; } Before;
static int before_check(int dir, const char *name, const char *rel, const struct stat *st, void *u)
{
	Before *b = u;
	struct stat now;
	unsigned char is[16], was[16];
	if (left_out(b->o, rel) || (b->own_face && !strcmp(rel, ".face")))
		return 1;
	if (!S_ISREG(st->st_mode) || !file_at(b->home, rel, &now) || ino_get(b->read, now.st_ino))
		return 0;
	int lost = hash_file(dir, name, was, NULL, 0), wrong = !lost && (hash_file(b->home, rel, is, NULL, 1) || memcmp(was, is, 16));
	if (tick())
		return -1;
	if (lost) {
		char *e = path_escape(rel);
		strs_push(b->unsure, xasprintf("%s: it's here, but can't be read on the disk any more, so it couldn't be checked.", e));
		free(e);
	} else if (wrong) {
		strs_add(b->bad, "%s", rel);
	}
	return 0;
}

/* A backup's own list: what's not as it was when it was backed up. (Links to one file are each looked at.) */
static int manifest_check(const Origin *o, int home, int own_face, Strs *bad)
{
	Manifest m;
	char *mp = xasprintf("%s/manifest", o->snap), *pre = xasprintf("home/%s/", o->login);
	int x = manifest_open(&m, o->mac, mp);
	size_t n = strlen(pre);
	while (!x && (x = manifest_next(&m)) == 1) {
		unsigned char h[16];
		x = 0;
		if (m.type != 'f' || strncmp(m.path, pre, n) || left_out(o, m.path + n) || (own_face && !strcmp(m.path + n, ".face")))
			continue;
		if (hash_file(home, m.path + n, h, NULL, 1) || memcmp(h, m.md5, 16))
			strs_add(bad, "%s", m.path + n);
		if (stop_asked)
			break;
	}
	free(mp);
	free(pre);
	return x;
}

/* The last steps, with not even that: by now the home folder is as the disk's maker wanted it. */
static void finish_as(const struct passwd *p, const char *old, const Strs *lost)
{
	if (only_reading(0) || chdir(p->pw_dir))
		return;
	umask(022);
	/* An account of another name: its settings say where things are (/home/OLD/...) */
	char *was = xasprintf("/home/%s/", old), *is = xasprintf("%s/", p->pw_dir);
	DIR *d = strcmp(was, is) && *old ? opendir(".config/g4linux") : NULL;
	struct dirent *e;
	Strs f = {0};
	strs_add(&f, ".config/gtk-3.0/bookmarks");
	while (d && (e = readdir(d)))
		if (e->d_name[0] != '.' && f.n < 200)
			strs_add(&f, ".config/g4linux/%s", e->d_name);
	for (int i = 0; i < f.n && strcmp(was, is) && *old; i++) {
		struct stat st;
		int fd = open(f.v[i], O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
		char *b = NULL;
		if (fd >= 0 && !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_size > 0 && st.st_size < 256 * 1024) {
			b = xmalloc((size_t)st.st_size + 1);
			ssize_t n = read(fd, b, (size_t)st.st_size);
			if (n != st.st_size || memchr(b, 0, (size_t)n) || !strstr(b, was)) {
				free(b);
				b = NULL;
			}
		}
		if (fd >= 0)
			close(fd);
		if (!b)
			continue;
		char *t = xasprintf("%s.g4-new", f.v[i]);
		int o = open(t, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, st.st_mode & 0777), bad = o < 0;
		for (char *s = b, *hit; !bad && *s; s = hit ? hit + strlen(was) : s + strlen(s)) {
			hit = strstr(s, was);
			bad = write_all(o, s, hit ? (size_t)(hit - s) : strlen(s)) || (hit && write_all(o, is, strlen(is)));
		}
		if (o >= 0 && (fsync(o) || close(o)))
			bad = 1;
		if (o >= 0 && (bad || rename(t, f.v[i])))
			unlink(t);
		free(t);
		free(b);
	}
	if (lost->n) {
		FILE *o = NULL;
		int fd = open(NOT_BROUGHT, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
		if (fd >= 0 && (o = fdopen(fd, "w"))) {
			fputs("These couldn't be brought from the backup, or aren't as they were when they were copied.\n"
			      "Look for them on the disk itself.\n\n", o);
			for (int i = 0; i < lost->n; i++)
				fprintf(o, "%s\n", lost->v[i]);
			fclose(o);
		}
	}
}

static void import_args(Strs *a, const Origin *o, int own_face)
{
	static const char *const common[] = {"rsync", "-rlptxHS", "--numeric-ids", "--checksum-choice=md5", "--no-inc-recursive",
		"--outbuf=L", "--from0", "--info=progress2", "--modify-window=-1", "--no-devices", "--no-specials", "--chmod=ug-s,o-w,Du+w", "--out-format==%C=%n"};
	for (size_t i = 0; i < sizeof common / sizeof *common; i++)
		strs_add(a, "%s", common[i]);
	if (!o->copy)
		strs_add(a, "-A");
	if (!strncmp(o->disk.type, "ext", 3)) {
		strs_add(a, "-X");             /* (tags and the like; never security.* or trusted.*) */
		strs_add(a, "--filter=-x! user.*");
	}
	for (const char *const *v = never; *v; v++)
		strs_add(a, "--exclude=/%s", *v);
	for (const char *const *v = not_from_copy; o->copy && *v; v++)
		strs_add(a, "--exclude=/%s", *v);
	if (o->copy) {
		strs_add(a, "--exclude=.DS_Store");
		strs_add(a, "--exclude=._.*");  /* (what belongs to a hidden file. "._NAME" is a part of NAME: of an old Mac's font, all there is) */
	}
	if (own_face)
		strs_add(a, "--exclude=/.face"); /* (a picture was just chosen) */
}

/* rsync has ended, with R: 0 if all that can come has, or the exit status to stop with */
static int copied(const Origin *o, int home, mode_t mode, FILE *sums, int r, int full)
{
	/* The folder itself keeps to what a new account's has, whatever the disk's said. */
	if (fchmod(home, mode))
		say("the home folder's own permissions: %s", strerror(errno));
	if (r < 0)
		return -r;
	if (!disk_reads(&o->disk)) {
		complain("The disk was disconnected before everything was brought.");
		return X_NODISK;
	}
	if (!full && (syncfs(home) || fflush(sums) || ferror(sums)))
		full = errno == ENOSPC;
	if (full) {
		complain("There isn't enough room on this Mac's disk.");
		return X_FULL;
	}
	if (r && r != 23 && r != 24) {
		complain("The files couldn't be brought (rsync %d).", r);
		return X_FAIL;
	}
	return 0;
}

/* The copying itself, as P. again: some of it's here, from one that was cut short. An exit status. */
static int bring(const Origin *o, const struct passwd *p, int home, mode_t mode, int own_face, int again)
{
	if (prctl(PR_SET_KEEPCAPS, 1) || setgroups(0, NULL) || setresgid(p->pw_gid, p->pw_gid, p->pw_gid) ||
	    setresuid(p->pw_uid, p->pw_uid, p->pw_uid) || only_reading(1) || !setuid(0) || prctl(PR_SET_PDEATHSIG, SIGTERM)) {
		fputs("g4-backup: can't become the new account\n", stderr);
		return X_FAIL;
	}
	umask(022);
	Strs a = {0}, problems = {0}, bad = {0};
	struct stat st;
	int full = 0, r;
	FILE *sums = tmpfile();
	if (!sums || fchdir(o->from))
		return X_FAIL;
	setvbuf(sums, NULL, _IOLBF, 0);
	Halves halves = {o, 0};
	if (again && !fstat(home, &st))
		walk(home, "", st.st_dev, 100, half_clear, &halves);
	if (halves.cleared)
		syncfs(home);          /* (ext4 gives the space back once it has written that down) */
	job_progress = 1;
	import_args(&a, o, own_face);
	strs_add(&a, "./");
	strs_add(&a, "%s/", p->pw_dir);
	r = rsync_run(a.v, -1, "", sums, &problems, &full);
	if ((r = copied(o, home, mode, sums, r, full)))
		return r;

	/* Read back what's now on the Mac's disk. What isn't right is copied once more. */
	puts("checking");
	fflush(stdout);
	for (int round = 0; round < 2; round++) {
		strs_free(&bad);
		bad = (Strs){0};
		InoMap read = {0};
		Before before = {o, home, own_face, &read, &bad, &problems};
		int too = again && o->copy && !round && !fstat(o->from, &st);
		if (!(r = copies_check(home, sums, too ? &read : NULL, &bad)) && too && walk(o->from, "", st.st_dev, 100, before_check, &before) < 0)
			r = tick();
		ino_free(&read);
		if (!r && bad.n && !round && !disk_reads(&o->disk))
			r = X_NODISK;          /* (nothing's taken away that can't be copied again) */
		if (r == X_NODISK)
			complain("The disk was disconnected before everything was brought.");
		if (r)
			return r;
		if (!bad.n || round)
			break;
		int in = memfd_create("again", MFD_CLOEXEC);
		for (int i = 0; i < bad.n; i++) {
			unlinkat(home, bad.v[i], 0);
			/* ("./": rsync takes a line that begins with # or ; for a remark, --from0 or not) */
			if (write_all(in, "./", 2) || write_all(in, bad.v[i], strlen(bad.v[i]) + 1))
				return X_FAIL;
		}
		lseek(in, 0, SEEK_SET);
		Strs b = {0};
		import_args(&b, o, own_face);
		strs_add(&b, "--files-from=-");
		strs_add(&b, "./");
		strs_add(&b, "%s/", p->pw_dir);
		fseek(sums, 0, SEEK_END);
		r = rsync_run(b.v, in, "", sums, &problems, &full);
		if ((r = copied(o, home, mode, sums, r, full)))
			return r;
	}
	char *src = xasprintf("/proc/self/fd/%d/.", o->from);
	Strs shut = {0};
	dirs_shut(src, &shut);
	dirs_lock(&shut, p->pw_dir);
	free(src);
	if (fchmod(home, mode))
		say("the home folder's own permissions: %s", strerror(errno));
	int whole = 1;
	if (!o->copy) {
		strs_free(&bad);
		bad = (Strs){0};
		whole = manifest_check(o, home, own_face, &bad) >= 0;
	}
	if (stop_asked)
		return X_STOPPED;
	if (!disk_reads(&o->disk)) {
		complain("The disk was disconnected before everything was brought.");
		return X_NODISK;
	}

	Strs lost = {0};
	for (int i = 0; i < problems.n; i++) {
		fprintf(stderr, "g4-backup: %s\n", problems.v[i]);
		strs_add(&lost, "%s", problems.v[i]);
	}
	for (int i = 0; i < bad.n; i++) {
		char *e = path_escape(bad.v[i]);
		printf("damaged %s\n", e);
		strs_push(&lost, e);
	}
	if (!whole)
		strs_add(&lost, "The backup's own list of its files is damaged, so they couldn't all be checked.");
	finish_as(p, o->login, &lost);
	if (syncfs(home)) {
		complain("This Mac's disk couldn't keep it all: %s", strerror(errno));
		return X_FAIL;
	}
	if (o->copy && !strcmp(o->disk.type, "hfsplus"))
		puts("unseen");                /* (there, that part is in the disk's own way, and Linux can't see whether there is one) */
	printf("lost %d\nimported %s\n", lost.n, o->copy ? o->login : o->snap);
	return lost.n ? X_DAMAGED : 0;
}

/* import [--measure] backup UUID MAC BACKUP|latest LOGIN NEW-LOGIN
 * import [--measure] copy UUID PATH NEW-LOGIN
 * import --none NEW-LOGIN: nothing after all. What one that was cut short had brought stays, and it's over
 * --measure: only "need BYTES", "files N" and "free BYTES", and 8 if it won't fit; NEW-LOGIN can be - */
/* No more of the one that was cut short: its files stay, and the home folder has its own permissions again. */
static int import_none(const char *to)
{
	struct passwd *p = account(0, to);
	Keys k = {0};
	if (!p || p->pw_uid < FIRST_UID || !resuming("", p->pw_name) || keys_read_at(AT_FDCWD, PARTIAL, &k))
		return 0;
	const char *m = keys_get(&k, "mode", "");
	struct stat st;
	if (take_lock(60))
		return X_BUSY;
	int r = 0, home = open(p->pw_dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
	if (home >= 0 && !fstat(home, &st) && st.st_uid == p->pw_uid && m[0] >= '0' && m[0] <= '7')
		r = fchmod(home, (mode_t)strtoul(m, NULL, 8) & 07777);
	unlink(PARTIAL);
	return r ? X_FAIL : 0;
}

int cmd_import(int argc, char **argv)
{
	int measure = argc > 0 && !strcmp(argv[0], "--measure");
	argc -= measure;
	argv += measure;
	if (argc == 2 && !measure && !strcmp(argv[0], "--none"))
		return import_none(argv[1]);
	/* (the disks that the home folders are on, or have in them: that's where it goes) */
	User *all;
	for (int i = users_list(&all) - 1; i >= 0; i--)
		if (!all[i].gone)
			mounts_keep_in(all[i].home);
	Origin o;
	int took = origin_open(&o, argc, argv);
	if (took < 0)
		return -took;
	if (argc != took + 1)
		return X_USAGE;
	const char *to = argv[took];
	struct passwd *p = measure && !strcmp(to, "-") ? NULL : account(0, to);
	struct stat st, src;
	if (!(measure && !strcmp(to, "-")) &&
	    (!p || p->pw_uid < FIRST_UID || p->pw_uid > LAST_UID || lstat(p->pw_dir, &st) || !S_ISDIR(st.st_mode) || st.st_uid != p->pw_uid)) {
		complain("There's no account %s with a home folder on this Mac.", to);
		return X_FAIL;
	}
	if (home_waits(p ? p->pw_dir : "/home")) {
		complain("The disk with the home folders on it isn't mounted, so nothing was brought.");
		return X_FAIL;
	}
	int home = open(p ? p->pw_dir : P("/home"), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
	if (home < 0 || fstat(o.from, &src)) {
		complain("The home folder can't be opened: %s", strerror(errno));
		return X_FAIL;
	}

	/* A home folder that's in use is never written to. */
	int again = resuming(o.id, p ? p->pw_name : NULL);
	if (p && !again) {
		Fresh f = {open(P("/etc/skel"), O_RDONLY | O_DIRECTORY | O_CLOEXEC), NULL};
		walk(home, "", st.st_dev, 100, fresh_look, &f);
		if (f.what) {
			char *e = path_escape(f.what);
			complain("%s has files of its own already (%s), so nothing was brought into it.", to, e);
			return X_EXISTS;
		}
	}

	/* Will it fit? */
	Need n = {&o, {0}, 0, 0};
	struct statvfs v;
	walk(o.from, "", src.st_dev, 100, need_add, &n);
	if (stop_asked)
		return X_STOPPED;
	if (fstatvfs(home, &v))
		return X_FAIL;
	unsigned long long room = (unsigned long long)v.f_bavail * v.f_frsize;
	room = room > KEEP_FREE ? room - KEEP_FREE : 0;
	printf("need %llu\nfiles %llu\nfree %llu\n", n.bytes, n.files, room);
	fflush(stdout);
	if (n.bytes > room && again != 1) {        /* (the rest of one cut short: some of it's here) */
		complain("There isn't enough room on this Mac's disk.");
		return X_FULL;
	}
	if (measure)
		return 0;

	/* (one that was stopped has gone before its rsync has: this waits for that) */
	if (take_lock(60)) {
		complain("Something else is being copied.");
		return X_BUSY;
	}
	Keys was = {0}, k = {0};
	if (again)
		keys_read_at(AT_FDCWD, PARTIAL, &was);
	/* The account's own picture isn't replaced: one that was there before anything was brought, or chosen since */
	unsigned char pic[16], face[16];
	char *chosen = xasprintf("%s/%s.png", P("/var/lib/g4linux/pictures"), p->pw_name);
	int own_face = !fstatat(home, ".face", &src, AT_SYMLINK_NOFOLLOW) &&
		       (!again || !strcmp(keys_get(&was, "face", ""), "own") ||
			(!hash_file(AT_FDCWD, chosen, pic, NULL, 0) && !hash_file(home, ".face", face, NULL, 0) && !memcmp(pic, face, 16)));
	free(chosen);
	if (again == 2) {
		Fresh f = {open(P("/etc/skel"), O_RDONLY | O_DIRECTORY | O_CLOEXEC), NULL};
		walk(home, "", st.st_dev, 100, fresh_look, &f);
		int some = f.what || (!own_face && !fstatat(home, ".face", &src, AT_SYMLINK_NOFOLLOW));
		fflush(NULL);
		pid_t c = some ? fork() : 0;
		if (some && !c) {
			if (setgroups(0, NULL) || setresgid(p->pw_gid, p->pw_gid, p->pw_gid) || setresuid(p->pw_uid, p->pw_uid, p->pw_uid) || !setuid(0))
				_exit(1);
			char *into = set_aside(home, o.from, own_face);
			if (!into)
				_exit(1);
			printf("aside %s\n", into);
			fflush(stdout);
			/* (and what a new account is given, again) */
			char *skel = xasprintf("%s/", P("/etc/skel")), *to_home = xasprintf("%s/", p->pw_dir);
			char *a[] = {"rsync", "-rlpt", "--ignore-existing", skel, to_home, NULL};
			Strs problems = {0};
			int full = 0;
			_exit(rsync_run(a, -1, "", NULL, &problems, &full) != 0);
		}
		int cs = some;
		while (c > 0 && waitpid(c, &cs, 0) < 0 && errno == EINTR)
			;
		if (cs) {
			complain("What was brought before couldn't be put aside, so nothing else was brought.");
			return X_FAIL;
		}
	}

	mkdirs(STATE_DIR, 0755);
	keys_set(&k, "face", "%s", own_face ? "own" : "no");
	keys_set(&k, "import", "%s", o.id);
	keys_set(&k, "to", "%s", p->pw_name);
	/* (while it's copied into, the folder has the permissions of the one on the disk: one that was cut short
	 * has to be told what they were) */
	mode_t mode = st.st_mode & 07777;
	const char *m = again ? keys_get(&was, "mode", "") : NULL;
	if (m && m[0] >= '0' && m[0] <= '7')
		mode = (mode_t)strtoul(m, NULL, 8) & 07777;
	keys_set(&k, "mode", "%04o", (unsigned)mode);
	keys_write_at(AT_FDCWD, PARTIAL, &k, 0600);
	say("bringing %s into %s's home folder", o.id, p->pw_name);

	fflush(NULL);
	pid_t pid = fork();
	if (!pid) {
		int x = bring(&o, p, home, mode, own_face, again == 1);
		fflush(NULL);
		_exit(x);
	}
	int w = 20 << 8;                /* (until it has said how it ended) */
	while (pid > 0 && waitpid(pid, &w, 0) < 0 && errno == EINTR)
		;
	int x = pid > 0 && WIFEXITED(w) ? WEXITSTATUS(w) : X_FAIL;
	say("bringing it: %d", x);
	if (x && x != X_DAMAGED)
		return x;
	unlink(PARTIAL);
	/* Whoever set this up said that the old account and this one are the same person's. (Not if the old one is somebody's here,
	 * as with link: a copy of its files doesn't open all its backups.) */
	Old *olds, *loose;
	snprintf(mac_name, sizeof mac_name, "%s", o.copy ? "" : argv[2]);
	int nv = o.copy ? 0 : accounts_in(o.mac, o.snap, &olds), nl = nv ? accounts_unlinked(o.mac, &loose) : 0;
	for (int i = 0; i < nv; i++)
		for (int k = 0; k < nl; k++)
			if (!strcmp(olds[i].login, o.login) && !strcmp(loose[k].login, o.login) && loose[k].uid == olds[i].uid)
				account_link(olds[i].login, olds[i].uid, p);
	return x;
}
