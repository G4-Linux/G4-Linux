// SPDX-License-Identifier: GPL-2.0-or-later
// For lists-refilled.sh, loaded into the program that's tried (LD_PRELOAD): does what the file $LISTS_DO says, and takes the file away once it's done.
//   list FILE       of its longest list: how many rows, which is chosen, how far it's scrolled of how much, and what has the keyboard. And of all the
//                   pictures since the last time how many there were, and in how many a row was hidden: in FILE.frames
//   scroll Y        that list, without choosing anything
//   still           nothing, but it's done only once nothing has been drawn for half a second
//   dark 0|1        as in System Settings
//   told FILE       what a screen reader finds in that list; and what it has been told since the last time ($LISTS_TOLD=1), in FILE.events
// The day and the time are the same in each run, and four times as slow: a note's row says when it was changed.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <gtk/gtk.h>
#include <gtk/gtk-a11y.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

int clock_gettime(clockid_t which, struct timespec *t)
{
	static int (*real)(clockid_t, struct timespec *);
	static struct timespec first;
	if (!real)
		real = (int (*)(clockid_t, struct timespec *))dlsym(RTLD_NEXT, "clock_gettime");
	if (which != CLOCK_REALTIME)
		return real(which, t);
	real(CLOCK_MONOTONIC, t);
	if (!first.tv_sec)
		first = *t;
	long long ns = ((t->tv_sec - first.tv_sec) * 1000000000LL + t->tv_nsec - first.tv_nsec) / 4;
	t->tv_sec = 1798000200 + ns / 1000000000;
	t->tv_nsec = ns % 1000000000;
	return 0;
}

time_t time(time_t *t)
{
	struct timespec now;
	clock_gettime(CLOCK_REALTIME, &now);
	if (t)
		*t = now.tv_sec;
	return now.tv_sec;
}

static GtkWidget *list;
static int most, hidden, frames, drawn;
static GString *told;

static void longest(GtkWidget *w, gpointer u)
{
	if (GTK_IS_LIST_BOX(w)) {
		int n = 0;
		while (gtk_list_box_get_row_at_index(GTK_LIST_BOX(w), n))
			n++;
		if (n > most) {
			most = n;
			list = w;
		}
	} else if (GTK_IS_CONTAINER(w))
		gtk_container_forall(GTK_CONTAINER(w), longest, u);
}

static void find(void)
{
	GList *all = gtk_window_list_toplevels();
	list = NULL;
	most = 0;
	for (GList *l = all; l; l = l->next)
		longest(l->data, NULL);
	g_list_free(all);
}

static void painted(GdkFrameClock *c, gpointer u)
{
	(void)c; (void)u;
	find();
	frames++;
	drawn++;
	int is = 0;
	for (int i = 0; i < most; i++)
		is |= !gtk_widget_get_visible(GTK_WIDGET(gtk_list_box_get_row_at_index(GTK_LIST_BOX(list), i)));
	hidden += is;
}

static void watch(GtkWidget *w)
{
	if (!GTK_IS_WINDOW(w) || gtk_window_get_window_type(GTK_WINDOW(w)) != GTK_WINDOW_TOPLEVEL || g_object_get_data(G_OBJECT(w), "lists-seen"))
		return;
	g_object_set_data(G_OBJECT(w), "lists-seen", w);
	gtk_widget_realize(w);
	g_signal_connect_after(gtk_widget_get_frame_clock(w), "paint", G_CALLBACK(painted), NULL);
}

static gboolean mapped(GSignalInvocationHint *h, guint n, const GValue *v, gpointer u)
{
	(void)h; (void)n; (void)u;
	watch(g_value_get_object(v));
	return TRUE;
}

static gboolean event(GSignalInvocationHint *h, guint n, const GValue *v, gpointer u)
{
	(void)u;
	GSignalQuery q;
	g_signal_query(h->signal_id, &q);
	AtkObject *o = g_value_get_object(v);
	GtkWidget *w = GTK_IS_ACCESSIBLE(o) ? gtk_accessible_get_widget(GTK_ACCESSIBLE(o)) : NULL;
	if (!GTK_IS_LIST_BOX(w) && !GTK_IS_LIST_BOX_ROW(w))
		return TRUE;
	g_string_append_printf(told, "%s%s%s %s", q.signal_name, h->detail ? "::" : "", h->detail ? g_quark_to_string(h->detail) : "", G_OBJECT_TYPE_NAME(w));
	for (guint i = 1; i < n; i++) {
		if (G_VALUE_HOLDS_UINT(v + i))
			g_string_append_printf(told, " %u", g_value_get_uint(v + i));
		else if (G_VALUE_HOLDS_BOOLEAN(v + i))
			g_string_append_printf(told, " %d", g_value_get_boolean(v + i));
		else if (G_VALUE_HOLDS_STRING(v + i))
			g_string_append_printf(told, " %s", g_value_get_string(v + i));
	}
	g_string_append_c(told, '\n');
	return TRUE;
}

static void tree(AtkObject *o, int depth, GString *s)
{
	AtkStateSet *st = atk_object_ref_state_set(o);
	g_string_append_printf(s, "%*s%s \"%s\"", depth * 2, "", atk_role_get_name(atk_object_get_role(o)), atk_object_get_name(o) ? atk_object_get_name(o) : "");
	for (int i = 1; i < ATK_STATE_LAST_DEFINED; i++)
		if (atk_state_set_contains_state(st, i))
			g_string_append_printf(s, " %s", atk_state_type_get_name(i));
	g_string_append_c(s, '\n');
	g_object_unref(st);
	for (int i = 0, n = atk_object_get_n_accessible_children(o); i < n; i++) {
		AtkObject *c = atk_object_ref_accessible_child(o, i);
		if (c) {
			tree(c, depth + 1, s);
			g_object_unref(c);
		}
	}
}

static char *state(void)
{
	GtkListBoxRow *chosen = list ? gtk_list_box_get_selected_row(GTK_LIST_BOX(list)) : NULL;
	GtkAdjustment *a = list ? gtk_list_box_get_adjustment(GTK_LIST_BOX(list)) : NULL;
	GtkWidget *keys = NULL, *row;
	GList *all = gtk_window_list_toplevels();
	for (GList *l = all; l; l = l->next)
		if (gtk_window_get_window_type(l->data) == GTK_WINDOW_TOPLEVEL && gtk_window_get_focus(l->data))
			keys = gtk_window_get_focus(l->data);
	g_list_free(all);
	row = keys ? gtk_widget_get_ancestor(keys, GTK_TYPE_LIST_BOX_ROW) : NULL;
	return g_strdup_printf("%d rows, chosen %d, at %.0f of %.0f, the keyboard: %s %d\n", most, chosen ? gtk_list_box_row_get_index(chosen) : -1,
			       a ? gtk_adjustment_get_value(a) : -1, a ? gtk_adjustment_get_upper(a) : -1, keys ? G_OBJECT_TYPE_NAME(keys) : "none",
			       row ? gtk_list_box_row_get_index(GTK_LIST_BOX_ROW(row)) : -1);
}

static gboolean look(gpointer file)
{
	g_autofree char *what = NULL, *s = NULL;
	GtkSettings *set = gdk_display_get_default() ? gtk_settings_get_default() : NULL;
	if (!set || !g_file_get_contents(file, &what, NULL, NULL))
		return G_SOURCE_CONTINUE;
	char *of = strchr(g_strstrip(what), ' ');
	of = of ? of + 1 : what + strlen(what);
	if (!strcmp(what, "still")) {
		static int was, calm;
		calm = drawn == was ? calm + 1 : 0;
		was = drawn;
		if (calm < 10)
			return G_SOURCE_CONTINUE;
		calm = 0;
	}
	find();
	if (g_str_has_prefix(what, "dark "))
		g_object_set(set, "gtk-application-prefer-dark-theme", atoi(of), NULL);
	else if (g_str_has_prefix(what, "scroll ") && list)
		gtk_adjustment_set_value(gtk_list_box_get_adjustment(GTK_LIST_BOX(list)), atoi(of));
	else if (g_str_has_prefix(what, "list ")) {
		s = state();
		g_file_set_contents(of, s, -1, NULL);
		g_autofree char *f = g_strdup_printf("%d %d\n", frames, hidden), *name = g_strconcat(of, ".frames", NULL);
		g_file_set_contents(name, f, -1, NULL);
		frames = hidden = 0;
	} else if (g_str_has_prefix(what, "told ") && list) {
		g_autofree char *name = g_strconcat(of, ".events", NULL);
		g_file_set_contents(name, told->str, -1, NULL);
		GString *found = g_string_new(NULL);
		tree(gtk_widget_get_accessible(list), 0, found);
		g_file_set_contents(of, found->str, -1, NULL);
		g_string_free(found, TRUE);
		g_string_truncate(told, 0);
	}
	remove(file);
	return G_SOURCE_CONTINUE;
}

static gboolean soon(gpointer u)
{
	(void)u;
	if (!gdk_display_get_default())
		return G_SOURCE_CONTINUE;
	g_type_class_unref(g_type_class_ref(GTK_TYPE_WINDOW));
	g_signal_add_emission_hook(g_signal_lookup("map", GTK_TYPE_WIDGET), 0, mapped, NULL, NULL);
	GList *all = gtk_window_list_toplevels();        /* (it may be there already) */
	for (GList *l = all; l; l = l->next)
		if (gtk_widget_get_mapped(l->data))
			watch(l->data);
	g_list_free(all);
	if (g_getenv("LISTS_TOLD")) {
		g_type_class_ref(ATK_TYPE_OBJECT);
		const char *of[] = { "children-changed", "state-change", "active-descendant-changed", "visible-data-changed" };
		for (guint i = 0; i < G_N_ELEMENTS(of); i++)
			g_signal_add_emission_hook(g_signal_lookup(of[i], ATK_TYPE_OBJECT), 0, event, NULL, NULL);
	}
	return G_SOURCE_REMOVE;
}

__attribute__((constructor)) static void begin(void)
{
	const char *file = g_getenv("LISTS_DO");
	told = g_string_new(NULL);
	if (file) {
		g_timeout_add(50, look, g_strdup(file));
		g_idle_add_full(G_PRIORITY_HIGH, soon, NULL, NULL);
	}
	g_unsetenv("LD_PRELOAD");
}
