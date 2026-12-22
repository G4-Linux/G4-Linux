/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * What Music plays, kept for the last three seconds: one thread writes (the one that
 * plays), one reads (the one that draws). The writer never waits, locks or allocates; it
 * only copies and counts. The reader checks, after it has read, that the writer hasn't
 * come round and written over what it was reading, and gives up on that read if so.
 */
#include "vis.h"
#include <stdlib.h>
#include <string.h>

#define relaxed memory_order_relaxed

bool ring_init(Ring *r)
{
	memset(r, 0, sizeof *r);
	r->pcm = kern_alloc(RING_N * sizeof(uint32_t));
	return r->pcm != NULL;
}

void ring_free(Ring *r)
{
	free((void *)r->pcm);
	r->pcm = NULL;
}

void ring_mark(Ring *r, int64_t ns, uint32_t rate)
{
	uint32_t n = atomic_load_explicit(&r->marks, relaxed), i = n % MARKS;
	atomic_store_explicit(&r->mark[i].frame, atomic_load_explicit(&r->head, relaxed), relaxed);
	atomic_store_explicit(&r->mark[i].t_lo, (uint32_t)ns, relaxed);
	atomic_store_explicit(&r->mark[i].t_hi, (uint32_t)((uint64_t)ns >> 32), relaxed);
	atomic_store_explicit(&r->mark[i].rate, rate, relaxed);
	atomic_store_explicit(&r->marks, n + 1, memory_order_release);
}

void ring_write(Ring *r, const int16_t *s, uint32_t frames)
{
	uint32_t head = atomic_load_explicit(&r->head, relaxed);
	for (uint32_t i = 0; i < frames; i++, s += 2)
		atomic_store_explicit(&r->pcm[(head + i) & (RING_N - 1)], (uint32_t)(uint16_t)s[0] << 16 | (uint16_t)s[1], relaxed);
	atomic_store_explicit(&r->head, head + frames, memory_order_release);
}

void ring_jump(Ring *r)
{
	atomic_store_explicit(&r->floor, atomic_load_explicit(&r->marks, relaxed), relaxed);
	atomic_fetch_add_explicit(&r->epoch, 1, memory_order_release);
}

bool ring_frame_at(const Ring *r, int64_t ns, uint32_t *frame, uint32_t *rate)
{
	uint32_t n = atomic_load_explicit(&r->marks, memory_order_acquire);
	uint32_t have = n - atomic_load_explicit(&r->floor, relaxed);    /* (none from before a jump) */
	/* The newest mark at or before that time (the oldest few may be being written over). */
	for (uint32_t back = 1; back <= have && back < MARKS - 8; back++) {
		uint32_t i = (n - back) % MARKS;
		int64_t t = (int64_t)((uint64_t)atomic_load_explicit(&r->mark[i].t_hi, relaxed) << 32 |
				      atomic_load_explicit(&r->mark[i].t_lo, relaxed));
		if (t > ns)
			continue;
		uint32_t hz = atomic_load_explicit(&r->mark[i].rate, relaxed);
		int64_t on = (ns - t) * hz / 1000000000;
		if (!hz || on > RING_N)
			return false;
		*frame = atomic_load_explicit(&r->mark[i].frame, relaxed) + (uint32_t)on;
		*rate = hz;
		return atomic_load_explicit(&r->marks, memory_order_acquire) - n < 8;
	}
	return false;
}

bool ring_last(const Ring *r, int64_t *ns)
{
	uint32_t n = atomic_load_explicit(&r->marks, memory_order_acquire), i = (n - 1) % MARKS;
	if (n == atomic_load_explicit(&r->floor, relaxed))
		return false;
	*ns = (int64_t)((uint64_t)atomic_load_explicit(&r->mark[i].t_hi, relaxed) << 32 | atomic_load_explicit(&r->mark[i].t_lo, relaxed));
	return atomic_load_explicit(&r->marks, memory_order_acquire) - n < 8;
}

bool ring_read(const Ring *r, uint32_t first, uint32_t n, int16_t *out)
{
	uint32_t head = atomic_load_explicit(&r->head, memory_order_acquire);
	if ((int32_t)(head - (first + n)) < 0 || head - first > RING_N - 16384)
		return false;
	for (uint32_t i = 0; i < n; i++) {
		uint32_t f = atomic_load_explicit(&r->pcm[(first + i) & (RING_N - 1)], relaxed);
		*out++ = (int16_t)(f >> 16);
		*out++ = (int16_t)(f & 0xffff);
	}
	atomic_thread_fence(memory_order_acquire);
	/* (the writer may be up to one copy ahead of the head it has told of) */
	return atomic_load_explicit(&r->head, relaxed) - first <= RING_N - 8192;
}
