// SPDX-License-Identifier: GPL-2.0-or-later
// Activity Monitor: Quit Process and Inspect right after a search's last letter are never for a process that isn't among those found. The whole program
// runs (its main() is activity_main here), with three processes to look for. One case for each run. By search-at-once.sh.
#include "window.c"
#include "find-hands.h"

int activity_main(int argc, char **argv);
static GPid pids[3];
static const char *const NAMES[] = {"alphaproc", "bravoproc", "charlieproc"};

/* Another window than the main one: the question, or a process's own window. Its words. */
static char *other(void)
{
	GString *s = g_string_new(NULL);
	g_autoptr(GList) tops = gtk_window_list_toplevels();
	for (GList *l = tops; l; l = l->next)
		if (l->data != (gpointer)W.win && gtk_widget_get_mapped(l->data) && gtk_window_get_window_type(l->data) == GTK_WINDOW_TOPLEVEL)
			labels_in(l->data, s);
	return g_string_free(s, FALSE);
}

static void is_about(const char *name)
{
	wait_ms(600);
	g_autofree char *o = other();
	if (!name)
		check(!*o, "nothing is to be asked or shown", o);
	else
		check(strstr(o, name) != NULL, "it's to be about it, and is", o);
}

static void choose(int n)
{
	GtkTreeModel *m = GTK_TREE_MODEL(W.store);
	GtkTreeIter it;
	int pid;
	for (gboolean on = gtk_tree_model_get_iter_first(m, &it); on; on = gtk_tree_model_iter_next(m, &it)) {
		gtk_tree_model_get(m, &it, C_PID, &pid, -1);
		if (pid == pids[n])
			gtk_tree_selection_select_iter(W.sel, &it);
	}
	unsigned long long start;
	check(selected(&pid, &start) && pid == pids[n], "to begin with it's to be chosen", NAMES[n]);
}

static void go(void)
{
	choose(0);
	key(GDK_KEY_f, GDK_CONTROL_MASK);
	CASE("Activity: Quit, another one searched for") {
		letters("bravop");
		key(GDK_KEY_q, GDK_CONTROL_MASK | GDK_MOD1_MASK);
		is_about(NULL);
	}
	CASE("Activity: Inspect, another one searched for") {
		letters("bravop");
		key(GDK_KEY_i, GDK_CONTROL_MASK);
		is_about(NULL);
	}
	CASE("Activity: Quit from the menu bar, another one searched for") {
		letters("bravop");
		g_action_group_activate_action(G_ACTION_GROUP(act_app), "quit-process", NULL);
		is_about(NULL);
	}
	CASE("Activity: Send Signal from the menu bar, another one searched for") {
		letters("bravop");
		g_action_group_activate_action(G_ACTION_GROUP(act_app), "send-signal", NULL);
		is_about(NULL);
	}
	CASE("Activity: Quit, itself searched for") {
		letters("alphap");
		key(GDK_KEY_q, GDK_CONTROL_MASK | GDK_MOD1_MASK);
		is_about("alphaproc");
	}
	CASE("Activity: Quit, itself searched for and waited") {
		letters("alphap");
		wait_ms(400);
		key(GDK_KEY_q, GDK_CONTROL_MASK | GDK_MOD1_MASK);
		is_about("alphaproc");
	}
	CASE("Activity: Quit after the search is cleared at once") {
		letters("bravop");
		gtk_entry_set_text(GTK_ENTRY(W.search), "");     /* (as Escape does; without a window manager the window never has the keyboard) */
		choose(2);
		key(GDK_KEY_q, GDK_CONTROL_MASK | GDK_MOD1_MASK);
		is_about("charlieproc");
	}
	CASE("Activity: a row double-clicked right after the last letter") {
		letters("bravop");
		choose(2);
		GtkTreeIter it;
		gtk_tree_selection_get_selected(W.sel, NULL, &it);
		GtkTreePath *p = gtk_tree_model_get_path(GTK_TREE_MODEL(W.store), &it);
		gtk_tree_view_row_activated(GTK_TREE_VIEW(W.tree), p, gtk_tree_view_get_column(GTK_TREE_VIEW(W.tree), 0));
		gtk_tree_path_free(p);
		is_about("charlieproc");
	}
}

static gboolean start(gpointer u)
{
	(void)u;
	if (!W.win || !W.store || !gtk_widget_get_mapped(GTK_WIDGET(W.win)))
		return G_SOURCE_CONTINUE;
	hands_on = GTK_WIDGET(W.win);
	for (int i = 0; i < 50 && gtk_tree_model_iter_n_children(GTK_TREE_MODEL(W.store), NULL) < 4; i++)
		wait_ms(100);
	go();
	fflush(stdout);
	_exit(wrong ? 1 : 0);
}

int main(int argc, char **argv)
{
	which = argv[1];
	for (int i = 0; i < 3; i++) {
		g_autofree char *exe = g_build_filename(g_get_home_dir(), NAMES[i], NULL);
		char *a[] = {exe, (char *)"600", NULL};
		g_spawn_async(NULL, a, NULL, G_SPAWN_DO_NOT_REAP_CHILD, NULL, NULL, &pids[i], NULL);
	}
	argv[1] = argv[0];
	g_timeout_add(50, start, NULL);
	return activity_main(argc - 1, argv + 1);
}
