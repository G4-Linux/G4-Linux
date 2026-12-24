/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The NVIDIA driver's transfer buffers (nouveau_exa_scratch(), cut out of the patched driver by nouveau-transfer.sh) with a
 * stand-in for libdrm, the kernel and the card: commands are first collected, then handed over, then done, some time later. When
 * the card does one, the picture it was sent must still be there, and nothing may have been written over one it brought back.
 *   nouveau-transfer        (-DREAD_ONLY asks for the buffers the wrong way: it must fail) */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef int Bool;
typedef uint32_t CARD32;
#define TRUE 1
#define FALSE 0
#define NOUVEAU_BO_RD 1
#define NOUVEAU_BO_WR 2
#define NOUVEAU_BO_RDWR 3
#define NOUVEAU_BO_NOBLOCK 4
#define NOUVEAU_BO_GART 8
#define NOUVEAU_BO_MAP 16
#define NOUVEAU_ALIGN(v, a) (((v) + (a) - 1) & ~((a) - 1))

struct nouveau_bo { uint64_t size; void *map; int refs, access; };
struct timer { CARD32 (*f)(struct timer *, CARD32, void *); void *arg; CARD32 at; };
typedef struct timer *OsTimerPtr;
#define NOUVEAU_TRANSFERS 3
typedef struct {
	struct nouveau_bo *transfer[NOUVEAU_TRANSFERS];
	Bool transfer_used[NOUVEAU_TRANSFERS];
	int transfers;
	CARD32 transfer_offset;
	OsTimerPtr transfer_timer;
	Bool transfer_timed;
	void *client, *dev;
} *NVPtr;

static CARD32 now_ms;
static long memory = 1 << 18;           /* in pages of 4 KB: 1 GB */
static int made, alive, most, freed_map;

/* What the card has been told: the first DONE are done, up to HANDED handed over, the rest only collected */
static struct job { struct nouveau_bo *bo; int off, size, writes; unsigned char mark; } job[1 << 16];
static int jobs, handed, done, bad;

static long fake_sysconf(int what) { return what == _SC_PHYS_PAGES ? memory : 4096; }
#define sysconf fake_sysconf

static void nouveau_bo_ref(struct nouveau_bo *bo, struct nouveau_bo **p)
{
	struct nouveau_bo *old = *p;
	if (bo) bo->refs++;
	*p = bo;
	if (old && !--old->refs) { memset(old->map, 0xee, old->size); free(old->map); free(old); alive--; freed_map++; }
}

static int nouveau_bo_new(void *dev, int flags, int align, uint64_t size, void *c, struct nouveau_bo **p)
{
	(void)dev; (void)flags; (void)align; (void)c;
	struct nouveau_bo *bo = calloc(1, sizeof *bo);
	bo->size = size; bo->map = calloc(1, size); bo->refs = 1;
	*p = bo; made++;
	if (++alive > most) most = alive;
	return 0;
}

static void hand_over(void)
{
	for (; handed < jobs; handed++) job[handed].bo->access |= job[handed].writes ? NOUVEAU_BO_WR : NOUVEAU_BO_RD;
}

/* as libdrm 2.4.134 and the kernel do it */
static int nouveau_bo_wait(struct nouveau_bo *bo, uint32_t access, void *client)
{
	(void)client;
#ifdef READ_ONLY
	access &= ~NOUVEAU_BO_WR;
#endif
	for (int i = handed; i < jobs; i++) if (job[i].bo == bo) { hand_over(); break; }
	if (!(bo->access & NOUVEAU_BO_WR) && !(access & NOUVEAU_BO_WR)) return 0;
	for (int i = done; i < handed; i++) if (job[i].bo == bo && (job[i].writes || access & NOUVEAU_BO_WR)) return -EBUSY;
	bo->access = 0;
	return 0;
}
static int nouveau_bo_map(struct nouveau_bo *bo, uint32_t access, void *client) { return nouveau_bo_wait(bo, access, client); }

static OsTimerPtr TimerSet(OsTimerPtr t, int flags, CARD32 ms, CARD32 (*f)(OsTimerPtr, CARD32, void *), void *arg)
{
	(void)flags;
	if (!t) t = calloc(1, sizeof *t);
	t->f = f; t->arg = arg; t->at = now_ms + ms;
	return t;
}
static void TimerFree(OsTimerPtr t) { free(t); }

#include "scratch.inc"

static NVPtr nv;

static void pass(int ms)
{
	now_ms += ms;
	while (nv->transfer_timer && nv->transfer_timer->at && nv->transfer_timer->at <= now_ms) {
		OsTimerPtr t = nv->transfer_timer;
		CARD32 at = t->at, next = t->f(t, at, t->arg);
		t->at = next ? at + next : 0;
	}
}

static void card_does(int n)
{
	for (; n > 0 && done < handed; n--, done++) {
		struct job *j = &job[done];
		unsigned char *p = (unsigned char *)j->bo->map + j->off;
		if (j->writes) memset(p, j->mark, j->size);
		else for (int i = 0; i < j->size; i += 509) if (p[i] != j->mark) { bad++; break; }
		nouveau_bo_ref(NULL, &j->bo);
	}
	if (done == jobs) done = handed = jobs = 0;
}

static struct job *picture(int size, int writes)
{
	static unsigned char mark;
	struct job *j = &job[jobs];
	*j = (struct job){NULL, 0, size, writes, ++mark ? mark : ++mark};
	struct nouveau_bo *bo;
	if (nouveau_exa_scratch(nv, size, &bo, &j->off)) exit(2);
	if ((uint64_t)j->off + size > bo->size) { printf("FAIL: past the buffer's end\n"); exit(1); }
	if (!writes) memset((char *)bo->map + j->off, j->mark, size);
	nouveau_bo_ref(bo, &j->bo);
	jobs++;
	return j;
}

static void bring_back(int size)
{
	struct job j = *picture(size, 1);
	hand_over(); card_does(1 << 16);        /* (the driver waits for it) */
	unsigned char *p = (unsigned char *)nv->transfer[0]->map + j.off;
	for (int i = 0; i < size; i += 509) if (p[i] != j.mark) { bad++; break; }
}

static int failed;
static void ok(int good, const char *what, int n) { printf("%s: %s (%d)\n", good ? "ok" : "FAIL", what, n); failed += !good; }

int main(void)
{
	nv = calloc(1, sizeof *nv);

	for (int i = 0; i < 100; i++) { picture(2500000, 0); hand_over(); card_does(9); pass(340); }
	ok(made == 1, "a page scrolls: new buffers for 100 pictures of 2.5 MB", made);

	made = 0;
	for (int i = 0; i < 100; i++) { picture(2500000, 0); hand_over(); if (i > 1) card_does(1); pass(5); }
	ok(made <= 3, "the card is two pictures behind: new buffers for 100", made);
	card_does(1 << 16);

	pass(4000);
	ok(alive > 0, "4 seconds without a picture: buffers kept", alive);
	pass(6000);
	ok(alive == 0, "10 seconds without one: buffers kept", alive);
	ok(!nv->transfer_timed, "and nothing wakes the X server any more", nv->transfer_timed);

	made = most = 0;
	for (int i = 0; i < 100; i++) picture(2500000, 0);
	ok(alive <= 100, "a card that has stopped: a new one for each, as before", made);
	hand_over(); card_does(1 << 16);
	ok(alive == NOUVEAU_TRANSFERS, "and kept once it has gone on", alive);

	srand(27);
	for (int i = 0; i < 60000; i++) {
		int big = rand() % 3 == 0, size = big ? 500000 + rand() % 3000000 : 16384 + rand() % 60000;
		if (rand() % 8 == 0) bring_back(size); else picture(size, 0);
		if (rand() % 3 == 0) hand_over();
		if (rand() % 2 == 0) card_does(rand() % 6);
		if (jobs > 60) { hand_over(); card_does(1 << 16); }
		if (rand() % 500 == 0) pass(rand() % 12000);
	}
	ok(bad == 0, "60000 pictures of all sizes, there and back, the card now ahead, now behind: spoilt", bad);
	hand_over(); card_does(1 << 16);
	ok(alive <= NOUVEAU_TRANSFERS, "buffers after it", alive);

	picture(300000, 0);
	nouveau_exa_transfers_free(nv);
	ok(alive == 1, "the X server ends with a picture on its way: only that one's buffer stays", alive);
	hand_over(); card_does(1 << 16);
	ok(alive == 0 && !bad, "and goes when it has arrived", alive);

	memory = 94000; nv->transfers = 0; made = 0;            /* 384 MB, less the kernel's */
	for (int i = 0; i < 100; i++) { picture(2500000, 0); hand_over(); card_does(9); pass(340); }
	ok(made == 1 && alive == 1, "384 MB: one buffer, and used again", made);
	for (int i = 0; i < 9; i++) picture(2500000, 0);
	hand_over(); card_does(1 << 16);
	ok(alive == 1, "384 MB: never more than one kept", alive);
	nouveau_exa_transfers_free(nv);
	ok(alive == 0, "none left at the end", alive);
	free(nv);
	printf("%s\n", failed ? "FAILED" : "all right");
	return failed != 0;
}
