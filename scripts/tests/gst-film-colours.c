/* SPDX-License-Identifier: GPL-2.0-or-later
 * gst-film-colours.c: rows of 4:2:0 film to 32 bits a pixel by GStreamer's AltiVec code (video-altivec.h of our patch) and by the C code it stands in for (reference.h, cut out of video-orc-dist.c).
 *   check [SEED] [ROUNDS]            the same bytes, in rows of every length from and to anywhere, with film's numbers and with any
 *   there                            whether the AltiVec code would be used on this processor
 *   time [WIDTH HEIGHT TIMES [OFF]]  how long both take for a picture; the rows begin OFF bytes after a cache line */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
typedef uint8_t guint8; typedef int16_t gint16; typedef size_t gsize; typedef int gboolean;
#define G_UNLIKELY(x) __builtin_expect(!!(x), 0)
#define DISABLE_ORC 1
#include "video-altivec.h"
typedef int8_t orc_int8;
typedef union { int16_t i; int8_t x2[2]; } orc_union16;
typedef union { int32_t i; float f; int16_t x2[2]; int8_t x4[4]; } orc_union32;
#define ORC_RESTRICT
#define ORC_CLAMP_SB(x) ((x) < -128 ? -128 : (x) > 127 ? 127 : (x))
#include "reference.h"

typedef void row(guint8 *, const guint8 *, const guint8 *, const guint8 *, int, int, int, int, int, int);
#define OURS(name, bgra) __attribute__((noinline)) static void name(guint8 *d, const guint8 *y, const guint8 *u, const guint8 *v, int a, int b, int c, int e, int f, int n) { gst_altivec_i420_line(d, y, u, v, a, b, c, e, f, n, bgra); }
OURS(ours_argb, 0)
OURS(ours_bgra, 1)

static double now(void) { struct timespec t; clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }

int main(int count, char **word)
{
	const char *what = count > 1 ? word[1] : "check";
	if (*what == 't' && what[1] == 'h') return !printf("%d\n", gst_altivec_is_there());
	if (*what == 'c') {
		static guint8 in[3][600], one[1400] __attribute__((aligned(32))), two[1400] __attribute__((aligned(32)));
		static const int film[5] = {298, 409, 516, -100, -208};
		int rounds = count > 3 ? atoi(word[3]) : 60000;
		srand(count > 2 ? atoi(word[2]) : 1);
		for (int r = 0; r < rounds; r++) {
			int n = 1 + rand() % 200, y = rand() % 17, u = rand() % 17, v = rand() % 17, to = 64 + (r & 1 ? 0 : 4 * (rand() % 17)), p[5];
			for (int i = 0; i < 5; i++) p[i] = r % 3 == 0 ? rand() % 65536 - 32768 : film[i] * (r % 3 == 1 ? 1 : 38) + rand() % 32;
			for (int i = 0; i < 3; i++) for (int k = 0; k < 600; k++) in[i][k] = r % 5 ? rand() : rand() & 1 ? 255 : 0;
			for (int k = 0; k < 1400; k++) one[k] = two[k] = rand();      /* (what's beside the row has to stay) */
			(r & 2 ? reference_argb : reference_bgra)(one + to, in[0] + y, in[1] + u, in[2] + v, p[0], p[1], p[2], p[3], p[4], n);
			(r & 2 ? ours_argb : ours_bgra)(two + to, in[0] + y, in[1] + u, in[2] + v, p[0], p[1], p[2], p[3], p[4], n);
			if (!memcmp(one, two, sizeof one)) continue;
			int k = 0; while (one[k] == two[k]) k++;
			printf("round %d differs: %d pixels from %d, %d and %d to %d, at byte %d: %d instead of %d\n", r, n, y, u, v, to, k - to, two[k], one[k]); return 1;
		}
		printf("%d rows: the same\n", rounds); return 0;
	}
	int w = count > 2 ? atoi(word[2]) : 640, h = count > 3 ? atoi(word[3]) : 360, times = count > 4 ? atoi(word[4]) : 48, off = count > 5 ? atoi(word[5]) : 0, line = (w + 31) & ~31; guint8 *from[4], *to[4];
	for (int i = 0; i < 4; i++) {
		from[i] = aligned_alloc(32, line * h * 2); to[i] = (guint8 *)aligned_alloc(32, (w * 4 * h + 127) & ~31) + off;
		for (int k = 0; k < line * h * 2; k++) from[i][k] = rand();
		memset(to[i], 1, w * 4 * h);
	}
	for (int ours = 0; ours < 2; ours++) {
		double t = now();
		for (int f = 0; f < times; f++) for (int i = 0; i < h; i++) {
			const guint8 *y = from[f & 3], *u = y + line * h + (i >> 1) * (line / 2);
			(ours ? ours_argb : reference_argb)(to[f & 3] + i * w * 4, y + i * line, u, u + line * h / 4, 298 * 38, 409 * 38, 516 * 38, -100 * 38, -208 * 38, w);
		}
		printf("%-8s %.2f ms for a picture of %dx%d\n", ours ? "AltiVec:" : "C:", (now() - t) / times, w, h);
	}
	return 0;
}
