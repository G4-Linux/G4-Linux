/* count: does one thing a number of times between two marks that count-plugin.c looks for, and says what it was. In qemu.sh with PLUGIN=... */
#define _GNU_SOURCE
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
#include "regs.h"
#define P 4096
#define BEGIN __asm__ volatile("ori 0,0,0x5300" ::: "r0", "memory")
#define END __asm__ volatile("ori 0,0,0x5301" ::: "r0", "memory")
static void did(const char *what, int n) { printf("KT did: %d x %s\n", n, what); fflush(stdout); }
static void nothing(int s) { (void)s; }

static void pingpong(const char *what, int use)
{
	int a[2], b[2]; char c = 0;
	if (pipe(a) || pipe(b)) return;
	pid_t k = fork();
	if (k == 0) { close(a[1]); while (read(a[0], &c, 1) == 1) { if (use & 1) vec_one(); if (use & 2) fp_one(); if (write(b[1], &c, 1)) {} } _exit(0); }
	close(a[0]);
	for (int i = -50; i < 200; i++) {
		if (i == 0) BEGIN;
		if (use & 1) vec_one();
		if (use & 2) fp_one();
		if (write(a[1], &c, 1) != 1 || read(b[0], &c, 1) != 1) break;
	}
	END; did(what, 400);
	close(a[1]); close(b[0]); close(b[1]); waitpid(k, NULL, 0);
}

int main(void)
{
	enum { N = 256 };
	char c = 0;
	int nul = open("/dev/null", O_WRONLY);
	for (int r = 0; r < 2; r++) {                                   /* the first time round everything is new: only the second counts */
		if (r) printf("KT count: begins\n");
		for (int i = -50; i < 200; i++) { if (i == 0) BEGIN; syscall(SYS_getppid); } END; did("getppid", 200);
		for (int i = -50; i < 200; i++) { if (i == 0) BEGIN; if (write(nul, &c, 1)) {} } END; did("write to /dev/null", 200);
		pingpong("switch and half a pipe, no registers in use", 0);
		pingpong("switch and half a pipe, vector registers in use", 1);
		pingpong("switch and half a pipe, floating point registers in use", 2);
		pingpong("switch and half a pipe, both in use", 3);
		signal(SIGUSR2, nothing);
		for (int i = -50; i < 200; i++) { if (i == 0) BEGIN; raise(SIGUSR2); } END; did("signal to itself (3 calls)", 200);
		volatile char *m = mmap(NULL, N * P, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		*m = 1;
		BEGIN; for (int i = 1; i < N; i++) m[i * P] = 1; END; did("first write to a new page", N - 1);
		pid_t k;
		/* a fork write-protects and flushes all of them */
		BEGIN; k = fork(); if (k == 0) _exit(0); END; did("fork, 256 private pages", 1); waitpid(k, NULL, 0);
		BEGIN; for (int i = 0; i < N; i++) (void)m[i * P]; END; did("read of a page that's only gone from the hash table", N);
		BEGIN; for (int i = 0; i < N; i++) m[i * P] = 2; END; did("write to a page after a fork that's over", N);
		BEGIN; munmap((void *)m, N * P); END; did("page given back", N);
		int f = open("/stress", O_RDONLY);
		m = mmap(NULL, 200 * P, PROT_READ, MAP_PRIVATE, f, 0);
		BEGIN; for (int i = 0; i < 200; i++) (void)m[i * P]; END; did("first read of a file's page", 200);
		BEGIN; for (int i = 0; i < 200; i++) (void)m[i * P]; END; did("second read of it", 200);
		BEGIN; k = fork(); if (k == 0) _exit(0); waitpid(k, NULL, 0); for (int i = 0; i < 200; i++) (void)m[i * P]; END; did("fork, child's end, and 200 pages of a file read again", 1);
		BEGIN; k = vfork(); if (k == 0) { execl("/fresh", "fresh", (char *)NULL); _exit(9); } waitpid(k, NULL, 0); END; did("vfork, exec of a tiny program, its end", 1);
		munmap((void *)m, 200 * P); close(f);
	}
	return 0;
}
