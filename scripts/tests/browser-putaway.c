// SPDX-License-Identifier: GPL-2.0-or-later
// browser-putaway.sh's program: a page's process as far as its memory goes. What it has goes out by browser/putaway.h's
// hand, as an ordinary user, and must come back as it was.
#include "putaway.h"
#include <errno.h>
#include <glib.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <unistd.h>

static int bad;
static GMainLoop *loop;
static gint64 last, late;
static guint said;
#define ok(good, ...) (printf("%s", (good) ? "ok: " : "BAD: "), printf(__VA_ARGS__), puts(""), fflush(stdout), bad += !(good))

static long kb(const char *file, const char *word)
{
	g_autofree char *s = NULL;
	char *p = g_file_get_contents(file, &s, NULL, NULL) ? strstr(s, word) : NULL;
	return p ? atol(p + strlen(word)) : -1;
}

static double seconds(void) { return g_get_monotonic_time() / 1e6; }

static gboolean beat(gpointer unused)      // what a click would have to wait for
{
	gint64 t = g_get_monotonic_time();
	if (last)
		late = MAX(late, t - last - 5000);
	last = t;
	return G_SOURCE_CONTINUE;
}

static void done(guint mb) { said = mb; g_main_loop_quit(loop); }
static gboolean stop(gpointer unused) { away_stop(); return G_SOURCE_REMOVE; }
static gboolean leave(gpointer unused) { g_main_loop_quit(loop); return G_SOURCE_REMOVE; }

// Numbers in a row, words, and a fifth of noise: about as compressible as a page's heap.
static void fill(guint32 *m, gsize n, guint32 seed)
{
	GRand *r = g_rand_new_with_seed(seed);
	for (gsize i = 0; i < n; i++)
		m[i] = i % 5 ? (guint32)(0x10000000 + (i >> 4) * 8) : g_rand_int(r);
	g_rand_free(r);
}

static guint32 sum(const guint32 *m, gsize n)
{
	guint32 s = 1;
	for (gsize i = 0; i < n; i++)
		s = s * 31 + m[i];
	return s;
}

int main(int n, char **arg)
{
	gsize size = (n > 1 ? atoi(arg[1]) : 60) << 20, words = size / 4;
	guint32 *heap = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	guint32 *locked = mmap(NULL, 32768, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	void *none = mmap(NULL, 1 << 20, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	guint32 *shared = mmap(NULL, 1 << 20, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	AwayPart p;
	ok(heap != MAP_FAILED && locked != MAP_FAILED && none != MAP_FAILED && shared != MAP_FAILED && !mlock(locked, 32768), "memory of four kinds");
	ok(away_line("a3bf0000-a3bf4000 rw-p 00000000 00:00 0 \n", &p) && p.from == 0xa3bf0000 && p.to == 0xa3bf4000 && away_line("bf9d1000-bf9f2000 rw-p 00000000 00:00 0          [stack]\n", &p), "its own memory is meant");
	ok(!away_line("0f000000-0f100000 r-xp 00000000 08:01 77 /usr/lib/libc.so.6\n", &p) && !away_line("0f000000-0f100000 rw-p 00000000 08:01 77 /usr/lib/libc.so.6\n", &p) && !away_line("0f000000-0f100000 rw-s 00000000 00:01 0 \n", &p) &&
	   !away_line("0f000000-0f100000 ---p 00000000 00:00 0 \n", &p) && !away_line("0f000000-0f100000 r-xp 00000000 00:00 0 [vdso]\n", &p), "files, shared memory, guards and code aren't");
	fill(heap, words, 1); fill(locked, 8192, 2); fill(shared, 1 << 18, 3);
	guint32 a = sum(heap, words), b = sum(locked, 8192), c = sum(shared, 1 << 18);
	ok(geteuid() != 0, "an ordinary user: %d", geteuid());

	// another process of the same user's may not do it: that's why the page does it itself
	pid_t kid = fork();
	if (!kid) { prctl(PR_SET_PDEATHSIG, SIGKILL); pause(); _exit(0); }
	int fd = syscall(SYS_pidfd_open, kid, 0);
	struct iovec v = { heap, 4096 };
	long r = syscall(SYS_process_madvise, fd, &v, 1L, MADV_PAGEOUT, 0);
	ok(r < 0 && errno == EPERM, "from outside: %s", r < 0 ? g_strerror(errno) : "it may"); close(fd); kill(kid, SIGKILL); waitpid(kid, NULL, 0);

	loop = g_main_loop_new(NULL, FALSE);
	long free0 = kb("/proc/meminfo", "MemAvailable:"), there0 = kb("/proc/self/status", "RssAnon:");
	g_timeout_add(5, beat, NULL);
	double t = seconds();
	ok(away_start(done), "it begins"); g_main_loop_run(loop); t = seconds() - t;
	long out = kb("/proc/self/status", "VmSwap:"), free1 = kb("/proc/meminfo", "MemAvailable:");
	ok(said >= size >> 20 && out > (long)(size >> 10) * 9 / 10, "of %ld KB there, %ld KB are out, in %.1f s; the longest wait %ld ms", there0, out, t, (long)(late / 1000));
	ok(free1 - free0 > out * 35 / 100, "%ld KB more are free: %ld %%", free1 - free0, (free1 - free0) * 100 / out);
	g_autofree char *z = NULL;
	if (g_file_get_contents("/sys/block/zram0/mm_stat", &z, NULL, NULL)) printf("  zram: %s", z);
	t = seconds();
	ok(sum(locked, 8192) == b && sum(shared, 1 << 18) == c && sum(heap, words) == a, "it comes back as it was, in %.2f s", seconds() - t);
	ok(kb("/proc/self/status", "VmSwap:") < out / 4, "%ld KB still out", kb("/proc/self/status", "VmSwap:"));

	said = 0; ok(away_start(done), "once more"); g_timeout_add(100, stop, NULL); g_timeout_add(1500, leave, NULL); g_main_loop_run(loop);
	out = kb("/proc/self/status", "VmSwap:"); ok(!said && !away_parts && out < (long)(size >> 10) * 9 / 10, "stopped half-way: %ld KB are out, and it doesn't say that it's done", out);
	ok(sum(heap, words) == a, "and all is as it was");
	printf("%d faults\n", bad); fflush(stdout);
	return bad > 0;
}
