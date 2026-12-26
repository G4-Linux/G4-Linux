// SPDX-License-Identifier: GPL-2.0-or-later
// Passwords, with something done at once after a search's last letter: before the search field has told of it, which is 150 ms later. Real key and mouse
// events go to the window one after another, with nothing in between, so it doesn't depend on how busy the computer is. What a question names is read
// from the question. The whole program runs (its main() is passwords_main here), with the real keychain. One case for each run.
// By passwords-search-at-once.sh.
#include "main.c"

static const char *which;
static int wrong, answer = GTK_RESPONSE_CANCEL;
static char *asked;              /* the questions asked, one after another */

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

/* Each question is read, and answered after a while (as somebody who reads it would). */
static gboolean on_question(gpointer u)
{
	(void)u;
	static GtkWidget *seen;
	static int turns;
	g_autoptr(GList) tops = gtk_window_list_toplevels();
	GtkWidget *d = NULL;
	for (GList *l = tops; l; l = l->next)
		if (GTK_IS_DIALOG(l->data) && gtk_widget_get_visible(l->data))
			d = l->data;
	if (!d || d != seen) {
		seen = d;
		turns = 0;
	}
	if (!d || ++turns < 12)
		return G_SOURCE_CONTINUE;
	g_autofree char *a = NULL, *b = NULL, *was = asked;
	if (GTK_IS_MESSAGE_DIALOG(d))
		g_object_get(d, "text", &a, "secondary-text", &b, NULL);
	asked = g_strdup_printf("%s%s %s; ", was ? was : "", a ? a : gtk_window_get_title(GTK_WINDOW(d)), b ? b : "");
	seen = NULL;
	gtk_dialog_response(GTK_DIALOG(d), answer);
	return G_SOURCE_CONTINUE;
}

static void key(guint k, GdkModifierType m)
{
	GdkKeymapKey *codes = NULL;
	int n = 0;
	gdk_keymap_get_entries_for_keyval(gdk_keymap_get_for_display(gdk_display_get_default()), k, &codes, &n);
	for (int up = 0; up < 2 && p.win; up++) {
		GdkEvent *e = gdk_event_new(up ? GDK_KEY_RELEASE : GDK_KEY_PRESS);
		e->key.window = g_object_ref(gtk_widget_get_window(p.win));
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

static GtkTreePath *row_of(const char *name)
{
	GtkTreeIter it;
	for (gboolean ok = gtk_tree_model_get_iter_first(p.sorted, &it); ok; ok = gtk_tree_model_iter_next(p.sorted, &it)) {
		g_autofree char *n = NULL;
		gtk_tree_model_get(p.sorted, &it, C_NAME, &n, -1);
		if (!strcmp(n, name))
			return gtk_tree_model_get_path(p.sorted, &it);
	}
	return NULL;
}

static char *chosen(void)
{
	GtkTreeIter it;
	char *n = NULL;
	if (selected(&it))
		gtk_tree_model_get(p.sorted, &it, C_NAME, &n, -1);
	return n;
}

static void choose(const char *name)
{
	g_autoptr(GtkTreePath) at = row_of(name);
	check(at != NULL, "to begin with it's to be in the list, it isn't", name);
	if (!at)
		return;
	gtk_tree_view_set_cursor(GTK_TREE_VIEW(p.view), at, NULL, FALSE);
	gtk_widget_grab_focus(p.view);
	wait_ms(200);
}

/* The mouse on NAME's row: once, or (TWICE) as the second click of two. */
static void press(const char *name, gboolean twice)
{
	static int x, y;                /* (a second click is where the first was) */
	if (!twice) {
		GdkRectangle r = {0, 0, 0, 0};
		g_autoptr(GtkTreePath) at = row_of(name);
		gtk_tree_view_get_cell_area(GTK_TREE_VIEW(p.view), at, gtk_tree_view_get_column(GTK_TREE_VIEW(p.view), 0), &r);
		x = r.x + 40, y = r.y + r.height / 2;
	}
	static const GdkEventType once[] = {GDK_BUTTON_PRESS, GDK_BUTTON_RELEASE}, two[] = {GDK_BUTTON_PRESS, GDK_2BUTTON_PRESS, GDK_BUTTON_RELEASE};
	for (int i = 0; i < (twice ? 3 : 2); i++) {
		GdkEvent *e = gdk_event_new(twice ? two[i] : once[i]);
		e->button.window = g_object_ref(gtk_tree_view_get_bin_window(GTK_TREE_VIEW(p.view)));
		e->button.x = x;
		e->button.y = y;
		e->button.button = 1;
		gdk_event_set_device(e, gdk_seat_get_pointer(gdk_display_get_default_seat(gdk_display_get_default())));
		gtk_main_do_event(e);
		gdk_event_free(e);
	}
}

static void search_for(const char *w)
{
	gtk_widget_grab_focus(p.search);
	gtk_editable_set_position(GTK_EDITABLE(p.search), -1);
	letters(w);
}

/* The usual beginning. */
static void alpha_then_wharf(void)
{
	choose("Alpha");
	search_for("wharf");
}

static void menu_bar(const char *action) { g_action_group_activate_action(G_ACTION_GROUP(p.app), action, NULL); }

/* What's kept, in the order of its names. */
static void is_kept(const char *want)
{
	KcItem *items = NULL;
	size_t n = 0;
	kc_list(NULL, &items, &n);
	GPtrArray *a = g_ptr_array_new_with_free_func(g_free);
	for (size_t i = 0; i < n; i++)
		g_ptr_array_add(a, g_strdup(g_str_has_prefix(items[i].service, "https://") ? items[i].service + 8 : items[i].service));
	kc_items_free(items, n);
	g_ptr_array_sort_values(a, (GCompareFunc)strcmp);
	g_ptr_array_add(a, NULL);
	g_autofree char *is = g_strjoinv(" ", (char **)a->pdata), *what = g_strdup_printf("“%s” are to be kept, not", want);
	check(!strcmp(is, want), what, is);
	g_ptr_array_unref(a);
}
#define ALL "Alpha Bravo-wharf Charlie Delta-wharfs"

static void is_chosen(const char *want)
{
	g_autofree char *is = chosen(), *what = g_strdup_printf("%s is to be chosen, not", want ? want : "none");
	check(!g_strcmp0(is, want), what, is);
	const char *shown = gtk_label_get_text(GTK_LABEL(p.d_name));
	check(!strcmp(shown, want ? want : ""), "at the top is shown", shown);
}

static void are_listed(int n)
{
	int is = gtk_tree_model_iter_n_children(p.sorted, NULL);
	g_autofree char *got = g_strdup_printf("%d", is), *what = g_strdup_printf("%d are to be listed, not", n);
	check(is == n, what, got);
}

static void nothing_asked(void)
{
	wait_ms(1200);
	check(!asked, "nothing is to be asked, but it's asked", asked);
	is_kept(ALL);
	is_chosen(NULL);
	are_listed(2);
}

static void asked_about(const char *name)
{
	wait_ms(1200);
	g_autofree char *what = g_strdup_printf("one question is to be asked, about %s, not", name), *q = g_strdup_printf("“%s”", name);
	check(asked && strstr(asked, q) && !strstr(strstr(asked, q) + 1, "“"), what, asked);
}

static gboolean start(gpointer u)
{
	(void)u;
	if (!p.win || !p.sorted || !gtk_tree_model_iter_n_children(p.sorted, NULL))
		return G_SOURCE_CONTINUE;
	g_timeout_add(50, on_question, NULL);
	wait_ms(400);
#define CASE(name) if (!strcmp(which, name))
	CASE("Delete in the menu") {
		answer = GTK_RESPONSE_OK;
		alpha_then_wharf();
		menu_bar("delete");
		nothing_asked();
	}
	CASE("The toolbar's Delete") {
		answer = GTK_RESPONSE_OK;
		alpha_then_wharf();
		gtk_button_clicked(GTK_BUTTON(p.d_delete));
		nothing_asked();
	}
	CASE("Copy Password by its keys") {
		alpha_then_wharf();
		key(GDK_KEY_C, GDK_CONTROL_MASK | GDK_SHIFT_MASK);
		nothing_asked();
	}
	CASE("Copy User Name") {
		gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), "before", -1);
		alpha_then_wharf();
		menu_bar("copy-account");
		g_autofree char *is = gtk_clipboard_wait_for_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD));
		check(!g_strcmp0(is, "before"), "the clipboard is to stay as it was, it has", is);
		nothing_asked();
	}
	CASE("Change by its keys") {
		alpha_then_wharf();
		key(GDK_KEY_e, GDK_CONTROL_MASK);
		nothing_asked();
	}
	CASE("Show password") {
		alpha_then_wharf();
		gtk_button_clicked(GTK_BUTTON(p.d_show));
		nothing_asked();
		check(!gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(p.d_show)), "Show password stays ticked", "");
	}
	CASE("Into the list, and Return") {
		alpha_then_wharf();
		gtk_widget_grab_focus(p.view);
		key(GDK_KEY_Return, 0);
		nothing_asked();
	}
	CASE("One that's found stays chosen, and is deleted") {
		answer = GTK_RESPONSE_OK;
		choose("Bravo-wharf");
		search_for("wharf");
		menu_bar("delete");
		asked_about("Bravo-wharf");
		is_kept("Alpha Charlie Delta-wharfs");
		are_listed(1);
	}
	CASE("One more letter, and what was chosen goes") {
		answer = GTK_RESPONSE_OK;
		search_for("wharf");
		wait_ms(900);
		choose("Bravo-wharf");
		search_for("s");
		menu_bar("delete");
		wait_ms(1200);
		check(!asked, "nothing is to be asked, but it's asked", asked);
		is_kept(ALL);
		is_chosen(NULL);
		are_listed(1);
	}
	CASE("One more letter, a pause: nobody chose the next one") {
		answer = GTK_RESPONSE_OK;
		search_for("wharf");
		wait_ms(900);
		choose("Bravo-wharf");
		search_for("s");
		wait_ms(900);
		is_chosen(NULL);
		menu_bar("delete");
		wait_ms(1200);
		is_kept(ALL);
	}
	CASE("Another category: nobody chose what's there") {
		choose("Alpha");
		gtk_list_box_select_row(GTK_LIST_BOX(p.side), gtk_list_box_get_row_at_index(GTK_LIST_BOX(p.side), 1));
		wait_ms(300);
		is_chosen(NULL);
		are_listed(1);
	}
	CASE("Clicked after the last letter") {
		answer = GTK_RESPONSE_OK;
		choose("Charlie");
		search_for("wharf");
		press("Alpha", FALSE);
		menu_bar("delete");
		asked_about("Alpha");
		wait_ms(900);
		is_kept("Bravo-wharf Charlie Delta-wharfs");
		are_listed(2);
	}
	CASE("A double click") {
		choose("Charlie");
		search_for("wharf");
		press("Alpha", FALSE);
		wait_ms(250);
		press("Alpha", TRUE);
		asked_about("Alpha");
		wait_ms(900);
		are_listed(2);
	}
	CASE("The window closed with a search waiting") {
		g_application_hold(G_APPLICATION(p.app));
		choose("Charlie");
		search_for("wharf");
		press("Alpha", FALSE);
		wait_ms(250);
		gtk_widget_destroy(p.win);
		wait_ms(900);
	}
	CASE("A pause: the same as before") {
		answer = GTK_RESPONSE_OK;
		alpha_then_wharf();
		wait_ms(900);
		menu_bar("delete");
		nothing_asked();
		choose("Delta-wharfs");
		menu_bar("delete");
		asked_about("Delta-wharfs");
		is_kept("Alpha Bravo-wharf Charlie");
	}
	fflush(stdout);
	_exit(wrong ? 1 : 0);
}

#undef main
int main(int argc, char **argv)
{
	if (argc != 2)
		return 2;
	which = argv[1];
	g_timeout_add(50, start, NULL);
	char *args[] = {"g4-passwords", NULL};
	return passwords_main(1, args);
}
