/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * The visualiser's director: which effect shows and when it changes, the melt from one to
 * the next, settling when the music pauses, and the limit on flashing. And the overlay: the
 * list of triangles the effects fill, and drawing them on the processor.
 *
 * The limit on flashing. The picture is watched as 8 x 6 cells (each a small part of the
 * screen) and as a whole. A flash is the light going up by a tenth of full white and down again; any
 * cell, and the whole, may rise by that much at most twice in any second (once, when calm).
 * After that it is held just under the step, by darkening that part of the picture, until a
 * second has passed. So no part can flash three times a second, whatever the music or the
 * effect does. The effects are made not to need it: it's the guarantee, not the look.
 */
#include "vis.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define MAX_W 512
#define MAX_H 512
#define MAX_VERTS 12000
#define MELT 2.4f                       /* seconds from one effect to the next */

typedef struct {
	float lo, hi, shown;
	bool up;
	float rise[2];                  /* when it last rose, twice */
} Cell;

struct Vis {
	int w, h, level;
	float aspect;
	uint32_t *a, *b, *melt, *melt2, *out;
	void *tmp;
	const uint32_t *shown;
	Overlay o;
	int cur, old;
	float since, melting;           /* seconds the effect has shown; of the melt gone */
	bool lock, calm, sharp, playing, idling, fresh, want_change;
	float t, go, light, clock;      /* the effects' time; its speed 0..1; brightness; real time */
	float still;                    /* seconds paused */
	uint32_t rnd;
	int past[4];
	Cell cell[GX * GY + 1];
	float lin[256];
	int limited;
};

/* ---- Sprites: a soft light, a star, a line's cross-section, plain white ---- */

static uint8_t sprite_px[SPRITES * SPRITES];
#define TEXEL (1.0f / SPRITES)

const uint8_t *sprites(void)
{
	static bool done;
	if (done)
		return sprite_px;
	done = true;
	for (int y = 0; y < 64; y++)
		for (int x = 0; x < 64; x++) {
			float dx = (x - 31.5f) / 31, dy = (y - 31.5f) / 31, r2 = dx * dx + dy * dy;
			float e = r2 >= 1 ? 0 : (1 - r2) * (1 - r2);
			sprite_px[y * SPRITES + x] = (uint8_t)(255 * e * (0.35f + 0.65f * expf(-r2 * 6)) + 0.5f);
		}
	for (int y = 0; y < 32; y++)
		for (int x = 0; x < 32; x++) {
			float dx = (x - 15.5f) / 15, dy = (y - 15.5f) / 15, r2 = dx * dx + dy * dy;
			float e = r2 >= 1 ? 0 : 1 - r2;
			float v = expf(-r2 * 14) * 1.25f + 0.28f * e * e;
			sprite_px[y * SPRITES + 64 + x] = (uint8_t)(255 * (v > 1 ? 1 : v) * (e > 0) + 0.5f);
		}
	for (int y = 32; y < 64; y++)
		for (int x = 0; x < 64; x++) {
			float s = fabsf((x - 31.5f) / 31);
			float core = s < 0.22f ? 1 : s < 0.42f ? 1 - (s - 0.22f) / 0.2f : 0, e = s < 1 ? 1 - s : 0;
			float v = core * core * (3 - 2 * core) * 0.8f + 0.2f * e * e;
			sprite_px[y * SPRITES + 64 + x] = (uint8_t)(255 * v + 0.5f);
		}
	for (int y = 0; y < 32; y++)
		memset(sprite_px + y * SPRITES + 96, 255, 32);
	return sprite_px;
}

static inline uint8_t byte(float v) { return v <= 0 ? 0 : v >= 1 ? 255 : (uint8_t)(v * 255 + 0.5f); }

static inline void put(Overlay *o, float x, float y, float u, float v, Rgb c, float cover)
{
	o->v[o->n++] = (Vert){x, y, u, v, {byte(c.r * o->gain), byte(c.g * o->gain), byte(c.b * o->gain), byte(cover * (o->gain < 1 ? o->gain : 1))}};
}

static void sprite(Overlay *o, float x, float y, float r, Rgb c, float u0, float v0, float size)
{
	if (o->n + 6 > o->cap || r <= 0)
		return;
	float u1 = u0 + size, v1 = v0 + size;
	put(o, x - r, y - r, u0, v0, c, 0);
	put(o, x + r, y - r, u1, v0, c, 0);
	put(o, x + r, y + r, u1, v1, c, 0);
	put(o, x - r, y - r, u0, v0, c, 0);
	put(o, x + r, y + r, u1, v1, c, 0);
	put(o, x - r, y + r, u0, v1, c, 0);
}

void ov_dot(Overlay *o, float x, float y, float r, Rgb c) { sprite(o, x, y, r, c, 0.5f * TEXEL, 0.5f * TEXEL, 63 * TEXEL); }
void ov_star(Overlay *o, float x, float y, float r, Rgb c) { sprite(o, x, y, r, c, 64.5f * TEXEL, 0.5f * TEXEL, 31 * TEXEL); }

void ov_quad(Overlay *o, const float p[8], const Rgb c[4], float cover)
{
	if (o->n + 6 > o->cap)
		return;
	const float w = 112 * TEXEL, v = 16 * TEXEL;
	static const int order[6] = {0, 1, 2, 0, 2, 3};
	for (int i = 0; i < 6; i++) {
		int k = order[i];
		put(o, p[k * 2], p[k * 2 + 1], w, v, c[k], cover);
	}
}

void ov_line(Overlay *o, const float *p, const Rgb *c, int n, float width, bool closed)
{
	const float u0 = 64.5f * TEXEL, u1 = 127.5f * TEXEL, v = 48 * TEXEL;
	int parts = closed ? n : n - 1;
	if (n < 2 || o->n + parts * 6 > o->cap)
		return;
	width *= 2.6f;                  /* (the bright part is the middle third) */
	float lx = 0, ly = 0;
	for (int i = 0; i <= parts; i++) {
		int k = i % n, a = closed ? (k + n - 1) % n : k > 0 ? k - 1 : 0, b = closed ? (k + 1) % n : k < n - 1 ? k + 1 : k;
		float dx = p[b * 2] - p[a * 2], dy = p[b * 2 + 1] - p[a * 2 + 1], len = sqrtf(dx * dx + dy * dy) + 1e-6f;
		float nx = -dy / len * width, ny = dx / len * width;
		if (i > 0) {
			int j = (k + n - 1) % n;
			float x0 = p[j * 2], y0 = p[j * 2 + 1], x1 = p[k * 2], y1 = p[k * 2 + 1];
			put(o, x0 - lx, y0 - ly, u0, v, c[j], 0);
			put(o, x0 + lx, y0 + ly, u1, v, c[j], 0);
			put(o, x1 + nx, y1 + ny, u1, v, c[k], 0);
			put(o, x0 - lx, y0 - ly, u0, v, c[j], 0);
			put(o, x1 + nx, y1 + ny, u1, v, c[k], 0);
			put(o, x1 - nx, y1 - ny, u0, v, c[k], 0);
		}
		lx = nx;
		ly = ny;
	}
}

/* ---- Triangles drawn by the processor ---- */

static void triangle(const Vert *a, const Vert *b, const Vert *c, uint32_t *px, int stride, int w, int h, float sx, float sy, float ox, float oy)
{
	const Vert *v[3] = {a, b, c};
	float X[3], Y[3], at[3][6];
	for (int i = 0; i < 3; i++) {
		X[i] = v[i]->x * sx + ox;
		Y[i] = v[i]->y * sy + oy;
		at[i][0] = v[i]->u * SPRITES * 256 - 128;
		at[i][1] = v[i]->v * SPRITES * 256 - 128;
		for (int k = 0; k < 4; k++)
			at[i][2 + k] = v[i]->c[k];
	}
	float det = (X[1] - X[0]) * (Y[2] - Y[0]) - (X[2] - X[0]) * (Y[1] - Y[0]);
	if (!(fabsf(det) > 1e-4f))
		return;
	float gx[6], gy[6];
	for (int k = 0; k < 6; k++) {
		float d1 = at[1][k] - at[0][k], d2 = at[2][k] - at[0][k];
		gx[k] = (d1 * (Y[2] - Y[0]) - d2 * (Y[1] - Y[0])) / det;
		gy[k] = (d2 * (X[1] - X[0]) - d1 * (X[2] - X[0])) / det;
	}
	float top = fminf(Y[0], fminf(Y[1], Y[2])), bottom = fmaxf(Y[0], fmaxf(Y[1], Y[2]));
	int y0 = top > 0 ? (int)ceilf(top - 0.5f) : 0, y1 = bottom < h ? (int)ceilf(bottom - 0.5f) : h;
	bool plain = a->u == b->u && b->u == c->u;
	bool one = !memcmp(a->c, b->c, 4) && !memcmp(a->c, c->c, 4);
	if (!(a->c[0] | a->c[1] | a->c[2] | a->c[3] | b->c[0] | b->c[1] | b->c[2] | b->c[3] | c->c[0] | c->c[1] | c->c[2] | c->c[3]))
		return;
	for (int y = y0 < 0 ? 0 : y0; y < y1; y++) {
		float cy = y + 0.5f, l = 1e9f, r = -1e9f;
		for (int i = 0; i < 3; i++) {
			int j = (i + 1) % 3;
			if ((Y[i] <= cy) == (Y[j] <= cy))
				continue;
			float x = X[i] + (cy - Y[i]) * (X[j] - X[i]) / (Y[j] - Y[i]);
			l = fminf(l, x);
			r = fmaxf(r, x);
		}
		if (l >= w || r <= 0 || l > r)
			continue;
		int x0 = l > 0 ? (int)ceilf(l - 0.5f) : 0, x1 = r < w ? (int)ceilf(r - 0.5f) : w;
		if (x0 >= x1)
			continue;
		int s[6], d[6];
		for (int k = 0; k < 6; k++) {
			float base = at[0][k] + gx[k] * (x0 + 0.5f - X[0]) + gy[k] * (cy - Y[0]);
			s[k] = (int)(base * 256);
			d[k] = (int)(gx[k] * 256);
		}
		uint32_t *p = px + y * stride + x0;
		for (int x = x0; x < x1; x++, p++) {
			int m = 256;
			if (!plain) {
				int u = s[0] >> 8, q = s[1] >> 8;
				u = u < 0 ? 0 : u > (SPRITES - 1) * 256 - 1 ? (SPRITES - 1) * 256 - 1 : u;
				q = q < 0 ? 0 : q > (SPRITES - 1) * 256 - 1 ? (SPRITES - 1) * 256 - 1 : q;
				const uint8_t *t = sprite_px + (q >> 8) * SPRITES + (u >> 8);
				int fu = u & 255, fv = q & 255;
				m = ((t[0] * (256 - fu) + t[1] * fu) * (256 - fv) + (t[SPRITES] * (256 - fu) + t[SPRITES + 1] * fu) * fv) >> 16;
				m += m >> 7;
				s[0] += d[0];
				s[1] += d[1];
				if (!m) {
					if (!one)
						for (int k = 2; k < 6; k++)
							s[k] += d[k];
					continue;
				}
			}
			int keep = 256 - ((s[5] >> 8) * m >> 8);
			keep = keep < 1 ? 0 : keep > 256 ? 256 : keep;
			uint32_t was = *p, out = 0;
			for (int k = 0; k < 3; k++) {
				int shift = 16 - 8 * k, n = ((s[2 + k] >> 8) * m >> 8) + ((int)((was >> shift) & 255) * keep >> 8);
				out |= (uint32_t)(n < 0 ? 0 : n > 255 ? 255 : n) << shift;
			}
			*p = out;
			if (!one)
				for (int k = 2; k < 6; k++)
					s[k] += d[k];
		}
	}
}

void ov_paint(const Vert *v, int n, uint32_t *px, int stride, int w, int h, float aspect)
{
	sprites();
	float sx = w / (2 * aspect), sy = h / 2.0f;
	for (int i = 0; i + 2 < n; i += 3)
		triangle(v + i, v + i + 1, v + i + 2, px, stride, w, h, sx, sy, w / 2.0f, h / 2.0f);
}

/* ---- The director ---- */

static float rnd01(Vis *v)
{
	v->rnd ^= v->rnd << 13;
	v->rnd ^= v->rnd >> 17;
	v->rnd ^= v->rnd << 5;
	return (float)(v->rnd >> 8) / 16777216.0f;
}

Vis *vis_new(uint32_t seed)
{
	kern_init();
	sprites();
	Vis *v = calloc(1, sizeof *v);
	if (!v)
		return NULL;
	size_t bytes = MAX_W * MAX_H * sizeof(uint32_t);
	v->a = kern_alloc(bytes);
	v->b = kern_alloc(bytes);
	v->melt = kern_alloc(bytes);
	v->melt2 = kern_alloc(bytes);
	v->out = kern_alloc(bytes);
	v->tmp = kern_alloc(512 * 1024);
	v->o.v = calloc(MAX_VERTS, sizeof(Vert));
	v->o.cap = MAX_VERTS;
	if (!v->a || !v->b || !v->melt || !v->melt2 || !v->out || !v->tmp || !v->o.v) {
		vis_free(v);
		return NULL;
	}
	v->rnd = seed ? seed : 1;
	for (int i = 0; i < 256; i++)
		v->lin[i] = powf(i / 255.0f, 2.2f);
	for (int i = 0; i <= GX * GY; i++)
		v->cell[i].rise[0] = v->cell[i].rise[1] = -10;
	v->level = 2;
	v->sharp = v->playing = v->fresh = true;
	v->go = 1;
	v->old = -1;
	for (int i = 0; i < 4; i++)
		v->past[i] = -1;
	v->cur = (int)(rnd01(v) * n_effects) % n_effects;
	v->t = 10 + rnd01(v) * 60;
	v->shown = v->out;
	vis_set_shape(v, 4, 3);
	effects[v->cur].start();
	return v;
}

void vis_free(Vis *v)
{
	if (!v)
		return;
	free(v->a);
	free(v->b);
	free(v->melt);
	free(v->melt2);
	free(v->out);
	free(v->tmp);
	free(v->o.v);
	free(v);
}

/* A picture to another size, plainly (only when the size changes). */
static void resize(uint32_t *px, int w, int h, int nw, int nh, uint32_t *tmp)
{
	for (int y = 0; y < nh; y++)
		for (int x = 0; x < nw; x++)
			tmp[y * nw + x] = px[(y * h / nh) * w + x * w / nw];
	memcpy(px, tmp, (size_t)nw * nh * 4);
}

static int detail(const Vis *v)
{
	int d = v->level - (v->cur >= 0 ? effects[v->cur].less : 0);
	return d < 0 ? 0 : d;
}

static void size(Vis *v)
{
	static const int high[4] = {144, 192, 240, 288};
	int h = high[detail(v)], w = ((int)(h * v->aspect) + 8) & ~15;
	w = w < 64 ? 64 : w > MAX_W ? MAX_W : w;
	if (w == v->w && h == v->h)
		return;
	if (v->w) {
		if (v->shown != v->out)
			memcpy(v->out, v->shown, (size_t)v->w * v->h * 4);
		uint32_t *tmp = calloc(MAX_W * MAX_H, 4);
		if (tmp) {
			resize(v->a, v->w, v->h, w, h, tmp);
			resize(v->b, v->w, v->h, w, h, tmp);
			resize(v->melt, v->w, v->h, w, h, tmp);
			resize(v->out, v->w, v->h, w, h, tmp);
			free(tmp);
		}
		v->shown = v->out;
	}
	v->w = w;
	v->h = h;
}

void vis_set_shape(Vis *v, int width, int height)
{
	if (width < 1 || height < 1)
		return;
	float a = (float)width / height;
	v->aspect = a < 0.5f ? 0.5f : a > 1.77f ? 1.77f : a;    /* (wider: stretched a little) */
	size(v);
}

void vis_set_level(Vis *v, int level)
{
	v->level = level < 0 ? 0 : level > 3 ? 3 : level;
	size(v);
}

void vis_set_calm(Vis *v, bool calm) { v->calm = calm; }
void vis_set_sharp(Vis *v, bool sharp) { v->sharp = sharp; }
int vis_level(const Vis *v) { return v->level; }
int vis_effect(const Vis *v) { return v->cur; }
void vis_lock_effect(Vis *v, bool on) { v->lock = on; }
bool vis_locked(const Vis *v) { return v->lock; }
void vis_new_track(Vis *v) { v->want_change = true; }
int vis_limited(const Vis *v) { return v->limited; }

void vis_show_effect(Vis *v, int which)
{
	which = ((which % n_effects) + n_effects) % n_effects;
	if (which == v->cur)
		return;
	/* What shows now goes on as a picture, melting away; its overlay plays on, fading. */
	memcpy(v->melt, v->shown, (size_t)v->w * v->h * 4);
	v->old = v->sharp ? v->cur : -1;
	v->melting = 0;
	memmove(v->past + 1, v->past, sizeof v->past - sizeof *v->past);
	v->past[0] = v->cur;
	v->cur = which;
	v->since = 0;
	v->fresh = true;
	v->still = 0;                   /* (chosen while paused: it moves a little, then settles again) */
	if (!v->playing)
		v->go = 0.6f;
	v->want_change = false;
	memset(v->a, 0, (size_t)v->w * v->h * 4);
	memset(v->b, 0, (size_t)v->w * v->h * 4);
	effects[which].start();
}

void vis_step_effect(Vis *v, int by) { vis_show_effect(v, v->cur + by); }

void vis_set_idling(Vis *v, bool idling)
{
	if (idling && !v->idling)
		v->still = 0;
	v->idling = idling;
}

void vis_set_playing(Vis *v, bool playing)
{
	if (playing != v->playing)
		v->still = 0;
	v->playing = playing;
}

/* By itself: one that suits the music, not one of the last few. */
static void choose(Vis *v, const Heard *a)
{
	float want = v->calm ? a->energy * 0.6f : a->energy, best = -1;
	int pick = (v->cur + 1) % n_effects;
	for (int i = 0; i < n_effects; i++) {
		if (i == v->cur || i == v->past[0] || i == v->past[1] || i == v->past[2])
			continue;
		float d = effects[i].mood - want, s = expf(-d * d * 5) * (0.35f + rnd01(v));
		if (s > best) {
			best = s;
			pick = i;
		}
	}
	vis_show_effect(v, pick);
}

static void direct(Vis *v, const Heard *a)
{
	if (v->lock || !v->playing || v->melting < MELT)
		return;
	float s = v->since;
	bool go = v->want_change && s > 4;                      /* a new song */
	go |= a->moment && s > 14;                              /* the music turned a corner */
	go |= s > 38 && a->on_beat && a->beats % 8 == 0;        /* long enough: on a bar */
	go |= s > 60;
	if (go)
		choose(v, a);
}

/* ---- The limit on flashing ---- */

static float light_of(const Vis *v, const uint8_t c[4])
{
	return 0.2126f * v->lin[c[0]] + 0.7152f * v->lin[c[1]] + 0.0722f * v->lin[c[2]];
}

/* How much light each cell has: the field, sampled, and the overlay's triangles, by their area. */
static void measure(const Vis *v, const uint32_t *px, float *cell)
{
	int count[GX * GY] = {0};
	memset(cell, 0, sizeof(float) * GX * GY);
	for (int y = 2; y < v->h; y += 4) {
		int row = y * GY / v->h * GX;
		const uint32_t *p = px + y * v->w;
		for (int x = (y & 4) ? 1 : 3; x < v->w; x += 4) {
			uint32_t c = p[x];
			int i = row + x * GX / v->w;
			cell[i] += 0.2126f * v->lin[(c >> 16) & 255] + 0.7152f * v->lin[(c >> 8) & 255] + 0.0722f * v->lin[c & 255];
			count[i]++;
		}
	}
	for (int i = 0; i < GX * GY; i++)
		cell[i] /= count[i] ? count[i] : 1;
	const float each = 2 * v->aspect / GX * 2 / GY;
	for (int i = 0; i + 2 < v->o.n; i += 3) {
		const Vert *t = v->o.v + i;
		float l = light_of(v, t[0].c) + light_of(v, t[1].c) + light_of(v, t[2].c);
		if (l < 0.003f && !t[0].c[3])
			continue;
		float part = t[0].u == t[1].u ? 1 : t[0].v == t[1].v && t[0].v > 0.3f ? 0.42f : 0.18f;    /* white; lines; lights */
		float area = fabsf((t[1].x - t[0].x) * (t[2].y - t[0].y) - (t[2].x - t[0].x) * (t[1].y - t[0].y)) / 2;
		int split = area > each * 0.3f ? 4 : area > each * 0.06f ? 2 : 1;       /* (large ones in 16 parts, or 4) */
		float f = area / each / (split * split), keep = t[0].c[3] / 255.0f;
		for (int a = 0; a < split; a++)
			for (int b = 0; b < 2 * (split - a) - 1; b++) {
				/* the little triangles' centres */
				float s = (a + (b & 1 ? 2 : 1) / 3.0f) / split, r = (b / 2 + (b & 1 ? 2 : 1) / 3.0f) / split;
				float x = t[0].x + (t[1].x - t[0].x) * s + (t[2].x - t[0].x) * r;
				float y = t[0].y + (t[1].y - t[0].y) * s + (t[2].y - t[0].y) * r;
				int cx = (int)floorf((x / v->aspect + 1) * GX / 2), cy = (int)floorf((y + 1) * GY / 2);
				if (cx < 0 || cx >= GX || cy < 0 || cy >= GY)
					continue;
				float *c = cell + cy * GX + cx, g = f > 1 ? 1 : f;
				*c += g * (l / 3 * part * (1 - *c * 0.6f) - *c * keep);
			}
	}
}

/* The most light this cell may show now, given what it would like to. */
static float allow(Vis *v, Cell *c, float want, float dt)
{
	const float step = v->calm ? 0.045f : 0.075f;           /* (a tenth is a flash: a margin) */
	float may = c->shown + dt * (v->calm ? 0.7f : 2.6f);    /* nothing leaps, even once */
	float l = fminf(want, may);
	if (!c->up && l > c->lo + step) {
		if (v->clock - c->rise[v->calm ? 1 : 0] > 1.15f) {
			c->rise[0] = c->rise[1];
			c->rise[1] = v->clock;
			c->up = true;
			c->hi = l;
		} else {
			l = c->lo + step;
		}
	}
	if (c->up) {
		c->hi = fmaxf(c->hi, l);
		if (l < c->hi - step) {
			c->up = false;
			c->lo = l;
		}
	} else {
		c->lo = fminf(c->lo, l);
	}
	c->shown = l;
	return l;
}

/* Sets gain (GX+1)*(GY+1) points, 0..1; true if any is under 1. */
static bool limit(Vis *v, const uint32_t *px, float dt, float *gain)
{
	float cell[GX * GY], g[GX * GY], all = 0, lowest = 1;
	measure(v, px, cell);
	for (int i = 0; i < GX * GY; i++)
		all += cell[i] / (GX * GY);
	float whole = allow(v, &v->cell[GX * GY], all, dt);
	float k = all > 1e-5f ? whole / all : 1;
	for (int i = 0; i < GX * GY; i++) {
		float want = cell[i] * k, l = allow(v, &v->cell[i], want, dt);
		g[i] = cell[i] > 1e-5f && l < cell[i] ? powf(l / cell[i], 1 / 2.2f) : 1;
		lowest = fminf(lowest, g[i]);
	}
	if (lowest > 0.995f)
		return false;
	/* Each point takes the darkest of the cells about it, so none of them goes over. */
	for (int y = 0; y <= GY; y++)
		for (int x = 0; x <= GX; x++) {
			float m = 1;
			for (int j = y - 1; j <= y; j++)
				for (int i = x - 1; i <= x; i++)
					if (i >= 0 && i < GX && j >= 0 && j < GY)
						m = fminf(m, g[j * GX + i]);
			gain[y * (GX + 1) + x] = m;
		}
	return true;
}

static float gain_at(const float *gain, float fx, float fy)
{
	fx = fx < 0 ? 0 : fx > GX - 0.001f ? GX - 0.001f : fx;
	fy = fy < 0 ? 0 : fy > GY - 0.001f ? GY - 0.001f : fy;
	int x = (int)fx, y = (int)fy;
	const float *p = gain + y * (GX + 1) + x;
	fx -= x;
	fy -= y;
	return (p[0] * (1 - fx) + p[1] * fx) * (1 - fy) + (p[GX + 1] * (1 - fx) + p[GX + 2] * fx) * fy;
}

static void darken(Vis *v, uint32_t *px, const float *gain, float all)
{
	int16_t row[MAX_W + 8] __attribute__((aligned(16)));
	for (int y = 0; y < v->h; y++) {
		if (!(y & 1)) {
			float at[GX + 1];
			for (int x = 0; x <= GX; x++)
				at[x] = gain ? gain_at(gain, x, (y + 1.0f) * GY / v->h) * 32767 * all : 32767 * all;
			for (int x = 0; x < v->w; x++) {
				float f = (float)x * GX / v->w;
				int i = (int)f;
				row[x] = (int16_t)(at[i] + (at[i + 1] - at[i]) * (f - i));
			}
		}
		K->dim(px + y * v->w, row, v->w);
	}
	for (int i = 0; i < v->o.n; i++) {
		Vert *t = v->o.v + i;
		float g = gain ? gain_at(gain, (t->x / v->aspect + 1) * GX / 2, (t->y + 1) * GY / 2) * all : all;
		for (int k = 0; k < 3; k++)
			t->c[k] = (uint8_t)(t->c[k] * g);
	}
}

/* ---- A frame ---- */

static void melt_on(Vis *v, float step)
{
	static int32_t map[(MAX_W / WARP_CELL + 1) * (MAX_H / WARP_CELL + 1) * 2];
	int32_t *m = map;
	float s = 1 - 0.012f * step, c = cosf(0.006f * step), n = sinf(0.006f * step);
	for (int y = 0; y <= v->h; y += WARP_CELL)
		for (int x = 0; x <= v->w; x += WARP_CELL) {
			float dx = x - v->w * 0.5f, dy = y - v->h * 0.5f;
			float u = v->w * 0.5f + (dx * c - dy * n) * s, q = v->h * 0.5f + (dx * n + dy * c) * s;
			u = u < 0 ? 0 : u > v->w - 2 ? v->w - 2 : u;
			q = q < 0 ? 0 : q > v->h - 2 ? v->h - 2 : q;
			*m++ = (int32_t)(u * 65536);
			*m++ = (int32_t)(q * 65536);
		}
	const int16_t gain[3] = {32300, 32300, 32300};
	K->warp(v->melt2, v->melt, v->w, v->h, map, gain, 0);
	uint32_t *t = v->melt;
	v->melt = v->melt2;
	v->melt2 = t;
}

bool vis_frame(Vis *v, const Heard *a, float dt)
{
	dt = dt < 0.001f ? 0.001f : dt > 0.1f ? 0.1f : dt;
	v->clock += dt;
	if (v->playing)
		v->go += (1 - v->go) * (1 - expf(-dt / 0.35f));
	else if (v->idling)
		v->go += (0.45f - v->go) * (1 - expf(-dt / 1.2f));
	else if ((v->still += dt) > 4 || v->melting >= MELT)
		v->go *= expf(-dt / 0.8f);
	float light = v->playing ? 1 : v->idling ? 0.75f : 0.6f;
	v->light += (light - v->light) * (1 - expf(-dt / (v->playing ? 0.5f : 1.4f)));
	if (!v->playing && !v->idling && v->still > 6 && v->melting >= MELT)
		return false;

	direct(v, a);
	const Effect *e = &effects[v->cur];
	float run = dt * v->go * (v->calm ? 0.6f : 1);
	v->t += run;
	v->since += dt;
	v->o.n = 0;
	v->o.gain = 1;
	float k = 1;
	if (v->melting < MELT) {
		v->melting += dt;
		k = v->melting >= MELT ? 1 : v->melting / MELT;
		k = k * k * (3 - 2 * k);
	} else {
		v->old = -1;
	}
	Frame f = {.w = v->w, .h = v->h, .px = v->b, .was = v->a, .aspect = v->aspect, .t = v->t, .dt = run, .step = run * 30,
		   .punch = v->calm ? 0.35f : 1, .level = detail(v), .fresh = v->fresh, .a = a, .o = &v->o, .tmp = v->tmp};
	/* (nearly stopped: the field is held as it is; painting it over and over would wear it away) */
	if (f.step > 0.04f || v->fresh) {
		v->fresh = false;
		e->field(&f);
		uint32_t *t = v->a;
		v->a = v->b;
		v->b = t;
	}
	if (v->old >= 0 && effects[v->old].over) {
		v->o.gain = (1 - k) * (1 - k);
		effects[v->old].over(&f);
	}
	if (e->over) {
		v->o.gain = k;
		e->over(&f);
	}

	/* What shows: the field itself if it can (nothing copied) */
	const uint32_t *px = v->a;
	const size_t n = (size_t)v->w * v->h;
	if (k < 1) {
		melt_on(v, dt * 30);
		K->blend(v->out, v->melt, v->a, (int)n, (int)(k * 256));
		px = v->out;
	}
	float gain[(GX + 1) * (GY + 1)];
	bool held = limit(v, px, dt, gain);
	v->limited += held;
	bool dimmed = v->light < 0.995f;
	if (held || dimmed || !v->sharp) {
		if (px != v->out)
			memcpy(v->out, px, n * 4);
		px = v->out;
		if (held || dimmed)
			darken(v, v->out, held ? gain : NULL, dimmed ? v->light : 1);
		if (!v->sharp) {
			ov_paint(v->o.v, v->o.n, v->out, v->w, v->w, v->h, v->aspect);
			v->o.n = 0;
		}
	}
	v->shown = px;
	return true;
}

Picture vis_picture(const Vis *v)
{
	return (Picture){v->shown, v->w, v->h, v->aspect, v->o.v, v->o.n};
}
