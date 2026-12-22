/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Reminders itself with nobody at it: its own window, in a home made here; its commands are given and its sheets answered while
 * other things happen, as a sync or a person in a hurry would have it. Run by scripts/tests/reminders-windows.sh, a scenario at a time. */
#include <gtk/gtk.h>
static GtkWidget *info;         /* (a window's pop-ups aren't among its children: the last one is kept as it opens) */
#define gtk_popover_popup(p) (g_set_weak_pointer(&info, GTK_WIDGET(p)), gtk_popover_popup(p))
#include "window.c"
#include <glib/gstdio.h>
#include <libical/ical.h>
#include <signal.h>
#include <stdio.h>
#include <sys/resource.h>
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

static void collect(GtkWidget *wd, gpointer all)
{
	g_ptr_array_add(all, wd);
	if (GTK_IS_CONTAINER(wd))
		gtk_container_forall(GTK_CONTAINER(wd), collect, all);
}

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

/* The info's notes, typed. */
static gboolean type_notes(const char *t)
{
	GPtrArray *all = g_ptr_array_new();
	GtkWidget *v = NULL;
	if (info)
		collect(info, all);
	for (guint i = 0; i < all->len; i++)
		if (GTK_IS_TEXT_VIEW(all->pdata[i]) && gtk_widget_get_mapped(all->pdata[i]))
			v = all->pdata[i];
	g_ptr_array_free(all, TRUE);
	if (v)
		gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(v)), t, -1);
	return v != NULL;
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

/* The info open, its notes just typed, and a command from the menu bar. */
static int info_then(int n, const char *command)
{
	static int waited;
	switch (n) {
	case 0:
		pick(milk);
		from_menu("show-info");
		return 1;
	case 1:
		if (!info || !type_notes("two litres"))
			return 1;
		from_menu(command);
		return 2;
	case 2:
		return ++waited < 20 ? 2 : DONE;
	}
	return DONE;
}

static int notes_after(int n, const char *command, const char *what)
{
	int next = info_then(n, command);
	if (next == DONE) {
		check(kept("DESCRIPTION:two litres") == 1, what);
		check(!busy() || focused_item(), "and changes from elsewhere are shown again");
	}
	return next;
}

static int s_view(int n) { return notes_after(n, "all", "another view while the info is open: its notes are kept"); }
static int s_new(int n) { return notes_after(n, "new-reminder", "New Reminder while the info is open: its notes are kept"); }
static int s_completed(int n) { return notes_after(n, "show-completed", "Show Completed while the info is open: its notes are kept"); }
static int s_twice(int n) { return notes_after(n, "show-info", "Show Info again: its notes are kept"); }

static int s_info_delete(int n)
{
	int next = info_then(n, "delete");
	if (next == DONE)
		check(!kept("SUMMARY:Milk") && kept("SUMMARY:Eggs") == 1, "Delete while the info is open: it goes, and only it");
	return next;
}

static int s_info_close(int n)
{
	int next = info_then(n, "close");
	return next == 2 ? ENDS : next;
}

/* A time typed in the info, with no Return after it, and Close. */
static int s_info_time(int n)
{
	switch (n) {
	case 0:
		pick(milk);
		from_menu("show-info");
		return 1;
	case 1: {
		if (!info)
			return 1;
		g_autoptr(GPtrArray) all = g_ptr_array_new();
		collect(info, all);
		GtkWidget *time = NULL;
		for (guint i = 0; i < all->len; i++)
			if (GTK_IS_CHECK_BUTTON(all->pdata[i]) && !g_strcmp0(gtk_button_get_label(all->pdata[i]), "At a Time"))
				time = all->pdata[i];
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(time), TRUE);
		/* (afresh: some of it was made again) */
		g_ptr_array_set_size(all, 0);
		collect(info, all);
		for (guint i = 0; i < all->len; i++) {
			double most = 0;
			if (GTK_IS_SPIN_BUTTON(all->pdata[i]))
				gtk_spin_button_get_range(all->pdata[i], NULL, &most);
			if (most == 23) {
				gtk_widget_grab_focus(all->pdata[i]);
				gtk_entry_set_text(all->pdata[i], "4");
			}
		}
		from_menu("close");
		return 2;
	}
	}
	return ENDS;
}

static void s_info_time_after(void) { check(kept("T040000") == 1, "Close after a time was typed in the info: it's kept"); }

static void s_info_close_after(void) { check(kept("DESCRIPTION:two litres") == 1, "Close while the info is open: its notes are kept"); }

/* A title just changed, with no Return after it, and a command from the menu bar. */
static int title_then(int n, const char *command)
{
	static int waited;
	switch (n) {
	case 0:
		pick(milk);
		gtk_widget_grab_focus(selected_item()->entry);
		gtk_entry_set_text(GTK_ENTRY(selected_item()->entry), "Milk and honey");
		from_menu(command);
		return 1;
	case 1:
		return ++waited < 10 ? 1 : DONE;
	}
	return DONE;
}

static int s_title_new(int n)
{
	int next = title_then(n, "new-reminder");
	if (next == DONE)
		check(kept("SUMMARY:Milk and honey") == 1, "New Reminder after a title was changed: the change is kept");
	return next;
}

static int s_title_indent(int n)
{
	int next = title_then(n, "indent");
	if (next == DONE)
		check(kept("SUMMARY:Milk and honey") == 1, "Indent after a title was changed: the change is kept");
	return next;
}

static int s_title_close(int n)
{
	int next = title_then(n, "close");
	return next == 1 ? ENDS : next;
}

static void s_title_close_after(void) { check(kept("SUMMARY:Milk and honey") == 1, "Close after a title was changed: the change is kept"); }

/* An alert's banner clicked while a title is being typed (g4-reminders --show UID). */
static int s_show(int n)
{
	static int waited;
	switch (n) {
	case 0:
		from_menu("new-reminder");
		return 1;
	case 1:
		if (!focused_item())
			return 1;
		gtk_entry_set_text(GTK_ENTRY(focused_item()->entry), "Ring the plumber");
		show_uid(report);
		return 2;
	case 2:
		if (++waited < 10)
			return 2;
		check(kept("SUMMARY:Ring the plumber") == 1, "another one shown: the title being typed is kept");
	}
	return DONE;
}

/* No room on the disk: nothing more can be written, for a while. */
static void disk_full(gboolean full)
{
	struct rlimit l;
	signal(SIGXFSZ, SIG_IGN);
	getrlimit(RLIMIT_FSIZE, &l);
	l.rlim_cur = full ? 0 : l.rlim_max;
	setrlimit(RLIMIT_FSIZE, &l);
}

/* A title changed then: it says that it isn't saved; Close asks, and stays; and with room again, Close saves it. */
static int s_full(int n)
{
	static int waited;
	GtkWidget *d = sheet();
	switch (n) {
	case 0:
		pick(milk);
		gtk_widget_grab_focus(selected_item()->entry);
		gtk_entry_set_text(GTK_ENTRY(selected_item()->entry), "Milk and honey");
		disk_full(TRUE);
		from_menu("new-reminder");
		return 1;
	case 1:
		if (!d && ++waited < 20)
			return 1;
		disk_full(FALSE);
		check(d != NULL, "a change that can't be saved: it says so");
		if (!d)
			return DONE;
		disk_full(TRUE);
		answer(d);
		from_menu("close");
		return 2;
	case 2:
		if (!d || waited++ < 30)
			return 2;
		disk_full(FALSE);
		check(w.win && kept("SUMMARY:Milk and honey") == 0, "Close asks first");
		gtk_dialog_response(GTK_DIALOG(d), GTK_RESPONSE_CANCEL);
		return 3;
	case 3:
		if (d || waited++ < 40)
			return 3;
		check(gtk_widget_get_mapped(GTK_WIDGET(w.win)), "and Cancel keeps it open");
		from_menu("close");
	}
	return ENDS;
}

static void s_full_after(void) { check(kept("SUMMARY:Milk and honey") == 1, "with room on the disk again, Close saves it"); }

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
	{"close", s_close, NULL}, {"view", s_view, NULL}, {"new", s_new, NULL}, {"completed", s_completed, NULL},
	{"twice", s_twice, NULL}, {"info-delete", s_info_delete, NULL},
	{"info-close", s_info_close, s_info_close_after}, {"info-time", s_info_time, s_info_time_after},
	{"title-new", s_title_new, NULL}, {"title-indent", s_title_indent, NULL},
	{"title-close", s_title_close, s_title_close_after}, {"show", s_show, NULL}, {"full", s_full, s_full_after},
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
