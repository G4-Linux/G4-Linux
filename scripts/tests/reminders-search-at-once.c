// SPDX-License-Identifier: GPL-2.0-or-later
// Reminders, with something done at once after a search's last letter: before the search field has told of it, which is 150 ms later. Before, it was
// done to the reminder chosen until then, whether it was found or not. Real key events go to the window one after another, with nothing in between,
// so it doesn't depend on how busy the computer is. What's become of each reminder is read from its file. One case for each run. By
// reminders-search-at-once.sh.
#include <gtk/gtk.h>
/* The right-click menu is kept here instead of put on the screen */
static GtkWidget *right_click;
#define gtk_menu_popup_at_pointer(menu, event) ((void)(event), right_click = GTK_WIDGET(menu))
#include "window.c"
#include <glib/gstdio.h>

static const char *which;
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
	for (int up = 0; up < 2; up++) {
		GdkEvent *e = gdk_event_new(up ? GDK_KEY_RELEASE : GDK_KEY_PRESS);
		e->key.window = g_object_ref(gtk_widget_get_window(GTK_WIDGET(w.win)));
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

static const char *const names[] = {"Alpha", "Bravo wharf", "Charlie", "Delta wharf", "Echo", "Golf quay", "Golf one"};       /* (the last is a subtask) */
static char *uids[G_N_ELEMENTS(names)];

static const char *uid_of(const char *name)
{
	for (guint i = 0; i < G_N_ELEMENTS(names); i++)
		if (!strcmp(names[i], name))
			return uids[i];
	return NULL;
}

static char *line_of(const char *text, const char *begins)
{
	const char *p = strstr(text, begins);
	return p ? g_strndup(p + strlen(begins), strcspn(p + strlen(begins), "\r\n")) : NULL;
}

/* What's become of the reminders by their files, as "Alpha deleted; Echo flagged; Echo: Echoabc; new: abc" */
static char *become(void)
{
	GString *s = g_string_new(""), *new = g_string_new("");
	gboolean there[G_N_ELEMENTS(names)] = {FALSE};
	GDir *d = g_dir_open(rem_root(), 0, NULL);
	for (const char *a; d && (a = g_dir_read_name(d)); ) {
		g_autofree char *dir = g_build_filename(rem_root(), a, NULL);
		GDir *l = g_dir_open(dir, 0, NULL);
		for (const char *f; l && (f = g_dir_read_name(l)); ) {
			g_autofree char *p = g_build_filename(dir, f, NULL), *t = NULL;
			if (!g_str_has_suffix(f, ".ics") || !g_file_get_contents(p, &t, NULL, NULL))
				continue;
			g_autofree char *uid = line_of(t, "\nUID:"), *title = line_of(t, "\nSUMMARY:"), *under = line_of(t, "\nRELATED-TO");
			guint i;
			for (i = 0; i < G_N_ELEMENTS(names) && g_strcmp0(uids[i], uid); i++)
				;
			if (i == G_N_ELEMENTS(names)) {
				g_string_append_printf(new, "new: %s; ", title);
				continue;
			}
			there[i] = TRUE;
			if (g_strcmp0(title, names[i]))
				g_string_append_printf(s, "%s: %s; ", names[i], title);
			if (strstr(t, "FLAG") && strstr(strstr(t, "FLAG"), "TRUE"))
				g_string_append_printf(s, "%s flagged; ", names[i]);
			if (strstr(t, "STATUS:COMPLETED"))
				g_string_append_printf(s, "%s completed; ", names[i]);
			if (!under != (i != 6))
				g_string_append_printf(s, "%s %s; ", names[i], under ? "made a subtask" : "no subtask any more");
		}
		if (l)
			g_dir_close(l);
	}
	if (d)
		g_dir_close(d);
	for (guint i = 0; i < G_N_ELEMENTS(names); i++)
		if (!there[i])
			g_string_append_printf(s, "%s deleted; ", names[i]);
	g_string_append(s, new->str);
	g_string_free(new, TRUE);
	if (s->len)
		g_string_truncate(s, s->len - 2);
	return g_string_free(s, FALSE);
}
static void is(const char *that)
{
	g_autofree char *b = become(), *what = g_strdup_printf("what's become of the reminders is to be “%s”; it's", that);
	check(!strcmp(b, that), what, b);
}

static Item *item_of(const char *name)
{
	GtkListBoxRow *row;
	for (int i = 0; (row = gtk_list_box_get_row_at_index(GTK_LIST_BOX(w.items), i)); i++) {
		Item *it = g_object_get_data(G_OBJECT(row), "item");
		if (it && it->r && !g_strcmp0(it->r->uid, uid_of(name)))
			return it;
	}
	check(FALSE, "in the list is to be", name);
	return NULL;
}
static void choose(const char *name)
{
	Item *it = item_of(name);
	if (it) {
		gtk_widget_grab_focus(it->row);
		gtk_list_box_select_row(GTK_LIST_BOX(w.items), GTK_LIST_BOX_ROW(it->row));
	}
}
static void chosen_is(const char *name)
{
	Item *it = selected_item();
	g_autofree char *what = g_strdup_printf("chosen is to be %s; it's", name ? name : "none");
	check(!g_strcmp0(it ? it->r->title : NULL, name), what, it ? it->r->title : "none");
}
static void search_for(const char *words)
{
	gtk_widget_grab_focus(w.search);
	letters(words);
}
static int rows(void)
{
	int n = 0;
	while (gtk_list_box_get_row_at_index(GTK_LIST_BOX(w.items), n))
		n++;
	return n;
}
static void found(int n)
{
	g_autofree char *what = g_strdup_printf("shown are to be the %d that are found; there are", n), *have = g_strdup_printf("%d, %s", rows(), w.view == V_SEARCH ? "found" : "of a list");
	check(w.view == V_SEARCH && rows() == n, what, have);
}

/* As with the mouse, on the reminder's row */
static void press(const char *name, guint button)
{
	Item *it = item_of(name);
	if (!it)
		return;
	GtkAllocation a;
	gtk_widget_get_allocation(it->row, &a);
	gboolean r = FALSE;
	GdkEvent *e = gdk_event_new(GDK_BUTTON_PRESS);
	e->button.window = g_object_ref(gtk_widget_get_window(w.items));
	e->button.button = button;
	e->button.x = a.x + 5, e->button.y = a.y + a.height / 2;
	gdk_event_set_device(e, gdk_seat_get_pointer(gdk_display_get_default_seat(gdk_display_get_default())));
	g_signal_emit_by_name(w.items, "button-press-event", e, &r);
	gdk_event_free(e);
	if (button == 1)
		choose(name);
}
static void menu_choose(const char *label)
{
	check(right_click != NULL, "the right-click menu", "isn't there");
	if (!right_click)
		return;
	g_autoptr(GList) items = gtk_container_get_children(GTK_CONTAINER(right_click));
	for (GList *l = items; l; l = l->next)
		if (!g_strcmp0(gtk_menu_item_get_label(l->data), label))
			gtk_menu_item_activate(l->data);
	g_signal_emit_by_name(right_click, "selection-done");
	right_click = NULL;
}

/* As with a click beside it. (Reminders destroys it then; while a click's under way, GTK holds it.) */
static void close_info(void)
{
	GtkWidget *pop = g_object_ref(w.info->pop);
	gtk_popover_popdown(GTK_POPOVER(pop));
	g_object_unref(pop);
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
static void others_are_found(void) { gtk_entry_set_text(GTK_ENTRY(w.search), "charlie"); }

static gboolean run(gpointer u)
{
	(void)u;
	wait_ms(300);
	show_view(V_LIST, rem_default_list());
	choose("Echo");
	wait_ms(200);
	chosen_is("Echo");
	is("");
	gboolean later = g_str_has_suffix(which, ", after a pause");
	g_autofree char *c = g_strndup(which, strlen(which) - (later ? strlen(", after a pause") : 0));
#define CASE(n) else if (!strcmp(c, n))
#define PAUSE do { if (later) wait_ms(500); } while (0)
	if (0) {}
	/* Echo is chosen in the list; then “wharf” is searched for, and Echo isn't one of those: nothing's chosen then. */
	CASE("Delete from the menu") {
		search_for("wharf");
		PAUSE;
		cmd_delete();
		wait_ms(400);
		is(""), found(2), chosen_is(NULL);
	}
	CASE("Delete by its key, Ctrl+Backspace") {
		search_for("wharf");
		PAUSE;
		key(GDK_KEY_BackSpace, GDK_CONTROL_MASK);
		wait_ms(400);
		is("");
	}
	CASE("Delete after the arrow keys") {
		search_for("wharf");
		PAUSE;
		key(GDK_KEY_Down, 0), key(GDK_KEY_Down, 0);
		GtkWidget *f = gtk_window_get_focus(w.win);
		Item *it = f && GTK_IS_ENTRY(f) ? NULL : selected_item();
		g_autofree char *that = it ? g_strconcat(it->r->title, " deleted", NULL) : g_strdup("");
		check(!it || strstr(it->r->title, "wharf"), "chosen with the arrow keys is", it ? it->r->title : NULL);
		key(GDK_KEY_Delete, 0);
		wait_ms(400);
		is(that);
	}
	CASE("Delete the one that's found, and Undo") {         /* (chosen before, and one of those that are found: it stays chosen) */
		choose("Delta wharf");
		search_for("wharf");
		PAUSE;
		cmd_delete();
		wait_ms(400);
		is("Delta wharf deleted"), found(1);
		cmd_undo();
		wait_ms(400);
		is("");
	}
	CASE("Delete one with a subtask") {
		choose("Golf quay");
		search_for("golf");
		PAUSE;
		answer(GTK_RESPONSE_ACCEPT, others_are_found);
		cmd_delete();
		wait_ms(400);
		check(q.says && strstr(q.says, "“Golf quay”"), "the question is to name Golf quay; it says", q.says);
		is("Golf quay deleted; Golf one deleted");
		cmd_undo();
		wait_ms(400);
		is("");
	}
	CASE("Delete one with a subtask that isn't found") {
		choose("Golf quay");
		search_for("wharf");
		PAUSE;
		answer(GTK_RESPONSE_ACCEPT, NULL);
		cmd_delete();
		wait_ms(900);
		check(!q.says, "nothing's to be asked; it says", q.says), is("");
	}
	CASE("Flag") {
		search_for("wharf");
		PAUSE;
		cmd_flag();
		wait_ms(400);
		is("");
	}
	CASE("Mark as Completed") {
		search_for("wharf");
		PAUSE;
		key(GDK_KEY_c, GDK_CONTROL_MASK | GDK_SHIFT_MASK);
		wait_ms(400);
		is("");
	}
	CASE("Indent") {
		search_for("wharf");
		PAUSE;
		cmd_indent();
		wait_ms(400);
		is("");
	}
	CASE("Outdent") {
		choose("Golf one");
		search_for("wharf");
		PAUSE;
		cmd_outdent();
		wait_ms(400);
		is("");
	}
	CASE("Show Info") {
		search_for("wharf");
		PAUSE;
		cmd_info();
		check(!w.info, "shown is the info of", w.info ? w.info->it->r->title : NULL);
		wait_ms(400);
		found(2);
	}
	CASE("New") {
		search_for("wharf");
		PAUSE;
		key(GDK_KEY_n, GDK_CONTROL_MASK), letters("abcd");
		wait_ms(400);
		letters("efgh"), key(GDK_KEY_Escape, 0);
		wait_ms(400);
		is("new: abcdefgh"), check(!*gtk_entry_get_text(GTK_ENTRY(w.search)), "left in the search field is", gtk_entry_get_text(GTK_ENTRY(w.search)));
	}
	CASE("New, while a title that's found is changed") {
		search_for("wharf");
		wait_ms(400);
		gtk_widget_grab_focus(item_of("Delta wharf")->entry);
		key(GDK_KEY_End, 0), letters("xy"), key(GDK_KEY_n, GDK_CONTROL_MASK), letters("abcd");
		wait_ms(400);
		letters("efgh"), key(GDK_KEY_Escape, 0);
		wait_ms(400);
		is("Delta wharf: Delta wharfxy; new: abcdefgh");
	}
	CASE("a click below the list") {        /* (a new one, in the list that was seen when it was clicked) */
		search_for("wharf");
		GdkEventButton e = {.type = GDK_BUTTON_PRESS, .button = 1};
		on_blank_press(w.items, &e, NULL);
		letters("abcd");
		wait_ms(400);
		letters("efgh"), key(GDK_KEY_Escape, 0);
		wait_ms(400);
		is("new: abcdefgh"), check(w.view == V_LIST && rows() == 8, "the list", "isn't shown with the new one");
	}
	CASE("a title typed into at once") {    /* Echo's, that's seen and clicked: the search waits until that's done */
		search_for("wharf");
		gtk_widget_grab_focus(item_of("Echo")->entry);
		key(GDK_KEY_End, 0), letters("abcd");
		wait_ms(500);
		letters("efgh");
		wait_ms(300);
		gtk_widget_grab_focus(w.search);
		wait_ms(400);
		is("Echo: Echoabcdefgh"), found(2);
	}
	CASE("a title typed into at once, then Return") {
		search_for("wharf");
		gtk_widget_grab_focus(item_of("Echo")->entry);
		key(GDK_KEY_End, 0), letters("abcd");
		wait_ms(500);
		letters("efgh"), key(GDK_KEY_Return, 0), letters("next");
		wait_ms(500);
		letters("one"), key(GDK_KEY_Escape, 0);
		wait_ms(400);
		is("Echo: Echoabcdefgh; new: nextone"), found(2);
	}
	CASE("a title typed into at once, Return, then Escape") {
		search_for("wharf");
		gtk_widget_grab_focus(item_of("Echo")->entry);
		key(GDK_KEY_End, 0), letters("abcd"), key(GDK_KEY_Return, 0);
		wait_ms(400);
		key(GDK_KEY_Escape, 0);
		wait_ms(400);
		is("Echo: Echoabcd"), found(2);
	}
	CASE("the info of one, opened at once") {
		search_for("wharf");
		on_info_clicked(NULL, item_of("Echo"));
		wait_ms(500);
		check(w.info && !g_strcmp0(w.info->it->r->title, "Echo"), "Echo's info", "isn't open any more");
		if (w.info) {
			gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w.info->flag), TRUE);
			close_info();
		}
		wait_ms(600);
		is("Echo flagged"), found(2);
	}
	CASE("an info opened and closed") {     /* (without a search: as it always was) */
		on_info_clicked(NULL, item_of("Echo"));
		wait_ms(500);
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w.info->flag), TRUE);
		close_info();
		wait_ms(600);
		is("Echo flagged"), chosen_is("Echo");
	}
	CASE("one clicked at once") {           /* Charlie, still in the list that's seen: it's the one that's meant */
		search_for("wharf");
		press("Charlie", 1);
		key(GDK_KEY_Delete, 0);
		wait_ms(500);
		is("Charlie deleted"), found(2);
	}
	CASE("the right-click menu") {          /* (the search waits until it's closed) */
		search_for("wharf");
		press("Charlie", 3);
		wait_ms(500);
		menu_choose("Delete");
		wait_ms(400);
		is("Charlie deleted"), found(2);
	}
	CASE("Undo from the menu") {            /* (what comes back is shown) */
		choose("Charlie");
		cmd_delete();
		is("Charlie deleted");
		search_for("wharf");
		PAUSE;
		cmd_undo();
		wait_ms(500);
		is(""), chosen_is("Charlie");
	}
	CASE("one shown from elsewhere") {      /* (by an alert, or another program) */
		search_for("wharf");
		PAUSE;
		show_uid(uid_of("Charlie"));
		wait_ms(500);
		chosen_is("Charlie"), check(w.view == V_LIST, "shown is", "what was found");
	}
	CASE("Escape") {
		search_for("wharf");
		PAUSE;
		key(GDK_KEY_Escape, 0);
		wait_ms(400);
		is(""), check(w.view != V_SEARCH && !*gtk_entry_get_text(GTK_ENTRY(w.search)), "shown is", "what was found");
	}
	CASE("another list") {
		search_for("wharf");
		PAUSE;
		key(GDK_KEY_3, GDK_CONTROL_MASK);
		wait_ms(400);
		check(w.view == V_ALL && rows() == 7 && !*gtk_entry_get_text(GTK_ENTRY(w.search)), "all seven", "aren't shown");
	}
	else
		check(FALSE, "there's no such case", which);
	g_application_quit(G_APPLICATION(w.app));
	return G_SOURCE_REMOVE;
}

int main(int argc, char **argv)
{
	if (argc != 2)
		return 2;
	which = argv[1];
	rem_load();
	List *l = rem_default_list();
	for (guint i = 0; i < G_N_ELEMENTS(names); i++) {
		Reminder *r = rem_reminder_new(l, names[i]);
		if (i == 6)
			r->parent = g_strdup(uids[5]);
		rem_reminder_save(r);
		uids[i] = g_strdup(r->uid);
	}
	g_timeout_add(400, run, NULL);
	argv[1] = NULL;
	reminders_app_run(1, argv);
	return wrong ? 1 : 0;
}
