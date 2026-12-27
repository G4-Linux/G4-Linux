// SPDX-License-Identifier: GPL-2.0-or-later
// Contacts, with a click while the list of people is being made again. The mouse is the X server's, so a click waits there until the program comes to
// it, as on a slow Mac. One case for each run. By contacts-click.sh.
#include "window.c"

GtkApplication *app;
static const char *cards, *which;       /* the folder with the cards, and the case */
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

/* The mouse goes to UID's row and stays there. */
static void mouse_does(const char *what)
{
	g_autofree char *c = g_strdup_printf("xdotool %s", what);
	if (!g_spawn_command_line_sync(c, NULL, NULL, NULL, NULL))
		check(FALSE, "xdotool", "not there");
}
static int at_x, at_y;
static void move(void)
{
	int x, y;
	gdk_window_get_origin(gtk_widget_get_window(main_window), &x, &y);
	g_autofree char *c = g_strdup_printf("mousemove %d %d", x + at_x, y + at_y);
	mouse_does(c);
}
static void point_at_row(GtkWidget *r)
{
	gtk_widget_translate_coordinates(r, main_window, gtk_widget_get_allocated_width(r) / 2, gtk_widget_get_allocated_height(r) / 2, &at_x, &at_y);
	move();
	wait_ms(300);
}
static void point_at(const char *uid) { point_at_row(GTK_WIDGET(row_of(uid))); }
static void down(void) { mouse_does("mousedown 1"); }
static void up(void) { mouse_does("mouseup 1"); }

static void shows(const char *uid)
{
	GtkListBoxRow *r = gtk_list_box_get_selected_row(GTK_LIST_BOX(people));
	Contact *c = r ? g_object_get_data(G_OBJECT(r), "contact") : NULL;
	g_autofree char *a = g_strdup_printf("the card is to show %s, shows", uid), *b = g_strdup_printf("%s is to be chosen in the list, it is", uid);
	check(card_contact() && !strcmp(card_contact()->uid, uid), a, card_contact() ? card_contact()->uid : NULL);
	check(c && !strcmp(c->uid, uid), b, c ? c->uid : NULL);
}

static GtkWidget *entry;
static void find_entry(GtkWidget *w, gpointer hint)
{
	if (GTK_IS_ENTRY(w) && !g_strcmp0(gtk_entry_get_placeholder_text(GTK_ENTRY(w)), hint))
		entry = w;
	else if (GTK_IS_CONTAINER(w))
		gtk_container_forall(GTK_CONTAINER(w), find_entry, hint);
}

/* Somebody new, first in the list, or somebody gone from it: written by another program */
static void write_card(const char *uid, const char *name)
{
	g_autofree char *f = g_strdup_printf("%s/%s.vcf", cards, uid);
	g_autofree char *t = g_strdup_printf("BEGIN:VCARD\r\nVERSION:3.0\r\nUID:%s\r\nN:%s;Robin;;;\r\nFN:Robin %s\r\nEND:VCARD\r\n", uid, name, name);
	g_file_set_contents(f, t, -1, NULL);
}
static void read_again(void) { store_rescan(); window_reload_books(); }

static void write_group_of(const char *uid, const char *name, const char *who)
{
	g_autofree char *f = g_strdup_printf("%s/%s.vcf", cards, uid);
	GString *t = g_string_new(NULL);
	g_string_printf(t, "BEGIN:VCARD\r\nVERSION:3.0\r\nUID:%s\r\nN:%s;;;;\r\nFN:%s\r\nX-ADDRESSBOOKSERVER-KIND:group\r\n", uid, name, name);
	if (who)
		g_string_append_printf(t, "X-ADDRESSBOOKSERVER-MEMBER:urn:uuid:%s\r\n", who);
	g_string_append(t, "END:VCARD\r\n");
	g_file_set_contents(f, t->str, -1, NULL);
	g_string_free(t, TRUE);
}
static void write_group(const char *name) { write_group_of("g001", name, NULL); }

/* A second address book, "Work": p006 is in it as well, and somebody that only it has. And groups: g001 at home, g002 at work, with somebody in it
 * who's only at home. */
static Contact *home_p006, *work_p006, *work_w001;
static void two_books(void)
{
	g_autofree char *work = g_strdup_printf("%s/../work", cards), *name = g_build_filename(work, "displayname", NULL);
	g_mkdir(work, 0700);
	g_file_set_contents(name, "Work", -1, NULL);
	const char *home = cards;
	write_group("Rowers");
	cards = work;
	write_card("p006", "Person006");
	write_card("w001", "Person0065");
	write_group_of("g002", "Sailors", "p007");
	cards = home;
	read_again();
	wait_ms(500);
	GtkListBoxRow *r;
	for (int i = 0; (r = gtk_list_box_get_row_at_index(GTK_LIST_BOX(people), i)); i++) {
		Contact *c = g_object_get_data(G_OBJECT(r), "contact");
		gboolean at_work = c && !strcmp(c->book->name, "Work");
		if (c && !strcmp(c->uid, "p006"))
			*(at_work ? &work_p006 : &home_p006) = c;
		else if (c && !strcmp(c->uid, "w001"))
			work_w001 = c;
	}
	check(home_p006 && work_p006 && work_w001, "two address books", "somebody isn't there");
}

static GtkWidget *row_with(GtkWidget *list, const char *what, gpointer it)
{
	GtkListBoxRow *r;
	for (int i = 0; (r = gtk_list_box_get_row_at_index(GTK_LIST_BOX(list), i)); i++)
		if (g_object_get_data(G_OBJECT(r), what) == it)
			return GTK_WIDGET(r);
	check(FALSE, what, "isn't in its list");
	return NULL;
}

/* C is dragged from the list to the group in the sidebar. */
static void drag(Contact *c, Contact *g)
{
	GtkWidget *from = row_with(people, "contact", c), *to = row_with(side, "group", g);
	int x, y;
	if (!from || !to)
		return;
	point_at_row(from);
	down();
	wait_ms(80);
	int x0 = at_x, y0 = at_y;
	gtk_widget_translate_coordinates(to, main_window, gtk_widget_get_allocated_width(to) / 2, gtk_widget_get_allocated_height(to) / 2, &x, &y);
	for (int i = 1; i <= 10; i++) {
		at_x = x0 + (x - x0) * i / 10;
		at_y = y0 + (y - y0) * i / 10;
		move();
		wait_ms(50);
	}
	wait_ms(200);
	up();
	wait_ms(800);
}
/* Who's in it, as its file says */
static char *members(Contact *g)
{
	g_autofree char *f = g_build_filename(g->book->dir, g->file, NULL), *t = NULL;
	GString *who = g_string_new(NULL);
	if (g_file_get_contents(f, &t, NULL, NULL))
		for (const char *p = t; (p = strstr(p, "MEMBER:urn:uuid:")); )
			g_string_append_printf(who, "%.4s ", p += strlen("MEMBER:urn:uuid:"));
	return g_string_free(who, FALSE);
}
static void in_it(Contact *g, const char *want, const char *when)
{
	g_autofree char *is = members(g), *what = g_strdup_printf("%s: in %s there are to be “%s”, there are", when, g->display, want);
	check(!strcmp(is, want), what, is);
}

static gboolean said;
static void find_label(GtkWidget *w, gpointer text)
{
	if (GTK_IS_LABEL(w) && !strcmp(gtk_label_get_text(GTK_LABEL(w)), text))
		said = TRUE;
	else if (GTK_IS_CONTAINER(w))
		gtk_container_forall(GTK_CONTAINER(w), find_label, text);
}
static gboolean says(const char *text)
{
	said = FALSE;
	find_label(main_window, (gpointer)text);
	return said;
}

/* The item of the menu that's open, or of one below it */
static GtkWidget *item;
static void find_item(GtkWidget *w, gpointer text)
{
	if (GTK_IS_MENU_ITEM(w)) {
		if (!g_strcmp0(gtk_menu_item_get_label(GTK_MENU_ITEM(w)), text))
			item = w;
		if (gtk_menu_item_get_submenu(GTK_MENU_ITEM(w)))
			gtk_container_forall(GTK_CONTAINER(gtk_menu_item_get_submenu(GTK_MENU_ITEM(w))), find_item, text);
	} else if (GTK_IS_CONTAINER(w)) {
		gtk_container_forall(GTK_CONTAINER(w), find_item, text);
	}
}
static gboolean choose(const char *text)
{
	GList *all = gtk_window_list_toplevels();
	item = NULL;
	for (GList *l = all; l; l = l->next)
		if (gtk_widget_get_mapped(l->data) && gtk_window_get_window_type(l->data) == GTK_WINDOW_POPUP)
			find_item(l->data, (gpointer)text);
	g_list_free(all);
	if (item)
		gtk_menu_item_activate(GTK_MENU_ITEM(item));
	return item != NULL;
}

static gboolean run(gpointer u)
{
	(void)u;
	wait_ms(1500);
	gtk_list_box_select_row(GTK_LIST_BOX(people), row_of("p003"));
	wait_ms(300);
	shows("p003");
#define CASE(n) else if (!strcmp(which, n))
	if (0) {}
	CASE("a card is saved, and nothing else changes") {      /* (the list isn't made a second time by the news of what was written here) */
		card_edit(TRUE);
		wait_ms(200);
		find_entry(main_window, (gpointer)"First");
		if (entry)
			gtk_entry_set_text(GTK_ENTRY(entry), "Robina");
		card_edit(FALSE);
		check(!strcmp(card_contact()->display, "Robina Person003"), "the card's name is", card_contact()->display);
		wait_ms(300);
		GtkListBoxRow *r = row_of("p005");
		g_object_set_data(G_OBJECT(r), "same", r);
		wait_ms(2500);
		check(g_object_get_data(G_OBJECT(row_of("p005")), "same") != NULL, "two seconds later the list", "has been made again");
	}
	CASE("a card is changed by another program") {  /* (...but by this it is) */
		write_card("p005", "Person005x");
		wait_ms(2500);
		Contact *c = contact_find("p005");
		check(c && strstr(c->display, "005x"), "the name in the list", c ? c->display : NULL);
		GtkListBoxRow *r = row_of("p005");
		check(r != NULL, "in the list", NULL);
	}
	CASE("a click just as the list is made again") {
		point_at("p006");
		window_refresh();
		down(), up();
		wait_ms(600);
		shows("p006");
	}
	CASE("...and the button goes down before, and up after") {
		point_at("p006");
		down();
		wait_ms(50);
		window_refresh();
		up();
		wait_ms(600);
		shows("p006");
	}
	CASE("...down before, and up when it's long there") {
		point_at("p006");
		down();
		wait_ms(50);
		window_refresh();
		wait_ms(400);
		up();
		wait_ms(600);
		shows("p006");
	}
	CASE("a click, and somebody new has moved the others down") {
		point_at("p006");
		write_card("a001", "Aaronson");
		read_again();
		down(), up();
		wait_ms(600);
		shows("p006");
	}
	CASE("...down before, and up after that") {
		point_at("p006");
		down();
		wait_ms(50);
		write_card("a001", "Aaronson");
		read_again();
		up();
		wait_ms(600);
		shows("p006");
	}
	CASE("a click on somebody who has gone") {      /* (nobody else is chosen instead) */
		point_at("p006");
		g_autofree char *f = g_strdup_printf("%s/p006.vcf", cards);
		remove(f);
		read_again();
		down(), up();
		wait_ms(600);
		shows("p003");
	}
	CASE("a click just as a search is done") {
		point_at("p006");
		gtk_widget_grab_focus(search);
		gtk_entry_set_text(GTK_ENTRY(search), "person00");
		search_people();
		down(), up();
		wait_ms(600);
		shows("p006");
	}
	CASE("the menu just as the list is made again") {
		point_at("p006");
		write_card("a001", "Aaronson");
		read_again();
		mouse_does("click 3");
		wait_ms(600);
		shows("p006");
		check(menu_contact && !strcmp(menu_contact->uid, "p006"), "the menu is about", menu_contact ? menu_contact->uid : NULL);
	}
	CASE("the menu on a card that's in two address books") {        /* (the second one: "Delete Card" there is about its own book) */
		two_books();
		Contact *c = work_p006;
		point_at_row(row_with(people, "contact", c));
		window_refresh();
		mouse_does("click 3");
		wait_ms(600);
		check(menu_contact == c, "the menu is about the card in", menu_contact ? menu_contact->book->name : NULL);
		check(card_contact() == c, "the card shown is the one in", card_contact() ? card_contact()->book->name : NULL);
	}
	CASE("a card that's in two address books, dragged to a group of the first") {   /* (as with any card from another book: nothing) */
		two_books();
		Contact *g = contact_find("g001");
		drag(work_w001, g);
		in_it(g, "", "somebody from the other book is dragged there");
		drag(work_p006, g);
		in_it(g, "", "the card from the other book is dragged there");
		check(!says("Added Robin Person006 to “Rowers”."), "the window", "says that it was added");
		drag(home_p006, g);
		in_it(g, "p006 ", "the one from its own is dragged there");
		check(says("Added Robin Person006 to “Rowers”."), "the window", "doesn't say that it was added");
	}
	CASE("a card that's in two address books, dragged to a group of the second") {
		two_books();
		Contact *g = contact_find("g002"), *first = contact_find("g001");
		drag(work_p006, g);
		in_it(g, "p007 p006 ", "the card from its own book is dragged there");
		in_it(first, "", "...and the first book's group isn't touched");
		check(says("Added Robin Person006 to “Sailors”."), "the window", "doesn't say that it was added");
	}
	CASE("a card that's in two address books, dragged to a group with people of both") {
		two_books();
		Contact *g = contact_find("g002");
		drag(work_w001, g);
		in_it(g, "p007 w001 ", "somebody else from its book is dragged there");
		drag(home_p006, g);
		in_it(g, "p007 w001 ", "the card from the other book is dragged there");
		drag(work_p006, g);
		in_it(g, "p007 w001 p006 ", "the card from its own is dragged there");
		drag(home_p006, g);
		in_it(g, "p007 w001 p006 ", "the other one again");
	}
	CASE("a group that's in two address books, chosen from the menu") {
		const char *home = cards;
		g_autofree char *work = g_strdup_printf("%s/../work", cards);
		two_books();
		cards = work;
		write_group("Rowers");
		cards = home;
		read_again();
		wait_ms(500);
		Contact *first = contact_find("g001"), *g = NULL;
		g_autoptr(GPtrArray) groups = store_groups(work_p006->book);
		for (guint i = 0; i < groups->len; i++)
			if (!strcmp(((Contact *)groups->pdata[i])->uid, "g001"))
				g = groups->pdata[i];
		check(g && g != first && first->book == home_p006->book, "Rowers", "aren't in both books");
		point_at_row(row_with(people, "contact", work_p006));
		mouse_does("click 3");
		wait_ms(600);
		check(choose("Rowers"), "the menu", "has no Rowers");
		wait_ms(500);
		in_it(first, "", "chosen for the card of the other book");
		in_it(g, "p006 ", "chosen for the card of its own");
	}
	CASE("a group that another program names anew, as somebody is put into it") {   /* (the sidebar has its new name) */
		write_group("Rowers");
		read_again();
		wait_ms(1500);
		check(says("Rowers"), "the sidebar's", "Rowers aren't there");
		write_group("Sailors");
		Contact *g = contact_find("g001"), *c = contact_find("p004");
		group_add(g, c);
		window_refresh();
		wait_ms(2500);
		check(group_has(g, c), "p004", "isn't in the group");
		check(says("Sailors") && !says("Rowers"), "the sidebar", "still has the old name");
	}
	CASE("a click a moment later, as ever") {
		point_at("p006");
		write_card("a001", "Aaronson");
		read_again();
		wait_ms(500);
		down(), up();        /* (what's under the mouse then) */
		wait_ms(600);
		shows("p005");
	}
	CASE("a drag as the list is made again") {      /* (it chooses nobody) */
		point_at("p006");
		down();
		wait_ms(50);
		window_refresh();
		for (int i = 0; i < 6; i++) {
			at_y += 20;
			move();
			wait_ms(30);
		}
		up();
		wait_ms(600);
		shows("p003");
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
	if (argc != 3)
		return 2;
	cards = argv[1], which = argv[2];
	app = gtk_application_new(CONTACTS_APP_ID, G_APPLICATION_NON_UNIQUE);
	g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
	g_application_run(G_APPLICATION(app), 0, NULL);
	return wrong ? 1 : 0;
}
