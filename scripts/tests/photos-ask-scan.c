// SPDX-License-Identifier: GPL-2.0-or-later
// Photos: a question about deleting is on the screen while new pictures come into the library, which is read again each fifty of them. What's deleted
// then is what was asked about, and nothing else. The whole program runs (its main() is photos_main here). One case for each run. By photos-ask-scan.sh.
#include "window.c"

int photos_main(int argc, char **argv);
static const char *which, *asked;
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

/* A question is answered with yes once every new picture is in the library. */
static gboolean on_question(gpointer u)
{
	(void)u;
	static int after;
	g_autoptr(GList) tops = gtk_window_list_toplevels();
	for (GList *l = tops; l; l = l->next)
		if (GTK_IS_MESSAGE_DIALOG(l->data) && gtk_widget_get_visible(l->data)) {
			if (!asked) {
				g_object_get(l->data, "text", &asked, NULL);
				if (g_strcmp0(which, "An ordinary Delete, and nothing comes in"))
					g_spawn_command_line_sync("sh -c 'mv \"$G4_PHOTOS_ROOT\"/../new/* \"$G4_PHOTOS_ROOT\"/'", NULL, NULL, NULL, NULL);
				scan_start();
			} else if (!scan_running() && ++after > 5) {
				after = 0;
				gtk_dialog_response(GTK_DIALOG(l->data), GTK_RESPONSE_ACCEPT);
			}
		}
	return G_SOURCE_CONTINUE;
}

static void choose(const char *name)
{
	g_autoptr(GPtrArray) one = g_ptr_array_new();
	for (guint i = 0; i < shown->len; i++)
		if (g_str_has_prefix(photo_name(shown->pdata[i]), name))
			g_ptr_array_add(one, shown->pdata[i]);
	check(one->len > 0, "it's to be there to begin with", name);
	grid_select_these(grid, one);
}

static int files_in(const char *dir, const char *begins)
{
	int n = 0;
	const char *f;
	g_autoptr(GDir) d = g_dir_open(dir, 0, NULL);
	while (d && (f = g_dir_read_name(d)))
		n += g_str_has_prefix(f, begins);
	return n;
}

static void there_are(const char *what, int is, int want)
{
	g_autofree char *w = g_strdup_printf("%s: %d are to be there, not", what, want), *got = g_strdup_printf("%d", is);
	check(is == want, w, got);
}

static void act_on(const char *what) { g_action_group_activate_action(G_ACTION_GROUP(app), "do", g_variant_new_string(what)); }

static gboolean start(gpointer u)
{
	(void)u;
	if (!main_window || !library || library->len < 30 || scan_running())
		return G_SOURCE_CONTINUE;
	wait_ms(400);
	g_timeout_add(20, on_question, NULL);
	g_autofree char *trash = g_build_filename(g_get_user_data_dir(), "Trash", "files", NULL);
	/* three are in Recently Deleted to begin with */
	for (int i = 0; i < 3; i++) {
		g_autofree char *name = g_strdup_printf("gone%d", i), *t = NULL;
		choose(name);
		g_autoptr(GPtrArray) one = grid_selection(grid);
		Photo *p = one->pdata[0];
		g_autoptr(GFile) f = g_file_new_for_path(p->path);
		g_file_trash(f, NULL, NULL);
		t = trash_name_of(p->path);
		db_set_deleted(p->id, t, 1797000000 + i);
	}
	window_library_changed();
	wait_ms(300);
	there_are("in the Trash to begin with", files_in(trash, "gone"), 3);
#define CASE(name) if (!strcmp(which, name))
	int kept = 30, gone = 3, more = 200;
	CASE("Delete All in Recently Deleted") {
		source = S_DELETED;
		show_source();
		on_link(grid, 1);
		gone = 0;
	}
	CASE("Delete for Good, one of them") {
		source = S_DELETED;
		show_source();
		choose("gone1");
		act_on("forget");
		gone = 2;
	}
	CASE("An ordinary Delete") {
		choose("old07");
		act_on("delete");
		kept = 29;
		there_are("moved to the Trash", files_in(trash, "old07"), 1);
	}
	CASE("An ordinary Delete, and nothing comes in") {
		choose("old07");
		act_on("delete");
		kept = 29;
		more = 0;
		there_are("moved to the Trash", files_in(trash, "old07"), 1);
	}
	wait_ms(500);
	check(asked != NULL, "nothing was asked", "");
	there_are("the photos of before", files_in(library_root(), "old"), kept);
	there_are("the new ones", files_in(library_root(), "new"), more);
	there_are("in the Trash of those in Recently Deleted", files_in(trash, "gone"), gone);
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
