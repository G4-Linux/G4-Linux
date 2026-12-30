/* SPDX-License-Identifier: GPL-2.0-or-later
 * Ways for a page's process to end, for browser-page-ends.py and browser-page-ends-g4.sh. A library, which the first has loaded into the page's
 * process of its Browser; with ALONE it's a program that uses that library and has lastwords.h itself: KIND FILE. */
#define _GNU_SOURCE
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#ifndef ALONE
#define APART __attribute__((noinline, noclone))
#define NEXT(f) f; __asm__ volatile("")      /* (or the compiler would make a jump of it, which leaves no trace) */
static void *volatile nothing;
static volatile int zero;

APART void ends_null(void) { NEXT(((void (*)(void))nothing)()); }
APART void ends_text(void) { char t[16] = "secrets of page"; void (*volatile f)(void); memcpy((void *)&f, t, sizeof f); NEXT(f()); }      /* a place made of a text */
APART void ends_read(void) { char t[16] = "secrets of page"; int *volatile p; memcpy((void *)&p, t + 4, sizeof p); zero = *p; NEXT((void)0); }
APART void ends_abort(void) { NEXT(abort()); }
APART void ends_ill(void) { NEXT(__builtin_trap()); }
APART void ends_exit(void) { NEXT(exit(3)); }
APART void ends_exit_now(void) { NEXT(_exit(4)); }
APART void ends_deep(volatile char *before) { volatile char some[4096]; some[0] = 1; if (before && before[0]) ends_deep(some); some[1] = some[0]; }
APART static void *ends_other(void *x) { pthread_setname_np(pthread_self(), "a helper"); ends_null(); return x; }
APART void ends_thread(void) { pthread_t t; pthread_create(&t, NULL, ends_other, NULL); NEXT(pthread_join(t, NULL)); }
APART void ends_made(void)      /* code made at run time that isn't one of the machine's instructions */
{
	unsigned char *p = mmap(NULL, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
#if defined(__powerpc__)
	memset(p, 0, 64); __builtin___clear_cache((char *)p, (char *)p + 64);
#else
	memset(p, 0x0f, 64); p[1] = 0x0b;
#endif
	NEXT(((void (*)(void))p)());
}
APART void ends_middle(const char *kind)
{
	static const struct { const char *name; void (*f)(void); } all[] = { { "null", ends_null }, { "text", ends_text }, { "read", ends_read }, { "abort", ends_abort }, { "ill", ends_ill },
		{ "exit", ends_exit }, { "exit-now", ends_exit_now }, { "thread", ends_thread }, { "made", ends_made } };
	for (unsigned i = 0; i < sizeof all / sizeof *all; i++)
		if (!strcmp(kind, all[i].name)) { NEXT(all[i].f()); }
	if (!strcmp(kind, "deep")) { NEXT(ends_deep(NULL + (zero ? 0 : (long)&(char){ 1 }))); }
}
APART void ends_outer(const char *kind) { NEXT(ends_middle(kind)); }

#else
#include <time.h>
#include "lastwords.h"
void ends_outer(const char *kind);
int main(int argc, char **argv)
{
	if (argc < 3) return 1;
	struct timespec a, b;
	clock_gettime(CLOCK_MONOTONIC, &a); int fd = last_words_start(); clock_gettime(CLOCK_MONOTONIC, &b);
	if (fd < 0) return 1;
	dup2(open(argv[2], O_RDWR | O_CREAT | O_TRUNC, 0600), fd);
	if (!strcmp(argv[1], "cost")) { printf("%lld\n", (long long)(b.tv_sec - a.tv_sec) * 1000000 + (b.tv_nsec - a.tv_nsec) / 1000); return 0; }
	if (!strcmp(argv[1], "none")) return 0;
	if (atoi(argv[1])) { kill(getpid(), atoi(argv[1])); sleep(1); }
	if (!strcmp(argv[1], "full")) { while (open("/dev/null", O_RDONLY) >= 0) ; argv[1] = "null"; }
	ends_outer(argv[1]);
	return 9;
}
#endif
