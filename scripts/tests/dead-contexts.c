/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Does one process ever see another's memory? Starts and ends many thousands of
 * processes that all use the same addresses, so that each context number is used again
 * (there are 32,768) where an old entry in the hash table would show. For
 * kernel/patches/to-test/0082. See dead-contexts.sh.
 *
 *   dead-contexts [ends] [at once]     70000 and 4 unless told otherwise
 */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define PAGE 4096
#define PLACE ((uint32_t *)0x30000000)          /* everybody's memory is here */
#define FILE_PLACE ((uint32_t *)0x38000000)
#define MOST 700                                /* pages */
#define WORDS (PAGE / 4)
#define BAD 99

static const char *self;
static uint32_t seed;
static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; return seed ^= seed << 5; }
static uint32_t mark(uint32_t who, unsigned page, unsigned word) { return (who * 2654435761u) ^ (page << 12) ^ word ^ 0x5a000000; }
static const unsigned at[] = {0, 1, 511, WORDS - 1};       /* the words looked at in each page */

static void bad(const char *what, unsigned page, uint32_t want, uint32_t got)
{
	char s[200];
	int n = snprintf(s, sizeof s, "BAD  process %d: %s, page %u: %08x instead of %08x\n", (int)getpid(), what, page, (unsigned)got, (unsigned)want);
	if (write(1, s, (size_t)n) < 0) _exit(BAD);
	_exit(BAD);
}

static void fill(volatile uint32_t *p, unsigned pages, uint32_t who)
{
	for (unsigned i = 0; i < pages; i++) for (unsigned k = 0; k < 4; k++) p[i * WORDS + at[k]] = mark(who, i, at[k]);
}

static void check(volatile uint32_t *p, unsigned pages, uint32_t who, const char *what)
{
	for (unsigned i = 0; i < pages; i++) for (unsigned k = 0; k < 4; k++)
		if (p[i * WORDS + at[k]] != mark(who, i, at[k])) bad(what, i, mark(who, i, at[k]), p[i * WORDS + at[k]]);
}

static void *spin(void *p) { check(p, 8, seed, "a thread's look"); for (;;) sched_yield(); return NULL; }

/* One process's life. */
static void live(uint32_t who)
{
	seed = who * 7919 + 1;
	unsigned pages = 1 + rnd() % (rnd() % 4 ? 40 : MOST);
	volatile uint32_t *p = mmap(PLACE, pages * PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
	if (p == MAP_FAILED) _exit(0);                        /* no memory: not what's asked here */
	for (unsigned i = 0; i < pages; i++) for (unsigned k = 0; k < 4; k++)
		if (p[i * WORDS + at[k]]) bad("a new page isn't empty", i, 0, p[i * WORDS + at[k]]);
	fill(p, pages, who);
	if (rnd() % 3 == 0) sched_yield();
	check(p, pages, who, "its own memory");

	if (rnd() % 4 == 0) {                                 /* a file's pages, which others have too */
		int fd = open(self, O_RDONLY);
		uint32_t b[WORDS];
		ssize_t n;
		volatile uint32_t *f = mmap(FILE_PLACE, 64 * PAGE, PROT_READ, MAP_PRIVATE | MAP_FIXED, fd, 0);
		for (unsigned i = 0; f != MAP_FAILED && i < 64 && (n = pread(fd, b, sizeof b, (off_t)i * PAGE)) == sizeof b; i++)
			if (f[i * WORDS + 5] != b[5]) bad("a file's page", i, b[5], f[i * WORDS + 5]);
		close(fd);
	}
	if (rnd() % 5 == 0) {                                 /* a child with copies of it, both writing */
		pid_t c = fork();
		if (c == 0) {
			check(p, pages, who, "what it was given by its parent");
			fill(p, pages, who + 1); check(p, pages, who + 1, "the child's copy"); _exit(0);
		}
		fill(p, pages, who + 2);
		int st = 0;
		if (c > 0) while (waitpid(c, &st, 0) < 0 && errno == EINTR);
		check(p, pages, who + 2, "the parent's copy");
		if (c > 0 && st) { if (WIFSIGNALED(st)) bad("a grandchild died by itself", 0, 0, (uint32_t)WTERMSIG(st)); _exit(BAD); }
		fill(p, pages, who);
	}
	switch (rnd() % 8) {
	case 0: kill(getpid(), SIGKILL); break;               /* the ways to go */
	case 1: for (;;) pause();                             /* (killed by the one who started it) */
	case 2:
		if (pages >= 8) {
			pthread_t t;
			seed = who;
			for (int i = 0; i < 3; i++) if (pthread_create(&t, NULL, spin, (void *)(uintptr_t)p)) break;
			usleep(500);
		}
		break;
	default: check(p, pages, who, "its own memory at the end");
	}
	_exit(0);
}

int main(int c, char **v)
{
	self = v[0];
	if (c == 3 && !strcmp(v[1], "live")) live((uint32_t)strtoul(v[2], NULL, 10));
	long ends = c > 1 ? atol(v[1]) : 70000, done = 0, said = 0;
	int most = c > 2 ? atoi(v[2]) : 4, running = 0, wrong = 0;
	uint32_t who = 100;
	enum { MINE = 2048 };                                 /* 8 MB that must never change */
	volatile uint32_t *mine = mmap(NULL, MINE * PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	pid_t kids[64] = {0};
	struct timespec a, b;
	if (mine == MAP_FAILED || most < 1 || most > 64 || ends < 1) return 2;
	setvbuf(stdout, NULL, _IOLBF, 0);
	fill(mine, MINE, 1);
	clock_gettime(CLOCK_MONOTONIC, &a);
	seed = (uint32_t)a.tv_nsec | 1;
	while (!wrong && done < ends) {
		while (running < most) {
			int i = 0;
			while (kids[i]) i++;
			who += 3;
			pid_t p = fork();
			if (p < 0) { if (!running) { perror("fork"); return 2; } break; }
			if (!p) {
				char n[16];
				if (who % 4) live(who);
				snprintf(n, sizeof n, "%u", (unsigned)who);
				execl(self, self, "live", n, (char *)NULL);
				_exit(0);
			}
			kids[i] = p; running++;
		}
		int st;
		pid_t p = waitpid(-1, &st, WNOHANG);
		if (!p) {                                     /* one that waits to be killed, or is still busy */
			usleep(1000);
			if (rnd() % 4 == 0) { int i = (int)(rnd() % (unsigned)most); if (kids[i]) kill(kids[i], SIGKILL); }
			continue;
		}
		if (p < 0) break;
		for (int i = 0; i < most; i++) if (kids[i] == p) { kids[i] = 0; running--; }
		done++;
		if (WIFSIGNALED(st) && WTERMSIG(st) != SIGKILL) { printf("BAD  process %d died of signal %d\n", (int)p, WTERMSIG(st)); wrong++; }
		if (WIFEXITED(st) && WEXITSTATUS(st)) wrong++;
		if (done % 256 == 0) check(mine, MINE, 1, "the starter's memory");
		if (done - said >= 10000) { said = done; clock_gettime(CLOCK_MONOTONIC, &b); printf("     %ld ended, %ld s\n", done, (long)(b.tv_sec - a.tv_sec)); }
	}
	for (int i = 0; i < most; i++) if (kids[i]) { kill(kids[i], SIGKILL); waitpid(kids[i], NULL, 0); }
	check(mine, MINE, 1, "the starter's memory");
	printf("%s %ld processes ended, %d wrong\n", wrong ? "BAD " : "ok  ", done, wrong);
	return wrong ? 1 : 0;
}
