/* SPDX-License-Identifier: GPL-2.0-or-later */
/* steps: one kind of OpenGL drawing at a time, in a small window, as games without shaders do it (radeon-freeze.py runs it).
 *   steps NAME SECONDS [WIDTH HEIGHT]      NAME: clear quads depth indices lights pictures all
 * In the first pictures each part is said before it's drawn and waited for after it (glFinish), so that the last line names what
 * the chip stopped at; then the pictures run freely, as a game's do, and only their number is said. */
#define GL_GLEXT_PROTOTYPES 1
#include <GL/gl.h>
#include <GL/glext.h>
#include <GL/glx.h>
#include <X11/Xlib.h>
#include <math.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

enum { N = 64, PICTURES = 24, SLOW = 12 };	/* the mesh's side; textures; how many pictures are waited for part by part */
struct vertex { float t[2]; unsigned char c[4]; float n[3], p[3]; };
static struct vertex mesh[N * N], many[1200];
static unsigned short idx[(N - 1) * (N - 1) * 6];
static unsigned char pix[256 * 256 * 4];
static GLuint tex[PICTURES], vbo, ibo, lists;
static Display *d; static Window win;
static int W = 480, H = 360, frame, nidx;

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static void say(const char *f, ...) { char b[200]; va_list a; va_start(a, f); int n = vsnprintf(b, sizeof b - 1, f, a); va_end(a); b[n++] = '\n'; if (write(1, b, n) < 0) _exit(3); }
static void part(const char *name) { if (frame < SLOW) say("picture %d: %s", frame, name); }
static void done(void) { if (frame < SLOW) { glFinish(); GLenum e = glGetError(); if (e) say("OpenGL error 0x%x", e); } }

static void flat(void)
{
	glDisable(GL_LIGHTING); glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glDisable(GL_TEXTURE_2D); glDisable(GL_BLEND); glDisable(GL_POLYGON_OFFSET_FILL);
	glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(0, W, H, 0, -1, 1); glMatrixMode(GL_MODELVIEW); glLoadIdentity(); glColor4f(1, 1, 1, 1);
}
static void deep(void)
{
	flat(); glMatrixMode(GL_PROJECTION); glLoadIdentity(); glFrustum(-1, 1, -.75, .75, 2, 40); glMatrixMode(GL_MODELVIEW); glLoadIdentity();
	glTranslatef(0, 0, -6); glRotatef(frame * 3 % 360, .3f, 1, 0); glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL);
}
static void arrays(const struct vertex *v)
{
	glVertexPointer(3, GL_FLOAT, sizeof *v, &v->p); glNormalPointer(GL_FLOAT, sizeof *v, &v->n); glColorPointer(4, GL_UNSIGNED_BYTE, sizeof *v, &v->c); glTexCoordPointer(2, GL_FLOAT, sizeof *v, &v->t);
	glEnableClientState(GL_VERTEX_ARRAY); glEnableClientState(GL_NORMAL_ARRAY); glEnableClientState(GL_COLOR_ARRAY); glEnableClientState(GL_TEXTURE_COORD_ARRAY);
}
static void picture(int i, int size)		/* a picture and all its smaller ones, as gluBuild2DMipmaps makes them */
{
	static const GLenum in[] = { GL_RGBA8, GL_RGB8, GL_RGB5_A1, GL_LUMINANCE8 }; int s = size;
	glBindTexture(GL_TEXTURE_2D, tex[i]); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	for (int l = 0; s; l++, s /= 2) { for (int k = 0; k < s * s; k++) pix[k * 4] = k * 7 + i * 31 + l, pix[k * 4 + 1] = (k / s) * 255 / s, pix[k * 4 + 2] = 90 + l * 20, pix[k * 4 + 3] = 128 + (k & 127);
		glTexImage2D(GL_TEXTURE_2D, l, in[i % 4], s, s, 0, GL_RGBA, GL_UNSIGNED_BYTE, pix); }
}
static void ball(float r, int a, int b)
{
	for (int i = 0; i < a; i++) { glBegin(GL_QUAD_STRIP); for (int k = 0; k <= b; k++) for (int s = 1; s >= 0; s--) { float u = (i + s) * M_PI / a, v = k * 2 * M_PI / b, x = sinf(u) * cosf(v), y = cosf(u), z = sinf(u) * sinf(v);
		glNormal3f(x, y, z); glTexCoord2f((float)k / b, (float)(i + s) / a); glVertex3f(r * x, r * y, r * z); } glEnd(); }
}

static void quads(void)				/* 300 squares from the program's memory, without order numbers */
{
	flat(); part("squares"); glEnable(GL_TEXTURE_2D); glBindTexture(GL_TEXTURE_2D, tex[0]); glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	for (int i = 0; i < 1200; i++) { int q = i / 4, c = i & 3; struct vertex *v = &many[i]; v->t[0] = c == 1 || c == 2; v->t[1] = c > 1; memset(v->c, 200, 4); v->n[0] = v->n[1] = 0; v->n[2] = 1; v->p[0] = (q * 37 + frame * 2) % W + 40 * v->t[0]; v->p[1] = q * 53 % H + 40 * v->t[1]; v->p[2] = (q % 90) / 100.f; }
	arrays(many); glDrawArrays(GL_QUADS, 0, 1200); done();
	part("squares, one call each"); for (int i = 0; i < 100; i++) glDrawArrays(GL_QUADS, i * 4, 4); done();
}
static void depth(void) { quads(); glEnable(GL_DEPTH_TEST); part("squares with depth"); arrays(many); glDrawArrays(GL_QUADS, 0, 1200); done(); part("depth, only read"); glDepthMask(0); glDrawArrays(GL_QUADS, 0, 1200); glDepthMask(1); done(); }
static void indices(void)
{
	deep(); part("a mesh from the program's memory"); arrays(mesh); glDrawElements(GL_TRIANGLES, nidx, GL_UNSIGNED_SHORT, idx); done();
	part("a mesh from buffers"); glBindBuffer(GL_ARRAY_BUFFER, vbo); glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo); arrays(NULL); glTranslatef(.5f, .3f, 1); glDrawElements(GL_TRIANGLES, nidx, GL_UNSIGNED_SHORT, NULL); done();
	part("many small ones, from an odd place"); for (int i = 1; i < 200; i++) glDrawElements(GL_TRIANGLES, 9, GL_UNSIGNED_SHORT, (void *)(intptr_t)(i * 18)); done(); glBindBuffer(GL_ARRAY_BUFFER, 0); glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
	static const unsigned char few[] = { 0, 1, 65, 64, 2, 3, 67, 66, 1, 2, 66, 65 }; part("numbers of one byte"); arrays(mesh); glDrawElements(GL_QUADS, 12, GL_UNSIGNED_BYTE, few); done();
}
static void lights(void)
{
	static const float at[2][4] = { { 3, 4, 5, 0 }, { -3, 1, 4, 1 } }, red[4] = { .9f, .3f, .2f, 1 }, white[4] = { 1, 1, 1, 1 };
	deep(); for (int i = 0; i < 2; i++) glLightfv(GL_LIGHT0 + i, GL_POSITION, at[i]), glEnable(GL_LIGHT0 + i); glLightfv(GL_LIGHT1, GL_DIFFUSE, red); glEnable(GL_LIGHTING); glEnable(GL_NORMALIZE); glEnable(GL_CULL_FACE);
	glMaterialfv(GL_FRONT, GL_AMBIENT_AND_DIFFUSE, white); glMaterialfv(GL_FRONT, GL_SPECULAR, white); glMaterialf(GL_FRONT, GL_SHININESS, 30); glDisableClientState(GL_COLOR_ARRAY);
	for (int i = 0; i < 3; i++) { part(i == 0 ? "a ball in the light" : i == 1 ? "a flat one" : "one lifted off"); glPushMatrix(); glTranslatef(i * 1.6f - 1.6f, 0, 0); glShadeModel(i == 1 ? GL_FLAT : GL_SMOOTH); if (i == 2) glEnable(GL_POLYGON_OFFSET_FILL), glPolygonOffset(1, 1); glCallList(lists + i % 2); glPopMatrix(); done(); }
	glShadeModel(GL_SMOOTH); glDisable(GL_POLYGON_OFFSET_FILL);
}
static void pictures(void)
{
	flat(); glEnable(GL_TEXTURE_2D); part("a new picture with its smaller ones"); int i = frame % PICTURES; glDeleteTextures(1, &tex[i]); glGenTextures(1, &tex[i]); picture(i, 256); done();
	part("a part of one changed"); glBindTexture(GL_TEXTURE_2D, tex[(i + 5) % PICTURES]); glTexSubImage2D(GL_TEXTURE_2D, 0, i % 32, 16, 32, 48, GL_BGRA, GL_UNSIGNED_BYTE, pix); done();
	part("all of them, large and small"); for (int k = 0; k < PICTURES; k++) { float s = 20 + (k * 29 + frame) % 200, x = k * 61 % W, y = k * 47 % H; glBindTexture(GL_TEXTURE_2D, tex[k]); glBegin(GL_QUADS); glTexCoord2f(0, 0); glVertex2f(x, y); glTexCoord2f(1, 0); glVertex2f(x + s, y); glTexCoord2f(1, 1); glVertex2f(x + s, y + s); glTexCoord2f(0, 1); glVertex2f(x, y + s); glEnd(); } done();
}

int main(int argc, char **argv)
{
	const char *what = argc > 2 ? argv[1] : ""; double secs = argc > 2 ? atof(argv[2]) : 0; if (argc > 4) W = atoi(argv[3]), H = atoi(argv[4]);
	static const char *const names[] = { "clear", "quads", "depth", "indices", "lights", "pictures", "all" }; int k = 0;
	while (k < 7 && strcmp(what, names[k])) k++;
	if (k == 7 || !(d = XOpenDisplay(NULL))) { fputs("steps clear|quads|depth|indices|lights|pictures|all SECONDS [WIDTH HEIGHT], with a display\n", stderr); return 1; }
	int a[] = { GLX_DOUBLEBUFFER, True, GLX_RED_SIZE, 8, GLX_GREEN_SIZE, 8, GLX_BLUE_SIZE, 8, GLX_DEPTH_SIZE, k > 1 ? 16 : 0, None }, n = 0;
	GLXFBConfig *fc = glXChooseFBConfig(d, DefaultScreen(d), a, &n); XVisualInfo *vi = fc && n ? glXGetVisualFromFBConfig(d, fc[0]) : NULL; if (!vi) { fputs("no such OpenGL window here\n", stderr); return 2; }
	int depthbits = 0; glXGetFBConfigAttrib(d, fc[0], GLX_DEPTH_SIZE, &depthbits);
	XSetWindowAttributes sa = { .colormap = XCreateColormap(d, RootWindow(d, vi->screen), vi->visual, AllocNone), .override_redirect = True };
	win = XCreateWindow(d, RootWindow(d, vi->screen), 80, 60, W, H, 0, vi->depth, InputOutput, vi->visual, CWColormap | CWOverrideRedirect | CWBorderPixel, &sa); XMapRaised(d, win); XSync(d, 0);
	GLXContext c = glXCreateNewContext(d, fc[0], GLX_RGBA_TYPE, NULL, True); if (!c || !glXMakeCurrent(d, win, c)) { fputs("OpenGL doesn't start here\n", stderr); return 2; }
	say("%s, %s, depth %d bits, %s", glGetString(GL_RENDERER), glGetString(GL_VERSION), depthbits, glXIsDirect(d, c) ? "direct" : "NOT direct");

	for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) { struct vertex *v = &mesh[y * N + x]; float u = (float)x / (N - 1), w = (float)y / (N - 1); *v = (struct vertex){ { u, w }, { x * 4, y * 4, 160, 255 }, { 0, 0, 1 }, { 4 * u - 2, 3 * w - 1.5f, .4f * sinf(u * 9) * cosf(w * 7) } }; }
	for (int y = 0; y < N - 1; y++) for (int x = 0; x < N - 1; x++) { int i = y * N + x; idx[nidx++] = i; idx[nidx++] = i + 1; idx[nidx++] = i + N; idx[nidx++] = i + 1; idx[nidx++] = i + N + 1; idx[nidx++] = i + N; }
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1); glGenTextures(PICTURES, tex);
	if (k == 1 || k == 2) { part("one picture"); picture(0, 64); done(); }
	if (k == 3 || k == 6) { part("buffers filled"); glGenBuffers(1, &vbo); glBindBuffer(GL_ARRAY_BUFFER, vbo); glBufferData(GL_ARRAY_BUFFER, sizeof mesh, mesh, GL_STATIC_DRAW); glGenBuffers(1, &ibo); glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo); glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof idx, idx, GL_STATIC_DRAW); glBindBuffer(GL_ARRAY_BUFFER, 0); glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0); done(); }
	if (k == 4 || k == 6) { part("two lists"); lists = glGenLists(2); glNewList(lists, GL_COMPILE); ball(1, 24, 32); glEndList(); glNewList(lists + 1, GL_COMPILE); ball(.8f, 8, 10); glEndList(); done(); }
	if (k > 4) { part("the pictures"); for (int i = 0; i < PICTURES; i++) picture(i, 256 >> i % 3); done(); }

	double t0 = now(), t1 = t0, t; int last = 0;
	for (; (t = now()) - t0 < secs; frame++) {
		if (t - t1 >= 1) { say("%.0f s: %d pictures, %.0f a second", t - t0, frame, (frame - last) / (t - t1)); t1 = t; last = frame; }
		glViewport(0, 0, W, H); glClearColor(.1f + .1f * (frame % 5), .25f, .35f, 1); part("the ground's colour"); glClear(GL_COLOR_BUFFER_BIT); done();
		if (k > 1) { part("the depth cleared"); glClear(GL_DEPTH_BUFFER_BIT); done(); part("both cleared"); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT); done(); }
		if (k == 1) quads();
		if (k == 2) depth();
		if (k == 3 || k == 6) indices();
		if (k == 4 || k == 6) lights();
		if (k > 4) pictures();
		if (k == 6) quads();
		part("shown"); glXSwapBuffers(d, win); done();
	}
	glFinish(); say("ended by itself: %d pictures in %.1f s", frame, now() - t0);
	glXMakeCurrent(d, None, NULL); glXDestroyContext(d, c); XCloseDisplay(d); return 0;
}
