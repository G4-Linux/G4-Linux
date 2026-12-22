/* SPDX-License-Identifier: GPL-2.0-or-later */
/* util.c: small things g4-backup needs: key=value files, paths, deleting a tree safely, MD5. */
#include "engine.h"

#include <linux/capability.h>
#include <sys/prctl.h>
#include <sys/syscall.h>

#ifndef SYS_openat2
#define SYS_openat2 437
#endif

char last_error[512];

/* The time by the Mac's clock (the tests can turn it back) */
time_t wall(void)
{
	time_t t = time(NULL);
#if TESTING
	FILE *f = fopen(P("/clock"), "re");
	long off = 0;
	if (f && fscanf(f, "%ld", &off) == 1)
		t += off;
	if (f)
		fclose(f);
#endif
	return t;
}

long still_starting(void)
{
	enum { LEAVE_IT = 300 };
	struct timespec t = {LEAVE_IT, 0};
#if TESTING
	FILE *f = fopen(P("/uptime"), "re");
	long up;
	if (f && fscanf(f, "%ld", &up) == 1)
		t.tv_sec = up;
	if (f)
		fclose(f);
#else
	clock_gettime(CLOCK_BOOTTIME, &t);
#endif
	return t.tv_sec < LEAVE_IT ? (long)(LEAVE_IT - t.tv_sec) : 0;
}

void *xmalloc(size_t n)
{
	void *p = calloc(1, n ? n : 1);
	if (!p) {
		fputs("g4-backup: not enough memory\n", stderr);
		_exit(X_FAIL);
	}
	return p;
}

void *xrealloc(void *p, size_t n)
{
	p = realloc(p, n);
	if (!p) {
		fputs("g4-backup: not enough memory\n", stderr);
		_exit(X_FAIL);
	}
	return p;
}

char *xstrdup(const char *s)
{
	size_t n = strlen(s) + 1;
	return memcpy(xmalloc(n), s, n);
}

char *xasprintf(const char *fmt, ...)
{
	char *s = NULL;
	va_list ap;
	va_start(ap, fmt);
	if (vasprintf(&s, fmt, ap) < 0)
		_exit(X_FAIL);
	va_end(ap);
	return s;
}

static void log_line(const char *text)
{
	int fd = open(LOG_FILE, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
	if (fd < 0)
		return;
	struct stat st;
	if (!fstat(fd, &st) && st.st_size > 512 * 1024 && ftruncate(fd, 0)) { /* (kept small) */ }
	time_t t = time(NULL);
	struct tm tm;
	char when[32] = "";
	if (localtime_r(&t, &tm))
		strftime(when, sizeof when, "%F %T", &tm);
	dprintf(fd, "%s [%d] %s\n", when, (int)getpid(), text);
	close(fd);
}

void say(const char *fmt, ...)
{
	char b[1024];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(b, sizeof b, fmt, ap);
	va_end(ap);
	if (geteuid() == 0)
		log_line(b);
}

void complain(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(last_error, sizeof last_error, fmt, ap);
	va_end(ap);
	fprintf(stderr, "g4-backup: %s\n", last_error);
	if (geteuid() == 0)
		log_line(last_error);
}

/* ---- key=value files ---- */

int keys_read_at(int dir, const char *path, Keys *k)
{
	memset(k, 0, sizeof *k);
	int fd = openat(dir, path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
	struct stat st;
	if (fd < 0)
		return -1;
	if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size > 1 << 20) {
		close(fd);
		errno = EINVAL;
		return -1;
	}
	FILE *f = fdopen(fd, "r");
	char *line = NULL;
	size_t cap = 0;
	ssize_t n;
	while (f && (n = getline(&line, &cap, f)) > 0) {
		if (line[n - 1] == '\n')
			line[n - 1] = 0;
		char *eq = strchr(line, '=');
		if (!eq || line[0] == '#')
			continue;
		*eq = 0;
		path_unescape(eq + 1);
		keys_set(k, line, "%s", eq + 1);
	}
	free(line);
	int bad = !f || ferror(f);
	if (f)
		fclose(f);
	return bad ? -1 : 0;
}

const char *keys_get(const Keys *k, const char *key, const char *def)
{
	for (int i = 0; i < k->n; i++)
		if (!strcmp(k->kv[i].key, key))
			return k->kv[i].val;
	return def;
}

long long keys_num(const Keys *k, const char *key, long long def)
{
	const char *v = keys_get(k, key, NULL);
	return v && *v ? strtoll(v, NULL, 10) : def;
}

void keys_set(Keys *k, const char *key, const char *fmt, ...)
{
	char *v = NULL;
	va_list ap;
	va_start(ap, fmt);
	if (vasprintf(&v, fmt, ap) < 0)
		_exit(X_FAIL);
	va_end(ap);
	for (int i = 0; i < k->n; i++)
		if (!strcmp(k->kv[i].key, key)) {
			free(k->kv[i].val);
			k->kv[i].val = v;
			return;
		}
	k->kv = xrealloc(k->kv, sizeof *k->kv * (size_t)(k->n + 1));
	k->kv[k->n].key = xstrdup(key);
	k->kv[k->n++].val = v;
}

int keys_write_at(int dir, const char *path, const Keys *k, mode_t mode)
{
	char *tmp = xasprintf("%s.new", path);
	unlinkat(dir, tmp, 0);
	int fd = openat(dir, tmp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, mode), bad = fd < 0;
	for (int i = 0; !bad && i < k->n; i++) {
		char *v = path_escape(k->kv[i].val), *l = xasprintf("%s=%s\n", k->kv[i].key, v);
		bad = write_all(fd, l, strlen(l));
		free(l);
		free(v);
	}
	bad = bad || fchmod(fd, mode) || fsync(fd);
	int e = errno;
	if (fd >= 0 && close(fd) && !bad) {
		bad = 1;
		e = errno;
	}
	if (!bad && renameat(dir, tmp, dir, path)) {
		bad = 1;
		e = errno;
	}
	if (bad)
		unlinkat(dir, tmp, 0);
	free(tmp);
	errno = e;
	return bad ? -1 : 0;
}

void keys_free(Keys *k)
{
	for (int i = 0; i < k->n; i++) {
		free(k->kv[i].key);
		free(k->kv[i].val);
	}
	free(k->kv);
	memset(k, 0, sizeof *k);
}

/* ---- lists of strings, always ended with a NULL ---- */

void strs_push(Strs *s, char *own)
{
	if (s->n + 2 > s->cap) {
		s->cap = s->cap ? s->cap * 2 : 32;
		s->v = xrealloc(s->v, sizeof *s->v * (size_t)s->cap);
	}
	s->v[s->n++] = own;
	s->v[s->n] = NULL;
}

void strs_add(Strs *s, const char *fmt, ...)
{
	char *v = NULL;
	va_list ap;
	va_start(ap, fmt);
	if (vasprintf(&v, fmt, ap) < 0)
		_exit(X_FAIL);
	va_end(ap);
	strs_push(s, v);
}

void strs_free(Strs *s)
{
	for (int i = 0; i < s->n; i++)
		free(s->v[i]);
	free(s->v);
	memset(s, 0, sizeof *s);
}

/* ---- paths ---- */

char *path_escape(const char *raw)
{
	char *out = xmalloc(strlen(raw) * 4 + 1), *o = out;
	for (const unsigned char *p = (const unsigned char *)raw; *p; p++)
		if (*p < 32 || *p == 127 || *p == '\\')
			o += sprintf(o, "\\%03o", *p);
		else
			*o++ = (char)*p;
	*o = 0;
	return out;
}

static int octal3(const char *p)
{
	return p[0] >= '0' && p[0] <= '3' && p[1] >= '0' && p[1] <= '7' && p[2] >= '0' && p[2] <= '7';
}

void path_unescape(char *s)
{
	char *o = s;
	while (*s)
		if (*s == '\\' && octal3(s + 1)) {
			*o++ = (char)((s[1] - '0') << 6 | (s[2] - '0') << 3 | (s[3] - '0'));
			s += 4;
		} else {
			*o++ = *s++;
		}
	*o = 0;
}

void rsync_unescape(char *s)
{
	char *o = s;
	while (*s)
		if (s[0] == '\\' && s[1] == '#' && octal3(s + 2)) {
			*o++ = (char)((s[2] - '0') << 6 | (s[3] - '0') << 3 | (s[4] - '0'));
			s += 5;
		} else {
			*o++ = *s++;
		}
	*o = 0;
}

/* The order a sorted walk meets paths in: a folder, all that's in it, then its next neighbour. */
int path_order(const char *a, const char *b)
{
	while (*a && *a == *b)
		a++, b++;
	int x = !*a ? -1 : *a == '/' ? 0 : (unsigned char)*a, y = !*b ? -1 : *b == '/' ? 0 : (unsigned char)*b;
	return x - y;
}

int safe_rel(const char *p)
{
	if (!*p || *p == '/' || strlen(p) >= PATH_MAX)
		return 0;
	while (*p) {
		size_t n = strcspn(p, "/");
		if (!n || (n == 1 && p[0] == '.') || (n == 2 && p[0] == '.' && p[1] == '.'))
			return 0;
		p += n;
		if (*p == '/' && !*++p)
			return 0;
	}
	return 1;
}

int write_all(int fd, const void *b, size_t n)
{
	const char *p = b;
	while (n) {
		ssize_t w = write(fd, p, n);
		if (w < 0 && errno == EINTR)
			continue;
		if (w <= 0)
			return -1;
		p += w;
		n -= (size_t)w;
	}
	return 0;
}

int mkdirs(const char *path, mode_t mode)
{
	char *p = xstrdup(path);
	for (char *s = p + 1; *s; s++)
		if (*s == '/') {
			*s = 0;
			mkdir(p, 0755);
			*s = '/';
		}
	int r = mkdir(p, mode);
	free(p);
	return r && errno != EEXIST ? -1 : 0;
}

/* Open REL under DIR with no link anywhere on the way, and never out of DIR */
int open_beneath(int dir, const char *rel, int flags)
{
	/* (the bare system call: on a 32-bit Mac nobody else asks for files over 2 GB) */
	int large = flags & O_PATH ? 0 : O_LARGEFILE;
	struct { uint64_t flags, mode, resolve; } how = {(uint64_t)(unsigned)(flags | large | O_CLOEXEC | O_NOFOLLOW), 0, 0x04 | 0x08};  /* no links, beneath */
	int fd = (int)syscall(SYS_openat2, dir, rel, &how, sizeof how);
	if (fd >= 0 || errno != ENOSYS)
		return fd;
	/* (an older kernel, or qemu's: a step at a time) */
	char *c = xstrdup(rel), *p = c;
	int at = openat(dir, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	for (char *next; at >= 0 && (next = strchr(p, '/')); p = next + 1) {
		*next = 0;
		int d = openat(at, p, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW), e = errno;
		close(at);
		at = d;
		errno = e;
	}
	if (at >= 0) {
		fd = openat(at, p, flags | O_CLOEXEC | O_NOFOLLOW);
		int e = errno;
		close(at);
		errno = e;
	}
	free(c);
	return fd;
}

/* A folder of the backups' own, REL under DIR: every folder on the way is a real one, on the same disk, root's, and
 * nobody else's to change. Its fd, or -1. */
int open_ours(int dir, const char *rel)
{
	struct stat top, st;
	char *c = xstrdup(rel), *save = NULL;
	int at = openat(dir, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (at >= 0 && fstat(at, &top)) {
		close(at);
		at = -1;
	}
	for (char *p = strtok_r(c, "/", &save); p && at >= 0; p = strtok_r(NULL, "/", &save)) {
		int d = openat(at, p, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW), e = errno;
		close(at);
		at = d;
		if (at >= 0 && (fstat(at, &st) || st.st_dev != top.st_dev || st.st_uid != 0 || (st.st_mode & 022))) {
			close(at);
			at = -1;
			e = EPERM;
		}
		errno = e;
	}
	free(c);
	return at;
}

/* Delete NAME in DIR and all in it. Each folder is opened without following links and must be on
 * the same disk, so nothing outside is ever reached. Folders deeper than DEEPEST are first moved up into the
 * top one, so however deep it goes, only so many are open at once. */
enum { DEEPEST = 24 };
typedef struct { int top; dev_t dev; unsigned long moved; } Removing;
static int remove_in(Removing *r, int dir, const char *name, int depth)
{
	if (!unlinkat(dir, name, 0) || errno == ENOENT)
		return 0;
	if (errno != EISDIR && errno != EPERM)
		return -1;
	if (depth > DEEPEST) {
		char up[48];
		do
			snprintf(up, sizeof up, ".g4-deep-%lu", ++r->moved);
		while (syscall(SYS_renameat2, dir, name, r->top, up, 1 /* RENAME_NOREPLACE */) && errno == EEXIST);
		struct stat st;
		return fstatat(dir, name, &st, AT_SYMLINK_NOFOLLOW) && errno == ENOENT ? 0 : -1;
	}
	struct stat st;
	int fd = openat(dir, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	if (fd < 0 && errno == EACCES && geteuid() && !fchmodat(dir, name, 0700, 0))    /* (one's own, that one can't look in) */
		fd = openat(dir, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	if (fd < 0)
		return -1;
	if (fstat(fd, &st) || st.st_dev != r->dev) {
		close(fd);
		errno = EXDEV;
		return -1;
	}
	if (geteuid() && (st.st_mode & 0700) != 0700 && fchmod(fd, 0700)) { /* (then what's in it can't be deleted: said below) */ }
	if (!depth)
		r->top = fd;
	int bad = 0, stop = 0;
	unsigned long moved;
	do {
		moved = r->moved;
		int again = openat(fd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
		DIR *d = again < 0 ? NULL : fdopendir(again);
		struct dirent *e;
		/* (the names first: deleting as a folder is read can miss some; and few files open at once) */
		Strs names = {0};
		if (!d)
			bad = 1;
		while (d && (e = readdir(d)))
			if (strcmp(e->d_name, ".") && strcmp(e->d_name, ".."))
				strs_push(&names, xstrdup(e->d_name));
		if (d)
			closedir(d);
		else if (again >= 0)
			close(again);
		for (int i = 0; i < names.n && !stop; i++) {
			if (remove_in(r, fd, names.v[i], depth + 1))
				bad = 1;
			if (!(i & 63) && !geteuid() && tick())      /* (the backups' own; a person's half copies all go, whatever stopped them) */
				stop = 1;
		}
		strs_free(&names);
	} while (!depth && !bad && !stop && r->moved != moved);
	close(fd);
	if (stop)
		errno = EINTR;
	return bad || stop ? -1 : unlinkat(dir, name, AT_REMOVEDIR);
}

int remove_tree_at(int dir, const char *name)
{
	struct stat st;
	if (fstat(dir, &st))
		return -1;
	Removing r = {-1, st.st_dev, 0};
	return remove_in(&r, dir, name, 0);
}

/* ---- MD5 (RFC 1321): to notice damage, not to keep anyone out. rsync works out the same one as it
 * reads each file. ---- */

void md5_init(MD5 *m)
{
	static const uint32_t s[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
	memcpy(m->s, s, sizeof s);
	m->len = 0;
}

static void md5_block(uint32_t s[4], const unsigned char *p, size_t blocks)
{
	static const uint32_t K[64] = {
		0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
		0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
		0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
		0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
		0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
		0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
		0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
		0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};
	static const unsigned char R[16] = {7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21};
	while (blocks--) {
		uint32_t a = s[0], b = s[1], c = s[2], d = s[3], w[16];
		for (int i = 0; i < 16; i++, p += 4)
			w[i] = (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
#define STEP(f, g) do { uint32_t t = a + (f) + K[i] + w[(g) & 15]; int r = R[(i >> 4) * 4 + (i & 3)]; \
			a = d; d = c; c = b; b += t << r | t >> (32 - r); } while (0)
		int i = 0;
		for (; i < 16; i++) STEP(d ^ (b & (c ^ d)), i);
		for (; i < 32; i++) STEP(c ^ (d & (b ^ c)), 5 * i + 1);
		for (; i < 48; i++) STEP(b ^ c ^ d, 3 * i + 5);
		for (; i < 64; i++) STEP(c ^ (b | ~d), 7 * i);
		s[0] += a; s[1] += b; s[2] += c; s[3] += d;
	}
}

void md5_add(MD5 *m, const void *data, size_t n)
{
	const unsigned char *p = data;
	size_t have = m->len & 63;
	m->len += n;
	if (have) {
		size_t take = 64 - have < n ? 64 - have : n;
		memcpy(m->buf + have, p, take);
		if (have + take < 64)
			return;
		md5_block(m->s, m->buf, 1);
		p += take;
		n -= take;
	}
	md5_block(m->s, p, n / 64);
	memcpy(m->buf, p + (n & ~(size_t)63), n & 63);
}

void md5_end(MD5 *m, unsigned char out[16])
{
	uint64_t bits = m->len * 8;
	unsigned char pad[72] = {0x80}, l[8];
	size_t have = m->len & 63;
	for (int i = 0; i < 8; i++)
		l[i] = (unsigned char)(bits >> (8 * i));
	md5_add(m, pad, have < 56 ? 56 - have : 120 - have);
	md5_add(m, l, 8);
	for (int i = 0; i < 16; i++)
		out[i] = (unsigned char)(m->s[i / 4] >> (8 * (i & 3)));
}

void md5_hex(const unsigned char d[16], char out[33])
{
	for (int i = 0; i < 16; i++)
		sprintf(out + 2 * i, "%02x", d[i]);
}

int md5_unhex(const char *s, unsigned char d[16])
{
	for (int i = 0; i < 32; i++) {
		int c = s[i], v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
		if (v < 0)
			return -1;
		d[i / 2] = (unsigned char)(i & 1 ? d[i / 2] | v : v << 4);
	}
	return 0;
}

/* ---- inode numbers ---- */

static InoSum *ino_slot(InoSum *v, size_t cap, uint64_t ino)
{
	size_t i = (size_t)((ino * 0x9E3779B97F4A7C15ull) >> 20) & (cap - 1);
	while (v[i].used && v[i].ino != ino)
		i = (i + 1) & (cap - 1);
	return v + i;
}

InoSum *ino_get(InoMap *m, uint64_t ino)
{
	InoSum *s = m->cap ? ino_slot(m->v, m->cap, ino) : NULL;
	return s && s->used ? s : NULL;
}

InoSum *ino_put(InoMap *m, uint64_t ino, const unsigned char md5[16])
{
	if ((m->n + 1) * 4 > m->cap * 3) {
		size_t cap = m->cap ? m->cap * 2 : 1024;
		InoSum *v = xmalloc(cap * sizeof *v);
		for (size_t i = 0; i < m->cap; i++)
			if (m->v[i].used)
				*ino_slot(v, cap, m->v[i].ino) = m->v[i];
		free(m->v);
		m->v = v;
		m->cap = cap;
	}
	InoSum *s = ino_slot(m->v, m->cap, ino);
	if (!s->used)
		m->n++;
	s->used = 1;
	s->checked = 0;
	s->ino = ino;
	memcpy(s->md5, md5, 16);
	return s;
}

void ino_free(InoMap *m)
{
	free(m->v);
	memset(m, 0, sizeof *m);
}

/* ---- one power of root's ---- */

/* The one power kept (on) or given up: to read any file and look in any folder. rsync, started from here, has it too. */
int only_reading(int on)
{
	struct __user_cap_header_struct h = {_LINUX_CAPABILITY_VERSION_3, 0};
	struct __user_cap_data_struct d[2] = {{0, 0, 0}, {0, 0, 0}};
	if (!on && prctl(PR_CAP_AMBIENT, PR_CAP_AMBIENT_CLEAR_ALL, 0, 0, 0))
		return -1;
	if (on)
		d[0].permitted = d[0].inheritable = 1u << CAP_DAC_READ_SEARCH;
	d[0].effective = on == READ_ALL ? d[0].permitted : 0;     /* (READ_HAND_ON: a program that's started has it, not this one) */
	return syscall(SYS_capset, &h, d) || (on && prctl(PR_CAP_AMBIENT, PR_CAP_AMBIENT_RAISE, CAP_DAC_READ_SEARCH, 0, 0)) ? -1 : 0;
}

/* ---- folders their owner can't write in ---- */

/* rsync, when it isn't root, can't fill a read-only folder that has a tag (setting the tag locks it again first). So every
 * folder is copied as one its owner can write in (--chmod=Du+w), and those that weren't are locked here at the end, what's
 * inside before what it's in. One folder is open at a time, however deep they go. */
void dirs_shut(const char *from, Strs *shut)
{
	int f = open(from, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
	Strs todo = {0};
	struct stat top, st;
	if (f >= 0 && !fstat(f, &top))
		strs_add(&todo, "%s", "");
	while (todo.n) {
		char *rel = todo.v[--todo.n];
		todo.v[todo.n] = NULL;
		int fd = open_beneath(f, *rel ? rel : ".", O_RDONLY | O_DIRECTORY);
		DIR *d = fd < 0 ? NULL : fdopendir(fd);
		if (d && !fstat(fd, &st) && !(st.st_mode & S_IWUSR))
			strs_add(shut, "%s", *rel ? rel : ".");
		for (struct dirent *e; d && (e = readdir(d));)
			if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..") && (e->d_type == DT_DIR || e->d_type == DT_UNKNOWN) &&
			    !fstatat(fd, e->d_name, &st, AT_SYMLINK_NOFOLLOW) && S_ISDIR(st.st_mode) && st.st_dev == top.st_dev)
				strs_add(&todo, "%s%s%s", rel, *rel ? "/" : "", e->d_name);
		if (d)
			closedir(d);
		else if (fd >= 0)
			close(fd);
		free(rel);
	}
	strs_free(&todo);
	if (f >= 0)
		close(f);
}

void dirs_lock(Strs *shut, const char *to)
{
	int t = open(to, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
	struct stat st;
	while (shut->n) {
		char *rel = shut->v[--shut->n];
		shut->v[shut->n] = NULL;
		int fd = open_beneath(t, rel, O_RDONLY | O_DIRECTORY);
		if (fd >= 0) {
			if (!fstat(fd, &st))
				fchmod(fd, st.st_mode & 07777 & ~S_IWUSR);
			close(fd);
		}
		free(rel);
	}
	strs_free(shut);
	*shut = (Strs){0};
	if (t >= 0)
		close(t);
}
