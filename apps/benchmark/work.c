/* SPDX-License-Identifier: GPL-2.0-or-later */
/* One test at work, in a process of its own: get ready, find how many loops make a sample worth timing, warm up,
 * take the samples, check that the work was right, and hand it all to the engine through a pipe. */
#define _GNU_SOURCE
#include "work.h"

#include <errno.h>
#include <math.h>
#include <time.h>
#include <signal.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <unistd.h>

enum state no(struct bench *b, enum state s, const char *fmt, ...)
{
	va_list a;
	va_start(a, fmt);
	vsnprintf(b->why, sizeof b->why, fmt, a);
	va_end(a);
	return s;
}

uint32_t rnd(uint32_t *s)		/* xorshift32 (Marsaglia) */
{
	uint32_t x = *s;
	x ^= x << 13; x ^= x >> 17; x ^= x << 5;
	return *s = x;
}

void fill_random(void *p, size_t bytes, uint32_t seed)
{
	unsigned char *c = p;
	uint32_t s = seed * 2654435761u | 1;
	for (size_t i = 0; i < bytes; i += 4) {
		uint32_t x = rnd(&s) * 1597334677u;	/* byte by byte, so that both byte orders get the same */
		for (size_t k = 0; k < 4 && i + k < bytes; k++) c[i + k] = (unsigned char)(x >> (24 - 8 * k));
	}
}

uint32_t crc32_of(const void *p, size_t n)
{
	const unsigned char *c = p;
	uint32_t r = ~0u;
	while (n--) {
		r ^= *c++;
		for (int k = 0; k < 8; k++) r = r >> 1 ^ (0xedb88320u & -(r & 1));
	}
	return ~r;
}

int same(const void *a, const void *b, size_t n)
{
	const unsigned char *x = a, *y = b;
	unsigned char d = 0;
	while (n--) d |= *x++ ^ *y++;
	return !d;
}

static struct { char *p; size_t n; } area[8];	/* what pages() gave out */
static int areas;

/* Fresh memory. Which physical pages a program gets decides how well they fit into the second-level cache, and the
 * kernel gives the pages one process freed to the next, in the same order: then every round would have the same luck.
 * Touching them in a random order deals them out anew, so the rounds show how much luck there is in a number. */
static char *touched(struct bench *b, size_t n, size_t pg)
{
	char *p = mmap(NULL, n * pg, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	uint32_t *o = malloc(n * sizeof *o), s = (b->seed += 0x9e3779b9u) | 1;
	if (p == MAP_FAILED || !o) { fprintf(stderr, "g4-bench: not enough memory for %s\n", b->t->name); _exit(3); }
	madvise(p, n * pg, MADV_NOHUGEPAGE);
	for (size_t i = 0; i < n; i++) o[i] = (uint32_t)i;
	for (size_t i = n - 1; i > 0; i--) { size_t j = rnd(&s) % (i + 1); uint32_t x = o[i]; o[i] = o[j]; o[j] = x; }
	for (size_t i = 0; i < n; i++) p[o[i] * pg] = 0;
	free(o);
	return p;
}

void *pages(struct bench *b, size_t bytes)
{
	size_t pg = (size_t)sysconf(_SC_PAGESIZE), n = (bytes + pg - 1) / pg;
	char *p = touched(b, n, pg);
	if (areas < 8) { area[areas].p = p; area[areas++].n = n * pg; }
	return p;
}

/* Where a test's memory is about as large as the second-level cache, the luck with its pages is most of what differs from run to run
 * (a copy of 1 MB: 331 and 396 MB/s on one PowerBook, with nothing changed). There one draw a round is too few: every sample gets its own.
 * The new pages are a random third of three times as many, come to the same addresses, and hold what the old ones held, so a test
 * can't tell, and its answer stays the same. */
static int dealt(const struct test *t)
{
	size_t n = 0;
	for (int i = 0; i < areas; i++) n += area[i].n;
	return (t->flags & BUSY) && (!strcmp(t->group, "memory") || !strcmp(t->group, "processor")) && n >= 64 * 1024 && n <= 2560 * 1024 && areas < 8;
}

static void deal(struct bench *b)
{
	size_t pg = (size_t)sysconf(_SC_PAGESIZE);
	for (int i = 0; i < areas; i++) {
		size_t n = area[i].n;
		char *q = touched(b, 3 * n / pg, pg);
		memcpy(q, area[i].p, n);
		if (mremap(q, n, n, MREMAP_MAYMOVE | MREMAP_FIXED, area[i].p) != area[i].p) { fprintf(stderr, "g4-bench: no other memory for %s: %s\n", b->t->name, strerror(errno)); _exit(3); }
		munmap(q + n, 2 * n);
	}
}

static pid_t peers[8];
static int npeers;

pid_t peer(void)
{
	pid_t me = getpid(), p = fork();
	if (!p) {
		prctl(PR_SET_PDEATHSIG, SIGKILL);
		if (getppid() != me) _exit(0);
	} else if (p > 0 && npeers < (int)(sizeof peers / sizeof *peers)) peers[npeers++] = p;
	return p;
}

static double value_of(const struct test *t, double ns, uint64_t loops)
{
	double work = (double)loops * t->amount;
	if (!(ns > 0)) ns = 1e-3;
	switch (t->unit) {
	case NS: return ns / work;
	case US: return ns / work / 1e3;
	case MS: return ns / work / 1e6;
	case MBS: case MOPS: return work / ns * 1e3;
	case FPS: return work / ns * 1e9;
	}
	return NAN;
}

/* One run(): the wall clock's time for it, and in *own the time that counts. */
static double once(struct bench *b, double *own)
{
	b->own_ns = -1;
	uint64_t a = ticks();
	b->t->run(b);
	uint64_t z = ticks();
	b->done += b->loops;
	double ns = ticks_ns(z - a);
	*own = b->own_ns >= 0 ? b->own_ns : ns;
	return ns;
}

static double used(void)
{
	struct rusage u;
	getrusage(RUSAGE_SELF, &u);
	return (double)(u.ru_utime.tv_sec + u.ru_stime.tv_sec) * 1e9 + (double)(u.ru_utime.tv_usec + u.ru_stime.tv_usec) * 1e3;
}

static double used_by_peers(void)
{
	struct timespec s;
	clockid_t c;
	double ns = 0;
	for (int i = 0; i < npeers; i++) if (!clock_getcpuclockid(peers[i], &c) && !clock_gettime(c, &s)) ns += (double)s.tv_sec * 1e9 + (double)s.tv_nsec;
	return ns;
}

/* The same of all that belongs to the test: itself, what it started and saw end, and its partners. */
static double used_by_all(void)
{
	struct rusage u;
	getrusage(RUSAGE_CHILDREN, &u);
	return used() + used_by_peers() + (double)(u.ru_utime.tv_sec + u.ru_stime.tv_sec) * 1e9 + (double)(u.ru_utime.tv_usec + u.ru_stime.tv_usec) * 1e3;
}

static void put(int fd, const void *p, size_t n)
{
	const char *c = p;
	while (n) {
		ssize_t w = write(fd, c, n);
		if (w < 0 && errno == EINTR) continue;
		if (w <= 0) _exit(4);
		c += w; n -= (size_t)w;
	}
}

/* How many loops make a sample last as long as `target`. Each number is tried twice and the shorter time counts, as the
 * first run finds the caches cold, and either can be held up. All this is the warm-up: none of it is kept. */
static double find_loops(struct bench *b, double target)
{
	double ns = 0, own;
	for (int i = 0; i < 40; i++) {
		double x = once(b, &own);
		ns = x > target * 4 && b->loops == 1 ? x : fmin(x, once(b, &own));	/* a long one needn't be sat through twice */
		if (ns >= target / 2 && (ns <= target * 2 || b->loops == 1)) break;
		double k = ns > 0 ? target / ns : 1000;
		uint64_t next = (uint64_t)((double)b->loops * (k > 10 ? 10 : k) + 0.5);
		if (next < 1) next = 1;
		if (next == b->loops) break;
		b->loops = next;
	}
	return ns;
}

/* For the tests' own tests (G4_BENCH_SPOIL): as if the work had come out wrong. Its sum, its first bytes and the middle of its memory are changed: a
 * check that lets that pass checks nothing. */
static void ruin(struct bench *b)
{
	b->sum = ~b->sum;
	for (int i = 0; i < areas; i++) {
		area[i].p[area[i].n / 2] ^= (char)(0x55 + i);		/* not the same in a source and its copy */
		if (area[i].p <= (char *)b->p[0] && (char *)b->p[0] + 16 <= area[i].p + area[i].n) for (int k = 0; k < 16; k++) ((char *)b->p[0])[k] ^= 0x55;
	}
}

#define MOST 64
void work(const struct test *t, int fd, double slot, uint64_t loops, unsigned seed, int disk, uint64_t disk_bytes, const char *spoil)
{
	struct bench b = { .t = t, .seed = seed, .disk = disk, .disk_bytes = disk_bytes, .own_ns = -1 };
	struct head h = { .magic = HEAD_MAGIC };
	double v[MOST], took[MOST], ns, own, target = slot * 1e9 / 12;
	int least;
	for (int i = 0; i < 6; i++) b.fd[i] = -1;
	uint64_t t0 = ticks();
	if (target < 2e6) target = 2e6;
	if (target > 50e6) target = 50e6;
	if (t->prepare && (h.state = t->prepare(&b)) != OK) goto end;
	h.mhz[0] = processor_mhz();
	int fresh = dealt(t);
	if (fresh) { target = slot * 1e9 / 40; if (target < 2e6) target = 2e6; }	/* more samples, and shorter */

	/* Loops enough for a sample of the target's length; then the samples. If those came out far shorter than they
	 * should be, the loops were found wrongly (something held one of the first runs up): once more, from there. */
	b.loops = loops ? loops : 1;
	double cpu, wall, all, everybody, ours;
	for (int again = 0;; again++) {
		ns = find_loops(&b, target);
		h.loops = b.loops;
		least = ns > slot * 1e9 / 3 ? 3 : 5;
		h.n = 0;
		everybody = busy_now(&all);
		ours = used_by_all();
		cpu = used();
		uint64_t s0 = ticks();
		do {
			if (fresh) {
				uint64_t l = b.loops;
				deal(&b);
				b.loops = 1;		/* the first time through it, the caches have none of it */
				once(&b, &own);
				b.loops = l;
			}
			took[h.n] = ns = once(&b, &own);
			v[h.n++] = value_of(t, own, b.loops);
		} while (h.n < MOST && (h.n < least || ticks_ns(ticks() - t0) + ns < slot * 1e9));
		wall = ticks_ns(ticks() - s0);
		if (again == 3 || median(took, h.n) >= target / 4) break;
	}
	/* How much of the time somebody else worked. A test that never waits had what it didn't get taken from it. For the others it's
	 * all the work there was, less their own; /proc/stat counts in hundredths of a second, hence the two. With the disk and the
	 * screen that can't be told: the kernel's and the X server's work is the test's own, done by others. */
	if (t->flags & BUSY) h.stolen = 1 - (used() - cpu) / wall;
	else if (t->flags & DISK || !strcmp(t->group, "graphics")) h.stolen = NAN;
	else {
		ours = used_by_all() - ours;
		h.stolen = ((busy_now(&all) - everybody) * 1e9 - ours - 20e6) / wall / (double)sysconf(_SC_NPROCESSORS_ONLN);
	}
	if (h.stolen < 0) h.stolen = 0;
	h.mhz[1] = processor_mhz();

	if (spoil && (!strcmp(spoil, t->name) || !strcmp(spoil, "all"))) ruin(&b);
	if (t->check) h.state = t->check(&b);
	else if (b.sum != (uint32_t)b.done * b.golden) h.state = no(&b, FAILED, "the work came out wrong (%08x, not %08x)", (unsigned)b.sum, (unsigned)((uint32_t)b.done * b.golden));
end:
	h.partners = used_by_peers();		/* nobody waits for them: the engine wouldn't know of it */
	if (t->finish) t->finish(&b);
	if (h.state != OK) h.n = 0;
	memcpy(h.why, b.why, sizeof h.why);
	put(fd, &h, sizeof h);
	put(fd, v, (size_t)h.n * sizeof *v);
	_exit(0);
}
