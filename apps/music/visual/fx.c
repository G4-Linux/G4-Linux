/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * The effects. Each paints the field (a small picture: smoke, colour, light) and may add an
 * overlay (triangles: whatever must be sharp). They're written for a 30th of a second a frame but
 * go by Frame.step, so a slower Mac shows the same thing less often, not more slowly.
 *
 *   Undertow         a tunnel of smoke, made by drawing each frame over the last, grown and turned
 *   Silk             ribbons turning in the light over dark, slow colour
 *   Phosphor         the sound's own wave, glowing: across, round, and left against right
 *   Harbour Lights   the spectrum as a lit skyline over water
 *   Skyrockets       fireworks, one to a beat
 *   Rose Window      a kaleidoscope
 *   Southern Lights  the aurora over the Southern Alps and a still lake, the Cross above
 *   Paua             the colours of the paua's shell, rippling out from each beat
 *   Rain on the Lake quiet rings and drifting lights, for slow music
 */
#include "vis.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define PI 3.14159265f
#define TAU 6.2831853f

static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static float mixf(float a, float b, float t) { return a + (b - a) * t; }
static float smooth(float t) { t = clampf(t, 0, 1); return t * t * (3 - 2 * t); }
static Rgb scale(Rgb c, float k) { return (Rgb){c.r * k, c.g * k, c.b * k}; }
static Rgb mixc(Rgb a, Rgb b, float t) { return (Rgb){mixf(a.r, b.r, t), mixf(a.g, b.g, t), mixf(a.b, b.b, t)}; }

static uint32_t seed = 88172645u;
static float rnd(void)
{
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return (float)(seed >> 8) / 16777216.0f;
}
static float rnd2(void) { return rnd() * 2 - 1; }

/* Sine by table: a turn is 1 */
static float sine[1025];
static float s1(float t)
{
	t = (t - floorf(t)) * 1024;
	int i = (int)t;
	return sine[i & 1023] + (sine[(i & 1023) + 1] - sine[i & 1023]) * (t - i);
}
static float c1(float t) { return s1(t + 0.25f); }

/* ---- Colour ---- */

static Rgb ring[256];

/* From OKLab: colours as light as one another whatever their hue */
static Rgb oklch(float L, float C, float turn)
{
	for (;; C *= 0.94f) {
		float a = C * cosf(turn * TAU), b = C * sinf(turn * TAU);
		float l = L + 0.3963377774f * a + 0.2158037573f * b, m = L - 0.1055613458f * a - 0.0638541728f * b;
		float s = L - 0.0894841775f * a - 1.2914855480f * b;
		l = l * l * l, m = m * m * m, s = s * s * s;
		float c[3] = {4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s, -1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s,
			      -0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s};
		float lo = fminf(c[0], fminf(c[1], c[2])), hi = fmaxf(c[0], fmaxf(c[1], c[2]));
		if ((lo < -0.002f || hi > 1.002f) && C > 0.01f)
			continue;
		for (int i = 0; i < 3; i++)
			c[i] = powf(clampf(c[i], 0, 1), 1 / 2.2f);
		return (Rgb){c[0], c[1], c[2]};
	}
}

static void prepare(void)
{
	static bool done;
	if (done)
		return;
	done = true;
	for (int i = 0; i <= 1024; i++)
		sine[i] = sinf(TAU * i / 1024);
	for (int i = 0; i < 256; i++)
		ring[i] = oklch(0.72f, 0.21f, i / 256.0f);
}

Rgb hue(float turn, float light)
{
	prepare();
	return scale(ring[(int)((turn - floorf(turn)) * 256) & 255], light);
}

typedef struct { float at; float r, g, b; } Stop;

/* A palette through these colours (positions 0..1; round to the first again) */
static void palette(uint32_t *pal, const Stop *s, int n)
{
	for (int i = 0; i < PAL_N; i++) {
		float t = (float)i / PAL_N;
		int k = 0;
		while (k + 1 < n && s[k + 1].at <= t)
			k++;
		const Stop *a = &s[k], *b = &s[(k + 1) % n];
		float end = k + 1 < n ? b->at : 1 + s[0].at, f = smooth((t - a->at) / (end - a->at));
		int r = (int)(255 * mixf(a->r, b->r, f) + 0.5f), g = (int)(255 * mixf(a->g, b->g, f) + 0.5f), l = (int)(255 * mixf(a->b, b->b, f) + 0.5f);
		pal[i] = (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)l;
	}
}

/* ---- The maps the kernels take ---- */

static int32_t wmap[33 * 33 * 2];
static uint16_t phase[65 * 65];
static int16_t light[65 * 65];
static uint32_t pal_a[PAL_N], pal_b[PAL_N];

/* A point of the warp's map: where this node's colour comes from, in the overlay's measure */
static int32_t *map_to(int32_t *m, const Frame *f, float x, float y)
{
	float u = (x / f->aspect + 1) * 0.5f * f->w - 0.5f, v = (y + 1) * 0.5f * f->h - 0.5f;
	*m++ = (int32_t)(clampf(u, 0, f->w - 2) * 65536);
	*m++ = (int32_t)(clampf(v, 0, f->h - 2) * 65536);
	return m;
}

/* Where a node is: pixel centres, so a map that moves nothing copies exactly */
static float node_x(const Frame *f, int px) { return ((px + 0.5f) / f->w * 2 - 1) * f->aspect; }
static float node_y(const Frame *f, int px) { return (px + 0.5f) / f->h * 2 - 1; }

/* What stays from one frame to the next, for this long a frame */
static int16_t keep(float per_frame, float step) { return (int16_t)(32767 * powf(per_frame, step)); }

/* The rim black, so what is drawn in from outside is dark, not smeared */
static void black_rim(uint32_t *px, int w, int h)
{
	memset(px, 0, w * 4);
	memset(px + (h - 1) * w, 0, w * 4);
	memset(px + (h - 2) * w, 0, w * 4);
	for (int y = 0; y < h; y++)
		px[y * w] = px[y * w + w - 1] = px[y * w + w - 2] = 0;
}

/* Things drawn into the field itself: a small overlay in the scratch space */
static Overlay ink_new(const Frame *f)
{
	return (Overlay){.v = f->tmp, .cap = 6000, .gain = 1};
}
static void ink_down(const Frame *f, Overlay *o)
{
	ov_paint(o->v, o->n, f->px, f->w, f->w, f->h, f->aspect);
	o->n = 0;
}

/* ---- Undertow ---- */

static struct {
	float spin, cx, cy, flare, flare_at, turn;
	int arms;
	float pts[128 * 2];
	Rgb col[128];
	int n;
} U;

static void undertow_start(void)
{
	prepare();
	U.spin = rnd() < 0.5f ? -1 : 1;
	U.arms = 3 + (int)(rnd() * 3);
	U.flare = 0;
	U.turn = rnd();
}

static void undertow_field(Frame *f)
{
	const Heard *a = f->a;
	float t = f->t, st = f->step;
	U.cx = 0.34f * s1(t * 0.043f) + 0.10f * s1(t * 0.117f);
	U.cy = 0.24f * s1(t * 0.057f + 0.3f) + 0.08f * s1(t * 0.131f);
	float grow = (0.020f + 0.030f * a->bass * f->punch) * st;
	float turn = U.spin * (0.016f * s1(t * 0.031f) + 0.010f) * st;
	int32_t *m = wmap;
	for (int y = 0; y <= f->h; y += WARP_CELL)
		for (int x = 0; x <= f->w; x += WARP_CELL) {
			float dx = node_x(f, x) - U.cx, dy = node_y(f, y) - U.cy, r = sqrtf(dx * dx + dy * dy);
			float lobes = s1(atan2f(dy, dx) / TAU * U.arms + t * 0.06f + r * 0.35f);
			float s = 1 - grow * (1 + 0.55f * lobes), w = turn * (1.5f - r) + 0.010f * st * s1(r * 0.8f - t * 0.11f);
			m = map_to(m, f, U.cx + (dx - dy * w) * s, U.cy + (dy + dx * w) * s);
		}
	/* What fades last goes round: trails turn from colour to colour as they go out */
	int16_t gain[3];
	for (int i = 0; i < 3; i++)
		gain[i] = keep(0.968f + 0.022f * s1(t * 0.037f + i / 3.0f), st);
	K->warp(f->px, f->was, f->w, f->h, wmap, gain, (int)(50 * st));

	/* The ring the sound makes */
	int n = U.n = f->level > 1 ? 120 : 80;
	float rad = 0.17f + 0.07f * a->bass;
	for (int i = 0; i < n; i++) {
		float u = (float)i / n, join = smooth(fminf(u, 1 - u) * 8);     /* (its ends meet) */
		int k = i * (WAVE - 1) / n;
		float w = (a->wave[0][k] + a->wave[1][k]) * 0.5f * join, r = rad * (1 + 0.95f * w);
		float an = u + t * 0.05f * U.spin;
		U.pts[i * 2] = U.cx + r * c1(an);
		U.pts[i * 2 + 1] = U.cy + r * s1(an);
		float arm = 0.5f + 0.5f * s1(u * U.arms + t * 0.05f);
		arm = 0.16f + 0.84f * arm * arm;
		U.col[i] = hue(U.turn + t * 0.021f + 0.16f * s1(u + t * 0.03f) + (arm > 0.4f ? 0 : 0.30f), arm * (0.25f + 0.75f * a->level));
	}
	Overlay o = ink_new(f);
	o.gain = 0.52f * fminf(st, 1.5f);
	ov_line(&o, U.pts, U.col, n, 0.020f + 0.016f * a->bass, true);
	/* Lights that circle it, each with a part of the spectrum */
	for (int i = 0; i < U.arms * 2; i++) {
		float b = a->band[4 + i * 32 / (U.arms * 2)], an = (float)i / (U.arms * 2) - t * 0.071f * U.spin;
		float r = 0.40f + 0.12f * s1(t * 0.09f + i * 0.37f);
		ov_dot(&o, U.cx + r * c1(an), U.cy + r * s1(an), 0.05f + 0.10f * b, hue(U.turn + 0.45f + t * 0.021f + i * 0.05f, b * b * 0.8f));
	}
	if (a->on_beat) {
		U.flare = f->punch;
		U.flare_at = rnd();
	}
	if (U.flare > 0.05f) {
		for (int i = 0; i < U.arms; i++) {
			float an = U.flare_at + (float)i / U.arms, r = rad * 0.9f;
			ov_dot(&o, U.cx + r * c1(an), U.cy + r * s1(an), 0.13f * U.flare + 0.03f, hue(U.turn + 0.62f + t * 0.021f, 0.55f * U.flare));
		}
		U.flare *= powf(0.72f, st);
	}
	ink_down(f, &o);
	black_rim(f->px, f->w, f->h);
}

static void undertow_over(Frame *f)
{
	for (int i = 0; i < U.n; i++)
		U.col[i] = mixc(U.col[i], (Rgb){1, 1, 1}, 0.30f);
	ov_line(f->o, U.pts, U.col, U.n, 0.0055f, true);
}

/* ---- Silk ---- */

static struct { float turn, amp[6], sway; } S;

static void silk_start(void)
{
	prepare();
	S.turn = rnd();
	memset(S.amp, 0, sizeof S.amp);
}

static void silk_colours(float turn)
{
	Rgb a = hue(turn, 1), b = hue(turn + 0.12f, 1), c = hue(turn - 0.14f, 1);
	const Stop s[] = {{0, a.r * .03f, a.g * .03f, a.b * .05f}, {.22f, b.r * .40f, b.g * .38f, b.b * .46f}, {.36f, b.r * .12f, b.g * .12f, b.b * .17f},
			  {.60f, c.r * .46f, c.g * .40f, c.b * .50f}, {.80f, a.r * .10f, a.g * .10f, a.b * .14f}};
	palette(pal_a, s, 5);
}

static void silk_field(Frame *f)
{
	const Heard *a = f->a;
	float t = f->t;
	silk_colours(S.turn + t * 0.012f);
	S.sway += f->dt * (0.05f + 0.10f * a->mid);
	int i = 0;
	for (int y = 0; y <= f->h; y += SHADE_CELL)
		for (int x = 0; x <= f->w; x += SHADE_CELL, i++) {
			float X = node_x(f, x), Y = node_y(f, y);
			float u = X * 0.42f + 0.16f * s1(Y * 0.5f + S.sway), v = Y * 0.5f + 0.18f * s1(X * 0.37f - S.sway * 0.7f);
			float p = 0.32f * s1(u + 0.3f * s1(v * 0.9f + t * 0.02f)) + 0.30f * s1(v * 1.3f - t * 0.027f + u * 0.4f) + S.sway * 0.8f;
			phase[i] = (uint16_t)(int32_t)(p * 65536);
			light[i] = (int16_t)(32767 * clampf(0.62f + 0.30f * a->level - 0.22f * (X * X * 0.4f + Y * Y), 0.12f, 1));
		}
	K->shade(f->px, f->w, f->w, f->h, phase, light, pal_a, false);
}

static void silk_over(Frame *f)
{
	const Heard *a = f->a;
	float t = f->t;
	int count = f->level > 1 ? 5 : 4, parts = f->level > 1 ? 44 : 30;
	float rim[2][45 * 2];
	Rgb rc[45];
	for (int j = 0; j < count; j++) {
		float want = 0;
		for (int b = j * 7; b < j * 7 + 8; b++)
			want = fmaxf(want, a->band[b]);
		S.amp[j] += (want - S.amp[j]) * (1 - powf(want > S.amp[j] ? 0.72f : 0.93f, f->step));
		float amp = S.amp[j], q[5][4];
		Rgb c[2][4];
		float across[4] = {-1, -0.36f, 0.36f, 1};
		for (int i = 0; i <= parts; i++) {
			float s = (float)i / parts * 2 - 1, x = s * f->aspect * 1.12f;
			float base = 0.40f * s1(x * 0.21f + t * 0.049f + j * 0.143f) + 0.20f * s1(x * 0.33f - t * 0.036f + j * 0.27f) + (j - (count - 1) * 0.5f) * 0.14f;
			int k = (int)((s + 1) * 0.5f * (WAVE - 9));
			float w = (a->wave[j & 1][k] + a->wave[j & 1][k + 4] + a->wave[j & 1][k + 8]) / 3;
			base += w * 0.10f * amp;
			float tw = x * 0.24f + t * 0.083f * (j & 1 ? -1 : 1) + j * 0.21f + 0.22f * s1(x * 0.15f - t * 0.05f + j * 0.4f);
			float wide = (0.075f + 0.155f * amp) * (0.8f + 0.2f * s1(x * 0.3f + j)), open = c1(tw), n = s1(tw);
			float slope = 0.40f * 0.21f * TAU * c1(x * 0.21f + t * 0.049f + j * 0.143f), len = 1 / sqrtf(1 + slope * slope);
			Rgb h = hue(S.turn + 0.46f + t * 0.012f + j * 0.075f + x * 0.045f, 1);
			float fade = 0.68f + 0.42f * amp;
			for (int e = 0; e < 4; e++) {
				float d = across[e] * wide * open;
				/* It curves across its width, so each strip catches the light at its own turn */
				float lit = n + across[e] * 0.45f, spec = powf(fabsf(s1(tw + across[e] * 0.07f + 0.02f)), 14);
				float shade_ = 0.22f + 0.62f * fabsf(lit) * (e == 0 || e == 3 ? 0.75f : 1);
				Rgb col = mixc(scale(h, shade_), (Rgb){1, 0.97f, 0.92f}, spec * 0.55f);
				float y = base + d * len, xx = x - d * slope * len;
				q[e][2] = xx;
				q[e][3] = y;
				c[1][e] = scale(col, fade);
			}
			if (i)
				for (int e = 0; e < 3; e++) {
					float p[8] = {q[e][0], q[e][1], q[e][2], q[e][3], q[e + 1][2], q[e + 1][3], q[e + 1][0], q[e + 1][1]};
					Rgb pc[4] = {c[0][e], c[1][e], c[1][e + 1], c[0][e + 1]};
					ov_quad(f->o, p, pc, 0.62f);
				}
			for (int e = 0; e < 2; e++) {
				rim[e][i * 2] = q[e * 3][2];
				rim[e][i * 2 + 1] = q[e * 3][3];
			}
			rc[i] = scale(mixc(h, (Rgb){1, 1, 1}, 0.35f), (0.20f + 0.5f * fabsf(n)) * fade);
			for (int e = 0; e < 4; e++) {
				q[e][0] = q[e][2];
				q[e][1] = q[e][3];
				c[0][e] = c[1][e];
			}
		}
		/* A hem of light along both edges (which also hides their steps) */
		ov_line(f->o, rim[0], rc, parts + 1, 0.0035f, false);
		ov_line(f->o, rim[1], rc, parts + 1, 0.0035f, false);
	}
}

/* ---- Phosphor ---- */

static struct { float turn, form, to; uint32_t beats; float pts[2][161 * 2]; Rgb col[2][161]; int n, had; } P;

static void phosphor_start(void)
{
	prepare();
	P.turn = rnd();
	P.form = P.to = (int)(rnd() * 3);
	P.beats = 0;
}

static void phosphor_field(Frame *f)
{
	const Heard *a = f->a;
	float t = f->t, st = f->step;
	P.beats += a->on_beat;
	if (P.beats >= 16 && fabsf(P.to - P.form) < 0.02f) {
		P.to += 1;
		P.beats = 0;
	}
	P.form += (P.to - P.form) * (1 - powf(0.93f, st));
	/* The glow drifts up and outwards like heat, turning a little */
	float grow = (0.010f + 0.016f * a->bass * f->punch) * st, turn = 0.008f * s1(t * 0.05f) * st;
	int32_t *m = wmap;
	for (int y = 0; y <= f->h; y += WARP_CELL)
		for (int x = 0; x <= f->w; x += WARP_CELL) {
			float X = node_x(f, x), Y = node_y(f, y);
			float wx = 0.006f * st * s1(Y * 0.9f + t * 0.13f), wy = 0.006f * st * s1(X * 0.8f - t * 0.11f);
			m = map_to(m, f, (X - Y * turn) * (1 - grow) + wx, (Y + X * turn) * (1 - grow) + wy);
		}
	int16_t gain[3];
	for (int i = 0; i < 3; i++)
		gain[i] = keep(0.940f + 0.030f * s1(P.turn + t * 0.02f + i / 3.0f), st);
	K->warp(f->px, f->was, f->w, f->h, wmap, gain, (int)(60 * st));

	/* Two traces, left and right, in one of three forms (0 across, 1 round, 2 one against the other) or between two */
	int n = P.n = f->level > 1 ? 161 : 97;
	int f0 = (int)floorf(P.form), f1 = f0 + 1;
	float mix = smooth(P.form - f0);
	for (int c = 0; c < 2; c++)
		for (int i = 0; i < n; i++) {
			float u = (float)i / (n - 1), xy[2][2];
			int k = (int)(u * (WAVE - 1));
			float w = a->wave[c][k], w2 = a->wave[!c][k];
			for (int g = 0; g < 2; g++) {
				int form = ((g ? f1 : f0) % 3 + 3) % 3;
				if (form == 0) {
					xy[g][0] = (u * 2 - 1) * f->aspect * 1.02f;
					xy[g][1] = (c ? 0.24f : -0.24f) * (1 + 0.3f * s1(t * 0.07f)) + w * 0.62f;
				} else if (form == 1) {
					float an = u + t * (c ? 0.03f : -0.03f), join = smooth(fminf(u, 1 - u) * 9);
					float r = (c ? 0.62f : 0.36f) + w * join * 0.42f;
					xy[g][0] = r * c1(an);
					xy[g][1] = r * s1(an);
				} else {
					int q = (k + 60) % WAVE;
					float x = w * 0.95f, y = (w2 * 0.45f + a->wave[c][q] * 0.75f) * 0.9f, an = t * 0.03f + c * 0.25f;
					/* (about a knot, so a sound with little in it draws that, not a bright spot) */
					x += 0.42f * s1(u * 2 + t * 0.05f) * smooth(fminf(u, 1 - u) * 9);
					y += 0.30f * s1(u * 3 + c * 0.25f) * smooth(fminf(u, 1 - u) * 9);
					xy[g][0] = x * c1(an) - y * s1(an);
					xy[g][1] = x * s1(an) + y * c1(an);
				}
			}
			/* (halfway from where it was: quick, but it moves rather than flickers) */
			float x = mixf(xy[0][0], xy[1][0], mix), y = mixf(xy[0][1], xy[1][1], mix), go = f->fresh || n != P.had ? 1 : 1 - powf(0.80f, st);
			P.pts[c][i * 2] += (x - P.pts[c][i * 2]) * go;
			P.pts[c][i * 2 + 1] += (y - P.pts[c][i * 2 + 1]) * go;
			P.col[c][i] = hue(P.turn + t * 0.015f + c * 0.33f + u * 0.18f, 0.35f + 0.65f * a->level);
		}
	P.had = n;
	Overlay o = ink_new(f);
	o.gain = 0.42f * fminf(st, 1.5f);
	for (int c = 0; c < 2; c++)
		ov_line(&o, P.pts[c], P.col[c], n, 0.022f, false);
	ink_down(f, &o);
	black_rim(f->px, f->w, f->h);
}

static void phosphor_over(Frame *f)
{
	Rgb c[161];
	for (int k = 0; k < 2; k++) {
		for (int i = 0; i < P.n; i++)
			c[i] = scale(P.col[k][i], 0.28f);
		ov_line(f->o, P.pts[k], c, P.n, 0.020f, false);
		for (int i = 0; i < P.n; i++)
			c[i] = scale(mixc(P.col[k][i], (Rgb){1, 1, 1}, 0.6f), 0.85f);
		ov_line(f->o, P.pts[k], c, P.n, 0.0050f, false);
	}
}

/* ---- Harbour Lights ---- */

#define LAND 0.36f                      /* where the water begins */
static struct { float turn, v[BANDS], cap[BANDS], fall[BANDS]; float star[90][3]; } B;

static void harbour_start(void)
{
	prepare();
	B.turn = rnd();
	memset(B.v, 0, sizeof B.v);
	memset(B.cap, 0, sizeof B.cap);
	for (int i = 0; i < 90; i++) {
		B.star[i][0] = rnd2();
		B.star[i][1] = -1 + 1.2f * rnd() * rnd();
		B.star[i][2] = rnd();
	}
}

static void harbour_field(Frame *f)
{
	const Heard *a = f->a;
	float t = f->t;
	Rgb lo = hue(B.turn + t * 0.006f, 1), hi = hue(B.turn + 0.30f + t * 0.006f, 1);
	const Stop s[] = {{0, .010f, .012f, .035f}, {.35f, lo.r * .20f + .01f, lo.g * .16f + .01f, lo.b * .26f + .04f}, {.70f, mixf(lo.r, hi.r, .5f) * .55f, mixf(lo.g, hi.g, .5f) * .46f, mixf(lo.b, hi.b, .5f) * .55f},
			  {.93f, hi.r * .85f, hi.g * .80f, hi.b * .78f}, {.999f, hi.r * .85f, hi.g * .80f, hi.b * .78f}};
	palette(pal_a, s, 5);
	pal_a[PAL_N - 1] = pal_a[PAL_N - 2];
	for (int b = 0; b < BANDS; b++) {
		float up = a->band[b];
		B.v[b] += (up - B.v[b]) * (1 - powf(up > B.v[b] ? 0.58f : 0.92f, f->step));
		if (B.v[b] >= B.cap[b]) {
			B.cap[b] = B.v[b];
			B.fall[b] = 0;
		} else {
			B.fall[b] += f->dt * 0.9f;
			B.cap[b] = fmaxf(B.v[b], B.cap[b] - B.fall[b] * f->dt);
		}
	}
	/* The sky's glow over the lit part of the town, and again in the water */
	int i = 0;
	for (int y = 0; y <= f->h; y += SHADE_CELL)
		for (int x = 0; x <= f->w; x += SHADE_CELL, i++) {
			float X = node_x(f, x), Y = node_y(f, y), g = 0;
			float ripple = Y > LAND ? 0.05f * s1(Y * 5 - t * 0.35f) * (Y - LAND) : 0;
			float at = clampf((X / f->aspect + 1) * 0.5f + ripple, 0, 1) * (BANDS - 1);
			int k = (int)at;
			for (int d = -4; d <= 4; d++) {
				int q = k + d;
				float w = 1 - fabsf(at - q) / 5;
				if (q >= 0 && q < BANDS && w > 0)
					g += B.v[q] * w * 0.2f;
			}
			float d = Y < LAND ? (LAND - Y) / (0.35f + 1.15f * g) : (Y - LAND) / (0.2f + 0.5f * g);
			float glow = expf(-d * 1.5f) * (0.20f + 1.05f * g) * (Y < LAND ? 1 : 0.62f);
			float night = Y < LAND ? 0.05f + 0.13f * (Y + 1) / (1 + LAND) : 0.12f - 0.1f * (Y - LAND);
			phase[i] = (uint16_t)(65535 * clampf(night + glow, 0, 0.94f));
			light[i] = 32767;
		}
	K->shade(f->px, f->w, f->w, f->h, phase, light, pal_a, false);
}

static void harbour_over(Frame *f)
{
	const Heard *a = f->a;
	float t = f->t, pitch = 2 * f->aspect * 0.94f / BANDS, half = pitch * 0.36f;
	for (int i = 0; i < (f->level > 1 ? 90 : 50); i++) {
		float tw = 0.5f + 0.35f * s1(t * (0.2f + 0.5f * B.star[i][2]) + i * 0.37f) + 0.3f * a->hit * (i % 3 == 0);
		ov_star(f->o, B.star[i][0] * f->aspect, B.star[i][1], 0.010f + 0.010f * B.star[i][2], scale((Rgb){.8f, .88f, 1}, tw * 0.6f));
	}
	for (int b = 0; b < BANDS; b++) {
		float x = (b + 0.5f) * pitch - f->aspect * 0.94f, h = 0.012f + 1.18f * B.v[b];
		Rgb c = hue(B.turn + 0.04f + t * 0.006f + b * 0.0095f, 1), top = mixc(c, (Rgb){1, 1, 1}, 0.30f), foot = scale(c, 0.26f), mid = scale(c, 0.88f);
		/* a tower: dark at its foot, brighter towards the top, one side in shade */
		float y0 = LAND, y1 = LAND - h * 0.55f, y2 = LAND - h;
		float p[8] = {x - half, y1, x + half, y1, x + half, y0, x - half, y0};
		ov_quad(f->o, p, (Rgb[4]){mid, scale(mid, .72f), scale(foot, .7f), foot}, 1);
		float q[8] = {x - half, y2, x + half, y2, x + half, y1, x - half, y1};
		ov_quad(f->o, q, (Rgb[4]){top, scale(top, .72f), scale(mid, .72f), mid}, 1);
		/* its peak */
		float cy = LAND - 0.030f - 1.18f * B.cap[b];
		float r[8] = {x - half, cy - .011f, x + half, cy - .011f, x + half, cy, x - half, cy};
		Rgb k = scale(mixc(c, (Rgb){1, 1, 1}, 0.62f), 0.35f + 0.6f * smooth(B.cap[b] * 4));
		ov_quad(f->o, r, (Rgb[4]){k, k, k, k}, 1);
		/* and in the water: shorter, broken by ripples, fading as it comes nearer */
		int cuts = f->level > 1 ? 6 : 4;
		float deep = fminf(h * 0.62f, 1 - LAND);
		for (int s = 0; s < cuts; s++) {
			float u0 = (float)s / cuts, u1 = u0 + 0.80f / cuts, ya = LAND + 0.012f + deep * u0, yb = LAND + 0.012f + deep * u1;
			float dx = 0.010f * (0.3f + u0 * 2) * s1(ya * 3.1f - t * 0.42f + b * 0.045f);
			float w = half * (1 + 0.35f * u0), l0 = 0.62f * (1 - u0) * (1 - u0 * 0.5f), l1 = 0.62f * (1 - u1) * (1 - u1 * 0.5f);
			Rgb ca = scale(mixc(mid, top, u0), l0), cb = scale(mixc(mid, top, u1), l1);
			float g[8] = {x + dx - w, ya, x + dx + w, ya, x + dx + w, yb, x + dx - w, yb};
			ov_quad(f->o, g, (Rgb[4]){ca, ca, cb, cb}, 0);
		}
	}
	/* the shore */
	Rgb e = scale(hue(B.turn + 0.2f + t * 0.006f, 1), 0.30f + 0.25f * a->bass), dark = {0, 0, 0};
	float s[8] = {-f->aspect, LAND, 0, LAND, 0, LAND + .008f, -f->aspect, LAND + .008f}, u[8] = {0, LAND, f->aspect, LAND, f->aspect, LAND + .008f, 0, LAND + .008f};
	ov_quad(f->o, s, (Rgb[4]){dark, e, e, dark}, 0);
	ov_quad(f->o, u, (Rgb[4]){e, dark, dark, e}, 0);
}

/* ---- Skyrockets ---- */

#define SPARKS 620
typedef struct { float x, y, vx, vy, life, span, size, turn; uint8_t kind, white; } Spark;
static struct {
	Spark s[SPARKS];
	int next;
	float tx, ty, fuse, fuse_len, fx, fy, turn, glow, gx, gy, gturn;       /* the rocket on its way up, and the last burst's light */
	bool rocket;
	float star[110][3];
	int last_kind;
} R;

static void rockets_start(void)
{
	prepare();
	memset(&R, 0, sizeof R);
	R.turn = rnd();
	for (int i = 0; i < 110; i++) {
		R.star[i][0] = rnd2();
		R.star[i][1] = rnd2();
		R.star[i][2] = rnd();
	}
}

static Spark *spark(void)
{
	Spark *s = &R.s[R.next];
	R.next = (R.next + 1) % SPARKS;
	return s;
}

static void burst(const Frame *f, float x, float y, float power)
{
	int n = (int)((f->level > 1 ? 88 : f->level ? 60 : 40) * (0.55f + 0.45f * power));
	int kind = (R.last_kind + 1 + (int)(rnd() * 3)) % 4;
	R.last_kind = kind;
	R.turn += 0.13f + 0.2f * rnd();
	float two = rnd() < 0.5f ? 0.33f : 0.08f, tilt = rnd() * TAU, speed = (0.88f + 0.55f * power) * (kind == 2 ? 0.85f : 1);
	for (int i = 0; i < n; i++) {
		Spark *s = spark();
		float an = TAU * i / n + rnd2() * 0.05f, z, v = speed;
		s->kind = (uint8_t)kind;
		s->turn = R.turn;
		s->span = 1.25f + 0.5f * rnd();
		if (kind == 0) {                        /* a ball: evenly over a sphere, seen from the front */
			z = 1 - 2 * (i + 0.5f) / n;
			an = i * 2.39996f;
			v = speed * sqrtf(1 - z * z);
			s->turn += i % 3 == 0 ? two : 0;
		} else if (kind == 1) {                 /* a ring in a ring, leaning */
			v = speed * (i & 1 ? 1 : 0.55f);
			s->turn += i & 1 ? 0 : two;
		} else if (kind == 2) {                 /* a willow: gold, slow to fall and long to go out */
			v = speed * sqrtf(rnd()) * 1.05f;
			s->turn = 0.215f + 0.03f * rnd();
			s->span = 2.1f + 0.8f * rnd();
		} else {                                /* a star of five points */
			float u = 5.0f * i / n, w = fabsf(u - floorf(u) - 0.5f) * 2;
			v = speed * (0.45f + 0.62f * w * w);
			s->turn += two * (1 - w);
		}
		s->vx = v * cosf(an);
		s->vy = v * sinf(an);
		if (kind == 1) {
			float c = cosf(tilt), q = sinf(tilt), vx = s->vx, vy = s->vy * 0.45f;
			s->vx = vx * c - vy * q;
			s->vy = vx * q + vy * c;
		}
		s->x = x;
		s->y = y;
		s->life = 0;
		s->size = 0.022f + 0.010f * rnd();
		s->white = rnd() < 0.15f;
	}
	R.glow = 0.6f * power;
	R.gx = x;
	R.gy = y;
	R.gturn = R.turn;
}

static Rgb spark_colour(const Spark *s, float *size)
{
	float u = s->life / s->span, l = u < 0.08f ? u / 0.08f : (1 - u);
	l = l < 0 ? 0 : s->kind == 2 ? l : l * (1.6f - 0.6f * l);
	Rgb c = hue(s->turn, 1);
	float hot = expf(-u * 9);
	c = mixc(c, (Rgb){1, 0.96f, 0.88f}, s->white ? 0.7f : hot * 0.8f);
	*size = s->size * (0.6f + 0.4f * l);
	return scale(c, l * 0.95f);
}

static void rockets_field(Frame *f)
{
	const Heard *a = f->a;
	float t = f->t, st = f->step, dt = f->dt;
	/* Up it goes, to arrive with the next beat */
	if (a->on_beat) {
		float power = clampf(0.45f + 0.5f * a->bass, 0, 1) * mixf(0.6f, 1, f->punch);
		if (R.rocket && R.fuse / R.fuse_len > 0.6f)
			burst(f, R.tx, R.ty, power);
		else
			burst(f, rnd2() * f->aspect * 0.62f, -0.5f + 0.7f * rnd(), power);
		float wait = a->sure > 0.25f ? 60 / a->bpm : 0.9f;
		R.rocket = true;
		R.fuse = 0;
		R.fuse_len = wait;
		R.tx = (R.tx > 0 ? -1 : 1) * (0.08f + 0.62f * rnd()) * f->aspect;
		R.ty = -0.55f + 0.75f * rnd();
		R.fx = R.tx * 0.75f + rnd2() * 0.15f;
	} else if (a->on_hit && a->treble > 0.45f) {    /* a small one, for what falls between beats */
		int n = 14;
		float x = rnd2() * f->aspect * 0.8f, y = -0.75f + 0.8f * rnd(), h = rnd();
		for (int i = 0; i < n; i++) {
			Spark *s = spark();
			float an = TAU * i / n, v = 0.26f + 0.08f * rnd();
			*s = (Spark){x, y, v * cosf(an), v * sinf(an), 0, 0.7f, 0.013f, h, 0, i & 1};
		}
	}
	R.fuse += dt;
	if (R.fuse > R.fuse_len * 1.5f)
		R.rocket = false;
	float drag = powf(0.945f, st);
	for (int i = 0; i < SPARKS; i++) {
		Spark *s = &R.s[i];
		if (s->life >= s->span)
			continue;
		s->life += dt;
		s->vx *= drag;
		s->vy = s->vy * drag + (s->kind == 2 ? 0.34f : 0.26f) * dt;
		s->x += s->vx * dt;
		s->y += s->vy * dt;
	}
	/* Smoke and trails: drifting on the wind, thinning */
	int32_t *m = wmap;
	for (int y = 0; y <= f->h; y += WARP_CELL)
		for (int x = 0; x <= f->w; x += WARP_CELL) {
			float X = node_x(f, x), Y = node_y(f, y);
			m = map_to(m, f, X * (1 - 0.002f * st) - 0.0012f * st + 0.0016f * st * s1(Y * 0.7f + t * 0.05f), Y * (1 - 0.002f * st) - 0.0022f * st);
		}
	int16_t gain[3] = {keep(0.935f, st), keep(0.925f, st), keep(0.945f, st)};
	K->warp(f->px, f->was, f->w, f->h, wmap, gain, (int)(45 * st));
	Overlay o = ink_new(f);
	o.gain = 0.55f * fminf(st, 1.5f);
	for (int i = 0; i < SPARKS; i++) {
		const Spark *s = &R.s[i];
		if (s->life >= s->span)
			continue;
		float r;
		Rgb c = spark_colour(s, &r);
		ov_star(&o, s->x, s->y, r * 1.5f + 1.2f / f->h, c);
	}
	if (R.glow > 0.02f) {                   /* the burst lights the smoke about it */
		ov_dot(&o, R.gx, R.gy, 0.62f, hue(R.gturn, R.glow * 0.20f));
		R.glow *= powf(0.86f, st);
	}
	if (R.rocket && R.fuse < R.fuse_len) {
		float u = R.fuse / R.fuse_len, e = 1 - (1 - u) * (1 - u);
		ov_star(&o, mixf(R.fx, R.tx, e), mixf(1.05f, R.ty, e), 0.022f, (Rgb){1, .80f, .5f});
	}
	ink_down(f, &o);
	black_rim(f->px, f->w, f->h);
}

static void rockets_over(Frame *f)
{
	const Heard *a = f->a;
	/* The night behind: a deep blue, lighter low down, and its stars */
	Rgb hi = {.008f, .012f, .035f}, lo = {.050f, .035f, .105f};
	float A = f->aspect, p[8] = {-A, -1, A, -1, A, 1, -A, 1};
	ov_quad(f->o, p, (Rgb[4]){hi, hi, lo, lo}, 0);
	for (int i = 0; i < (f->level > 1 ? 110 : 60); i++) {
		float tw = 0.35f + 0.25f * s1(f->t * (0.1f + 0.4f * R.star[i][2]) + i * 0.29f) + 0.25f * a->treble * (i % 4 == 0);
		ov_star(f->o, R.star[i][0] * A, R.star[i][1], 0.007f + 0.009f * R.star[i][2], scale((Rgb){.85f, .9f, 1}, tw));
	}
	for (int i = 0; i < SPARKS; i++) {
		const Spark *s = &R.s[i];
		if (s->life >= s->span)
			continue;
		float r;
		Rgb c = spark_colour(s, &r);
		ov_star(f->o, s->x, s->y, r, c);
	}
}

/* ---- Rose Window ---- */

static struct {
	int16_t *map;
	int w, h, fold;
	float ang, in, turn, jewel[7][4];
	uint32_t *tex;
	float kick;
} W;

static void window_start(void)
{
	prepare();
	W.fold = 4 + 2 * (int)(rnd() * 3);              /* 4, 6 or 8: even, so one quarter makes the rest */
	W.w = 0;
	W.turn = rnd();
	W.kick = 0;
	for (int i = 0; i < 7; i++)
		for (int k = 0; k < 4; k++)
			W.jewel[i][k] = rnd();
	if (!W.map)
		W.map = kern_alloc(256 * 256 * 2 * sizeof(int16_t));
	if (!W.tex)
		W.tex = kern_alloc(KAL_STRIDE * (KAL + 16) * 4);
}

static void window_field(Frame *f)
{
	const Heard *a = f->a;
	float t = f->t, st = f->step;
	int qw = f->w / 2, qh = f->h / 2;
	if (!W.map || !W.tex)
		return;
	if (W.w != f->w || W.h != f->h) {
		W.w = f->w;
		W.h = f->h;
		int16_t *m = W.map;
		float sector = PI / W.fold;
		for (int y = 0; y < qh; y++)
			for (int x = 0; x < qw; x++) {
				float X = (x + 0.5f) / qh, Y = (y + 0.5f) / qh, r = sqrtf(X * X + Y * Y), an = atan2f(Y, X);
				an = fmodf(an, 2 * sector);
				if (an > sector)
					an = 2 * sector - an;
				/* (a little nearer at the middle: more to see there) */
				r = 62 * powf(r, 0.86f) * 64;
				*m++ = (int16_t)(r * cosf(an));
				*m++ = (int16_t)(r * sinf(an));
			}
	}
	/* The picture it looks at: glass of many colours, leaded, with lights behind */
	Rgb h0 = hue(W.turn + t * 0.011f, 1), h1 = hue(W.turn + 0.19f + t * 0.011f, 1), h2 = hue(W.turn + 0.45f + t * 0.011f, 1), h3 = hue(W.turn + 0.68f + t * 0.011f, 1);
	const Stop s[] = {{0, h0.r * .06f, h0.g * .05f, h0.b * .10f}, {.10f, h0.r * .75f, h0.g * .70f, h0.b * .78f}, {.20f, h1.r * .95f, h1.g * .95f, h1.b * .92f}, {.29f, h1.r * .22f, h1.g * .18f, h1.b * .25f},
			  {.38f, h2.r * .10f, h2.g * .08f, h2.b * .16f}, {.49f, h2.r * .85f, h2.g * .80f, h2.b * .85f}, {.57f, mixf(h2.r, 1, .5f), mixf(h2.g, 1, .5f), mixf(h2.b, 1, .5f)}, {.66f, h3.r * .80f, h3.g * .72f, h3.b * .78f},
			  {.80f, h3.r * .16f, h3.g * .12f, h3.b * .22f}, {.90f, h0.r * .34f, h0.g * .30f, h0.b * .42f}};
	palette(pal_a, s, 10);
	W.in += f->dt * (0.05f + 0.13f * a->mid);
	int i = 0;
	for (int y = 0; y <= KAL; y += SHADE_CELL)
		for (int x = 0; x <= KAL; x += SHADE_CELL, i++) {
			float u = (float)x / KAL, v = (float)y / KAL;   /* (whole turns, so its edges meet) */
			float p = 0.34f * s1(u + 0.20f * s1(v + W.in)) + 0.26f * s1(v * 2 + 0.12f * s1(u - W.in * 0.8f)) + 0.15f * s1(u + v - t * 0.05f) + 0.12f * a->bass * s1(u + v);
			phase[i] = (uint16_t)(int32_t)((p + W.in * 0.5f) * 65536);
			light[i] = (int16_t)(32767 * clampf(0.60f + 0.22f * s1(u - v + t * 0.07f) + 0.22f * a->level, 0, 1));
		}
	K->shade(W.tex, KAL_STRIDE, KAL, KAL, phase, light, pal_a, false);
	Overlay o = ink_new(f);
	for (int j = 0; j < 7; j++) {
		float b = a->band[2 + j * 5];
		float x = c1(W.jewel[j][0] + t * 0.03f * (W.jewel[j][1] + 0.3f)) * 0.7f, y = s1(W.jewel[j][2] + t * 0.037f * (W.jewel[j][3] + 0.3f)) * 0.7f;
		ov_dot(&o, x, y, 0.10f + 0.20f * b, hue(W.turn + W.jewel[j][1] + t * 0.02f, 0.15f + 0.70f * b));
	}
	ov_paint(o.v, o.n, W.tex, KAL_STRIDE, KAL, KAL, 1);
	for (int y = 0; y < KAL; y++)
		W.tex[y * KAL_STRIDE + KAL] = W.tex[y * KAL_STRIDE];
	memcpy(W.tex + KAL * KAL_STRIDE, W.tex, (KAL + 1) * 4);

	if (a->on_beat)
		W.kick = f->punch;
	W.kick *= powf(0.90f, st);
	W.ang += f->dt * (0.018f + 0.03f * a->treble + 0.09f * W.kick);
	float z = 0.95f + 0.22f * s1(t * 0.021f) - 0.07f * W.kick * a->bass;
	const int16_t m[4] = {(int16_t)(16000 * z * c1(W.ang)), (int16_t)(-16000 * z * s1(W.ang)), (int16_t)(16000 * z * s1(W.ang)), (int16_t)(16000 * z * c1(W.ang))};
	const int16_t at[2] = {(int16_t)(((int)(t * 230)) & 8191), (int16_t)((int)(4096 + 2600 * s1(t * 0.017f)) & 8191)};
	uint32_t *q = f->px + qh * f->w + qw;
	K->kaleido(q, f->w, qw, qh, W.map, m, at, W.tex);
	for (int y = 0; y < qh; y++) {
		uint32_t *row = f->px + (qh + y) * f->w;
		K->mirror(row, row + qw, qw);
		memcpy(f->px + (qh - 1 - y) * f->w, row, f->w * 4);
	}
}

static void window_over(Frame *f)
{
	/* Points of light set in the glass, the same in every pane */
	const Heard *a = f->a;
	int n = 2 * W.fold;
	for (int j = 0; j < (f->level > 1 ? 6 : 4); j++) {
		float b = a->band[5 + j * 6];
		float r = 0.16f + 0.17f * j + 0.05f * s1(f->t * 0.05f + j * 0.3f), off = 0.5f * PI / W.fold * (1 + 0.85f * s1(f->t * 0.031f * (1 + j * 0.2f) + j * 0.4f));
		Rgb c = scale(mixc(hue(W.turn + 0.3f + j * 0.11f + f->t * 0.011f, 1), (Rgb){1, 1, 1}, 0.45f), 0.12f + 0.75f * b);
		for (int i = 0; i < n; i++) {
			float an = (i / 2) * 2 * PI / W.fold + (i & 1 ? off : -off);
			ov_star(f->o, r * cosf(an), r * sinf(an), 0.018f + 0.040f * b, c);
		}
	}
	ov_dot(f->o, 0, 0, 0.16f + 0.10f * a->bass, scale(hue(W.turn + 0.2f + f->t * 0.011f, 1), 0.30f + 0.30f * a->bass));
}

/* ---- Southern Lights ---- */

#define SHORE 0.50f
#define MAX_COLS 512
#define RIDGE 65
static struct {
	float ridge[2][RIDGE], star[130][3], turn, wave_at, wave, drift, cool;
	float base[3][MAX_COLS], sum[3][MAX_COLS];
	uint16_t glow[3][256];
} A;

static float jag(float x, int k)        /* a mountain's edge: ridges on ridges */
{
	float v = 0, amp = 1, f = 1.3f;
	for (int o = 0; o < 5; o++, amp *= 0.5f, f *= 2.1f)
		v += amp * (1 - fabsf(2 * (x * f * 0.31f + k * 0.37f + o * 0.61f - floorf(x * f * 0.31f + k * 0.37f + o * 0.61f)) - 1) * 1.0f);
	return v / 1.94f;
}

static void aurora_start(void)
{
	prepare();
	A.turn = rnd() * 10;
	A.wave = 0;
	for (int k = 0; k < 2; k++)
		for (int i = 0; i < RIDGE; i++) {
			float x = (float)i / (RIDGE - 1) * 4 + k * 3.3f;
			float peak = expf(-powf((i - 40.0f) / 5, 2)) * 0.16f;           /* one stands above the rest */
			A.ridge[k][i] = k ? SHORE - 0.03f - 0.13f * jag(x * 1.4f, 5) : SHORE - 0.06f - 0.27f * jag(x * 1.5f, 2) - peak;
		}
	for (int i = 0; i < 130; i++) {
		A.star[i][0] = rnd2();
		A.star[i][1] = -1 + 1.45f * rnd();
		A.star[i][2] = rnd() * rnd();
	}
	for (int c = 0; c < 3; c++)
		for (int i = 0; i < 256; i++) {
			/* up from its lower edge: quick to brighten, long to fade */
			float u = i / 255.0f, v = u < 0.055f ? smooth(u / 0.055f) : expf(-(u - 0.055f) * (3.4f + c * 0.8f)) * (1 - smooth((u - 0.6f) / 0.4f));
			A.glow[c][i] = (uint16_t)(256 * v);
		}
}

static void aurora_field(Frame *f)
{
	const Heard *a = f->a;
	float t = f->t + A.turn;
	int w = f->w, h = f->h, shore = (int)((SHORE + 1) * 0.5f * h);
	A.drift += f->dt * (0.02f + 0.05f * a->mid);
	if (a->on_beat) {
		A.wave_at = -0.25f;
		A.wave = f->punch * (0.35f + 0.65f * a->bass);
	}
	A.wave_at += f->dt * 1.5f;
	A.wave *= powf(0.965f, f->step);
	/* Each curtain is a long line folded back and forth: where folds lie over one another it is brighter */
	const int curtains = f->level ? 3 : 2;
	for (int c = 0; c < curtains; c++) {
		float *sum = A.sum[c], *base = A.base[c];
		memset(sum, 0, sizeof(float) * w);
		memset(base, 0, sizeof(float) * w);
		int n = w * 3;
		float strength = (c == 0 ? 0.95f : c == 1 ? 0.62f : 0.45f) * (0.42f + 0.95f * (c == 0 ? a->bass : c == 1 ? a->mid : a->treble) + 0.25f * a->level);
		for (int i = 0; i < n; i++) {
			float s = (float)i / n * 1.5f - 0.25f, q = s * (1.1f + 0.35f * c);
			float x = s + 0.105f * s1(q * 1.7f + t * 0.021f + c * 0.31f) + 0.034f * s1(q * 5.3f - t * 0.047f + c * 0.7f);
			float y = 0.42f - c * 0.10f + 0.12f * s1(q * 0.9f + t * 0.017f + c * 0.4f) + 0.05f * s1(q * 2.9f - t * 0.033f + c);
			/* rays: fine, always moving along it */
			float ray = 0.62f + 0.24f * s1(s * 13.7f + A.drift * 2.1f + 0.4f * s1(s * 4.1f - A.drift)) + 0.20f * s1(s * 31.3f - A.drift * 3.7f + c);
			ray *= 0.70f + 0.50f * a->treble * s1(s * 47 + A.drift * 9) * 0.5f + 0.30f * s1(s * 1.3f - t * 0.05f + c * 0.3f);
			float d = (s - A.wave_at) * 5;
			ray *= 1 + 1.1f * A.wave * expf(-d * d);
			float at = x * w;
			int k = (int)floorf(at);
			float fr = at - k, v = fmaxf(ray, 0) * strength * 0.62f;
			if (k >= 0 && k < w - 1) {
				sum[k] += v * (1 - fr);
				sum[k + 1] += v * fr;
				base[k] += v * (1 - fr) * y;
				base[k + 1] += v * fr * y;
			}
		}
		/* Its foot runs smoothly, there and back, so folds hang together */
		float last = 0.4f, soft = 1 - powf(0.80f, 320.0f / w);
		for (int x = 0; x < w; x++)
			base[x] = last = sum[x] > 0.02f ? mixf(last, base[x] / sum[x], soft) : last;
		for (int x = w - 1; x >= 0; x--)
			base[x] = last = mixf(last, base[x], soft);
		last = sum[0];
		for (int x = 0; x < w; x++) {
			float v = (last + 2 * sum[x] + sum[x + 1 < w ? x + 1 : x]) * 0.25f;
			last = sum[x];
			sum[x] = v / (1 + 0.36f * v);
		}
	}
	/* Down the sky, a row at a time. The colours: green below, through teal and blue, to rose high up, which is
	 * what these southern latitudes mostly see */
	A.cool += (0.5f + 0.5f * s1(t * 0.013f) - A.cool) * 0.02f;
	int32_t pos[3][MAX_COLS], add[3][MAX_COLS];
	uint16_t amp[3][MAX_COLS];
	for (int c = 0; c < curtains; c++)
		for (int x = 0; x < w; x++) {
			float tall = (0.62f + 0.16f * c) * (0.75f + 0.45f * a->level) * (0.8f + 0.25f * fminf(A.sum[c][x], 1));
			add[c][x] = (int32_t)(65536 * 255 / (tall * shore));
			pos[c][x] = (int32_t)((A.base[c][x] + 0.36f) * shore) * add[c][x];
			amp[c][x] = (uint16_t)(256 * clampf(A.sum[c][x], 0, 1.6f));
		}
	static const float rose[3][3] = {{1.0f, 0.26f, 0.56f}, {0.85f, 0.22f, 0.75f}, {0.55f, 0.30f, 0.95f}};
	static const float leaf[3][3] = {{0.16f, 1.0f, 0.46f}, {0.14f, 0.92f, 0.66f}, {0.12f, 0.70f, 0.90f}};
	for (int y = 0; y < shore; y++) {
		uint32_t *px = f->px + y * w;
		float u = (float)y / shore;
		int sky[3] = {(int)(256 * (3 + 9 * u)), (int)(256 * (6 + 17 * u)), (int)(256 * (20 + 28 * u))};
		int col[3][256 / 16][3];
		for (int c = 0; c < curtains; c++)
			for (int i = 0; i < 16; i++) {
				float up = smooth((i / 15.0f - 0.10f + 0.12f * A.cool) * 1.7f);
				for (int k = 0; k < 3; k++)
					col[c][i][k] = (int)(255 * mixf(leaf[c][k], rose[c][k], up));
			}
		for (int x = 0; x < w; x++) {
			int r = sky[0], g = sky[1], b = sky[2];
			for (int c = 0; c < curtains; c++) {
				int32_t p = pos[c][x];
				pos[c][x] = p - add[c][x];
				if (p < 0 || p >= 256 << 16)
					continue;
				int i = p >> 16, v = A.glow[c][i] * amp[c][x] >> 8;
				const int *k = col[c][i >> 4], *n = col[c][(i >> 4) + (i < 240)];
				int e = i & 15;
				r += v * (k[0] * (16 - e) + n[0] * e) >> 4;
				g += v * (k[1] * (16 - e) + n[1] * e) >> 4;
				b += v * (k[2] * (16 - e) + n[2] * e) >> 4;
			}
			r >>= 8, g >>= 8, b >>= 8;
			px[x] = (uint32_t)(r > 255 ? 255 : r) << 16 | (uint32_t)(g > 255 ? 255 : g) << 8 | (uint32_t)(b > 255 ? 255 : b);
		}
	}
	/* The lake: the sky again, upside down, shaken by the wind, darker */
	int16_t dim[MAX_COLS + 8] __attribute__((aligned(16)));
	for (int y = shore; y < h; y++) {
		float d = (float)(y - shore) / (h - shore);
		int from = shore - 1 - (int)((y - shore) * 1.9f + 2.0f * s1(d * 4.2f - t * 0.31f) * (0.3f + 2 * d) + (1 - d) * 6);
		from = from < 0 ? 0 : from > shore - 1 ? shore - 1 : from;
		int shift = (int)lrintf(3.2f * d * s1(d * 6.5f + t * 0.27f) + 1.3f * s1(d * 15 - t * 0.6f));
		const uint32_t *src = f->px + from * w;
		uint32_t *dst = f->px + y * w;
		if (shift >= 0) {
			memcpy(dst + shift, src, (w - shift) * 4);
			for (int x = 0; x < shift; x++)
				dst[x] = src[0];
		} else {
			memcpy(dst, src - shift, (w + shift) * 4);
			for (int x = w + shift; x < w; x++)
				dst[x] = src[w - 1];
		}
		int16_t v = (int16_t)(32767 * (0.60f - 0.30f * d + 0.05f * s1(d * 9 - t * 0.4f)));
		for (int x = 0; x < w; x++)
			dim[x] = v;
		K->dim(dst, dim, w);
	}
}

static void aurora_over(Frame *f)
{
	const Heard *a = f->a;
	float A_ = f->aspect;
	for (int i = 0; i < (f->level > 1 ? 130 : 70); i++) {
		float tw = 0.45f + 0.25f * s1(f->t * (0.15f + 0.5f * A.star[i][2]) + i * 0.31f);
		ov_star(f->o, A.star[i][0] * A_, A.star[i][1], 0.007f + 0.011f * A.star[i][2], scale((Rgb){.86f, .92f, 1}, tw * (0.5f + 0.5f * A.star[i][2])));
	}
	/* The Southern Cross and its two Pointers */
	static const float cross[7][3] = {{0, .27f, 1}, {-.115f, .02f, .92f}, {.012f, -.115f, .8f}, {.105f, .065f, .55f}, {-.030f, .125f, .3f}, {-.40f, .27f, 1}, {-.30f, .22f, .85f}};
	for (int i = 0; i < 7; i++) {
		float tw = 0.85f + 0.12f * s1(f->t * 0.3f + i * 0.23f);
		Rgb c = i == 2 ? (Rgb){1, .74f, .52f} : (Rgb){.88f, .94f, 1};
		ov_star(f->o, 0.62f * A_ + cross[i][0], -0.62f + cross[i][1], 0.014f + 0.020f * cross[i][2], scale(c, tw * (0.55f + 0.45f * cross[i][2])));
	}
	/* The mountains, further and nearer, each with its likeness in the water; snow catching the light */
	for (int k = 0; k < 2; k++) {
		float glow = 0.35f + 0.65f * a->level;
		for (int i = 0; i + 1 < RIDGE; i++) {
			float x0 = ((float)i / (RIDGE - 1) * 2 - 1) * A_ * 1.01f, x1 = ((float)(i + 1) / (RIDGE - 1) * 2 - 1) * A_ * 1.01f;
			float y0 = A.ridge[k][i], y1 = A.ridge[k][i + 1], slope = clampf((y0 - y1) * 9, -1, 1);
			float s0 = clampf((SHORE - y0 - 0.15f) * 5, 0, 1), s1_ = clampf((SHORE - y1 - 0.15f) * 5, 0, 1), face = k ? 0 : 0.5f + 0.5f * slope;
			Rgb rock = k ? (Rgb){.004f, .010f, .018f} : (Rgb){.016f, .032f, .052f};
			Rgb snow = {.20f * glow, .42f * glow, .40f * glow};
			Rgb c0 = mixc(rock, snow, s0 * face), c1_ = mixc(rock, snow, s1_ * face);
			float mid = mixf(fmaxf(y0, y1), SHORE, 0.45f);
			float p[8] = {x0, y0, x1, y1, x1, mid, x0, mid}, q[8] = {x0, mid, x1, mid, x1, SHORE, x0, SHORE};
			ov_quad(f->o, p, (Rgb[4]){c0, c1_, rock, rock}, 1);
			ov_quad(f->o, q, (Rgb[4]){rock, rock, scale(rock, .6f), scale(rock, .6f)}, 1);
			float r0 = SHORE + (SHORE - y0) * 0.55f, r1 = SHORE + (SHORE - y1) * 0.55f;
			float w0 = 0.006f * s1(r0 * 7 + f->t * 0.2f + i * 0.13f);
			float g[8] = {x0, SHORE, x1, SHORE, x1, r1 + w0, x0, r0 + w0};
			Rgb deep = {.004f, .010f, .016f};
			ov_quad(f->o, g, (Rgb[4]){deep, deep, deep, deep}, k ? 0.85f : 0.6f);
		}
	}
}

/* ---- Paua ---- */

static struct { float turn, flow, ring[4][4]; int next; float gl[40][4]; } Q;

static void paua_start(void)
{
	prepare();
	Q.turn = rnd() * 20;
	for (int i = 0; i < 4; i++)
		Q.ring[i][2] = 99;
	for (int i = 0; i < 40; i++)
		for (int k = 0; k < 4; k++)
			Q.gl[i][k] = rnd();
	/* The shell's own colours: ink and deep blue, peacock, green, and flashes of violet, rose and gold; dark lines between */
	const Stop s[] = {{0, .010f, .030f, .085f}, {.055f, .02f, .20f, .46f}, {.12f, .02f, .55f, .66f}, {.17f, .30f, .92f, .74f}, {.20f, .02f, .30f, .38f}, {.235f, .01f, .06f, .16f},
			  {.30f, .05f, .22f, .58f}, {.37f, .34f, .26f, .80f}, {.43f, .86f, .42f, .74f}, {.47f, .30f, .12f, .40f}, {.50f, .02f, .05f, .15f},
			  {.57f, .01f, .34f, .45f}, {.64f, .05f, .72f, .56f}, {.69f, .62f, .93f, .52f}, {.73f, .06f, .42f, .34f}, {.765f, .01f, .08f, .14f},
			  {.83f, .03f, .30f, .66f}, {.89f, .14f, .66f, .90f}, {.93f, .60f, .72f, .95f}, {.965f, .05f, .16f, .36f}};
	palette(pal_a, s, 20);
	const Stop g[] = {{0, 0, 0, 0}, {.36f, 0, 0, 0}, {.46f, .22f, .08f, .30f}, {.50f, .72f, .55f, .62f}, {.54f, .10f, .30f, .34f}, {.64f, 0, 0, 0}};
	palette(pal_b, g, 6);
}

static void paua_field(Frame *f)
{
	const Heard *a = f->a;
	float t = f->t + Q.turn;
	Q.flow += f->dt * (0.020f + 0.055f * a->mid);
	if (a->on_beat) {
		float *r = Q.ring[Q.next];
		Q.next = (Q.next + 1) % 4;
		r[0] = rnd2() * f->aspect * 0.7f;
		r[1] = rnd2() * 0.7f;
		r[2] = 0;
		r[3] = f->punch * (0.4f + 0.6f * a->bass);
	}
	for (int i = 0; i < 4; i++)
		Q.ring[i][2] += f->dt * 0.95f;
	static uint16_t sheen[65 * 65];
	static int16_t bright[65 * 65];
	int i = 0;
	for (int y = 0; y <= f->h; y += SHADE_CELL)
		for (int x = 0; x <= f->w; x += SHADE_CELL, i++) {
			float X = node_x(f, x), Y = node_y(f, y);
			/* The shell's whorl: growth lines about a point off to one side, bent by slow folds */
			float bx = X + 0.22f * s1(Y * 0.34f + Q.flow * 0.9f) + 0.055f * s1(Y * 0.80f - Q.flow * 1.3f + X * 0.31f);
			float by = Y + 0.20f * s1(X * 0.29f - Q.flow * 0.8f) + 0.055f * s1(X * 0.76f + Q.flow * 1.1f + Y * 0.27f);
			float cx = bx + 1.35f, cy = by - 1.05f, r = sqrtf(cx * cx + cy * cy * 1.35f), push = 0;
			for (int k = 0; k < 4; k++) {
				const float *g = Q.ring[k];
				if (g[2] > 2.4f)
					continue;
				float dx = X - g[0], dy = Y - g[1], d = (sqrtf(dx * dx + dy * dy) - g[2]) * 4.2f;
				if (d > -2.5f && d < 2.5f)
					push += g[3] * expf(-d * d) * s1(d * 0.22f) * (1 - g[2] / 2.4f);
			}
			float folds = 0.17f * s1(bx * 0.7f + by * 0.5f + t * 0.023f) + 0.10f * s1(by * 1.3f - bx * 0.6f - t * 0.031f);
			float p = r * 0.78f + folds * 0.85f + push * 0.30f - Q.flow * 0.35f;
			phase[i] = (uint16_t)(int32_t)(p * 65536);
			float lamp = 0.62f + 0.26f * s1(folds * 2.6f + r * 0.3f + t * 0.02f) + 0.35f * push + 0.22f * a->level;
			light[i] = (int16_t)(32767 * clampf(lamp - 0.10f * (X * X * 0.5f + Y * Y), 0.10f, 1));
			sheen[i] = (uint16_t)(int32_t)((bx * 0.31f - by * 0.23f + folds * 1.7f + 0.04f * s1(r * 1.9f) + t * 0.031f) * 65536);
			bright[i] = (int16_t)(32767 * clampf(0.15f + 0.75f * a->treble + 0.6f * push, 0, 0.95f));
		}
	K->shade(f->px, f->w, f->w, f->h, phase, light, pal_a, false);
	K->shade(f->px, f->w, f->w, f->h, sheen, bright, pal_b, true);
}

static void paua_over(Frame *f)
{
	/* Glints */
	const Heard *a = f->a;
	for (int i = 0; i < (f->level > 1 ? 40 : 24); i++) {
		float *g = Q.gl[i], tw = s1(f->t * (0.10f + 0.16f * g[2]) + g[3]);
		if (tw <= 0)
			continue;
		float x = (g[0] * 2 - 1) * f->aspect, y = g[1] * 2 - 1;
		float l = tw * tw * tw * (0.15f + 0.85f * a->band[12 + i * 27 / 40]);
		ov_star(f->o, x, y, 0.014f + 0.030f * l, scale(mixc((Rgb){.70f, 1, .95f}, (Rgb){1, .78f, .95f}, g[2]), l));
	}
}

/* ---- Rain on the Lake ---- */

#define DROPS 9
static struct { float drop[DROPS][5], lamp[14][5], turn, flow; int next; float wait; } L;

static void rain_start(void)
{
	prepare();
	L.turn = 0.60f + 0.10f * rnd();
	for (int i = 0; i < DROPS; i++)
		L.drop[i][2] = 99;
	for (int i = 0; i < 14; i++)
		for (int k = 0; k < 5; k++)
			L.lamp[i][k] = rnd();
	L.wait = 0;
}

static void rain_field(Frame *f)
{
	const Heard *a = f->a;
	float t = f->t;
	L.flow += f->dt * (0.018f + 0.030f * a->level);
	L.wait -= f->dt;
	if ((a->on_hit || a->on_beat) && L.wait <= 0) {
		float *d = L.drop[L.next];
		L.next = (L.next + 1) % DROPS;
		d[0] = rnd2() * f->aspect * 0.85f;
		d[1] = rnd2() * 0.85f;
		d[2] = 0;
		d[3] = 0.45f + 0.55f * a->level;
		d[4] = rnd();
		L.wait = 0.32f;
	}
	for (int i = 0; i < DROPS; i++)
		L.drop[i][2] += f->dt;
	Rgb c = hue(L.turn + 0.05f * s1(t * 0.01f), 1), d = hue(L.turn - 0.10f + 0.05f * s1(t * 0.013f), 1);
	const Stop s[] = {{0, c.r * .02f, c.g * .05f, c.b * .10f}, {.30f, c.r * .06f, c.g * .16f, c.b * .26f}, {.46f, mixf(c.r, d.r, .5f) * .22f, mixf(c.g, d.g, .5f) * .38f, mixf(c.b, d.b, .5f) * .50f},
			  {.51f, d.r * .55f + .12f, d.g * .66f + .1f, d.b * .68f + .12f}, {.56f, mixf(c.r, d.r, .5f) * .20f, mixf(c.g, d.g, .5f) * .36f, mixf(c.b, d.b, .5f) * .48f}, {.74f, c.r * .05f, c.g * .13f, c.b * .24f}};
	palette(pal_a, s, 6);
	const Stop n2[] = {{0, 0, 0, 0}, {.40f, 0, 0, 0}, {.47f, d.r * .10f, d.g * .16f, d.b * .18f}, {.505f, d.r * .34f, d.g * .44f, d.b * .46f}, {.54f, d.r * .10f, d.g * .16f, d.b * .18f}, {.61f, 0, 0, 0}};
	palette(pal_b, n2, 6);
	static uint16_t net[65 * 65];
	/* Light through moving water: a net of bright lines where the surface bends it together, and rings running through */
	int i = 0;
	for (int y = 0; y <= f->h; y += SHADE_CELL)
		for (int x = 0; x <= f->w; x += SHADE_CELL, i++) {
			float X = node_x(f, x), Y = node_y(f, y), ring_ = 0;
			for (int k = 0; k < DROPS; k++) {
				const float *g = L.drop[k];
				if (g[2] > 5)
					continue;
				float dx = X - g[0], dy = Y - g[1], q = (sqrtf(dx * dx + dy * dy) - g[2] * 0.36f) * 7;
				if (q > -3 && q < 2)
					ring_ += g[3] * expf(-q * q * 0.6f) * c1(q * 0.36f) * (1 - g[2] / 5);
			}
			float u = X * 0.62f + 0.24f * s1(Y * 0.42f + L.flow) + 0.10f * s1(Y * 1.1f - L.flow * 1.4f), v = Y * 0.66f + 0.24f * s1(X * 0.38f - L.flow * 0.8f) + 0.10f * s1(X * 0.9f + L.flow * 1.2f);
			float n = 0.5f * s1(u + 0.15f * s1(v * 1.2f + L.flow)) + 0.5f * s1(v + 0.15f * s1(u * 1.3f - L.flow * 0.7f));
			phase[i] = (uint16_t)(65535 * clampf(0.5f + 0.40f * n + 0.16f * ring_, 0.02f, 0.98f));
			float n_ = 0.5f * s1(v * 1.25f + 0.17f * s1(u * 1.1f - L.flow * 1.3f) + 0.2f) - 0.5f * s1(u * 1.3f + 0.14f * s1(v * 1.4f + L.flow * 0.9f) + 0.4f);
			net[i] = (uint16_t)(65535 * clampf(0.5f + 0.42f * n_ + 0.12f * ring_, 0.02f, 0.98f));
			light[i] = (int16_t)(32767 * clampf(0.62f + 0.30f * a->level + 0.30f * ring_ - 0.16f * (X * X * 0.45f + Y * Y), 0.08f, 1));
		}
	K->shade(f->px, f->w, f->w, f->h, phase, light, pal_a, false);
	K->shade(f->px, f->w, f->w, f->h, net, light, pal_b, true);
}

static void rain_over(Frame *f)
{
	const Heard *a = f->a;
	float t = f->t;
	/* Lanterns adrift, out of focus */
	for (int i = 0; i < 14; i++) {
		float *l = L.lamp[i], life = l[3] + t * (0.012f + 0.012f * l[2]);
		life -= floorf(life);
		float x = ((l[0] + 0.05f * s1(t * 0.02f + l[4])) * 2 - 1) * f->aspect * 1.05f, y = 1.15f - 2.3f * life, b = a->band[(int)(l[4] * 30)];
		float in = smooth(life * 5) * smooth((1 - life) * 5);
		Rgb c = hue(0.13f + 0.13f * l[2], in * (0.12f + 0.32f * b));
		ov_dot(f->o, x, y, 0.09f + 0.17f * l[2], c);
		ov_star(f->o, x, y, 0.020f + 0.02f * l[2], scale(c, 1.6f));
	}
	/* The rings' edges, fine */
	for (int k = 0; k < DROPS; k++) {
		const float *g = L.drop[k];
		if (g[2] > 4.2f)
			continue;
		int n = f->level > 1 ? 56 : 36;
		float p[56 * 2], u = g[2] / 4.2f;
		Rgb c[56], col = scale(mixc(hue(L.turn + 0.1f, 1), (Rgb){1, 1, 1}, 0.4f), g[3] * (1 - u) * (1 - u) * smooth(g[2] * 4) * 0.42f);
		for (int w = 0; w < 2; w++) {
			float r = g[2] * 0.36f - w * 0.075f;
			if (r < 0.02f)
				continue;
			for (int i = 0; i < n; i++) {
				p[i * 2] = g[0] + r * c1((float)i / n);
				p[i * 2 + 1] = g[1] + r * s1((float)i / n);
				c[i] = scale(col, w ? 0.5f : 1);
			}
			ov_line(f->o, p, c, n, 0.0045f, true);
		}
	}
}

#define N_(s) s                         /* (for the translators: shown through _() in view.c) */
const Effect effects[] = {
	{"undertow", N_("Undertow"), 0.62f, undertow_start, undertow_field, undertow_over, 30, 0},
	{"silk", N_("Silk"), 0.38f, silk_start, silk_field, silk_over, 20, 0},
	{"phosphor", N_("Phosphor"), 0.55f, phosphor_start, phosphor_field, phosphor_over, 30, 0},
	{"harbour", N_("Harbour Lights"), 0.66f, harbour_start, harbour_field, harbour_over, 30, 0},
	{"skyrockets", N_("Skyrockets"), 0.85f, rockets_start, rockets_field, rockets_over, 30, 0},
	{"window", N_("Rose Window"), 0.58f, window_start, window_field, window_over, 30, 0},
	{"aurora", N_("Southern Lights"), 0.30f, aurora_start, aurora_field, aurora_over, 20, 1},
	{"paua", N_("Pāua"), 0.50f, paua_start, paua_field, paua_over, 20, 0},
	{"rain", N_("Rain on the Lake"), 0.08f, rain_start, rain_field, rain_over, 20, 0},
};
const int n_effects = sizeof effects / sizeof *effects;
