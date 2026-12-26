/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * standstill.h: a page that needs more memory than the Mac has must not bring it to a standstill.
 *
 * Short of memory, the kernel gives up parts of the programs' own files first, since they can be read again. When a
 * page goes on growing, every program can end up reading them back all the time, from a CD perhaps, and no window
 * answers for minutes, until the swap is full too and the kernel ends the page. So this ends the largest page before
 * that, and on_crashed() says why.
 *
 * As long as the window answers, nothing is ended, however slow the page is: a person can wait for it, or close it.
 * The kernel says how much time programs lose waiting for memory (/proc/pressure/memory), and wakes this when it's a
 * good deal; nothing here runs while all is well. When it goes on for some seconds, with little memory left and a page that
 * holds a good part of it, the window is asked for a sign of life. If none comes for a while, that page goes. Is it
 * the one somebody is writing in, another one that holds a fair part goes before it.
 *
 * While there's room in the swap, none is ended either: the Mac moves what isn't needed there, and gets through it by
 * itself. An installed one has a swap file and is left alone; one that runs from the disc has only a little, in memory.
 *
 * It's a thread, for the window's own is just as stuck then; and what it runs and reads is locked in memory.
 *
 *   standstill_start()        once, after the window's program has begun
 *   standstill_answer()       in the window's own loop, when standstill.ask can be read
 *   standstill_page(pid)      a page's process has started
 *   standstill_written(pid)   somebody writes in this page; 0: in none
 *   standstill_ended()        in "web-process-terminated": did this end a page since the last time?
 */
#ifndef STANDSTILL_H
#define STANDSTILL_H
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#define STANDSTILL_TRIGGER "some 300000 2000000"   /* wakes: 0.3 s lost in 2 (a person's program may only ask for 2 s) */
#define STANDSTILL_TIMES 3       /* so many such times ... */
#define STANDSTILL_WITHIN 9      /* ... in so many seconds, and the window is asked */
#define STANDSTILL_SILENT 8      /* seconds without an answer */
#define STANDSTILL_LEFT 12       /* and less than this much of the memory available, in %, and as little free swap */
#define STANDSTILL_PAGE 25       /* and a page that holds at least this much, in %, swap included */
#define STANDSTILL_OTHER 12      /* the page somebody writes in stays while another holds at least this much, in % */
#define STANDSTILL_PAUSE 20      /* seconds for the Mac to come back before another one */
#define STANDSTILL_PAGES 64
#ifndef STANDSTILL_MEMINFO      /* (the test has its own, and its own way of waiting) */
#define STANDSTILL_MEMINFO "/proc/meminfo"
#define STANDSTILL_WAIT(p, ms) poll(p, 1, ms)
#endif

static struct {
	atomic_int pid[STANDSTILL_PAGES];
	atomic_int written;    /* the page somebody writes in */
	atomic_int ended;
	atomic_int answered;   /* the number of the last question the window has answered */
	int ask;               /* an eventfd: a question for the window */
	char text[4096];
} standstill;

static void standstill_page(int pid)
{
	for (int i = 0; i < STANDSTILL_PAGES; i++) {
		int none = 0;
		if (atomic_load(&standstill.pid[i]) == pid || atomic_compare_exchange_strong(&standstill.pid[i], &none, pid))
			return;
	}
}

static void standstill_written(int pid)
{
	atomic_store(&standstill.written, pid);
}

static void standstill_answer(void)
{
	uint64_t n;
	if (read(standstill.ask, &n, sizeof n) == sizeof n)
		atomic_fetch_add(&standstill.answered, (int)n);
}

static int standstill_ended(void)
{
	return atomic_exchange(&standstill.ended, 0);
}

/* The file's beginning, in standstill.text; no stdio, which would ask for memory. */
static const char *standstill_read(const char *path)
{
	int f = open(path, O_RDONLY | O_CLOEXEC);
	ssize_t n = f < 0 ? -1 : read(f, standstill.text, sizeof standstill.text - 1);
	if (f >= 0)
		close(f);
	standstill.text[n > 0 ? n : 0] = '\0';
	return standstill.text;
}

/* The number after a name in it, in KB. */
static long standstill_kb(const char *text, const char *name)
{
	const char *at = strstr(text, name);
	return at ? atol(at + strlen(name)) : 0;
}

/* The page that holds most, its own memory and its swap, and how much, in KB; one of them left out. */
static int standstill_largest(long *kb, int but)
{
	int most = 0;
	*kb = 0;
	for (int i = 0; i < STANDSTILL_PAGES; i++) {
		int pid = atomic_load(&standstill.pid[i]);
		char path[32];
		if (!pid || pid == but)
			continue;
		snprintf(path, sizeof path, "/proc/%d/status", pid);
		const char *s = standstill_read(path);
		if (!strstr(s, "WebKitWebProces")) {   /* gone, or another program has its number now */
			atomic_compare_exchange_strong(&standstill.pid[i], &pid, 0);
			continue;
		}
		long has = standstill_kb(s, "RssAnon:") + standstill_kb(s, "VmSwap:");
		if (has > *kb) {
			*kb = has;
			most = pid;
		}
	}
	return most;
}

static double standstill_now(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec / 1e9;
}

static void *standstill_run(void *unused)
{
	(void)unused;
	mlock((char *)__builtin_frame_address(0) - 16384, 16384 + 1024);   /* its stack: this function, and what it calls */
	struct pollfd p = { .events = POLLPRI };
	double at[STANDSTILL_TIMES] = { 0 };   /* the last few bad times, the oldest first */
	p.fd = open("/proc/pressure/memory", O_RDWR | O_NONBLOCK | O_CLOEXEC);
	if (p.fd < 0 || write(p.fd, STANDSTILL_TRIGGER, sizeof STANDSTILL_TRIGGER) < 0)
		return NULL;   /* (a kernel that doesn't say: as before) */
	int asked = 0;            /* how many questions, and when the open one was put */
	double since = 0;
	for (;;) {
		int open_one = asked != atomic_load(&standstill.answered);
		int n = STANDSTILL_WAIT(&p, open_one ? 500 : -1);
		double now = standstill_now();
		if (n > 0 && p.revents & POLLERR)
			return NULL;
		if (n > 0) {
			memmove(at, at + 1, sizeof at - sizeof *at);
			at[STANDSTILL_TIMES - 1] = now;
		}
		/* Before the question all of the bad times have to be recent; then the last one: this thread stands still
		 * for seconds as well, and misses some. */
		double bad = asked == atomic_load(&standstill.answered) ? at[0] : at[STANDSTILL_TIMES - 1];
		if (!at[0] || now - bad > STANDSTILL_WITHIN)
			continue;
		if (asked == atomic_load(&standstill.answered)) {
			uint64_t one = 1;
			if (write(standstill.ask, &one, sizeof one) == sizeof one)
				asked++;
			since = now;
			continue;
		}
		if (now - since < STANDSTILL_SILENT)
			continue;
		const char *m = standstill_read(STANDSTILL_MEMINFO);
		long total = standstill_kb(m, "MemTotal:"), left = standstill_kb(m, "MemAvailable:"), kb, others;
		if (left * 100 >= total * STANDSTILL_LEFT || standstill_kb(m, "SwapFree:") * 100 >= total * STANDSTILL_LEFT)
			continue;
		int pid = standstill_largest(&kb, 0);
		if (!pid || kb * 100 < total * STANDSTILL_PAGE)
			continue;
		if (pid == atomic_load(&standstill.written)) {
			int other = standstill_largest(&others, pid);
			if (other && others * 100 >= total * STANDSTILL_OTHER) {
				pid = other;
				kb = others;
			}
		}
		atomic_store(&standstill.ended, 1);
		kill(pid, SIGKILL);
		if (getenv("STANDSTILL_LOG"))
			fprintf(stderr, "standstill: page %d ended, %ld MB, %ld of %ld MB available, the window silent for %.1f s, decided in %.0f ms\n",
				pid, kb / 1024, left / 1024, total / 1024, now - since, (standstill_now() - now) * 1000);
		memset(at, 0, sizeof at);
		sleep(STANDSTILL_PAUSE);
	}
}

/* Keeps the page (4 KB) with that function, and the next, in memory. */
static void standstill_keep(const void *f)
{
	mlock((const char *)((uintptr_t)f & ~4095ul), 8192);
}

static void standstill_start(void)
{
	pthread_t t;
	pthread_attr_t a;
	const void *used[] = { (const void *)standstill_run, (const void *)standstill_read, (const void *)standstill_largest,
			       (const void *)poll, (const void *)open, (const void *)read, (const void *)write, (const void *)close, (const void *)kill,
			       (const void *)strstr, (const void *)strlen, (const void *)atol, (const void *)strtol,
			       (const void *)snprintf, (const void *)clock_gettime, (const void *)memmove };
	for (size_t i = 0; i < sizeof used / sizeof *used; i++)
		standstill_keep(used[i]);
	mlock(&standstill, sizeof standstill);
	standstill.ask = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
	if (standstill.ask < 0)
		return;
	pthread_attr_init(&a);
	pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
	pthread_attr_setstacksize(&a, 65536);
	pthread_create(&t, &a, standstill_run, NULL);
	pthread_attr_destroy(&a);
}
#endif
