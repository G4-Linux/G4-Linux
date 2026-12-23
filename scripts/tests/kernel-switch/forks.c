/* forks: after a fork, neither side may see what the other writes. A translation that was left behind writable shows up here at once:
 * threads of the parent go on writing while it forks, and the child looks whether anything of its own moves.
 *   forks [-t seconds] [-p processes]      ends with 0: all right, 1: something was seen, 2: could not run */
#define _GNU_SOURCE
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

#define P 4096
#define PAGES 48
enum { ANON, FILE_WRITTEN, FILE_READ, FILE_RO, SHARED, MOVED, PART_RO, BSS, REGIONS };
static const char *const name[REGIONS] = { "private memory", "a file's private pages, written before", "a file's private pages, only read before",
	"a file's read-only pages, made writable afterwards", "shared memory", "private memory that was moved", "private memory, half of it read-only", "the program's own data" };
static char *r[REGIONS];
static char own[PAGES * P] __attribute__((aligned(P)));
static struct { volatile unsigned rounds, bad, printed; volatile int stop, pause; } *sh;
static volatile uint32_t *ticks;                        /* private: the threads count here */

#define W(reg, pg) (*(volatile uint32_t *)(r[reg] + (pg) * P + ((pg) * 52 & 4092)))

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static unsigned rnd(unsigned *s) { *s ^= *s << 13; *s ^= *s >> 17; *s ^= *s << 5; return *s; }

static void seen(const char *who, int reg, int pg, uint32_t got, uint32_t want)
{
	__sync_fetch_and_add(&sh->bad, 1);
	if (__sync_fetch_and_add(&sh->printed, 1) < 30)
		printf("BAD: the %s: %s, page %d: %08x, not %08x\n", who, name[reg], pg, got, want), fflush(stdout);
}

static void *count(void *a)
{
	int me = (intptr_t)a;
	while (!sh->stop)
		if (sh->pause) usleep(200000);
		else for (int i = 0; i < 16; i++) ticks[i * P / 4 + me]++;
	return NULL;
}

static uint32_t file_word(int pg) { return 0xf11e0000u | pg; }

static int worker(int id, double end)
{
	unsigned s = id * 7919 + 17, round = 0;
	char path[64];
	snprintf(path, sizeof path, "./forks.%d", (int)getpid());
	int fd = open(path, O_RDWR | O_CREAT | O_EXCL, 0600);
	if (fd < 0) return 2;
	unlink(path);
	static uint32_t page[P / 4];
	for (int i = 0; i < PAGES; i++) {
		for (int k = 0; k < P / 4; k++) page[k] = file_word(i);
		if (write(fd, page, P) != P) return 2;
	}
	int rw = PROT_READ | PROT_WRITE, anon = MAP_ANONYMOUS | MAP_PRIVATE;
	ticks = mmap(NULL, 16 * P, rw, anon, -1, 0);
	pthread_t t[2];
	for (intptr_t i = 0; i < 2; i++) if (pthread_create(&t[i], NULL, count, (void *)i)) return 2;
	int bad_run = 0;
	while (now() < end && !sh->stop) {
		if (sh->pause) { usleep(200000); continue; }
		round++;
		r[ANON] = mmap(NULL, PAGES * P, rw, anon, -1, 0);
		r[FILE_WRITTEN] = mmap(NULL, PAGES * P, rw, MAP_PRIVATE, fd, 0);
		r[FILE_READ] = mmap(NULL, PAGES * P, rw, MAP_PRIVATE, fd, 0);
		r[FILE_RO] = mmap(NULL, PAGES * P, PROT_READ, MAP_PRIVATE, fd, 0);
		r[SHARED] = mmap(NULL, PAGES * P, rw, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
		char *m = mmap(NULL, PAGES * P, rw, anon, -1, 0);
		r[PART_RO] = mmap(NULL, PAGES * P, rw, anon, -1, 0);
		r[BSS] = own;
		if (m == MAP_FAILED || r[PART_RO] == MAP_FAILED) return 2;
		uint32_t g = (uint32_t)id << 24 | (round & 0xffff) << 4;
		for (int i = 0; i < PAGES; i++) {
			*(volatile uint32_t *)(m + i * P + (i * 52 & 4092)) = g;
			W(ANON, i) = W(FILE_WRITTEN, i) = W(SHARED, i) = W(PART_RO, i) = W(BSS, i) = g;
			(void)W(FILE_READ, i); (void)W(FILE_RO, i);
		}
		r[MOVED] = mremap(m, PAGES * P, PAGES * P, MREMAP_MAYMOVE | MREMAP_FIXED, mmap(NULL, PAGES * P, PROT_NONE, anon, -1, 0));
		mprotect(r[PART_RO], PAGES / 2 * P, PROT_READ);
		int a[2], b[2];
		char c = 0;
		if (pipe(a) || pipe(b)) return 2;
		pid_t kid = fork();
		if (kid == 0) {
			close(a[1]); close(b[0]);
			uint32_t was[32];
			for (int i = 0; i < 16; i++) for (int k = 0; k < 2; k++) was[i * 2 + k] = ticks[i * P / 4 + k];
			if (read(a[0], &c, 1) != 1) _exit(0);             /* the parent has written everywhere by now */
			for (int i = 0; i < 16; i++) for (int k = 0; k < 2; k++)
				if (ticks[i * P / 4 + k] != was[i * 2 + k]) { seen("child sees the parent's thread count", ANON, i, ticks[i * P / 4 + k], was[i * 2 + k]); break; }
			for (int i = 0; i < PAGES; i++) {
				for (int q = 0; q < REGIONS; q++) {
					uint32_t want = q == FILE_READ || q == FILE_RO ? file_word(i) : q == SHARED ? g + 1 : g;
					if (W(q, i) != want) seen("child", q, i, W(q, i), want);
				}
			}
			mprotect(r[FILE_RO], PAGES * P, rw); mprotect(r[PART_RO], PAGES * P, rw);
			for (int i = 0; i < PAGES; i++) for (int q = 0; q < REGIONS; q++) W(q, i) = g + 2;
			if (rnd(&s) % 4 == 0) {                           /* and once more, from the child */
				pid_t k2 = fork();
				if (k2 == 0) {
					for (int i = 0; i < PAGES; i++) for (int q = 0; q < REGIONS; q++) {
						if (W(q, i) != g + 2) seen("grandchild", q, i, W(q, i), g + 2);
						if (q != SHARED) W(q, i) = g + 3;
					}
					_exit(0);
				}
				if (k2 > 0) waitpid(k2, NULL, 0);
				for (int i = 0; i < PAGES; i++) for (int q = 0; q < REGIONS; q++) if (W(q, i) != g + 2) seen("child, after its own", q, i, W(q, i), g + 2);
			}
			if (write(b[1], &c, 1)) {}
			_exit(0);
		}
		close(a[0]); close(b[1]);
		if (kid > 0) {
			mprotect(r[FILE_RO], PAGES * P, rw); mprotect(r[PART_RO], PAGES * P, rw);
			for (int i = 0; i < PAGES; i++) for (int q = 0; q < REGIONS; q++) W(q, i) = g + 1;
			if (rnd(&s) & 1) usleep(rnd(&s) % 3000);
			if (write(a[1], &c, 1) != 1 || read(b[0], &c, 1) != 1) bad_run = 1;
			for (int i = 0; i < PAGES; i++) for (int q = 0; q < REGIONS; q++) {
				uint32_t want = q == SHARED ? g + 2 : g + 1;
				if (W(q, i) != want) seen("parent", q, i, W(q, i), want);
			}
			waitpid(kid, NULL, 0);
			__sync_fetch_and_add(&sh->rounds, 1);
		}
		close(a[1]); close(b[0]);
		for (int q = 0; q < REGIONS; q++) if (q != BSS) munmap(r[q], PAGES * P);
	}
	(void)bad_run;
	uint32_t back;
	for (int i = 0; i < PAGES; i++) if (pread(fd, &back, 4, i * P + (i * 52 & 4092)) != 4 || back != file_word(i)) seen("file itself", FILE_WRITTEN, i, back, file_word(i));
	return 0;
}

int main(int argc, char **argv)
{
	int o, secs = 20, procs = 3, left = 0;
	while ((o = getopt(argc, argv, "t:p:")) != -1) { if (o == 't') secs = atoi(optarg); else if (o == 'p') procs = atoi(optarg); else return 2; }
	if (procs > 16) procs = 16;
	sh = mmap(NULL, P, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	setpgid(0, 0);
	pid_t kid[16];
	double end = now() + secs;
	for (int i = 0; i < procs; i++) if ((kid[i] = fork()) == 0) { int x = worker(i + 1, end); fflush(stdout); _exit(x); }
	while (now() < end + 20) {
		left = 0;
		for (int i = 0; i < procs; i++) {
			int st;
			if (kid[i] > 0) { if (waitpid(kid[i], &st, WNOHANG) == kid[i]) { kid[i] = 0; if (!WIFEXITED(st) || WEXITSTATUS(st)) printf("a worker ended with %x\n", st); } else left++; }
		}
		if (!left) break;
		sh->pause = access("pause", F_OK) == 0;             /* the kit does that while the Mac is too warm */
		usleep(100000);
	}
	sh->stop = 1;
	for (int i = 0; i < procs; i++) if (kid[i] > 0) kill(kid[i], SIGKILL);
	printf("RESULT %s: %u forks, %u times something was seen%s\n", sh->bad ? "BAD" : left || !sh->rounds ? "INCOMPLETE" : "good", sh->rounds, sh->bad, left ? "; some did not end" : "");
	return sh->bad ? 1 : left || !sh->rounds ? 2 : 0;
}
