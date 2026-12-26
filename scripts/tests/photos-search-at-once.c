// SPDX-License-Identifier: GPL-2.0-or-later
// Photos, with something done at once after a search's last letter: before the search field has told of it, which is 150 ms later. Real key and mouse
// events go to the window one after another, with nothing in between, so it doesn't depend on how busy the computer is. What was done to which photo is
// read from the disk and Photos' own library. The whole program runs (its main() is photos_main here), with stand-ins for Mail and Pictures. One case
// for each run. By photos-search-at-once.sh, which builds it twice: with GRID it's the program's grid, and where in it a photo is.
#ifdef GRID
#include "grid.c"
GtkWidget *grid_area_for_test(Grid *g);
gboolean grid_place_for_test(Grid *g, const Photo *p, int *x, int *y);

GtkWidget *grid_area_for_test(Grid *g) { return g->area; }

gboolean grid_place_for_test(Grid *g, const Photo *p, int *x, int *y)
{
	for (guint k = 0; p && k < g->items->len; k++) {
		Item *it = &g_array_index(g->items, Item, k);
		if (it->kind == I_TILE && P(g, it->photo) == p) {
			*x = it->x + it->w / 2;
			*y = it->y + it->h / 2 - (int)gtk_adjustment_get_value(g->adj);
			return TRUE;
		}
	}
	return FALSE;
}
#else
#include "g4print.h"
static GPtrArray *printed;
static void test_print(GtkWindow *parent, const char *name, GPtrArray *files)
{
	(void)parent; (void)name;
	printed = g_ptr_array_new();
	for (guint i = 0; i < files->len; i++)
		g_ptr_array_add(printed, g_strdup(files->pdata[i]));
}
#define g4_print_pictures test_print
#include "window.c"

int photos_main(int argc, char **argv);
GtkWidget *grid_area_for_test(Grid *g);
gboolean grid_place_for_test(Grid *g, const Photo *p, int *x, int *y);
static const char *which;
static int wrong, answer = GTK_RESPONSE_CANCEL, slow = 4;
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
	if (!d || ++turns < slow)
		return G_SOURCE_CONTINUE;
	g_autofree char *a = NULL, *was = asked;
	if (GTK_IS_MESSAGE_DIALOG(d))
		g_object_get(d, "text", &a, NULL);
	asked = g_strdup_printf("%s%s; ", was ? was : "", a ? a : gtk_window_get_title(GTK_WINDOW(d)));
	seen = NULL;
	gtk_dialog_response(GTK_DIALOG(d), answer);
	return G_SOURCE_CONTINUE;
}

static void key(guint k, GdkModifierType m)
{
	GdkKeymapKey *codes = NULL;
	int n = 0;
	gdk_keymap_get_entries_for_keyval(gdk_keymap_get_for_display(gdk_display_get_default()), k, &codes, &n);
	for (int up = 0; up < 2; up++) {
		GdkEvent *e = gdk_event_new(up ? GDK_KEY_RELEASE : GDK_KEY_PRESS);
		e->key.window = g_object_ref(gtk_widget_get_window(main_window));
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

static Photo *photo(const char *name)
{
	for (guint i = 0; shown && i < shown->len; i++)
		if (g_str_has_prefix(photo_name(shown->pdata[i]), name))
			return shown->pdata[i];
	return NULL;
}

static gboolean in_view(const char *page) { return !g_strcmp0(gtk_stack_get_visible_child_name(GTK_STACK(stack)), page); }

/* The mouse on the photo NAME: BUTTON, once or (TWICE) as the second click of two. */
static void press(const char *name, guint button, gboolean twice)
{
	static int x, y;                /* (a second click is where the first was) */
	GtkWidget *area = grid_area_for_test(grid);
	if (!twice && !grid_place_for_test(grid, photo(name), &x, &y)) {
		check(FALSE, "it's to be in the grid, it isn't", name);
		return;
	}
	static const GdkEventType once[] = {GDK_BUTTON_PRESS, GDK_BUTTON_RELEASE}, two[] = {GDK_BUTTON_PRESS, GDK_2BUTTON_PRESS, GDK_BUTTON_RELEASE};
	for (int i = 0; i < (twice ? 3 : 2); i++) {
		GdkEvent *e = gdk_event_new(twice ? two[i] : once[i]);
		e->button.window = g_object_ref(gtk_widget_get_window(area));
		e->button.x = x;
		e->button.y = y;
		e->button.button = button;
		gdk_event_set_device(e, gdk_seat_get_pointer(gdk_display_get_default_seat(gdk_display_get_default())));
		gtk_main_do_event(e);
		gdk_event_free(e);
	}
}

static void choose(const char *name)
{
	press(name, 1, FALSE);
	wait_ms(200);
	g_autoptr(GPtrArray) t = targets();
	check(t->len == 1 && t->pdata[0] == photo(name), "to begin with it's to be chosen, it isn't", name);
}

static void search_for(const char *w)
{
	gtk_widget_grab_focus(search);
	gtk_editable_set_position(GTK_EDITABLE(search), -1);
	letters(w);
}

/* The usual beginning. */
static void alpha_then_wharf(void)
{
	choose("alpha");
	search_for("wharf");
}

static void menu_bar(const char *what) { g_action_group_activate_action(G_ACTION_GROUP(app), "do", g_variant_new_string(what)); }

static void words_of(const char *what, const char *want, char *is)
{
	g_autofree char *w = g_strdup_printf("%s “%s”, is", what, want);
	check(!strcmp(is, want), w, is);
	g_free(is);
}

/* The photos in Pictures (FAV: with a heart), by the first word of their names */
static void library_is(gboolean fav, const char *want)
{
	g_autoptr(GPtrArray) a = db_library();
	GString *s = g_string_new("");
	static const char *const names[] = {"alpha", "bravo", "charlie", "delta"};
	for (int k = 0; k < 4; k++)
		for (guint i = 0; i < a->len; i++) {
			Photo *p = a->pdata[i];
			if (g_str_has_prefix(photo_name(p), names[k]) && (!fav || p->fav) && g_file_test(p->path, G_FILE_TEST_EXISTS))
				g_string_append_printf(s, "%s%s", s->len ? " " : "", names[k]);
		}
	words_of(fav ? "with a heart are to be" : "the library is to be", want, g_string_free(s, FALSE));
}
#define ALL "alpha bravo charlie delta"

static void grid_shows(guint n)
{
	g_autofree char *got = g_strdup_printf("%u", shown ? shown->len : 0), *what = g_strdup_printf("%u photos are to be shown, not", n);
	check(shown && shown->len == n && !in_view("viewer"), what, in_view("viewer") ? "one alone" : got);
}

static char *turned_at(void)
{
	GStatBuf st;
	g_autofree char *f = g_build_filename(library_root(), "alpha.jpg", NULL);
	return g_stat(f, &st) == 0 ? g_strdup_printf("%d %d", (int)st.st_mtime, (int)st.st_size) : g_strdup("gone");
}

static char *told(void)
{
	char *t = NULL;
	g_autofree char *f = g_build_filename(g_get_home_dir(), "told", NULL);
	g_file_get_contents(f, &t, NULL, NULL);
	return t;
}

static void nothing_done(void)
{
	wait_ms(1000);
	check(!asked, "nothing is to be asked, but it's asked", asked);
	library_is(FALSE, ALL);
	library_is(TRUE, "charlie");
	g_autofree char *t = told();
	check(!t, "no other program is to be told of a photo, but one is told", t);
	grid_shows(2);
	check(!strcmp(gtk_entry_get_text(GTK_ENTRY(search)), "wharf"), "the search is to say wharf, says", gtk_entry_get_text(GTK_ENTRY(search)));
}

static void choose_in_menu(const char *label)
{
	GtkWidget *menu = gtk_grab_get_current();
	g_autoptr(GList) items = menu && GTK_IS_MENU(menu) ? gtk_container_get_children(GTK_CONTAINER(menu)) : NULL;
	for (GList *l = items; l; l = l->next)
		if (!g_strcmp0(gtk_menu_item_get_label(l->data), label)) {
			gtk_menu_shell_activate_item(GTK_MENU_SHELL(menu), l->data, TRUE);
			return;
		}
	check(FALSE, "it's not in a menu", label);
}

static void side(Source s)
{
	g_autoptr(GList) kids = gtk_container_get_children(GTK_CONTAINER(side_list));
	for (GList *l = kids; l; l = l->next)
		if (((Row *)g_object_get_data(G_OBJECT(l->data), "row"))->src == s) {
			gtk_list_box_select_row(GTK_LIST_BOX(side_list), l->data);
			return;
		}
}

static gboolean start(gpointer u)
{
	(void)u;
	if (!main_window || !library || library->len < 4 || scan_running())
		return G_SOURCE_CONTINUE;
	g_timeout_add(50, on_question, NULL);
	g_action_group_activate_action(G_ACTION_GROUP(app), "view", g_variant_new_int32(3));
	wait_ms(600);
	grid_shows(4);
	db_set_favourite(photo("charlie")->id, TRUE);
	photo("charlie")->fav = 1;
	g_autofree char *before = turned_at();
#define CASE(name) if (!strcmp(which, name))
	CASE("Into the grid, and Delete") {
		answer = GTK_RESPONSE_ACCEPT;
		alpha_then_wharf();
		grid_focus(grid);
		key(GDK_KEY_Delete, 0);
		nothing_done();
	}
	CASE("Delete in the menu") {
		answer = GTK_RESPONSE_ACCEPT;
		alpha_then_wharf();
		menu_bar("delete");
		nothing_done();
	}
	CASE("The heart") {
		alpha_then_wharf();
		gtk_button_clicked(GTK_BUTTON(fav_btn));
		nothing_done();
	}
	CASE("Rotate Left") {
		alpha_then_wharf();
		menu_bar("rotate");
		nothing_done();
		words_of("the photo's file is to be", before, turned_at());
	}
	CASE("Share in Mail") {
		alpha_then_wharf();
		menu_bar("mail");
		nothing_done();
	}
	CASE("Edit in Pictures") {
		alpha_then_wharf();
		menu_bar("edit");
		nothing_done();
	}
	CASE("Print") {
		alpha_then_wharf();
		menu_bar("print");
		nothing_done();
		check(!printed, "the photo of before is printed", printed ? printed->pdata[0] : "");
	}
	CASE("Info") {
		alpha_then_wharf();
		gtk_button_clicked(GTK_BUTTON(info_btn));
		wait_ms(50);
		check(!gtk_grab_get_current(), "Info opens", "the photo of before's");
		nothing_done();
	}
	CASE("Open in the menu") {
		alpha_then_wharf();
		menu_bar("open");
		nothing_done();
	}
	CASE("Into the grid, and Return") {
		alpha_then_wharf();
		grid_focus(grid);
		key(GDK_KEY_Return, 0);
		nothing_done();
	}
	CASE("One photo open: Delete in the menu") {
		answer = GTK_RESPONSE_ACCEPT;
		choose("alpha");
		key(GDK_KEY_Return, 0);
		wait_ms(300);
		check(in_view("viewer"), "a photo is to be open, it isn't", "");
		search_for("wharf");
		menu_bar("delete");
		nothing_done();
	}
	CASE("Clicked after the last letter") {
		answer = GTK_RESPONSE_ACCEPT;
		choose("charlie");
		search_for("wharf");
		press("alpha", 1, FALSE);
		key(GDK_KEY_Delete, 0);
		wait_ms(1200);
		library_is(FALSE, "bravo charlie delta");
		grid_shows(2);
	}
	CASE("A question that's read slowly") {
		answer = GTK_RESPONSE_ACCEPT;
		slow = 24;
		choose("charlie");
		search_for("wharf");
		press("alpha", 1, FALSE);
		key(GDK_KEY_Delete, 0);
		wait_ms(1200);
		library_is(FALSE, "bravo charlie delta");
		grid_shows(2);
	}
	CASE("A right click, and Delete after a while") {
		answer = GTK_RESPONSE_ACCEPT;
		choose("charlie");
		search_for("wharf");
		press("alpha", 3, FALSE);
		wait_ms(900);
		choose_in_menu("Delete Photo…");
		wait_ms(1200);
		library_is(FALSE, "bravo charlie delta");
		grid_shows(2);
	}
	CASE("A double click: the photo stays open") {
		choose("charlie");
		search_for("wharf");
		press("alpha", 1, FALSE);
		wait_ms(250);
		press("alpha", 1, TRUE);
		wait_ms(1500);
		check(in_view("viewer") && viewer_photo() && g_str_has_prefix(photo_name(viewer_photo()), "alpha"), "alpha is to be open, it isn't", "");
		key(GDK_KEY_Escape, 0);
		wait_ms(1000);
		grid_shows(2);
	}
	CASE("Into Favourites") {
		alpha_then_wharf();
		side(S_FAVOURITES);
		wait_ms(1000);
		grid_shows(1);
		check(source == S_FAVOURITES && !*gtk_entry_get_text(GTK_ENTRY(search)), "Favourites is to be shown, with no search; the search says", gtk_entry_get_text(GTK_ENTRY(search)));
	}
	CASE("Recently Deleted: Delete All, asked for just after a search was typed") {
		answer = GTK_RESPONSE_ACCEPT;
		choose("alpha");
		key(GDK_KEY_Delete, 0);
		wait_ms(1200);
		library_is(FALSE, "bravo charlie delta");
		side(S_DELETED);
		wait_ms(600);
		grid_shows(1);
		slow = 24;
		search_for("wharf");
		on_link(grid, 1);
		wait_ms(1500);
		library_is(FALSE, "bravo charlie delta");
		g_autoptr(GPtrArray) gone = db_deleted();
		check(!gone->len, "Recently Deleted is to be empty, it isn't", "");
	}
	CASE("Emptied: every photo again") {
		alpha_then_wharf();
		wait_ms(900);
		grid_shows(2);
		key(GDK_KEY_a, GDK_CONTROL_MASK);
		key(GDK_KEY_BackSpace, 0);
		wait_ms(900);
		grid_shows(4);
	}
	CASE("A pause: the same as before") {
		answer = GTK_RESPONSE_ACCEPT;
		alpha_then_wharf();
		wait_ms(900);
		menu_bar("delete");
		nothing_done();
		choose("bravo");
		menu_bar("delete");
		wait_ms(1200);
		library_is(FALSE, "alpha charlie delta");
		grid_shows(1);
	}
	fflush(stdout);
	_exit(wrong ? 1 : 0);
}

int main(int argc, char **argv)
{
	if (argc != 2)
		return 2;
	which = argv[1];
	g_timeout_add(50, start, NULL);
	char *args[] = {"g4-photos", NULL};
	return photos_main(1, args);
}
#endif
