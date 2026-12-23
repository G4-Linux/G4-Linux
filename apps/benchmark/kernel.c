/* SPDX-License-Identifier: GPL-2.0-or-later */
/* What the kernel costs, as a program sees it. All of it as an ordinary user, through ordinary system calls.
 *
 * Two processes that take turns are kept on one processor (the engine sees to it): what's measured is the
 * switch from one to the other, not a message to another processor. Nothing is subtracted, as lmbench's lat_ctx does with
 * the pipe's part: what a pipe alone costs has a test of its own (kernel.pipe.self), and the numbers stay what was seen. */
#define _GNU_SOURCE
#include "bench.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/futex.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define K 1024L
#define M (1024L * K)
#define PG 4096L

/* ---- System calls ---- */

static enum state call_prepare(struct bench *b)
{
	b->golden = 0;
	if (b->t->a == 1 && (b->fd[0] = open("/dev/zero", O_RDONLY)) < 0) return no(b, SKIPPED, "/dev/zero: %s", strerror(errno));
	if (b->t->a == 4)
		for (int i = 0; i < 64; i++) {
			static struct pollfd p[64];
			int q[2];
			if (pipe(q)) return no(b, SKIPPED, "no pipes: %s", strerror(errno));
			p[i].fd = q[0]; p[i].events = POLLIN;
			b->p[0] = p;
		}
	return OK;
}

static void call_run(struct bench *b)
{
	uint32_t bad = 0;
	struct stat st;
	char c;
	switch (b->t->a) {
	case 0: { long me = getppid(); for (uint64_t l = b->loops; l; l--) bad |= syscall(SYS_getppid) != me; break; }
	case 1: for (uint64_t l = b->loops; l; l--) bad |= read(b->fd[0], &c, 1) != 1; break;
	case 2: for (uint64_t l = b->loops; l; l--) bad |= stat("/usr/bin", &st) != 0; break;
	case 3: for (uint64_t l = b->loops; l; l--) { int f = open("/usr/bin", O_RDONLY | O_DIRECTORY); bad |= f < 0; close(f); } break;
	case 4: for (uint64_t l = b->loops; l; l--) bad |= poll(b->p[0], 64, 0) != 0; break;
	}
	b->sum += bad;
}

/* ---- Two processes and a token ---- */

enum { NEITHER, BOTH, ONE, FP, SELF };	/* who has registers in use that the kernel must save */

static void other(struct bench *b, int in, int out)
{
	int kind = (int)b->t->a;
	uint32_t n = 0;
	unsigned char c;
	if (kind == BOTH) vec_load(~b->seed);
	if (kind == FP) fp_load(~b->seed);
	for (;;) {
		if (read(in, &c, 1) != 1) _exit(0);
		if (kind == BOTH) vec_touch();
		if (kind == FP) fp_touch();
		n++;
		if (n % 1024 == 0) {		/* are they still what they were? If not, no answer, and the test fails */
			if (kind == BOTH) { if (!vec_right(~b->seed, n)) _exit(1); }
			if (kind == FP) { if (!fp_right(~b->seed, n)) _exit(1); fp_load(~b->seed); n = 0; }
		}
		c++;
		if (write(out, &c, 1) != 1) _exit(0);
	}
}

static enum state switch_prepare(struct bench *b)
{
	int a[2], z[2];
	b->seed |= 1;
	if (pipe(a) || pipe(z)) return no(b, SKIPPED, "no pipes: %s", strerror(errno));
	if (b->t->a == SELF) { b->fd[0] = a[1]; b->fd[1] = a[0]; return OK; }
	pid_t p = peer();
	if (p < 0) return no(b, SKIPPED, "no second process: %s", strerror(errno));
	if (!p) { close(a[1]); close(z[0]); other(b, a[0], z[1]); }
	close(a[0]); close(z[1]);
	b->fd[0] = a[1]; b->fd[1] = z[0];
	return OK;
}

static void switch_run(struct bench *b)
{
	int out = b->fd[0], in = b->fd[1], kind = (int)b->t->a, vec = kind == BOTH || kind == ONE;
	unsigned char c = 0;
	uint32_t n = 0;
	if (vec) vec_load(b->seed);
	if (kind == FP) fp_load(b->seed);
	for (uint64_t l = b->loops; l; l--) {
		if (write(out, &c, 1) != 1 || read(in, &c, 1) != 1) { b->sum |= 1; return; }
		n++;
		if (vec) vec_touch();
		if (kind == FP) fp_touch();
	}
	if (vec && !vec_right(b->seed, n)) b->sum |= 2;
	if (kind == FP && !fp_right(b->seed, n)) b->sum |= 2;
	if (kind != SELF && c != (unsigned char)n) b->sum |= 4;		/* every token was there and back */
}

static enum state switch_check(struct bench *b)
{
	if (b->sum & 1) return no(b, FAILED, "the other process stopped answering, or its registers weren't as it left them");
	if (b->sum & 2) return no(b, FAILED, "the registers weren't as they were left");
	return b->sum ? no(b, FAILED, "a message was lost") : OK;
}

/* The same between two threads, which share their memory: a futex, as every lock in a program uses. */
static int turn;
static long futex(int op, int val) { return syscall(SYS_futex, &turn, op | FUTEX_PRIVATE_FLAG, val, NULL, NULL, 0); }
static void turn_to(int to) { __atomic_store_n(&turn, to, __ATOMIC_SEQ_CST); futex(FUTEX_WAKE, 1); }
static void turn_wait(int me) { int t; while ((t = __atomic_load_n(&turn, __ATOMIC_SEQ_CST)) != me) futex(FUTEX_WAIT, t); }
static void *thread_other(void *p) { (void)p; for (;;) { turn_wait(1); turn_to(0); } return NULL; }
static enum state thread_prepare(struct bench *b)
{
	pthread_t t;
	return pthread_create(&t, NULL, thread_other, NULL) ? no(b, SKIPPED, "no second thread") : OK;
}
static void thread_run(struct bench *b) { for (uint64_t l = b->loops; l; l--) { turn_to(1); turn_wait(0); } }

/* ---- New processes ---- */

static void *nothing(void *p) { return p; }
static NOINLINE pid_t start(int program)
{
	pid_t p = program ? vfork() : fork();
	if (!p) {
		if (program) execv(self_start[0], self_start);
		_exit(program ? 9 : 7);
	}
	return p;
}

static enum state fork_prepare(struct bench *b)
{
	int st;
	if (b->t->b) b->p[0] = pages(b, (size_t)b->t->b);	/* so much memory to be shared with the new one */
	if (b->t->a != 1) return OK;
	/* Can it be started by its name at all? Not if it runs by a loader that isn't in this system. */
	pid_t p = start(1);
	if (p < 0 || waitpid(p, &st, 0) != p || !WIFEXITED(st) || WEXITSTATUS(st) != 7) return no(b, SKIPPED, "g4-bench can't be started a second time here");
	return OK;
}

static void fork_run(struct bench *b)
{
	for (uint64_t l = b->loops; l; l--) {
		int st = 1;
		if (b->t->a == 2) {
			pthread_t t;
			void *r = b;
			if (pthread_create(&t, NULL, nothing, NULL) || pthread_join(t, &r) || r) b->sum |= 1;
			continue;
		}
		pid_t p = start(b->t->a == 1);
		if (p < 0 || waitpid(p, &st, 0) != p || !WIFEXITED(st) || WEXITSTATUS(st) != 7) b->sum |= 1;
	}
}

/* ---- Page faults, 512 pages at a time. Only the touching is timed, or (UNMAP) only the giving back. ---- */

enum { FRESH, FILE_READ, FILE_COPY, FILE_EXEC, UNMAP };
#define NP 512

static int memory_file(struct bench *b, size_t bytes)
{
	int fd = memfd_create("g4-bench", MFD_CLOEXEC);
	if (fd < 0 || ftruncate(fd, (off_t)bytes)) { no(b, SKIPPED, "no memory file: %s", strerror(errno)); return -1; }
	char *m = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (m == MAP_FAILED) { no(b, SKIPPED, "no memory file: %s", strerror(errno)); return -1; }
	uint32_t s = b->seed | 1;
	size_t n = bytes / PG;
	uint32_t *o = malloc(n * sizeof *o);
	for (size_t i = 0; i < n; i++) o[i] = (uint32_t)i;
	for (size_t i = n - 1; i > 0; i--) { size_t j = rnd(&s) % (i + 1); uint32_t x = o[i]; o[i] = o[j]; o[j] = x; }
	for (size_t i = 0; i < n; i++) m[(size_t)o[i] * PG] = 1;	/* its pages in no order: see pages() */
	free(o);
	fill_random(m, bytes, 31);
	b->p[5] = m;		/* stays, to compare with */
	b->fd[5] = fd;
	return fd;
}

static enum state fault_prepare(struct bench *b)
{
	if (b->t->a == FRESH || b->t->a == UNMAP) return OK;
	if (memory_file(b, NP * PG) < 0) return SKIPPED;
	for (size_t i = 0; i < NP; i++) b->golden += *(uint32_t *)(void *)((char *)b->p[5] + i * PG + 64);
	if (b->t->a == FILE_EXEC) {
		void *p = mmap(NULL, PG, PROT_READ | PROT_EXEC, MAP_PRIVATE, b->fd[5], 0);
		if (p == MAP_FAILED) return no(b, SKIPPED, "this system lets no memory file be a program: %s", strerror(errno));
		munmap(p, PG);
	}
	return OK;
}

static void fault_run(struct bench *b)
{
	int kind = (int)b->t->a, anon = kind == FRESH || kind == UNMAP;
	uint64_t spent = 0;
	for (uint64_t l = b->loops; l; l--) {
		char *m = mmap(NULL, NP * PG, kind == FILE_READ ? PROT_READ : kind == FILE_EXEC ? PROT_READ | PROT_EXEC : PROT_READ | PROT_WRITE,
			MAP_PRIVATE | (anon ? MAP_ANONYMOUS : 0), anon ? -1 : b->fd[5], 0);
		uint32_t s = 0;
		if (m == MAP_FAILED) { b->sum ^= 1; return; }
		if (anon) madvise(m, NP * PG, MADV_NOHUGEPAGE);
		uint64_t t = ticks();
		if (kind == FILE_READ || kind == FILE_EXEC) for (size_t i = 0; i < NP; i++) s += *(volatile uint32_t *)(void *)(m + i * PG + 64);
		else for (size_t i = 0; i < NP; i++) *(volatile uint32_t *)(void *)(m + i * PG) = 1;
		if (kind != UNMAP) spent += ticks() - t;
		if (kind == FILE_COPY || anon) for (size_t i = 0; i < NP; i++) s += *(uint32_t *)(void *)(m + i * PG + 64);	/* what was in it: 0, or the file's */
		b->sum += s;
		t = ticks();
		munmap(m, NP * PG);
		if (kind == UNMAP) spent += ticks() - t;
	}
	b->own_ns = ticks_ns(spent);
}

static enum state map_prepare(struct bench *b)
{
	b->p[0] = b->t->a ? mmap(NULL, 64 * K, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) : NULL;
	if (b->p[0]) memset(b->p[0], 1, 64 * K);
	return OK;
}

static void map_run(struct bench *b)
{
	for (uint64_t l = b->loops; l; l--) {
		if (b->t->a) {
			if (mprotect(b->p[0], 64 * K, PROT_READ) || mprotect(b->p[0], 64 * K, PROT_READ | PROT_WRITE)) b->sum |= 1;
			for (size_t i = 0; i < 64 * K; i += PG) ((volatile char *)b->p[0])[i] = 1;	/* and used again */
		} else {
			void *m = mmap(NULL, 16 * PG, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
			if (m == MAP_FAILED || munmap(m, 16 * PG)) b->sum |= 1;
		}
	}
}

/* ---- read() and write(), from and to the page cache: a file in memory, so that no disk and no file system is in it.
 * "hot" is one block again and again, in the processor's caches: there it's the call and the copying instructions that
 * count. The others go through 8 MB, more than any G4's cache: there it's memory. ---- */
#define FILE_BYTES (8 * M)

static enum state io_prepare(struct bench *b)		/* a: block, b: hot, c: write | off << 1 */
{
	size_t n = (size_t)b->t->a, whole = b->t->b ? n : FILE_BYTES;
	if (memory_file(b, whole < PG ? PG : whole) < 0) return SKIPPED;
	b->p[0] = (char *)pages(b, n + PG) + (b->t->c >> 1);
	fill_random(b->p[0], n, 37);
	b->n[0] = whole;
	return OK;
}

static void io_run(struct bench *b)
{
	size_t n = (size_t)b->t->a;
	int fd = b->fd[5], write_it = b->t->c & 1;
	for (uint64_t l = b->loops; l; l--)
		if (b->t->b) for (int k = 0; k < 16; k++) { ssize_t g = write_it ? pwrite(fd, b->p[0], n, 0) : pread(fd, b->p[0], n, 0); if (g != (ssize_t)n) b->sum |= 1; }
		else for (size_t at = 0; at < b->n[0]; at += n) { ssize_t g = write_it ? pwrite(fd, b->p[0], n, (off_t)at) : pread(fd, b->p[0], n, (off_t)at); if (g != (ssize_t)n) b->sum |= 1; }
}

static enum state io_check(struct bench *b)
{
	size_t n = (size_t)b->t->a;
	if (b->sum) return no(b, FAILED, "a read or write was short");
	for (size_t at = b->t->c & 1 ? 0 : b->n[0] - n; at < b->n[0]; at += n)
		if (!same((char *)b->p[5] + at, b->p[0], n)) return no(b, FAILED, "the data isn't what was written");
	return OK;
}

/* ---- A stream from another process: pipe, a socket of the same Mac, TCP to itself. Each block has its number in front.
 * (TCP over the loopback device never makes a checksum: the kernel knows that nothing can go wrong there.) ---- */
enum { PIPE, UNIX, TCP };

static int tcp_pair(struct bench *b, int v[2])
{
	struct sockaddr_in a = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
	socklen_t n = sizeof a;
	int one = 1, l = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
	v[1] = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (l < 0 || v[1] < 0 || bind(l, (struct sockaddr *)&a, sizeof a) || listen(l, 1) || getsockname(l, (struct sockaddr *)&a, &n)
		|| connect(v[1], (struct sockaddr *)&a, sizeof a) || (v[0] = accept(l, NULL, NULL)) < 0) { no(b, SKIPPED, "no TCP to itself: %s", strerror(errno)); return -1; }
	setsockopt(v[1], IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
	close(l);
	return 0;
}

static int whole(int fd, char *p, size_t n, int out)
{
	while (n) {
		ssize_t g = out ? write(fd, p, n) : read(fd, p, n);
		if (g <= 0) return 0;
		p += g; n -= (size_t)g;
	}
	return 1;
}

static enum state stream_prepare(struct bench *b)
{
	int v[2];
	size_t n = (size_t)b->t->a;
	char *m = b->p[0] = pages(b, n);
	if (b->t->b == TCP ? tcp_pair(b, v) : b->t->b == UNIX ? socketpair(AF_UNIX, SOCK_STREAM, 0, v) : pipe(v))
		return b->why[0] ? SKIPPED : no(b, SKIPPED, "no connection: %s", strerror(errno));
	pid_t p = peer();
	if (p < 0) return no(b, SKIPPED, "no second process: %s", strerror(errno));
	if (!p) {
		signal(SIGPIPE, SIG_IGN);
		close(v[0]);
		fill_random(m, n, 41);
		for (uint32_t i = 0;; i++) { memcpy(m, &i, 4); if (!whole(v[1], m, n, 1)) _exit(0); }
	}
	close(v[1]);
	b->fd[0] = v[0];
	return OK;
}

static void stream_run(struct bench *b)
{
	for (uint64_t l = 0; l < b->loops; l++) {
		uint32_t i;
		if (!whole(b->fd[0], b->p[0], (size_t)b->t->a, 0)) { b->sum |= 1; return; }
		memcpy(&i, b->p[0], 4);
		if (i != (uint32_t)(b->done + l)) b->sum |= 1;
	}
}

static enum state stream_check(struct bench *b)
{
	size_t n = (size_t)b->t->a;
	char *w = malloc(n);
	fill_random(w, n, 41);
	return b->sum || !same(w + 4, (char *)b->p[0] + 4, n - 4) ? no(b, FAILED, "what came isn't what was sent") : OK;
}

/* ---- The network's checksum. The loopback device tells the kernel that it makes checksums itself, so a datagram sent the
 * usual way has none, and is only copied. One that's sent in parts (MSG_MORE) can't be left to a device: the kernel adds it up while
 * it copies it in, and again while it copies it out (net/ipv4/ip_output.c, __ip_append_data: csummode; net/ipv4/udp.c,
 * udp_recvmsg: skb_copy_and_csum_datagram_msg). The two tests differ by just that, and one more call. One process: no switch. ---- */
#define DATAGRAM (16 * K)

static enum state udp_prepare(struct bench *b)
{
	struct sockaddr_in a = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
	socklen_t n = sizeof a;
	int s = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	struct timeval wait = { 2, 0 };
	if (s < 0 || bind(s, (struct sockaddr *)&a, sizeof a) || getsockname(s, (struct sockaddr *)&a, &n) || connect(s, (struct sockaddr *)&a, sizeof a))
		return no(b, SKIPPED, "no UDP to itself: %s", strerror(errno));
	setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof wait);
	b->fd[0] = s;
	b->p[0] = pages(b, DATAGRAM);
	b->p[1] = pages(b, DATAGRAM);
	fill_random(b->p[0], DATAGRAM, 43);
	return OK;
}

static void udp_run(struct bench *b)
{
	for (uint64_t l = 0; l < b->loops; l++) {
		*(uint32_t *)b->p[0] = (uint32_t)(b->done + l);
		if (b->t->a) { if (send(b->fd[0], b->p[0], DATAGRAM, MSG_MORE) != DATAGRAM || send(b->fd[0], b->p[0], 0, 0)) b->sum |= 1; }
		else if (send(b->fd[0], b->p[0], DATAGRAM, 0) != DATAGRAM) b->sum |= 1;
		if (recv(b->fd[0], b->p[1], DATAGRAM, 0) != DATAGRAM) { b->sum |= 1; return; }
	}
}

static enum state udp_check(struct bench *b)
{
	return b->sum || !same(b->p[0], b->p[1], DATAGRAM) ? no(b, FAILED, "what came isn't what was sent") : OK;
}

/* ---- Signals. The kernel puts all registers in use on the program's stack, and takes them back afterwards. ---- */

static volatile sig_atomic_t signals;
static void got(int s) { (void)s; signals++; }

static enum state signal_prepare(struct bench *b)
{
	struct sigaction a = { .sa_handler = got };
	return sigaction(SIGUSR1, &a, NULL) ? no(b, SKIPPED, "no signals") : OK;
}

static void signal_run(struct bench *b)
{
	long me = getpid(), t = syscall(SYS_gettid);
	uint32_t n = 0;
	signals = 0;
	if (b->t->a) vec_load(b->seed);
	for (uint64_t l = b->loops; l; l--) {
		syscall(SYS_tgkill, me, t, SIGUSR1);
		if (b->t->a) { vec_touch(); n++; }
	}
	if (b->t->a && !vec_right(b->seed, n)) b->sum |= 2;
	if ((uint64_t)signals != b->loops) b->sum |= 1;
}

static enum state signal_check(struct bench *b)
{
	return b->sum & 2 ? no(b, FAILED, "the registers weren't as they were left") : b->sum ? no(b, FAILED, "a signal was lost") : OK;
}

/* ---- How late a sleeping program wakes up: asked for a time 1 ms on, how long after that it runs. ---- */

static enum state timer_prepare(struct bench *b) { (void)b; prctl(PR_SET_TIMERSLACK, 1L); return OK; }

static void timer_run(struct bench *b)
{
	double late = 0;
	for (uint64_t l = b->loops; l; l--) {
		struct timespec t, z;
		clock_gettime(CLOCK_MONOTONIC, &t);
		if ((t.tv_nsec += 1000000) >= 1000000000) { t.tv_nsec -= 1000000000; t.tv_sec++; }
		while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, NULL) == EINTR) ;
		clock_gettime(CLOCK_MONOTONIC, &z);
		double d = (double)(z.tv_sec - t.tv_sec) * 1e9 + (double)(z.tv_nsec - t.tv_nsec);
		if (d < 0) b->sum |= 1;		/* too early: that mustn't be */
		late += d;
	}
	b->own_ns = late;
}

#define CALL(n, title, k, f) { "kernel." n, "kernel", title, NS, 1, (f) | BUSY, k, 0, 0, call_prepare, call_run, NULL, NULL }
#define SWITCH(n, title, k, f) { "kernel." n, "kernel", title, US, 1, f, k, 0, 0, switch_prepare, switch_run, switch_check, NULL }
#define FAULT(n, title, k, f) { "kernel." n, "kernel", title, US, NP, (f) | BUSY, k, 0, 0, fault_prepare, fault_run, NULL, NULL }
#define IO(n, title, block, hot, how, f) { "kernel." n, "kernel", title, MBS, (hot) ? (block) * 16.0 : (double)FILE_BYTES, (f) | BUSY, block, hot, how, io_prepare, io_run, io_check, NULL }
#define FLOW(n, title, block, kind, f) { "kernel." n, "kernel", title, MBS, block, f, block, kind, 0, stream_prepare, stream_run, stream_check, NULL }

const struct test kernel_tests[] = {
	CALL("call", "A system call that does nothing", 0, QUICK), CALL("call.read", "Reading one byte", 1, 0), CALL("call.stat", "Asking about a folder", 2, 0),
	CALL("call.open", "Opening and closing a folder", 3, 0), CALL("call.poll", "Looking at 64 pipes", 4, 0),
	SWITCH("switch", "To another process and back", NEITHER, QUICK), SWITCH("switch.altivec", "The same, both using AltiVec", BOTH, QUICK | ALTIVEC),
	SWITCH("switch.altivec-one", "The same, one using AltiVec", ONE, ALTIVEC), SWITCH("switch.fp", "The same, both using floating point", FP, 0),
	SWITCH("pipe.self", "A byte through a pipe, no other process", SELF, 0),
	{ "kernel.switch.thread", "kernel", "To another thread and back", US, 1, 0, 0, 0, 0, thread_prepare, thread_run, NULL, NULL },
	{ "kernel.fork", "kernel", "A new process", US, 1, QUICK, 0, 0, 0, fork_prepare, fork_run, NULL, NULL },
	{ "kernel.fork.32m", "kernel", "A new process, from one with 32 MB", US, 1, 0, 0, 32 * M, 0, fork_prepare, fork_run, NULL, NULL },
	{ "kernel.exec", "kernel", "Starting a small program", US, 1, QUICK, 1, 0, 0, fork_prepare, fork_run, NULL, NULL },
	{ "kernel.thread", "kernel", "A new thread", US, 1, 0, 2, 0, 0, fork_prepare, fork_run, NULL, NULL },
	FAULT("fault.fresh", "A fresh page of memory", FRESH, QUICK), FAULT("fault.file", "A page of a file in memory", FILE_READ, QUICK),
	FAULT("fault.exec", "A page of a program in memory", FILE_EXEC, 0), FAULT("fault.copy", "A page copied when it's written to", FILE_COPY, QUICK),
	FAULT("unmap", "Giving a page back", UNMAP, 0),
	{ "kernel.mmap", "kernel", "Asking for memory and giving it back", US, 1, BUSY, 0, 0, 0, map_prepare, map_run, NULL, NULL },
	{ "kernel.mprotect", "kernel", "64 KB read-only, writable, and used", US, 1, BUSY, 1, 0, 0, map_prepare, map_run, NULL, NULL },
	IO("read.512.hot", "read() of 512 bytes, in the cache", 512, 1, 0, 0), IO("read.4k.hot", "read() of 4 KB, in the cache", 4 * K, 1, 0, 0), IO("read.64k.hot", "read() of 64 KB, in the cache", 64 * K, 1, 0, 0),
	IO("read.4k", "read() of 4 KB from memory", 4 * K, 0, 0, 0), IO("read.64k", "read() of 64 KB from memory", 64 * K, 0, 0, QUICK), IO("read.64k.off", "read() of 64 KB, not aligned", 64 * K, 0, 5 << 1, 0),
	IO("read.4k.hot.off", "read() of 4 KB, in the cache, not aligned", 4 * K, 1, 5 << 1, 0),
	IO("write.4k.hot", "write() of 4 KB, in the cache", 4 * K, 1, 1, 0), IO("write.4k", "write() of 4 KB to memory", 4 * K, 0, 1, 0), IO("write.64k", "write() of 64 KB to memory", 64 * K, 0, 1, QUICK),
	FLOW("pipe.4k", "A pipe, 4 KB at a time", 4 * K, PIPE, 0), FLOW("pipe.64k", "A pipe, 64 KB at a time", 64 * K, PIPE, QUICK),
	FLOW("socket.4k", "A local socket, 4 KB at a time", 4 * K, UNIX, 0), FLOW("socket.64k", "A local socket, 64 KB at a time", 64 * K, UNIX, 0),
	FLOW("tcp.64k", "TCP to itself, 64 KB at a time", 64 * K, TCP, QUICK),
	{ "kernel.udp", "kernel", "UDP to itself, no checksum", MBS, DATAGRAM, BUSY, 0, 0, 0, udp_prepare, udp_run, udp_check, NULL },
	{ "kernel.udp.checksum", "kernel", "UDP to itself, with checksums", MBS, DATAGRAM, BUSY | QUICK, 1, 0, 0, udp_prepare, udp_run, udp_check, NULL },
	{ "kernel.signal", "kernel", "A signal", US, 1, BUSY | QUICK, 0, 0, 0, signal_prepare, signal_run, signal_check, NULL },
	{ "kernel.signal.altivec", "kernel", "A signal, with AltiVec in use", US, 1, BUSY | ALTIVEC, 1, 0, 0, signal_prepare, signal_run, signal_check, NULL },
	{ "kernel.timer", "kernel", "How late a sleeper wakes up", US, 1, QUICK, 0, 0, 0, timer_prepare, timer_run, NULL, NULL },
	{ 0 }
};
