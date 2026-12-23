/* swtime: what the kernel costs a program, with and without vector and floating point registers in use.
 *   swtime [-q] [part ...]     parts: call regs switch cold signal page fork start   (default: all)
 * Each line: the fastest and the middle of 9 runs, in nanoseconds and (at the processor's clock) cycles. */
#define _GNU_SOURCE
#include <fcntl.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/time.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "regs.h"

#define RUNS 9
static double mhz;
static int quick;

static double now(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1e9 + t.tv_nsec;
}

static int up(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }

static double best(const char *name, double *v, int n)
{
	qsort(v, n, sizeof *v, up);
	printf("%-52s %9.0f ns %9.0f ns %8.0f cycles\n", name, v[0], v[n / 2], v[0] * mhz / 1000);
	fflush(stdout);
	return v[0];
}

static void diff(const char *name, double a, double b)
{
	printf("  = %-48s %9.0f ns %12s %8.0f cycles\n", name, a - b, "", (a - b) * mhz / 1000);
	fflush(stdout);
}

/* ---- one call ---- */
static double call_run(int kind, int n)
{
	double t = now();
	char c = 0;
	static int nul = -1, zero = -1;
	if (nul < 0) nul = open("/dev/null", O_WRONLY), zero = open("/dev/zero", O_RDONLY);
	for (int i = 0; i < n; i++)
		switch (kind) {
		case 0: syscall(SYS_getppid); break;
		case 1: if (write(nul, &c, 1)) {} break;
		case 2: if (read(zero, &c, 1)) {} break;
		case 3: syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &(struct { int32_t s, ns; }){ 0 }); break;
		}
	return (now() - t) / n;
}

static void calls(void)
{
	static const char *const name[] = { "system call: getppid", "system call: write 1 byte to /dev/null", "system call: read 1 byte from /dev/zero",
		"system call: clock_gettime" };
	for (int k = 0; k < 4; k++) {
		double v[RUNS];
		for (int i = 0; i < RUNS; i++) v[i] = call_run(k, quick ? 200 : 20000);
		best(name[k], v, RUNS);
	}
}

/* ---- switches: a byte goes to and fro between two processes ----
 * use: 0 no registers, 1 vector, 2 floating point, 3 both. mem: so much memory each reads in its turn (what a real program does to the caches). */
static void walk(const volatile char *m, int bytes)
{
	for (int i = 0; i < bytes; i += 32) (void)m[i];
}

static double pair(int use_a, int use_b, int mem, int n)
{
	int a[2], b[2];
	char c = 0;
	if (pipe(a) || pipe(b)) return 0;
	char *m = NULL;
	if (mem) {
		m = mmap(NULL, mem, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		if (m == MAP_FAILED) return 0;
		memset(m, 1, mem);
	}
	pid_t kid = fork();
	if (kid == 0) {
		close(a[1]); close(b[0]);
		if (mem) memset(m, 2, mem);                             /* pages of its own */
		while (read(a[0], &c, 1) == 1) {
			if (use_b & 1) vec_one();
			if (use_b & 2) fp_one();
			if (mem) walk(m, mem);
			if (write(b[1], &c, 1) != 1) break;
		}
		_exit(0);
	}
	close(a[0]); close(b[1]);
	double t = 0;
	for (int i = -20; i < n; i++) {
		if (i == 0) t = now();
		if (use_a & 1) vec_one();
		if (use_a & 2) fp_one();
		if (mem) walk(m, mem);
		if (write(a[1], &c, 1) != 1 || read(b[0], &c, 1) != 1) break;
	}
	t = (now() - t) / n / 2;                                        /* two switches each time round */
	close(a[1]); close(b[0]);
	if (kid > 0) waitpid(kid, NULL, 0);
	if (m) munmap(m, mem);
	return t;
}

static void switches(int cold)
{
	static const int sizes[] = { 0, 16 << 10, 64 << 10, 256 << 10, 768 << 10 };
	static const char *const what[] = { "nothing", "vector", "floating point", "both" };
	for (int s = cold ? 1 : 0; s < (cold ? 5 : 1); s++) {
		double v[4][RUNS], r[4];
		int n = quick ? 40 : sizes[s] >= 256 << 10 ? 60 : cold ? 400 : 3000;
		/* In turn, so that a disturbance hits all of them. */
		for (int i = 0; i < RUNS; i++)
			for (int u = 0; u < 4; u++) v[u][i] = pair(u, u, sizes[s], n);
		for (int u = 0; u < 4; u++) {
			char l[80];
			snprintf(l, sizeof l, "switch, both use %s, %d KB read", what[u], sizes[s] >> 10);
			r[u] = best(l, v[u], RUNS);
		}
		diff("the vector registers", r[1], r[0]);
		diff("the floating point registers", r[2], r[0]);
		diff("both", r[3], r[0]);
	}
	if (cold) return;
	double v[2][RUNS], r[2];
	for (int i = 0; i < RUNS; i++) v[0][i] = pair(0, 0, 0, quick ? 40 : 3000), v[1][i] = pair(1, 0, 0, quick ? 40 : 3000);
	r[0] = best("switch, nothing", v[0], RUNS);
	r[1] = best("switch, only one of the two uses vector", v[1], RUNS);
	diff("the vector registers, per switch of either", r[1], r[0]);
}

/* ---- the registers themselves: the kernel's old way to save and load them, and that of patch 0050, on this processor, without a new kernel ---- */
void walk_ways(void (*f)(void *), char **list, int n);
void vr_save_old(void *), vr_save_new(void *), vr_load_old(void *), vr_load_new(void *), fp_save_old(void *), fp_save_new(void *), fp_load_old(void *),
	fp_load_new(void *), way_none(void *);
void i_nop(int), i_sync(int), i_isync(int), i_storesync(int), i_atomic(int), i_dcbz(int), i_mftb(int), i_vrsave(int);

static void ways(void)
{
	static const struct { const char *name; void (*f)(void *); } w[] = {
		{ "", way_none },
		{ "save 32 vector registers, as now", vr_save_old }, { "save 32 vector registers, by line", vr_save_new },
		{ "load 32 vector registers, as now", vr_load_old }, { "load 32 vector registers, by line", vr_load_new },
		{ "save 32 floating point registers, as now", fp_save_old }, { "save 32 floating point registers, by line", fp_save_new },
		{ "load 32 floating point registers, as now", fp_load_old }, { "load 32 floating point registers, by line", fp_load_new } };
	enum { W = sizeof w / sizeof *w };
	/* one block a page, 8 pages: in the L1 cache; 160: in the L2; 4096: neither */
	static const struct { const char *name; int blocks; } s[] = { { "L1 cache", 8 }, { "L2 cache", 160 }, { "memory", 4096 } };
	char *m = mmap(NULL, 4096 * 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	static char *list[4096];
	if (m == MAP_FAILED) return;
	memset(m, 0, 4096 * 4096);
	for (int z = 0; z < 3; z++) {
		int n = s[z].blocks, turns = quick ? 1 : 16384 / n;
		/* in no order, at another place in each page: so that they don't fall on the same lines of the caches */
		for (int i = 0; i < n; i++) list[i] = m + i * 4096 + (i * 7 % 5) * 672 / 32 * 32;
		unsigned r = 12345;
		for (int i = n - 1; i > 0; i--) { r = r * 1103515245 + 12345; int j = (r >> 8) % (i + 1); char *t = list[i]; list[i] = list[j]; list[j] = t; }
		double v[W][RUNS], base = 0, old = 0;
		for (int i = 0; i < RUNS; i++)
			for (int k = 0; k < W; k++) {
				walk_ways(w[k].f, list, n);
				double t = now();
				for (int q = 0; q < turns; q++) walk_ways(w[k].f, list, n);
				v[k][i] = (now() - t) / turns / n;
			}
		for (int k = 0; k < W; k++) {
			qsort(v[k], RUNS, sizeof(double), up);
			if (k == 0) { base = v[0][0]; continue; }
			double x = v[k][0] - base;
			printf("%-42s in %-8s %8.0f ns %9.0f ns %8.0f cycles", w[k].name, s[z].name, x, v[k][RUNS / 2] - base, x * mhz / 1000);
			if (k & 1) old = x, putchar('\n');
			else printf("   %+.0f ns\n", x - old);
		}
		fflush(stdout);
	}
	munmap(m, 4096 * 4096);
	static const struct { const char *name; void (*f)(int); } in[] = { { "", i_nop }, { "sync", i_sync }, { "isync", i_isync }, { "a store and sync", i_storesync },
		{ "lwarx and stwcx.", i_atomic }, { "dcbz of a line in the cache", i_dcbz }, { "mftb", i_mftb }, { "mfspr VRSAVE", i_vrsave } };
	double nop = 0;
	for (unsigned k = 0; k < sizeof in / sizeof *in; k++) {
		double v[RUNS];
		int n = quick ? 100 : 5000;
		for (int i = 0; i < RUNS; i++) { double t = now(); in[k].f(n); v[i] = (now() - t) / n / 8; }
		qsort(v, RUNS, sizeof *v, up);
		if (k == 0) nop = v[0];
		else printf("instruction: %-39s %9.1f ns %21.1f cycles\n", in[k].name, v[0] - nop, (v[0] - nop) * mhz / 1000);
	}
	fflush(stdout);
}

/* ---- signals ---- */
static volatile int handled;
static void handler(int s) { (void)s; handled++; }

static void signals(void)
{
	signal(SIGUSR2, handler);
	static const char *const what[] = { "nothing", "vector", "floating point", "both" };
	for (int u = 0; u < 4; u++) {
		double v[RUNS];
		int n = quick ? 40 : 3000;
		for (int i = 0; i < RUNS; i++) {
			double t = now();
			for (int k = 0; k < n; k++) {
				if (u & 1) vec_one();
				if (u & 2) fp_one();
				raise(SIGUSR2);
			}
			v[i] = (now() - t) / n;
		}
		char l[80];
		snprintf(l, sizeof l, "signal to itself, using %s", what[u]);
		best(l, v, RUNS);
	}
}

/* ---- pages ---- */
static void pages(void)
{
	enum { N = 1024 };
	double f[RUNS], u[RUNS], r[RUNS], w[RUNS], p[RUNS];
	char path[64];
	snprintf(path, sizeof path, "./swtime.%d", (int)getpid());
	int fd = open(path, O_RDWR | O_CREAT | O_EXCL, 0600);
	if (fd >= 0) {
		unlink(path);
		static char buf[4096];
		for (int i = 0; i < N; i++) if (write(fd, buf, 4096) != 4096) { close(fd); fd = -1; break; }
	}
	for (int i = 0; i < RUNS; i++) {
		char *m = mmap(NULL, N * 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		double t = now();
		for (int k = 0; k < N; k++) m[k * 4096] = 1;
		f[i] = (now() - t) / N;
		t = now();
		mprotect(m, N * 4096, PROT_READ);
		p[i] = (now() - t) / N;
		t = now();
		munmap(m, N * 4096);
		u[i] = (now() - t) / N;
		if (fd < 0) continue;
		m = mmap(NULL, N * 4096, PROT_READ, MAP_SHARED, fd, 0);
		t = now();
		for (int k = 0; k < N; k++) (void)*(volatile char *)(m + k * 4096);
		r[i] = (now() - t) / N;
		t = now();
		munmap(m, N * 4096);
		w[i] = (now() - t) / N;
	}
	best("page: first write to a new one", f, RUNS);
	best("page: made read-only, each", p, RUNS);
	best("page: given back (munmap), each", u, RUNS);
	if (fd >= 0) {
		best("page: first read of a file's, in memory, each", r, RUNS);
		best("page: a file's, given back, each", w, RUNS);
		close(fd);
	}
}

/* ---- processes ---- */
static void forks(void)
{
	static const int sizes[] = { 0, 512, 2048 };
	for (int s = 0; s < 3; s++) {
		char *m = NULL;
		if (sizes[s]) {
			m = mmap(NULL, sizes[s] * 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
			if (m == MAP_FAILED) return;
			memset(m, 1, sizes[s] * 4096);
		}
		double v[RUNS];
		int n = quick ? 3 : 30;
		for (int i = 0; i < RUNS; i++) {
			double t = now();
			for (int k = 0; k < n; k++) {
				pid_t c = fork();
				if (c == 0) _exit(0);
				if (c > 0) waitpid(c, NULL, 0);
				for (int q = 0; q < sizes[s]; q += 16) m[q * 4096] = k;
			}
			v[i] = (now() - t) / n;
		}
		char l[80];
		snprintf(l, sizeof l, "fork, exit and wait, %d MB in use", sizes[s] / 256);
		best(l, v, RUNS);
		if (m) munmap(m, sizes[s] * 4096);
	}
	double v[RUNS];
	int n = quick ? 3 : 30;
	for (int i = 0; i < RUNS; i++) {
		double t = now();
		for (int k = 0; k < n; k++) {
			pid_t c = fork();
			if (c == 0) { execl("/bin/true", "true", (char *)NULL); _exit(9); }
			if (c > 0) waitpid(c, NULL, 0);
		}
		v[i] = (now() - t) / n;
	}
	best("fork, exec /bin/true and wait", v, RUNS);
	/* a real shell, with its libraries: what a start script does all day */
	static const struct { const char *name, *cmd; int n; } sh[] = {
		{ "a shell: one ( : ), a fork of itself", "i=0; while [ $i -lt %d ]; do ( : ); i=$((i+1)); done", 100 },
		{ "a shell: one /bin/true", "i=0; while [ $i -lt %d ]; do /bin/true; i=$((i+1)); done", 60 },
		{ "a shell: one x=$(echo y)", "i=0; while [ $i -lt %d ]; do x=$(echo y); i=$((i+1)); done", 100 } };
	for (unsigned k = 0; k < sizeof sh / sizeof *sh; k++) {
		char cmd[200], none[200];
		int turns = quick ? 3 : sh[k].n;
		snprintf(cmd, sizeof cmd, sh[k].cmd, turns);
		snprintf(none, sizeof none, "i=0; while [ $i -lt %d ]; do :; i=$((i+1)); done", turns);
		for (int i = 0; i < RUNS; i++) {
			double t = now();
			if (system(cmd)) return;
			double u = now();
			if (system(none)) return;
			v[i] = ((u - t) - (now() - u)) / turns;
		}
		best(sh[k].name, v, RUNS);
	}
}

/* ---- a program's start: how much of it is the kernel's ---- */
static void starts(void)
{
	static char *const cmd[][5] = { { "/bin/true" }, { "/bin/sh", "-c", ":" }, { "/usr/bin/python3", "-c", "pass" }, { "/usr/bin/gtk-launch", "--version" } };
	static const char *const what[] = { "/bin/true", "a shell", "python3, doing nothing", "gtk-launch --version (all of GTK loaded)" };
	printf("%-42s %9s %9s %9s %9s\n", "", "ms in all", "program", "kernel", "faults");
	for (int k = 0; k < 4; k++) {
		if (access(cmd[k][0], X_OK)) continue;
		double w[RUNS], u[RUNS], y[RUNS], f[RUNS];
		int n = quick ? 1 : k < 2 ? 20 : 2;
		for (int i = 0; i < RUNS; i++) {
			w[i] = u[i] = y[i] = f[i] = 0;
			for (int q = 0; q < n; q++) {
				double t = now();
				pid_t c = vfork();
				if (c == 0) {
					int nul = open("/dev/null", O_RDWR);
					dup2(nul, 1); dup2(nul, 2);
					execv(cmd[k][0], cmd[k]);
					_exit(127);
				}
				struct rusage r;
				if (c < 0 || wait4(c, NULL, 0, &r) != c) return;
				w[i] += (now() - t) / n / 1e6;
				u[i] += (r.ru_utime.tv_sec * 1e3 + r.ru_utime.tv_usec / 1e3) / n;
				y[i] += (r.ru_stime.tv_sec * 1e3 + r.ru_stime.tv_usec / 1e3) / n;
				f[i] += (double)r.ru_minflt / n;
			}
		}
		qsort(w, RUNS, sizeof *w, up); qsort(u, RUNS, sizeof *u, up); qsort(y, RUNS, sizeof *y, up); qsort(f, RUNS, sizeof *f, up);
		printf("start: %-35s %9.2f %9.2f %9.2f %9.0f\n", what[k], w[RUNS / 2], u[RUNS / 2], y[RUNS / 2], f[RUNS / 2]);
		fflush(stdout);
	}
}

int main(int argc, char **argv)
{
	int first = 1;
	if (argc > 1 && !strcmp(argv[1], "-q")) quick = 1, first = 2;
	FILE *f = fopen("/proc/cpuinfo", "r");
	char l[200];
	while (f && fgets(l, sizeof l, f)) {
		char *c = strchr(l, ':');
		if (!strncmp(l, "clock", 5) && c && !mhz) mhz = atof(c + 1);
	}
	if (f) fclose(f);
	cpu_set_t one;
	CPU_ZERO(&one); CPU_SET(0, &one);
	sched_setaffinity(0, sizeof one, &one);                         /* both ends on one processor: it's the switch that counts */
	signal(SIGPIPE, SIG_IGN);
	printf("processor at %.0f MHz\n%-52s %12s %12s\n", mhz, "", "fastest", "middle");
#define WANTED(x) ({ int y = argc <= first; for (int i = first; i < argc; i++) y |= !strcmp(argv[i], x); y; })
	if (WANTED("call")) calls();
	if (WANTED("regs")) ways();
	if (WANTED("switch")) switches(0);
	if (WANTED("cold")) switches(1);
	if (WANTED("signal")) signals();
	if (WANTED("page")) pages();
	if (WANTED("fork")) forks();
	if (WANTED("start")) starts();
	return 0;
}
