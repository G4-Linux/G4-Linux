/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Graphics, part 2: OpenGL as a G4's card has it, version 1.3 at the most and no shaders. Everything's drawn into the back of a double window, ends with
 * glFinish(), and is read back and compared afterwards. */
#include "bench.h"

#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#include <GL/glx.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

enum { CLEAR, FILL, PICTURE, BLEND, SMALL, UPLOAD, READ, FRAME };
enum { SIDE = 512, TEX = 256, MANY = 2048 };		/* MANY triangles of 8 x 8 at a time */

static Display *d;
static Window window;
static uint32_t *texels, *back;
static float *corners;

static void quad(float t)
{
	glBegin(GL_QUADS);
	glTexCoord2f(0, 0); glVertex2f(0, 0); glTexCoord2f(t, 0); glVertex2f(SIDE, 0);
	glTexCoord2f(t, t); glVertex2f(SIDE, SIDE); glTexCoord2f(0, t); glVertex2f(0, SIDE);
	glEnd();
}

static enum state gl_open(struct bench *b)
{
	int want[] = { GLX_RGBA, GLX_DOUBLEBUFFER, GLX_RED_SIZE, 8, GLX_GREEN_SIZE, 8, GLX_BLUE_SIZE, 8, None };
	if (!(d = XOpenDisplay(NULL))) return no(b, SKIPPED, "there's no display");
	int s = DefaultScreen(d), ev, er;
	if (!glXQueryExtension(d, &er, &ev)) return no(b, SKIPPED, "the display has no OpenGL");
	XVisualInfo *v = glXChooseVisual(d, s, want);
	if (!v) return no(b, SKIPPED, "OpenGL has no picture with 24 bits here");
	if (DisplayWidth(d, s) < SIDE || DisplayHeight(d, s) < SIDE) return no(b, SKIPPED, "the display is smaller than %d x %d", SIDE, SIDE);
	XSetWindowAttributes a = { .override_redirect = True, .event_mask = ExposureMask, .colormap = XCreateColormap(d, RootWindow(d, s), v->visual, AllocNone) };
	window = XCreateWindow(d, RootWindow(d, s), (DisplayWidth(d, s) - SIDE) / 2, (DisplayHeight(d, s) - SIDE) / 2, SIDE, SIDE, 0, v->depth, InputOutput, v->visual, CWOverrideRedirect | CWEventMask | CWColormap | CWBorderPixel, &a);
	if (!x_shown(d, window)) return no(b, SKIPPED, "its window can't be seen (is the screen locked?)");
	GLXContext c = glXCreateContext(d, v, NULL, True);
	if (!c || !glXMakeCurrent(d, window, c)) return no(b, SKIPPED, "OpenGL doesn't start here");
	/* as fast as it can, not in step with the screen: the one call by the X server's or by MESA's name */
	const char *ext = glXQueryExtensionsString(d, s);
	if (ext && strstr(ext, "GLX_MESA_swap_control")) { int (*f)(unsigned) = (int (*)(unsigned))glXGetProcAddress((const GLubyte *)"glXSwapIntervalMESA"); if (f) f(0); }
	return OK;
}

/* What the card calls itself, for the result: in a process of its own, as the engine must not have a display when it starts the tests */
void graphics_name(char *s, size_t n)
{
	int p[2];
	ssize_t k = 0;
	*s = 0;
	if (pipe(p)) return;
	pid_t kid = fork();
	if (!kid) {
		static const struct test t = { .name = "", .group = "graphics" };
		struct bench b = { .t = &t };
		const char *r = gl_open(&b) == OK ? (const char *)glGetString(GL_RENDERER) : NULL;
		if (!r && d) r = "no OpenGL";
		if (r && write(p[1], r, strlen(r)) < 0) _exit(1);
		_exit(0);
	}
	close(p[1]);
	if (kid > 0) { k = read(p[0], s, n - 1); while (waitpid(kid, NULL, 0) < 0 && errno == EINTR) ; }
	close(p[0]);
	s[k > 0 ? k : 0] = 0;
}

static enum state gl_prepare(struct bench *b)
{
	enum state s = gl_open(b);
	if (s != OK) return s;
	int kind = (int)b->t->a;
	glViewport(0, 0, SIDE, SIDE);
	glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(0, SIDE, 0, SIDE, -1, 1);
	glMatrixMode(GL_MODELVIEW); glLoadIdentity();
	glDisable(GL_DITHER); glDisable(GL_DEPTH_TEST);
	glDrawBuffer(GL_BACK); glReadBuffer(GL_BACK);
	glPixelStorei(GL_PACK_ALIGNMENT, 4); glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
	glClearColor(0.2f, 0.4f, 0.6f, 1); glClear(GL_COLOR_BUFFER_BIT);
	back = b->p[0] = pages(b, SIDE * SIDE * 4);
	texels = b->p[1] = pages(b, TEX * TEX * 4);
	uint32_t r = 79;
	for (int i = 0; i < TEX * TEX; i++) texels[i] = (rnd(&r) & 0xffffff) | 0x80000000u;		/* A R G B, half solid */
	if (kind == PICTURE || kind == BLEND || kind == UPLOAD || kind == FRAME) {
		GLuint t;
		glGenTextures(1, &t);
		glBindTexture(GL_TEXTURE_2D, t);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, TEX, TEX, 0, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, texels);
		glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
		glEnable(GL_TEXTURE_2D);
	}
	if (kind == BLEND || kind == FRAME) { glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); }
	if (kind == SMALL || kind == FRAME) {
		corners = b->p[2] = pages(b, MANY * 6 * sizeof *corners);
		for (int i = 0; i < MANY; i++) {	/* each half of its own square of 8 x 8, so that none covers another */
			float x = (float)(i % 64 * 8), y = (float)(i / 64 * 8), *c = corners + 6 * i;
			c[0] = x; c[1] = y; c[2] = x + 8; c[3] = y; c[4] = x; c[5] = y + 8;
		}
		glVertexPointer(2, GL_FLOAT, 0, corners);
		glEnableClientState(GL_VERTEX_ARRAY);
	}
	glFinish();
	return glGetError() ? no(b, SKIPPED, "this OpenGL can't do that") : OK;
}

static void colour(uint64_t i) { glColor3ub((GLubyte)(i * 40503 >> 3), (GLubyte)(i * 30011 >> 2), (GLubyte)(i * 7)); }

static void draw(const struct bench *b, uint64_t i)
{
	switch (b->t->a) {
	case CLEAR: glClearColor((float)(i & 1), 0, 1, 1); glClear(GL_COLOR_BUFFER_BIT); break;
	case FILL: colour(i); quad(0); break;
	case PICTURE: case BLEND: quad(2); break;
	case SMALL: colour(i); glDrawArrays(GL_TRIANGLES, 0, MANY * 3); break;
	case UPLOAD:		/* and used once, or it might never have to get there */
		texels[0] = 0x80000000u | (uint32_t)(i & 0xffffff);
		glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, TEX, TEX, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, texels);
		glBegin(GL_TRIANGLES); glTexCoord2f(0, 0); glVertex2f(0, 0); glTexCoord2f(0.03125f, 0); glVertex2f(8, 0); glTexCoord2f(0, 0.03125f); glVertex2f(0, 8); glEnd();
		break;
	case READ: glReadPixels(0, 0, SIDE, SIDE, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, back); break;
	case FRAME:
		glClear(GL_COLOR_BUFFER_BIT);
		quad(2);
		glDisable(GL_TEXTURE_2D); colour(i); glDrawArrays(GL_TRIANGLES, 0, MANY * 3); glEnable(GL_TEXTURE_2D);
		glXSwapBuffers(d, window);
		break;
	}
}

static void gl_run(struct bench *b)
{
	for (uint64_t i = 0; i < b->loops; i++) draw(b, b->done + i);
	glFinish();
}

static int near_to(uint32_t a, uint32_t b, int by)
{
	for (int s = 0; s < 24; s += 8) { int e = (int)(a >> s & 255) - (int)(b >> s & 255); if (e > by || e < -by) return 0; }
	return 1;
}

static enum state gl_check(struct bench *b)
{
	int kind = (int)b->t->a, x, y;
	GLenum e = glGetError();
	if (e || b->sum) return no(b, FAILED, "OpenGL error %x", (unsigned)e);
	if (kind == FRAME) return OK;		/* what's in the back after a swap isn't defined; its parts have tests of their own */
	glClearColor(0.2f, 0.4f, 0.6f, 1);
	glClear(GL_COLOR_BUFFER_BIT);
	if (kind == UPLOAD) { quad(2); texels[1] ^= 0xffffff; }
	draw(b, 1);
	if (kind == UPLOAD) quad(2);
	glReadPixels(0, 0, SIDE, SIDE, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, back);
	const uint32_t clear = 0x336699, ink = (uint32_t)(40503 >> 3 & 255) << 16 | (uint32_t)(30011 >> 2 & 255) << 8 | 7;
	for (y = 0; y < SIDE; y++) for (x = 0; x < SIDE; x++) {
		uint32_t is = back[y * SIDE + x], want = clear, t = texels[y % TEX * TEX + x % TEX];
		switch (kind) {
		case CLEAR: want = 0xff00ff; break;
		case FILL: want = ink; break;
		case PICTURE: case UPLOAD: want = t; break;
		case BLEND: want = 0; for (int s = 0; s < 24; s += 8) want |= ((t >> s & 255) * 128 / 255 + (clear >> s & 255) * 127 / 255) << s; break;
		case SMALL:
			if (y >= MANY / 64 * 8) break;
			if (x % 8 + y % 8 == 7) continue;		/* on its slope: either is right */
			if (x % 8 + y % 8 < 7) want = ink;
			break;
		}
		if (!near_to(is, want, kind == BLEND ? 3 : kind == READ || kind == CLEAR ? 1 : 2)) return no(b, FAILED, "the pixel at %d, %d is %06x, not %06x", x, y, (unsigned)is & 0xffffff, (unsigned)want & 0xffffff);
	}
	return OK;
}

#define GL(name, title, unit, amount, what, f) { name, "graphics", title, unit, amount, f, what, 0, 0, gl_prepare, gl_run, gl_check, NULL }
#define ALL ((double)SIDE * SIDE)

const struct test gl_tests[] = {
	GL("gl.clear", "OpenGL: clearing", MOPS, ALL, CLEAR, 0), GL("gl.fill", "OpenGL: one colour", MOPS, ALL, FILL, QUICK),
	GL("gl.picture", "OpenGL: a picture on a surface", MOPS, ALL, PICTURE, QUICK), GL("gl.blend", "OpenGL: a see-through picture", MOPS, ALL, BLEND, QUICK),
	GL("gl.triangles", "OpenGL: small triangles", MOPS, MANY, SMALL, QUICK), GL("gl.upload", "OpenGL: pictures to the card", MBS, TEX * TEX * 4.0, UPLOAD, QUICK),
	GL("gl.read", "OpenGL: the window read back", MBS, ALL * 4, READ, 0), GL("gl.frame", "OpenGL: whole frames, 512 x 512", FPS, 1, FRAME, QUICK),
	{ 0 }
};
