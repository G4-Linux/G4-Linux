// SPDX-License-Identifier: GPL-2.0-or-later
// Calendar, with something done to an event at once after a search's last letter, or while what was found hides the day: before, it was done to the
// event selected in the day, which couldn't be seen any more. Real key events go to the window one after another, with nothing in between, so it
// doesn't depend on how busy the computer is. What's deleted and written is read from the events' files. One case for each run. By
// calendar-search-at-once.sh.
#include "window.c"
#include <glib/gstdio.h>

static const char *folder, *which;      /* the folder with the events, and the case */
static int wrong;

static void check(gboolean good, const char *what, const char *got)
{
	if (!good) {
		wrong++;
		g_print("     %s: %s\n", what, got && *got ? got : "nothing");
	}
}

static void wait_ms(int ms)
{
	for (gint64 end = g_get_monotonic_time() + ms * 1000; g_get_monotonic_time() < end; )
		if (!g_main_context_iteration(NULL, FALSE))
			g_usleep(1000);
}

static void key(guint k, GdkModifierType m)
{
	GdkKeymapKey *codes = NULL;
	int n = 0;
	gdk_keymap_get_entries_for_keyval(gdk_keymap_get_for_display(gdk_display_get_default()), k, &codes, &n);
	for (int up = 0; up < 2 && main_window; up++) {
		GdkEvent *e = gdk_event_new(up ? GDK_KEY_RELEASE : GDK_KEY_PRESS);
		e->key.window = g_object_ref(gtk_widget_get_window(main_window));
		e->key.time = GDK_CURRENT_TIME;
		e->key.keyval = k;
		e->key.state = m;
		e->key.hardware_keycode = n ? codes[0].keycode : 0;
		gdk_event_set_device(e, gdk_seat_get_keyboard(gdk_display_get_default_seat(gdk_display_get_default())));
		gtk_main_do_event(e);
		gdk_event_free(e);
	}
	g_free(codes);
}

static void letters(const char *s) { for (; *s; s++) key(gdk_unicode_to_keyval(*s), 0); }

static int by_words(gconstpointer a, gconstpointer b) { return strcmp(*(char *const *)a, *(char *const *)b); }

/* The titles in the events' files, in order. (An event that repeats and was changed has more than one.) */
static char *titles(void)
{
	store_flush();
	g_autoptr(GPtrArray) t = g_ptr_array_new_with_free_func(g_free);
	GDir *d = g_dir_open(folder, 0, NULL);
	for (const char *n; (n = g_dir_read_name(d)); ) {
		g_autofree char *f = g_build_filename(folder, n, NULL), *text = NULL;
		if (!g_str_has_suffix(n, ".ics") || !g_file_get_contents(f, &text, NULL, NULL))
			continue;
		for (char *p = text; (p = strstr(p, "SUMMARY:")); ) {
			p += 8;
			g_ptr_array_add(t, g_strndup(p, strcspn(p, "\r\n")));
		}
	}
	g_dir_close(d);
	g_ptr_array_sort(t, by_words);
	g_ptr_array_add(t, NULL);
	return g_strjoinv(", ", (char **)t->pdata);
}
#define ALL "Alpha, Bravo wharf, Charlie, Delta wharf, Foxtrot quay"

static void kept(const char *are)
{
	g_autofree char *t = titles(), *w = g_strdup_printf("the events are to be %s; they are", are);
	check(!strcmp(t, are), w, t);
}

static gboolean file_has(const char *uid, const char *words)
{
	store_flush();
	g_autofree char *f = g_strdup_printf("%s/%s.ics", folder, uid), *text = NULL;
	return g_file_get_contents(f, &text, NULL, NULL) && strstr(text, words);
}

/* The one highlighted in what was found */
static const char *lit(void)
{
	GtkListBoxRow *r = gtk_list_box_get_selected_row(GTK_LIST_BOX(results_list));
	Occ *o = r ? g_object_get_data(G_OBJECT(r), "occ") : NULL;
	return o && o->ev ? o->ev->summary : NULL;
}
static void light(const char *name)
{
	GtkListBoxRow *r;
	for (int i = 0; (r = gtk_list_box_get_row_at_index(GTK_LIST_BOX(results_list), i)); i++) {
		Occ *o = g_object_get_data(G_OBJECT(r), "occ");
		if (o->ev && !g_strcmp0(o->ev->summary, name)) {
			gtk_widget_grab_focus(GTK_WIDGET(r));
			gtk_list_box_select_row(GTK_LIST_BOX(results_list), r);
		}
	}
	check(!g_strcmp0(lit(), name), "highlighted is", lit());
}

static gboolean found_shown(void) { return gtk_stack_get_visible_child(GTK_STACK(stack)) == results; }

/* The event Alpha is selected in the day, as with a click on it. */
static void select_in_day(const char *uid)
{
	Event *e = event_find_uid(uid);
	Occ o = {.ev = e, .start = e->start, .end = e->end, .summary = e->summary, .allday = e->allday};
	window_go(day_floor(e->start), VIEW_DAY);
	gtk_widget_grab_focus(grid);
	gtk_widget_child_focus(grid, GTK_DIR_TAB_FORWARD);
	window_select(&o);
	wait_ms(200);
	check(selected.ev == e, "selected in the day is", selected.summary);
}
static void search_for(const char *words)
{
	gtk_widget_grab_focus(search);
	letters(words);
}

static gboolean on_offer(const char *action)
{
	return g_action_group_get_action_enabled(G_ACTION_GROUP(cal_app), action);
}

static gboolean gone(const char *uid, const char *title)
{
	Event *e = event_find_uid(uid);
	return title ? e && !g_strcmp0(e->summary, title) : !e;
}

/* The next question: what it says, then how it's answered, after it has stood there for a while. */
static struct { char *says; int answer; void (*meanwhile)(void); gint64 since; } q;
static gboolean look(gpointer u)
{
	(void)u;
	g_autoptr(GList) tops = gtk_window_list_toplevels();
	for (GList *l = tops; l; l = l->next) {
		if (!GTK_IS_MESSAGE_DIALOG(l->data) || !gtk_widget_get_mapped(l->data))
			continue;
		if (!q.since) {
			q.since = g_get_monotonic_time();
			g_object_get(l->data, "text", &q.says, NULL);
			if (q.meanwhile)
				q.meanwhile();
			return G_SOURCE_CONTINUE;
		}
		if (g_get_monotonic_time() < q.since + 600 * 1000)
			return G_SOURCE_CONTINUE;
		gtk_dialog_response(l->data, q.answer);
		return G_SOURCE_REMOVE;
	}
	return G_SOURCE_CONTINUE;
}
static void answer(int with, void (*meanwhile)(void))
{
	g_free(q.says);
	memset(&q, 0, sizeof q);
	q.answer = with, q.meanwhile = meanwhile;
	g_timeout_add(20, look, NULL);
}

/* A sync writes the event with another TITLE, or takes it away (NULL); Calendar sees that a moment later. */
static void from_elsewhere(const char *uid, const char *title)
{
	g_autofree char *f = g_strdup_printf("%s/%s.ics", folder, uid), *text = NULL;
	if (!title) {
		g_remove(f);
	} else if (g_file_get_contents(f, &text, NULL, NULL)) {
		char *p = strstr(text, "SUMMARY:");
		g_autofree char *new = g_strdup_printf("%.*sSUMMARY:%s%s", (int)(p - text), text, title, p + strcspn(p, "\r\n"));
		g_file_set_contents(f, new, -1, NULL);
	}
	for (int i = 0; i < 80 && !gone(uid, title); i++)
		wait_ms(50);
	check(gone(uid, title), "Calendar", "hasn't seen the change");
	wait_ms(100);
}
static void foxtrot_goes(void) { from_elsewhere("e5", NULL); }
static void told(const char *words)
{
	const char *t = gtk_label_get_text(GTK_LABEL(status_label));
	check(strstr(t, words) != NULL, "said is", t);
}
static void others_are_found(void) { gtk_entry_set_text(GTK_ENTRY(search), "charlie"); }

static void press_a(GtkWidget *w, gpointer what)
{
	if (GTK_IS_BUTTON(w) && !g_strcmp0(gtk_button_get_label(GTK_BUTTON(w)), what))
		gtk_button_clicked(GTK_BUTTON(w));
	else if (GTK_IS_CONTAINER(w))
		gtk_container_forall(GTK_CONTAINER(w), press_a, what);
}

static gboolean run(gpointer u)
{
	(void)u;
	for (int i = 0; i < 200 && !store_loaded; i++)
		wait_ms(50);
	wait_ms(400);
	select_in_day("e1");
	kept(ALL);
	gboolean later = g_str_has_suffix(which, ", after a pause");
	g_autofree char *c = g_strndup(which, strlen(which) - (later ? strlen(", after a pause") : 0));
#define CASE(n) else if (!strcmp(c, n))
#define PAUSE do { if (later) wait_ms(600); } while (0)
	if (0) {}
	/* Alpha is selected in the day, and hidden by what's found: nothing's highlighted there, so there's nothing to delete. */
	CASE("Delete from the menu") {
		search_for("wharf");
		PAUSE;
		a_delete(NULL, NULL, NULL);
		wait_ms(600);
		kept(ALL), check(found_shown(), "what's found is to be shown, it", "isn't");
	}
	CASE("Delete by key") {
		search_for("wharf");
		PAUSE;
		key(GDK_KEY_Tab, 0);
		const char *name = lit();
		key(GDK_KEY_Delete, 0);
		wait_ms(600);
		kept(!name ? ALL : !strcmp(name, "Bravo wharf") ? "Alpha, Charlie, Delta wharf, Foxtrot quay" : "Alpha, Bravo wharf, Charlie, Foxtrot quay");
	}
	CASE("Delete with nothing found") {
		search_for("nobodyhasthis");
		PAUSE;
		a_delete(NULL, NULL, NULL);
		key(GDK_KEY_Tab, 0), key(GDK_KEY_Delete, 0), key(GDK_KEY_BackSpace, 0);
		wait_ms(600);
		kept(ALL);
	}
	CASE("Delete after the arrow keys") {
		search_for("wharf");
		PAUSE;
		key(GDK_KEY_Down, 0), key(GDK_KEY_Down, 0);
		g_autofree char *name = g_strdup(lit());
		check(name != NULL, "highlighted after twice down is", name);
		key(GDK_KEY_Delete, 0);
		wait_ms(600);
		kept(!name ? ALL : !strcmp(name, "Bravo wharf") ? "Alpha, Charlie, Delta wharf, Foxtrot quay" : "Alpha, Bravo wharf, Charlie, Foxtrot quay");
	}
	CASE("Delete the one highlighted, by key") {
		search_for("wharf");
		wait_ms(600);
		light("Delta wharf");
		key(GDK_KEY_Delete, 0);
		wait_ms(400);
		kept("Alpha, Bravo wharf, Charlie, Foxtrot quay");
		check(found_shown() && gtk_list_box_get_row_at_index(GTK_LIST_BOX(results_list), 0) && !gtk_list_box_get_row_at_index(GTK_LIST_BOX(results_list), 1),
		      "one is still found, shown are", "others");
		key(GDK_KEY_Delete, 0), a_delete(NULL, NULL, NULL);     /* (nothing is highlighted now) */
		wait_ms(400);
		kept("Alpha, Bravo wharf, Charlie, Foxtrot quay");
	}
	CASE("Delete the one highlighted, from the menu, and Undo") {
		search_for("wharf");
		wait_ms(600);
		check(!on_offer("delete") && !on_offer("edit-event"), "with nothing highlighted, the menu offers", "to delete or edit it");
		light("Delta wharf");
		check(on_offer("delete") && on_offer("edit-event"), "with one highlighted, the menu offers", NULL);
		a_delete(NULL, NULL, NULL);
		wait_ms(400);
		kept("Alpha, Bravo wharf, Charlie, Foxtrot quay");
		a_undo(NULL, NULL, NULL);
		wait_ms(400);
		kept(ALL), check(file_has("e4", "LOCATION:Pier 4"), "Delta wharf after Undo", "isn't as it was");
		check(gtk_list_box_get_row_at_index(GTK_LIST_BOX(results_list), 1) != NULL, "after Undo, found are", "fewer than two");
	}
	CASE("Undo by key") {
		search_for("wharf");
		wait_ms(600);
		light("Delta wharf");
		key(GDK_KEY_Delete, 0), key(GDK_KEY_z, GDK_CONTROL_MASK);
		wait_ms(400);
		kept(ALL);
	}
	CASE("Delete in the day, and Undo") {   /* (without a search: as it always was) */
		key(GDK_KEY_Delete, 0);
		wait_ms(400);
		kept("Bravo wharf, Charlie, Delta wharf, Foxtrot quay");
		key(GDK_KEY_z, GDK_CONTROL_MASK);
		wait_ms(400);
		kept(ALL);
	}
	CASE("Delete one that repeats") {
		search_for("quay");
		wait_ms(600);
		light("Foxtrot quay");
		answer(1, others_are_found);            /* (only this one) */
		a_delete(NULL, NULL, NULL);
		wait_ms(400);
		check(q.says && strstr(q.says, "repeats"), "the question says", q.says);
		kept(ALL), check(file_has("e5", "EXDATE"), "taken out of Foxtrot quay is", NULL);
		undo(FALSE);
		wait_ms(400);
		kept(ALL), check(!file_has("e5", "EXDATE"), "after Undo, Foxtrot quay", "still lacks a day");
	}
	CASE("Delete one that repeats, then Cancel") {
		search_for("quay");
		wait_ms(600);
		light("Foxtrot quay");
		answer(GTK_RESPONSE_CANCEL, NULL);
		key(GDK_KEY_Delete, 0);
		wait_ms(400);
		kept(ALL), check(!file_has("e5", "EXDATE"), "after Cancel, Foxtrot quay", "lacks a day");
	}
	CASE("Edit one that a sync has just changed") {
		search_for("wharf");
		wait_ms(600);
		light("Delta wharf");
		from_elsewhere("e4", "Delta wharf later");
		key(GDK_KEY_e, GDK_CONTROL_MASK);
		told("just been changed");
		wait_ms(600);
		check(!editor_is_open() && found_shown(), "what's found", "isn't shown any more");
		light("Delta wharf later");             /* (it's listed as it is now) */
		key(GDK_KEY_e, GDK_CONTROL_MASK), letters("abcd");
		wait_ms(500);
		key(GDK_KEY_Return, 0);
		wait_ms(500);
		kept("Alpha, Bravo wharf, Charlie, Delta wharf laterabcd, Foxtrot quay");
	}
	CASE("Delete one that a sync has just changed") {
		search_for("wharf");
		wait_ms(600);
		light("Delta wharf");
		from_elsewhere("e4", "Delta wharf later");
		key(GDK_KEY_Delete, 0);
		told("just been changed");
		wait_ms(600);
		kept("Alpha, Bravo wharf, Charlie, Delta wharf later, Foxtrot quay");
		light("Delta wharf later");
		a_delete(NULL, NULL, NULL);
		wait_ms(400);
		kept("Alpha, Bravo wharf, Charlie, Foxtrot quay");
	}
	CASE("Delete one that a sync has just deleted") {
		search_for("wharf");
		wait_ms(600);
		light("Delta wharf");
		from_elsewhere("e4", NULL);
		a_delete(NULL, NULL, NULL);
		told("just been deleted");
		wait_ms(600);
		kept("Alpha, Bravo wharf, Charlie, Foxtrot quay");
		check(found_shown() && !gtk_list_box_get_row_at_index(GTK_LIST_BOX(results_list), 1), "still among what's found is", "the one that's gone");
	}
	CASE("Delete one that repeats, gone while it's asked about") {
		search_for("quay");
		wait_ms(600);
		light("Foxtrot quay");
		answer(1, foxtrot_goes);
		a_delete(NULL, NULL, NULL);
		wait_ms(600);
		kept("Alpha, Bravo wharf, Charlie, Delta wharf");
		GtkListBoxRow *r = gtk_list_box_get_row_at_index(GTK_LIST_BOX(results_list), 0);
		check(found_shown() && r && !g_object_get_data(G_OBJECT(r), "occ"), "said is to be that nothing's found; still there is", "the one that's gone");
	}
	CASE("Backspace in the search field") {
		search_for("wharf");
		PAUSE;
		for (int i = 0; i < 9; i++)
			key(GDK_KEY_BackSpace, 0);
		key(GDK_KEY_Delete, 0);
		wait_ms(600);
		kept(ALL), check(!found_shown(), "after an emptied search, shown is", "what was found");
	}
	CASE("Edit Event, nothing highlighted") {
		search_for("wharf");
		PAUSE;
		key(GDK_KEY_e, GDK_CONTROL_MASK);
		wait_ms(400);
		a_edit(NULL, NULL, NULL);
		wait_ms(400);
		check(!editor_is_open(), "open is", "an event that nobody chose");
		check(found_shown(), "what's found is to be shown, it", "isn't"), check(!selected.ev, "still selected, but hidden, is", selected.summary);
		gtk_entry_set_text(GTK_ENTRY(search), "");      /* (and nothing opens by itself when the day is back) */
		wait_ms(600);
		check(!editor_is_open(), "opened by itself, afterwards,", "is an event");
		kept(ALL);
	}
	CASE("Edit the one highlighted") {
		search_for("wharf");
		wait_ms(600);
		light("Delta wharf");
		key(GDK_KEY_e, GDK_CONTROL_MASK), letters("abcd");
		wait_ms(400);
		check(editor_is_open(), "open is", NULL);
		letters("efgh"), key(GDK_KEY_Return, 0);
		wait_ms(500);
		kept("Alpha, Bravo wharf, Charlie, Delta wharfabcdefgh, Foxtrot quay");
		check(!*gtk_entry_get_text(GTK_ENTRY(search)), "in the search field is", gtk_entry_get_text(GTK_ENTRY(search)));
	}
	CASE("Edit the one highlighted, from the menu") {
		search_for("wharf");
		wait_ms(600);
		light("Delta wharf");
		a_edit(NULL, NULL, NULL);
		wait_ms(500);
		letters("abcd"), key(GDK_KEY_Return, 0);
		wait_ms(500);
		kept("Alpha, Bravo wharf, Charlie, Delta wharfabcd, Foxtrot quay");
	}
	CASE("Return on one that's found") {    /* (its day is shown, with it selected; Return once more opens it) */
		search_for("delta");
		PAUSE;
		key(GDK_KEY_Tab, 0), key(GDK_KEY_Return, 0);
		wait_ms(400);
		if (!selected.ev) {             /* (Tab went to the button that empties the field, or the first Return only highlighted it) */
			light("Delta wharf");
			key(GDK_KEY_Return, 0);
			wait_ms(400);
		}
		check(selected.ev && !g_strcmp0(selected.ev->summary, "Delta wharf") && !found_shown(), "selected in its day is", selected.summary);
		key(GDK_KEY_Return, 0);
		wait_ms(400);
		letters("abcd"), key(GDK_KEY_Return, 0);
		wait_ms(500);
		kept("Alpha, Bravo wharf, Charlie, Delta wharfabcd, Foxtrot quay");
	}
	CASE("New") {
		search_for("wharf");
		PAUSE;
		key(GDK_KEY_n, GDK_CONTROL_MASK), letters("abcd");
		wait_ms(400);
		letters("efgh"), key(GDK_KEY_Return, 0);
		wait_ms(500);
		kept("Alpha, Bravo wharf, Charlie, Delta wharf, Foxtrot quay, abcdefgh");
		check(!found_shown(), "after New, shown is", "what was found");
	}
	CASE("New, in the week") {
		window_go(view_date, VIEW_WEEK);
		search_for("wharf");
		PAUSE;
		a_new_event(NULL, NULL, NULL);
		wait_ms(500);
		check(editor_is_open(), "the new event's popover", "isn't there");
		letters("abcdefgh"), key(GDK_KEY_Return, 0);
		wait_ms(500);
		kept("Alpha, Bravo wharf, Charlie, Delta wharf, Foxtrot quay, abcdefgh");
	}
	CASE("New, in the month") {
		window_go(view_date, VIEW_MONTH);
		search_for("wharf");
		PAUSE;
		key(GDK_KEY_n, GDK_CONTROL_MASK), letters("abcdefgh");
		wait_ms(500);
		key(GDK_KEY_Return, 0);
		wait_ms(500);
		kept("Alpha, Bravo wharf, Charlie, Delta wharf, Foxtrot quay, abcdefgh");
	}
	CASE("an event shown from elsewhere") { /* (by an alert, or another program) */
		search_for("wharf");
		PAUSE;
		window_show_event("e3", 0);
		wait_ms(600);
		check(editor_is_open() && !found_shown(), "Charlie's popover", "isn't there");
		check(selected.ev && !g_strcmp0(selected.ev->summary, "Charlie"), "selected is", selected.summary);
		letters("abcd"), key(GDK_KEY_Return, 0);
		wait_ms(500);
		kept("Alpha, Bravo wharf, Charlieabcd, Delta wharf, Foxtrot quay");
	}
	CASE("a search while an event is changed") {
		key(GDK_KEY_e, GDK_CONTROL_MASK);
		wait_ms(400);
		letters("abcd"), key(GDK_KEY_f, GDK_CONTROL_MASK);
		if (gtk_window_get_focus(GTK_WINDOW(main_window)) != search)
			gtk_widget_grab_focus(search);
		letters("wharf");
		wait_ms(900);
		a_delete(NULL, NULL, NULL);
		wait_ms(400);
		if (editor_is_open())
			editor_close();
		wait_ms(500);
		g_autofree char *t = titles();
		check(strstr(t, "Alphaabcd") != NULL, "Alpha was changed to Alphaabcd; the events are", t);
		kept("Alphaabcd, Bravo wharf, Charlie, Delta wharf, Foxtrot quay");
	}
	CASE("Delete in the event's popover") { /* (the button there: the event that's open) */
		key(GDK_KEY_e, GDK_CONTROL_MASK);
		wait_ms(400);
		check(editor_is_open(), "open is", NULL);
		gtk_entry_set_text(GTK_ENTRY(search), "wharf");
		GtkWidget *f = gtk_window_get_focus(GTK_WINDOW(main_window)), *pop = f ? gtk_widget_get_ancestor(f, GTK_TYPE_POPOVER) : NULL;
		check(pop != NULL, "the popover", "hasn't got the keyboard");
		if (pop)
			press_a(pop, (gpointer)"Delete");
		wait_ms(700);
		kept("Bravo wharf, Charlie, Delta wharf, Foxtrot quay");
	}
	CASE("Print") {                         /* (what's found can't be printed, and the hidden day isn't) */
		search_for("wharf");
		PAUSE;
		a_print(NULL, NULL, NULL);
		wait_ms(300);
		g_autoptr(GList) tops = gtk_window_list_toplevels();
		for (GList *l = tops; l; l = l->next)
			check(!GTK_IS_DIALOG(l->data) || !gtk_widget_get_mapped(l->data), "printed would be", "the day that isn't in sight");
	}
	CASE("another week, by key") {          /* (as with a pause: what was searched for is over, and a week on is shown) */
		search_for("wharf");
		PAUSE;
		key(GDK_KEY_t, GDK_CONTROL_MASK);
		wait_ms(600);
		check(!found_shown() && !*gtk_entry_get_text(GTK_ENTRY(search)), "today is to be shown, it's", "what was found");
		a_delete(NULL, NULL, NULL);
		wait_ms(400);
		kept(ALL);
	}
	CASE("an event clicked in the day at once") {   /* (before Delete the search takes effect, and hides it: it stays) */
		search_for("wharf");
		select_in_day("e3");
		key(GDK_KEY_Delete, 0);
		wait_ms(600);
		kept(ALL), check(found_shown(), "what's found is to be shown, it", "isn't");
	}
	CASE("a popover that can't come") {     /* (the year shows no events: what's typed after Return isn't lost) */
		window_go(view_date, VIEW_YEAR);
		wait_ms(200);
		key(GDK_KEY_Return, 0), key(GDK_KEY_f, GDK_CONTROL_MASK), letters("char");
		wait_ms(1500);
		letters("lie");
		check(!strcmp(gtk_entry_get_text(GTK_ENTRY(search)), "charlie"), "typed was “charlie”, in the search field is", gtk_entry_get_text(GTK_ENTRY(search)));
		wait_ms(500);
		check(found_shown() && !editor_is_open(), "what's found", "isn't shown");
	}
	else
		check(FALSE, "there's no such case", which);
	if (main_window)
		gtk_widget_destroy(main_window);
	g_application_quit(G_APPLICATION(cal_app));
	return G_SOURCE_REMOVE;
}

static void activate(GApplication *a, gpointer u)
{
	(void)a; (void)u;
	settings_load();
	time_init();
	store_init();
	store_undo_start();
	window_new();
	g_idle_add(run, NULL);
}

int main(int argc, char **argv)
{
	if (argc != 3)
		return 2;
	folder = argv[1], which = argv[2];
	cal_app = gtk_application_new(CAL_APP_ID, G_APPLICATION_NON_UNIQUE);
	g_signal_connect(cal_app, "activate", G_CALLBACK(activate), NULL);
	g_application_run(G_APPLICATION(cal_app), 0, NULL);
	return wrong ? 1 : 0;
}
