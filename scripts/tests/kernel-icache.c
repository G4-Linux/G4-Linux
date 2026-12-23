/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Does new code always reach the instruction cache? For G4s, whose instruction cache isn't kept in step by the hardware
 * (kernel/patches/linux/0040: the kernel flushes only pages that are mapped executable).
 *
 * Each case makes pages of functions that return a fresh number every round, so that running stale instructions gives a
 * wrong answer, or a crash, which is caught and counted. old() runs old code in pages that are freed just before, so
 * their frames, and the lines of the instruction cache that hold them, are likely to be used again.
 *
 * Who has to flush:  K the kernel (it made the page, or its copy)    P the program did, by the rules, and that must be enough
 * The first CONTROL breaks the rules on purpose. It MUST show stale code on a real G4: if it doesn't, the machine doesn't
 * provoke the fault and the other results prove nothing (as in an emulator, which only shows that nothing crashes).
 *
 * As an ordinary user:  kernel-icache [ROUNDS [FOLDER]]    0 passed, 1 failed, 3 inconclusive (no stale code in the control)
 * With two processors, writing and running are on different ones where a case has two processes.
 * With swap (zram will do), the paging cases are proven; without, they say so.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/personality.h>
#include <sys/ptrace.h>
#include <sys/resource.h>
#include <sys/shm.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define PG 4096
#define NP 4		/* pages a round */
#define FN 32		/* bytes a function: one cache line */
#define N ((size_t)NP * PG)
#define RW (PROT_READ | PROT_WRITE)
#define RX (PROT_READ | PROT_EXEC)
#define RWX (RW | PROT_EXEC)
#define ANON (MAP_PRIVATE | MAP_ANONYMOUS)
#define UNPROVEN 1000000	/* the pages never left memory */
#ifndef MADV_PAGEOUT
#define MADV_PAGEOUT 21
#endif

typedef uint32_t (*fn)(void);
static sigjmp_buf jb;
static volatile sig_atomic_t in;
static char dir[200], self[300];
static char buf[NP * PG];
static unsigned rnd = 7;
static int cpus;

static void bad(int s) { if (in) siglongjmp(jb, s); _exit(99); }

static void gen(uint32_t *p, uint32_t v)
{
	for (size_t i = 0; i < N / 4; i += FN / 4) {
		uint32_t x = v + i;
		p[i] = 0x3c600000 | (x >> 16);		/* lis r3,x@h */
		p[i + 1] = 0x60630000 | (x & 0xffff);	/* ori r3,r3,x@l */
		p[i + 2] = 0x4e800020;			/* blr */
		for (int k = 3; k < 8; k++)
			p[i + k] = 0x60000000;		/* nop */
	}
}

static int run(void *p, uint32_t v)
{
	volatile int wrong = 0;
	for (volatile size_t i = 0; i < N / 4; i += FN / 4) {
		if (sigsetjmp(jb, 1)) { wrong++; in = 0; continue; }
		in = 1;
		uint32_t r = ((fn)((uint32_t *)p + i))();
		in = 0;
		if (r != v + i)
			wrong++;
	}
	return wrong;
}

static void flush(void *p, size_t n)
{
	for (size_t o = 0; o < n; o += 32) __asm__ volatile("dcbst 0,%0" :: "r"((char *)p + o));
	__asm__ volatile("sync");
	for (size_t o = 0; o < n; o += 32) __asm__ volatile("icbi 0,%0" :: "r"((char *)p + o));
	__asm__ volatile("sync; isync");
}

static void *map(int prot, int fl, int fd)
{
	void *p = mmap(0, N, prot, fl, fd, 0);
	if (p == MAP_FAILED) _exit(97);
	return p;
}

static uint32_t val(void) { rnd = rnd * 1103515245u + 12345; return (rnd >> 4) & 0x0fff0000; }

/* leave old code in the instruction cache, and free its frames */
static void old(void)
{
	uint32_t v = val();
	char *p = map(RWX, ANON, -1);
	gen((void *)p, v); flush(p, N); run(p, v);
	munmap(p, N);
}

static int file(const char *n)
{
	char f[300];
	snprintf(f, sizeof f, "%s/%s.%d", dir, n, getpid());
	int fd = open(f, O_RDWR | O_CREAT | O_TRUNC, 0700);
	if (fd < 0) _exit(96);
	unlink(f);
	return fd;
}

static void put(int fd, uint32_t v) { gen((void *)buf, v); if (pwrite(fd, buf, N, 0) != (ssize_t)N) _exit(95); }
static void look(volatile char *p) { for (size_t i = 0; i < N; i += PG) (void)p[i]; }
/* one word a page, a nop for a nop that is never run: the kernel has to give the page a copy of its own */
static void own(char *p) { for (size_t i = 0; i < N; i += PG) ((volatile uint32_t *)p)[(i + PG - 4) / 4] = 0x60000000; }
static int in_memory(void *p)
{
	unsigned char m[NP];
	int n = 0;
	if (mincore(p, N, m)) return NP;
	for (int i = 0; i < NP; i++) n += m[i] & 1;
	return n;
}
static void on_cpu(int c) { cpu_set_t s; if (cpus < 2) return; CPU_ZERO(&s); CPU_SET(c, &s); sched_setaffinity(0, sizeof s, &s); }
static int child_said(pid_t k) { int st; waitpid(k, &st, 0); return WIFEXITED(st) ? WEXITSTATUS(st) : NP * PG / FN; }
static int cap(int w) { return w > 250 ? 250 : w; }

/* ---- controls ---- */
static int c_control(void)
{
	static char *p;
	uint32_t v = val();
	if (!p) { p = map(RWX, ANON, -1); gen((void *)p, v); flush(p, N); run(p, v); v = val(); }
	gen((void *)p, v);
	return run(p, v);
}
static int c_never_exec(void) { old(); uint32_t v = val(); char *p = map(RW, ANON, -1); gen((void *)p, v); int w = run(p, v); munmap(p, N); return w; }
static int c_never_exec_flushed(void) { old(); uint32_t v = val(); char *p = map(RW, ANON, -1); gen((void *)p, v); flush(p, N); int w = run(p, v); munmap(p, N); return w; }
static int c_rw_rx_noflush(void) { old(); uint32_t v = val(); char *p = map(RW, ANON, -1); gen((void *)p, v); mprotect(p, N, RX); int w = run(p, v); munmap(p, N); return w; }
static int c_read_rx_noflush(void) { old(); uint32_t v = val(); int fd = file("r"); put(fd, v); char *p = map(RW, ANON, -1); if (pread(fd, p, N, 0) != (ssize_t)N) _exit(95); mprotect(p, N, RX); int w = run(p, v); munmap(p, N); close(fd); return w; }
/* What icache_flush=exec no longer flushes: code from the kernel, run in a page that was never made executable. For kernel-icache-plugin.c they show
 * that it would see a flush that the kernel owed: it reports them with exec, and not with all. The kernel writes the first through write(), the
 * second in copy_page() */
static int c_data_run(void) { old(); uint32_t v = val(); int fd = file("n"); put(fd, v); char *p = map(PROT_READ, MAP_PRIVATE, fd); int w = run(p, v); munmap(p, N); close(fd); return w; }
static int c_data_copy_run(void) { old(); uint32_t v = val(); int fd = file("m"); put(fd, v); char *p = map(RW, MAP_PRIVATE, fd); look(p); own(p); int w = run(p, v); munmap(p, N); close(fd); return w; }

/* ---- the program writes code, and flushes it ---- */
static int c_jit_rwx(void) { old(); uint32_t v = val(); char *p = map(RWX, ANON, -1); gen((void *)p, v); flush(p, N); int w = run(p, v); munmap(p, N); return w; }
static int c_jit_rw_rx(void)
{
	old(); uint32_t v = val();
	char *p = map(RW, ANON, -1);
	gen((void *)p, v); mprotect(p, N, RX); flush(p, N);
	int w = run(p, v);
	mprotect(p, N, RW); v = val();
	gen((void *)p, v); mprotect(p, N, RX); flush(p, N);
	w += run(p, v);
	munmap(p, N);
	return w;
}
static int c_jit_flush_first(void)	/* flushed while it isn't executable yet, and again for the second code */
{
	old(); uint32_t v = val();
	char *p = map(RW, ANON, -1);
	gen((void *)p, v); flush(p, N); mprotect(p, N, RX);
	int w = run(p, v);
	mprotect(p, N, RW); v = val();
	gen((void *)p, v); flush(p, N); mprotect(p, N, PROT_NONE); mprotect(p, N, RX);
	w += run(p, v);
	munmap(p, N);
	return w;
}
static int c_jit_two_maps(void)		/* libffi's and WebKit's way */
{
	old(); uint32_t v = val();
	int fd = memfd_create("jit", 0);
	if (fd < 0 || ftruncate(fd, N)) _exit(94);
	char *r = map(RW, MAP_SHARED, fd);
	gen((void *)r, v);
	char *p = map(RX, MAP_SHARED, fd);
	flush(p, N);
	int w = run(p, v);
	v = val(); gen((void *)r, v); flush(p, N);
	w += run(p, v);
	munmap(r, N); munmap(p, N); close(fd);
	return w;
}
static int c_shm(void)			/* a System V segment, attached a second time to run it */
{
	old(); uint32_t v = val();
	int id = shmget(IPC_PRIVATE, N, IPC_CREAT | 0700);
	if (id < 0) _exit(94);
	char *r = shmat(id, 0, 0), *p = shmat(id, 0, SHM_RDONLY | SHM_EXEC);
	shmctl(id, IPC_RMID, 0);
	if (r == (void *)-1 || p == (void *)-1) _exit(94);
	look(p);
	gen((void *)r, v); flush(r, N);
	int w = run(p, v);
	shmdt(r); shmdt(p);
	return w;
}
static int c_text_reloc(void)		/* as ld.so relocates text */
{
	old(); uint32_t v = val();
	int fd = file("e"); put(fd, v);
	char *p = map(RX, MAP_PRIVATE, fd);
	int w = run(p, v);
	mprotect(p, N, RW); v = val();
	gen((void *)p, v); mprotect(p, N, RX); flush(p, N);
	w += run(p, v);
	munmap(p, N); close(fd);
	return w;
}
static int __attribute__((noinline)) apply(int (*f)(int), int x) { return f(x); }
static int c_trampoline(void) { int k = val() >> 16; int g(int x) { return x + k; } return apply(g, 5) != k + 5; }

/* ---- the kernel fills or copies the page: its flush, nobody else's ---- */
static int c_file_exec(void) { old(); uint32_t v = val(); int fd = file("a"); put(fd, v); char *p = map(RX, MAP_PRIVATE, fd); int w = run(p, v); munmap(p, N); close(fd); return w; }
static int c_file_shared(void) { old(); uint32_t v = val(); int fd = file("s"); put(fd, v); char *p = map(RX, MAP_SHARED, fd); int w = run(p, v); munmap(p, N); close(fd); return w; }
static int c_memfd_written(void) { old(); uint32_t v = val(); int fd = memfd_create("w", 0); if (fd < 0) _exit(94); put(fd, v); char *p = map(RX, MAP_SHARED, fd); int w = run(p, v); munmap(p, N); close(fd); return w; }
static int c_file_data_first(void)	/* mapped as data, then a second time to run it */
{
	old(); uint32_t v = val();
	int fd = file("b"); put(fd, v);
	char *d = map(PROT_READ, MAP_PRIVATE, fd); look(d);
	char *p = map(RX, MAP_PRIVATE, fd);
	int w = run(p, v);
	munmap(p, N); munmap(d, N); close(fd);
	return w;
}
static int c_file_mprotect(void)
{
	old(); uint32_t v = val();
	int fd = file("c"); put(fd, v);
	char *p = map(PROT_READ, MAP_PRIVATE, fd); look(p);
	mprotect(p, N, RX);
	int w = run(p, v);
	munmap(p, N); close(fd);
	return w;
}
static int c_file_own_copy(void)	/* a private file page written to while it is data: the kernel copies it, then it's made executable */
{
	old(); uint32_t v = val();
	int fd = file("o"); put(fd, v);
	char *p = map(RW, MAP_PRIVATE, fd); look(p); own(p);
	mprotect(p, N, RX);
	int w = run(p, v);
	munmap(p, N); close(fd);
	return w;
}
static int c_file_own_copy_x(void)	/* the same, executable all the time */
{
	old(); uint32_t v = val();
	int fd = file("p"); put(fd, v);
	char *p = map(RWX, MAP_PRIVATE, fd);
	int w = run(p, v);
	own(p);
	w += run(p, v);
	munmap(p, N); close(fd);
	return w;
}
static int c_file_rewritten(void)	/* new code through write() into the same pages of the page cache, mapped again */
{
	static int fd = -1;
	static char *p;
	uint32_t v = val();
	if (fd < 0) fd = file("d");
	if (p) munmap(p, N);
	put(fd, v);
	p = map(RX, MAP_SHARED, fd);
	return run(p, v);
}
static int c_other_process(void)	/* written here, mapped executable by another process, on the other processor */
{
	old(); uint32_t v = val();
	int fd = file("q");
	on_cpu(0);
	char *d = map(RW, MAP_SHARED, fd);
	put(fd, v); look(d);
	pid_t k = fork();
	if (!k) { on_cpu(1); char *p = map(RX, MAP_SHARED, fd); _exit(cap(run(p, v))); }
	int w = child_said(k);
	munmap(d, N); close(fd);
	return w;
}
static int c_fork_copy(void)
{
	old(); uint32_t v = val();
	char *p = map(RWX, ANON, -1);
	gen((void *)p, v); flush(p, N);
	pid_t k = fork();
	if (!k) { on_cpu(1); own(p); _exit(cap(run(p, v))); }
	int w = child_said(k);
	own(p); w += run(p, v);
	munmap(p, N);
	return w;
}
static int c_fork_copy_data(void)	/* the copy is made while the page is data; then it's made executable */
{
	old(); uint32_t v = val();
	char *p = map(RW, ANON, -1);
	gen((void *)p, v); flush(p, N);
	pid_t k = fork();
	if (!k) { on_cpu(1); own(p); mprotect(p, N, RX); _exit(cap(run(p, v))); }
	int w = child_said(k);
	own(p); mprotect(p, N, RX); w += run(p, v);
	munmap(p, N);
	return w;
}
static int paged(int prot, int look_first)
{
	uint32_t v = val();
	char *p = map(RW, ANON, -1);
	gen((void *)p, v); flush(p, N);
	if (prot & PROT_EXEC) mprotect(p, N, prot);
	madvise(p, N, MADV_PAGEOUT);
	int here = in_memory(p);
	old();
	if (look_first) look(p);
	if (!(prot & PROT_EXEC)) mprotect(p, N, RX);
	int w = run(p, v);
	munmap(p, N);
	return w ? w : here ? UNPROVEN + here : 0;
}
static int c_swap(void) { return paged(RWX, 0); }
static int c_swap_then_exec(void) { return paged(RW, 0); }		/* paged out as data, made executable while it's out */
static int c_swap_data_then_exec(void) { return paged(RW, 1); }	/* paged in as data, made executable afterwards */
static int c_mremap(void)
{
	old(); uint32_t v = val();
	char *p = map(RWX, ANON, -1);
	gen((void *)p, v); flush(p, N);
	char *q = map(PROT_NONE, ANON, -1);
	q = mremap(p, N, N, MREMAP_MAYMOVE | MREMAP_FIXED, q);
	if (q == MAP_FAILED) _exit(94);
	int w = run(q, v);
	munmap(q, N);
	return w;
}
static int c_old_binary(void)		/* a program from before PT_GNU_STACK: what it can read, it may run */
{
	old(); uint32_t v = val();
	int was = personality(0xffffffff);
	int fd = file("i"); put(fd, v);
	if (personality(was | READ_IMPLIES_EXEC) < 0) _exit(94);
	char *p = map(PROT_READ, MAP_PRIVATE, fd);
	int w = run(p, v);
	munmap(p, N); close(fd);
	personality(was);
	return w;
}
static int c_ptrace(void)		/* a debugger writes into a program's code */
{
	uint32_t v = val();
	char *p = map(RWX, ANON, -1);
	gen((void *)p, v); flush(p, N);
	pid_t k = fork();
	if (!k) {
		on_cpu(1);
		ptrace(PTRACE_TRACEME, 0, 0, 0);
		int w = run(p, v);
		signal(SIGUSR2, SIG_IGN);
		raise(SIGSTOP);
		for (int i = 0; i < 8; i++)
			if (((fn)(p + i * 512))() != 0x12340000u + i) w++;
		_exit(cap(w));
	}
	int st;
	waitpid(k, &st, 0);
	if (!WIFSTOPPED(st)) return 1;
	for (int i = 0; i < 8; i++) {
		ptrace(PTRACE_POKETEXT, k, p + i * 512, 0x3c601234);
		ptrace(PTRACE_POKETEXT, k, p + i * 512 + 4, 0x60630000 | i);
	}
	ptrace(PTRACE_CONT, k, 0, 0);
	int w = child_said(k);
	munmap(p, N);
	return w;
}
static int c_proc_mem(void)		/* the same through /proc/self/mem, into a page that can't be written */
{
	old(); uint32_t v = val();
	int fd = file("m"); put(fd, v);
	char *p = map(RX, MAP_PRIVATE, fd);
	int w = run(p, v), m = open("/proc/self/mem", O_RDWR);
	if (m < 0) _exit(94);
	v = val(); gen((void *)buf, v);
	if (pwrite(m, buf, N, (off_t)(uintptr_t)p) != (ssize_t)N) { close(m); munmap(p, N); close(fd); return w; }
	w += run(p, v);
	close(m); munmap(p, N); close(fd);
	return w;
}
static int c_execve(void)		/* a program just written to a file, started */
{
	char f[300];
	snprintf(f, sizeof f, "%s/x.%d", dir, getpid());
	old();
	int a = open(self, O_RDONLY), b = open(f, O_WRONLY | O_CREAT | O_TRUNC, 0700), n;
	if (a < 0 || b < 0) _exit(94);
	while ((n = read(a, buf, sizeof buf)) > 0) if (write(b, buf, n) != n) _exit(95);
	close(a); close(b);
	pid_t k = fork();
	if (!k) { on_cpu(1); execl(f, f, "--answer", (char *)0); _exit(1); }
	int w = child_said(k) != 42;
	unlink(f);
	return w;
}
static volatile int sigs;
static void h(int s) { (void)s; sigs++; }
static int c_signal(void) { int b = sigs; for (int i = 0; i < 50; i++) raise(SIGUSR1); return sigs != b + 50; }

static const struct { const char *n; int (*f)(void); char who; int fewer; } T[] = {
	{ "CONTROL rewritten, nobody flushes", c_control, 'C', 4 },
	{ "RWX page, flushed", c_jit_rwx, 'P', 1 },
	{ "RW then RX, flushed after", c_jit_rw_rx, 'P', 1 },
	{ "RW, flushed, then RX", c_jit_flush_first, 'P', 1 },
	{ "two mappings, RW and RX", c_jit_two_maps, 'P', 1 },
	{ "SysV segment attached twice", c_shm, 'P', 1 },
	{ "text relocated", c_text_reloc, 'P', 1 },
	{ "trampoline on the stack", c_trampoline, 'P', 1 },
	{ "file mapped executable", c_file_exec, 'K', 1 },
	{ "file mapped executable, shared", c_file_shared, 'K', 1 },
	{ "memfd written, mapped RX", c_memfd_written, 'K', 1 },
	{ "file read as data first", c_file_data_first, 'K', 1 },
	{ "file as data, mprotect RX", c_file_mprotect, 'K', 1 },
	{ "file as data, own copy, RX", c_file_own_copy, 'K', 1 },
	{ "file RWX, own copy", c_file_own_copy_x, 'K', 1 },
	{ "file rewritten, mapped again", c_file_rewritten, 'K', 1 },
	{ "another process runs it", c_other_process, 'K', 2 },
	{ "fork, copied by the kernel", c_fork_copy, 'K', 2 },
	{ "fork, copied as data, then RX", c_fork_copy_data, 'K', 2 },
	{ "paged out and back", c_swap, 'K', 2 },
	{ "paged out as data, then RX", c_swap_then_exec, 'K', 2 },
	{ "paged in as data, then RX", c_swap_data_then_exec, 'K', 2 },
	{ "mremap", c_mremap, 'K', 1 },
	{ "old program: PROT_READ is enough", c_old_binary, 'K', 1 },
	{ "a debugger writes code (ptrace)", c_ptrace, 'K', 4 },
	{ "code through /proc/self/mem", c_proc_mem, 'K', 1 },
	{ "new program started", c_execve, 'K', 10 },
	{ "signal return", c_signal, 'K', 1 },
	{ "INFO never executable, no flush", c_never_exec, 'I', 4 },
	{ "INFO never executable, flushed", c_never_exec_flushed, 'I', 4 },
	{ "INFO RW then RX, no flush", c_rw_rx_noflush, 'I', 4 },
	{ "INFO read() then RX, no flush", c_read_rx_noflush, 'I', 4 },
	{ "INFO file as data, run as it is", c_data_run, 'I', 4 },
	{ "INFO own copy as data, run so", c_data_copy_run, 'I', 4 },
};

/* For kernel-icache-plugin.c: "case n begins", in two instructions that do nothing to anybody else */
asm(".pushsection .text; .balign 4; icache_marks: .set n,0; .rept 64; lis 0,0x6b63; ori 0,0,n; blr; .set n,n+1; .endr; .popsection");
extern const char icache_marks[];
static void mark(unsigned n) { ((void (*)(void))(icache_marks + 12 * (n & 63)))(); }

int main(int c, char **a)
{
	if (c > 1 && !strcmp(a[1], "--answer"))
		return 42;
	int rounds = c > 1 ? atoi(a[1]) : 400;
	int seconds = getenv("KERNEL_ICACHE_SECONDS") ? atoi(getenv("KERNEL_ICACHE_SECONDS")) : 40;	/* for each case; an emulated Mac needs longer */
	snprintf(dir, sizeof dir, "%s", c > 2 ? a[2] : "/var/tmp");
	ssize_t sl = readlink("/proc/self/exe", self, sizeof self - 1);
	if (sl < 0) return 2;
	self[sl] = 0;
	if (geteuid() == 0) { fprintf(stderr, "run this as an ordinary user: stale code can do anything its user can\n"); return 4; }
	cpus = sysconf(_SC_NPROCESSORS_ONLN);
	struct rlimit m = { 128 << 20, 128 << 20 }, t = { seconds + 20, seconds + 20 }, z = { 0, 0 }, f = { 4 << 20, 4 << 20 };
	setrlimit(RLIMIT_AS, &m); setrlimit(RLIMIT_CPU, &t); setrlimit(RLIMIT_CORE, &z); setrlimit(RLIMIT_FSIZE, &f);
	int out = dup(1), fail = 0, ctl = 0, unproven = 0;
	if (open("/dev/null", O_RDWR) < 0) return 2;
	struct sigaction s = { .sa_handler = bad, .sa_flags = SA_NODEFER };
	int sg[] = { SIGILL, SIGSEGV, SIGBUS, SIGTRAP, SIGFPE, SIGSYS };
	for (int i = 0; i < 6; i++) sigaction(sg[i], &s, 0);
	s.sa_handler = h; sigaction(SIGUSR1, &s, 0);
	dprintf(out, "%d rounds of %d functions each, %d processor%s\n%-34s %8s\n", rounds, (int)(N / FN), cpus, cpus == 1 ? "" : "s", "case", "stale");
	for (unsigned i = 0; i < sizeof T / sizeof *T; i++) {
		int r = rounds / T[i].fewer, pp[2], st;
		if (r < 1) r = 1;
		if (pipe(pp)) return 2;
		mark(i + 1);
		pid_t k = fork();
		if (!k) {	/* the child keeps only the pipe: no terminal, no other files */
			alarm(seconds);
			int fd = fcntl(pp[1], F_DUPFD, 60);
			for (int q = 0; q < 60; q++) close(q);
			if (open("/dev/null", O_RDWR) || dup(0) < 0 || dup(0) < 0) _exit(98);
			setpgid(0, 0);
			long w = 0; int un = 0;
			for (int j = 0; j < r; j++) { int g = T[i].f(); if (g >= UNPROVEN) un++; else w += g; }
			if (!w && un) w = -2 - un;
			if (write(fd, &w, sizeof w) < 0) _exit(98);
			_exit(0);
		}
		close(pp[1]);
		long w = -1;
		if (read(pp[0], &w, sizeof w) != sizeof w) w = -1;
		close(pp[0]); kill(-k, SIGKILL); waitpid(k, &st, 0);
		int un = w < -1 ? -2 - (int)w : 0, died = w == -1;
		const char *msg = "ok";
		if (un) w = 0;
		if (T[i].who == 'C') { ctl = w != 0; msg = died ? "the child died: stale code run, as it must be" : w ? "stale code seen, as it must be" : "NO STALE CODE: this run proves nothing"; }
		else if (T[i].who == 'I') msg = "(for information: nobody promises this)";
		else if (w) { msg = "FAIL"; fail++; }
		else if (un) { msg = un == r ? "UNPROVEN: the pages never left memory" : "ok, where the pages left memory"; unproven += un == r; }
		dprintf(out, "%-34s %8ld %s", T[i].n, w, msg);
		if (died) dprintf(out, " [%s %d]", WIFSIGNALED(st) ? "signal" : "exit", WIFSIGNALED(st) ? WTERMSIG(st) : WEXITSTATUS(st));
		dprintf(out, "\n");
	}
	mark(63);
	dprintf(out, "%s%s\n", fail ? "FAILED" : ctl ? "PASSED" : "INCONCLUSIVE", unproven ? " (some cases unproven: no swap)" : "");
	return fail ? 1 : ctl ? 0 : 3;
}
