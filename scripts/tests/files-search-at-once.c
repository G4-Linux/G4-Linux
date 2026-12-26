// SPDX-License-Identifier: GPL-2.0-or-later
// Files, with something done at once after a search's last letter: before the search field has told of it, which is 150 ms later. Real key and mouse
// events go to the window one after another, with nothing in between, so it doesn't depend on how busy the computer is. What was done to which file is
// read from the disk. The whole program runs (its main() is files_main here); one case for each run. By files-search-at-once.sh.
#include "window.c"
#include <glib/gstdio.h>

int files_main(int argc, char **argv);
static const char *work, *home, *which;         /* the folder shown, the home folder, and the case */
static Win *w;
static int wrong;

static void check(gboolean good, const char *what, const char *got)
{
	if (!good) {
		wrong++;
		g_print("     %s: %s\n", what, got ? got : "nothing");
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
		e->key.window = g_object_ref(gtk_widget_get_window(w->window));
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

static void mouse(GdkEventType t, GdkWindow *gw, int x, int y, guint button)
{
	GdkEvent *e = gdk_event_new(t);
	e->button.window = g_object_ref(gw);
	e->button.x = x;
	e->button.y = y;
	e->button.button = button;
	gdk_event_set_device(e, gdk_seat_get_pointer(gdk_display_get_default_seat(gdk_display_get_default())));
	gtk_main_do_event(e);
	gdk_event_free(e);
}

static void press(GdkWindow *gw, int x, int y, guint button)
{
	mouse(GDK_BUTTON_PRESS, gw, x, y, button);
	mouse(GDK_BUTTON_RELEASE, gw, x, y, button);
}

/* What's chosen, by name: "alpha.txt; bravo wharf.txt; " */
static char *chosen_names(void)
{
	GString *s = g_string_new("");
	GList *sel = win_selected(w);
	for (GList *l = sel; l; l = l->next)
		g_string_append_printf(s, "%s; ", ((Entry *)l->data)->name);
	g_list_free(sel);
	return g_string_free(s, FALSE);
}

static void choose(const char *name)
{
	g_autofree char *p = g_build_filename(work, name, NULL), *want = g_strdup_printf("%s; ", name);
	GList *one = g_list_prepend(NULL, g_file_new_for_path(p));
	win_select_files(w, one, TRUE);
	g_list_free_full(one, g_object_unref);
	view_focus(w);
	wait_ms(200);
	g_autofree char *is = chosen_names();
	check(!strcmp(is, want), "to begin with this is to be chosen", is);
}

/* Where a file is in the view: its window, and a place that chooses it when it's pressed (the lowest, its name). Everything has to be listed. */
static GdkWindow *spot(const char *name, int *x, int *y)
{
	if (w->mode == VIEW_LIST) {
		GtkTreeView *tv = GTK_TREE_VIEW(w->list);
		GtkTreeModel *m = gtk_tree_view_get_model(tv);
		GtkTreeIter it;
		for (gboolean ok = gtk_tree_model_get_iter_first(m, &it); ok; ok = gtk_tree_model_iter_next(m, &it)) {
			Entry *e = row_entry(m, &it);
			if (!e || strcmp(e->name ? e->name : "", name))
				continue;
			GtkTreePath *p = gtk_tree_model_get_path(m, &it);
			GdkRectangle r;
			gtk_tree_view_get_cell_area(tv, p, gtk_tree_view_get_column(tv, 0), &r);
			gtk_tree_path_free(p);
			*x = r.x + 40;
			*y = r.y + r.height / 2;
		}
		return gtk_tree_view_get_bin_window(tv);
	}
	GtkWidget *area = gtk_window_get_focus(GTK_WINDOW(w->window));     /* (Icons' own, as choose() left it) */
	GdkWindow *gw = gtk_widget_get_window(area);
	g_autofree char *want = g_strdup_printf("%s; ", name);
	int bx = -1, by = -1;
	for (int j = 10; j < gtk_widget_get_allocated_height(area); j += 12)
		for (int i = 10; i < gtk_widget_get_allocated_width(area) && (bx < 0 || i <= bx); i += 12) {
			press(gw, i, j, 1);
			g_autofree char *is = chosen_names();
			if (!strcmp(is, want) && (bx < 0 || i == bx))
				bx = i, by = j;
		}
	press(gw, 2, 2, 1);
	*x = bx;
	*y = by;
	check(bx >= 0, "no place for", name);
	wait_ms(900);          /* (no double click, no renaming) */
	return gw;
}

static void search_for(const char *words)
{
	open_search(w);
	letters(words);
}

static void everything(void)
{
	open_search(w);
	key(GDK_KEY_a, GDK_CONTROL_MASK);
	key(GDK_KEY_BackSpace, 0);
	wait_ms(500);
}

static void menu_bar(const char *action) { g_action_group_activate_action(G_ACTION_GROUP(w->window), action, NULL); }

static int by_name(gconstpointer a, gconstpointer b) { return strcmp(*(char *const *)a, *(char *const *)b); }
static char *list(const char *dir)
{
	GDir *d = g_dir_open(dir, 0, NULL);
	GPtrArray *a = g_ptr_array_new_with_free_func(g_free);
	for (const char *n; d && (n = g_dir_read_name(d)); )
		g_ptr_array_add(a, g_strdup(n));
	if (d)
		g_dir_close(d);
	g_ptr_array_sort(a, by_name);
	g_ptr_array_add(a, NULL);
	char *s = g_strjoinv("; ", (char **)a->pdata);
	g_ptr_array_unref(a);
	return s;
}

#define ALL "Harbour; alpha.txt; bravo wharf.txt; charlie.txt; delta wharfs.txt; echo.txt"
static void folder_has(const char *want)
{
	g_autofree char *is = list(work), *what = g_strdup_printf("the folder is to have “%s”, has", want);
	check(!strcmp(is, want), what, is);
}
static void trash_has(const char *want)
{
	g_autofree char *t = g_build_filename(home, ".local/share/Trash/files", NULL), *is = list(t), *what = g_strdup_printf("the Trash is to have “%s”, has", want);
	check(!strcmp(is, want), what, is);
}
static void opened(const char *want)
{
	g_autofree char *f = g_build_filename(home, "opened", NULL), *is = NULL;
	g_file_get_contents(f, &is, NULL, NULL);
	g_autofree char *what = g_strdup_printf("this is to be opened: “%s”, not", want);
	check(!g_strcmp0(is ? g_strstrip(is) : "", want), what, is);
}
static void field_has(const char *want)
{
	const char *is = gtk_entry_get_text(GTK_ENTRY(w->search));
	g_autofree char *what = g_strdup_printf("the search is to say “%s”, says", want);
	check(!strcmp(is, want), what, is);
}

static GtkWidget *found;
static gboolean (*fits)(GtkWidget *);
static void find(GtkWidget *x, gpointer u)
{
	if (!found && fits(x))
		found = x;
	if (!found && GTK_IS_CONTAINER(x))
		gtk_container_forall(GTK_CONTAINER(x), find, u);
}
static GtkWidget *part(gboolean (*f)(GtkWidget *))
{
	g_autoptr(GList) tops = gtk_window_list_toplevels();
	found = NULL;
	fits = f;
	for (GList *l = tops; l; l = l->next)
		find(l->data, NULL);
	return found;
}
static gboolean dot(GtkWidget *x) { return GTK_IS_EVENT_BOX(x) && gtk_widget_get_mapped(x) && gtk_style_context_has_class(gtk_widget_get_style_context(gtk_widget_get_parent(x)), "tag-row"); }
static gboolean open_button(GtkWidget *x) { return GTK_IS_BUTTON(x) && gtk_widget_get_mapped(x) && g_str_has_prefix(gtk_button_get_label(GTK_BUTTON(x)) ? gtk_button_get_label(GTK_BUTTON(x)) : "", "Open with"); }
static gboolean about_alpha(GtkWidget *x) { return GTK_IS_WINDOW(x) && gtk_widget_get_mapped(x) && gtk_window_get_title(GTK_WINDOW(x)) && strstr(gtk_window_get_title(GTK_WINDOW(x)), "alpha"); }
static gboolean question(GtkWidget *x) { return GTK_IS_MESSAGE_DIALOG(x) && gtk_widget_get_mapped(x); }
static gboolean tags_panel(GtkWidget *x) { return GTK_IS_POPOVER(x) && gtk_widget_get_mapped(x) && g_object_get_data(G_OBJECT(x), "tags"); }

static void press_dot(GtkWidget *d)
{
	g_autoptr(GList) l = d ? gdk_window_get_children(gtk_widget_get_window(d)) : NULL;
	for (GList *k = l; k; k = k->next) {            /* (it has a window that only listens) */
		gpointer of = NULL;
		gdk_window_get_user_data(k->data, &of);
		if (of == d) {
			mouse(GDK_BUTTON_PRESS, k->data, 5, 5, 1);
			return;
		}
	}
	check(FALSE, "a tag in the preview to press", NULL);
}

/* The usual beginning: alpha.txt is chosen, then the search is typed. */
static void alpha_then_wharf(void)
{
	choose("alpha.txt");
	search_for("wharf");
}

/* Is the name's box open, and the name without its ending marked, for the letters that come? */
static gboolean stem_marked(void)
{
	GtkWidget *f = gtk_window_get_focus(GTK_WINDOW(w->window));
	int a, b;
	return f && GTK_IS_ENTRY(f) && gtk_editable_get_selection_bounds(GTK_EDITABLE(f), &a, &b) && b == 5;
}

static void nothing_done(void)
{
	wait_ms(900);
	folder_has(ALL);
	trash_has("");
	field_has("wharf");
}

static void go(void)
{
	int x = 0, y = 0;
	GdkWindow *gw;
#define CASE(name) if (!strcmp(which, name))
	CASE("Icons: Move to Trash in the menu") {
		alpha_then_wharf();
		menu_bar("trash");
		nothing_done();
	}
	CASE("Icons: Down, then Command-Delete") {
		alpha_then_wharf();
		key(GDK_KEY_Down, 0);
		key(GDK_KEY_BackSpace, GDK_CONTROL_MASK);
		nothing_done();
	}
	CASE("List: Move to Trash in the menu") {
		win_set_mode(w, VIEW_LIST);
		alpha_then_wharf();
		menu_bar("trash");
		nothing_done();
	}
	CASE("List in groups: Move to Trash in the menu") {
		win_set_mode(w, VIEW_LIST);
		w->group = GROUP_KIND;
		win_reload(w);
		wait_ms(600);
		alpha_then_wharf();
		menu_bar("trash");
		nothing_done();
	}
	CASE("List in groups: Move to Trash after one more letter") {
		win_set_mode(w, VIEW_LIST);
		w->group = GROUP_KIND;
		win_reload(w);
		wait_ms(600);
		search_for("wharf");
		wait_ms(600);
		choose("bravo wharf.txt");
		open_search(w);
		gtk_editable_set_position(GTK_EDITABLE(w->search), -1);
		letters("s");
		menu_bar("trash");
		wait_ms(900);
		folder_has(ALL);
	}
	CASE("Columns: Move to Trash in the menu") {
		win_set_mode(w, VIEW_COLUMNS);
		alpha_then_wharf();
		menu_bar("trash");
		nothing_done();
	}
	CASE("Gallery: Move to Trash in the menu") {
		win_set_mode(w, VIEW_GALLERY);
		alpha_then_wharf();
		menu_bar("trash");
		nothing_done();
	}
	CASE("Covers: Move to Trash in the menu") {
		win_set_mode(w, VIEW_COVERS);
		alpha_then_wharf();
		menu_bar("trash");
		nothing_done();
	}
	CASE("Another view, then Move to Trash") {
		alpha_then_wharf();
		key(GDK_KEY_2, GDK_CONTROL_MASK);
		menu_bar("trash");
		nothing_done();
	}
	CASE("Down, Return and a new name") {
		alpha_then_wharf();
		key(GDK_KEY_Down, 0);
		key(GDK_KEY_Return, 0);
		letters("new.txt");
		key(GDK_KEY_Return, 0);
		nothing_done();
	}
	CASE("Rename in the menu, List") {
		win_set_mode(w, VIEW_LIST);
		alpha_then_wharf();
		menu_bar("rename");
		letters("new.txt");
		key(GDK_KEY_Return, 0);
		wait_ms(900);
		folder_has(ALL);
	}
	CASE("Delete Immediately") {
		alpha_then_wharf();
		menu_bar("delete-now");
		wait_ms(300);
		check(!part(question), "nothing is to be asked, but there's a question", "about what was chosen before");
		folder_has(ALL);
	}
	CASE("Duplicate") {
		alpha_then_wharf();
		menu_bar("duplicate");
		nothing_done();
	}
	CASE("Compress") {
		alpha_then_wharf();
		menu_bar("compress");
		nothing_done();
		g_autofree char *f = g_build_filename(home, "compressed", NULL), *is = NULL;
		g_file_get_contents(f, &is, NULL, NULL);
		check(!is, "Archive Utility was given", is);
	}
	CASE("Copy, then Paste in another folder") {
		alpha_then_wharf();
		key(GDK_KEY_Down, 0);
		key(GDK_KEY_c, GDK_CONTROL_MASK);
		wait_ms(500);
		g_autofree char *p = g_build_filename(work, "Harbour", NULL);
		go_path(w, p);
		wait_ms(700);
		menu_bar("paste");
		wait_ms(900);
		g_autofree char *is = list(p);
		check(!strcmp(is, "one boat.txt; two wharf.txt"), "Harbour is to be as it was, has", is);
	}
	CASE("Open") {
		alpha_then_wharf();
		menu_bar("open");
		wait_ms(1500);
		opened("");
	}
	CASE("Get Info") {
		alpha_then_wharf();
		menu_bar("info");
		wait_ms(300);
		check(!part(about_alpha), "a window about", "alpha.txt");
	}
	CASE("The toolbar's Tags") {
		alpha_then_wharf();
		gtk_button_clicked(GTK_BUTTON(w->tags_btn));
		check(!part(tags_panel), "the panel is open for", "what was chosen before");
	}
	CASE("A tag in the preview") {
		win_do(w, "preview");
		choose("alpha.txt");
		wait_ms(900);
		GtkWidget *d = part(dot);
		search_for("wharf");
		press_dot(d);
		wait_ms(500);
		g_autofree char *p = g_build_filename(work, "alpha.txt", NULL);
		GFile *f = g_file_new_for_path(p);
		GFileInfo *i = g_file_query_info(f, TAGS_ATTR, 0, NULL, NULL);
		const char *t = i ? g_file_info_get_attribute_string(i, TAGS_ATTR) : NULL;
		check(!t || !*t, "alpha.txt has got a tag", t);
		g_clear_object(&i);
		g_object_unref(f);
	}
	CASE("A tag in the preview, for one that's found") {
		win_do(w, "preview");
		choose("bravo wharf.txt");
		wait_ms(900);
		GtkWidget *d = part(dot);
		search_for("wharf");
		press_dot(d);
		wait_ms(500);
		g_autofree char *p = g_build_filename(work, "bravo wharf.txt", NULL);
		GFile *f = g_file_new_for_path(p);
		GFileInfo *i = g_file_query_info(f, TAGS_ATTR, 0, NULL, NULL);
		const char *t = i ? g_file_info_get_attribute_string(i, TAGS_ATTR) : NULL;
		check(t && *t, "bravo wharf.txt is to have a tag, has", t);
		g_clear_object(&i);
		g_object_unref(f);
	}
	CASE("Quick View's Open") {
		choose("alpha.txt");
		menu_bar("quickview");
		wait_ms(600);
		GtkWidget *b = part(open_button);
		check(b != NULL, "Open in Quick View", NULL);
		search_for("wharf");
		if (b)
			gtk_button_clicked(GTK_BUTTON(b));
		wait_ms(1500);
		opened("");
	}
	CASE("One more letter, and what was chosen goes") {
		win_set_mode(w, VIEW_LIST);
		search_for("wharf");
		wait_ms(600);
		choose("bravo wharf.txt");
		open_search(w);
		gtk_editable_set_position(GTK_EDITABLE(w->search), -1);
		letters("s");
		menu_bar("trash");
		wait_ms(900);
		folder_has(ALL);
	}
	CASE("One more letter, a pause: nobody chose the next one") {
		win_set_mode(w, VIEW_LIST);
		search_for("wharf");
		wait_ms(600);
		choose("bravo wharf.txt");
		open_search(w);
		gtk_editable_set_position(GTK_EDITABLE(w->search), -1);
		letters("s");
		wait_ms(900);
		menu_bar("trash");
		wait_ms(900);
		folder_has(ALL);
	}
	CASE("One more letter, and what was chosen is still found") {
		win_set_mode(w, VIEW_LIST);
		search_for("whar");
		wait_ms(600);
		choose("delta wharfs.txt");
		open_search(w);
		gtk_editable_set_position(GTK_EDITABLE(w->search), -1);
		letters("f");
		menu_bar("trash");
		wait_ms(900);
		folder_has("Harbour; alpha.txt; bravo wharf.txt; charlie.txt; echo.txt");
		trash_has("delta wharfs.txt");
	}
	CASE("Chosen before, another one since, the search emptied: only that one") {
		choose("bravo wharf.txt");
		gw = spot("bravo wharf.txt", &x, &y);
		alpha_then_wharf();
		wait_ms(600);
		g_autofree char *p = g_build_filename(work, "bravo wharf.txt", NULL);
		GList *one = g_list_prepend(NULL, g_file_new_for_path(p));
		win_select_files(w, one, TRUE);
		g_list_free_full(one, g_object_unref);
		wait_ms(200);
		everything();
		menu_bar("trash");
		wait_ms(900);
		folder_has("Harbour; alpha.txt; charlie.txt; delta wharfs.txt; echo.txt");
		(void)gw;
	}
	for (int v = VIEW_ICONS; v <= VIEW_LIST; v++) {
		const char *names[] = {"Icons", "List"};
		g_autofree char *c1 = g_strdup_printf("%s: clicked after the last letter", names[v]), *c2 = g_strdup_printf("%s: clicked, and a new name typed slowly", names[v]),
			*c3 = g_strdup_printf("%s: a double click", names[v]), *c4 = g_strdup_printf("%s: a right click, and Move to Trash after a while", names[v]),
			*c5 = g_strdup_printf("%s: clicked, a pause, then Move to Trash", names[v]);
		int c = !strcmp(which, c1) ? 1 : !strcmp(which, c2) ? 2 : !strcmp(which, c3) ? 3 : !strcmp(which, c4) ? 4 : !strcmp(which, c5) ? 5 : 0;
		if (!c)
			continue;
		win_set_mode(w, (ViewMode)v);
		choose("echo.txt");
		gw = spot("alpha.txt", &x, &y);
		choose("echo.txt");
		search_for("wharf");
		if (c != 4)
			press(gw, x, y, 1);
		if (c == 1) {
			key(GDK_KEY_BackSpace, GDK_CONTROL_MASK);
			wait_ms(1200);
			trash_has("alpha.txt");
			folder_has("Harbour; bravo wharf.txt; charlie.txt; delta wharfs.txt; echo.txt");
		} else if (c == 2) {
			key(GDK_KEY_Return, 0);
			for (int i = 0; i < 100 && !stem_marked(); i++)
				wait_ms(20);
			letters("new");
			wait_ms(900);
			letters("er");
			key(GDK_KEY_Return, 0);
			wait_ms(900);
			folder_has("Harbour; bravo wharf.txt; charlie.txt; delta wharfs.txt; echo.txt; newer.txt");
		} else if (c == 3) {
			wait_ms(250);
			mouse(GDK_BUTTON_PRESS, gw, x, y, 1);
			mouse(GDK_2BUTTON_PRESS, gw, x, y, 1);
			mouse(GDK_BUTTON_RELEASE, gw, x, y, 1);
			wait_ms(1500);
			opened("alpha.txt");
		} else if (c == 4) {
			press(gw, x, y, 3);
			wait_ms(900);
			GtkWidget *menu = gtk_grab_get_current();
			check(menu && GTK_IS_MENU(menu), "a menu", NULL);
			g_autoptr(GList) items = menu && GTK_IS_MENU(menu) ? gtk_container_get_children(GTK_CONTAINER(menu)) : NULL;
			for (GList *l = items; l; l = l->next)
				if (!g_strcmp0(gtk_menu_item_get_label(l->data), "Move to Trash")) {
					gtk_menu_shell_activate_item(GTK_MENU_SHELL(menu), l->data, TRUE);
					break;
				}
			wait_ms(1200);
			trash_has("alpha.txt");
			folder_has("Harbour; bravo wharf.txt; charlie.txt; delta wharfs.txt; echo.txt");
		} else {
			wait_ms(1200);
			menu_bar("trash");
			nothing_done();
		}
		field_has("wharf");
		check(gtk_tree_model_iter_n_children(w->model, NULL) == 2, "in the end two files are to be found, not", "that");
	}
	CASE("Into another folder") {
		alpha_then_wharf();
		g_autofree char *p = g_build_filename(work, "Harbour", NULL);
		go_path(w, p);
		wait_ms(900);
		field_has("");
		check(gtk_tree_model_iter_n_children(w->model, NULL) == 2, "both files in there are to be seen, not", "that");
	}
	CASE("The name clicked again, then a search") {
		choose("bravo wharf.txt");
		gw = spot("bravo wharf.txt", &x, &y);
		choose("bravo wharf.txt");
		press(gw, x, y, 1);
		search_for("wh");
		wait_ms(900);
		letters("arf");
		key(GDK_KEY_Return, 0);
		nothing_done();
	}
	CASE("Escape in the view") {
		alpha_then_wharf();
		key(GDK_KEY_Down, 0);
		key(GDK_KEY_Escape, 0);
		wait_ms(500);
		field_has("");
		check(gtk_tree_model_iter_n_children(w->model, NULL) == 6, "everything is to be seen, not", "that");
	}
	CASE("A pause: the same as before") {
		alpha_then_wharf();
		wait_ms(900);
		menu_bar("trash");
		nothing_done();
		choose("bravo wharf.txt");
		menu_bar("trash");
		wait_ms(900);
		trash_has("bravo wharf.txt");
	}
}

static gboolean start(gpointer u)
{
	(void)u;
	if (!windows || !((Win *)windows->data)->loader || !((Win *)windows->data)->loader->loaded)
		return G_SOURCE_CONTINUE;
	w = windows->data;
	wait_ms(400);
	go();
	fflush(stdout);
	_exit(wrong ? 1 : 0);
}

int main(int argc, char **argv)
{
	if (argc != 4)
		return 2;
	work = argv[1], home = argv[2], which = argv[3];
	g_timeout_add(50, start, NULL);
	char *args[] = {"g4-files", argv[1], NULL};
	return files_main(2, args);
}
