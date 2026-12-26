// SPDX-License-Identifier: GPL-2.0-or-later
// Files asks before it empties the Trash, deletes something for good, changes a name's extension on the Desktop or opens many things at once. Here the
// files change while the question is up: what's done then is done to what was asked about, and to nothing else. The whole program runs (its main() is
// files_main here); one case for each run. By files-ask-changed.sh.
#include "window.c"
#include <glib/gstdio.h>

int files_main(int argc, char **argv);
static const char *work, *home, *which;         /* the folder shown, the home folder, and the case */
static Win *w;
static int wrong, questions;
static gint64 answered;
static char *asked, *said;                      /* the question, and what was said after it */
static const char *meanwhile;                   /* a command for while the question is up */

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

/* The first question: MEANWHILE happens, Files sees it, then yes. Whatever comes after that is noted and closed (the same question again: yes). */
static gboolean on_question(gpointer u)
{
	(void)u;
	static gint64 since;
	g_autoptr(GList) tops = gtk_window_list_toplevels();
	for (GList *l = tops; l; l = l->next) {
		if (!GTK_IS_MESSAGE_DIALOG(l->data) || !gtk_widget_get_visible(l->data))
			continue;
		GtkDialog *d = GTK_DIALOG(l->data);
		g_autofree char *t = NULL, *more = NULL;
		g_object_get(d, "text", &t, "secondary-text", &more, NULL);
		int yes = gtk_dialog_get_widget_for_response(d, GTK_RESPONSE_ACCEPT) ? GTK_RESPONSE_ACCEPT : GTK_RESPONSE_OK;
		if (!asked || (!since && !strcmp(t, asked))) {
			if (!asked) {
				asked = g_strdup(t);
				since = g_get_monotonic_time();
				if (meanwhile && system(meanwhile) != 0)
					check(FALSE, "this is to work", meanwhile);
			} else
				gtk_dialog_response(d, yes);
			questions++;
		} else if (since && g_get_monotonic_time() - since > (g_getenv("SANITIZE") ? 5000000 : 1500000)) {
			since = 0;
			answered = g_get_monotonic_time();
			gtk_dialog_response(d, yes);
		} else if (!since) {
			said = g_strdup_printf("%s %s", t, more ? more : "");
			gtk_dialog_response(d, GTK_RESPONSE_CLOSE);
		}
		break;
	}
	return G_SOURCE_CONTINUE;
}

/* Until it's answered, and what was said yes to is done. */
static void done(void)
{
	for (gint64 end = g_get_monotonic_time() + 30000000; !answered && g_get_monotonic_time() < end; )
		wait_ms(20);
	wait_ms(2000);
}

static int by_name(gconstpointer a, gconstpointer b) { return strcmp(*(char *const *)a, *(char *const *)b); }
static void folder_has(const char *dir, const char *want)
{
	g_autofree char *p = g_build_filename(home, dir, NULL);
	GDir *d = g_dir_open(p, 0, NULL);
	g_autoptr(GPtrArray) a = g_ptr_array_new_with_free_func(g_free);
	for (const char *n; d && (n = g_dir_read_name(d)); ) {
		g_autofree char *f = g_build_filename(p, n, NULL), *has = NULL;
		g_file_get_contents(f, &has, NULL, NULL);
		g_ptr_array_add(a, g_strdup_printf("%s (%s)", n, has ? g_strstrip(has) : "a folder"));
	}
	if (d)
		g_dir_close(d);
	g_ptr_array_sort(a, by_name);
	g_ptr_array_add(a, NULL);
	g_autofree char *is = g_strjoinv(", ", (char **)a->pdata), *what = g_strdup_printf("%s is to have “%s”, has", dir, want);
	check(!strcmp(is, want), what, is);
}

#define TRASH ".local/share/Trash/files"
static void menu_bar(const char *action) { g_action_group_activate_action(G_ACTION_GROUP(w->window), action, NULL); }
static void is_asked(const char *want) { check(!g_strcmp0(asked, want), "the question", asked); }
static void is_said(const char *want) { check(want ? said && strstr(said, want) : !said, want ? want : "nothing is to be said after it", said); }

static void choose(const char *names)
{
	g_auto(GStrv) n = g_strsplit(names, ", ", -1);
	GList *l = NULL;
	for (char **k = n; *k; k++) {
		g_autofree char *p = g_build_filename(work, *k, NULL);
		l = g_list_append(l, g_file_new_for_path(p));
	}
	win_select_files(w, l, TRUE);
	g_list_free_full(l, g_object_unref);
	wait_ms(300);
	GList *sel = win_selected(w);
	check(g_list_length(sel) == g_strv_length(n), "to begin with they're to be chosen", names);
	g_list_free(sel);
}

/* The Desktop's own window, with NAME chosen and TEXT typed as its name, and Return. */
static GtkWidget *entry_in(GtkWidget *x)
{
	if (GTK_IS_ENTRY(x) && gtk_widget_get_mapped(x))
		return x;
	GtkWidget *found = NULL;
	g_autoptr(GList) kids = GTK_IS_CONTAINER(x) ? gtk_container_get_children(GTK_CONTAINER(x)) : NULL;
	for (GList *k = kids; k && !found; k = k->next)
		found = entry_in(k->data);
	return found;
}

static void rename_on_desktop(const char *name, const char *text)
{
	extern Desktop *desktop_now(void);
	Desktop *d = desktop_now();
	check(d != NULL, "there's to be", "a Desktop");
	if (!d)
		return;
	g_autofree char *p = g_build_filename(home, "Desktop", name, NULL);
	GList *one = g_list_prepend(NULL, g_file_new_for_path(p));
	desk_select_files(d, one);
	g_list_free_full(one, g_object_unref);
	wait_ms(100);
	desk_rename(d);
	GtkWidget *en = NULL;
	g_autoptr(GList) tops = gtk_window_list_toplevels();
	for (GList *l = tops; l && !en; l = l->next)
		en = gtk_widget_get_visible(l->data) ? entry_in(l->data) : NULL;
	check(en != NULL, "there's to be", "a field for the name");
	if (!en)
		return;
	gtk_entry_set_text(GTK_ENTRY(en), text);
	g_signal_emit_by_name(en, "activate");
	done();
}

#define CASE(name) if (!strcmp(which, name))
static void go(void)
{
	CASE("Empty Trash") {
		menu_bar("empty-trash");
		done();
		is_asked("Are you sure you want to permanently erase the items in the Trash?");
		is_said(NULL);
		folder_has(TRASH, "");
		folder_has(".local/share/Trash/info", "");
	}
	CASE("Empty Trash, and something goes there while it asks") {
		meanwhile = "gio trash \"$HOME/Work/late.txt\"";
		menu_bar("empty-trash");
		done();
		is_asked("Are you sure you want to permanently erase the items in the Trash?");
		is_said(NULL);
		folder_has(TRASH, "late.txt (late)");
	}
	CASE("Empty Trash, and another of a name that was there goes there while it asks") {
		meanwhile = "T=\"$HOME/.local/share/Trash\"; mv \"$T/files/gone1.txt\" \"$HOME/back.txt\" && rm \"$T/info/gone1.txt.trashinfo\" && sleep 1.1 && "
			    "gio trash \"$HOME/Work/again/gone1.txt\"";
		menu_bar("empty-trash");
		done();
		folder_has(TRASH, "gone1.txt (another)");
	}
	CASE("Empty Trash, without the warning") {
		prefs.warn_trash = FALSE;
		menu_bar("empty-trash");
		wait_ms(2500);
		is_asked(NULL);
		folder_has(TRASH, "");
	}
	CASE("Delete Immediately") {
		choose("alpha.txt, Harbour");
		menu_bar("delete-now");
		done();
		is_asked("Are you sure you want to delete the 2 items?");
		is_said(NULL);
		folder_has("Work", "again (a folder), bravo.txt (bravo), late.txt (late), many (a folder), other (other)");
	}
	CASE("Delete Immediately, and more is written to it while it asks") {
		choose("alpha.txt");
		meanwhile = "echo more >> \"$HOME/Work/alpha.txt\"";
		menu_bar("delete-now");
		done();
		is_said(NULL);
		folder_has("Work", "Harbour (a folder), again (a folder), bravo.txt (bravo), late.txt (late), many (a folder), other (other)");
	}
	CASE("Delete Immediately, and another file has the name by the answer") {
		choose("alpha.txt, bravo.txt");
		meanwhile = "mv \"$HOME/Work/other\" \"$HOME/Work/alpha.txt\"";
		menu_bar("delete-now");
		done();
		is_said("isn’t the same item any more");
		folder_has("Work", "Harbour (a folder), again (a folder), alpha.txt (other), late.txt (late), many (a folder)");
	}
	CASE("Delete Immediately, and another folder has the name by the answer") {
		choose("Harbour");
		meanwhile = "mv \"$HOME/Work/Harbour\" \"$HOME/Moved\" && mkdir \"$HOME/Work/Harbour\" && echo mine > \"$HOME/Work/Harbour/mine\"";
		menu_bar("delete-now");
		done();
		is_said("isn’t the same item any more");
		folder_has("Work/Harbour", "mine (mine)");
	}
	CASE("Delete Immediately, and it has gone by the answer") {
		choose("alpha.txt");
		meanwhile = "rm \"$HOME/Work/alpha.txt\"";
		menu_bar("delete-now");
		done();
		is_said("couldn’t be deleted");
	}
	CASE("Delete Immediately in the Trash, and another of the name is there by the answer") {
		GFile *t = g_file_new_for_uri("trash:///"), *g = g_file_get_child(t, "gone1.txt");
		win_go(w, t, TRUE, NULL);
		wait_ms(1500);
		GList *one = g_list_prepend(NULL, g);
		win_select_files(w, one, TRUE);
		wait_ms(300);
		GList *sel = win_selected(w);
		check(g_list_length(sel) == 1, "to begin with it's to be chosen", "gone1.txt");
		g_list_free(sel);
		meanwhile = "T=\"$HOME/.local/share/Trash\"; mv \"$T/files/gone1.txt\" \"$HOME/back.txt\" && rm \"$T/info/gone1.txt.trashinfo\" && sleep 1.1 && "
			    "gio trash \"$HOME/Work/again/gone1.txt\"";
		menu_bar("delete-now");
		done();
		is_asked("Are you sure you want to delete “gone1.txt”?");
		is_said("isn’t the same item any more");
		folder_has(TRASH, "gone1.txt (another), gone2.txt (gone2)");
	}
	CASE("A name on the Desktop, with another extension") {
		rename_on_desktop("plan.txt", "plan.log");
		is_asked("Are you sure you want to change the extension from “.txt” to “.log”?");
		check(questions == 1, "it's to be asked", questions > 1 ? "once, not again" : "once");
		folder_has("Desktop", "chart.txt (chart), list.txt (list), plan.log (plan)");
	}
	CASE("A name on the Desktop, and a file comes there while it asks") {
		meanwhile = "echo new > \"$HOME/Desktop/new.txt\"";
		rename_on_desktop("plan.txt", "plan.log");
		folder_has("Desktop", "chart.txt (chart), list.txt (list), new.txt (new), plan.log (plan)");
	}
	CASE("A name on the Desktop, and many files come there while it asks") {
		meanwhile = "for i in 1 2 3 4 5 6 7 8; do echo $i > \"$HOME/Desktop/new$i\"; done; sleep .5; rm \"$HOME/Desktop/new5\"";
		rename_on_desktop("plan.txt", "plan.log");
		folder_has("Desktop", "chart.txt (chart), list.txt (list), new1 (1), new2 (2), new3 (3), new4 (4), new6 (6), new7 (7), new8 (8), plan.log (plan)");
	}
	CASE("Fourteen files opened") {
		choose("doc01.txt, doc02.txt, doc03.txt, doc04.txt, doc05.txt, doc06.txt, doc07.txt, doc08.txt, doc09.txt, doc10.txt, doc11.txt, doc12.txt, doc13.txt, doc14.txt");
		menu_bar("open");
		done();
		is_asked("Are you sure you want to open 14 items?");
		folder_has("opened", "doc01.txt (1), doc02.txt (1), doc03.txt (1), doc04.txt (1), doc05.txt (1), doc06.txt (1), doc07.txt (1), doc08.txt (1), "
				     "doc09.txt (1), doc10.txt (1), doc11.txt (1), doc12.txt (1), doc13.txt (1), doc14.txt (1)");
	}
	CASE("Fourteen files opened, and some go while it asks") {
		choose("doc01.txt, doc02.txt, doc03.txt, doc04.txt, doc05.txt, doc06.txt, doc07.txt, doc08.txt, doc09.txt, doc10.txt, doc11.txt, doc12.txt, doc13.txt, doc14.txt");
		meanwhile = "cd \"$HOME/Work/many\" && rm doc0[1-6].txt && for i in 1 2 3 4 5 6 7 8 9; do echo $i > not$i.txt; done";
		menu_bar("open");
		done();
		is_asked("Are you sure you want to open 14 items?");
		folder_has("opened", "doc07.txt (1), doc08.txt (1), doc09.txt (1), doc10.txt (1), doc11.txt (1), doc12.txt (1), doc13.txt (1), doc14.txt (1)");
	}
}

static gboolean start(gpointer u)
{
	(void)u;
	if (!windows || !((Win *)windows->data)->loader || !((Win *)windows->data)->loader->loaded)
		return G_SOURCE_CONTINUE;
	w = windows->data;
	g_timeout_add(20, on_question, NULL);
	wait_ms(900);
	go();
	if (g_getenv("SAY"))
		g_print("     asked %d times: %s; said: %s\n", questions, asked ? asked : "nothing", said ? said : "nothing");
	fflush(stdout);
	_exit(wrong ? 1 : 0);
}

int main(int argc, char **argv)
{
	if (argc != 4)
		return 2;
	work = argv[1], home = argv[2], which = argv[3];
	g_timeout_add(50, start, NULL);
	char *args[] = {"g4-files", strstr(which, "Desktop") ? "--daemon" : argv[1], strstr(which, "Desktop") ? argv[1] : NULL, NULL};
	return files_main(args[2] ? 3 : 2, args);
}
