/* stress: many processes and threads, each with vector and floating point registers of known contents, in everything that can lose or mix
 * them: yields, sleeps, pipes, being preempted, page faults, big reads and writes, signals, the swapcontext system call, fork, new threads,
 * exec, ptrace. Every register names who wrote it, so a mix-up says whose it was.
 *   stress [-t seconds] [-p processes] [-T threads each] [-s seed] [-v] [-V]
 * One case is counted on its own, not as a loss, unless -V asks for it: a fork's child whose registers are all right, but whose VRSAVE
 * is the one from its parent's last switch. Linux 7.3.9 does that by itself: flush_all_to_thread() doesn't look at VRSAVE.
 * Ends with 0 when nothing was lost, 1 when something was, 2 when it could not run. */
#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/ptrace.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>
#include "regs.h"

enum { YIELD, SLEEP, PREEMPT, PIPE, FAULT, BIGCOPY, SIGNAL, CONTEXT, FORK, THREAD, EXEC, TRACE, PLAIN, KINDS };
static const char *const kind_name[KINDS] = { "yield", "sleep", "preempted", "pipe", "page fault", "64 KB copy", "signal", "swapcontext",
	"fork", "new thread", "exec", "ptrace", "plain call" };

static struct shared {
	volatile int stop, pause;
	volatile unsigned rounds[KINDS], bad[KINDS], handler, handler_bad, skipped[KINDS];
	volatile unsigned printed, old_vrsave;
} *sh;
static int verbose, strict, nproc = 6, nthread = 3, seconds = 60;
static unsigned seed = 1;
static char fresh_path[512];

static unsigned rnd(unsigned *s) { *s ^= *s << 13; *s ^= *s >> 17; *s ^= *s << 5; return *s; }
static int gettid_(void) { return syscall(SYS_gettid); }

/* What the registers hold: who (tid), the round, which register, and a mix of the three. */
static void fill(struct block *b, unsigned who, unsigned round)
{
	for (unsigned i = 0; i < 32; i++) {
		b->vr[i][0] = who;
		b->vr[i][1] = round;
		b->vr[i][2] = 0x56520000u | i;
		b->vr[i][3] = (who * 2654435761u) ^ (round * 40503u) ^ (i << 24 | i);
		/* A normal number whatever it is made of: the G4 stores a denormal slowly. */
		b->fpr[i] = (uint64_t)(0x3ff00000u | (who & 0xfffff)) << 32 | (round << 8 | i);
	}
	memset(b->vscr, 0, sizeof b->vscr);
	b->vscr[3] = ((round & 1) ? 0x00010000u : 0) | ((round >> 1) & 1);  /* NJ and SAT */
	b->fpscr[0] = 0;
	b->fpscr[1] = (round & 3) | ((round & 0x1f) << 12);                 /* rounding mode and the result's class; no exception on */
	b->vrsave = 0x80000000u | (who << 8) | (round & 0xff);
	b->pad = 0;
}

static void say(const char *what, const char *k, const struct block *want, const struct block *got, unsigned flags)
{
	if (__sync_fetch_and_add(&sh->printed, 1) > 40)
		return;
	char l[900];
	int n = snprintf(l, sizeof l, "LOST (%s, %s, thread %u, round %u):", what, k, want->vr[0][0], want->vr[0][1]);
	int shown = 0;
	if (flags & F_VEC) {
		for (int i = 0; i < 32; i++)
			if (memcmp(want->vr[i], got->vr[i], 16) && shown++ < 3)
				n += snprintf(l + n, sizeof l - n, " v%d=%08x.%08x.%08x.%08x", i, got->vr[i][0], got->vr[i][1], got->vr[i][2], got->vr[i][3]);
		if (want->vscr[3] != got->vscr[3])
			n += snprintf(l + n, sizeof l - n, " vscr=%08x for %08x", got->vscr[3], want->vscr[3]);
		if (want->vrsave != got->vrsave)
			n += snprintf(l + n, sizeof l - n, " vrsave=%08x for %08x", got->vrsave, want->vrsave);
	}
	if (flags & F_FP) {
		for (int i = 0; i < 32; i++)
			if (want->fpr[i] != got->fpr[i] && shown++ < 6)
				n += snprintf(l + n, sizeof l - n, " f%d=%016llx", i, (unsigned long long)got->fpr[i]);
		if (want->fpscr[1] != got->fpscr[1])
			n += snprintf(l + n, sizeof l - n, " fpscr=%08x for %08x", got->fpscr[1], want->fpscr[1]);
	}
	n += snprintf(l + n, sizeof l - n, " (%d registers)\n", shown);
	if (write(1, l, n)) {}
}

static int differ(const struct block *want, const struct block *got, unsigned flags)
{
	if ((flags & F_VEC) && (memcmp(want->vr, got->vr, sizeof want->vr) || want->vscr[3] != got->vscr[3] || want->vrsave != got->vrsave))
		return 1;
	return (flags & F_FP) && (memcmp(want->fpr, got->fpr, sizeof want->fpr) || want->fpscr[1] != got->fpscr[1]);
}

/* Is VRSAVE all that differs? */
static int only_vrsave(const struct block *want, const struct block *got, unsigned flags)
{
	struct block b = *got;
	b.vrsave = want->vrsave;
	return differ(want, got, flags) && !differ(want, &b, flags);
}

/* One round: true if everything was still there. */
static int hold(struct act *a, unsigned who, unsigned round, int kind, const char *what)
{
	struct block in, out;
	fill(&in, who, round);
	memset(&out, 0xee, sizeof out);
	cycle(&in, &out, a);
	__sync_fetch_and_add(&sh->rounds[kind], 1);
	if (!differ(&in, &out, a->flags))
		return 1;
	__sync_fetch_and_add(&sh->bad[kind], 1);
	say(what, kind_name[kind], &in, &out, a->flags);
	return 0;
}

/* The signal's handler has registers of its own, and goes away in the middle. */
static void on_signal(int sig, siginfo_t *si, void *uc)
{
	(void)sig; (void)si; (void)uc;
	static unsigned n;
	unsigned r = __sync_fetch_and_add(&n, 1);
	struct act a = { .nr = (r & 1) ? SYS_sched_yield : -1, .repeat = 1, .spin = r % 300, .flags = F_VEC | F_FP };
	if ((r & 7) == 7)
		a.flags = (r & 8) ? F_VEC : F_FP;
	if ((r & 15) == 6)
		return;                                         /* nor always */
	struct block in, out;
	fill(&in, 0x51600000u | (gettid_() & 0xfffff), r);
	cycle(&in, &out, &a);
	__sync_fetch_and_add(&sh->handler, 1);
	if (differ(&in, &out, a.flags)) {
		__sync_fetch_and_add(&sh->handler_bad, 1);
		say("in the handler", "signal", &in, &out, a.flags);
	}
}

static void *short_thread(void *arg)
{
	unsigned who = gettid_(), s = (unsigned)(uintptr_t)arg | 1;
	for (int i = 0; i < 3; i++) {
		struct act a = { .nr = SYS_sched_yield, .repeat = 1, .spin = rnd(&s) % 500, .flags = F_VEC | F_FP };
		hold(&a, who, i, THREAD, "in the new thread");
	}
	return NULL;
}

/* The tracer: reads the registers of its stopped child, changes them all, and lets it go on. */
static void trace_round(unsigned round)
{
	struct pair { struct block first, second, out; } *p =
		mmap(NULL, sizeof *p, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	if (p == MAP_FAILED)
		return;
	pid_t c = fork();
	if (c == 0) {
		if (ptrace(PTRACE_TRACEME, 0, 0, 0))
			_exit(88);              /* qemu's user mode has no ptrace */
		fill(&p->first, getpid(), round);
		struct act a = { .nr = SYS_kill, .arg = { getpid(), SIGSTOP }, .repeat = 1, .spin = round % 100, .flags = F_VEC | F_FP };
		cycle(&p->first, &p->out, &a);
		_exit(0);
	}
	int st = 0, ok = 0;
	if (c > 0 && waitpid(c, &st, 0) == c && WIFSTOPPED(st)) {
		struct { uint32_t vr[32][4], vscr[4], vrsave[4]; } v;
		struct { uint64_t f[32]; uint32_t scr[2]; } f;
		struct block got = { 0 };
		if (ptrace(PTRACE_GETVRREGS, c, 0, &v) == 0 && ptrace(PTRACE_GETFPREGS, c, 0, &f) == 0) {
			memcpy(got.vr, v.vr, sizeof got.vr);
			memcpy(got.vscr, v.vscr, sizeof got.vscr);
			got.vrsave = v.vrsave[0];
			memcpy(got.fpr, f.f, sizeof got.fpr);
			memcpy(got.fpscr, f.scr, sizeof got.fpscr);
			__sync_fetch_and_add(&sh->rounds[TRACE], 1);
			if (differ(&p->first, &got, F_VEC | F_FP)) {
				__sync_fetch_and_add(&sh->bad[TRACE], 1);
				say("read by the tracer", "ptrace", &p->first, &got, F_VEC | F_FP);
			}
			fill(&p->second, 0x7ace0000u | (c & 0xffff), round + 1);
			memcpy(v.vr, p->second.vr, sizeof v.vr);
			memcpy(v.vscr, p->second.vscr, sizeof v.vscr);
			v.vrsave[0] = p->second.vrsave;
			memcpy(f.f, p->second.fpr, sizeof f.f);
			f.scr[0] = 0; f.scr[1] = p->second.fpscr[1];
			ok = ptrace(PTRACE_SETVRREGS, c, 0, &v) == 0 && ptrace(PTRACE_SETFPREGS, c, 0, &f) == 0;
		} else
			__sync_fetch_and_add(&sh->skipped[TRACE], 1);
		ptrace(PTRACE_CONT, c, 0, 0);
	}
	if (WIFEXITED(st) && WEXITSTATUS(st) == 88)
		__sync_fetch_and_add(&sh->skipped[TRACE], 1);
	while (c > 0 && !WIFEXITED(st) && !WIFSIGNALED(st) && waitpid(c, &st, 0) == c && !WIFEXITED(st) && !WIFSIGNALED(st))
		ptrace(PTRACE_CONT, c, 0, 0);
	if (ok && WIFEXITED(st) && WEXITSTATUS(st) == 0) {
		__sync_fetch_and_add(&sh->rounds[TRACE], 1);
		if (differ(&p->second, &p->out, F_VEC | F_FP)) {
			__sync_fetch_and_add(&sh->bad[TRACE], 1);
			say("set by the tracer", "ptrace", &p->second, &p->out, F_VEC | F_FP);
		}
	}
	munmap(p, sizeof *p);
}

static void fresh_round(void)
{
	pid_t c = vfork();
	if (c == 0) {
		execl(fresh_path, fresh_path, (char *)NULL);
		_exit(99);
	}
	int st = 0;
	if (c < 0 || waitpid(c, &st, 0) != c)
		return;
	if (!WIFEXITED(st) || WEXITSTATUS(st) == 99) {
		__sync_fetch_and_add(&sh->skipped[EXEC], 1);
		return;
	}
	__sync_fetch_and_add(&sh->rounds[EXEC], 1);
	if (WEXITSTATUS(st)) {
		__sync_fetch_and_add(&sh->bad[EXEC], 1);
		if (__sync_fetch_and_add(&sh->printed, 1) <= 40)
			printf("LEAK (exec): a new program found something in its registers (%d)\n", WEXITSTATUS(st)), fflush(stdout);
	}
}

struct who { int proc, thread; };

static void *worker(void *arg)
{
	struct who *w = arg;
	unsigned s = seed * 7919u + w->proc * 104729u + w->thread * 1299709u + 1, round = 0;
	unsigned who = gettid_();
	int pi[2], po[2];
	pid_t echo = -1;
	enum { BIG = 65536 };
	char *big = mmap(NULL, BIG * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	ucontext_t *uc = mmap(NULL, 16384, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	int files[2] = { -1, -1 };
	if (big == MAP_FAILED || uc == MAP_FAILED || pipe(files))
		return NULL;
	/* A partner at the other end of two pipes; half of them use no vector registers at all. */
	if (pipe(pi) == 0 && pipe(po) == 0 && (echo = fork()) == 0) {
		unsigned r = 0, me = getpid();
		close(pi[1]); close(po[0]);
		for (;;) {
			char c;
			struct act a = { .nr = SYS_read, .arg = { pi[0], (uintptr_t)&c, 1 }, .repeat = 1, .flags = (w->proc & 1) ? F_VEC | F_FP : 0 };
			hold(&a, me, r++, PIPE, "the pipe's other end");
			if (a.ret != 1 || write(po[1], &c, 1) != 1)
				_exit(0);
		}
	}
	close(pi[0]); close(po[1]);

	while (!sh->stop) {
		while (sh->pause && !sh->stop)
			usleep(200000);
		struct act a = { .nr = -1, .repeat = 1, .flags = F_VEC | F_FP };
		unsigned r = rnd(&s), what = r % 100;
		round++;
		/* Some use only one kind of register, some rounds none. */
		if (w->thread % 3 == 1 && (r >> 8) % 4)
			a.flags = F_VEC;
		if (w->thread % 3 == 2 && (r >> 8) % 4)
			a.flags = F_FP;
		if ((r >> 12) % 16 == 0)
			a.flags = 0;
		if (what < 22) {
			a.nr = SYS_sched_yield; a.repeat = 1 + (r >> 16) % 4;
			hold(&a, who, round, YIELD, "yield");
		} else if (what < 32) {
			struct { int32_t s, ns; } ts = { 0, (r >> 16) % 3000 * 1000 };   /* as the old call has it, whatever time_t is */
			a.nr = SYS_nanosleep; a.arg[0] = (uintptr_t)&ts;
			hold(&a, who, round, SLEEP, "sleep");
		} else if (what < 40) {
			a.spin = 200000 + (r >> 12);
			hold(&a, who, round, PREEMPT, "counting");
		} else if (what < 56) {
			char c = round;
			if (write(pi[1], &c, 1) != 1)
				break;
			a.nr = SYS_read; a.arg[0] = po[0]; a.arg[1] = (uintptr_t)&c; a.arg[2] = 1;
			hold(&a, who, round, PIPE, "this end");
		} else if (what < 64) {
			char *m = mmap(NULL, 32 * 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
			if (m == MAP_FAILED)
				continue;
			a.touch = (uintptr_t)m; a.repeat = 32;
			if (r & 0x10000)
				a.nr = SYS_sched_yield;
			hold(&a, who, round, FAULT, "a new page");
			munmap(m, 32 * 4096);
		} else if (what < 72) {
			memset(big, round, BIG);
			struct act b = { .nr = SYS_write, .arg = { files[1], (uintptr_t)big + (r >> 16) % 64, 60000 }, .repeat = 1, .flags = a.flags };
			a.nr = SYS_read; a.arg[0] = files[0]; a.arg[1] = (uintptr_t)big + BIG + (r >> 24) % 64; a.arg[2] = 60000;
			hold(&b, who, round, BIGCOPY, "a big write");
			if (b.ret > 0) {
				a.arg[2] = b.ret;
				hold(&a, who, ++round, BIGCOPY, "a big read");
				if (a.ret != b.ret || memchr(big + BIG + (r >> 24) % 64, (round - 1) & 0xff, 1) == NULL)
					__sync_fetch_and_add(&sh->bad[BIGCOPY], 1);
			}
		} else if (what < 84) {
			a.nr = SYS_tgkill; a.arg[0] = getpid(); a.arg[1] = who; a.arg[2] = SIGUSR1;
			a.repeat = 1 + (r >> 16) % 2;
			hold(&a, who, round, SIGNAL, "interrupted");
		} else if (what < 91) {
#ifdef SYS_swapcontext
			a.nr = SYS_swapcontext; a.arg[0] = (uintptr_t)uc; a.arg[1] = (r & 0x10000) ? (uintptr_t)uc : 0; a.arg[2] = sizeof(ucontext_t);
			a.repeat = 1 + (r >> 17) % 2;
			hold(&a, who, round, CONTEXT, a.arg[1] ? "saved and taken back" : "saved");
			if (a.ret < 0)
				__sync_fetch_and_add(&sh->skipped[CONTEXT], 1);
#endif
		} else if (what < 95) {
			struct block in, out;
			pid_t me = getpid();
			a.nr = SYS_fork;
			fill(&in, who, round);
			cycle(&in, &out, &a);
			int bad = differ(&in, &out, a.flags);
			__sync_fetch_and_add(&sh->rounds[FORK], 1);
			if (bad && a.ret == 0 && !strict && only_vrsave(&in, &out, a.flags)) {
				__sync_fetch_and_add(&sh->old_vrsave, 1);
			} else if (bad) {
				__sync_fetch_and_add(&sh->bad[FORK], 1);
				say(a.ret == 0 ? "in the child" : "in the parent", "fork", &in, &out, a.flags);
			}
			if (a.ret == 0 && getpid() != me) {
				struct act b = { .nr = SYS_sched_yield, .repeat = 1, .flags = F_VEC | F_FP };
				unsigned k = getpid();
				for (int i = 0; i < 2; i++)
					hold(&b, k, i, FORK, "in the child, later");
				_exit(0);
			}
			if (a.ret > 0)
				while (waitpid(a.ret, NULL, 0) < 0 && errno == EINTR) ;
		} else if (what < 97) {
			pthread_t t;
			if (pthread_create(&t, NULL, short_thread, (void *)(uintptr_t)r) == 0)
				pthread_join(t, NULL);
		} else if (what < 98) {
			fresh_round();
		} else if (what < 99) {
			trace_round(round);
		} else {
			a.nr = SYS_getppid; a.repeat = 20;
			hold(&a, who, round, PLAIN, "nothing much");
		}
	}
	close(pi[1]); close(po[0]);
	if (echo > 0) {
		kill(echo, SIGKILL);
		while (waitpid(echo, NULL, 0) < 0 && errno == EINTR) ;
	}
	return NULL;
}

int main(int argc, char **argv)
{
	int o;
	while ((o = getopt(argc, argv, "t:p:T:s:vV")) != -1)
		switch (o) {
		case 't': seconds = atoi(optarg); break;
		case 'p': nproc = atoi(optarg); break;
		case 'T': nthread = atoi(optarg); break;
		case 's': seed = strtoul(optarg, NULL, 0); break;
		case 'v': verbose = 1; break;
		case 'V': strict = 1; break;
		default: return 2;
		}
	if (nthread > 16) nthread = 16;
	if (nproc > 32) nproc = 32;
	ssize_t n = readlink("/proc/self/exe", fresh_path, sizeof fresh_path - 8);
	if (n > 0) {
		fresh_path[n] = 0;
		char *sl = strrchr(fresh_path, '/');
		if (sl) strcpy(sl + 1, "fresh");
	}
	sh = mmap(NULL, sizeof *sh, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	if (sh == MAP_FAILED)
		return 2;
	setvbuf(stdout, NULL, _IOLBF, 0);
	struct sigaction sa = { .sa_sigaction = on_signal, .sa_flags = SA_SIGINFO | SA_RESTART };
	sigaction(SIGUSR1, &sa, NULL);
	signal(SIGPIPE, SIG_IGN);
	setpgid(0, 0);
	pid_t kids[32];
	for (int p = 0; p < nproc; p++)
		if ((kids[p] = fork()) == 0) {
			pthread_t t[16];
			static struct who w[16];
			for (int i = 0; i < nthread; i++) {
				w[i] = (struct who){ p, i };
				if (pthread_create(&t[i], NULL, worker, &w[i]))
					t[i] = 0;
			}
			for (int i = 0; i < nthread; i++)
				if (t[i])
					pthread_join(t[i], NULL);
			_exit(0);
		}
	for (int i = 0; i < seconds; i++) {
		sleep(1);
		/* The kit puts a file "pause" here while the Mac is too warm. */
		while ((sh->pause = access("pause", F_OK) == 0))
			sleep(1);
		if (verbose && i % 10 == 9) {
			unsigned a = 0, b = 0;
			for (int k = 0; k < KINDS; k++) a += sh->rounds[k], b += sh->bad[k];
			printf("%d s: %u rounds, %u lost\n", i + 1, a, b + sh->handler_bad);
		}
	}
	sh->stop = 1;
	/* Those in the middle of something get 20 s to finish. */
	int left = nproc;
	for (int i = 0; i < 200 && left; i++) {
		for (int p = 0; p < nproc; p++)
			if (kids[p] > 0 && waitpid(kids[p], NULL, WNOHANG) == kids[p])
				kids[p] = 0, left--;
		usleep(100000);
	}
	unsigned a = 0, b = sh->handler_bad;
	for (int k = 0; k < KINDS; k++) {
		printf("%-12s %8u rounds, %u lost", kind_name[k], sh->rounds[k], sh->bad[k]);
		if (sh->skipped[k]) printf(", %u could not run", sh->skipped[k]);
		putchar('\n');
		a += sh->rounds[k]; b += sh->bad[k];
	}
	printf("%-12s %8u rounds, %u lost\n", "in handlers", sh->handler, sh->handler_bad);
	printf("RESULT %s: %u rounds, %u lost%s", b ? "BAD" : "good", a + sh->handler, b, left ? "; some processes did not end" : "");
	if (sh->old_vrsave)
		printf("; not counted: %u children of a fork with all registers right and an older VRSAVE", sh->old_vrsave);
	putchar('\n');
	if (left) {
		signal(SIGTERM, SIG_IGN);
		kill(0, SIGTERM);
		for (int p = 0; p < nproc; p++)
			if (kids[p] > 0)
				kill(kids[p], SIGKILL);
	}
	return b ? 1 : left ? 2 : 0;
}
