/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The disk, through one file without a name (engine.c makes it, and it's gone when g4-bench is, however that ends). Never a
 * device. Every block of 4 KB begins with its number, and when it was written: what's read is checked for being the right block. */
#define _GNU_SOURCE
#include "bench.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define K 1024L
#define M (1024L * K)
#define BLOCK 4096
#define BIG (512 * K)		/* what a program that copies files asks for at a time */
#define MARK 0x47344253u

static void sign(char *p, size_t n, uint64_t at)
{
	for (size_t i = 0; i < n; i += BLOCK) { uint32_t h[2] = { MARK, (uint32_t)((at + i) / BLOCK) }; memcpy(p + i, h, 8); }
}

static int signed_right(const char *p, size_t n, uint64_t at)
{
	for (size_t i = 0; i < n; i += BLOCK) { uint32_t h[2]; memcpy(h, p + i, 8); if (h[0] != MARK || h[1] != (uint32_t)((at + i) / BLOCK)) return 0; }
	return 1;
}

/* Sent to the disk as it goes, so that a stop is never far away: the kernel would take all of it at once, and then the last
 * fsync() lasts as long as the disk does, with nothing that can end it. Random bytes, so that a disk or a file system that packs them has nothing to gain. */
int disk_fill(int fd, uint64_t bytes)
{
	char *m = mmap(NULL, BIG, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (m == MAP_FAILED) return 0;
	fill_random(m, BIG, 67);
	int ok = 1;
	for (uint64_t at = 0; ok && !stop && at < bytes; at += BIG) {
		sign(m, BIG, at);
		ok = pwrite64(fd, m, BIG, (off64_t)at) == BIG && (at / BIG % 16 != 15 || !fdatasync(fd));
	}
	munmap(m, BIG);
	return ok && !stop && !fsync(fd);
}

enum { DIRECT = 1, WRITE = 2, RANDOM = 4, SYNC = 8 };

static enum state disk_prepare(struct bench *b)
{
	size_t n = (size_t)b->t->a;
	char path[64];
	/* a description of its own for the same file: whether the page cache is used belongs to that */
	snprintf(path, sizeof path, "/proc/self/fd/%d", b->disk);
	b->fd[0] = open(path, O_RDWR | O_CLOEXEC | (b->t->b & DIRECT ? O_DIRECT : 0));
	if (b->fd[0] < 0) return no(b, SKIPPED, b->t->b & DIRECT && errno == EINVAL ? "this file system always goes through memory" : "its file: %s", strerror(errno));
	b->p[0] = pages(b, n);
	fill_random(b->p[0], n, 71);
	b->n[0] = b->disk_bytes / n;		/* how many places there are */
	b->n[1] = b->seed % b->n[0];
	if (!(b->t->b & (DIRECT | WRITE))) for (uint64_t at = 0; at < 8 * M; at += n) if (pread64(b->fd[0], b->p[0], n, (off64_t)at) < 0) return no(b, SKIPPED, "%s", strerror(errno));
	return OK;
}

static void disk_run(struct bench *b)
{
	size_t n = (size_t)b->t->a;
	int how = (int)b->t->b;
	uint32_t s = b->seed | 1;
	for (uint64_t l = b->loops; l; l--) {
		size_t places = how & (DIRECT | WRITE) ? b->n[0] : (size_t)(8 * M) / n;		/* the cached read stays in what's cached */
		b->n[1] = how & RANDOM ? rnd(&s) % places : (b->n[1] + 1) % places;
		uint64_t at = (uint64_t)b->n[1] * n;
		if (how & WRITE) {
			sign(b->p[0], n, at);
			if (pwrite64(b->fd[0], b->p[0], n, (off64_t)at) != (ssize_t)n || ((how & SYNC) && fdatasync(b->fd[0]))) b->sum |= 1;
		} else if (pread64(b->fd[0], b->p[0], n, (off64_t)at) != (ssize_t)n) b->sum |= 1;
		else if (!signed_right(b->p[0], n, at)) b->sum |= 2;
	}
	b->seed = s;
	/* Written into memory isn't written: the time until it's on the disk belongs to it. */
	if ((how & WRITE) && !(how & (DIRECT | SYNC)) && fdatasync(b->fd[0])) b->sum |= 1;
}

static enum state disk_check(struct bench *b)
{
	size_t n = (size_t)b->t->a;
	uint64_t at = (uint64_t)b->n[1] * n;
	if (b->sum & 1) return no(b, FAILED, "a read or write failed");
	if (b->sum & 2) return no(b, FAILED, "another block came back than was asked for");
	if (b->t->b & WRITE) {
		char *w = pages(b, n);
		if (pread64(b->fd[0], w, n, (off64_t)at) != (ssize_t)n || !same(w, b->p[0], n)) return no(b, FAILED, "what's on the disk isn't what was written");
	}
	return OK;
}

#define RATE(n, title, bytes, how, f) { "disk." n, "disk", title, MBS, bytes, (f) | DISK, bytes, how, 0, disk_prepare, disk_run, disk_check, NULL }
#define TIME(n, title, how, f) { "disk." n, "disk", title, MS, 1, (f) | DISK, BLOCK, how, 0, disk_prepare, disk_run, disk_check, NULL }

const struct test disk_tests[] = {
	RATE("read", "Reading, one after the other", BIG, DIRECT, QUICK), RATE("write", "Writing, one after the other", BIG, DIRECT | WRITE, QUICK),
	TIME("read.random", "Reading 4 KB somewhere in the file", DIRECT | RANDOM, QUICK), TIME("write.random", "Writing 4 KB somewhere in the file", DIRECT | WRITE | RANDOM, 0),
	RATE("read.cached", "Reading again what's in memory", BIG, 0, 0), RATE("write.cached", "Writing as programs do", BIG, WRITE, 0),
	TIME("write.sync", "Writing 4 KB and making sure of it", WRITE | RANDOM | SYNC, 0),
	{ 0 }
};
