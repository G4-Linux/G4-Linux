/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * ready-fade: every picture that g4-compositor puts on the screen, kept (for scripts/tests/ready-fade.sh). Loaded in front
 * of the GL library (LD_PRELOAD): what each glXSwapBuffers and glXCopySubBufferMESA brings to the screen is read just before
 * it does, into a copy of the screen, and while the file FADE_OUT/on is there each such screen is written to
 * FADE_OUT/NNNNN-MS.ppm (its number, and when). So not one is missed, however short it was there.
 */
#define _GNU_SOURCE
#include <GL/gl.h>
#include <GL/glx.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static unsigned char *kept;             /* the screen as it is, from the bottom up, RGB */
static int sw, sh, count;

static void take(Display *d, GLXDrawable win, int x, int y, int w, int h)
{
	unsigned int ww = 0, hh = 0;
	glXQueryDrawable(d, win, GLX_WIDTH, &ww);
	glXQueryDrawable(d, win, GLX_HEIGHT, &hh);
	if (!ww || !hh)
		return;
	if (!kept || sw != (int)ww || sh != (int)hh) {
		free(kept);
		sw = ww;
		sh = hh;
		kept = calloc(3, (size_t)sw * sh);
	}
	if (w < 0) {
		w = sw;
		h = sh;
	}
	GLint pack[4], buf, fbo = 0;
	static const GLenum names[4] = {GL_PACK_ALIGNMENT, GL_PACK_ROW_LENGTH, GL_PACK_SKIP_ROWS, GL_PACK_SKIP_PIXELS};
	static void (*bind)(GLenum, GLuint);
	if (!bind)
		bind = (void (*)(GLenum, GLuint))glXGetProcAddressARB((const GLubyte *)"glBindFramebuffer");
	for (int i = 0; i < 4; i++)
		glGetIntegerv(names[i], &pack[i]);
	glGetIntegerv(0x8CAA /* GL_READ_FRAMEBUFFER_BINDING */, &fbo);
	if (fbo)
		bind(0x8CA8 /* GL_READ_FRAMEBUFFER */, 0);
	glGetIntegerv(GL_READ_BUFFER, &buf);
	glReadBuffer(GL_BACK);
	glPixelStorei(GL_PACK_ALIGNMENT, 1);
	glPixelStorei(GL_PACK_ROW_LENGTH, sw);
	glPixelStorei(GL_PACK_SKIP_ROWS, y);
	glPixelStorei(GL_PACK_SKIP_PIXELS, x);
	glReadPixels(x, y, w, h, GL_RGB, GL_UNSIGNED_BYTE, kept);
	for (int i = 0; i < 4; i++)
		glPixelStorei(names[i], pack[i]);
	glReadBuffer(buf);
	if (fbo)
		bind(0x8CA8, fbo);
}

static void keep(void)
{
	char name[600];
	const char *dir = getenv("FADE_OUT");
	snprintf(name, sizeof name, "%s/on", dir ? dir : ".");
	if (!kept || access(name, F_OK) != 0)
		return;
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	snprintf(name, sizeof name, "%s/%05d-%lld.ppm", dir ? dir : ".", count++, (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000);
	FILE *f = fopen(name, "wb");
	if (!f)
		return;
	fprintf(f, "P6\n%d %d\n255\n", sw, sh);
	for (int y = sh - 1; y >= 0; y--)
		fwrite(kept + (size_t)y * sw * 3, 3, sw, f);
	fclose(f);
}

void glXSwapBuffers(Display *d, GLXDrawable w)
{
	static void (*real)(Display *, GLXDrawable);
	if (!real)
		real = (void (*)(Display *, GLXDrawable))dlsym(RTLD_NEXT, "glXSwapBuffers");
	take(d, w, 0, 0, -1, -1);
	keep();
	real(d, w);
}

static PFNGLXCOPYSUBBUFFERMESAPROC real_copy;
static void copy(Display *d, GLXDrawable w, int x, int y, int ww, int hh)
{
	take(d, w, x, y, ww, hh);
	keep();
	real_copy(d, w, x, y, ww, hh);
}

__GLXextFuncPtr glXGetProcAddress(const GLubyte *name)
{
	static __GLXextFuncPtr (*real)(const GLubyte *);
	if (!real)
		real = (__GLXextFuncPtr (*)(const GLubyte *))dlsym(RTLD_NEXT, "glXGetProcAddress");
	__GLXextFuncPtr p = real(name);
	if (p && !strcmp((const char *)name, "glXCopySubBufferMESA")) {
		real_copy = (PFNGLXCOPYSUBBUFFERMESAPROC)p;
		return (__GLXextFuncPtr)copy;
	}
	return p;
}
