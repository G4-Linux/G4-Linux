/* SPDX-License-Identifier: GPL-2.0-or-later */
/* libGL.so.1 / libGLX.so.0 for a program that wants an X server's OpenGL, drawing with EGL instead, without a screen: so Mesa's real driver runs over the
 * stand-in for the kernel. All gl* calls go on to libOpenGL.so.0, and to the system's own
 * libGL.so.1 under another name (this library needs both). A drawable is a pbuffer of the window's size.
 * GL_ON_EGL_FRAMES=N: the program ends after N pictures. The clock stands still between pictures and goes on by a thirtieth of a second with each, so that
 * every run draws the same. */
#define _GNU_SOURCE
#define GLX_GLXEXT_PROTOTYPES
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/gl.h>
#include <GL/glx.h>
#include <GL/glxext.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <poll.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <sys/select.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

static EGLDisplay egl;
static EGLConfig last;
static long frame, frames;
static struct { GLXDrawable id; EGLSurface s; int w, h, target, pixmap; EGLConfig c; } draw[256];
static Display *cur_dpy; static GLXContext cur_ctx; static GLXDrawable cur_draw;
static struct ctx { EGLContext e; EGLConfig c; } *cur;
static long long ahead; /* ns slept */

/* ---- the clock ---- */
static int first(void);
/* GL_ON_EGL_TICK=N: and by N ns each time that the first thread asks (for a program that waits for the time to pass) */
static long long now_ns(void) { static int tick = -1; if (tick < 0) { const char *e = getenv("GL_ON_EGL_TICK"); tick = e ? atoi(e) : 0; } if (tick && first()) ahead += tick; return 1000000000ll * 1000 + frame * 33333333ll + ahead; }
int clock_gettime(clockid_t id, struct timespec *t)
{
	if (id == CLOCK_THREAD_CPUTIME_ID || id == CLOCK_PROCESS_CPUTIME_ID) return syscall(SYS_clock_gettime64, id, t);
	long long n = now_ns() + (id == CLOCK_REALTIME ? 1700000000ll * 1000000000 : 0);
	t->tv_sec = n / 1000000000; t->tv_nsec = n % 1000000000; return 0;
}
int gettimeofday(struct timeval *restrict t, void *restrict z) { struct timespec s; (void)z; clock_gettime(CLOCK_REALTIME, &s); t->tv_sec = s.tv_sec; t->tv_usec = s.tv_nsec / 1000; return 0; }
time_t time(time_t *t) { struct timespec s; clock_gettime(CLOCK_REALTIME, &s); if (t) *t = s.tv_sec; return s.tv_sec; }
/* (only the first thread's sleeping moves the clock: the others' would come at another moment in each run; they sleep really) */
static int first(void) { return getpid() == (int)syscall(SYS_gettid); }
static void doze(long long n) { struct { long long s, n; } t = { n / 1000000000, n % 1000000000 }; syscall(SYS_clock_nanosleep_time64, CLOCK_MONOTONIC, 0, &t, NULL); }
int nanosleep(const struct timespec *a, struct timespec *b) { (void)b; if (!first()) { doze(a->tv_sec * 1000000000ll + a->tv_nsec); return 0; } ahead += a->tv_sec * 1000000000ll + a->tv_nsec; return 0; }
int clock_nanosleep(clockid_t id, int flags, const struct timespec *a, struct timespec *b)
{
	(void)b; long long n = a->tv_sec * 1000000000ll + a->tv_nsec;
	if (flags & TIMER_ABSTIME) { n -= now_ns() + (id == CLOCK_REALTIME ? 1700000000ll * 1000000000 : 0); if (n < 0) n = 0; }
	if (!first()) doze(n); else ahead += n;
	return 0;
}
int usleep(useconds_t u) { if (!first()) doze(u * 1000ll); else ahead += u * 1000ll; return 0; }
/* (an emulated Mac takes longer: the desktop's watchdog, which gives a picture five seconds, waits a minute here) */
int select(int n, fd_set *restrict r, fd_set *restrict w, fd_set *restrict x, struct timeval *restrict t)
{
	static int (*real)(int, fd_set *, fd_set *, fd_set *, struct timeval *); if (!real) real = dlsym(RTLD_NEXT, "__select64");
	if (t && t->tv_sec == 5) t->tv_sec = 60;
	return real(n, r, w, x, t);
}
unsigned sleep(unsigned s) { if (!first()) doze(s * 1000000000ll); else ahead += s * 1000000000ll; return 0; }

/* ---- the display and its kinds ---- */
static void die(const char *what) { fprintf(stderr, "gl-on-egl: %s (0x%x)\n", what, eglGetError()); _exit(9); }
static EGLDisplay start(void)
{
	if (egl) return egl;
	PFNEGLGETPLATFORMDISPLAYEXTPROC get = (void *)eglGetProcAddress("eglGetPlatformDisplayEXT");
	egl = get ? get(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL) : NULL;
	if (!egl || !eglInitialize(egl, NULL, NULL)) die("no EGL");
	eglBindAPI(EGL_OPENGL_API);
	frames = getenv("GL_ON_EGL_FRAMES") ? atol(getenv("GL_ON_EGL_FRAMES")) : 0;
	return egl;
}
static int want(const int *a, int key, int def, int visual)
{
	for (; a && *a; a++) {
		int flag = visual && (*a == GLX_USE_GL || *a == GLX_RGBA || *a == GLX_DOUBLEBUFFER || *a == GLX_STEREO);
		if (*a == key) return flag ? 1 : a[1];
		if (!flag) a++;
	}
	return def;
}
static int choose(const int *a, int visual, EGLConfig *c, int most)
{
	int k[] = { GLX_RED_SIZE, GLX_GREEN_SIZE, GLX_BLUE_SIZE, GLX_ALPHA_SIZE, GLX_DEPTH_SIZE, GLX_STENCIL_SIZE, GLX_SAMPLES, GLX_SAMPLE_BUFFERS };
	int e[] = { EGL_RED_SIZE, EGL_GREEN_SIZE, EGL_BLUE_SIZE, EGL_ALPHA_SIZE, EGL_DEPTH_SIZE, EGL_STENCIL_SIZE, EGL_SAMPLES, EGL_SAMPLE_BUFFERS }, l[32], n = 0, got = 0;
	for (int i = 0; i < 8; i++) { int v = want(a, k[i], 0, visual); if (v < 0) v = 0; if (i < 3 && v < 8) v = 8; l[n++] = e[i]; l[n++] = v; }
	l[n++] = EGL_SURFACE_TYPE; l[n++] = EGL_PBUFFER_BIT; l[n++] = EGL_RENDERABLE_TYPE; l[n++] = EGL_OPENGL_BIT; l[n] = EGL_NONE;
	eglChooseConfig(start(), l, c, most, &got);
	return got;
}
static XVisualInfo *visual(Display *d) { XVisualInfo t; int n; t.visualid = XVisualIDFromVisual(DefaultVisual(d, DefaultScreen(d))); return XGetVisualInfo(d, VisualIDMask, &t, &n); }
Bool glXQueryExtension(Display *d, int *a, int *b) { (void)d; if (a) *a = 0; if (b) *b = 0; return True; }
Bool glXQueryVersion(Display *d, int *a, int *b) { (void)d; if (a) *a = 1; if (b) *b = 4; return True; }
XVisualInfo *glXChooseVisual(Display *d, int s, int *a) { (void)s; EGLConfig c; if (choose(a, 1, &c, 1) < 1) return NULL; last = c; return visual(d); }
GLXFBConfig *glXChooseFBConfig(Display *d, int s, const int *a, int *n) { (void)d, (void)s; EGLConfig *c = malloc(64 * sizeof *c); *n = choose(a, 0, c, 64); if (*n < 1) { free(c); return NULL; } last = c[0]; return (GLXFBConfig *)c; }
GLXFBConfig *glXGetFBConfigs(Display *d, int s, int *n) { (void)d, (void)s; EGLConfig *c = malloc(256 * sizeof *c); eglGetConfigs(start(), c, 256, n); return (GLXFBConfig *)c; }
XVisualInfo *glXGetVisualFromFBConfig(Display *d, GLXFBConfig c) { last = (EGLConfig)c; return visual(d); }
int glXGetFBConfigAttrib(Display *d, GLXFBConfig c, int k, int *v)
{
	static const int m[][2] = { { GLX_RED_SIZE, EGL_RED_SIZE }, { GLX_GREEN_SIZE, EGL_GREEN_SIZE }, { GLX_BLUE_SIZE, EGL_BLUE_SIZE }, { GLX_ALPHA_SIZE, EGL_ALPHA_SIZE }, { GLX_DEPTH_SIZE, EGL_DEPTH_SIZE }, { GLX_STENCIL_SIZE, EGL_STENCIL_SIZE }, { GLX_BUFFER_SIZE, EGL_BUFFER_SIZE }, { GLX_SAMPLES, EGL_SAMPLES }, { GLX_SAMPLE_BUFFERS, EGL_SAMPLE_BUFFERS }, { GLX_FBCONFIG_ID, EGL_CONFIG_ID } };
	for (unsigned i = 0; i < sizeof m / sizeof *m; i++) if (m[i][0] == k) { eglGetConfigAttrib(start(), (EGLConfig)c, m[i][1], v); return 0; }
	int alpha; eglGetConfigAttrib(start(), (EGLConfig)c, EGL_ALPHA_SIZE, &alpha);
	switch (k) {
	case GLX_VISUAL_ID: *v = XVisualIDFromVisual(DefaultVisual(d, DefaultScreen(d))); return 0;
	case GLX_DOUBLEBUFFER: case GLX_X_RENDERABLE: *v = 1; return 0;
	case GLX_DRAWABLE_TYPE: *v = GLX_WINDOW_BIT | GLX_PIXMAP_BIT | GLX_PBUFFER_BIT; return 0;
	case GLX_RENDER_TYPE: *v = GLX_RGBA_BIT; return 0;
	case GLX_X_VISUAL_TYPE: *v = GLX_TRUE_COLOR; return 0;
	case GLX_CONFIG_CAVEAT: *v = GLX_NONE; return 0;
	case GLX_BIND_TO_TEXTURE_RGB_EXT: *v = 1; return 0;
	case GLX_BIND_TO_TEXTURE_RGBA_EXT: *v = alpha > 0; return 0;
	case GLX_BIND_TO_TEXTURE_TARGETS_EXT: *v = GLX_TEXTURE_2D_BIT_EXT | GLX_TEXTURE_RECTANGLE_BIT_EXT; return 0;
	case GLX_Y_INVERTED_EXT: *v = 1; return 0;
	default: *v = 0; return 0;
	}
}
int glXGetConfig(Display *d, XVisualInfo *i, int k, int *v) { (void)i; if (k == GLX_USE_GL || k == GLX_RGBA) { *v = 1; return 0; } EGLConfig c = last; if (!c && choose(NULL, 0, &c, 1) < 1) return 1; return glXGetFBConfigAttrib(d, (GLXFBConfig)c, k, v); }
static const char ext[] = "GLX_ARB_get_proc_address GLX_ARB_create_context GLX_ARB_create_context_profile GLX_EXT_texture_from_pixmap GLX_MESA_swap_control GLX_EXT_swap_control GLX_SGI_swap_control GLX_OML_sync_control GLX_SGIX_fbconfig GLX_EXT_visual_info";
const char *glXQueryExtensionsString(Display *d, int s) { (void)d, (void)s; return ext; }
const char *glXGetClientString(Display *d, int k) { (void)d; return k == GLX_EXTENSIONS ? ext : k == GLX_VERSION ? "1.4" : "Mesa Project and SGI"; }
const char *glXQueryServerString(Display *d, int s, int k) { (void)s; return glXGetClientString(d, k); }

/* ---- drawing ---- */
static int find(GLXDrawable id) { for (int i = 0; i < 256; i++) if (draw[i].id == id) return i; for (int i = 0; i < 256; i++) if (!draw[i].id) { memset(&draw[i], 0, sizeof draw[i]); draw[i].id = id; return i; } die("too many drawables"); return 0; }
static void size(Display *d, GLXDrawable id, int *w, int *h) { Window r; int x, y; unsigned uw = 64, uh = 64, b, k; XGetGeometry(d, id, &r, &x, &y, &uw, &uh, &b, &k); *w = uw, *h = uh; }
static EGLSurface surface(Display *d, GLXDrawable id, EGLConfig c)
{
	int i = find(id), w, h; size(d, id, &w, &h);
	if (draw[i].s && draw[i].w == w && draw[i].h == h && draw[i].c == c) return draw[i].s;
	if (draw[i].s) eglDestroySurface(egl, draw[i].s);
	int a[] = { EGL_WIDTH, w, EGL_HEIGHT, h, EGL_NONE }; draw[i].w = w, draw[i].h = h, draw[i].c = c;
	if (!(draw[i].s = eglCreatePbufferSurface(egl, c, a))) die("no pbuffer");
	return draw[i].s;
}
static GLXContext context(EGLConfig c, GLXContext share, const int *a)
{
	int l[16], n = 0; start();
	for (; a && *a; a += 2) if (*a == GLX_CONTEXT_MAJOR_VERSION_ARB) l[n++] = EGL_CONTEXT_MAJOR_VERSION, l[n++] = a[1]; else if (*a == GLX_CONTEXT_MINOR_VERSION_ARB) l[n++] = EGL_CONTEXT_MINOR_VERSION, l[n++] = a[1]; else if (*a == GLX_CONTEXT_PROFILE_MASK_ARB) l[n++] = EGL_CONTEXT_OPENGL_PROFILE_MASK, l[n++] = a[1];
	l[n] = EGL_NONE; eglBindAPI(EGL_OPENGL_API);
	EGLContext e = eglCreateContext(egl, c, share ? ((struct ctx *)share)->e : EGL_NO_CONTEXT, l);
	if (!e) return NULL;
	struct ctx *x = malloc(sizeof *x); x->e = e, x->c = c; return (GLXContext)x;
}
GLXContext glXCreateContext(Display *d, XVisualInfo *v, GLXContext s, Bool direct) { (void)d, (void)v, (void)direct; EGLConfig c = last; if (!c && choose(NULL, 0, &c, 1) < 1) return NULL; return context(c, s, NULL); }
GLXContext glXCreateNewContext(Display *d, GLXFBConfig c, int t, GLXContext s, Bool direct) { (void)d, (void)t, (void)direct; return context((EGLConfig)c, s, NULL); }
GLXContext glXCreateContextAttribsARB(Display *d, GLXFBConfig c, GLXContext s, Bool direct, const int *a) { (void)d, (void)direct; return context((EGLConfig)c, s, a); }
void glXDestroyContext(Display *d, GLXContext c) { (void)d; if (c) eglDestroyContext(egl, ((struct ctx *)c)->e); }
Bool glXMakeContextCurrent(Display *d, GLXDrawable a, GLXDrawable r, GLXContext c)
{
	struct ctx *x = (struct ctx *)c; start(); cur_dpy = d, cur_draw = a, cur_ctx = c, cur = x;
	if (!x) return eglMakeCurrent(egl, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
	EGLSurface s = a ? surface(d, a, x->c) : EGL_NO_SURFACE, t = r == a ? s : surface(d, r, x->c);
	if (!eglMakeCurrent(egl, s, t, x->e)) die("can't make it current");
	static int told; if (!told++) fprintf(stderr, "gl-on-egl: %s | %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
	return True;
}
Bool glXMakeCurrent(Display *d, GLXDrawable a, GLXContext c) { return glXMakeContextCurrent(d, a, a, c); }
void glXSwapBuffers(Display *d, GLXDrawable a)
{
	glFlush(); frame++;
	if (frames && frame >= frames) { glFinish(); fprintf(stderr, "gl-on-egl: %ld pictures\n", frame); fflush(NULL); _exit(0); }
	int w, h, i = find(a); size(d, a, &w, &h);
	if (cur && a == cur_draw && draw[i].s && (w != draw[i].w || h != draw[i].h)) { eglMakeCurrent(egl, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT); EGLSurface s = surface(d, a, cur->c); eglMakeCurrent(egl, s, s, cur->e); }
}
GLXContext glXGetCurrentContext(void) { return cur_ctx; }
GLXDrawable glXGetCurrentDrawable(void) { return cur_draw; }
GLXDrawable glXGetCurrentReadDrawable(void) { return cur_draw; }
Display *glXGetCurrentDisplay(void) { return cur_dpy; }
Bool glXIsDirect(Display *d, GLXContext c) { (void)d, (void)c; return True; }
void glXWaitGL(void) { glFinish(); }
void glXWaitX(void) { }
void glXCopyContext(Display *d, GLXContext a, GLXContext b, unsigned long m) { (void)d, (void)a, (void)b, (void)m; }
int glXQueryContext(Display *d, GLXContext c, int k, int *v) { return glXGetFBConfigAttrib(d, (GLXFBConfig)((struct ctx *)c)->c, k, v); }
GLXWindow glXCreateWindow(Display *d, GLXFBConfig c, Window w, const int *a) { (void)d, (void)c, (void)a; return w; }
void glXDestroyWindow(Display *d, GLXWindow w) { (void)d, (void)w; }
GLXPixmap glXCreatePixmap(Display *d, GLXFBConfig c, Pixmap p, const int *a) { (void)d, (void)c; int i = find(p); draw[i].pixmap = 1, draw[i].target = want(a, GLX_TEXTURE_TARGET_EXT, GLX_TEXTURE_RECTANGLE_EXT, 0); return p; }
GLXPixmap glXCreateGLXPixmap(Display *d, XVisualInfo *v, Pixmap p) { (void)d, (void)v; return p; }
void glXDestroyPixmap(Display *d, GLXPixmap p) { (void)d; int i = find(p); if (draw[i].s) eglDestroySurface(egl, draw[i].s); memset(&draw[i], 0, sizeof draw[i]); }
void glXDestroyGLXPixmap(Display *d, GLXPixmap p) { glXDestroyPixmap(d, p); }
void glXQueryDrawable(Display *d, GLXDrawable a, int k, unsigned *v) { int w, h; size(d, a, &w, &h); *v = k == GLX_WIDTH ? (unsigned)w : k == GLX_HEIGHT ? (unsigned)h : k == GLX_BACK_BUFFER_AGE_EXT ? 1 : 0; }
void glXBindTexImageEXT(Display *d, GLXDrawable p, int buffer, const int *a)
{
	(void)buffer, (void)a; int i = find(p), w, h; size(d, p, &w, &h);
	XImage *m = XGetImage(d, p, 0, 0, w, h, ~0ul, ZPixmap); if (!m) return;
	GLenum t = draw[i].target == GLX_TEXTURE_2D_EXT ? GL_TEXTURE_2D : GL_TEXTURE_RECTANGLE;
	glTexImage2D(t, 0, m->depth == 32 ? GL_RGBA8 : GL_RGB8, w, h, 0, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, m->data); XDestroyImage(m);
}
void glXReleaseTexImageEXT(Display *d, GLXDrawable p, int b) { (void)d, (void)p, (void)b; }
void glXSwapIntervalEXT(Display *d, GLXDrawable a, int n) { (void)d, (void)a, (void)n; }
int glXSwapIntervalMESA(unsigned n) { (void)n; return 0; }
int glXGetSwapIntervalMESA(void) { return 1; }
int glXSwapIntervalSGI(int n) { (void)n; return 0; }
Bool glXGetSyncValuesOML(Display *d, GLXDrawable a, int64_t *u, int64_t *m, int64_t *s) { (void)d, (void)a; *u = now_ns() / 1000, *m = now_ns() / 16666667, *s = frame; return True; }
Bool glXWaitForMscOML(Display *d, GLXDrawable a, int64_t t, int64_t v, int64_t r, int64_t *u, int64_t *m, int64_t *s) { (void)t, (void)v, (void)r; return glXGetSyncValuesOML(d, a, u, m, s); }
Bool glXGetMscRateOML(Display *d, GLXDrawable a, int32_t *n, int32_t *o) { (void)d, (void)a; *n = 60, *o = 1; return True; }
void (*glXGetProcAddress(const GLubyte *n))(void)
{
	if (!strncmp((const char *)n, "glX", 3)) { static void *me; if (!me) { Dl_info i; dladdr((void *)glXSwapBuffers, &i); me = dlopen(i.dli_fname, RTLD_NOW | RTLD_NOLOAD); } return (void (*)(void))dlsym(me, (const char *)n); }
	return (void (*)(void))eglGetProcAddress((const char *)n);
}
void (*glXGetProcAddressARB(const GLubyte *n))(void) { return glXGetProcAddress(n); }
