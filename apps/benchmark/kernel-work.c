/* SPDX-License-Identifier: GPL-2.0-or-later */
/* What the kernel works out by itself: a hash and a cipher (asked for through its AF_ALG sockets, so any user can), and pages packed into memory and
 * out of it again, which is what it does with zram when memory runs short. */
#define _GNU_SOURCE
#include "bench.h"

#include <errno.h>
#include <linux/if_alg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <unistd.h>

#define K 1024L
enum { SHA256, AES };

/* ---- Hash and cipher ---- */

static int ask(int op, const void *in, size_t n, int decrypt)
{
	union { struct cmsghdr align; char b[CMSG_SPACE(4) + CMSG_SPACE(4 + 16)]; } c;
	struct iovec v = { (void *)(uintptr_t)in, n };
	struct msghdr m = { .msg_iov = &v, .msg_iovlen = 1, .msg_control = c.b, .msg_controllen = sizeof c.b };
	uint32_t what = decrypt ? ALG_OP_DECRYPT : ALG_OP_ENCRYPT, sixteen = 16;
	memset(&c, 0, sizeof c);			/* the first block is mixed with zeros */
	struct cmsghdr *h = CMSG_FIRSTHDR(&m);
	h->cmsg_level = SOL_ALG; h->cmsg_type = ALG_SET_OP; h->cmsg_len = CMSG_LEN(4);
	memcpy(CMSG_DATA(h), &what, 4);
	h = CMSG_NXTHDR(&m, h);
	h->cmsg_level = SOL_ALG; h->cmsg_type = ALG_SET_IV; h->cmsg_len = CMSG_LEN(4 + 16);
	memcpy(CMSG_DATA(h), &sixteen, 4);
	return sendmsg(op, &m, 0) == (ssize_t)n;
}

static uint32_t word(const unsigned char *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

static enum state crypto_prepare(struct bench *b)
{
	struct sockaddr_alg a = { .salg_family = AF_ALG };
	size_t n = (size_t)b->t->a;
	int hash = b->t->b == SHA256;
	strcpy((char *)a.salg_type, hash ? "hash" : "skcipher");
	strcpy((char *)a.salg_name, hash ? "sha256" : "cbc(aes)");
	b->fd[0] = socket(AF_ALG, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
	if (b->fd[0] < 0 || bind(b->fd[0], (struct sockaddr *)&a, sizeof a)) return no(b, SKIPPED, "this kernel doesn't do it for programs: %s", strerror(errno));
	unsigned char key[16], block[16], out[16];
	for (int i = 0; i < 16; i++) { key[i] = (unsigned char)i; block[i] = (unsigned char)(i * 0x11); }
	if (!hash && setsockopt(b->fd[0], SOL_ALG, ALG_SET_KEY, key, 16)) return no(b, SKIPPED, "its key: %s", strerror(errno));
	b->fd[1] = accept4(b->fd[0], NULL, NULL, SOCK_CLOEXEC);
	if (b->fd[1] < 0) return no(b, SKIPPED, "%s", strerror(errno));
	b->p[0] = pages(b, n); b->p[1] = pages(b, n);
	fill_random(b->p[0], n, 97);
	if (hash) { b->golden = n == 64 * K ? 0x9f25d03du : 0xc988b540u; return OK; }		/* from tests/golden.py */
	/* FIPS 197's own example, appendix C.1 */
	static const unsigned char right[16] = { 0x69, 0xc4, 0xe0, 0xd8, 0x6a, 0x7b, 0x04, 0x30, 0xd8, 0xcd, 0xb7, 0x80, 0x70, 0xb4, 0xc5, 0x5a };
	if (!ask(b->fd[1], block, 16, 0) || read(b->fd[1], out, 16) != 16) return no(b, SKIPPED, "%s", strerror(errno));
	return memcmp(out, right, 16) ? no(b, FAILED, "its AES isn't AES") : OK;
}

static void crypto_run(struct bench *b)
{
	size_t n = (size_t)b->t->a;
	unsigned char h[32];
	for (uint64_t l = b->loops; l; l--) {
		if (b->t->b == SHA256) {
			if (send(b->fd[1], b->p[0], n, 0) != (ssize_t)n || read(b->fd[1], h, 32) != 32) b->sum ^= 1;
			b->sum += word(h) ^ word(h + 28);
		} else if (!ask(b->fd[1], b->p[0], n, 0) || read(b->fd[1], b->p[1], n) != (ssize_t)n) b->sum |= 1;
	}
}

static enum state crypto_check(struct bench *b)
{
	size_t n = (size_t)b->t->a;
	if (b->t->b == SHA256) return b->sum == (uint32_t)b->done * b->golden ? OK : no(b, FAILED, "the hash came out wrong");
	if (b->sum) return no(b, FAILED, "it refused");
	char *back = pages(b, n);		/* and what comes back is what went in */
	if (!ask(b->fd[1], b->p[1], n, 1) || read(b->fd[1], back, n) != (ssize_t)n) return no(b, FAILED, "it refused to turn it back");
	return same(back, b->p[0], n) ? OK : no(b, FAILED, "what it enciphered can't be read again");
}

/* ---- Pages packed into memory. Only where the first swap is zram: nothing's to be written to a disk for this. ---- */

enum { SWAP_PAGES = 512, PG = 4096 };

static long swapped(void)		/* KB of this process */
{
	char l[256];
	long n = -1;
	FILE *f = fopen("/proc/self/status", "r");
	while (f && fgets(l, sizeof l, f)) if (sscanf(l, "VmSwap: %ld", &n) == 1) break;
	if (f) fclose(f);
	return n;
}

static int first_swap(char *name, size_t n)
{
	char l[512], s[256];
	int best = -100000, p;
	FILE *f = fopen("/proc/swaps", "r");
	*name = 0;
	while (f && fgets(l, sizeof l, f)) if (sscanf(l, "%255s %*s %*s %*s %d", s, &p) == 2 && p > best) { best = p; snprintf(name, n, "%s", s); }
	if (f) fclose(f);
	return *name != 0;
}

static enum state swap_prepare(struct bench *b)
{
	char s[256];
	if (!first_swap(s, sizeof s)) return no(b, SKIPPED, "there's no swap here");
	if (strncmp(s, "/dev/zram", 9)) return no(b, SKIPPED, "the first swap here is a disk, not packed memory");
	unsigned char *m = b->p[0] = pages(b, SWAP_PAGES * PG);
	/* About as easy to pack as a program's memory: pieces of 16 bytes, two of three seen before in the same page */
	uint32_t r = 101;
	fill_random(m, SWAP_PAGES * PG, 103);
	for (long i = 0; i < SWAP_PAGES; i++) for (int k = 4; k < PG / 16; k++) if (rnd(&r) % 3) memcpy(m + i * PG + k * 16, m + i * PG + (long)(rnd(&r) % (uint32_t)k) * 16, 16);
	b->p[1] = malloc(SWAP_PAGES * PG);
	memcpy(b->p[1], m, SWAP_PAGES * PG);
	if (madvise(m, SWAP_PAGES * PG, MADV_PAGEOUT)) return no(b, SKIPPED, "this kernel doesn't do it when asked: %s", strerror(errno));
	if (swapped() < SWAP_PAGES * PG / 1024 / 2) return no(b, SKIPPED, "the kernel didn't pack it when asked");
	return OK;
}

static void swap_run(struct bench *b)
{
	volatile unsigned char *m = b->p[0];
	b->own_ns = 0;
	for (uint64_t l = b->loops; l; l--) {
		/* Written to, or a page that hasn't changed could be left packed as it was */
		uint64_t t0 = ticks();
		for (long i = 0; i < SWAP_PAGES; i++) (void)m[i * PG];
		uint64_t t1 = ticks();
		for (long i = 0; i < SWAP_PAGES; i++) m[i * PG + 5] = m[i * PG + 5];
		uint64_t t2 = ticks();
		if (madvise(b->p[0], SWAP_PAGES * PG, MADV_PAGEOUT)) b->sum |= 1;
		uint64_t t3 = ticks();
		b->own_ns += b->t->a ? ticks_ns(t3 - t2) : ticks_ns(t1 - t0);
	}
}

static enum state swap_check(struct bench *b)
{
	if (b->sum) return no(b, FAILED, "it refused");
	if (swapped() < SWAP_PAGES * PG / 1024 / 2) return no(b, SKIPPED, "the kernel stopped packing: its room may be full");
	return same(b->p[0], b->p[1], SWAP_PAGES * PG) ? OK : no(b, FAILED, "what was unpacked isn't what was packed");
}

const struct test work_tests[] = {
	{ "kernel.sha256", "kernel", "The kernel's SHA-256", MBS, 64 * K, BUSY, 64 * K, SHA256, 0, crypto_prepare, crypto_run, crypto_check, NULL },
	{ "kernel.sha256.4k", "kernel", "The kernel's SHA-256, 4 KB at a time", MBS, 4 * K, BUSY, 4 * K, SHA256, 0, crypto_prepare, crypto_run, crypto_check, NULL },
	{ "kernel.aes", "kernel", "The kernel's AES (CBC)", MBS, 32 * K, BUSY, 32 * K, AES, 0, crypto_prepare, crypto_run, crypto_check, NULL },
	{ "kernel.pack", "kernel", "A page packed into memory (zram)", US, SWAP_PAGES, BUSY, 1, 0, 0, swap_prepare, swap_run, swap_check, NULL },
	{ "kernel.unpack", "kernel", "A page unpacked again", US, SWAP_PAGES, BUSY, 0, 0, 0, swap_prepare, swap_run, swap_check, NULL },
	{ 0 }
};
