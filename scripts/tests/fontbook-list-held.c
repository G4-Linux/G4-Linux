// SPDX-License-Identifier: GPL-2.0-or-later
// Font Book: a font that has just been added gets known (fc-cache is done, the list is read again) while a question or a menu about another one is open.
// What's done then is done to the one named there. The whole program runs (its main() is fontbook_main here); one case for each run. By
// fontbook-list-held.sh.
#include "window.c"

int fontbook_main(int argc, char **argv);
static const char *which;
static char *asked, *asked2, *said;
static const char *meanwhile;          /* a command for while the first question is up */
static int wrong;
static Win *w;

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

static int known(const char *family)
{
	Family *f = fonts_find(family);
	return f ? (int)f->faces->len : 0;
}

/* Every question is answered with yes, a second and a half after it has come. */
static gboolean on_question(gpointer u)
{
	(void)u;
	static gboolean in;
	g_autoptr(GList) tops = gtk_window_list_toplevels();
	for (GList *l = tops; l && !in; l = l->next) {
		if (!GTK_IS_MESSAGE_DIALOG(l->data) || !gtk_widget_get_visible(l->data) || g_object_get_data(l->data, "answered"))
			continue;
		g_object_set_data(l->data, "answered", l->data);
		in = TRUE;
		char *t = NULL;
		g_object_get(l->data, "text", &t, NULL);
		gboolean q = gtk_dialog_get_widget_for_response(l->data, GTK_RESPONSE_ACCEPT) != NULL;
		*(!q ? &said : !asked ? &asked : &asked2) = t;
		if (q && !asked2 && meanwhile && system(meanwhile) != 0)
			check(FALSE, "this is to work", meanwhile);
		if (q && asked2 && strstr(which, "the second time")) {
			char *p[] = {g_build_filename(g_get_home_dir(), "more", "Z003-MediumItalic.otf", NULL), NULL};
			fonts_install(p, NULL, NULL, NULL);
		}
		wait_ms(1500);
		gtk_dialog_response(l->data, q ? GTK_RESPONSE_ACCEPT : GTK_RESPONSE_CLOSE);
		in = FALSE;
		break;
	}
	return G_SOURCE_CONTINUE;
}

static void choose(const char *family)
{
	GtkTreeModel *m = GTK_TREE_MODEL(w->store);
	GtkTreeIter it;
	for (gboolean on = gtk_tree_model_get_iter_first(m, &it); on; on = gtk_tree_model_iter_next(m, &it)) {
		Family *f;
		gtk_tree_model_get(m, &it, C_FAMILY, &f, -1);
		if (!strcmp(f->name, family))
			gtk_tree_selection_select_iter(gtk_tree_view_get_selection(GTK_TREE_VIEW(w->tree)), &it);
	}
	check(w->family && !strcmp(w->family->name, family), "to begin with it's to be chosen", family);
}

/* Z003 is copied in, and fc-cache starts. */
static void add(void)
{
	char *p[] = {g_build_filename(g_get_home_dir(), "more", "Z003-MediumItalic.otf", NULL), NULL};
	install(w, p);
	check(!known("Z003"), "Z003 isn't to be known yet", "it is");
}

/* The menu of the row that's chosen; then a new font gets known, and the item starting with TEXT is taken. */
static void from_menu(const char *text)
{
	GtkTreeSelection *s = gtk_tree_view_get_selection(GTK_TREE_VIEW(w->tree));
	GtkTreeIter it;
	gtk_tree_selection_get_selected(s, NULL, &it);
	GtkTreePath *p = gtk_tree_model_get_path(GTK_TREE_MODEL(w->store), &it);
	GdkRectangle r;
	gtk_tree_view_scroll_to_cell(GTK_TREE_VIEW(w->tree), p, NULL, FALSE, 0, 0);
	wait_ms(200);
	gtk_tree_view_get_cell_area(GTK_TREE_VIEW(w->tree), p, gtk_tree_view_get_column(GTK_TREE_VIEW(w->tree), 0), &r);
	gtk_tree_path_free(p);
	GdkEvent *e = gdk_event_new(GDK_BUTTON_PRESS);
	e->button.window = g_object_ref(gtk_tree_view_get_bin_window(GTK_TREE_VIEW(w->tree)));
	e->button.button = 3;
	e->button.x = r.x + 30, e->button.y = r.y + r.height / 2;
	gdk_event_set_device(e, gdk_seat_get_pointer(gdk_display_get_default_seat(gdk_display_get_default())));
	add();
	on_tree_press(w->tree, &e->button, w);
	GtkWidget *menu = gtk_menu_get_for_attach_widget(w->tree) ? gtk_menu_get_for_attach_widget(w->tree)->data : NULL;
	check(menu != NULL, "there's to be", "a menu");
	wait_ms(1500);
	g_autoptr(GList) kids = menu ? gtk_container_get_children(GTK_CONTAINER(menu)) : NULL;
	GtkWidget *item = NULL;
	for (GList *k = kids; k; k = k->next)
		if (gtk_menu_item_get_label(k->data) && g_str_has_prefix(gtk_menu_item_get_label(k->data), text))
			item = k->data;
	check(item != NULL, "the menu is to have", text);
	if (item)
		gtk_menu_shell_activate_item(GTK_MENU_SHELL(menu), item, TRUE);
}

static void files_are(const char *dir, const char *want)
{
	g_autofree char *p = g_build_filename(g_get_home_dir(), dir, NULL), *cmd = g_strdup_printf("cd \"%s\" 2>/dev/null && ls | grep -v '^\\.' | tr '\\n' ' '", p), *out = NULL;
	const char *argv[] = {"sh", "-c", cmd, NULL};
	g_spawn_sync(NULL, (char **)argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, &out, NULL, NULL, NULL);
	g_autofree char *what = g_strdup_printf("%s is to have “%s”, has", dir, want);
	check(!strcmp(g_strstrip(out ? out : g_strdup("")), want), what, out);
}

#define OWN ".local/share/fonts"
#define TRASH ".local/share/Trash/files"
#define ALL "C059-Bold.otf C059-Roman.otf P052-Bold.otf P052-Roman.otf"
#define CASE(name) if (!strcmp(which, name))
static void go(void)
{
	CASE("Remove, and nothing else happens") {
		choose("P052");
		remove_family(w);
		wait_ms(1500);
		check(!g_strcmp0(asked, "Remove “P052”?"), "the question", asked);
		check(!asked2 && !said, "nothing more is to be said", asked2 ? asked2 : said);
		files_are(OWN, "C059-Bold.otf C059-Roman.otf");
		files_are(TRASH, "P052-Bold.otf P052-Roman.otf");
		check(!known("P052") && known("C059") == 2, "the list", "it isn't up to date");
	}
	CASE("Remove, and a font just added gets known while it asks") {
		choose("P052");
		add();
		remove_family(w);
		check(!g_strcmp0(asked, "Remove “P052”?"), "the question", asked);
		wait_ms(1500);
		files_are(OWN, "C059-Bold.otf C059-Roman.otf Z003-MediumItalic.otf");
		files_are(TRASH, "P052-Bold.otf P052-Roman.otf");
		check(!known("P052") && known("Z003") == 1, "the list", "it isn't up to date");
		check(w->family && !strcmp(w->family->name, "Z003"), "the new one is to be chosen", w->family ? w->family->name : NULL);
	}
	CASE("Remove, and its files have gone by the answer") {
		choose("P052");
		meanwhile = "rm \"$HOME\"/.local/share/fonts/P052*";
		remove_family(w);
		wait_ms(1500);
		check(!asked2 && !said, "nothing more is to be said", asked2 ? asked2 : said);
		check(!known("P052") && known("C059") == 2, "the list", "it isn't up to date");
	}
	CASE("Turn Off, from a menu opened before a new font is known") {
		choose("P052");
		from_menu("Turn Off");
		wait_ms(500);
		Family *p = fonts_find("P052"), *z = fonts_find("Z003");
		check(p && p->off == 2, "P052 is to be", "off");
		check(z && z->off == 0, "Z003 is to be known and", "on");
	}
	CASE("Remove, from a menu opened before a new font is known") {
		choose("P052");
		from_menu("Remove");
		wait_ms(1500);
		check(!g_strcmp0(asked, "Remove “P052”?"), "the question", asked);
		files_are(OWN, "C059-Bold.otf C059-Roman.otf Z003-MediumItalic.otf");
	}
	CASE("A menu opened and closed, and a new font is known") {
		choose("P052");
		from_menu("Remove from");           /* (there's none: it's only closed) */
		wrong = 0;
		gtk_menu_popdown(gtk_menu_get_for_attach_widget(w->tree)->data);
		g_signal_emit_by_name(gtk_menu_get_for_attach_widget(w->tree)->data, "deactivate");
		wait_ms(500);
		check(known("Z003") == 1, "Z003 is to be", "known");
		files_are(OWN, ALL " Z003-MediumItalic.otf");
	}
	CASE("Delete for good, where there's no Trash") {
		choose("P052");
		remove_family(w);
		wait_ms(1500);
		check(!g_strcmp0(asked2, "“P052” can’t be put in the Trash. Delete it for good?"), "the second question", asked2);
		check(!said, "nothing more is to be said", said);
		files_are(OWN, "C059-Bold.otf C059-Roman.otf");
	}
	CASE("Delete for good, where there's no Trash, and a new font gets known while it asks the second time") {
		choose("P052");
		remove_family(w);
		wait_ms(1500);
		check(!g_strcmp0(asked2, "“P052” can’t be put in the Trash. Delete it for good?"), "the second question", asked2);
		check(!said, "nothing more is to be said", said);
		files_are(OWN, "C059-Bold.otf C059-Roman.otf Z003-MediumItalic.otf");
		check(known("Z003") == 1, "Z003 is to be", "known");
	}
}

static gboolean start(gpointer u)
{
	(void)u;
	if (!wins)
		return G_SOURCE_CONTINUE;
	w = wins->data;
	g_timeout_add(20, on_question, NULL);
	wait_ms(500);
	go();
	fflush(stdout);
	_exit(wrong ? 1 : 0);
}

int main(int argc, char **argv)
{
	which = argv[1];
	argv[1] = argv[0];
	g_timeout_add(50, start, NULL);
	return fontbook_main(argc - 1, argv + 1);
}
