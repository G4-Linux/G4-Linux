/* SPDX-License-Identifier: GPL-2.0-or-later
 * props.c: every property, style property, child property and signal of the types that the installed libraries have, as the libraries themselves say it: props LIBRARY... > types
 * It opens each library, calls each of its ..._get_type() functions (their names come on standard input: "library function"), loads all of GStreamer's elements, and goes through GObject's types from the top.
 * Lines, with tabs: K class what-it-is-too (its parents and interfaces)    P class property type-by-name its-fundamental-type size-as-passed rwc    C container child-property ...    W widget style-property ...    S class signal n type... (as passed to g_signal_emit)
 *   gcc -O1 -o props props.c -lgstreamer-1.0 -lgobject-2.0 -lglib-2.0 -ldl */
#include <dlfcn.h>
#include <gst/gst.h>
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>

static sigjmp_buf back; static void fell(int s) { siglongjmp(back, s); }
static GHashTable *seen;
static const char *kind(GType t) { return g_type_name(G_TYPE_FUNDAMENTAL(t)); }
static void spec(char w, GType owner, GParamSpec *p)
{
	GType t = p->value_type; printf("%c\t%s\t%s\t%s\t%s\t%s%s%s\n", w, g_type_name(owner), p->name, g_type_name(t), kind(t), p->flags & G_PARAM_READABLE ? "r" : "", p->flags & G_PARAM_WRITABLE ? "w" : "", p->flags & (G_PARAM_CONSTRUCT | G_PARAM_CONSTRUCT_ONLY) ? "c" : "");
}
typedef GParamSpec **(*List)(gpointer, guint *);
static void signals(GType t)
{
	guint n; guint *ids = g_signal_list_ids(t, &n);
	for (guint i = 0; i < n; i++) { GSignalQuery q; g_signal_query(ids[i], &q); printf("S\t%s\t%s\t%s", g_type_name(t), q.signal_name, kind(q.return_type & ~G_SIGNAL_TYPE_STATIC_SCOPE));
		for (guint k = 0; k < q.n_params; k++) { GType a = q.param_types[k] & ~G_SIGNAL_TYPE_STATIC_SCOPE; printf("\t%s:%s", g_type_name(a), kind(a)); } printf("\n"); }
	g_free(ids);
}
static void walk(GType t)
{
	if (g_hash_table_contains(seen, GSIZE_TO_POINTER(t))) return;
	g_hash_table_add(seen, GSIZE_TO_POINTER(t));
	printf("K\t%s", g_type_name(t)); for (GType u = g_type_parent(t); u; u = g_type_parent(u)) printf("\t%s", g_type_name(u));
	{ guint n; GType *i = g_type_interfaces(t, &n); for (guint k = 0; k < n; k++) printf("\t%s", g_type_name(i[k])); g_free(i); } printf("\n");
	if (!sigsetjmp(back, 1)) {
		if (G_TYPE_IS_OBJECT(t)) { gpointer c = g_type_class_ref(t); guint n; if (c) { GParamSpec **p = g_object_class_list_properties(c, &n); for (guint i = 0; i < n; i++) if (p[i]->owner_type == t || !G_TYPE_IS_OBJECT(p[i]->owner_type)) spec('P', t, p[i]); g_free(p); signals(t);
			static List child, style; static GType box, widget; if (!child) { child = (List)dlsym(RTLD_DEFAULT, "gtk_container_class_list_child_properties"); style = (List)dlsym(RTLD_DEFAULT, "gtk_widget_class_list_style_properties"); }
			box = g_type_from_name("GtkContainer"); widget = g_type_from_name("GtkWidget");
			if (child && box && g_type_is_a(t, box)) { p = child(c, &n); for (guint i = 0; i < n; i++) if (p[i]->owner_type == t) spec('C', t, p[i]); g_free(p); }
			if (style && widget && g_type_is_a(t, widget)) { p = style(c, &n); for (guint i = 0; i < n; i++) if (p[i]->owner_type == t) spec('W', t, p[i]); g_free(p); } } }
		else if (G_TYPE_IS_INTERFACE(t)) { gpointer v = g_type_default_interface_ref(t); guint n; if (v) { GParamSpec **p = g_object_interface_list_properties(v, &n); for (guint i = 0; i < n; i++) spec('P', t, p[i]); g_free(p); } signals(t); }
	} else fprintf(stderr, "fell over in %s\n", g_type_name(t));
	guint n; GType *k = g_type_children(t, &n); for (guint i = 0; i < n; i++) walk(k[i]); g_free(k);
}
int main(int c, char **v)
{
	char line[400], lib[200], fn[200]; setvbuf(stdout, NULL, _IOFBF, 1 << 16); seen = g_hash_table_new(NULL, NULL); gst_init(NULL, NULL);
	struct sigaction a = { .sa_handler = fell }; sigaction(SIGSEGV, &a, NULL); sigaction(SIGBUS, &a, NULL); sigaction(SIGABRT, &a, NULL); sigaction(SIGTRAP, &a, NULL);
	for (int i = 1; i < c; i++) if (!dlopen(v[i], RTLD_NOW | RTLD_GLOBAL)) fprintf(stderr, "%s\n", dlerror());
	unsigned long ok = 0; while (fgets(line, sizeof line, stdin)) { if (sscanf(line, "%199s %199s", lib, fn) != 2) continue; GType (*f)(void) = (GType (*)(void))dlsym(RTLD_DEFAULT, fn); if (!f) continue; if (!sigsetjmp(back, 1)) { f(); ok++; } else fprintf(stderr, "fell over in %s\n", fn); }
	GList *l = gst_registry_get_feature_list(gst_registry_get(), GST_TYPE_ELEMENT_FACTORY); unsigned long el = 0;
	for (GList *i = g_getenv("ELEMENTS") ? l : NULL; i; i = i->next) if (!sigsetjmp(back, 1)) { GstPluginFeature *f = gst_plugin_feature_load(i->data); if (f) { GType t = gst_element_factory_get_element_type(GST_ELEMENT_FACTORY(f)); el++; printf("E\t%s\t%s\n", GST_OBJECT_NAME(f), g_type_name(t)); } }
	walk(G_TYPE_OBJECT); walk(G_TYPE_INTERFACE); fflush(stdout); fprintf(stderr, "%lu types asked for, %lu elements, %u types seen\n", ok, el, g_hash_table_size(seen)); return 0;
}
