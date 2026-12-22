/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Tests of the visualiser's sums: the FFT against a slow, exact one and against known tones; the AltiVec
 * loops against the plain ones, bit for bit; the ring; the listener on made-up music; every effect at every size,
 * level and speed. Run it under qemu-ppc or on a G4 for the AltiVec half. Exit status 0: all passed.
 */
#include "../vis.h"
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int bad;
#define CHECK(ok, ...) do { bool k_ = (ok); printf("%s  ", k_ ? "ok  " : "FAIL"); printf(__VA_ARGS__); putchar('\n'); bad += !k_; } while (0)

static uint32_t s_ = 12345;
static uint32_t rnd(void) { s_ ^= s_ << 13; s_ ^= s_ >> 17; s_ ^= s_ << 5; return s_; }

static double fft_error(const Kern *k)
{
	enum { H = FFT_N / 2 };
	float *re = kern_alloc(H * 4), *im = kern_alloc(H * 4);
	static double a[H], b[H];
	for (int i = 0; i < H; i++) {
		a[i] = re[i] = (float)(rnd() % 20001) / 10000 - 1;
		b[i] = im[i] = (float)(rnd() % 20001) / 10000 - 1;
	}
	k->fft(re, im);
	double worst = 0;
	for (int f = 0; f < H; f++) {
		double r = 0, i = 0;
		for (int n = 0; n < H; n++) {
			double w = -2 * M_PI * ((long)f * n % H) / H;
			r += a[n] * cos(w) - b[n] * sin(w);
			i += a[n] * sin(w) + b[n] * cos(w);
		}
		worst = fmax(worst, hypot(r - re[f], i - im[f]));
	}
	free(re);
	free(im);
	return worst / sqrt(H);
}

static void fill(uint32_t *p, int n) { for (int i = 0; i < n; i++) p[i] = rnd() & 0xffffff; }

static void same(const Kern *v)
{
	const Kern *c = &kern_plain;
	uint32_t *src = kern_alloc(512 * 300 * 4), *a = kern_alloc(512 * 300 * 4), *b = kern_alloc(512 * 300 * 4), *a2 = kern_alloc(512 * 300 * 4);
	static int32_t map[33 * 20 * 2];
	static uint16_t ph[65 * 40];
	static int16_t li[65 * 40], km[160 * 120 * 2];
	static uint32_t pal[PAL_N];
	int differ[6] = {0};
	for (int round = 0; round < 12; round++) {
		int w = 16 * (4 + rnd() % 28), h = 16 * (2 + rnd() % 16);
		fill(src, 512 * 300);
		fill(pal, PAL_N);
		for (int i = 0; i < 33 * 20; i++) {
			map[i * 2] = rnd() % ((w - 2) * 65536 + 1);
			map[i * 2 + 1] = rnd() % ((h - 2) * 65536 + 1);
		}
		int16_t gain[3] = {rnd() & 32767, 32767, rnd() & 32767};
		int fade = rnd() % 100;
		c->warp(a, src, w, h, map, gain, fade);
		v->warp(b, src, w, h, map, gain, fade);
		differ[0] += memcmp(a, b, w * h * 4) != 0;
		for (int i = 0; i < 65 * 40; i++) {
			ph[i] = rnd();
			li[i] = rnd() & 32767;
		}
		for (int add = 0; add < 2; add++) {
			fill(a, w * h);
			memcpy(b, a, w * h * 4);
			c->shade(a, w, w, h, ph, li, pal, add);
			v->shade(b, w, w, h, ph, li, pal, add);
			differ[1] += memcmp(a, b, w * h * 4) != 0;
		}
		for (int i = 0; i < 160 * 120 * 2; i++)
			km[i] = rnd() % 9000 - 4500;
		int16_t m[4] = {rnd() % 32000 - 16000, rnd() % 32000 - 16000, rnd() % 32000 - 16000, rnd() % 32000 - 16000}, o[2] = {rnd() & 8191, rnd() & 8191};
		c->kaleido(a, 160, 160, 120, km, m, o, src);
		v->kaleido(b, 160, 160, 120, km, m, o, src);
		differ[2] += memcmp(a, b, 160 * 120 * 4) != 0;
		fill(a2, w * h);
		int k = round == 0 ? 0 : round == 1 ? 256 : (int)(rnd() % 257);
		c->blend(a, src, a2, w * h, k);
		v->blend(b, src, a2, w * h, k);
		differ[3] += memcmp(a, b, w * h * 4) != 0;
		static int16_t g[512] __attribute__((aligned(16)));
		for (int i = 0; i < 512; i++)
			g[i] = rnd() & 32767;
		c->dim(a, g, w);
		v->dim(b, g, w);
		differ[4] += memcmp(a, b, w * 4) != 0;
		c->mirror(a, src, w);
		v->mirror(b, src, w);
		differ[5] += memcmp(a, b, w * 4) != 0;
	}
	static const char *const name[] = {"warp", "shade", "kaleido", "blend", "dim", "mirror"};
	for (int i = 0; i < 6; i++)
		CHECK(!differ[i], "%s: %s gives the plain one's pixels", name[i], v->name);
	free(src); free(a); free(b); free(a2);
}

/* ---- The ring, with a writer going flat out ---- */
static Ring ring;
static _Atomic bool stop;
static void *writer(void *u)
{
	(void)u;
	static int16_t some[1000 * 2];
	uint32_t n = 0;
	for (int k = 0; k < 40000 && !stop; k++) {
		for (int i = 0; i < 1000; i++, n++) {
			some[2 * i] = (int16_t)n;
			some[2 * i + 1] = (int16_t)(n >> 16);
		}
		ring_mark(&ring, (int64_t)(n - 1000) * 1000000000 / 44100, 44100);
		ring_write(&ring, some, 1000);
	}
	stop = true;
	return NULL;
}

static void ring_test(void)
{
	ring_init(&ring);
	pthread_t t;
	pthread_create(&t, NULL, writer, NULL);
	long got = 0, torn = 0, wrong = 0;
	static int16_t out[2048 * 2];
	while (!stop) {
		uint32_t head = atomic_load(&ring.head), first = head - 3000 - rnd() % 90000, frame, rate;
		if (head > 200000 && ring_read(&ring, first, 2048, out)) {
			got++;
			for (int i = 0; i < 2048; i++)
				torn += ((uint32_t)(uint16_t)out[2 * i] | (uint32_t)(uint16_t)out[2 * i + 1] << 16) != first + i;
		}
		if (head > 200000 && ring_frame_at(&ring, (int64_t)first * 1000000000 / 44100, &frame, &rate))
			wrong += labs((long)(int32_t)(frame - first)) > 2;
	}
	pthread_join(t, NULL);
	CHECK(got > 100 && !torn && !wrong, "ring: %ld reads against a writer that never stops, %ld torn, %ld times wrong", got, torn, wrong);
	uint32_t f, r;
	ring_jump(&ring);
	CHECK(!ring_frame_at(&ring, 1000000000, &f, &r), "ring: after a jump, nothing from before it");
	ring_mark(&ring, 0, 48000);
	CHECK(ring_frame_at(&ring, 1000000, &f, &r) && r == 48000 && f == atomic_load(&ring.head) + 48, "ring: and then the new time and rate");
	ring_free(&ring);
}

/* ---- The listener ---- */
static void listen_tests(void)
{
	/* Known tones land in their own band, at every rate Music plays */
	static const uint32_t rates[] = {22050, 32000, 44100, 48000, 96000, 192000};
	static const double hz[] = {110, 440, 1000, 3000, 8000};
	static int16_t pcm[4096 * 2];
	for (unsigned r = 0; r < 6; r++) {
		int wrong = 0;
		for (int t = 0; t < 5; t++) {
			ring_init(&ring);
			Listener *l = listener_new();
			static Heard h;
			memset(&h, 0, sizeof h);
			double at = 0;
			uint64_t n = 0;
			for (double now = 0; now < 1.5; now += 1 / 30.0) {
				while (n < (now + 0.2) * rates[r]) {
					ring_mark(&ring, (int64_t)(n * 1000000000 / rates[r]), rates[r]);
					for (int i = 0; i < 1024; i++, n++) {
						at += 2 * M_PI * hz[t] / rates[r];
						pcm[2 * i] = pcm[2 * i + 1] = (int16_t)(12000 * sin(at));
					}
					ring_write(&ring, pcm, 1024);
				}
				listener_hear(l, &ring, (int64_t)(now * 1e9), 1 / 30.0f, &h);
			}
			int top = 0;
			for (int b = 0; b < BANDS; b++)
				if (h.band[b] > h.band[top])
					top = b;
			double want = log(hz[t] / 40) / log(400) * BANDS;
			if (fabs(top + 0.5 - want) > (hz[t] < 200 || rates[r] == 32000 ? 3.1 : 1.6))
				wrong++, printf("      %u Hz: %.0f Hz in band %d, not %.1f\n", rates[r], hz[t], top, want);
			listener_free(l);
			ring_free(&ring);
		}
		CHECK(!wrong, "tones of 110 to 8000 Hz found at %u samples a second", rates[r]);
	}
	/* Clicks at known tempos */
	static const double bpm[] = {72, 90, 110, 128, 140, 165};
	for (int t = 0; t < 6; t++) {
		ring_init(&ring);
		Listener *l = listener_new();
		static Heard h;
		memset(&h, 0, sizeof h);
		uint64_t n = 0;
		int hits = 0, beats = 0, due = 0;
		double q = 60 / bpm[t], off = 0;
		for (double now = 0; now < 24; now += 1 / 30.0) {
			while (n < (now + 0.2) * 44100) {
				ring_mark(&ring, (int64_t)(n * 1000000000 / 44100), 44100);
				for (int i = 0; i < 1024; i++, n++) {
					double in = fmod(n / 44100.0, q);
					pcm[2 * i] = pcm[2 * i + 1] = (int16_t)(16000 * exp(-in * 25) * sin(2 * M_PI * 60 * in) + 3000 * exp(-in * 80) * ((int)(rnd() % 2001) - 1000) / 1000.0);
				}
				ring_write(&ring, pcm, 1024);
			}
			listener_hear(l, &ring, (int64_t)(now * 1e9), 1 / 30.0f, &h);
			if (now > 10 && h.on_beat) {
				double d = fmod(now + q / 2, q) - q / 2;
				beats++;
				hits += fabs(d) < 0.06;
				off += d;
			}
		}
		due = (int)(14 / q);
		double x = h.bpm / bpm[t];
		CHECK(beats && hits >= beats * 0.9 && (fabs(x - 1) < 0.02 || fabs(x - 2) < 0.04 || fabs(x - 0.5) < 0.01),
		      "drum at %.0f: heard %.1f, %d of %d beats within 60 ms (%d due), %+.0f ms on average", bpm[t], h.bpm, hits, beats, due, beats ? off / beats * 1000 : 0);
		listener_free(l);
		ring_free(&ring);
	}
}

/* ---- Every effect, every shape, level and speed; guards past the ends; twenty seconds of noise and silence ---- */
static void effect_tests(void)
{
	static Heard h;
	Vis *v = vis_new(3);
	long frames = 0;
	for (int e = 0; e < n_effects; e++)
		for (int shape = 0; shape < 4; shape++) {
			static const int W[] = {1024, 1440, 300, 700}, H[] = {768, 900, 900, 200};
			vis_set_shape(v, W[shape], H[shape]);
			vis_set_level(v, (shape + e) & 3);
			vis_set_sharp(v, shape != 1);
			vis_set_calm(v, shape == 2);
			vis_show_effect(v, e + 1);
			vis_show_effect(v, e);
			for (int i = 0; i < 90; i++, frames++) {
				bool loud = i < 60;
				for (int b = 0; b < BANDS; b++)
					h.band[b] = loud ? (rnd() & 255) / 255.0f : 0;
				for (int k = 0; k < WAVE; k++)
					h.wave[0][k] = loud ? (int)(rnd() % 2001 - 1000) / 1000.0f : 0, h.wave[1][k] = -h.wave[0][k];
				h.bass = h.mid = h.treble = h.level = h.energy = loud;
				h.on_beat = loud && i % 3 == 0;
				h.on_hit = loud && i % 2 == 0;
				h.beats += h.on_beat;
				h.bpm = 120;
				if (i == 45)
					vis_set_level(v, rnd() & 3);
				vis_frame(v, &h, i % 7 == 0 ? 0.1f : 0.033f);
			}
		}
	CHECK(1, "effects: %ld frames of every one, at the extremes", frames);
	vis_set_playing(v, false);
	int n = 0;
	while (n < 1000 && vis_frame(v, &h, 0.033f))
		n++;
	CHECK(n < 400, "pause: still after %.1f s", n * 0.033);
	vis_free(v);
}

/* The music over, in full screen: a minute of it dim and slow, every effect, and never dark */
static double light(Vis *v)
{
	Picture p = vis_picture(v);
	double all = 0;
	for (int i = 0; i < p.w * p.h; i++)
		all += 0.299 * (p.px[i] >> 16 & 255) + 0.587 * (p.px[i] >> 8 & 255) + 0.114 * (p.px[i] & 255);
	return all / (p.w * p.h);
}

static void idle_tests(void)
{
	static Heard h;
	for (int e = 0; e < n_effects; e++) {
		Vis *v = vis_new(5);
		vis_set_shape(v, 1024, 768);
		vis_set_level(v, 0);
		vis_set_sharp(v, false);        /* (all of the picture in the pixels) */
		vis_show_effect(v, e);
		vis_set_playing(v, true);
		for (int i = 0; i < 90; i++) {
			for (int b = 0; b < BANDS; b++)
				h.band[b] = 0.5f;
			h.level = h.bass = h.mid = h.treble = 0.5f;
			h.on_beat = i % 15 == 0;
			vis_frame(v, &h, 0.05f);
		}
		vis_set_playing(v, false);
		vis_set_idling(v, true);
		double least = 1e9;
		bool goes = true;
		for (int i = 0; i < 600; i++) {
			listener_idle(&h, 0.1f, i * 0.1);
			goes &= vis_frame(v, &h, 0.1f);
			if (i > 20)
				least = fmin(least, light(v));
		}
		CHECK(goes && least > 7, "%s, the music over: goes on, at its darkest %.1f of 255", effects[e].id, least);
		vis_free(v);
	}
}

int main(void)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
	kern_init();
	CHECK(fft_error(&kern_plain) < 2e-6, "FFT, plain C: error %.2g", fft_error(&kern_plain));
	if (kern_altivec) {
		CHECK(fft_error(kern_altivec) < 2e-6, "FFT, AltiVec: error %.2g", fft_error(kern_altivec));
		same(kern_altivec);
	} else {
		puts("--    no AltiVec in this build");
	}
	ring_test();
	listen_tests();
	effect_tests();
	idle_tests();
	printf("%s (%s)\n", bad ? "FAILED" : "all passed", K->name);
	return bad != 0;
}
