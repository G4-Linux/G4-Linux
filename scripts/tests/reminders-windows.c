/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Reminders itself with nobody at it: its own window, in a home made here; its commands are given and its sheets answered while
 * other things happen, as a sync or a person in a hurry would have it. Run by scripts/tests/reminders-windows.sh, a scenario at a time. */
#include "window.c"
#include <glib/gstdio.h>
#include <libical/ical.h>
#include <stdio.h>
#include <unistd.h>

#define DONE (-1)
#define ENDS (-2)       /* (Reminders is ending by itself: the rest is looked at then) */

static int fails;
static char *trip, *milk, *report;      /* UIDs */

static void check(gboolean ok, const char *what)
{
	printf("  %s %s\n", ok ? "PASS" : "FAIL", what);
	fflush(stdout);
	fails += !ok;
}

/* ---- What's kept ---- */

static char *put(List *l, const char *title, const char *parent)
{
	static int n;
	Reminder *r = rem_reminder_new(l, title);
	/* (a second apart: they're shown in this order) */
	icalcomponent *todo = icalcomponent_get_first_component(r->cal, ICAL_VTODO_COMPONENT);
	icalproperty_set_created(icalcomponent_get_first_property(todo, ICAL_CREATED_PROPERTY),
				 icaltime_from_timet_with_zone(1760000000 + n++, 0, icaltimezone_get_utc_timezone()));
	r->parent = g_strdup(parent);
	rem_reminder_save(r);
	return g_strdup(r->uid);
}

static void seed(void)
{
	rem_load();
	List *l = rem_default_list(), *o = rem_list_new("Work", rem_colours[1]);
	trip = put(l, "Trip", NULL);
	put(l, "Bags", trip);
	put(l, "Tickets", trip);
	milk = put(l, "Milk", NULL);
	put(l, "Bread", NULL);
	put(l, "Eggs", NULL);
	report = put(o, "Report", NULL);
}

/* How many files have WORDS in them. */
static int kept(const char *words)
{
	int n = 0;
	GDir *d = g_dir_open(rem_root(), 0, NULL);
	for (const char *a; d && (a = g_dir_read_name(d));) {
		g_autofree char *dir = g_build_filename(rem_root(), a, NULL);
		GDir *l = g_dir_open(dir, 0, NULL);
		for (const char *f; l && (f = g_dir_read_name(l));) {
			g_autofree char *p = g_build_filename(dir, f, NULL), *t = NULL;
			n += g_str_has_suffix(f, ".ics") && g_file_get_contents(p, &t, NULL, NULL) && strstr(t, words);
		}
		if (l)
			g_dir_close(l);
	}
	if (d)
		g_dir_close(d);
	return n;
}

/* Another program (a sync, the alerts) writes one. */
static void from_elsewhere(void)
{
	g_autofree char *p = g_build_filename(rem_default_list()->dir, "elsewhere.ics", NULL);
	g_file_set_contents(p, "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//x//y//EN\r\nBEGIN:VTODO\r\nUID:elsewhere\r\nDTSTAMP:20261222T000000Z\r\n"
			       "SUMMARY:From the phone\r\nEND:VTODO\r\nEND:VCALENDAR\r\n", -1, NULL);
}

/* ...or takes a list away. */
static void list_gone(List *l)
{
	GDir *d = g_dir_open(l->dir, 0, NULL);
	for (const char *f; d && (f = g_dir_read_name(d));) {
		g_autofree char *p = g_build_filename(l->dir, f, NULL);
		g_unlink(p);
	}
	if (d)
		g_dir_close(d);
	g_rmdir(l->dir);
}

/* ---- The window ---- */


static GtkWidget *sheet(void)
{
	GtkWidget *d = NULL;
	GList *l = gtk_window_list_toplevels();
	for (GList *k = l; k; k = k->next)
		if (GTK_IS_DIALOG(k->data) && gtk_widget_get_visible(k->data))
			d = k->data;
	g_list_free(l);
	return d;
}

static gboolean answer_now(gpointer d)
{
	gtk_dialog_response(d, GTK_RESPONSE_ACCEPT);
	g_object_unref(d);
	return G_SOURCE_REMOVE;
}

/* (these come back at once: what's asked for may run a sheet of its own) */
static void answer(GtkWidget *d) { g_idle_add(answer_now, g_object_ref(d)); }

static gboolean act_now(gpointer name)
{
	if (!g_action_group_has_action(G_ACTION_GROUP(w.app), name))
		g_error("no command %s", (char *)name);
	g_action_group_activate_action(G_ACTION_GROUP(w.app), name, NULL);
	return G_SOURCE_REMOVE;
}

/* A command of the menu bar's: they reach Reminders whatever is open in it. */
static void from_menu(const char *name) { g_idle_add(act_now, (gpointer)name); }

static void pick(const char *uid)
{
	show_view(V_LIST, rem_find(uid)->list);
	for (int i = 0; ; i++) {
		GtkListBoxRow *r = gtk_list_box_get_row_at_index(GTK_LIST_BOX(w.items), i);
		Item *it = r ? g_object_get_data(G_OBJECT(r), "item") : NULL;
		if (!r || (it && it->r && !strcmp(it->r->uid, uid))) {
			gtk_list_box_select_row(GTK_LIST_BOX(w.items), r);
			return;
		}
	}
}


/* ---- The scenarios ---- */

/* Delete, with subtasks: it asks, and meanwhile something else is written. */
static int s_delete(int n)
{
	static int waited;
	switch (n) {
	case 0:
		pick(trip);
		from_menu("delete");
		return 1;
	case 1:
		if (!sheet())
			return 1;
		from_elsewhere();
		return 2;
	case 2:
		if (++waited < 14)
			return 2;
		answer(sheet());
		return 3;
	case 3:
		if (sheet() || ++waited < 30)
			return 3;
		check(!kept("SUMMARY:Trip") && !kept("SUMMARY:Bags") && !kept("SUMMARY:Tickets"), "the one it asked about goes, with its subtasks");
		check(kept("SUMMARY:Milk") == 1 && kept("SUMMARY:Bread") == 1 && kept("SUMMARY:Eggs") == 1 && kept("SUMMARY:Report") == 1 &&
		      kept("SUMMARY:From the phone") == 1, "and no other");
	}
	return DONE;
}

/* One ticked, and at once Delete for another: the ticked one leaves the list while it asks. */
static int s_ticked(int n)
{
	static int waited;
	switch (n) {
	case 0:
		pick(milk);
		from_menu("mark-completed");
		return 1;
	case 1:
		if (!rem_find(milk)->done)
			return 1;
		pick(trip);
		from_menu("delete");
		return 2;
	case 2:
		if (!sheet() || w.going || ++waited < 4)
			return 2;
		answer(sheet());
		return 3;
	case 3:
		if (sheet() || ++waited < 20)
			return 3;
		check(!kept("SUMMARY:Trip") && !kept("SUMMARY:Bags") && !kept("SUMMARY:Tickets"), "the one it asked about goes, with its subtasks");
		check(kept("SUMMARY:Milk") == 1 && kept("SUMMARY:Bread") == 1 && kept("SUMMARY:Eggs") == 1 && kept("SUMMARY:Report") == 1, "and no other");
	}
	return DONE;
}

/* A list deleted, or renamed, that a sync takes away while it asks. */
static gboolean list_now(gpointer how)
{
	List *l = rem_find(report)->list;
	if (how)
		edit_list(l);
	else
		delete_list(l);
	return G_SOURCE_REMOVE;
}

static int a_list(int n, gboolean rename)
{
	static int waited;
	switch (n) {
	case 0:
		g_idle_add(list_now, GINT_TO_POINTER(rename));
		return 1;
	case 1:
		if (!sheet())
			return 1;
		list_gone(rem_find(report)->list);
		return 2;
	case 2:
		if (++waited < 14)
			return 2;
		answer(sheet());
		return 3;
	case 3:
		if (sheet() || ++waited < 30)
			return 3;
		check(kept("SUMMARY:Trip") == 1 && kept("SUMMARY:Milk") == 1 && kept("SUMMARY:Eggs") == 1, "the other list is as it was");
	}
	return DONE;
}

static int s_list(int n) { return a_list(n, FALSE); }
static int s_rename(int n) { return a_list(n, TRUE); }

/* A list deleted while one of its reminders is chosen, the keyboard is in its title, or that's being changed. */
enum { CHOSEN, IN_TITLE, TYPING };

static int own_list(int n, int how)
{
	static int waited;
	switch (n) {
	case 0:
		pick(report);
		if (how != CHOSEN)
			gtk_widget_grab_focus(selected_item()->entry);
		if (how == TYPING)
			gtk_entry_set_text(GTK_ENTRY(selected_item()->entry), "Report, again");
		g_idle_add(list_now, NULL);
		return 1;
	case 1:
		if (!sheet())
			return 1;
		answer(sheet());
		return 2;
	case 2:
		if (sheet() || ++waited < 14)
			return 2;
		check(!kept("SUMMARY:Report") && rem_lists()->len == 1, "the list goes");
		check(kept("SUMMARY:Trip") == 1 && kept("SUMMARY:Milk") == 1 && kept("SUMMARY:Eggs") == 1, "the other one is as it was");
		undo(FALSE);
		check(kept("SUMMARY:Report") == 1, "and Undo has it back");
	}
	return DONE;
}

static int s_list_chosen(int n) { return own_list(n, CHOSEN); }
static int s_list_title(int n) { return own_list(n, IN_TITLE); }
static int s_list_typing(int n) { return own_list(n, TYPING); }

/* Close while it asks. */
static int s_close(int n)
{
	switch (n) {
	case 0:
		pick(trip);
		from_menu("delete");
		return 1;
	case 1:
		if (!sheet())
			return 1;
		from_menu("close");
		return 2;
	case 2: {
		static int waited;
		if (++waited < 10)
			return 2;
		check(sheet() && w.win, "Close while it asks: it waits for the answer");
		if (!sheet())
			return DONE;
		answer(sheet());
		return 3;
	}
	case 3:
		if (sheet())
			return 3;
		check(!kept("SUMMARY:Trip") && kept("SUMMARY:Milk") == 1, "and the answer counts");
	}
	return DONE;
}

static const struct {
	const char *name;
	int (*go)(int step);
	void (*after)(void);
} SCENARIOS[] = {
	{"delete", s_delete, NULL}, {"ticked", s_ticked, NULL}, {"list", s_list, NULL}, {"rename", s_rename, NULL},
	{"list-chosen", s_list_chosen, NULL}, {"list-title", s_list_title, NULL}, {"list-typing", s_list_typing, NULL},
	{"close", s_close, NULL},
};
static guint now_at;

static gboolean tick(gpointer u)
{
	static int step, same;
	(void)u;
	if (!step && (!w.win || !gtk_widget_get_mapped(GTK_WIDGET(w.win))))
		return G_SOURCE_CONTINUE;
	if (++same > 400) {
		printf("  FAIL step %d: nothing came of it in 20 seconds\n", step);
		fflush(stdout);
		_exit(1);
	}
	if (step == ENDS)
		return G_SOURCE_CONTINUE;
	int next = SCENARIOS[now_at].go(step);
	if (next == DONE) {
		fflush(stdout);
		_exit(fails != 0);
	}
	if (next != step)
		same = 0;
	step = next;
	return G_SOURCE_CONTINUE;
}

int main(int argc, char **argv)
{
	for (now_at = 0; argc > 1 && now_at < G_N_ELEMENTS(SCENARIOS) && strcmp(SCENARIOS[now_at].name, argv[1]); now_at++)
		;
	if (argc < 2 || now_at == G_N_ELEMENTS(SCENARIOS)) {
		for (guint i = 0; i < G_N_ELEMENTS(SCENARIOS); i++)
			puts(SCENARIOS[i].name);
		return 2;
	}
	printf("%s\n", argv[1]);
	fflush(stdout);
	seed();
	g_timeout_add(50, tick, NULL);
	argv[1] = NULL;
	reminders_app_run(1, argv);
	if (SCENARIOS[now_at].after)
		SCENARIOS[now_at].after();
	else
		check(FALSE, "Reminders ended too soon");
	return fails != 0;
}
