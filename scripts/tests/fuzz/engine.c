/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A small coverage-guided fuzzer, for machines with gcc and no libFuzzer or AFL++.
 * It drives the usual LLVMFuzzerTestOneInput(), so the targets also build with
 * clang -fsanitize=fuzzer. The code under test is built with gcc's
 * -fsanitize-coverage=trace-pc; this file is not.
 *
 *   target -s SECONDS -o OUTDIR [-d DICT] [-m MAXLEN] [-t MS] SEED...     fuzz
 *   target FILE...                                                       run each once
 *
 * The input being run is always in OUTDIR/current (a shared mapping), so it is there
 * whatever happens to the process. One slower than -t is kept as OUTDIR/slow-*, and
 * one that runs for ten times that ends the process (SIGALRM: "hang"). */
#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);
__attribute__((weak)) int LLVMFuzzerInitialize(int *argc, char ***argv);

#define MAP (1 << 16)
static uint8_t map[MAP], seen[MAP];
static uintptr_t prev;

void __sanitizer_cov_trace_pc(void)
{
	/* (position-independent programs move as a whole: only the low bits are used) */
	uintptr_t pc = (uintptr_t)__builtin_return_address(0);
	uintptr_t h = (pc ^ (pc >> 16)) & (MAP - 1);
	uint8_t *c = &map[(h ^ prev) & (MAP - 1)];
	if (*c < 255)
		++*c;
	prev = h >> 1;
}

static uint8_t bucket(uint8_t n)
{
	return n == 0 ? 0 : n == 1 ? 1 : n == 2 ? 2 : n == 3 ? 4 : n < 8 ? 8 : n < 16 ? 16 : n < 32 ? 32 : n < 128 ? 64 : 128;
}

static int new_coverage(void)
{
	int fresh = 0;
	for (int i = 0; i < MAP; i++) {
		uint8_t b = bucket(map[i]);
		if (b & ~seen[i]) {
			seen[i] |= b;
			fresh++;
		}
	}
	return fresh;
}

typedef struct { uint8_t *d; size_t n; } In;
static In *pool;
static size_t npool, apool;
static In dict[4096];
static size_t ndict;

static void keep(const uint8_t *d, size_t n)
{
	if (npool == apool)
		pool = realloc(pool, (apool = apool ? 2 * apool : 256) * sizeof *pool);
	pool[npool].d = malloc(n + 1);
	memcpy(pool[npool].d, d, n);
	pool[npool++].n = n;
}

static uint64_t rs;
static uint32_t rnd(uint32_t n)
{
	rs ^= rs << 13;
	rs ^= rs >> 7;
	rs ^= rs << 17;
	return n ? (uint32_t)((rs >> 16) % n) : 0;
}

static size_t insert(uint8_t *b, size_t n, size_t max, size_t at, const uint8_t *s, size_t k)
{
	if (k > max - n)
		k = max - n;
	memmove(b + at + k, b + at, n - at);
	memcpy(b + at, s, k);
	return n + k;
}

static size_t mutate(uint8_t *b, size_t n, size_t max)
{
	static uint8_t *tmp;
	if (!tmp)
		tmp = malloc(max + 1);
	for (int k = 1 + rnd(1 << rnd(5)); k > 0; k--) {
		size_t at = rnd(n + 1);
		switch (rnd(13)) {
		case 0:
			if (n) b[at % n] ^= 1 << rnd(8);
			break;
		case 1:
			if (n) b[at % n] = rnd(256);
			break;
		case 2: {                                     /* a number's edge, either way round */
			static const uint32_t E[] = {0, 1, 0x7f, 0x80, 0xff, 0x7fff, 0x8000, 0xffff, 0x7fffffff, 0x80000000u, 0xffffffffu, 0xfffffff0u, 0x10000, 0x40000000};
			uint32_t v = E[rnd(sizeof E / sizeof *E)];
			int w = 1 << rnd(3), be = rnd(2);
			if (n >= (size_t)w) {
				at %= n - w + 1;
				for (int i = 0; i < w; i++)
					b[at + (be ? w - 1 - i : i)] = v >> (8 * i);
			}
			break;
		}
		case 3: {                                     /* cut */
			if (!n) break;
			at %= n;
			size_t c = 1 + rnd(rnd(4) ? 16 : n);
			if (c > n - at) c = n - at;
			memmove(b + at, b + at + c, n - at - c);
			n -= c;
			break;
		}
		case 4: case 5: case 6:
			if (ndict) {
				In *w = &dict[rnd(ndict)];
				if (rnd(3) == 0 && at + w->n <= n)
					memcpy(b + at, w->d, w->n);
				else
					n = insert(b, n, max, at, w->d, w->n);
			}
			break;
		case 7: {                                     /* a piece of itself, elsewhere */
			if (!n) break;
			size_t f = rnd(n), c = 1 + rnd(n - f);
			memcpy(tmp, b + f, c);
			n = insert(b, n, max, at, tmp, c);
			break;
		}
		case 8: {                                     /* the same piece, many times over */
			if (!n || rnd(4)) break;
			size_t f = rnd(n), c = 1 + rnd(n - f < 64 ? n - f : 64), t = 1u << rnd(16), m = 0;
			for (; t && m + c <= max - n; t--, m += c)
				memcpy(tmp + m, b + f, c);
			n = insert(b, n, max, at, tmp, m);
			break;
		}
		case 9: {                                     /* a piece of another */
			In *o = &pool[rnd(npool)];
			if (!o->n) break;
			size_t f = rnd(o->n), c = 1 + rnd(o->n - f);
			n = insert(b, n, max, at, o->d + f, c);
			break;
		}
		case 10: {                                    /* a number written out */
			size_t i = at;
			while (i < n && (b[i] < '0' || b[i] > '9'))
				i++;
			if (i >= n) break;
			size_t e = i;
			while (e < n && b[e] >= '0' && b[e] <= '9')
				e++;
			static const char *const N[] = {"0", "1", "-1", "65536", "2147483647", "2147483648", "4294967295", "4294967296", "99999999999999999999", "1000000", "32"};
			const char *s = N[rnd(11)];
			memmove(b + i, b + e, n - e);
			n = insert(b, n - (e - i), max, i, (const uint8_t *)s, strlen(s));
			break;
		}
		case 11:
			if (!rnd(4)) n = at;                  /* stop short */
			break;
		case 12:
			if (n > 1) { size_t o = rnd(n); uint8_t t = b[at % n]; b[at % n] = b[o]; b[o] = t; }
			break;
		}
	}
	return n;
}

static uint8_t *slurp(const char *path, size_t *n)
{
	FILE *f = fopen(path, "rb");
	if (!f)
		return NULL;
	size_t a = 65536;
	uint8_t *d = malloc(a);
	*n = 0;
	for (size_t r; (r = fread(d + *n, 1, a - *n, f)) > 0;)
		if ((*n += r) == a)
			d = realloc(d, a *= 2);
	fclose(f);
	return d;
}

static void load_dict(const char *path)
{
	/* one per line; \n \r \t \\ \xNN */
	size_t n;
	uint8_t *d = slurp(path, &n);
	if (!d)
		return;
	for (size_t i = 0; i < n && ndict < 4096; i++) {
		uint8_t *w = malloc(n - i + 1);
		size_t k = 0;
		for (; i < n && d[i] != '\n'; i++) {
			if (d[i] == '\\' && i + 1 < n) {
				i++;
				if (d[i] == 'x' && i + 2 < n) {
					char h[3] = {d[i + 1], d[i + 2], 0};
					w[k++] = strtoul(h, NULL, 16);
					i += 2;
				} else
					w[k++] = d[i] == 'n' ? '\n' : d[i] == 'r' ? '\r' : d[i] == 't' ? '\t' : d[i];
			} else
				w[k++] = d[i];
		}
		if (k)
			dict[ndict].d = w, dict[ndict++].n = k;
	}
	free(d);
}

static double now(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec / 1e9;
}

static double cpu(void)
{
	struct timespec t;
	clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t);
	return t.tv_sec + t.tv_nsec / 1e9;
}

static void on_alarm(int s)
{
	(void)s;
	static const char m[] = "\nengine: hang\n";
	if (write(2, m, sizeof m - 1) < 0) {}
	abort();
}

static double run(const uint8_t *d, size_t n, int ms)
{
	/* exactly its size, so reading past the end is seen */
	uint8_t *c = malloc(n ? n : 1);
	memcpy(c, d, n);
	memset(map, 0, sizeof map);
	prev = 0;
	struct itimerval it = {{0, 0}, {ms / 100, (ms % 100) * 10000}};
	setitimer(ITIMER_PROF, &it, NULL);           /* (processor time: this machine is shared) */
	double t = cpu();
	LLVMFuzzerTestOneInput(c, n);
	t = cpu() - t;
	memset(&it, 0, sizeof it);
	setitimer(ITIMER_PROF, &it, NULL);
	free(c);
	return t;
}

int main(int argc, char **argv)
{
	int secs = 0, ms = 1000, o;
	size_t max = 65536;
	const char *out = NULL;
	if (LLVMFuzzerInitialize)
		LLVMFuzzerInitialize(&argc, &argv);
	while ((o = getopt(argc, argv, "s:o:d:m:t:")) != -1) {
		if (o == 's') secs = atoi(optarg);
		else if (o == 'o') out = optarg;
		else if (o == 'd') load_dict(optarg);
		else if (o == 'm') max = atoi(optarg);
		else if (o == 't') ms = atoi(optarg);
		else return 2;
	}
	signal(SIGPROF, on_alarm);
	if (!secs) {
		for (int i = optind; i < argc; i++) {
			size_t n = 0;
			uint8_t *d = slurp(argv[i], &n);
			if (!d) { perror(argv[i]); return 2; }
			double t = run(d, n, ms);
			struct rusage u;
			getrusage(RUSAGE_SELF, &u);
			fprintf(stderr, "ok %s: %zu bytes, %.3f s, peak %ld KB\n", argv[i], n, t, u.ru_maxrss);
			free(d);
		}
		return 0;
	}
	if (!out)
		return 2;
	char path[4096];
	mkdir(out, 0700);
	snprintf(path, sizeof path, "%s/current", out);
	int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0600);
	if (fd < 0 || ftruncate(fd, max + 8)) { perror(path); return 2; }
	uint8_t *cur = mmap(NULL, max + 8, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	rs = (uint64_t)time(NULL) * 1000003 ^ ((uint64_t)getpid() << 32) ^ 88172645463325252ull;
	unsigned long runs = 0, slow = 0;
#define GO(len) do { \
		uint32_t l_ = (uint32_t)(len); \
		memcpy(cur, &l_, 4); \
		double t_ = run(cur + 8, (len), ms); \
		runs++; \
		if (t_ * 1000 > ms && slow < 5) { \
			snprintf(path, sizeof path, "%s/slow-%d-%lu", out, getpid(), slow++); \
			FILE *f_ = fopen(path, "wb"); \
			if (f_) fwrite(cur + 8, 1, (len), f_), fclose(f_); \
			fprintf(stderr, "engine: slow, %.1f s: %s\n", t_, path); \
		} \
	} while (0)
	for (int i = optind; i < argc; i++) {
		DIR *dir = opendir(argv[i]);
		struct dirent *e = NULL;
		do {
			if (dir && !(e = readdir(dir)))
				break;
			if (dir && e->d_name[0] == '.')
				continue;
			snprintf(path, sizeof path, dir ? "%s/%s" : "%s", argv[i], dir ? e->d_name : "");
			size_t n = 0;
			uint8_t *d = slurp(path, &n);
			if (!d)
				continue;
			if (n > max) n = max;
			memcpy(cur + 8, d, n);
			free(d);
			GO(n);
			new_coverage();
			keep(cur + 8, n);
		} while (dir);
		if (dir)
			closedir(dir);
	}
	if (!npool)
		keep((const uint8_t *)"", 0);
	double end = now() + secs;
	while (now() < end) {
		/* the newest finds more often than the old */
		In *s = &pool[rnd(3) ? rnd(npool) : npool - 1 - rnd(npool < 16 ? npool : 16)];
		memcpy(cur + 8, s->d, s->n);
		size_t n = mutate(cur + 8, s->n, max);
		GO(n);
		if (new_coverage()) {
			keep(cur + 8, n);
			snprintf(path, sizeof path, "%s/corpus", out);
			mkdir(path, 0700);
			snprintf(path, sizeof path, "%s/corpus/%d-%zu", out, getpid(), npool);
			FILE *f = fopen(path, "wb");
			if (f) fwrite(cur + 8, 1, n, f), fclose(f);
		}
	}
	int cov = 0;
	for (int i = 0; i < MAP; i++)
		cov += seen[i] != 0;
	fprintf(stderr, "engine: done: %lu runs, %zu inputs kept, %d edges\n", runs, npool, cov);
	return 0;
}
