/* SPDX-License-Identifier: GPL-2.0-or-later */
/* g4-bench: what its parts share.
 *
 * A test is one line in a table (struct test): its name, its unit, and the functions that
 * get it ready, do the work, and check that the work was right. The engine (engine.c) does
 * everything else: how often, how long, in which order, and what disturbed it. */
#ifndef G4_BENCH_H
#define G4_BENCH_H

#include <stddef.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/types.h>

#define BENCH_VERSION "1.1"

/* ---- A test ---- */

enum better { HIGHER, LOWER };			/* which way is good */
enum unit { NS, US, MS, MBS, MOPS, FPS };	/* what a sample is in: see units[] in engine.c */
enum state { OK, SKIPPED, FAILED };		/* prepare's and check's answers, and a test's end */

enum {
	QUICK = 1,	/* in a quick run too */
	BUSY = 2,	/* works all the time: if it doesn't get the processor, something else had it */
	ALTIVEC = 4,	/* needs AltiVec */
	ALLCPUS = 8,	/* every processor at once: skipped where there's one */
	DISK = 16,	/* uses the run's file */
};

struct bench;
struct test {
	const char *name, *group, *title;
	enum unit unit;
	double amount;			/* how much one loop does: operations, bytes, pages */
	unsigned flags;
	long a, b, c;			/* its own: sizes and variants */
	enum state (*prepare)(struct bench *);	/* not timed; says why in b->why if it can't */
	void (*run)(struct bench *);	/* b->loops times the work: this alone is timed */
	enum state (*check)(struct bench *);	/* NULL: b->sum must be b->done times b->golden */
	void (*finish)(struct bench *);
};

/* One test at work, in a process of its own. */
struct bench {
	const struct test *t;
	uint64_t loops;			/* how often run() does the work now */
	uint64_t done;			/* and has done it so far, before this run() */
	uint32_t sum, golden;		/* what the work came to, and what one loop must come to */
	double own_ns;			/* a run() that times itself puts the time here, else < 0 */
	unsigned seed;			/* this round's: page orders */
	int disk;			/* the run's file, or -1 */
	uint64_t disk_bytes;
	void *p[6];			/* the test's own things */
	size_t n[6];
	int fd[6];
	char why[200];
};

extern const struct test cpu_tests[], vector_tests[], memory_tests[], copy_tests[], libc_tests[], kernel_tests[], work_tests[], disk_tests[];
extern const struct test x_tests[], gl_tests[];		/* g4-bench-x */
void graphics_name(char *s, size_t n);
int x_shown(void *display, unsigned long window);

/* ---- For writing tests ---- */

#define NOINLINE __attribute__((noinline, noclone))
/* The compiler can't know what's in x after this, nor that memory is as it was: so it can't work anything out
 * beforehand, or leave out what it thinks nobody looks at. */
#define HIDE(x) __asm__ volatile("" : "+r"(x) : : "memory")
#define KEEP(x) __asm__ volatile("" : : "r"(x) : "memory")
#define LINE 64		/* apart enough for the caches: a G4's second level has lines of 64 bytes, in two halves */

enum state no(struct bench *b, enum state s, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
void *pages(struct bench *b, size_t bytes);	/* memory of its own, touched in a random order; never NULL */
uint32_t rnd(uint32_t *state);			/* the same numbers on every Mac */
void fill_random(void *p, size_t bytes, uint32_t seed);	/* the same bytes on every Mac */
uint32_t crc32_of(const void *p, size_t n);	/* slow and plain: for checks */
int same(const void *a, const void *b, size_t n);	/* and so is this: memcmp may be what's being tested */
int has_altivec(void);
int cpus(void);
pid_t peer(void);				/* fork, and the child ends with its parent */
double now_ns(void);

/* AltiVec state (altivec.c): all 32 registers, for the tests of what the kernel does with them */
void vec_load(uint32_t seed);			/* a pattern in every register */
void vec_touch(void);				/* changes v0 and v31 */
int vec_right(uint32_t seed, uint32_t touches);	/* are all 32 as they must be? */
void fp_load(uint32_t seed);
void fp_touch(void);
int fp_right(uint32_t seed, uint32_t touches);

/* ---- The clock (clock.c) ---- */

uint64_t ticks(void);
double ticks_ns(uint64_t t);
void clock_start(void);
extern double timebase_hz;		/* what ticks() counts in */
extern int clock_is_timebase;		/* the PowerPC's own, or the kernel's clock */
extern double timebase_off;		/* how far the two are apart, as a part: 0.0001 */
double processor_mhz(void);		/* measured, in about 0.3 ms */

/* ---- Statistics (stats.c) ---- */

double median(const double *v, int n);
double mad(const double *v, int n);	/* the median distance from the median */
double student_p(double t, double df);	/* two-sided */
double student_t(double p, double df);	/* the t that has this p */
struct interval { double middle, low, high; };
/* The interval that has the true value in it, 95 times in 100, from the medians of the rounds. */
struct interval interval_of(const double *rounds, int n);

struct side { int files; int *rounds; double **medians; };	/* one side of a comparison: each file's rounds' medians */
struct change {
	double times, low, high;	/* B's value over A's, and its 95% interval */
	double p;			/* how likely so much is by chance */
	double sees;			/* the smallest change this could have found, as a part: 0.03 */
	int by_file;			/* the files of a side differ more than their rounds: they're what's counted */
};
int change_between(const struct side *a, const struct side *b, int tests, double moves, struct change *c);	/* 0: too few rounds */
void holm(const double *p, int n, double alpha, char *real);
struct spread { double rounds, starts, range; int sure; };	/* parts: 0.03; sure: the files differ by more than their rounds explain */
int spread_of(const struct side *s, struct spread *r);		/* 0: it takes two files, of two rounds at least */

/* ---- JSON (json.c) ---- */

enum jtype { JNULL, JBOOL, JNUM, JSTR, JARR, JOBJ };
struct json { enum jtype type; double num; char *str; char *key; struct json *child, *next; };
struct json *json_read(const char *text, size_t n, char *why, size_t whyn);	/* NULL, and why */
struct json *json_file(const char *path, char *why, size_t whyn);
void json_free(struct json *);
const struct json *json_get(const struct json *, const char *key);	/* NULL where there's none */
const char *json_str(const struct json *, const char *key, const char *or);
double json_num(const struct json *, const char *key, double or);
int json_len(const struct json *);
void json_puts(FILE *, const char *s);		/* with its quotes */
void json_putn(FILE *, double v);		/* null for what isn't a number */

/* ---- The Mac (machine.c) ---- */

struct cache { int level; char type[12]; long bytes, line, ways; };
struct machine {
	char model[64], processor[96], pvr[16], os[96], kernel[96], build[160], cmdline[1024], libc[32], libc_id[12], tunables[200], card[96], power[12];
	double clock_mhz, bus_mhz;
	long memory, page;		/* MB, and bytes */
	int cpus, altivec, linked_static, ncaches;
	struct cache cache[8];
};
void machine_read(struct machine *);
void cmdline_clean(const char *in, char *out, size_t n);	/* without what names this one Mac */
struct sensor { char name[48], path[160]; double first, last, most; };
int sensors_find(struct sensor *, int max);
double sensor_read(const struct sensor *);	/* degrees C, or NAN */
double busy_now(double *all);			/* /proc/stat: seconds of work so far, by everybody */
extern char self_path[];		/* this program, however it was started */
extern char *self_start[];		/* and what starts it again the same way, for nothing: the loader first, if it was started by one */

/* ---- The run (engine.c) ---- */

struct round { enum state state; uint64_t loops; int n; double *v; double mhz[2], stolen, temperature; int again; };
struct outcome {
	const struct test *t;
	enum state state;
	char why[200];
	int nrounds;
	struct round *r;
	struct interval mid;
	double mad;
	int f_clock, f_load, f_noisy;
};
struct options {
	int full, rounds;
	double seconds;			/* for the whole run */
	const char *only, *dir;
	unsigned seed;
	int events, quiet;
	const char *spoil;		/* for the tests: this test's work is made wrong */
};
struct run {
	struct options o;
	struct machine m;
	char date[32];
	double up;			/* seconds since the Mac was started */
	double partners;		/* seconds of work by the tests' partners */
	double took, slot, busy_before, busy_other, mhz_most, mhz_least;
	int finished, rounds, nout, nsensors, nnotes;
	struct outcome *out;
	struct sensor sensor[6];
	struct { char kind[12], text[220]; } note[12];
};
extern const char *const units[], *const groups[], *const group_titles[];
int unit_better(enum unit);		/* HIGHER or LOWER */
const struct test *test_at(int i);	/* every test there is, then NULL */
int test_wanted(const struct test *, const struct options *);
int name_matches(const char *name, const char *patterns);
int bench_run(struct run *);		/* 0, or an exit status */
extern volatile sig_atomic_t stop;	/* somebody wants the run to end */
int disk_fill(int fd, uint64_t bytes);
int bench_round(char **a);			/* one test, once, in the process that "--round" started */
void work(const struct test *, int fd, double slot, uint64_t loops, unsigned seed, int disk, uint64_t disk_bytes, const char *spoil) __attribute__((noreturn));

/* ---- What it says (report.c) ---- */

int result_write(const struct run *, FILE *);
int show(const char *file, int details);
int compare(char **a, int na, char **b, int nb, double least, int json, int all);
double moves_of(const char *test);	/* noise.c: how much a run's middle moves with nothing changed; 0 where that isn't known */
extern int compare_anyway;	/* also what was disturbed in most of its rounds */
int spread(char **f, int n);
extern const struct ratio { const char *title, *a, *b; } ratios[];

#endif
