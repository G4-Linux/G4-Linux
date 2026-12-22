/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Music's visualiser. Its parts, none of which know about Music itself:
 *
 *   kern.c    the few loops that touch every pixel, and the FFT: written for AltiVec, and
 *             again in plain C that gives the same results
 *   tap.c     hears what Music plays: copies each buffer GStreamer sends to the speakers
 *             into a ring, without locks or allocation, with the time it will be heard
 *   listen.c  what the music is doing: spectrum, bands, loudness, beats, sections
 *   fx.c      the effects
 *   vis.c     which effect shows, the change from one to the next, pausing, the level of
 *             detail, and the limit on flashing
 *   view.c    the picture on the screen (OpenGL 1.x, or X alone), full screen, keys
 *
 * How a frame is made. The effects paint a small picture (the field: 320x240 or so, 32-bit)
 * on the processor, which the graphics chip scales to the window: glows, smoke and colour
 * need no more, and it costs the same on every Mac. What must be sharp (lines, stars,
 * bars, a ridge of mountains) goes in a list of triangles (the overlay), which OpenGL draws at
 * the window's own size over the field; without OpenGL they're drawn into the field.
 */
#pragma once
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ---- kern.c ---- */
#define FFT_N 1024                      /* samples in, FFT_N / 2 bands of power out */
#define WARP_CELL 16                    /* the warp's map has a point every 16 pixels */
#define SHADE_CELL 8
#define PAL_BITS 9
#define PAL_N (1 << PAL_BITS)
#define KAL 128                         /* the kaleidoscope's picture, KAL square, and a ... */
#define KAL_STRIDE 144                  /* ... row and a column more, so it wraps */

typedef struct {
	const char *name;
	/* Complex FFT of FFT_N / 2 points, in place; re, im 16-byte aligned. */
	void (*fft)(float *re, float *im);
	/* dst(x,y) = src(map(x,y)) * gain - fade. map: (w/16+1)*(h/16+1) points of x, y in 16.16
	 * pixels, all within 0..w-2, 0..h-2. gain: r, g, b, 0..32767 (of 32768); fade: 1/128ths of a step. */
	void (*warp)(uint32_t *dst, const uint32_t *src, int w, int h, const int32_t *map, const int16_t gain[3], int fade);
	/* dst = palette(phase) * light, or added to what's there. phase: 65536 to a turn of the
	 * palette; light: 0..32767; each (w/8+1)*(h/8+1) points, w and h multiples of 8 (stride: 16). */
	void (*shade)(uint32_t *dst, int stride, int w, int h, const uint16_t *phase, const int16_t *light, const uint32_t *pal, bool add);
	/* One quarter of a kaleidoscope: tex seen through map (x, y in 1/64 texel) turned by m (2.14), moved by o (1/64 texel) */
	void (*kaleido)(uint32_t *dst, int stride, int w, int h, const int16_t *map, const int16_t m[4], const int16_t o[2],
			const uint32_t *tex);
	/* dst = a + (b - a) * k / 256; dst may be a or b */
	void (*blend)(uint32_t *dst, const uint32_t *a, const uint32_t *b, int n, int k);
	/* px *= gain, a row of 0..32767 */
	void (*dim)(uint32_t *px, const int16_t *gain, int n);
	/* dst = src from right to left */
	void (*mirror)(uint32_t *dst, const uint32_t *src, int n);
} Kern;
extern const Kern kern_plain;
extern const Kern *kern_altivec;        /* NULL where it wasn't built in */
extern const Kern *K;                   /* the one to use */
void kern_init(void);
void *kern_alloc(size_t bytes);         /* 16-byte aligned, zeroed; free() */

/* ---- tap.c ---- */
#define RING_BITS 17
#define RING_N (1 << RING_BITS)         /* frames: three seconds at 44.1 kHz */
#define MARKS 512                       /* the last buffers' times */
typedef struct {
	_Atomic uint32_t *pcm;          /* RING_N frames, left in the high half and right in the low */
	_Atomic uint32_t head;          /* frames written, ever (it wraps) */
	struct {
		_Atomic uint32_t frame;
		_Atomic uint32_t t_lo, t_hi;    /* running time, ns */
		_Atomic uint32_t rate;
	} mark[MARKS];
	_Atomic uint32_t marks;         /* marks written, ever */
	_Atomic uint32_t floor;         /* marks before this one are from before the last jump */
	_Atomic uint32_t epoch;         /* changes at each jump (a seek, a new song by hand) */
} Ring;
bool ring_init(Ring *r);
void ring_free(Ring *r);
/* The writer's side: only the thread that plays. No locks, no allocation. */
void ring_mark(Ring *r, int64_t running_ns, uint32_t rate);
void ring_write(Ring *r, const int16_t *stereo, uint32_t frames);
void ring_jump(Ring *r);
/* The reader's: which frame is heard at this running time; false: none known */
bool ring_frame_at(const Ring *r, int64_t running_ns, uint32_t *frame, uint32_t *rate);
/* Frames [first, first + n) copied out; false if they've gone or aren't there yet. */
bool ring_last(const Ring *r, int64_t *running_ns);     /* when the newest buffer begins; false: none since a jump */
bool ring_read(const Ring *r, uint32_t first, uint32_t n, int16_t *out);

/* ---- listen.c ---- */
#define BANDS 40
#define WAVE 512
typedef struct {
	float wave[2][WAVE];            /* what is heard now, -1..1, evened out in loudness; starts at a rising crossing */
	float band[BANDS];              /* the spectrum, low to high, 0..1 */
	float bass, mid, treble;        /* 0..1, 0.5 about usual for this music */
	float level;                    /* how loud it is now, against how loud it has been, 0..1 */
	float energy;                   /* how lively the music is, over several seconds: 0 a lullaby, 1 a party */
	float beat;                     /* 1 on a beat, falling away before the next */
	float hit;                      /* the same, for any sharp sound */
	bool on_beat, on_hit;           /* this frame */
	float phase;                    /* 0..1 from one beat to the next */
	float bpm, sure;                /* the tempo, and how sure of it, 0..1 */
	uint32_t beats;                 /* counted */
	bool moment;                    /* the music has just changed (a new section): a good time for a change */
	bool sound;                     /* there is something to hear */
} Heard;

typedef struct Listener Listener;
Listener *listener_new(void);
void listener_free(Listener *l);
void listener_reset(Listener *l);
void listener_idle(Heard *h, float dt, double t);       /* no sound, but a picture that breathes slowly instead of going out */
/* What is heard at running time `ns` (the ring may well hold more: it looks ahead). dt: seconds since the last call. */
void listener_hear(Listener *l, const Ring *r, int64_t ns, float dt, Heard *out);
void listener_quiet(Heard *h, float dt);        /* nothing playing: everything dies away */

/* ---- The overlay (vis.c) ---- */
typedef struct {
	float x, y;                     /* y -1 (top) .. 1, x -aspect .. aspect */
	float u, v;                     /* in the sprites' picture */
	uint8_t c[4];                   /* red, green, blue, cover (0: light added; 255: paint) */
} Vert;
#define SPRITES 128                     /* the sprites' picture is this square, one byte a pixel */
typedef struct {
	Vert *v;                        /* triangles */
	int n, cap;
	float gain;                     /* multiplies the colours of what's added from here on */
} Overlay;
typedef struct { float r, g, b; } Rgb;
const uint8_t *sprites(void);
void ov_dot(Overlay *o, float x, float y, float r, Rgb c);              /* a soft light */
void ov_star(Overlay *o, float x, float y, float r, Rgb c);             /* a small, sharper one */
void ov_quad(Overlay *o, const float xy[8], const Rgb c[4], float cover);       /* round its edge */
void ov_line(Overlay *o, const float *xy, const Rgb *c, int n, float width, bool closed);       /* soft-edged */
/* The triangles drawn into a picture (w x h pixels). */
void ov_paint(const Vert *v, int n, uint32_t *px, int stride, int w, int h, float aspect);

/* ---- fx.c ---- */
typedef struct {
	int w, h;                       /* the field: multiples of 16 */
	uint32_t *px;                   /* paint this */
	const uint32_t *was;            /* the last frame's (this effect's own) */
	float aspect;
	float t, dt;                    /* seconds, running slower when calm */
	float step;                     /* dt in thirtieths of a second */
	float punch;                    /* how much to make of beats: 1, or less when calm */
	int level;                      /* detail, 0..3 */
	bool fresh;                     /* the effect has just come on */
	const Heard *a;
	Overlay *o;
	void *tmp;                      /* 512 kB of scratch */
} Frame;
typedef struct {
	const char *id, *name;
	float mood;                     /* the energy it suits, 0..1 */
	void (*start)(void);
	void (*field)(Frame *f);
	void (*over)(Frame *f);         /* may be NULL */
	int fps;                        /* frames a second it needs, and no more: 20 for the slow ones */
	int less;                       /* this much less detail than the others: it costs more */
} Effect;
extern const Effect effects[];
extern const int n_effects;
Rgb hue(float turn, float light);       /* an even ring of colours; light 0..1 */

/* ---- vis.c ---- */
#define GX 8
#define GY 6                            /* the flash limit's cells */
typedef struct Vis Vis;
Vis *vis_new(uint32_t seed);
void vis_free(Vis *v);
void vis_set_shape(Vis *v, int width, int height);      /* the window's */
void vis_set_calm(Vis *v, bool calm);
void vis_set_sharp(Vis *v, bool sharp);                 /* false: paint the overlay into the field (no OpenGL) */
void vis_set_level(Vis *v, int level);                  /* 0..3 */
int vis_level(const Vis *v);
void vis_step_effect(Vis *v, int by);                   /* by hand: the next, or the one before */
void vis_show_effect(Vis *v, int which);
int vis_effect(const Vis *v);
void vis_lock_effect(Vis *v, bool on);
bool vis_locked(const Vis *v);
void vis_new_track(Vis *v);
void vis_set_playing(Vis *v, bool playing);
void vis_set_idling(Vis *v, bool idling);        /* while not playing: dim and slow, but it goes on */
/* Makes the next frame. False: it's still (paused and settled); no need to call until playing. */
bool vis_frame(Vis *v, const Heard *a, float dt);
typedef struct {
	const uint32_t *px;             /* w x h, no gaps */
	int w, h;
	float aspect;
	const Vert *v;
	int n;
} Picture;
Picture vis_picture(const Vis *v);
int vis_limited(const Vis *v);          /* frames the flash limit has touched so far */
