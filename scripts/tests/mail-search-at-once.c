// SPDX-License-Identifier: GPL-2.0-or-later
// Mail, with something done at once after a search's last letter: before the search field has told of it, which is 150 ms later. Real key and mouse
// events go to the window one after another, with nothing in between, so it doesn't depend on how busy the computer is. What was done to which message
// is read from Mail's own store. The whole program runs (its main() is mail_main here), with a server that can't be reached. One case for each run.
// And the keys that move through the list of messages, on the same letters. By mail-search-at-once.sh.
#include "window.c"

int mail_main(int argc, char **argv);
static const char *which;
static int wrong;
static gint64 printed = -1;

/* What Print was asked for. */
void __wrap_viewer_print(Viewer *v, GtkWindow *parent);
void __wrap_viewer_print(Viewer *v, GtkWindow *parent)
{
	(void)parent;
	printed = viewer_msg(v);
}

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
		e->key.window = g_object_ref(gtk_widget_get_window(GTK_WIDGET(main_window)));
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

static int row_of(gint64 id)
{
	for (guint i = 0; order && i < order->len; i++)
		if (g_array_index(order, Entry, i).id == id)
			return (int)i;
	return -1;
}

/* The mouse on message ID's row: BUTTON, once or (TWICE) as the second click of two. */
static void press(gint64 id, guint button, gboolean twice)
{
	static int x, y;                /* (a second click is where the first was) */
	if (!twice) {
		GdkRectangle r = {0, 0, 0, 0};
		GtkTreePath *p = gtk_tree_path_new_from_indices(row_of(id), -1);
		gtk_tree_view_get_cell_area(GTK_TREE_VIEW(list_view), p, gtk_tree_view_get_column(GTK_TREE_VIEW(list_view), 0), &r);
		gtk_tree_path_free(p);
		x = r.x + 40, y = r.y + r.height / 2;
	}
	static const GdkEventType once[] = {GDK_BUTTON_PRESS, GDK_BUTTON_RELEASE}, two[] = {GDK_BUTTON_PRESS, GDK_2BUTTON_PRESS, GDK_BUTTON_RELEASE};
	for (int i = 0; i < (twice ? 3 : 2); i++) {
		GdkEvent *e = gdk_event_new(twice ? two[i] : once[i]);
		e->button.window = g_object_ref(gtk_tree_view_get_bin_window(GTK_TREE_VIEW(list_view)));
		e->button.x = x;
		e->button.y = y;
		e->button.button = button;
		gdk_event_set_device(e, gdk_seat_get_pointer(gdk_display_get_default_seat(gdk_display_get_default())));
		gtk_main_do_event(e);
		gdk_event_free(e);
	}
}

/* ---- The letters ---- */

enum { ALPHA = 1, BRAVO, CHARLIE, DELTA, ECHO_WHARF, ECHO_OLD, DRAFT_ALPHA, DRAFT_WHARF, SENT_ONE };

static void sql(sqlite3 *db, const char *q)
{
	char *e = NULL;
	if (sqlite3_exec(db, q, NULL, NULL, &e) != SQLITE_OK)
		g_error("%s: %s", q, e);
}

static void a_message(sqlite3 *db, int id, int folder, int flags, int thread, const char *from, const char *subject)
{
	g_autofree char *q = g_strdup_printf("INSERT INTO msgs(id, folder, uid, flags, date, size, from_name, from_addr, subject, msgid, thread) VALUES"
					     "(%d, %d, %d, %d, %d, 100, '%s', '%s@example.org', '%s', '<%d@example.org>', %d)",
					     id, folder, id, flags, 1797800000 - id, from, from, subject, id, thread);
	sql(db, q);
	g_autofree char *raw = g_strdup_printf("From: %s <%s@example.org>\r\nTo: ana@g4test.nz\r\nSubject: %s\r\nMessage-ID: <%d@example.org>\r\n"
					       "Content-Type: text/plain\r\n\r\nWords from %s.\r\n", from, from, subject, id, from);
	sqlite3_stmt *s = NULL;
	sqlite3_prepare_v2(db, "INSERT INTO bodies(msg, raw, at) VALUES(?, ?, 1797800000)", -1, &s, NULL);
	sqlite3_bind_int(s, 1, id);
	sqlite3_bind_blob(s, 2, raw, (int)strlen(raw), SQLITE_TRANSIENT);
	if (sqlite3_step(s) != SQLITE_DONE)
		g_error("a message: %s", sqlite3_errmsg(db));
	sqlite3_finalize(s);
}

static void seed(void)
{
	g_autofree char *p = g_build_filename(dir_config(), "accounts.conf", NULL);
	g_file_set_contents(p, "[Account a1]\nDescription=Ana\nName=Ana\nEmail=ana@g4test.nz\nIncomingServer=127.0.0.1\nIncomingPort=1\nIncomingUser=x\n"
			       "OutgoingServer=127.0.0.1\nOutgoingPort=1\nOutgoingUser=x\nEnabled=true\n", -1, NULL);
	sqlite3 *db = store_open();
	sql(db, "INSERT INTO folders(id, account, path, name, delim, role, uidvalidity, uidnext, total) VALUES"
		"(1,'a1','INBOX','Inbox','/',1,7,50,6),(2,'a1','Drafts','Drafts','/',2,7,50,2),(3,'a1','Sent','Sent','/',3,7,50,1),"
		"(4,'a1','Junk','Junk','/',4,7,50,0),(5,'a1','Trash','Trash','/',5,7,50,0),(6,'a1','Archive','Archive','/',6,7,50,0),"
		"(7,'a1','Trips','Trips','/',0,7,50,0)");
	a_message(db, ALPHA, 1, F_SEEN, 1, "mere", "Alpha");
	a_message(db, BRAVO, 1, F_SEEN, 2, "hone", "Bravo wharf");
	a_message(db, CHARLIE, 1, 0, 3, "aroha", "Charlie");
	a_message(db, DELTA, 1, F_SEEN, 4, "tane", "Delta wharfs");
	a_message(db, ECHO_WHARF, 1, F_SEEN, 5, "kiri", "Echo wharf");
	a_message(db, ECHO_OLD, 1, F_SEEN, 5, "kiri", "Echo");
	a_message(db, DRAFT_ALPHA, 2, F_SEEN | F_DRAFT, 7, "ana", "Alpha");
	a_message(db, DRAFT_WHARF, 2, F_SEEN | F_DRAFT, 8, "ana", "Bravo wharf");
	a_message(db, SENT_ONE, 3, F_SEEN, 9, "ana", "To you");
	store_close(db);
}

/* The Inbox's messages that are still in it, those with (FLAG) or without (-FLAG) a mark: "Alpha; Charlie; ". 0: all. */
static char *inbox(int flag)
{
	GString *t = g_string_new("");
	g_autofree char *q = g_strdup_printf("SELECT subject FROM msgs WHERE folder = 1 AND (flags & 1032) = 0 AND (flags & %d) %s 0 ORDER BY id",
					     ABS(flag), flag > 0 ? "!=" : "=");
	sqlite3_stmt *s = NULL;
	sqlite3_prepare_v2(ui_db, q, -1, &s, NULL);
	while (sqlite3_step(s) == SQLITE_ROW)
		g_string_append_printf(t, "%s; ", (const char *)sqlite3_column_text(s, 0));
	sqlite3_finalize(s);
	return g_string_free(t, FALSE);
}

#define ALL "Alpha; Bravo wharf; Charlie; Delta wharfs; Echo wharf; Echo; "
static void inbox_has(int flag, const char *want)
{
	g_autofree char *is = inbox(flag), *what = g_strdup_printf("%s is to be “%s”, is", flag == F_FLAGGED ? "flagged" : flag == F_SEEN ? "read" : "the Inbox", want);
	check(!strcmp(is, want), what, is);
}

static void choose(gint64 id)
{
	int i = row_of(id);
	check(i >= 0, "the message to choose isn't in the list", "");
	if (i < 0)
		return;
	GtkTreePath *p = gtk_tree_path_new_from_indices(i, -1);
	gtk_tree_view_set_cursor(GTK_TREE_VIEW(list_view), p, NULL, FALSE);
	gtk_tree_path_free(p);
	gtk_widget_grab_focus(list_view);
	wait_ms(300);
	check(selected_id() == id && viewer_msg(viewer) == id && viewer_message(viewer), "to begin with the message is to be chosen and shown, it isn't", "");
}

static void search_for(const char *w)
{
	gtk_widget_grab_focus(search);
	letters(w);
}

/* The usual beginning. */
static void alpha_then_wharf(void)
{
	choose(ALPHA);
	search_for("wharf");
}

static void menu_bar(const char *action, GVariant *v) { g_action_group_activate_action(G_ACTION_GROUP(main_window), action, v); }

static void field_has(const char *want)
{
	const char *is = gtk_entry_get_text(GTK_ENTRY(search));
	g_autofree char *what = g_strdup_printf("the search is to say “%s”, says", want);
	check(!strcmp(is, want), what, is);
}

static void listed(int n)
{
	g_autofree char *is = g_strdup_printf("%d", order ? (int)order->len : 0), *what = g_strdup_printf("%d are to be listed, not", n);
	check(order && (int)order->len == n, what, is);
}

static void nothing_done(void)
{
	wait_ms(900);
	inbox_has(0, ALL);
	field_has("wharf");
	listed(3);
}

/* What a letter's window says: its fields, or NULL if there's no such window. */
static void words(GtkWidget *w, gpointer s)
{
	if (GTK_IS_ENTRY(w))
		g_string_append_printf(s, "%s; ", gtk_entry_get_text(GTK_ENTRY(w)));
	else if (GTK_IS_CONTAINER(w))
		gtk_container_forall(GTK_CONTAINER(w), words, s);
}
static char *letter(void)
{
	g_autoptr(GList) tops = gtk_window_list_toplevels();
	for (GList *l = tops; l; l = l->next)
		if (l->data != main_window && GTK_IS_APPLICATION_WINDOW(l->data) && gtk_widget_get_visible(l->data)) {
			GString *s = g_string_new("");
			words(l->data, s);
			return g_string_free(s, FALSE);
		}
	return NULL;
}
static void no_letter(void)
{
	wait_ms(900);
	g_autofree char *s = letter();
	check(!s, "there's to be no letter, but there is one to", s);
	listed(3);
}

static void choose_in_menu(const char *label)
{
	GtkWidget *menu = gtk_grab_get_current();
	check(menu && GTK_IS_MENU(menu), "there's no menu", "");
	g_autoptr(GList) items = menu && GTK_IS_MENU(menu) ? gtk_container_get_children(GTK_CONTAINER(menu)) : NULL;
	for (GList *l = items; l; l = l->next)
		if (!g_strcmp0(gtk_menu_item_get_label(l->data), label)) {
			gtk_menu_shell_activate_item(GTK_MENU_SHELL(menu), l->data, TRUE);
			return;
		}
	check(FALSE, "it's not in the menu", label);
}

/* The list has the keyboard, in a window that has it (which this screen, without a window manager, gives to none). */
static void to_the_list(void)
{
	gtk_widget_grab_focus(list_view);
	GdkEvent *e = gdk_event_new(GDK_FOCUS_CHANGE);
	e->focus_change.window = g_object_ref(gtk_widget_get_window(GTK_WIDGET(main_window)));
	e->focus_change.in = TRUE;
	gdk_event_set_device(e, gdk_seat_get_keyboard(gdk_display_get_default_seat(gdk_display_get_default())));
	gtk_main_do_event(e);
	gdk_event_free(e);
	check(gtk_widget_has_focus(list_view), "the list is to have the keyboard, it hasn't", "");
}

/* K goes to message ID: it's chosen, and shown. */
static void goes_to(guint k, gint64 id)
{
	key(k, 0);
	wait_ms(300);
	g_autofree char *what = g_strdup_printf("%s is to choose and show message %d, not", gdk_keyval_name(k), (int)id),
			*is = g_strdup_printf("%d (shown: %d)", (int)selected_id(), (int)viewer_msg(viewer));
	check(selected_id() == id && viewer_msg(viewer) == id, what, is);
}

/* A new letter comes: the list is made anew. */
static void a_new_one(int id)
{
	a_message(ui_db, id, 1, 0, id, "wiremu", "Foxtrot");
	sql(ui_db, "UPDATE msgs SET date = 1797800100 WHERE subject = 'Foxtrot'");
	gint64 was = selected_id();
	list_rebuild(TRUE);
	wait_ms(300);
	check(row_of(id) == 0 && selected_id() == was, "the new letter is to be first and the choice as it was, it isn't", "");
}

static void go(void)
{
#define CASE(name) if (!strcmp(which, name))
	CASE("Delete in the menu") {
		alpha_then_wharf();
		menu_bar("delete", NULL);
		nothing_done();
	}
	CASE("Down, then Delete") {
		alpha_then_wharf();
		gtk_widget_grab_focus(list_view);
		key(GDK_KEY_Delete, 0);
		nothing_done();
	}
	CASE("The toolbar's Delete") {
		alpha_then_wharf();
		gtk_button_clicked(GTK_BUTTON(b_delete));
		nothing_done();
	}
	CASE("Move to Junk in the menu") {
		alpha_then_wharf();
		menu_bar("junk", NULL);
		nothing_done();
	}
	CASE("Archive by its keys") {
		alpha_then_wharf();
		key(GDK_KEY_a, GDK_CONTROL_MASK | GDK_MOD1_MASK);
		nothing_done();
	}
	CASE("Flag by its keys") {
		alpha_then_wharf();
		key(GDK_KEY_l, GDK_CONTROL_MASK | GDK_SHIFT_MASK);
		nothing_done();
		inbox_has(F_FLAGGED, "");
	}
	CASE("Mark as Unread by its keys") {
		alpha_then_wharf();
		key(GDK_KEY_u, GDK_CONTROL_MASK | GDK_SHIFT_MASK);
		nothing_done();
		inbox_has(F_SEEN, "Alpha; Bravo wharf; Delta wharfs; Echo wharf; Echo; ");
	}
	CASE("Mark All as Read") {
		alpha_then_wharf();
		menu_bar("mark-all-read", NULL);
		nothing_done();
		inbox_has(F_SEEN, "Alpha; Bravo wharf; Delta wharfs; Echo wharf; Echo; ");
	}
	CASE("Move to, from the toolbar") {
		alpha_then_wharf();
		gtk_button_clicked(GTK_BUTTON(b_move));
		wait_ms(50);
		choose_in_menu("Trips");
		nothing_done();
	}
	CASE("Reply by its keys") {
		alpha_then_wharf();
		key(GDK_KEY_r, GDK_CONTROL_MASK);
		no_letter();
	}
	CASE("Reply All in the menu") {
		alpha_then_wharf();
		menu_bar("reply-all", NULL);
		no_letter();
	}
	CASE("Forward, the toolbar's") {
		alpha_then_wharf();
		gtk_button_clicked(GTK_BUTTON(b_forward));
		no_letter();
	}
	CASE("A pause, then Reply by its keys") {
		alpha_then_wharf();
		wait_ms(900);
		key(GDK_KEY_r, GDK_CONTROL_MASK);
		no_letter();
	}
	CASE("Print") {
		alpha_then_wharf();
		menu_bar("print", NULL);
		wait_ms(100);
		check(printed <= 0, "the message of before is printed", "Alpha");
	}
	CASE("One that's found stays chosen, and is answered") {
		choose(BRAVO);
		search_for("wharf");
		key(GDK_KEY_r, GDK_CONTROL_MASK);
		wait_ms(900);
		g_autofree char *s = letter();
		check(s && strstr(s, "hone@example.org") && strstr(s, "Re: Bravo wharf"), "the letter is to be to Hone, is", s);
	}
	CASE("One that's found stays chosen, and is deleted") {
		choose(BRAVO);
		search_for("wharf");
		menu_bar("delete", NULL);
		wait_ms(900);
		inbox_has(0, "Alpha; Charlie; Delta wharfs; Echo wharf; Echo; ");
	}
	CASE("One more letter, and what was chosen goes") {
		search_for("wharf");
		wait_ms(900);
		choose(BRAVO);
		gtk_widget_grab_focus(search);
		gtk_editable_set_position(GTK_EDITABLE(search), -1);
		letters("s");
		menu_bar("delete", NULL);
		wait_ms(900);
		inbox_has(0, ALL);
		listed(1);
	}
	CASE("A conversation: only what's found of it") {
		choose(ECHO_WHARF);
		search_for("wharf");
		menu_bar("delete", NULL);
		wait_ms(900);
		inbox_has(0, "Alpha; Bravo wharf; Charlie; Delta wharfs; Echo; ");
	}
	CASE("The search emptied: a conversation isn't chosen for its one message") {
		search_for("wharf");
		wait_ms(900);
		choose(ECHO_WHARF);
		gtk_widget_grab_focus(search);
		key(GDK_KEY_a, GDK_CONTROL_MASK);
		key(GDK_KEY_BackSpace, 0);
		menu_bar("delete", NULL);
		wait_ms(900);
		inbox_has(0, ALL);
		listed(5);
	}
	CASE("Clicked after the last letter") {
		choose(CHARLIE);
		search_for("wharf");
		press(ALPHA, 1, FALSE);
		key(GDK_KEY_Delete, 0);
		wait_ms(1200);
		inbox_has(0, "Bravo wharf; Charlie; Delta wharfs; Echo wharf; Echo; ");
		listed(3);
	}
	CASE("Clicked after the last letter, a pause: it's still shown, and answered") {
		choose(CHARLIE);
		search_for("wharf");
		press(ALPHA, 1, FALSE);
		wait_ms(1500);
		listed(3);
		menu_bar("delete", NULL);
		key(GDK_KEY_r, GDK_CONTROL_MASK);
		wait_ms(900);
		inbox_has(0, ALL);
		g_autofree char *s = letter();
		check(s && strstr(s, "mere@example.org"), "the letter is to be to Mere, is", s);
	}
	CASE("A right click, and Delete after a while") {
		choose(CHARLIE);
		search_for("wharf");
		press(ALPHA, 3, FALSE);
		wait_ms(900);
		choose_in_menu("Delete");
		wait_ms(1200);
		inbox_has(0, "Bravo wharf; Charlie; Delta wharfs; Echo wharf; Echo; ");
		listed(3);
	}
	CASE("A draft: a double click") {
		select_key("role:2");
		wait_ms(500);
		listed(2);
		search_for("wharf");
		press(DRAFT_ALPHA, 1, FALSE);
		wait_ms(250);
		press(DRAFT_ALPHA, 1, TRUE);
		wait_ms(1200);
		g_autofree char *s = letter();
		check(s && strstr(s, "Alpha; "), "the draft opened is to be Alpha, is", s);
	}
	CASE("Another mailbox") {
		alpha_then_wharf();
		key(GDK_KEY_2, GDK_CONTROL_MASK);
		wait_ms(900);
		field_has("");
		listed(1);
	}
	CASE("New mail's banner") {
		choose(CHARLIE);
		search_for("wharf");
		window_select_message(ALPHA);
		wait_ms(900);
		field_has("");
		listed(5);
		check(selected_id() == ALPHA && viewer_msg(viewer) == ALPHA, "Alpha is to be chosen and shown, it isn't", "");
	}
	CASE("The window closed, and opened again") {
		g_application_hold(G_APPLICATION(app));
		alpha_then_wharf();
		wait_ms(300);
		letters("s");
		gtk_widget_destroy(GTK_WIDGET(main_window));
		wait_ms(500);
		window_new();
		wait_ms(900);
		field_has("");
		listed(5);
	}
	CASE("A pause: the same as before") {
		alpha_then_wharf();
		wait_ms(900);
		menu_bar("delete", NULL);
		nothing_done();
		choose(BRAVO);
		menu_bar("delete", NULL);
		wait_ms(900);
		inbox_has(0, "Alpha; Charlie; Delta wharfs; Echo wharf; Echo; ");
	}
	/* The keys that move through the list. */
	CASE("Arrows after a click") {
		to_the_list();
		press(BRAVO, 1, FALSE);
		goes_to(GDK_KEY_Down, CHARLIE);
		goes_to(GDK_KEY_Up, BRAVO);
	}
	CASE("Arrows as Mail opens") {
		to_the_list();
		goes_to(GDK_KEY_Down, ALPHA);
		goes_to(GDK_KEY_Down, BRAVO);
		goes_to(GDK_KEY_Up, ALPHA);
	}
	CASE("Arrows once new mail came") {
		to_the_list();
		press(BRAVO, 1, FALSE);
		a_new_one(20);
		goes_to(GDK_KEY_Down, CHARLIE);
		goes_to(GDK_KEY_Up, BRAVO);
		goes_to(GDK_KEY_Up, ALPHA);
	}
	CASE("Home and End once new mail came") {
		to_the_list();
		press(BRAVO, 1, FALSE);
		a_new_one(20);
		goes_to(GDK_KEY_End, order && order->len ? g_array_index(order, Entry, order->len - 1).id : -1);
		goes_to(GDK_KEY_Home, 20);
	}
	CASE("Arrows after Delete") {
		to_the_list();
		press(BRAVO, 1, FALSE);
		wait_ms(300);
		key(GDK_KEY_BackSpace, 0);
		wait_ms(900);
		inbox_has(0, "Alpha; Charlie; Delta wharfs; Echo wharf; Echo; ");
		check(selected_id() == CHARLIE, "the next one is to be chosen, it isn't", "");
		goes_to(GDK_KEY_Down, DELTA);
		goes_to(GDK_KEY_Up, CHARLIE);
		goes_to(GDK_KEY_Up, ALPHA);
	}
	CASE("End as Mail opens") {
		to_the_list();
		goes_to(GDK_KEY_End, order && order->len ? g_array_index(order, Entry, order->len - 1).id : -1);
	}
}

static gboolean start(gpointer u)
{
	(void)u;
	if (!main_window || !order || !order->len)
		return G_SOURCE_CONTINUE;
	wait_ms(400);
	go();
	fflush(stdout);
	_exit(wrong ? 1 : 0);
}

int main(int argc, char **argv)
{
	if (argc != 2)
		return 2;
	which = argv[1];
	seed();
	g_timeout_add(50, start, NULL);
	char *args[] = {"g4-mail", NULL};
	return mail_main(1, args);
}
