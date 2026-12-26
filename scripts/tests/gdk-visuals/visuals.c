/* SPDX-License-Identifier: GPL-2.0-or-later */
/* For gdk-visuals.sh: which formats GDK picks for windows, without transparency and with, whether OpenGL was loaded for that, and with "gl" whether a
 * program that draws with OpenGL gets its context afterwards, in windows of both formats, and which picture. */
#include <gdk/gdk.h>
#include <gdk/gdkx.h>
#include <epoxy/gl.h>
#include <stdio.h>
#include <string.h>

static int loaded(const char *name)
{
	char l[600]; int n = 0;
	FILE *f = fopen("/proc/self/maps", "r");
	while (fgets(l, sizeof l, f)) n |= strstr(l, name) != NULL;
	fclose(f);
	return n;
}

int main(int argc, char **argv)
{
	gint64 t = g_get_monotonic_time();
	gdk_set_allowed_backends("x11");
	if (!gdk_init_check(&argc, &argv)) { puts("no display"); return 2; }
	t = g_get_monotonic_time() - t;
	GdkScreen *s = gdk_screen_get_default();
	GdkVisual *v[2] = { gdk_screen_get_system_visual(s), gdk_screen_get_rgba_visual(s) };
	fprintf(stderr, "%.1f ms, libGL %s, a driver %s\n", t / 1000., loaded("libGL.so") ? "loaded" : "not loaded", loaded("gallium") || loaded("_dri.so") ? "loaded" : "not loaded");
	printf("system 0x%lx, with transparency 0x%lx, depths %d %d\n", (long)gdk_x11_visual_get_xvisual(v[0])->visualid,
		v[1] ? (long)gdk_x11_visual_get_xvisual(v[1])->visualid : 0, gdk_visual_get_depth(v[0]), v[1] ? gdk_visual_get_depth(v[1]) : 0);
	if (argc < 2 || strcmp(argv[1], "gl")) return 0;
	for (int i = 0; i < 2 && v[i]; i++) {
		GdkWindowAttr a = { .width = 64, .height = 64, .wclass = GDK_INPUT_OUTPUT, .window_type = GDK_WINDOW_TOPLEVEL, .visual = v[i] };
		GdkWindow *w = gdk_window_new(NULL, &a, GDK_WA_VISUAL);
		GError *e = NULL;
		GdkGLContext *c = gdk_window_create_gl_context(w, &e);
		if (!c || !gdk_gl_context_realize(c, &e)) { printf("window %d: no OpenGL: %s\n", i, e ? e->message : "?"); g_clear_error(&e); continue; }
		int big, small; unsigned sum = 0; guint fb, tex; unsigned char p[64 * 64 * 4];
		gdk_gl_context_make_current(c);
		gdk_gl_context_get_version(c, &big, &small);
		glGenTextures(1, &tex); glBindTexture(GL_TEXTURE_2D, tex); glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
		glGenFramebuffers(1, &fb); glBindFramebuffer(GL_FRAMEBUFFER, fb); glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
		glViewport(0, 0, 64, 64); glClearColor(.2f, .4f, .6f, .5f); glClear(GL_COLOR_BUFFER_BIT);
		glEnable(GL_SCISSOR_TEST); glScissor(8, 8, 20, 30); glClearColor(1, .5f, 0, 1); glClear(GL_COLOR_BUFFER_BIT); glDisable(GL_SCISSOR_TEST);
		cairo_surface_t *im = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 64, 64); cairo_t *cr = cairo_create(im);
		gdk_cairo_draw_from_gl(cr, w, tex, GL_TEXTURE, 1, 0, 0, 64, 64); cairo_surface_flush(im); memcpy(p, cairo_image_surface_get_data(im), sizeof p);
		for (unsigned k = 0; k < sizeof p; k++) sum = sum * 31 + p[k];
		printf("window %d: OpenGL %d.%d, picture %08x, first point %02x%02x%02x%02x, error %d\n", i, big, small, sum, p[0], p[1], p[2], p[3], glGetError());
		cairo_destroy(cr); cairo_surface_destroy(im); gdk_gl_context_clear_current(); g_object_unref(c); gdk_window_destroy(w);
	}
	return 0;
}
