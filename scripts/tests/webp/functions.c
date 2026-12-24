/* SPDX-License-Identifier: GPL-2.0-or-later */
/* functions [ROUNDS] [SEED]: every AltiVec function of libwebp's decoder (forge/portage/patches/media-libs/libwebp)
 * against the plain C one: all alignments and lengths, random and extreme values. Whole buffers are compared, and each
 * lies between two pages that may not be touched. Built with the library's own objects by ../webp-altivec.sh. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <signal.h>
#include <unistd.h>
#include "src/dsp/dsp.h"
#include "src/dsp/lossless.h"
#include "src/dsp/lossless_common.h"
#include "src/webp/decode.h"
extern VP8CPUInfo VP8GetCPUInfo;
extern WebPUpsampleLinePairFunc WebPUpsamplers[];
#define SZ 16384
static uint32_t seed = 1; static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static uint8_t *area(void) { uint8_t *p = mmap(0, SZ + 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); mprotect(p, 4096, PROT_NONE); mprotect(p + 4096 + SZ, 4096, PROT_NONE); return p + 4096; }
static uint8_t *A, *B, *C, *D, *E, *F; static long tests, bad; static const char *now = "start"; static long na, nb;
static void fault(int n) { (void)n; printf("FAULT in or after %s (%ld %ld)\n", now, na, nb); _exit(3); }
/* kinds of content: noise, extremes, smooth, nearly flat */
static void fill(uint8_t *p, int n) { int k = rnd() % 5, v = rnd() & 255; for (int i = 0; i < n; i++) p[i] = k == 0 ? rnd() : k == 1 ? (rnd() & 1 ? 255 : 0) : k == 2 ? (v += (int)(rnd() % 7) - 3) < 0 ? (v = 0) : v > 255 ? (v = 255) : v : k == 3 ? v + (rnd() & 3) : (rnd() % 9 ? 255 : rnd()); }
static void same(const char *n, long a, long b, long c) { tests++; now = n; na = a; nb = b; if (memcmp(A, B, SZ)) { long i = 0; while (A[i] == B[i]) i++; if (bad++ < 20) printf("WRONG %s (%ld %ld %ld) at %ld: %d, should be %d\n", n, a, b, c, i, A[i], B[i]); memcpy(A, B, SZ); } }
static int pick(int n) { return rnd() % n; }
/* where a piece of n bytes with alignment a goes: against the beginning or the end, or anywhere */
static int place(int n, int unit) { int k = pick(3), room = (SZ - n) / unit; return unit * (k == 0 ? 0 : k == 1 ? room : pick(room + 1)); }

static VP8DecIdct2 t2[2]; static VP8DecIdct ac3[2], dc[2]; static VP8LumaFilterFunc lf[2][4]; static VP8ChromaFilterFunc cf[2][4];
static WebPUpsampleLinePairFunc up[2][MODE_LAST]; static VP8LPredictorAddSubFunc pa[2][16]; static VP8LProcessDecBlueAndRedFunc ag[2]; static VP8LTransformColorInverseFunc ci[2]; static VP8LConvertFunc cv[2][3];
static void (*mul[2])(uint8_t*, int, int, int, int); static int (*da[2])(const uint8_t*, int, int, int, uint8_t*, int); static void (*eg[2])(const uint32_t*, uint8_t*, int);
static void take(int k)
{
	VP8DspInit(); WebPInitUpsamplers(); VP8LDspInit(); WebPInitAlphaProcessing();
	t2[k] = VP8Transform; ac3[k] = VP8TransformAC3; dc[k] = VP8TransformDC; lf[k][0] = VP8VFilter16; lf[k][1] = VP8HFilter16; lf[k][2] = VP8VFilter16i; lf[k][3] = VP8HFilter16i; cf[k][0] = VP8VFilter8; cf[k][1] = VP8HFilter8; cf[k][2] = VP8VFilter8i; cf[k][3] = VP8HFilter8i;
	memcpy(up[k], WebPUpsamplers, sizeof up[k]); memcpy(pa[k], VP8LPredictorsAdd, sizeof pa[k]); ag[k] = VP8LAddGreenToBlueAndRed; ci[k] = VP8LTransformColorInverse; cv[k][0] = VP8LConvertBGRAToRGBA; cv[k][1] = VP8LConvertBGRAToRGB; cv[k][2] = VP8LConvertBGRAToBGR;
	mul[k] = WebPApplyAlphaMultiply; da[k] = WebPDispatchAlpha; eg[k] = WebPExtractGreen;
}
int main(int c, char **v)
{
	setvbuf(stdout, 0, _IONBF, 0); signal(SIGSEGV, fault); int rounds = c > 1 ? atoi(v[1]) : 2000; if (c > 2) seed = atoi(v[2]) | 1;
	take(0); VP8GetCPUInfo = NULL; take(1); int n = 0;
	n += t2[0] != t2[1]; n += ac3[0] != ac3[1]; n += dc[0] != dc[1]; for (int i = 0; i < 4; i++) n += (lf[0][i] != lf[1][i]) + (cf[0][i] != cf[1][i]); for (int i = 0; i < MODE_LAST; i++) n += up[0][i] != up[1][i]; for (int i = 0; i < 16; i++) n += pa[0][i] != pa[1][i];
	n += (ag[0] != ag[1]) + (ci[0] != ci[1]) + (mul[0] != mul[1]) + (da[0] != da[1]) + (eg[0] != eg[1]); for (int i = 0; i < 3; i++) n += cv[0][i] != cv[1][i]; printf("%d functions differ from the plain ones\n", n);
	A = area(); B = area(); C = area(); D = area(); E = area(); F = area();
	for (int r = 0; r < rounds; r++) {
		fill(A, SZ); memcpy(B, A, SZ); fill(C, SZ); fill(D, SZ); fill(E, SZ); fill(F, SZ);
		for (int k = 0; k < 8; k++) {	/* transforms: coefficients as an encoder makes them, up to the greatest a file can have, and at the limit */
			int16_t *in = (int16_t *)(C + place(64, 2)); static const int R[] = { 20, 300, 2040, 2199, 2202, 4096, 32767 }; int m = R[pick(7)], few = pick(3), two = pick(2), al = pick(4) ? 4 : 1; for (int i = 0; i < 32; i++) in[i] = few && pick(4) ? 0 : pick(4) ? pick(2 * m + 1) - m : pick(2) ? m : -m;
			int o = place(BPS * 3 + 8, al); t2[0](in, A + o, two); t2[1](in, B + o, two); same("transform", m, two, o & 15);
			dc[0](in, A + o); dc[1](in, B + o); same("dc", in[0], 0, o & 15); for (int i = 0; i < 16; i++) if (i != 0 && i != 1 && i != 4) in[i] = 0; ac3[0](in, A + o); ac3[1](in, B + o); same("ac3", m, 0, o & 15);
		}
		for (int k = 0; k < 4; k++) {	/* loop filters: 16 rows and columns, 4 more on the edges' other side */
			int st = pick(2) ? 16 * (1 + pick(20)) : 8 * (3 + pick(40)), al = pick(4) ? 16 : 1, t = pick(194), i = pick(64), h = pick(4), x = place(st * 20 + 24, al), p = x + 4 * st + (al == 16 ? 16 : 4); if (pick(3) == 0) t = 193; if (p + 15 * st + 16 > SZ || st < 24) continue;
			lf[0][k](A + p, st, t, i, h); lf[1][k](B + p, st, t, i, h); same(k == 0 ? "V16" : k == 1 ? "H16" : k == 2 ? "V16i" : "H16i", st, p & 15, t);
			int q = p + 8 * st; if (st >= 48) q = p + 24; if (k == 0 && q != p + 24) continue; if (q + 7 * st + 12 > SZ) continue;
			cf[0][k](A + p, A + q, st, t, i, h); cf[1][k](B + p, B + q, st, t, i, h); same(k == 0 ? "V8" : k == 1 ? "H8" : k == 2 ? "V8i" : "H8i", st, p & 15, t);
		}
		for (int m = 0; m < MODE_YUV; m++) {	/* two lines of pixels */
			int bpp = m == MODE_RGB || m == MODE_BGR ? 3 : m == MODE_RGBA_4444 || m == MODE_RGB_565 || m == MODE_rgbA_4444 ? 2 : 4, len = 1 + pick(pick(2) ? 70 : 1500), uv = (len + 1) / 2, o = place(len * bpp, 1), o2 = (o + SZ / 2) % SZ, both = pick(4) != 0; if (o2 + len * bpp > SZ || abs(o - o2) < len * bpp) both = 0;
			const uint8_t *y = C + place(len, 1), *y2 = D + place(len, 1), *a = E + place(uv, 1), *b = F + place(uv, 1), *d = C + place(uv, 1), *e = D + place(uv, 1);
			for (int j = 0; j < 2; j++) up[j][m](y, both ? y2 : NULL, a, b, d, e, (j ? B : A) + o, both ? (j ? B : A) + o2 : NULL, len);
			same("upsample", m, len, o & 15);
		}
		for (int k = 0; k < 3; k++) {	/* alpha */
			int w = pick(200), h = 1 + pick(5), st = 4 * (w + pick(9)), al = pick(5) ? 4 : 1, o = place(st * h, al), first = pick(2); if (pick(2)) for (int i = 0; i < w * h; i++) A[o + 4 * i + (first ? 0 : 3)] = B[o + 4 * i + (first ? 0 : 3)] = 255;
			mul[0](A + o, first, w, h, st); mul[1](B + o, first, w, h, st); same("premultiply", w, first, o & 15);
			w = 1 + pick(200); st = 4 * (w + pick(9)); o = place(st * h, 1); int as = w + pick(9); const uint8_t *s = C + place(as * h, 1); if (pick(2)) memset(C, 255, SZ); if (pick(2)) C[pick(SZ)] = 254;
			int x = da[0](s, as, w, h, A + o, st), z = da[1](s, as, w, h, B + o, st); if (x != z) { printf("WRONG alpha answer %d %d\n", x, z); bad++; } same("dispatch", w, 0, o & 15);
			w = pick(300); o = place(w, 1); const uint32_t *g = (uint32_t *)(D + place(4 * w, 4)); eg[0](g, A + o, w); eg[1](g, B + o, w); same("green", w, 0, o & 15);
		}
		for (int k = 0; k < 16; k++) {	/* lossless: the pixel on the left and the row above with one more on each side */
			int w = 1 + pick(pick(2) ? 20 : 300), o = 4 + place(4 * w + 4, 4); const uint32_t *in = (uint32_t *)(C + place(4 * w, 4)), *u = (uint32_t *)(D + 4 + place(4 * w + 8, 4)); pa[0][k](in, u, w, (uint32_t *)(A + o)); pa[1][k](in, u, w, (uint32_t *)(B + o)); same("predictor", k, w, o & 15);
			if (k < 6) { int in_place = pick(2); o -= 4; const uint32_t *s0 = in_place ? (uint32_t *)(A + o) : in, *s1 = in_place ? (uint32_t *)(B + o) : in; ag[0](s0, w, (uint32_t *)(A + o)); ag[1](s1, w, (uint32_t *)(B + o)); same("add green", w, in_place, o & 15);
				VP8LMultipliers m = { rnd(), rnd(), rnd() }; ci[0](&m, s0, w, (uint32_t *)(A + o)); ci[1](&m, s1, w, (uint32_t *)(B + o)); same("color", w, in_place, o & 15); }
			if (k < 6) { int m = k % 3, b = m ? 3 : 4, p = place(w * b, 1); cv[0][m](in, w, A + p); cv[1][m](in, w, B + p); same("convert", m, w, p & 15); }
		}
	}
	printf("%ld comparisons, %ld wrong\n", tests, bad); return bad != 0;
}
