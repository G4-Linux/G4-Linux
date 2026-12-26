/* SPDX-License-Identifier: GPL-2.0-or-later */
/* shaders FOLDER...: draw one picture with every shader found (GLSL: x.vert, x.frag, x.vp.glsl, x.fp.glsl, shader_test; ARB programs: *.txt), with the same
 * numbers in its uniforms each time, and end each with glFinish(). What it prints (linked or not, the program's log, errors) is to be compared too. */
#define GL_GLEXT_PROTOTYPES 1
#include <GL/gl.h>
#include <GL/glext.h>
#include <GL/glx.h>
#include <X11/Xlib.h>
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { W = 256, H = 192, GRID = 9, UNITS = 8 };
static Display *d; static Window w; static GLuint tex[6];
static const GLenum kinds[6] = { GL_TEXTURE_2D, GL_TEXTURE_RECTANGLE, GL_TEXTURE_3D, GL_TEXTURE_CUBE_MAP, GL_TEXTURE_1D, GL_TEXTURE_2D };
static unsigned rnd = 1;
static float next(void) { rnd = rnd * 1103515245u + 12345u; return (rnd >> 16 & 1023) / 1023.f; }

static void textures(void)
{
	static unsigned char p[6 * 64 * 64 * 4];
	for (unsigned i = 0; i < sizeof p; i++) p[i] = (i * 7 + (i >> 6) * 13 + (i >> 11) * 31) & 255;
	glGenTextures(6, tex);
	for (int i = 0; i < 6; i++) {
		glBindTexture(kinds[i], tex[i]);
		glTexParameteri(kinds[i], GL_TEXTURE_MIN_FILTER, i == 0 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR); glTexParameteri(kinds[i], GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		if (i == 0) glTexParameteri(kinds[i], GL_GENERATE_MIPMAP, GL_TRUE);
		if (i == 5) glTexParameteri(kinds[i], GL_TEXTURE_COMPARE_MODE, GL_COMPARE_R_TO_TEXTURE);
		if (i == 2) glTexImage3D(kinds[i], 0, GL_RGBA8, 16, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, p);
		else if (i == 3) for (int f = 0; f < 6; f++) glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + f, 0, GL_RGBA8, 32, 32, 0, GL_RGBA, GL_UNSIGNED_BYTE, p + f * 4096);
		else if (i == 4) glTexImage1D(kinds[i], 0, GL_RGBA8, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, p);
		else if (i == 5) glTexImage2D(kinds[i], 0, GL_DEPTH_COMPONENT24, 64, 64, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, p);
		else glTexImage2D(kinds[i], 0, GL_RGBA8, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, p);
	}
}
static void bind(void) { for (int u = 0; u < UNITS; u++) { glActiveTexture(GL_TEXTURE0 + u); for (int i = 0; i < 5; i++) glBindTexture(kinds[i], tex[i]); } glActiveTexture(GL_TEXTURE0); }

/* A bent sheet with everything a vertex can have; generic attributes from the program's own list. */
static void sheet(GLuint prog)
{
	enum { N = (GRID - 1) * (GRID - 1) * 4 }; static float v[N][4], n[N][3], c[N][4], t[8][N][4]; static int made; int k = 0;
	if (!made++) for (int y = 0; y < GRID - 1; y++) for (int x = 0; x < GRID - 1; x++) for (int q = 0; q < 4; q++, k++) {
		float u = (x + (q == 1 || q == 2)) / (float)(GRID - 1), s = (y + (q > 1)) / (float)(GRID - 1);
		v[k][0] = u * 1.8f - .9f, v[k][1] = s * 1.8f - .9f, v[k][2] = .3f * sinf(3 * u + 2 * s), v[k][3] = 1;
		n[k][0] = u - .5f, n[k][1] = s - .5f, n[k][2] = .7f; c[k][0] = u, c[k][1] = s, c[k][2] = 1 - u, c[k][3] = .5f + s / 2;
		for (int i = 0; i < 8; i++) t[i][k][0] = u * (1 + i * .25f), t[i][k][1] = s * (1 + i * .5f), t[i][k][2] = u * s, t[i][k][3] = 1 + i * .1f;
	}
	glEnableClientState(GL_VERTEX_ARRAY); glVertexPointer(4, GL_FLOAT, 0, v); glEnableClientState(GL_NORMAL_ARRAY); glNormalPointer(GL_FLOAT, 0, n);
	glEnableClientState(GL_COLOR_ARRAY); glColorPointer(4, GL_FLOAT, 0, c);
	for (int i = 0; i < 8; i++) { glClientActiveTexture(GL_TEXTURE0 + i); glEnableClientState(GL_TEXTURE_COORD_ARRAY); glTexCoordPointer(4, GL_FLOAT, 0, t[i]); }
	int on[32], many = 0, used = 0; if (prog) glGetProgramiv(prog, GL_ACTIVE_ATTRIBUTES, &many);
	for (int i = 0; i < many && used < 16; i++) {
		char name[128]; GLint size; GLenum type; glGetActiveAttrib(prog, i, sizeof name, NULL, &size, &type, name); GLint at = glGetAttribLocation(prog, name);
		if (at < 0) continue;
		glEnableVertexAttribArray(at); on[used] = at; if (!used) glVertexAttribPointer(at, 4, GL_FLOAT, 0, 0, v); else glVertexAttribPointer(at, 4, GL_FLOAT, 0, 0, t[(used - 1) & 7]); used++;
	}
	glDrawArrays(GL_QUADS, 0, N);
	while (used--) glDisableVertexAttribArray(on[used]);
	glDisableClientState(GL_VERTEX_ARRAY); glDisableClientState(GL_NORMAL_ARRAY); glDisableClientState(GL_COLOR_ARRAY);
	for (int i = 0; i < 8; i++) { glClientActiveTexture(GL_TEXTURE0 + i); glDisableClientState(GL_TEXTURE_COORD_ARRAY); }
}
static void uniforms(GLuint p)
{
	GLint n; int unit = 0; glGetProgramiv(p, GL_ACTIVE_UNIFORMS, &n);
	for (int i = 0; i < n; i++) {
		char name[128]; GLint size; GLenum type; float f[16 * 64]; GLint k[4 * 64]; glGetActiveUniform(p, i, sizeof name, NULL, &size, &type, name); GLint at = glGetUniformLocation(p, name); if (at < 0) continue; if (size > 64) size = 64;
		rnd = 1; for (char *s = name; *s; s++) rnd = rnd * 33 + *s; for (int j = 0; j < 16 * size; j++) f[j] = next(); for (int j = 0; j < 4 * size; j++) k[j] = 1 + (int)(next() * 6);
		int bool4 = strstr(name, "atrix") || strstr(name, "mvp") || strstr(name, "Mvp"); if (bool4) for (int j = 0; j < 16 * size; j++) f[j] = (j % 16) % 5 == 0;
		switch (type) {
		case GL_FLOAT: glUniform1fv(at, size, f); break; case GL_FLOAT_VEC2: glUniform2fv(at, size, f); break; case GL_FLOAT_VEC3: glUniform3fv(at, size, f); break; case GL_FLOAT_VEC4: glUniform4fv(at, size, f); break;
		case GL_INT: case GL_BOOL: glUniform1iv(at, size, k); break; case GL_INT_VEC2: case GL_BOOL_VEC2: glUniform2iv(at, size, k); break; case GL_INT_VEC3: case GL_BOOL_VEC3: glUniform3iv(at, size, k); break; case GL_INT_VEC4: case GL_BOOL_VEC4: glUniform4iv(at, size, k); break;
		case GL_FLOAT_MAT2: glUniformMatrix2fv(at, size, 0, f); break; case GL_FLOAT_MAT3: glUniformMatrix3fv(at, size, 0, f); break; case GL_FLOAT_MAT4: glUniformMatrix4fv(at, size, 0, f); break;
		default: { int u[64]; for (int j = 0; j < size; j++) { u[j] = unit % UNITS; if (type == GL_SAMPLER_2D_SHADOW) { glActiveTexture(GL_TEXTURE0 + u[j]); glBindTexture(GL_TEXTURE_2D, tex[5]); glActiveTexture(GL_TEXTURE0); } unit++; } glUniform1iv(at, size, u); }
		}
	}
}
static void begin(void) { bind(); glViewport(0, 0, W, H); glClearColor(.1f, .2f, .3f, 1); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT); glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glColor4f(.9f, .8f, .7f, .6f); }
static void end(const char *name, const char *what) { glFinish(); unsigned e = glGetError(); printf("%s: %s%s%x\n", name, what, e ? " error " : " ", e); fflush(stdout); }

static char *text(const char *path) { FILE *f = fopen(path, "rb"); char *s = calloc(1, 1 << 20); if (f) { fread(s, 1, (1 << 20) - 1, f); fclose(f); } return s; }
static GLuint shader(GLenum kind, const char *src)
{
	GLuint s = glCreateShader(kind); GLint ok; static char log[65536]; glShaderSource(s, 1, &src, NULL); glCompileShader(s); glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
	log[0] = 0; glGetShaderInfoLog(s, sizeof log, NULL, log); if (*log) printf("  log: %.300s\n", log); if (!ok) { glDeleteShader(s); return 0; } return s;
}
static void glsl(const char *name, const char *vs, const char *fs)
{
	GLuint p = glCreateProgram(), a = vs ? shader(GL_VERTEX_SHADER, vs) : 0, b = fs ? shader(GL_FRAGMENT_SHADER, fs) : 0; GLint ok = 0; static char log[65536];
	if ((vs && !a) || (fs && !b)) { printf("%s: doesn't compile\n", name); goto out; }
	if (a) glAttachShader(p, a);
	if (b) glAttachShader(p, b);
	glLinkProgram(p); glGetProgramiv(p, GL_LINK_STATUS, &ok); log[0] = 0; glGetProgramInfoLog(p, sizeof log, NULL, log); if (*log) printf("  log: %.300s\n", log);
	if (ok) { begin(); glUseProgram(p); uniforms(p); sheet(p); glUseProgram(0); end(name, "drawn"); glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); glUseProgram(p); sheet(p); glUseProgram(0); glDisable(GL_BLEND); end(name, "blended"); }
	else printf("%s: doesn't link\n", name);
out:	if (a) glDeleteShader(a);
	if (b) glDeleteShader(b);
	glDeleteProgram(p);
}
static void arb(const char *name, const char *s)
{
	const char *at = strstr(s, "!!ARBfp"), *v = strstr(s, "!!ARBvp"); GLenum kind = at ? GL_FRAGMENT_PROGRAM_ARB : GL_VERTEX_PROGRAM_ARB; if (!at) at = v; if (!at) { printf("%s: no ARB program\n", name); return; }
	GLuint p; GLint bad, native; glGenProgramsARB(1, &p); glBindProgramARB(kind, p); glProgramStringARB(kind, GL_PROGRAM_FORMAT_ASCII_ARB, strlen(at), at); glGetIntegerv(GL_PROGRAM_ERROR_POSITION_ARB, &bad); glGetError();
	if (bad >= 0) { printf("%s: refused at %d: %s\n", name, bad, glGetString(GL_PROGRAM_ERROR_STRING_ARB)); goto out; }
	glGetProgramivARB(kind, GL_PROGRAM_UNDER_NATIVE_LIMITS_ARB, &native); begin(); rnd = 7; for (int i = 0; i < 16; i++) { float f[4] = { next(), next(), next(), next() }; glProgramEnvParameter4fvARB(kind, i, f); glProgramLocalParameter4fvARB(kind, i, f); }
	glEnable(kind); sheet(0); glDisable(kind); end(name, native ? "drawn" : "drawn (not native)");
out:	glBindProgramARB(kind, 0); glDeleteProgramsARB(1, &p);
}
static int ends(const char *s, const char *e) { size_t a = strlen(s), b = strlen(e); return a > b && !strcmp(s + a - b, e); }
static int order(const struct dirent **a, const struct dirent **b) { return strcmp((*a)->d_name, (*b)->d_name); }
/* [vertex shader] and [fragment shader] of Mesa's own captured files and of shader-db's */
static char *part(const char *s, const char *head) { const char *a = strstr(s, head); if (!a) return NULL; a = strchr(a, '\n'); if (!a) return NULL; a++; const char *b = strstr(a, "\n["); size_t n = b ? (size_t)(b - a) + 1 : strlen(a); char *o = calloc(1, n + 1); memcpy(o, a, n); return o; }
int main(int argc, char **argv)
{
	int a[] = { GLX_RGBA, GLX_DOUBLEBUFFER, GLX_RED_SIZE, 8, GLX_DEPTH_SIZE, 24, None };
	d = XOpenDisplay(NULL); XVisualInfo *vi = d ? glXChooseVisual(d, DefaultScreen(d), a) : NULL; if (!vi) return 1;
	XSetWindowAttributes sa = { 0 }; sa.colormap = XCreateColormap(d, RootWindow(d, vi->screen), vi->visual, AllocNone);
	w = XCreateWindow(d, RootWindow(d, vi->screen), 0, 0, W, H, 0, vi->depth, InputOutput, vi->visual, CWColormap | CWBorderPixel, &sa); XMapWindow(d, w); XSync(d, 0);
	glXMakeCurrent(d, w, glXCreateContext(d, vi, NULL, True)); textures();
	for (int i = 1; i < argc; i++) {
		struct dirent **e; int n = scandir(argv[i], &e, NULL, order);
		for (int j = 0; j < n; j++) {
			const char *f = e[j]->d_name; char path[1024], other[1024]; snprintf(path, sizeof path, "%s/%s", argv[i], f); FILE *o; char *s, *t = NULL;
			if (*f == '.') continue; s = text(path); snprintf(other, sizeof other, "%s", path);
			if (ends(f, ".txt")) arb(f, s);
			else if (ends(f, ".frag")) { strcpy(other + strlen(other) - 5, ".vert"); if ((o = fopen(other, "r"))) { fclose(o); t = text(other); } glsl(f, t, s); }
			else if (ends(f, ".vert")) { strcpy(other + strlen(other) - 5, ".frag"); if ((o = fopen(other, "r"))) fclose(o); else glsl(f, s, NULL); }
			else if (ends(f, ".shader_test")) { char *v = part(s, "[vertex shader]"), *p = part(s, "[fragment shader]"); glsl(f, v, p); free(v); free(p); }
			else if (ends(f, ".glsl")) glsl(f, strstr(argv[i], "vp") ? s : NULL, strstr(argv[i], "vp") ? NULL : s);
			free(s); free(t);
		}
	}
	return 0;
}
