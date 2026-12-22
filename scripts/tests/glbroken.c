/* SPDX-License-Identifier: GPL-2.0-or-later
 * OpenGL broken on purpose, for compositor-proof.sh (LD_PRELOAD). G4_BREAK:
 *   noshow     what's drawn never reaches X (as a Radeon 9700 under 2026.12.5)
 *   noscreen   small windows do, the whole screen doesn't
 *   crash      the driver crashes as a picture is shown
 *   hang       it waits for ever
 *   held       it waits while the file G4_HELD is there (as X does while another console is in front)
 *   notfp      X's own pictures don't arrive as textures
 *   killx      X itself goes as the whole screen is first shown (G4_XPID) */
#define _GNU_SOURCE
#include <GL/glx.h>
#include <dlfcn.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
static const char *how(void) { const char *b = getenv("G4_BREAK"); return b ? b : ""; }
static int broken(Display *d, GLXDrawable w)
{
	Window r; int x, y; unsigned int W = 0, H = 0, b, z;
	XGetGeometry(d, w, &r, &x, &y, &W, &H, &b, &z);
	int whole = W > 200;
	if (!strcmp(how(), "crash")) abort();
	if (!strcmp(how(), "hang")) for (;;) sleep(60);
	if (!strcmp(how(), "held")) while (!access(getenv("G4_HELD"), F_OK)) usleep(50000);
	if (!strcmp(how(), "killx") && whole) { kill(atoi(getenv("G4_XPID")), SIGKILL); usleep(300000); }
	return !strcmp(how(), "noshow") || (!strcmp(how(), "noscreen") && whole);
}
void glXSwapBuffers(Display *d, GLXDrawable w)
{
	void (*real)(Display *, GLXDrawable) = dlsym(RTLD_NEXT, "glXSwapBuffers");
	if (!broken(d, w)) real(d, w);
}
static void (*real_copy)(Display *, GLXDrawable, int, int, int, int);
static void copy(Display *d, GLXDrawable w, int x, int y, int W, int H) { if (!broken(d, w)) real_copy(d, w, x, y, W, H); }
static void bind(Display *d, GLXDrawable w, int b, const int *a) { (void)d; (void)w; (void)b; (void)a; }
__GLXextFuncPtr glXGetProcAddress(const GLubyte *n)
{
	__GLXextFuncPtr (*real)(const GLubyte *) = dlsym(RTLD_NEXT, "glXGetProcAddress");
	if (!strcmp((const char *)n, "glXCopySubBufferMESA") && (real_copy = (void *)real(n))) return (__GLXextFuncPtr)copy;
	if (!strcmp((const char *)n, "glXBindTexImageEXT") && !strcmp(how(), "notfp")) return (__GLXextFuncPtr)bind;
	return real(n);
}
