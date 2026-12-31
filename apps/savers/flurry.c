/* SPDX-License-Identifier: GPL-2.0-or-later AND BSD-3-Clause */
/* Flurry: ribbons of coloured light that chase one another round the screen, as Mac OS X
 * 10.2 first had them. Calum Robinson wrote it and gave it away, sources and all; the
 * movement, the colours and the glow's picture here are his, by way of XScreenSaver's
 * version of it, and FLURRY-LICENCE beside this file is what he asks to go with them.
 * What's round them is G4 Linux's (saver.c).
 *
 * How it goes: a star flies about, out of sight, dropping a puff of light for each stream
 * as it goes. A stream's spark, out of sight too, pulls every puff towards it, its own
 * eight times as hard as the others'. A puff is drawn as a glow stretched from where it was
 * to where it is, and is gone in two and a half seconds. The picture is never cleared, only
 * dimmed a little each frame, which is where the tails come from.
 *
 * For the graphics chip: that dimming is the whole screen blended once, and the puffs are
 * a few hundred quads in one go. As each frame is drawn over the last one, the back buffer
 * has to keep it: saver.c copies it to the screen, and never swaps the two.
 *
 *   flurry --window 0xID   (the lock screen)
 *   flurry --test          (to try it)
 *
 * Its settings, in ~/.config/g4linux/lock:
 *   flurry.look=classic    or water, fire, psychedelic, rgb, binary, random
 *   flurry.speed=1         0.25 to 4
 *   flurry.detail=high     twice the puffs, half as long: smoother, and twice the work */
#include "saver.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* The original's numbers. */
#define GRAVITY 1500000.0f
#define INCOHESION .07f
#define COLOUR_INCOHERENCE .15f
#define STREAM_SPEED 450.0f
#define FIELD_SPEED 12.0f
#define DISTANCE 2000.0f        /* how far away it all happens */
#define STREAM_SIZE 25000.0f
#define FIELD_RANGE 1000.0f
#define STREAM_BIAS 7.0f
#define MYSTERY 1800.0
#define MAX_ANGLES 16384
#define LIFE 2.5f               /* a puff's, in seconds */
#define TOO_FAST 25000000.0f    /* a puff's speed, squared: it's flung away, and gone */

#define MAX_STREAMS 16
#define MAX_FLURRIES 9
#define SLOWEST 60              /* steps a second there's room for */

typedef enum { RED, MAGENTA, BLUE, CYAN, GREEN, YELLOW, SLOW_CYCLIC, CYCLIC, TIE_DYE, RAINBOW } Colours;

typedef struct {
	const char *name;
	int flurries;           /* so many, each with a star of its own */
	struct {
		int streams;
		Colours colours;
		float expansion, speed, bright;
	} f[3];                 /* (the last of them again for any more) */
} Look;

static const Look LOOKS[] = {
	{"classic", 1, {{5, TIE_DYE, 10000, 1, 1}}},
	{"water", 9, {{1, BLUE, 100, 2, 2}, {1, BLUE, 100, 2, 2}, {1, BLUE, 100, 2, 2}}},
	{"fire", 1, {{12, SLOW_CYCLIC, 10000, .2f, 1}}},
	{"psychedelic", 1, {{10, RAINBOW, 200, 2, 1}}},
	{"rgb", 3, {{3, RED, 100, .8f, 1}, {3, GREEN, 100, .8f, 1}, {3, BLUE, 100, .8f, 1}}},
	{"binary", 2, {{16, TIE_DYE, 1000, .5f, 1}, {16, TIE_DYE, 1000, 1.5f, 1}}},
};
#define N_LOOKS ((int)(sizeof LOOKS / sizeof *LOOKS))

typedef struct {
	float p[3], old[3], v[3];
	float colour[4];
	float born;             /* on the flurry's clock */
	int stream, picture;
	bool alive;
} Puff;

typedef struct {
	int streams;
	Colours colours;
	float expansion, bright, star_speed, star_mystery;
	double seed;
	float star[3], star_old[3];
	float spark[MAX_STREAMS][3], spark_colour[MAX_STREAMS][3];
	Puff *puffs;
	int cap, next;
	bool started;
} Flurry;

static Flurry flurries[MAX_FLURRIES];
static int n_flurries, steps = 1;
static Batch batch;
static unsigned glow;
static bool fresh, can_subtract;
static double since_wipe;

/* XScreenSaver's: never above nought, and so are the colours it changes. */
static float bell(float scale) { return -scale * .5f * (frand() + frand() + frand()); }

/* ---- Movement ---- */

/* Where the star and the sparks are: the same path for both, but for its size and speed. */
static void path(double t, float rate, double mystery, float range, float wobble, float out[3])
{
	double angle = t * rate, point = 2 * M_PI * mystery / MYSTERY;
	float cf = (float)(cos(7 * angle) + cos(3 * angle) + cos(13 * angle)) / 6 + wobble;
	double x = range * cf * cos(11 * (point + 3 * angle));
	double y = range * cf * sin(12 * (point + 4 * angle));
	double z = range * cos(23 * (point + 12 * angle));

	double turn = angle * .501 + 5.01 * mystery / MYSTERY, c = cos(turn), s = sin(turn);
	double x1 = x * c - y * s, y1 = y * c + x * s;
	double x2 = x1 * c - z * s, z2 = z * c + x1 * s;
	double y3 = y1 * c - z2 * s, z3 = z2 * c + y1 * s + DISTANCE;

	turn = angle * 2.501 + 85.01 * mystery / MYSTERY;
	c = cos(turn);
	s = sin(turn);
	out[0] = (float)(x2 * c - y3 * s);
	out[1] = (float)(y3 * c + x2 * s);
	out[2] = (float)z3;
}

static void spark_colour(const Flurry *f, double t, double mystery, float out[3])
{
	float cycle = f->colours == RAINBOW ? 1.5f : f->colours == TIE_DYE ? 4.5f : f->colours == SLOW_CYCLIC ? 120 : 20;
	/* (The plain colours stand still on the cycle; the others go round it.) */
	double at = f->colours < SLOW_CYCLIC ? f->colours / 6.0 * cycle : t + f->seed;
	double rate = 2 * M_PI / cycle, angle = t * (2 * M_PI * FIELD_SPEED / MAX_ANGLES), point = 2 * M_PI * mystery / MYSTERY;
	const double extra[3] = {
		cos(15 * (point + 3 * angle)) + sin(7 * (point + angle)),
		sin(point + angle),
		cos(37 * (point + angle)),
	};
	for (int i = 0; i < 3; i++)
		out[i] = (float)(.109375 * (cos((at + cycle * i / 3) * rate) + 1) + .0625 * (.5 + extra[i]));
}

static void sparks(Flurry *f, double t)
{
	for (int i = 0; i < f->streams; i++) {
		double mystery = 1800 * (i + 1) / 13;
		path(t, (float)(2 * M_PI * FIELD_SPEED / MAX_ANGLES), mystery, FIELD_RANGE, 2, f->spark[i]);
		spark_colour(f, t, mystery, f->spark_colour[i]);
	}
	path(t, (float)(2 * M_PI * 12 / MAX_ANGLES) * f->star_speed, f->star_mystery, 250, .75f, f->star);
}

/* One step of dt seconds, to t. */
static void step(Flurry *f, double t, float dt)
{
	t += f->seed;
	memcpy(f->star_old, f->star, sizeof f->star);
	sparks(f, t);

	/* A new puff for each stream, thrown from the star towards the stream's spark. */
	for (int i = 0; i < f->streams && f->started; i++) {
		Puff *p = &f->puffs[f->next];
		f->next = (f->next + 1) % f->cap;
		float d[3], r2 = 0;
		for (int k = 0; k < 3; k++) {
			d[k] = f->star[k] - f->spark[i][k];
			r2 += d[k] * d[k];
		}
		float pull = STREAM_SPEED * fmaxf(0, 1 + bell(.25f * INCOHESION)) * inv_sqrt(r2 + 1);
		for (int k = 0; k < 3; k++) {
			p->p[k] = p->old[k] = f->star[k];
			p->v[k] = (f->star_old[k] - f->star[k]) * 5 - d[k] * pull;
			p->colour[k] = f->spark_colour[i][k] * (1 + bell(COLOUR_INCOHERENCE));
		}
		p->colour[3] = .85f * (1 + bell(.5f * COLOUR_INCOHERENCE));
		p->born = (float)t;
		p->stream = i;
		p->picture = rnd() & 63;
		p->alive = true;
	}
	f->started = true;

	/* (The original's strength is for its 42.5 frames a second.) */
	const float strength = GRAVITY * 42.5f * dt, drag = powf(.9965f, dt * 85);
	for (int i = 0; i < f->cap; i++) {
		Puff *p = &f->puffs[i];
		if (!p->alive)
			continue;
		float x = p->p[0], y = p->p[1], z = p->p[2], vx = p->v[0], vy = p->v[1], vz = p->v[2];
		for (int j = 0; j < f->streams; j++) {
			float dx = x - f->spark[j][0], dy = y - f->spark[j][1], dz = z - f->spark[j][2];
			/* (+ 1: never quite at the spark, where the pull has no end) */
			float inv = inv_sqrt(dx * dx + dy * dy + dz * dz + 1);
			float pull = strength * inv * inv * inv * (p->stream == j ? 1 + STREAM_BIAS : 1);
			vx -= dx * pull;
			vy -= dy * pull;
			vz -= dz * pull;
		}
		vx *= drag;
		vy *= drag;
		vz *= drag;
		if (!(vx * vx + vy * vy + vz * vz < TOO_FAST)) {
			p->alive = false;
			continue;
		}
		p->v[0] = vx;
		p->v[1] = vy;
		p->v[2] = vz;
		memcpy(p->old, p->p, sizeof p->p);
		p->p[0] = x + vx * dt;
		p->p[1] = y + vy * dt;
		p->p[2] = z + vz * dt;
	}
}

/* ---- The puffs, on the screen ---- */

typedef struct {
	float x, y, ox, oy;     /* where it is, and was, in pixels */
	float w, ow;            /* half its width there */
	float c[4];
} Mark;

static bool mark(const Flurry *f, Puff *p, float t, float bright, Mark *m)
{
	if (!p->alive)
		return false;
	const float ratio = S.w / 1024.0f, age = t - p->born;
	const float width = STREAM_SIZE + age * f->expansion, widest = STREAM_SIZE + LIFE * f->expansion;
	if (age >= LIFE) {
		p->alive = false;
		return false;
	}
	if (p->p[2] < 25 || p->old[2] < 25)
		return false;
	const float a = S.w / p->p[2], b = S.w / p->old[2];
	m->x = p->p[0] * a + S.w * .5f;
	m->y = p->p[1] * a + S.h * .5f;
	if (m->x > S.w + 50 || m->x < -50 || m->y > S.h + 50 || m->y < -50)
		return false;
	m->ox = p->old[0] * b + S.w * .5f;
	m->oy = p->old[1] * b + S.h * .5f;
	m->w = fmaxf(1, width * ratio / p->p[2]);
	m->ow = fmaxf(1, width * ratio / p->old[2]);
	const float c = (1.375f - width / widest) * bright;
	for (int k = 0; k < 4; k++)
		m->c[k] = p->colour[k] * c;
	return true;
}

static void add_puffs(Flurry *f, double t, float bright)
{
	/* A chip that can't keep up draws three in four of them, or half. */
	const int of_four = S.level >= 2 ? 4 : S.level + 2;
	Mark m;
	t += f->seed;
	for (int i = 0; i < f->cap; i++) {
		Puff *p = &f->puffs[i];
		if ((i & 3) >= of_four || !mark(f, p, (float)t, bright, &m))
			continue;
		float dx = m.x - m.ox, dy = m.y - m.oy, len2 = dx * dx + dy * dy;
		if (len2 < 1e-6f)
			continue;
		Vert *q = batch_add(&batch, 4);
		if (!q)
			return;
		float inv = inv_sqrt(len2), ux = dx * inv, uy = dy * inv;
		/* Its length: from as far again behind where it was to as far again ahead,
		 * with the glow's own width at both ends. */
		float ax = dx + ux * m.w, ay = dy + uy * m.w;
		p->picture = (p->picture + 1) & 63;
		float u = (p->picture & 7) * .125f, v = (p->picture >> 3) * .125f;
		const float r = m.c[0], g = m.c[1], b = m.c[2], a = m.c[3];
		q[0] = (Vert){m.x + ax - uy * m.w, m.y + ay + ux * m.w, 0, u, v, r, g, b, a};
		q[1] = (Vert){m.x + ax + uy * m.w, m.y + ay - ux * m.w, 0, u, v + .125f, r, g, b, a};
		q[2] = (Vert){m.ox - ax + uy * m.ow, m.oy - ay - ux * m.ow, 0, u + .125f, v + .125f, r, g, b, a};
		q[3] = (Vert){m.ox - ax - uy * m.ow, m.oy - ay + ux * m.ow, 0, u + .125f, v, r, g, b, a};
	}
}

/* ---- The glow's picture: 64 of them, 32 x 32, each a little different, so that it shimmers ---- */

static void speckle(unsigned char s[32][32])
{
	for (int i = 2; i < 30; i++)
		for (int j = 2; j < 30; j++) {
			for (int n = 1; n <= 32 && rnd() & 1024; n += n)
				s[i][j] = (unsigned char)(s[i][j] + n > 255 ? 255 : s[i][j] + n);
			for (int n = 1; n <= 32 && rnd() & 1024; n += n)
				s[i][j] = (unsigned char)(s[i][j] < n ? 0 : s[i][j] - n);
		}
	for (int pass = 0; pass < 2; pass++) {
		unsigned char to[32][32];
		memcpy(to, s, sizeof to);
		for (int i = 1; i < 31; i++)
			for (int j = 1; j < 31; j++)
				to[i][j] = (unsigned char)((s[i][j] * 4 + s[i - 1][j] + s[i + 1][j] + s[i][j - 1] + s[i][j + 1]) / 8);
		memcpy(s, to, sizeof to);
	}
}

static unsigned make_glow(void)
{
	unsigned char *px = malloc(256 * 256 * 2), s[32][32], first[32][32];
	if (!px)
		return 0;
	for (int n = 0; n < 64; n++) {
		for (int i = 0; i < 32; i++)
			for (int j = 0; j < 32; j++) {
				float r = sqrtf((i - 15.5f) * (i - 15.5f) + (j - 15.5f) * (j - 15.5f));
				float t = r > 15 ? 0 : 255 * cosf(r * (float)M_PI / 31);
				/* (each made from the one before, and the last halfway to the first) */
				s[i][j] = (unsigned char)(!n ? t : n == 63 ? (s[i][j] + first[i][j]) / 2 : (t + 2 * s[i][j]) / 3);
			}
		if (n < 63)
			speckle(s);
		if (!n)
			memcpy(first, s, sizeof first);
		for (int i = 0; i < 32; i++)
			for (int j = 0; j < 32; j++) {
				unsigned char *q = px + (((n >> 3) * 32 + i) * 256 + (n & 7) * 32 + j) * 2;
				q[0] = q[1] = s[i][j];
			}
	}
	/* (Never drawn smaller than it is, but for a puff far off: no smaller sizes of it.) */
	unsigned t = tex_make(256, 256, GL_LUMINANCE_ALPHA, px, TEX_REPEAT);
	free(px);
	return t;
}

/* ---- What saver.c calls ---- */

static bool set_up(void)
{
	const char *want = setting_str("LOOK");
	const Look *l = &LOOKS[0];
	if (want && !strcmp(want, "random"))
		l = &LOOKS[rnd() % N_LOOKS];
	for (int i = 0; want && i < N_LOOKS; i++)
		if (!strcmp(want, LOOKS[i].name))
			l = &LOOKS[i];
	steps = S.detail >= 2 ? 2 : 1;
	n_flurries = l->flurries;
	for (int i = 0; i < n_flurries; i++) {
		Flurry *f = &flurries[i];
		int n = i < 3 ? i : 2;
		*f = (Flurry){.streams = l->f[n].streams, .colours = l->f[n].colours, .expansion = l->f[n].expansion,
			      .star_speed = l->f[n].speed, .bright = l->f[n].bright,
			      .star_mystery = 10 * frand(), .seed = 300 * frand()};
		f->cap = f->streams * (int)(LIFE * SLOWEST + 2);
		f->puffs = calloc(f->cap, sizeof *f->puffs);
		if (!f->puffs)
			return false;
	}
	return true;
}

static bool start(void)
{
	if (!set_up())
		return false;
	int puffs = 0;
	for (int i = 0; i < n_flurries; i++)
		puffs += flurries[i].streams * (int)(LIFE * SLOWEST + 2);
	batch_init(&batch, puffs * 4 * steps);
	glow = make_glow();
	const char *ext = (const char *)glGetString(GL_EXTENSIONS);
	can_subtract = ext && strstr(ext, "GL_EXT_blend_subtract");
	return batch.cap && glow;
}

static void resize(int w, int h)
{
	glViewport(0, 0, w, h);
	glMatrixMode(GL_PROJECTION);
	glLoadIdentity();
	glOrtho(0, w, 0, h, -1, 1);
	glMatrixMode(GL_MODELVIEW);
	glLoadIdentity();
	fresh = true;           /* (nothing to dim: a new size is a new, unknown picture) */
}

static void whole_screen(float grey, float alpha)
{
	glColor4f(grey, grey, grey, alpha);
	glBegin(GL_QUADS);
	glVertex2f(0, 0);
	glVertex2f(S.w, 0);
	glVertex2f(S.w, S.h);
	glVertex2f(0, S.h);
	glEnd();
}

static void draw(double t, double dt)
{
	if (dt <= 0)
		dt = 1.0 / FPS;
	/* No longer than two frames at once: a puff would shoot past its spark. */
	const double each = fmin(dt, 2.0 / FPS) / steps;
	const float bright = (float)pow(each, .75) * 10;
	batch_clear(&batch);
	for (int s = 1; s <= steps; s++)
		for (int i = 0; i < n_flurries; i++) {
			double to = t - (steps - s) * each;
			step(&flurries[i], to, (float)each);
			add_puffs(&flurries[i], to, bright * flurries[i].bright);
		}
	cost_mark();

	glDisable(GL_DEPTH_TEST);
	glDisable(GL_TEXTURE_2D);
	if (fresh) {
		glClearColor(0, 0, 0, 0);
		glClear(GL_COLOR_BUFFER_BIT);
		fresh = false;
	} else {
		glEnable(GL_BLEND);
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		whole_screen(0, (float)fmin(5 * dt, .2));
		/* Dimming by a sixth never ends: a grey of 2 stays 2. So, every other second,
		 * one step off everything too, or old tails would stay for good. */
		since_wipe += dt;
		if (can_subtract && since_wipe > 2) {
			since_wipe = 0;
			glBlendFunc(GL_ONE, GL_ONE);
			glBlendEquation(GL_FUNC_REVERSE_SUBTRACT);
			whole_screen(1 / 255.0f, 0);
			glBlendEquation(GL_FUNC_ADD);
		}
	}
	cost_part("dimming");
	if (!batch.n)
		return;
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE);
	glEnable(GL_ALPHA_TEST);
	glAlphaFunc(GL_GREATER, 0);
	glEnable(GL_TEXTURE_2D);
	glBindTexture(GL_TEXTURE_2D, glow);
	glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
	batch_send(&batch);
	batch_bind(&batch, 1);
	glDrawArrays(GL_QUADS, 0, batch.n);
	batch_unbind(1);
	glDisable(GL_ALPHA_TEST);
	cost_part("puffs");
}

/* Without OpenGL: a moment of it, painted once. */
static void soft_paint(cairo_t *cr, int w, int h)
{
	const double each = 1.0 / FPS;
	const int all = 105, painted = 14;
	(void)h;
	cairo_set_source_rgb(cr, 0, 0, 0);
	cairo_paint(cr);
	if (!set_up())
		return;
	cairo_translate(cr, (w - S.w) / 2.0, (h - S.h) / 2.0);
	for (int n = 1; n <= all; n++) {
		if (n > all - painted) {
			cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
			cairo_set_source_rgba(cr, 0, 0, 0, 5 * each);
			cairo_paint(cr);
			cairo_set_operator(cr, CAIRO_OPERATOR_ADD);
		}
		for (int i = 0; i < n_flurries; i++) {
			Flurry *f = &flurries[i];
			step(f, n * each, (float)each);
			for (int k = 0; k < f->cap && n > all - painted; k++) {
				Mark m;
				if (!mark(f, &f->puffs[k], (float)(n * each + f->seed), (float)pow(each, .75) * 10 * f->bright, &m))
					continue;
				/* (y upwards in the picture above, downwards here) */
				double y = S.h - m.y, r = 1.6 * m.w;
				cairo_pattern_t *p = cairo_pattern_create_radial(m.x, y, 0, m.x, y, r);
				cairo_pattern_add_color_stop_rgba(p, 0, m.c[0], m.c[1], m.c[2], m.c[3]);
				cairo_pattern_add_color_stop_rgba(p, 1, m.c[0], m.c[1], m.c[2], 0);
				cairo_set_source(cr, p);
				cairo_rectangle(cr, m.x - r, y - r, 2 * r, 2 * r);
				cairo_fill(cr);
				cairo_pattern_destroy(p);
			}
		}
	}
	for (int i = 0; i < n_flurries; i++) {
		free(flurries[i].puffs);
		flurries[i].puffs = NULL;
	}
}

int main(int argc, char **argv)
{
	static const SaverInfo info = {
		.name = "flurry",
		.title = "Flurry",
		.keep = true,
		.start = start,
		.resize = resize,
		.draw = draw,
		.soft_paint = soft_paint,
	};
	return saver_main(&info, argc, argv);
}
