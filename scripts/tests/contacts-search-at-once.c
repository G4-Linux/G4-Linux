// SPDX-License-Identifier: GPL-2.0-or-later
// Contacts, with something done at once after a search's last letter: before the search field has told of it, which is 150 ms later. Real key
// events go to the window one after another, with nothing in between, so it doesn't depend on how busy the computer is. Who's written to, deleted,
// printed or exported is read from the cards' files and from what the questions say. One case for each run. By contacts-search-at-once.sh.
#include "window.c"
#include <glib/gstdio.h>

GtkApplication *app;
static const char *cards, *home, *which;        /* the folder with the cards, one for files, and the case */
static int wrong;

static void check(gboolean good, const char *what, const char *got)
{
	if (!good) {
		wrong++;
		g_print("     %s: %s\n", what, got ? got : "nobody");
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

/* The cards whose file has these words, as "p033 p050 " */
static char *who(const char *words)
{
	GString *s = g_string_new("");
	for (int i = 1; i <= 60; i++) {
		g_autofree char *f = g_strdup_printf("%s/p%03d.vcf", cards, i), *text = NULL;
		if (g_file_get_contents(f, &text, NULL, NULL) && strstr(text, words))
			g_string_append_printf(s, "p%03d ", i);
	}
	GDir *d = g_dir_open(cards, 0, NULL);
	for (const char *n; (n = g_dir_read_name(d)); ) {
		g_autofree char *f = g_build_filename(cards, n, NULL), *text = NULL;
		if (n[0] != 'p' && g_str_has_suffix(n, ".vcf") && g_file_get_contents(f, &text, NULL, NULL) && strstr(text, words))
			g_string_append(s, "new ");
	}
	g_dir_close(d);
	return g_string_free(s, FALSE);
}

static void written(const char *words, const char *to)
{
	g_autofree char *w = who(words), *what = g_strdup_printf("“%s” belongs to %s, is at", words, to);
	check(!strcmp(w, to), what, *w ? w : NULL);
}

static int files(void)
{
	int n = 0;
	GDir *d = g_dir_open(cards, 0, NULL);
	for (const char *f; (f = g_dir_read_name(d)); )
		n += g_str_has_suffix(f, ".vcf");
	g_dir_close(d);
	return n;
}

static GtkListBoxRow *row_of(const char *uid)
{
	GtkListBoxRow *r;
	for (int i = 0; (r = gtk_list_box_get_row_at_index(GTK_LIST_BOX(people), i)); i++) {
		Contact *c = g_object_get_data(G_OBJECT(r), "contact");
		if (c && !strcmp(c->uid, uid))
			return r;
	}
	return NULL;
}

static const char *shown(void) { return card_contact() ? card_contact()->uid : NULL; }

static void shows(const char *uid)
{
	GtkListBoxRow *r = gtk_list_box_get_selected_row(GTK_LIST_BOX(people));
	Contact *c = r ? g_object_get_data(G_OBJECT(r), "contact") : NULL;
	g_autofree char *a = g_strdup_printf("the card is to show %s, shows", uid), *b = g_strdup_printf("%s is to be chosen in the list, it is", uid);
	check(!g_strcmp0(shown(), uid), a, shown());
	check(c && !strcmp(c->uid, uid), b, c ? c->uid : NULL);
}

static GtkWidget *found;
static void find(GtkWidget *w, gpointer what)
{
	const char *p = what;
	if (found)
		return;
	g_autofree char *tip = gtk_widget_get_tooltip_text(w);
	if ((GTK_IS_ENTRY(w) && !g_strcmp0(gtk_entry_get_placeholder_text(GTK_ENTRY(w)), p) && w != search) ||
	    (GTK_IS_LABEL(w) && gtk_label_get_use_markup(GTK_LABEL(w)) && strstr(gtk_label_get_label(GTK_LABEL(w)), "mailto:") && strstr(gtk_label_get_label(GTK_LABEL(w)), p)) ||
	    (GTK_IS_BUTTON(w) && !g_strcmp0(gtk_button_get_label(GTK_BUTTON(w)), p)) || (tip && !strcmp(tip, p)) ||
	    (!strcmp(p, "picture") && GTK_IS_EVENT_BOX(w) && GTK_IS_DRAWING_AREA(gtk_bin_get_child(GTK_BIN(w)))))
		found = w;
	else if (GTK_IS_CONTAINER(w))
		gtk_container_forall(GTK_CONTAINER(w), find, what);
}
static GtkWidget *part(const char *what)
{
	found = NULL;
	find(main_window, (gpointer)what);
	if (!found)
		g_print("     there's no “%s”\n", what), wrong++;
	return found;
}
/* As with the mouse: a button gets the keyboard, too. */
static void click(const char *what)
{
	GtkWidget *b = part(what);
	if (b) {
		gtk_widget_grab_focus(b);
		gtk_button_clicked(GTK_BUTTON(b));
	}
}
static gboolean press(GtkWidget *w, guint button)
{
	gboolean r = FALSE;
	GdkEvent *e = gdk_event_new(GDK_BUTTON_PRESS);
	e->button.window = g_object_ref(gtk_widget_get_window(w));
	e->button.button = button;
	gdk_event_set_device(e, gdk_seat_get_pointer(gdk_display_get_default_seat(gdk_display_get_default())));
	g_signal_emit_by_name(w, "button-press-event", e, &r);
	gdk_event_free(e);
	return r;
}

/* Whose card it was when printing began: the page is named after them. (The dialog takes longer to come than a search to take effect.) */
static char *printed;
void __real_card_print(GtkWindow *w);
void __wrap_card_print(GtkWindow *w);
void __wrap_card_print(GtkWindow *w)
{
	g_free(printed);
	printed = g_strdup(card_contact() ? card_contact()->display : NULL);
	__real_card_print(w);
}

/* The next question, file or print dialog: what it says, then how it's answered, after it has stood there for a while. */
static struct { char *says; int answer, after; const char *file; void (*meanwhile)(void); gint64 since; } q;
static gboolean look(gpointer u)
{
	(void)u;
	g_autoptr(GList) tops = gtk_window_list_toplevels();
	for (GList *l = tops; l; l = l->next) {
		gboolean print = !strcmp(G_OBJECT_TYPE_NAME(l->data), "GtkPrintUnixDialog"), files = GTK_IS_FILE_CHOOSER_DIALOG(l->data);
		if (!GTK_IS_DIALOG(l->data) || !gtk_widget_get_mapped(l->data) || !(print || files || GTK_IS_MESSAGE_DIALOG(l->data)))
			continue;
		if (!q.since) {
			q.since = g_get_monotonic_time();
			if (print) {
				q.says = g_strdup(printed);     /* (it says no name) */
			} else if (files) {
				if (gtk_file_chooser_get_action(l->data) == GTK_FILE_CHOOSER_ACTION_SAVE)
					q.says = gtk_file_chooser_get_current_name(l->data);
				if (q.file)
					gtk_file_chooser_set_filename(l->data, q.file);
				else
					gtk_file_chooser_set_current_folder(l->data, home);
			} else {
				g_object_get(l->data, "text", &q.says, NULL);
			}
			return G_SOURCE_CONTINUE;
		}
		if (g_get_monotonic_time() < q.since + q.after * 1000)
			return G_SOURCE_CONTINUE;
		if (q.meanwhile) {
			q.meanwhile();
			q.meanwhile = NULL;
			q.since = g_get_monotonic_time();
			return G_SOURCE_CONTINUE;
		}
		gtk_dialog_response(l->data, q.answer);
		return G_SOURCE_REMOVE;
	}
	return G_SOURCE_CONTINUE;
}
static void answer(int with, const char *file, void (*meanwhile)(void))
{
	g_free(q.says);
	memset(&q, 0, sizeof q);
	q.answer = with, q.after = 600, q.file = file, q.meanwhile = meanwhile;
	g_timeout_add(20, look, NULL);
}
static void says(const char *name)
{
	g_autofree char *w = g_strdup_printf("the question is to name %s, says", name);
	check(q.says && strstr(q.says, name), w, q.says ? q.says : "nothing");
}

/* p050's card is shown and everybody listed, however the last step left it. */
static void begin(void)
{
	gtk_entry_set_text(GTK_ENTRY(search), "");
	wait_ms(400);
	gtk_list_box_select_row(GTK_LIST_BOX(people), row_of("p050"));
	wait_ms(200);
	shows("p050");
}
static void search_for(const char *words)
{
	gtk_widget_grab_focus(search);
	letters(words);
}
static void deleted(const char *uid)
{
	g_autofree char *f = g_strdup_printf("%s/%s.vcf", cards, uid);
	check(!g_file_test(f, G_FILE_TEST_EXISTS), "still there", uid);
	check(files() == 59, "cards left, of 60 with one deleted", files() == 60 ? "60" : "other than 59");
}

static void its_card_goes(void)         /* (as when it's been deleted elsewhere, and a sync says so) */
{
	Contact *c = contact_find("p033");
	if (c)
		contact_delete(c, NULL);
	window_reload_books();
}
static void others_are_listed(void) { gtk_entry_set_text(GTK_ENTRY(search), "person01"); window_refresh(); }

static gboolean run(gpointer u)
{
	(void)u;
	wait_ms(500);
	begin();
#define CASE(n) else if (!strcmp(which, n))
	if (0) {}
	CASE("edit by key") {
		search_for("person033");
		key(GDK_KEY_l, GDK_CONTROL_MASK), key(GDK_KEY_End, 0), letters("abcdefgh"), key(GDK_KEY_l, GDK_CONTROL_MASK);
		wait_ms(600);
		written("Robinabcdefgh", "p033 "), shows("p033");
	}
	CASE("edit by key, done later") {       /* (the search takes effect in the middle of the letters) */
		search_for("person033");
		key(GDK_KEY_l, GDK_CONTROL_MASK), key(GDK_KEY_End, 0), letters("abcd");
		wait_ms(400);
		letters("efgh"), key(GDK_KEY_l, GDK_CONTROL_MASK);
		wait_ms(400);
		written("Robinabcdefgh", "p033 "), written("Robinabcd", "p033 "), shows("p033");
	}
	CASE("edit by its button") {
		search_for("person033");
		click("Edit");
		wait_ms(400);
		gtk_widget_grab_focus(part("First"));
		key(GDK_KEY_End, 0), letters("abcd"), click("Done");
		wait_ms(400);
		written("Robinabcd", "p033 "), shows("p033");
	}
	CASE("Return in the list") {
		search_for("person033");
		key(GDK_KEY_Down, 0), key(GDK_KEY_Return, 0), key(GDK_KEY_End, 0), letters("abcdefgh"), key(GDK_KEY_l, GDK_CONTROL_MASK);
		wait_ms(600);
		written("Robinabcdefgh", "p033 "), shows("p033");
	}
	CASE("the arrow keys") {
		char *slowly = NULL;
		for (int once = 0; once < 2; once++) {
			begin();
			search_for("person03");
			if (!once)
				wait_ms(400);
			key(GDK_KEY_Down, 0), key(GDK_KEY_Down, 0), key(GDK_KEY_Down, 0);
			wait_ms(600);
			if (!once)
				slowly = g_strdup(shown());
		}
		g_autofree char *w = g_strdup_printf("three times down goes to %s with a pause before it; at once, to", slowly);
		check(slowly && strcmp(slowly, "p050") && !g_strcmp0(shown(), slowly), w, shown());
	}
	CASE("Delete by key") {
		search_for("person033");
		answer(GTK_RESPONSE_ACCEPT, NULL, NULL);
		key(GDK_KEY_Down, 0), key(GDK_KEY_Delete, 0);
		wait_ms(400);
		says("Person033"), deleted("p033");
	}
	CASE("Delete from the menu") {
		search_for("person033");
		answer(GTK_RESPONSE_ACCEPT, NULL, NULL);
		a_delete(NULL, NULL, NULL);
		wait_ms(400);
		says("Person033"), deleted("p033");
	}
	CASE("Delete, then Cancel") {
		search_for("person033");
		answer(GTK_RESPONSE_CANCEL, NULL, NULL);
		a_delete(NULL, NULL, NULL);
		wait_ms(400);
		says("Person033"), check(files() == 60, "nobody was to be deleted; the cards left", "not 60"), shows("p033");
	}
	CASE("Delete, others listed meanwhile") {
		search_for("person033");
		wait_ms(400);
		answer(GTK_RESPONSE_ACCEPT, NULL, others_are_listed);
		a_delete(NULL, NULL, NULL);
		wait_ms(400);
		says("Person033"), deleted("p033");
	}
	CASE("Delete, that card gone meanwhile") {
		search_for("person033");
		wait_ms(400);
		answer(GTK_RESPONSE_ACCEPT, NULL, its_card_goes);
		a_delete(NULL, NULL, NULL);
		wait_ms(400);
		says("Person033"), deleted("p033");
	}
	CASE("Print") {
		search_for("person033");
		answer(GTK_RESPONSE_CANCEL, NULL, NULL);
		a_print(NULL, NULL, NULL);
		says("Person033");
		wait_ms(400);
		shows("p033");
	}
	CASE("export this card") {
		search_for("person033");
		answer(GTK_RESPONSE_ACCEPT, NULL, NULL);
		click("Export this card");
		wait_ms(400);
		says("Person033");
		g_autofree char *f = g_build_filename(home, "Robin Person033.vcf", NULL), *text = NULL;
		check(g_file_get_contents(f, &text, NULL, NULL) && strstr(text, "Person033") && !strstr(text, "Person050"), "the file", text ? "is another's" : "isn't there");
	}
	CASE("export all, from the menu") {
		search_for("person033");
		answer(GTK_RESPONSE_ACCEPT, NULL, NULL);
		a_export(NULL, NULL, NULL);
		wait_ms(400);
		g_autofree char *f = g_build_filename(home, "Contacts.vcf", NULL), *text = NULL;
		check(g_file_get_contents(f, &text, NULL, NULL) && strstr(text, "Person033") && !strstr(text, "Person050"), "the file", text ? "has others" : "isn't there");
	}
	CASE("Open in Maps") {          /* (it opens the address it stands under) */
		search_for("person033");
		click("Open in Maps");
		wait_ms(600);
		g_autofree char *f = g_build_filename(home, "maps", NULL), *text = NULL;
		g_file_get_contents(f, &text, NULL, NULL);
		check(text && strstr(text, "50 Quay Street"), "the address clicked was 50 Quay Street, Maps gets", text);
	}
	CASE("a mail address") {        /* (the one that's clicked) */
		search_for("person033");
		GtkWidget *l = part("p050@example.org");
		gboolean done = FALSE;
		if (l)
			g_signal_emit_by_name(l, "activate-link", "mailto:p050@example.org", &done);
		wait_ms(900);
		g_autofree char *f = g_build_filename(home, "mail", NULL), *text = NULL;
		g_file_get_contents(f, &text, NULL, NULL);
		check(text && strstr(text, "mailto:p050@example.org"), "the address clicked was p050's, Mail gets", text);
		shows("p033");
	}
	CASE("copy") {                  /* (what's marked in the search field, not somebody's) */
		search_for("person033");
		key(GDK_KEY_a, GDK_CONTROL_MASK), key(GDK_KEY_c, GDK_CONTROL_MASK);
		g_autofree char *t = gtk_clipboard_wait_for_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD));
		check(!g_strcmp0(t, "person033"), "“person033” was marked, copied is", t);
		wait_ms(400);
		shows("p033");
	}
	CASE("New") {
		search_for("person033");
		key(GDK_KEY_n, GDK_CONTROL_MASK), letters("abcd");
		wait_ms(400);
		letters("efgh"), key(GDK_KEY_l, GDK_CONTROL_MASK);
		wait_ms(400);
		written("abcdefgh", "new "), written("abcd", "new "), check(files() == 61, "cards", "not 61");
	}
	CASE("New, after a search") {
		search_for("person033");
		wait_ms(400);
		key(GDK_KEY_n, GDK_CONTROL_MASK), letters("abcd");
		wait_ms(400);
		letters("efgh"), key(GDK_KEY_l, GDK_CONTROL_MASK);
		wait_ms(400);
		written("abcdefgh", "new "), written("abcd", "new "), check(files() == 61, "cards", "not 61");
	}
	CASE("a picture") {             /* p050 is changed, a search typed, then the picture clicked: it's p050's, whatever is found meanwhile */
		key(GDK_KEY_l, GDK_CONTROL_MASK), key(GDK_KEY_End, 0), letters("abcd");
		search_for("person033");
		GtkWidget *p = part("picture");
		press(p, 1);
		GList *menus = gtk_menu_get_for_attach_widget(p);
		GtkWidget *menu = menus ? g_object_ref(menus->data) : NULL;
		wait_ms(500);
		g_autofree char *red = g_build_filename(home, "red.png", NULL);
		g_autoptr(GList) items = menu ? gtk_container_get_children(GTK_CONTAINER(menu)) : NULL;
		check(items != NULL, "the picture's menu", "isn't there");
		if (items) {
			answer(GTK_RESPONSE_ACCEPT, red, NULL);
			gtk_menu_item_activate(items->data);
		}
		wait_ms(400);
		if (card_editing())
			click("Done");
		wait_ms(400);
		written("PHOTO", "p033 p050 "), written("Robinabcd", "p050 ");
		g_autofree char *f = g_strconcat(cards, "/p033.vcf", NULL), *text = NULL;
		check(g_file_get_contents(f, &text, NULL, NULL) && strstr(text, "PHOTO;ENCODING=b;TYPE=PNG:iVBOR"), "p033's own picture", "isn't as it was");
	}
	CASE("a search while a card is changed") {
		key(GDK_KEY_l, GDK_CONTROL_MASK), key(GDK_KEY_End, 0), letters("abcd");
		search_for("person033");
		wait_ms(500);
		written("Robinabcd", "p050 "), shows("p033");
		key(GDK_KEY_l, GDK_CONTROL_MASK), key(GDK_KEY_End, 0), letters("efgh"), key(GDK_KEY_l, GDK_CONTROL_MASK);
		wait_ms(400);
		written("Robinefgh", "p033 ");
	}
	CASE("a search while a card is changed, edit at once") {
		key(GDK_KEY_l, GDK_CONTROL_MASK), key(GDK_KEY_End, 0), letters("abcd");
		search_for("person033");
		key(GDK_KEY_l, GDK_CONTROL_MASK), key(GDK_KEY_End, 0), letters("efgh"), key(GDK_KEY_l, GDK_CONTROL_MASK);
		wait_ms(600);
		written("Robinabcd", "p050 "), written("Robinefgh", "p033 ");
	}
	CASE("back into the card at once") {
		key(GDK_KEY_l, GDK_CONTROL_MASK), key(GDK_KEY_End, 0), letters("abcd");
		search_for("person033");
		gtk_entry_grab_focus_without_selecting(GTK_ENTRY(part("First")));
		key(GDK_KEY_End, 0), letters("ef");
		wait_ms(500);
		letters("gh"), key(GDK_KEY_l, GDK_CONTROL_MASK);
		wait_ms(400);
		written("Robinabcdefgh", "p050 "), written("Robinabcdef", "p050 "), shows("p033");
	}
	CASE("back into the card, nobody found") {
		key(GDK_KEY_l, GDK_CONTROL_MASK), key(GDK_KEY_End, 0), letters("abcd");
		search_for("nobodyhasthis");
		gtk_entry_grab_focus_without_selecting(GTK_ENTRY(part("First")));
		key(GDK_KEY_End, 0), letters("ef");
		wait_ms(500);
		letters("gh"), key(GDK_KEY_l, GDK_CONTROL_MASK);
		wait_ms(400);
		written("Robinabcdefgh", "p050 "), check(!shown(), "nobody is found, the card shows", shown());
	}
	CASE("somebody clicked at once") {      /* p048, still in the list that's seen: it's them who's meant */
		search_for("person033");
		GtkListBoxRow *r = row_of("p048");
		GtkWidget *in = gtk_bin_get_child(GTK_BIN(r));
		if (GTK_IS_EVENT_BOX(in))
			press(in, 1);
		gtk_list_box_select_row(GTK_LIST_BOX(people), r);
		gtk_widget_grab_focus(GTK_WIDGET(r));
		key(GDK_KEY_l, GDK_CONTROL_MASK), key(GDK_KEY_End, 0), letters("abcd");
		wait_ms(400);
		letters("efgh"), key(GDK_KEY_l, GDK_CONTROL_MASK);
		wait_ms(400);
		written("Robinabcdefgh", "p048 "), written("Robinabcd", "p048 ");
	}
	CASE("a card shown from elsewhere") {   /* (Undo does it, too, and other programs) */
		search_for("person033");
		wait_ms(400);
		window_show(contact_find("p021"));
		wait_ms(400);
		shows("p021");
	}
	CASE("a card shown from elsewhere at once") {
		search_for("person033");
		window_show(contact_find("p021"));
		wait_ms(400);
		shows("p021");
	}
	CASE("Undo a deletion, after a search") {
		search_for("person033");
		wait_ms(400);
		answer(GTK_RESPONSE_ACCEPT, NULL, NULL);
		a_delete(NULL, NULL, NULL);
		deleted("p033");
		undo(FALSE);
		wait_ms(400);
		check(files() == 60, "cards after Undo", "not 60"), shows("p033");
	}
	else
		check(FALSE, "there's no such case", which);
	if (main_window)
		gtk_widget_destroy(main_window);
	wait_ms(100);
	g_application_quit(G_APPLICATION(app));
	return G_SOURCE_REMOVE;
}

static void activate(GApplication *a, gpointer u)
{
	(void)a; (void)u;
	prefs_load();
	store_init();
	store_load();
	store_undo_start();
	window_new();
	g_idle_add(run, NULL);
}

int main(int argc, char **argv)
{
	if (argc != 4)
		return 2;
	cards = argv[1], home = argv[2], which = argv[3];
	app = gtk_application_new(CONTACTS_APP_ID, G_APPLICATION_NON_UNIQUE);
	g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
	g_application_run(G_APPLICATION(app), 0, NULL);
	return wrong ? 1 : 0;
}
