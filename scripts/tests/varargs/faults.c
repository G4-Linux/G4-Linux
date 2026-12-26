/* SPDX-License-Identifier: GPL-2.0-or-later
 * faults.c: planted faults for the check itself. Each line marked "fault" has to be found, and none of the others. Read as C and as C++. */
#include <gst/gst.h>
#include <gtk/gtk.h>
#define MB (1024 * 1024)
#pragma GCC diagnostic ignored "-Wunused"
static void say(int n, const char *f, ...) { (void)n; (void)f; }

void sets(GstElement *e, GtkWidget *w, GtkCellRenderer *r, gboolean q)
{
	g_object_set(e, "ring-buffer-max-size", 2 * MB, NULL);                                  /* fault: the end mark is half of the number */
	g_object_set(e, "ring-buffer-max-size", (guint64)2 * MB, "mute", TRUE, NULL);
	g_object_set(e, "volume", 1, "mute", TRUE, NULL);                                       /* fault: a double's own register isn't set */
	g_object_set(w, "opacity", 0.5, q ? "margin-start" : "margin-end", 4, NULL);
	g_object_set(w, q ? "opacity" : "margin-end", 4, NULL);                                 /* fault: right for one of the two only */
	g_object_set(r, "xalign", 0.5, NULL);
	g_object_set(r, "xalign", 1, NULL);                                                     /* fault: (a float is passed as a double) */
	g_object_new(GTK_TYPE_LABEL, "label", "a", "xalign", 0, NULL);                          /* fault: a plain 0 for a double */
	gst_util_set_object_arg(G_OBJECT(e), "flags", "audio");
}

void gets(GstElement *e, GSettings *s, GVariant *v)
{
	int i; gint64 l; double d; float f; gboolean b;
	g_object_get(e, "volume", &d, "mute", &b, NULL);
	g_object_get(e, "ring-buffer-max-size", &i, NULL);                                      /* fault: writes past the variable */
	g_object_get(e, "mute", &l, NULL);                                                      /* fault: fills the upper half */
	g_object_get(e, "volume", &f, NULL);                                                    /* fault */
	g_settings_get(s, "size", "(ii)", &i, &b); g_settings_get(s, "size", "x", &l);
	g_settings_get(s, "size", "x", &i);                                                     /* fault */
	g_variant_get(v, "(sd)", NULL, &d);
	g_variant_get(v, "(sd)", NULL, &f);                                                     /* fault */
}

void makes(GSettings *s, GtkContainer *c, GtkWidget *w, gint64 l, int i)
{
	g_settings_set(s, "size", "x", (gint64)5); g_settings_set(s, "size", "(ii)", 1, 2);
	g_settings_set(s, "size", "x", 5);                                                      /* fault */
	g_variant_new("(xs)", l, "a"); g_variant_new("(a{sv}ay@as^asmsd)", NULL, NULL, NULL, NULL, "a", 1.0);
	g_variant_new("(xs)", i, "a");                                                          /* fault */
	g_variant_new("(us)", l, "a");                                                          /* fault: too large is as wrong as too small */
	gst_structure_new("a", "t", G_TYPE_INT64, G_GINT64_CONSTANT(0), "f", GST_TYPE_FRACTION, 1, 2, "n", G_TYPE_INT, 3, NULL);
	gst_structure_new("a", "t", G_TYPE_INT64, 0, NULL);                                     /* fault */
	gst_caps_new_simple("audio/x-raw", "rate", G_TYPE_INT, 44100, NULL);
	gst_caps_new_simple("audio/x-raw", "rate", G_TYPE_DOUBLE, 1, NULL);                     /* fault */
	gtk_container_child_set(c, w, "expand", TRUE, "fill", TRUE, NULL);
	g_signal_emit_by_name(w, "clicked");
}

void rows(GtkTreeIter *it)
{
	GtkListStore *s = gtk_list_store_new(3, G_TYPE_INT64, G_TYPE_STRING, G_TYPE_DOUBLE); int i; gint64 l; double d; char *t;
	gtk_list_store_set(s, it, 0, (gint64)1, 1, "a", 2, 1.0, -1);
	gtk_list_store_set(s, it, 0, 1, 1, "a", -1);                                            /* fault */
	gtk_tree_model_get(GTK_TREE_MODEL(s), it, 0, &l, 1, &t, 2, &d, -1);
	gtk_tree_model_get(GTK_TREE_MODEL(s), it, 0, &i, -1);                                   /* fault */
}

void says(gint64 l, double d, int i, const char *t)
{
	say(1, "%5.*f %-*s %% %" G_GINT64_FORMAT " %lu", i, d, i, t, l, (gulong)i);
	say(1, "%d of %d", l, i);                                                               /* fault */
	say(1, "%.1f", i);                                                                      /* fault */
	say(1, "%s", i);                                                                        /* fault */
	say(1, "%d %d", i);                                                                     /* fault */
}
