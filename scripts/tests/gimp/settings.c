/* SPDX-License-Identifier: GPL-2.0-or-later */
/* For scripts/tests/gimp-numbers.sh. */
/* GIMP's settings, read by GIMP's own library (libgimpconfig): whole numbers where a fraction may stand, sizes of memory, processors, colours; then written and read again. */
#include <gio/gio.h>
#include <cairo.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <gegl.h>
#include <gegl-paramspecs.h>
#include <libgimpbase/gimpbase.h>
#include <libgimpcolor/gimpcolor.h>
#include <libgimpconfig/gimpconfig.h>
#include <stdio.h>
#include <string.h>
typedef struct { GObject o; double size, angle, xres; float opacity; int procs; guint undo_levels; guint64 undo; gboolean on; GeglColor *c; } T;
typedef struct { GObjectClass c; } TClass;
enum { P0, SIZE, ANGLE, XRES, OPACITY, PROCS, LEVELS, UNDO, ON };
typedef T Tst; typedef TClass TstClass; G_DEFINE_TYPE_WITH_CODE (Tst, tst, G_TYPE_OBJECT, G_IMPLEMENT_INTERFACE (GIMP_TYPE_CONFIG, NULL))
static void set (GObject *o, guint i, const GValue *v, GParamSpec *p) { T *t = (T *) o; switch (i) { case SIZE: t->size = g_value_get_double (v); break; case ANGLE: t->angle = g_value_get_double (v); break; case XRES: t->xres = g_value_get_double (v); break;
  case OPACITY: t->opacity = g_value_get_float (v); break; case PROCS: t->procs = g_value_get_int (v); break; case LEVELS: t->undo_levels = g_value_get_uint (v); break; case UNDO: t->undo = g_value_get_uint64 (v); break; case ON: t->on = g_value_get_boolean (v); break; } }
static void get (GObject *o, guint i, GValue *v, GParamSpec *p) { T *t = (T *) o; switch (i) { case SIZE: g_value_set_double (v, t->size); break; case ANGLE: g_value_set_double (v, t->angle); break; case XRES: g_value_set_double (v, t->xres); break;
  case OPACITY: g_value_set_float (v, t->opacity); break; case PROCS: g_value_set_int (v, t->procs); break; case LEVELS: g_value_set_uint (v, t->undo_levels); break; case UNDO: g_value_set_uint64 (v, t->undo); break; case ON: g_value_set_boolean (v, t->on); break; } }
static void tst_class_init (TstClass *k) { GObjectClass *c = (GObjectClass *) k; c->set_property = set; c->get_property = get;
  GIMP_CONFIG_PROP_DOUBLE (c, SIZE, "brush-size", NULL, NULL, 1.0, 10000.0, 51.0, 0); GIMP_CONFIG_PROP_DOUBLE (c, ANGLE, "brush-angle", NULL, NULL, -180.0, 180.0, 0.0, 0); GIMP_CONFIG_PROP_RESOLUTION (c, XRES, "xresolution", NULL, NULL, 300.0, 0);
  g_object_class_install_property (c, OPACITY, g_param_spec_float ("opacity", NULL, NULL, 0, 100, 50, GIMP_CONFIG_PARAM_FLAGS)); GIMP_CONFIG_PROP_INT (c, PROCS, "num-processors", NULL, NULL, 1, 64, 1, 0); GIMP_CONFIG_PROP_UINT (c, LEVELS, "undo-levels", NULL, NULL, 0, 1000, 5, 0);
  GIMP_CONFIG_PROP_MEMSIZE (c, UNDO, "undo-size", NULL, NULL, 0, GIMP_MAX_MEMSIZE, 1 << 20, 0); GIMP_CONFIG_PROP_BOOLEAN (c, ON, "on", NULL, NULL, FALSE, 0); }
static void tst_init (Tst *t) {}
static int bad, good;
#define IS(what, got, want) do { if ((got) == (want)) good++; else { bad++; printf ("WRONG %s: %g, not %g\n", what, (double) (got), (double) (want)); } } while (0)
static T *rd (const char *s) { T *t = g_object_new (tst_get_type (), NULL); GError *e = NULL; if (! gimp_config_deserialize_string (GIMP_CONFIG (t), s, -1, NULL, &e)) { bad++; printf ("WRONG refused %s: %s\n", s, e ? e->message : "?"); } return t; }
static void all (const char *w, T *t, double s, double a, double x, double o, int p, int l, double u) { char b[99];
#define N(n) (snprintf (b, 99, "%s, %s", w, n), b)
  IS (N ("brush-size"), t->size, s); IS (N ("brush-angle"), t->angle, a); IS (N ("xresolution"), t->xres, x); IS (N ("opacity"), t->opacity, o); IS (N ("num-processors"), t->procs, p); IS (N ("undo-levels"), t->undo_levels, l); IS (N ("undo-size"), t->undo, u); }
int main (int c, char **v) { gegl_init (&c, &v);
  all ("whole", rd ("(brush-size 200) (brush-angle -45) (xresolution 72) (opacity 25) (num-processors 2) (undo-levels 12) (undo-size 128M)"), 200, -45, 72, 25, 2, 12, 134217728.0);
  all ("fractions", rd ("(brush-size 200.5) (brush-angle -45.25) (xresolution 72.5) (opacity 25.5) (num-processors 1) (undo-levels 0) (undo-size 3G)"), 200.5, -45.25, 72.5, 25.5, 1, 0, 3221225472.0);
  T *t = g_object_new (tst_get_type (), "brush-size", 300.0, "brush-angle", -90.0, "xresolution", 150.0, "opacity", 75.0, "num-processors", 2, "undo-levels", 7, "undo-size", (guint64) 5 << 30, NULL); char *s = gimp_config_serialize_to_string (GIMP_CONFIG (t), NULL); printf ("written: %s\n", g_strdelimit (g_strdup (s), "\n", ' '));
  all ("written and read again", rd (s), 300, -90, 150, 75, 2, 7, 5368709120.0);
  const char *col[] = { "(c (color-rgb 1 0 0.5))", "(c (color-rgba 1 1 0 1))" }; double want[2][4] = { { 1, 0, .5, 1 }, { 1, 1, 0, 1 } };
  for (int i = 0; i < 2; i++) { GimpScanner *k = gimp_scanner_new_string (strchr (col[i] + 1, '('), -1, NULL); GeglColor *g = NULL; double r[4] = { -1, -1, -1, -1 }; if (gimp_scanner_parse_color (k, &g) && g) gegl_color_get_rgba_with_space (g, &r[0], &r[1], &r[2], &r[3], NULL); for (int j = 0; j < 4; j++) { char b[40]; snprintf (b, 40, "colour %d, part %d", i, j); IS (b, r[j], want[i][j]); } }
  printf ("%d right, %d wrong\n", good, bad); return bad != 0; }
