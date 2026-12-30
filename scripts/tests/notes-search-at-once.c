// SPDX-License-Identifier: GPL-2.0-or-later
// Notes, with something done to a note at once after a search's last letter: before the search field has told of it, which is 150 ms later. Before,
// it was done to the note shown until then. Real key events go to the window one after another, with nothing in between, so it doesn't depend on how
// busy the computer is. What's become of each note is read from the store. One case for each run. By notes-search-at-once.sh.
#include <gtk/gtk.h>
#include "g4print.h"

/* What would be printed or sent, and the right-click menu, which is kept here instead of put on the screen */
static char *printed, *sent;
static GtkWidget *right_click;
#define g4_print_markup(win, title, markup) ((void)(win), (void)(markup), printed = g_strdup(title))
#define g_app_info_launch_default_for_uri(uri, context, error) ((void)(error), sent = g_strdup(uri), TRUE)
#define gtk_menu_popup_at_pointer(menu, event) ((void)(event), right_click = GTK_WIDGET(menu))
#include "window.c"
#undef g4_print_markup
gboolean notes_waiting(void) { return FALSE; }       /* (main.c's, which isn't here) */

static const char *files, *which;       /* a folder for files, and the case */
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
	for (int up = 0; up < 2 && w.win; up++) {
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

static const char *const names[] = {"Alpha", "Bravo wharf", "Charlie", "Delta wharf", "Echo", "Foxtrot"};       /* (Foxtrot is in Recently Deleted) */
static gint64 ids[G_N_ELEMENTS(names)];
static char *bodies[G_N_ELEMENTS(names)];

static gint64 id_of(const char *name)
{
	for (guint i = 0; i < G_N_ELEMENTS(names); i++)
		if (!strcmp(names[i], name))
			return ids[i];
	return 0;
}
static const char *shown(void)
{
	for (guint i = 0; i < G_N_ELEMENTS(names); i++)
		if (w.note == ids[i])
			return names[i];
	return w.note ? "a new one" : "none";
}
static void shows(const char *name)
{
	g_autofree char *what = g_strdup_printf("the note shown is to be %s; it's", name);
	check(!strcmp(shown(), name), what, shown());
}

/* What's become of the notes, as "Alpha deleted; Echo: abcEcho/line; new: abc" */
static char *become(void)
{
	save_now();
	GString *s = g_string_new("");
	for (guint i = 0; i < G_N_ELEMENTS(names); i++) {
		NoteInfo *n = store_note_info(ids[i]);
		g_autofree char *b = store_note_body(ids[i]);
		if (!n)
			g_string_append_printf(s, "%s gone for good; ", names[i]);
		else if ((n->deleted != 0) != (i == 5))
			g_string_append_printf(s, "%s %s; ", names[i], n->deleted ? "deleted" : "put back");
		if (n && n->pinned)
			g_string_append_printf(s, "%s pinned; ", names[i]);
		if (b && strcmp(b, bodies[i]))
			g_string_append_printf(s, "%s: %s; ", names[i], g_strdelimit(b, "\n", '/'));
		note_info_free(n);
	}
	gint64 last = ids[G_N_ELEMENTS(names) - 1];
	for (gint64 id = last + 1; id < last + 5; id++) {
		g_autofree char *b = store_note_body(id);
		if (b)
			g_string_append_printf(s, "new: %s; ", g_strdelimit(b, "\n", '/'));
	}
	if (s->len)
		g_string_truncate(s, s->len - 2);
	return g_string_free(s, FALSE);
}
static void is(const char *that)
{
	g_autofree char *b = become(), *what = g_strdup_printf("what's become of the notes is to be “%s”; it's", that);
	check(!strcmp(b, that), what, b);
}
/* Only NAME's text has changed, and has WORDS (NULL: any) in it now. */
static void only(const char *name, const char *words)
{
	g_autofree char *b = become(), *begins = g_strconcat(name, ": ", NULL);
	g_autofree char *what = g_strdup_printf("only %s's text is to have changed, with “%s” in it; what's become of the notes is", name, words ? words : "");
	check(g_str_has_prefix(b, begins) && !strstr(b, "; ") && (!words || strstr(b, words)), what, b);
}

static void search_for(const char *words)
{
	gtk_widget_grab_focus(w.search);
	letters(words);
}

/* As with the mouse, on NAME's row */
static void click(const char *name, guint button)
{
	GtkListBoxRow *row = row_of_note(id_of(name));
	check(row != NULL, "to be clicked in the list is", name);
	if (!row)
		return;
	GtkAllocation a;
	gtk_widget_get_allocation(GTK_WIDGET(row), &a);
	gboolean r = FALSE;
	GdkEvent *e = gdk_event_new(GDK_BUTTON_PRESS);
	e->button.window = g_object_ref(gtk_widget_get_window(w.notes));
	e->button.button = button;
	e->button.x = a.x + 5, e->button.y = a.y + a.height / 2;
	gdk_event_set_device(e, gdk_seat_get_pointer(gdk_display_get_default_seat(gdk_display_get_default())));
	g_signal_emit_by_name(w.notes, "button-press-event", e, &r);
	gdk_event_free(e);
	if (button == 1) {
		gtk_list_box_select_row(GTK_LIST_BOX(w.notes), row);
		gtk_widget_grab_focus(GTK_WIDGET(row));
	}
}

/* The same with the X server's mouse: then a click waits there until the program comes to it, as on a slow Mac. */
static void mouse(const char *does)
{
	g_autofree char *c = g_strdup_printf("xdotool %s", does);
	check(g_spawn_command_line_sync(c, NULL, NULL, NULL, NULL), "xdotool", "not there");
}
static void point_at(const char *name)
{
	GtkWidget *row = GTK_WIDGET(row_of_note(id_of(name))), *win = GTK_WIDGET(w.win);
	int x, y, ox, oy;
	gtk_widget_translate_coordinates(row, win, gtk_widget_get_allocated_width(row) / 2, gtk_widget_get_allocated_height(row) / 2, &x, &y);
	gdk_window_get_origin(gtk_widget_get_window(win), &ox, &oy);
	g_autofree char *c = g_strdup_printf("mousemove %d %d", ox + x, oy + y);
	mouse(c);
	wait_ms(300);
}
static void choose(const char *label)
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

/* The next question or file dialog: what it says, then how it's answered, after it has stood there for a while. */
static struct { char *says; int answer; const char *file; gint64 since; } q;
static gboolean look(gpointer u)
{
	(void)u;
	g_autoptr(GList) tops = gtk_window_list_toplevels();
	for (GList *l = tops; l; l = l->next) {
		gboolean file = GTK_IS_FILE_CHOOSER_DIALOG(l->data);
		if (!(file || GTK_IS_MESSAGE_DIALOG(l->data)) || !gtk_widget_get_mapped(l->data))
			continue;
		if (!q.since) {
			q.since = g_get_monotonic_time();
			if (!file)
				g_object_get(l->data, "text", &q.says, NULL);
			else if (gtk_file_chooser_get_action(l->data) == GTK_FILE_CHOOSER_ACTION_SAVE)
				q.says = gtk_file_chooser_get_current_name(l->data);
			if (file && q.file)
				gtk_file_chooser_set_filename(l->data, q.file);
			else if (file)
				gtk_file_chooser_set_current_folder(l->data, files);
			return G_SOURCE_CONTINUE;
		}
		if (g_get_monotonic_time() < q.since + 600 * 1000)
			return G_SOURCE_CONTINUE;
		gtk_dialog_response(l->data, q.answer);
		return G_SOURCE_REMOVE;
	}
	return G_SOURCE_CONTINUE;
}
static void answer(int with, const char *file)
{
	g_free(q.says);
	memset(&q, 0, sizeof q);
	q.answer = with, q.file = file;
	g_timeout_add(20, look, NULL);
}
static void says(const char *name)
{
	g_autofree char *what = g_strdup_printf("the question is to name %s, says", name);
	check(q.says && strstr(q.says, name), what, q.says);
}

static gboolean run(gpointer u)
{
	(void)u;
	wait_ms(500);
	shows("Echo");
	gboolean later = g_str_has_suffix(which, ", after a pause");
	g_autofree char *c = g_strndup(which, strlen(which) - (later ? strlen(", after a pause") : 0));
#define CASE(n) else if (!strcmp(c, n))
#define PAUSE do { if (later) wait_ms(500); } while (0)
	if (0) {}
	/* Echo is shown; then “wharf” is searched for: Bravo wharf is the first that's found, and is shown. */
	CASE("Delete Note from the menu, and Put Back") {
		search_for("wharf");
		PAUSE;
		cmd_delete_note();
		wait_ms(400);
		is("Bravo wharf deleted"), shows("Delta wharf");
		cmd_recover(id_of("Bravo wharf"));
		wait_ms(300);
		is("");
	}
	CASE("Delete Note in the gallery") {
		set_view(TRUE, FALSE);
		wait_ms(300);
		search_for("wharf");
		PAUSE;
		cmd_delete_note();
		wait_ms(400);
		is("Bravo wharf deleted");
	}
	CASE("Delete Note, nothing found") {
		search_for("nobodyhasthis");
		PAUSE;
		cmd_delete_note(), cmd_pin(), cmd_checklist(), cmd_print(), cmd_mail();
		wait_ms(400);
		is(""), shows("none"), check(!printed && !sent, "printed or sent was", printed ? printed : sent);
	}
	CASE("from Recently Deleted") {         /* (Foxtrot is shown there; Delete Note would delete it for good) */
		w.folder = FOLDER_DELETED;
		fill_folders(), fill_notes(0);
		shows("Foxtrot");
		search_for("wharf");
		PAUSE;
		answer(GTK_RESPONSE_ACCEPT, NULL);
		cmd_delete_note();
		wait_ms(900);
		check(!q.says, "a question isn't needed; it says", q.says), is("Bravo wharf deleted");
	}
	CASE("Delete for good") {               /* (without a search: as it always was) */
		w.folder = FOLDER_DELETED;
		fill_folders(), fill_notes(0);
		answer(GTK_RESPONSE_CANCEL, NULL);
		cmd_delete_note();
		says("Foxtrot"), is("");
		answer(GTK_RESPONSE_ACCEPT, NULL);
		cmd_delete_note();
		says("Foxtrot"), is("Foxtrot gone for good");
	}
	CASE("Pin") {
		search_for("wharf");
		PAUSE;
		cmd_pin();
		wait_ms(400);
		is("Bravo wharf pinned");
	}
	CASE("Checklist") {
		search_for("wharf");
		PAUSE;
		cmd_checklist();
		wait_ms(400);
		only("Bravo wharf", NULL);
	}
	CASE("Heading, by key") {
		search_for("wharf");
		PAUSE;
		key(GDK_KEY_h, GDK_CONTROL_MASK | GDK_SHIFT_MASK);
		wait_ms(400);
		only("Bravo wharf", NULL);
	}
	CASE("a table") {
		search_for("wharf");
		PAUSE;
		cmd_table();
		wait_ms(400);
		only("Bravo wharf", NULL);
	}
	CASE("a picture") {
		search_for("wharf");
		PAUSE;
		g_autofree char *red = g_build_filename(files, "red.png", NULL);
		answer(GTK_RESPONSE_ACCEPT, red);
		cmd_picture();
		wait_ms(400);
		only("Bravo wharf", NULL);
	}
	CASE("Undo from the menu") {            /* (what was typed into Echo isn't undone out of sight) */
		gtk_widget_grab_focus(w.editor);
		letters("abc");
		wait_ms(300);
		search_for("wharf");
		PAUSE;
		cmd_undo();
		wait_ms(400);
		only("Echo", "abc");
	}
	CASE("Export as Text") {
		search_for("wharf");
		PAUSE;
		answer(GTK_RESPONSE_ACCEPT, NULL);
		cmd_export_text();
		wait_ms(400);
		says("Bravo wharf");
		g_autofree char *f = g_build_filename(files, "Bravo wharf.txt", NULL), *text = NULL;
		check(g_file_get_contents(f, &text, NULL, NULL) && strstr(text, "Bravo wharf") && !strstr(text, "Echo"), "in the file is", text);
	}
	CASE("Print") {
		search_for("wharf");
		PAUSE;
		key(GDK_KEY_p, GDK_CONTROL_MASK);
		check(!g_strcmp0(printed, "Bravo wharf"), "printed is to be Bravo wharf; it's", printed);
	}
	CASE("Send in a Message") {
		search_for("wharf");
		PAUSE;
		cmd_mail();
		check(sent && strstr(sent, "Bravo") && !strstr(sent, "Echo"), "sent is to be Bravo wharf; it's", sent);
	}
	CASE("Down, then typing") {     /* (Down goes from the search field into the note) */
		search_for("wharf");
		PAUSE;
		key(GDK_KEY_Down, 0);
		check(gtk_window_get_focus(w.win) == w.editor, "the keyboard", "isn't in the note");
		letters("abcd");
		wait_ms(400);
		letters("efgh");
		wait_ms(400);
		only("Bravo wharf", "abcdefgh");
	}
	CASE("Down, then a word deleted") {
		gtk_widget_grab_focus(w.editor);
		key(GDK_KEY_End, GDK_CONTROL_MASK);
		search_for("wharf");
		PAUSE;
		key(GDK_KEY_Down, 0), key(GDK_KEY_End, GDK_CONTROL_MASK), key(GDK_KEY_BackSpace, GDK_CONTROL_MASK);
		wait_ms(400);
		only("Bravo wharf", NULL);
	}
	CASE("Ctrl+Backspace in the search field") {    /* (deletes the word there, no note) */
		search_for("wharf");
		PAUSE;
		key(GDK_KEY_BackSpace, GDK_CONTROL_MASK);
		wait_ms(400);
		is(""), check(!searching(), "left in the search field is", gtk_entry_get_text(GTK_ENTRY(w.search)));
	}
	CASE("Escape") {
		search_for("wharf");
		PAUSE;
		key(GDK_KEY_Escape, 0);
		wait_ms(400);
		is(""), check(!searching() && gtk_list_box_get_row_at_index(GTK_LIST_BOX(w.notes), 4), "all five notes", "aren't listed again");
	}
	CASE("New") {
		search_for("wharf");
		PAUSE;
		key(GDK_KEY_n, GDK_CONTROL_MASK), letters("abcd");
		wait_ms(400);
		letters("efgh");
		wait_ms(400);
		only("new", "abcdefgh");
	}
	CASE("back into the note at once") {    /* Echo, that's shown and clicked: it's Echo that's typed into, though the search takes effect */
		search_for("wharf");
		gtk_widget_grab_focus(w.editor);
		letters("abcd");
		wait_ms(500);
		letters("efgh");
		wait_ms(400);
		only("Echo", "abcdefgh"), shows("Echo");
		check(gtk_list_box_get_row_at_index(GTK_LIST_BOX(w.notes), 1) && !gtk_list_box_get_row_at_index(GTK_LIST_BOX(w.notes), 2), "in the list", "aren't the two that are found");
		click("Delta wharf", 1);
		wait_ms(200);
		shows("Delta wharf"), only("Echo", "abcdefgh");
		gtk_widget_grab_focus(w.editor);
		letters("xy");
		wait_ms(200);
		g_autofree char *b = become();
		check(strstr(b, "Delta wharf: ") && strstr(b, "xy") > strstr(b, "Delta wharf: "), "xy is to be in Delta wharf; what's become of the notes is", b);
	}
	CASE("back into the note at once, nothing found") {
		search_for("nobodyhasthis");
		gtk_widget_grab_focus(w.editor);
		letters("abcd");
		wait_ms(500);
		letters("efgh");
		wait_ms(400);
		only("Echo", "abcdefgh"), shows("Echo");
	}
	CASE("back into a note opened from the gallery") {
		set_view(TRUE, TRUE);
		wait_ms(200);
		search_for("wharf");
		gtk_widget_grab_focus(w.editor);
		letters("abcd");
		wait_ms(500);
		letters("efgh");
		wait_ms(400);
		only("Echo", "abcdefgh"), shows("Echo");
	}
	CASE("a note clicked at once") {        /* Charlie, still in the list that's seen: it's the one that's meant */
		search_for("wharf");
		click("Charlie", 1);
		key(GDK_KEY_Delete, 0);
		wait_ms(500);
		is("Charlie deleted");
	}
	CASE("the note that's shown clicked at once") {
		search_for("wharf");
		click("Echo", 1);
		key(GDK_KEY_Delete, 0);
		wait_ms(500);
		is("Echo deleted");
	}
	CASE("a note clicked at once, deleted later") { /* (whichever is shown then) */
		search_for("wharf");
		click("Charlie", 1);
		wait_ms(500);
		g_autofree char *what = g_strconcat(shown(), " deleted", NULL);
		cmd_delete_note();
		wait_ms(400);
		is(what);
	}
	CASE("the right-click menu") {          /* (the search takes effect while it's open) */
		search_for("wharf");
		click("Charlie", 3);
		wait_ms(500);
		choose("Delete");
		wait_ms(400);
		is("Charlie deleted");
	}
	CASE("the right-click menu on the note that's shown") {
		search_for("wharf");
		click("Echo", 3);
		wait_ms(500);
		choose("Pin Note");
		wait_ms(400);
		is("Echo pinned");
	}
	/* A click that comes while the list is made again is meant for what was under the mouse in the old one. */
	CASE("a click just as the search takes effect") {
		point_at("Delta wharf");
		gtk_entry_set_text(GTK_ENTRY(w.search), "wharf");
		search_run();
		mouse("click 1");
		wait_ms(500);
		shows("Delta wharf");
		key(GDK_KEY_Delete, 0);
		wait_ms(400);
		is("Delta wharf deleted");
	}
	CASE("...on one that isn't found") {
		point_at("Charlie");
		gtk_entry_set_text(GTK_ENTRY(w.search), "wharf");
		search_run();
		mouse("click 1");
		wait_ms(500);
		shows("Charlie");
		check(!gtk_list_box_get_selected_row(GTK_LIST_BOX(w.notes)), "it isn't in the list; chosen there is", "another");
	}
	CASE("...the button down before, and up after") {
		point_at("Delta wharf");
		mouse("mousedown 1");
		wait_ms(50);
		gtk_entry_set_text(GTK_ENTRY(w.search), "wharf");
		search_run();
		mouse("mouseup 1");
		wait_ms(500);
		shows("Delta wharf");
	}
	CASE("...the right-click menu") {
		point_at("Charlie");
		gtk_entry_set_text(GTK_ENTRY(w.search), "wharf");
		search_run();
		mouse("click 3");
		wait_ms(500);
		choose("Pin Note");
		wait_ms(400);
		is("Charlie pinned");
	}
	CASE("a click just as a note is pinned") {      /* (Echo goes to the top, and the others down) */
		point_at("Delta wharf");
		cmd_pin();
		mouse("click 1");
		wait_ms(500);
		shows("Delta wharf"), is("Echo pinned");
	}
	CASE("a click just as a search that found nothing is cleared") {        /* (the list wasn't to be seen, so it's nobody's) */
		point_at("Charlie");
		gtk_entry_set_text(GTK_ENTRY(w.search), "nowhere");
		search_run();
		wait_ms(500);
		check(!gtk_widget_get_mapped(w.notes), "with nothing found the list", "is still there");
		gtk_entry_set_text(GTK_ENTRY(w.search), "");
		search_run();
		mouse("click 1");
		wait_ms(500);
		check(strcmp(shown(), "Charlie") != 0, "the note shown isn't to be the one that was there before the search; it's", shown());
		is("");
	}
	CASE("a click just as another folder is chosen") {      /* (there's nothing of the old one in its list) */
		point_at("Alpha");
		w.folder = FOLDER_DELETED;
		list_notes(0, FALSE);
		mouse("click 1");
		wait_ms(500);
		shows("Foxtrot"), is("");
	}
	else
		check(FALSE, "there's no such case", which);
	if (w.win)
		gtk_widget_destroy(GTK_WIDGET(w.win));
	g_application_quit(G_APPLICATION(notes_app));
	return G_SOURCE_REMOVE;
}

static void activate(GApplication *a, gpointer u)
{
	(void)a; (void)u;
	g_autoptr(GError) e = NULL;
	if (!store_open(&e))
		g_error("no store: %s", e->message);
	for (guint i = 0; i < G_N_ELEMENTS(names); i++) {
		g_autofree char *body = g_strconcat(names[i], "\nline", NULL);
		g_autoptr(GPtrArray) none = g_ptr_array_new();
		ids[i] = store_note_new(FOLDER_NOTES);
		if (!store_note_save(ids[i], body, body, names[i], "line", none, &e))
			g_error("no note: %s", e->message);
		bodies[i] = store_note_body(ids[i]);
	}
	store_note_trash(ids[5]);
	store_close();
	/* by title, with Echo shown */
	g_autofree char *ini = settings_path(), *dir = g_path_get_dirname(ini), *set = g_strdup_printf("[Notes]\nsort=2\nfolder=%d\nnote=%d\n", (int)FOLDER_NOTES, (int)ids[4]);
	g_mkdir_with_parents(dir, 0700);
	g_file_set_contents(ini, set, -1, NULL);
	notes_startup();
	notes_activate();
	g_idle_add(run, NULL);
}

int main(int argc, char **argv)
{
	if (argc != 3)
		return 2;
	files = argv[1], which = argv[2];
	notes_app = gtk_application_new("org.g4linux.NotesTest", G_APPLICATION_NON_UNIQUE);
	g_signal_connect(notes_app, "activate", G_CALLBACK(activate), NULL);
	g_application_run(G_APPLICATION(notes_app), 0, NULL);
	notes_shutdown();
	return wrong ? 1 : 0;
}
