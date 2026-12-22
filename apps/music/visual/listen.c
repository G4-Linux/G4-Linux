/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * What the music is doing. The sound is taken 86 times a second in steps (hops) of about 11.6 ms: a
 * spectrum of the last 23 ms, forty bands from 40 Hz to 16 kHz, how much louder each band
 * has just become (the onset strength), and from that a tempo and where the beats fall.
 * All of it runs ahead of what is heard, as far as the sound already waiting to be played
 * allows (at most LOOK hops), so a beat is known by the time it sounds; the picture then looks up
 * the hop that is being heard.
 *
 * Tempo: how well the onsets of the last six seconds match themselves some lag later
 * (autocorrelation), favouring lags near half a second. Beats: every hop has a score, its onset plus the best
 * score about one beat earlier; the beats are where that score peaks, one tempo apart.
 * Music with no clear beat gives "hits" instead, where the onset strength stands out.
 */
#include "vis.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define HOPS 512                        /* kept: six seconds */
#define LOOK 9                          /* hops looked ahead: 0.1 s */
#define HZ 86.13f                       /* hops a second (512 frames at 44.1 kHz) */
#define LAG_MIN 28                      /* 185 beats a minute */
#define LAG_MAX 104                     /* 50 */

typedef struct {
	float band[BANDS];
	float bass, mid, treble, loud, onset;
	bool beat, hit, moment;
	float beat_score;
} Hop;

struct Listener {
	Hop hop[HOPS];
	int64_t n;                      /* hops made */
	uint32_t next;                  /* the frame the next hop starts at */
	uint32_t rate, len, epoch;
	bool going;
	float window[FFT_N], tw_r[FFT_N / 2], tw_i[FFT_N / 2];
	float *re, *im;
	float last_mag[2][BANDS], last_low[2][9];       /* the last two hops, for the rise */
	float gain_band[BANDS];         /* the usual top of each band */
	float usual, top;               /* loudness, over seconds */
	float onset_mean, onset_dev;
	float score[HOPS];
	float lag, sure;
	int64_t last_beat, next_beat, last_hit, last_moment;
	float slow[BANDS], fast[BANDS]; /* the spectrum's shape over 12 s and 2 s */
	float slow_loud, fast_loud;
	float energy;
	int64_t heard;                  /* the hop last shown */
	Heard out;
	int16_t pcm[2 * FFT_N];
};

static float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

Listener *listener_new(void)
{
	kern_init();
	Listener *l = calloc(1, sizeof *l);
	if (!l)
		return NULL;
	l->re = kern_alloc(FFT_N / 2 * sizeof(float));
	l->im = kern_alloc(FFT_N / 2 * sizeof(float));
	for (int i = 0; i < FFT_N; i++)
		l->window[i] = (float)((0.5 - 0.5 * cos(2 * M_PI * i / FFT_N)) / 32768 / (FFT_N / 2));     /* (a full tone: about 1) */
	for (int i = 0; i < FFT_N / 2; i++) {
		l->tw_r[i] = (float)cos(-2 * M_PI * i / FFT_N);
		l->tw_i[i] = (float)sin(-2 * M_PI * i / FFT_N);
	}
	listener_reset(l);
	return l;
}

void listener_free(Listener *l)
{
	if (!l)
		return;
	free(l->re);
	free(l->im);
	free(l);
}

void listener_reset(Listener *l)
{
	memset(l->hop, 0, sizeof l->hop);
	memset(l->score, 0, sizeof l->score);
	memset(l->last_mag, 0, sizeof l->last_mag);
	memset(l->slow, 0, sizeof l->slow);
	memset(l->fast, 0, sizeof l->fast);
	for (int i = 0; i < BANDS; i++)
		l->gain_band[i] = 1e-3f;
	l->n = 0;
	l->going = false;
	l->usual = l->top = 0;
	l->onset_mean = l->onset_dev = 0;
	l->lag = 43;
	l->sure = 0;
	l->last_beat = l->next_beat = l->last_hit = l->last_moment = -1000;
	l->slow_loud = l->fast_loud = 0;
	l->energy = 0.4f;
	l->heard = -1;
}

/* The power of FFT_N real samples, FFT_N / 2 bands: two halves as one complex transform, then taken apart. */
static void spectrum(Listener *l, const int16_t *pcm, float *mag)
{
	float *re = l->re, *im = l->im;
	const int H = FFT_N / 2;
	for (int i = 0; i < H; i++) {
		re[i] = ((float)pcm[4 * i] + pcm[4 * i + 1]) * l->window[2 * i] * 0.5f;
		im[i] = ((float)pcm[4 * i + 2] + pcm[4 * i + 3]) * l->window[2 * i + 1] * 0.5f;
	}
	K->fft(re, im);
	mag[0] = 0;
	for (int k = 1; k < H; k++) {
		float ar = re[k], ai = im[k], br = re[H - k], bi = -im[H - k];
		float er = ar + br, ei = ai + bi, or = ai - bi, oi = br - ar;     /* even part; odd part times -i */
		float r = er + or * l->tw_r[k] - oi * l->tw_i[k], i = ei + or * l->tw_i[k] + oi * l->tw_r[k];
		mag[k] = r * r + i * i;
	}
}

static Hop *hop_at(Listener *l, int64_t n) { return &l->hop[n & (HOPS - 1)]; }

static void find_tempo(Listener *l)
{
	int have = l->n < HOPS ? (int)l->n : HOPS;
	if (have < 200)
		return;
	static float x[HOPS];
	float mean = 0;
	for (int i = 0; i < have; i++)
		mean += x[i] = hop_at(l, l->n - have + i)->onset;
	mean /= have;
	float power = 0;
	for (int i = 0; i < have; i++) {
		x[i] -= mean;
		power += x[i] * x[i];
	}
	if (power < 1e-6f * have) {
		l->sure *= 0.8f;
		return;
	}
	static float ac[2 * LAG_MAX + 2];
	for (int lag = LAG_MIN / 2; lag <= 2 * LAG_MAX + 1; lag++) {
		float s = 0;
		int m = have - lag;
		for (int i = 0; i < m; i++)
			s += x[i] * x[i + lag];
		ac[lag] = m > 0 ? s / power * have / (m + 40) : 0;
	}
	float best = 0;
	int at = 0;
	static float sc[LAG_MAX + 2];
	for (int lag = LAG_MIN; lag <= LAG_MAX; lag++) {
		float twice = fmaxf(ac[2 * lag], fmaxf(ac[2 * lag - 1], ac[2 * lag + 1]));
		float o = log2f(lag / 43.0f);
		float s = (ac[lag] + 0.6f * twice) * expf(-0.5f * o * o / (0.75f * 0.75f));
		if (l->sure > 0.2f && fabsf(lag - l->lag) < 2.5f)
			s *= 1.25f;     /* (a tempo holds unless another is plainly better) */
		sc[lag] = s;
		if (s > best) {
			best = s;
			at = lag;
		}
	}
	/* (sure only if the onsets are plain ones: chords swelling against each other make patterns too) */
	float sure = at ? clamp01((ac[at] - 0.08f) / 0.35f) * clamp01((sqrtf(power / have) - 0.045f) / 0.06f) : 0;
	l->sure += (sure - l->sure) * 0.4f;
	if (!at)
		return;
	float fine = (float)at;
	if (at > LAG_MIN && at < LAG_MAX) {
		float a = sc[at - 1], b = sc[at], c = sc[at + 1], d = a - 2 * b + c;
		if (d < 0)
			fine += fmaxf(-0.5f, fminf(0.5f, 0.5f * (a - c) / d));
	}
	l->lag = fabsf(fine - l->lag) < 3 ? l->lag + (fine - l->lag) * 0.3f : fine;
}

static void make_hop(Listener *l)
{
	static float mag[FFT_N / 2];
	spectrum(l, l->pcm, mag);
	Hop *h = hop_at(l, l->n);
	memset(h, 0, sizeof *h);
	float per = (float)l->rate / l->len / FFT_N, loud = 0, rise = 0, drum = 0, low = 0;
	float now[BANDS], mags[BANDS];
	for (int b = 0; b < BANDS; b++) {
		/* 40 Hz to 16 kHz, evenly by ear */
		float f0 = 40 * powf(400, (float)b / BANDS), f1 = 40 * powf(400, (float)(b + 1) / BANDS);
		float k0 = f0 / per, k1 = fmaxf(f1 / per, k0 + 1);
		int i0 = (int)k0, i1 = (int)ceilf(k1);
		float s = 0;
		for (int i = i0 < 1 ? 1 : i0; i <= i1 && i < FFT_N / 2; i++) {
			float w = fminf((float)i + 1, k1) - fmaxf((float)i, k0);
			if (w > 0)
				s += mag[i] * w;
		}
		float m = sqrtf(s) * (1 + 1.6f * b / BANDS);     /* (music falls away towards the treble) */
		now[b] = m;
		loud += s;
		/* against the usual top of this band and of its neighbours, so each has its say but a quiet one stays quiet */
		l->gain_band[b] = fmaxf(m, l->gain_band[b] * 0.9988f);
	}
	loud = sqrtf(loud);
	float all = 1e-3f;
	for (int b = 0; b < BANDS; b++)
		all = fmaxf(all, l->gain_band[b]);
	for (int b = 0; b < BANDS; b++) {
		float v = now[b] / (0.75f * l->gain_band[b] + 0.25f * all + 1e-3f);
		h->band[b] = clamp01(powf(v, 0.85f) * 1.12f);
		/* Louder than this band and its neighbours were two hops ago: a note that wavers, or two that beat
		 * against each other, isn't a new one */
		const float *q = l->last_mag[l->n & 1];
		float lm = logf(1 + 20 * now[b] / (all + 1e-3f)), d = lm - fmaxf(q[b], fmaxf(b ? q[b - 1] : 0, b < BANDS - 1 ? q[b + 1] : 0));
		mags[b] = lm;
		if (b < 9) {            /* the drum: how much, not how many times, louder */
			drum = fmaxf(drum, now[b] - fmaxf(l->last_low[l->n & 1][b], l->last_low[(l->n + 1) & 1][b]));
			low = fmaxf(low, l->gain_band[b]);
		}
		if (d > 0)
			rise += d * (b < 26 ? 1.0f : 0.7f);
	}
	memcpy(l->last_mag[l->n & 1], mags, sizeof mags);
	memcpy(l->last_low[l->n & 1], now, sizeof l->last_low[0]);
	h->loud = loud;
	h->onset = rise / BANDS + 0.3f * drum / (low + 1e-3f);
	for (int b = 0; b < BANDS; b++) {
		if (b < 9)
			h->bass += h->band[b] / 9;
		else if (b < 26)
			h->mid += h->band[b] / 17;
		else
			h->treble += h->band[b] / 14;
	}
	l->top = fmaxf(loud, l->top * 0.9994f);
	l->usual += (loud - l->usual) * (l->n < 200 ? 0.02f : 0.003f);

	/* Does this one stand out? */
	float e = h->onset - l->onset_mean;
	bool quiet = loud < 0.004f;
	if (!quiet && l->n > 8 && e > 2.2f * l->onset_dev + 0.035f && l->n - l->last_hit > 11) {
		h->hit = true;
		l->last_hit = l->n;
	}
	l->onset_mean += e * 0.02f;
	l->onset_dev += (fabsf(e) - l->onset_dev) * 0.02f;

	/* The beats: this hop's score, then where the next one falls */
	int p0 = (int)(l->lag * 0.5f), p1 = (int)(l->lag * 2);
	float best = 0;
	for (int v = p0; v <= p1 && v < l->n; v++) {
		float r = logf(v / l->lag) * 5;
		best = fmaxf(best, l->score[(l->n - v) & (HOPS - 1)] * expf(-0.5f * r * r));
	}
	l->score[l->n & (HOPS - 1)] = 0.2f * fmaxf(0, e) + 0.8f * best;
	if (l->sure > 0.12f) {
		if (l->next_beat < l->n - (int64_t)l->lag)
			l->next_beat = l->n;            /* (just begun) */
		if (l->n >= l->next_beat) {
			h->beat = !quiet;
			l->last_beat = l->n;
			l->next_beat = l->n + (int64_t)(l->lag + 0.5f);
		} else if (l->n == l->last_beat + (int64_t)(l->lag * 0.6f)) {
			/* Partway to the next: where, in the last beat's length, was the score highest? The next is one tempo on. */
			float top = -1;
			int64_t where = 0;
			for (int v = 0; v < (int)(l->lag + 0.5f) && v < l->n; v++) {
				float s = l->score[(l->n - v) & (HOPS - 1)];
				if (s > top) {
					top = s;
					where = l->n - v;
				}
			}
			int64_t next = where + (int64_t)(l->lag + 0.5f);
			int64_t least = l->last_beat + (int64_t)(l->lag * 0.7f);
			l->next_beat = next < least ? next + (int64_t)(l->lag + 0.5f) : next;
		}
	} else if (h->hit && l->n - l->last_beat > 24) {
		h->beat = true;                         /* no tempo: what stands out will do */
		l->last_beat = l->n;
	}
	if (l->n % 43 == 0)
		find_tempo(l);

	/* A new section: the last two seconds unlike the last twelve, in shape or in loudness */
	float diff = 0, sum = 1e-6f;
	for (int b = 0; b < BANDS; b++) {
		l->slow[b] += (h->band[b] - l->slow[b]) * 0.001f;
		l->fast[b] += (h->band[b] - l->fast[b]) * 0.006f;
		diff += fabsf(l->fast[b] - l->slow[b]);
		sum += l->slow[b];
	}
	l->slow_loud += (loud - l->slow_loud) * 0.001f;
	l->fast_loud += (loud - l->fast_loud) * 0.006f;
	float jump = fabsf(l->fast_loud - l->slow_loud) / (l->slow_loud + 0.005f);
	if (l->n > 1300 && l->n - l->last_moment > 1300 && (diff / sum > 0.42f || jump > 0.6f)) {
		h->moment = true;
		l->last_moment = l->n;
		memcpy(l->slow, l->fast, sizeof l->slow);
		l->slow_loud = l->fast_loud;
	}
	/* Lively: a sure, quick beat, sharp onsets, a full spectrum */
	float tempo = HZ * 60 / l->lag;
	float busy = clamp01(l->onset_mean * 8.5f) * 0.55f + clamp01((tempo - 70) / 70) * l->sure * 0.3f +
		     clamp01(l->slow_loud > 0 ? h->treble : 0) * 0.3f;
	l->energy += (clamp01(busy) - l->energy) * (l->n < 400 ? 0.008f : 0.002f);
	l->n++;
}

static float toward(float v, float to, float dt, float up, float down)
{
	return v + (to - v) * (1 - expf(-dt / (to > v ? up : down)));
}

void listener_idle(Heard *h, float dt, double t)
{
	float slow = (float)fmod(t, 6283.18), all = 0;
	for (int b = 0; b < BANDS; b++) {
		float v = 0.34f + 0.16f * sinf(slow * 0.7f + b * 0.31f) + 0.08f * sinf(slow * 1.1f - b * 0.17f);
		h->band[b] = toward(h->band[b], v, dt, 1.2f, 1.2f);
		all += h->band[b] / BANDS;
	}
	for (int i = 0; i < WAVE; i++) {
		float w = 0.16f * sinf(6.2832f * 3 * i / WAVE + slow * 0.9f) + 0.08f * sinf(6.2832f * 5 * i / WAVE - slow * 0.6f);
		h->wave[0][i] = toward(h->wave[0][i], w, dt, 0.6f, 0.6f);
		h->wave[1][i] = toward(h->wave[1][i], w, dt, 0.6f, 0.6f);
	}
	h->bass = toward(h->bass, all, dt, 1.2f, 1.2f);
	h->mid = toward(h->mid, all, dt, 1.2f, 1.2f);
	h->treble = toward(h->treble, all, dt, 1.2f, 1.2f);
	h->level = toward(h->level, 0.4f, dt, 1.2f, 1.2f);
	/* A soft beat now and then: some effects are lit by nothing else */
	h->on_beat = floor(t / 1.6) != floor((t - dt) / 1.6);
	h->beats += h->on_beat;
	h->beat = h->on_beat ? 0.5f : h->beat * expf(-dt / 0.6f);
	h->hit *= expf(-dt / 0.2f);
	h->on_hit = h->moment = h->sound = false;
}

void listener_quiet(Heard *h, float dt)
{
	for (int b = 0; b < BANDS; b++)
		h->band[b] = toward(h->band[b], 0, dt, 0.1f, 0.5f);
	float k = expf(-dt / 0.35f);
	for (int i = 0; i < WAVE; i++) {
		h->wave[0][i] *= k;
		h->wave[1][i] *= k;
	}
	h->bass = toward(h->bass, 0, dt, 1, 0.6f);
	h->mid = toward(h->mid, 0, dt, 1, 0.6f);
	h->treble = toward(h->treble, 0, dt, 1, 0.6f);
	h->level = toward(h->level, 0, dt, 1, 0.8f);
	h->beat *= expf(-dt / 0.25f);
	h->hit *= expf(-dt / 0.2f);
	h->on_beat = h->on_hit = h->moment = h->sound = false;
}

void listener_hear(Listener *l, const Ring *r, int64_t ns, float dt, Heard *out)
{
	uint32_t frame, rate, epoch = atomic_load_explicit(&r->epoch, memory_order_acquire);
	Heard *h = &l->out;
	if (!ring_frame_at(r, ns, &frame, &rate)) {
		listener_quiet(h, dt);
		*out = *h;
		return;
	}
	/* Very high rates: every second (or fourth) sample, as the bands stop at 16 kHz */
	uint32_t len = rate >= 128000 ? 4 : rate >= 64000 ? 2 : 1;
	uint32_t span = FFT_N * len, hop = rate == 44100 * len ? 512 * len : (uint32_t)(rate / HZ);
	if (!l->going || rate != l->rate || epoch != l->epoch || (int32_t)(frame - l->next) > (int32_t)rate ||
	    (int32_t)(l->next - frame) > (int32_t)rate) {
		/* A new start (or we fell far behind): from a little before now. What the music was like is kept. */
		l->next = frame - span;
		l->rate = rate;
		l->len = len;
		l->epoch = epoch;
		l->going = true;
	}
	static int16_t wide[FFT_N * 2 * 4 + 8];
	for (int k = 0; k < 24; k++) {
		/* A hop is of the moment its window is centred on. */
		if ((int32_t)(l->next + span / 2 - frame) > (int32_t)(LOOK * hop))
			break;
		if (!ring_read(r, l->next, span, wide)) {
			if ((int32_t)(atomic_load_explicit(&r->head, memory_order_relaxed) - l->next) > RING_N / 2)
				l->next = frame - span;         /* gone: skip on */
			break;
		}
		for (int i = 0; i < FFT_N; i++) {
			l->pcm[2 * i] = wide[2 * i * len];
			l->pcm[2 * i + 1] = wide[2 * i * len + 1];
		}
		make_hop(l);
		l->next += hop;
	}
	if (!l->n) {
		listener_quiet(h, dt);
		*out = *h;
		return;
	}
	/* The hop heard now */
	int64_t back = (int32_t)(l->next - hop + span / 2 - frame) / (int32_t)hop;
	int64_t at = l->n - 1 - (back < 0 ? 0 : back);
	if (at < 0)
		at = 0;
	h->on_beat = h->on_hit = h->moment = false;
	if (l->heard < at - 12 || l->heard > at)
		l->heard = at - 1;
	const Hop *o = hop_at(l, at);
	float peak[BANDS] = {0}, b_ = 0, m_ = 0, t_ = 0;
	for (int64_t i = l->heard + 1; i <= at; i++) {
		const Hop *q = hop_at(l, i);
		h->on_beat |= q->beat;
		h->on_hit |= q->hit;
		h->moment |= q->moment;
		h->beats += q->beat;
		for (int b = 0; b < BANDS; b++)
			peak[b] = fmaxf(peak[b], q->band[b]);
		b_ = fmaxf(b_, q->bass), m_ = fmaxf(m_, q->mid), t_ = fmaxf(t_, q->treble);
	}
	if (l->heard >= at) {
		memcpy(peak, o->band, sizeof peak);
		b_ = o->bass, m_ = o->mid, t_ = o->treble;
	}
	l->heard = at;
	h->sound = o->loud > 0.003f;
	float open = clamp01(o->loud / 0.02f);           /* near-silence stays still, whatever it's measured against */
	for (int b = 0; b < BANDS; b++)
		h->band[b] = toward(h->band[b], peak[b] * open, dt, 0.02f, 0.16f);
	h->bass = toward(h->bass, b_ * open, dt, 0.03f, 0.18f);
	h->mid = toward(h->mid, m_ * open, dt, 0.04f, 0.2f);
	h->treble = toward(h->treble, t_ * open, dt, 0.03f, 0.16f);
	h->level = toward(h->level, clamp01(o->loud / (l->top + 0.01f)) * open, dt, 0.06f, 0.35f);
	h->energy = l->energy;
	h->sure = l->sure;
	h->bpm = HZ * 60 / l->lag;
	float beat_len = l->lag / HZ;
	h->beat = h->on_beat ? 1 : h->beat * expf(-dt / (0.38f * fminf(beat_len, 0.6f)));
	h->hit = h->on_hit ? 1 : h->hit * expf(-dt / 0.12f);
	/* Between beats: from the last heard towards the next foreseen */
	int64_t last = at;
	while (last > at - HOPS / 2 && last > 0 && !hop_at(l, last)->beat)
		last--;
	h->phase = clamp01((float)(at - last) / l->lag);

	/* The wave itself, evened out: loud or quiet, it fills about the same height. Starting where it rises through
	 * nothing, so a steady note stands still. */
	uint32_t want = WAVE * 2 * len;
	if (ring_read(r, frame - want / 2, want, wide)) {
		/* The fizz taken off (twice an average of seven), or the line is all bristles */
		static float even[2][WAVE * 2];
		for (int c = 0; c < 2; c++) {
			float mid[WAVE * 2], sum = 0;
			for (int i = 0; i < WAVE * 2; i++) {
				sum += wide[2 * i * (int)len + c] - (i >= 7 ? wide[2 * (i - 7) * (int)len + c] : 0);
				mid[i] = sum / 7;
			}
			sum = 0;
			for (int i = 0; i < WAVE * 2; i++) {
				sum += mid[i] - (i >= 7 ? mid[i - 7] : 0);
				even[c][i] = sum / 7;
			}
		}
		int start = 0;
		float best = 0;
		for (int i = 24; i < WAVE; i++) {
			float m = even[0][i] + even[1][i], n = even[0][i + 1] + even[1][i + 1];
			float up = even[0][i + 10] + even[1][i + 10] - even[0][i - 10] - even[1][i - 10];
			if (m <= 0 && n > 0 && up > best) {
				best = up;
				start = i;
			}
		}
		float g = 0.85f / (fmaxf(l->usual * 2.0f, l->top * 0.7f) + 0.02f) / 32768.0f;
		for (int c = 0; c < 2; c++)
			for (int i = 0; i < WAVE; i++) {
				float v = even[c][(start + i) % (WAVE * 2)] * g;
				h->wave[c][i] = v / sqrtf(1 + v * v);
			}
	}
	*out = *h;
}
