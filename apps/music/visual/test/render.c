/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Runs the visualiser on a recording, with no window: pictures, a film, times, and a
 * count of flashes made from the finished frames (not from the visualiser's own limit).
 *
 *   render SOUND.s16 [--effect ID] [--level N] [--calm] [--soft] [--size WxH] [--fps N]
 *          [--from S] [--seconds S] [--shots PREFIX S,S,...] [--film]   (raw RGB frames on standard output)
 *          [--pause S] [--time] [--beats] [--flashes] [--auto]
 *
 * SOUND.s16: 44.1 kHz, stereo, 16-bit, in this machine's byte order.
 */
#include "../vis.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static double cpu(void)
{
	struct timespec t;
	clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
	return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

/* As OpenGL shows it: the field scaled up smoothly (its outermost pixels cropped, as view.c does), the overlay at the window's size */
static void finish(Picture p, uint32_t *out, int W, int H)
{
	for (int y = 0; y < H; y++) {
		float v = 2.5f + (y + 0.5f) * (p.h - 5) / H - 0.5f;
		v = v < 0 ? 0 : v > p.h - 1.001f ? p.h - 1.001f : v;
		int y0 = (int)v, fv = (int)((v - y0) * 256);
		for (int x = 0; x < W; x++) {
			float u = 2.5f + (x + 0.5f) * (p.w - 5) / W - 0.5f;
			u = u < 0 ? 0 : u > p.w - 1.001f ? p.w - 1.001f : u;
			int x0 = (int)u, fu = (int)((u - x0) * 256);
			const uint32_t *q = p.px + y0 * p.w + x0;
			uint32_t o = 0;
			for (int s = 0; s <= 16; s += 8) {
				uint32_t a = ((q[0] >> s) & 255) * (256 - fu) + ((q[1] >> s) & 255) * fu, b = ((q[p.w] >> s) & 255) * (256 - fu) + ((q[p.w + 1] >> s) & 255) * fu;
				o |= ((a * (256 - fv) + b * fv) >> 16) << s;
			}
			out[y * W + x] = o;
		}
	}
	ov_paint(p.v, p.n, out, W, W, H, p.aspect);
}

static void ppm(FILE *f, const uint32_t *px, int W, int H, bool head)
{
	static uint8_t row[4096 * 3];
	if (head)
		fprintf(f, "P6\n%d %d\n255\n", W, H);
	for (int y = 0; y < H; y++) {
		for (int x = 0; x < W; x++) {
			uint32_t c = px[y * W + x];
			row[x * 3] = c >> 16;
			row[x * 3 + 1] = c >> 8;
			row[x * 3 + 2] = c;
		}
		fwrite(row, 3, W, f);
	}
}

/* Flashes as the guidelines for web content count them: a rise of a tenth of full white from
 * a dark part under 0.8, and a fall as great, a pair being one flash; and the same for strong reds.
 * In 8 x 6 parts shifted by half a part each way too, and the whole screen. */
#define PX 15
#define PY 11
#define QX 9
#define QY 7
typedef struct { float ext; int dir; double when[64]; int n, worst; } Track;
static Track lum[PX * PY + 1], red[PX * PY + 1];
static Track quarter[QX * QY], quarter_red[QX * QY];
static float lin[256];

static void track(Track *t, float v, float step, double now)
{
	if (!t->dir) {
		t->ext = v;
		t->dir = -1;
		return;
	}
	if (t->dir < 0 ? v < t->ext : v > t->ext) {
		t->ext = v;
	} else if (fabsf(v - t->ext) >= step && fminf(v, t->ext) < 0.8f) {
		t->dir = -t->dir;
		t->ext = v;
		t->when[t->n++ % 64] = now;
		int in = 0;
		for (int i = 1; i <= 64 && i <= t->n; i++)
			in += now - t->when[(t->n - i) % 64] < 1.0;
		if (in > t->worst)
			t->worst = in;
	}
}

static void flashes(const uint32_t *px, int W, int H, double now)
{
	static float a[PX * PY + 1], r[PX * PY + 1];
	float ga[16 * 12] = {0}, gr[16 * 12] = {0};
	int gn[16 * 12] = {0};
	for (int y = 0; y < H; y += 2)
		for (int x = 0; x < W; x += 2) {
			uint32_t c = px[y * W + x];
			float R = lin[(c >> 16) & 255], G = lin[(c >> 8) & 255], B = lin[c & 255];
			int i = (y * 12 / H) * 16 + x * 16 / W;
			ga[i] += 0.2126f * R + 0.7152f * G + 0.0722f * B;
			if (R / (R + G + B + 1e-6f) >= 0.8f)
				gr[i] += fmaxf(0, (R - G - B) * 320);
			gn[i]++;
		}
	a[PX * PY] = r[PX * PY] = 0;
	for (int i = 0; i < 16 * 12; i++) {
		ga[i] /= gn[i];
		gr[i] /= gn[i];
		a[PX * PY] += ga[i] / 192;
		r[PX * PY] += gr[i] / 192;
	}
	for (int y = 0; y < PY; y++)
		for (int x = 0; x < PX; x++) {
			int i = y * 16 + x;
			a[y * PX + x] = (ga[i] + ga[i + 1] + ga[i + 16] + ga[i + 17]) / 4;
			r[y * PX + x] = (gr[i] + gr[i + 1] + gr[i + 16] + gr[i + 17]) / 4;
		}
	/* and every part a quarter of the view in size (half by half), an eighth or a sixteenth apart */
	for (int y = 0; y < QY; y++)
		for (int x = 0; x < QX; x++) {
			float A = 0, R = 0;
			for (int j = 0; j < 6; j++)
				for (int i = 0; i < 8; i++) {
					A += ga[(y + j) * 16 + x + i] / 48;
					R += gr[(y + j) * 16 + x + i] / 48;
				}
			track(&quarter[y * QX + x], A, 0.1f, now);
			track(&quarter_red[y * QX + x], R / 320, 20 / 320.0f, now);
		}
	for (int i = 0; i <= PX * PY; i++) {
		track(&lum[i], a[i], 0.1f, now);
		track(&red[i], r[i] / 320, 20 / 320.0f, now);
	}
}

int main(int argc, char **argv)
{
	const char *sound = NULL, *effect = NULL, *prefix = NULL, *shots = NULL;
	int level = 2, W = 1024, H = 768;
	double fps = 30, from = 0, seconds = 20, pause_at = 1e9;
	bool calm = false, soft = false, film = false, timing = false, beats = false, count = false, autom = false;
	for (int i = 1; i < argc; i++) {
		const char *a = argv[i];
#define NEXT (i + 1 < argc ? argv[++i] : "")
		if (!strcmp(a, "--effect")) effect = NEXT;
		else if (!strcmp(a, "--level")) level = atoi(NEXT);
		else if (!strcmp(a, "--calm")) calm = true;
		else if (!strcmp(a, "--soft")) soft = true;
		else if (!strcmp(a, "--size")) sscanf(NEXT, "%dx%d", &W, &H);
		else if (!strcmp(a, "--fps")) fps = atof(NEXT);
		else if (!strcmp(a, "--from")) from = atof(NEXT);
		else if (!strcmp(a, "--seconds")) seconds = atof(NEXT);
		else if (!strcmp(a, "--shots")) { prefix = NEXT; shots = NEXT; }
		else if (!strcmp(a, "--film")) film = true;
		else if (!strcmp(a, "--pause")) pause_at = atof(NEXT);
		else if (!strcmp(a, "--time")) timing = true;
		else if (!strcmp(a, "--beats")) beats = true;
		else if (!strcmp(a, "--flashes")) count = true;
		else if (!strcmp(a, "--auto")) autom = true;
		else sound = a;
	}
	FILE *f = sound ? fopen(sound, "rb") : NULL;
	if (!f) {
		fprintf(stderr, "render: no sound %s\n", sound ? sound : "");
		return 1;
	}
	for (int i = 0; i < 256; i++)
		lin[i] = powf(i / 255.0f, 2.2f);
	kern_init();
	static Ring ring;
	ring_init(&ring);
	Listener *l = listener_new();
	Vis *v = vis_new(7);
	vis_set_shape(v, W, H);
	vis_set_level(v, level);
	vis_set_calm(v, calm);
	vis_set_sharp(v, !soft);
	if (effect) {
		int found = -1;
		for (int i = 0; i < n_effects; i++)
			if (!strcmp(effects[i].id, effect))
				found = i;
		if (found < 0) {
			fprintf(stderr, "render: no effect %s\n", effect);
			return 1;
		}
		vis_show_effect(v, found);
	}
	vis_lock_effect(v, !autom);
	uint32_t *out = malloc((size_t)W * H * 4);
	static Heard h;
	double t = 0, t_listen = 0, t_draw = 0, worst = 0;
	long frames = 0, verts = 0;
	int64_t written = 0;
	int was = vis_effect(v);
	for (double next = 0; t < from + seconds; t += 1 / fps, frames++) {
		/* The player keeps a fifth of a second ahead */
		static int16_t pcm[1024 * 2];
		while (written < (int64_t)((t + 0.2) * 44100)) {
			size_t n = fread(pcm, 4, 1024, f);
			if (!n)
				break;
			ring_mark(&ring, written * 1000000000 / 44100, 44100);
			ring_write(&ring, pcm, (uint32_t)n);
			written += (int64_t)n;
		}
		bool playing = t < pause_at;
		double c0 = cpu();
		if (playing)
			listener_hear(l, &ring, (int64_t)(t * 1e9), (float)(1 / fps), &h);
		else
			listener_quiet(&h, (float)(1 / fps));
		double c1 = cpu();
		vis_set_playing(v, playing);
		bool drew = vis_frame(v, &h, (float)(1 / fps));
		double c2 = cpu();
		Picture p = vis_picture(v);
		if (t >= from) {
			t_listen += c1 - c0;
			t_draw += c2 - c1;
			if (c2 - c1 > worst)
				worst = c2 - c1;
			verts += p.n;
		}
		if (beats && h.on_beat)
			fprintf(stderr, "beat %.3f bpm %.1f sure %.2f energy %.2f\n", t, h.bpm, h.sure, h.energy);
		if (beats && h.moment)
			fprintf(stderr, "moment %.2f\n", t);
		if (vis_effect(v) != was) {
			was = vis_effect(v);
			fprintf(stderr, "%.1f s: %s (energy %.2f)\n", t, effects[was].name, h.energy);
		}
		if (!drew) {
			fprintf(stderr, "still at %.2f s\n", t);
			if (!film)
				break;
		}
		bool shot = shots && *shots && t >= atof(shots) - 1e-6;
		if (count || (film && t >= from) || shot)
			finish(p, out, W, H);
		if (count)
			flashes(out, W, H, t);
		if (film && t >= from)
			ppm(stdout, out, W, H, false);
		if (shot) {
			char name[600];
			snprintf(name, sizeof name, "%s-%06.2f.ppm", prefix, atof(shots));
			FILE *o = fopen(name, "wb");
			if (o) {
				ppm(o, out, W, H, true);
				fclose(o);
			}
			shots = strchr(shots, ',');
			shots = shots ? shots + 1 : "";
		}
		(void)next;
	}
	if (timing)
		fprintf(stderr, "%-10s level %d %s: listening %.3f ms, drawing %.3f ms (worst %.3f), %ld triangles a frame, %s\n", effects[vis_effect(v)].id,
			vis_level(v), calm ? "calm" : "    ", t_listen / (seconds * fps), t_draw / (seconds * fps), worst, verts / 3 / (long)(seconds * fps), K->name);
	if (count) {
		int a = 0, r = 0, q = 0, qr = 0;
		for (int i = 0; i < QX * QY; i++) {
			q = quarter[i].worst > q ? quarter[i].worst : q;
			qr = quarter_red[i].worst > qr ? quarter_red[i].worst : qr;
		}
		for (int i = 0; i < PX * PY; i++) {
			a = lum[i].worst > a ? lum[i].worst : a;
			r = red[i].worst > r ? red[i].worst : r;
		}
		fprintf(stderr, "%-10s flashes in any second: whole %.1f, any quarter %.1f, any 2%% part %.1f; red: whole %.1f, any quarter %.1f, any 2%% part %.1f; frames held %d of %ld\n",
			effects[vis_effect(v)].id, lum[PX * PY].worst / 2.0, q / 2.0, a / 2.0, red[PX * PY].worst / 2.0, qr / 2.0, r / 2.0, vis_limited(v), frames);
	}
	fclose(f);
	free(out);
	vis_free(v);
	listener_free(l);
	ring_free(&ring);
	return 0;
}
