/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Tests of the store, in a folder of their own: make test */
#include <string.h>
#include <glib/gstdio.h>
#include "reminders.h"

static int passes, fails;
#define CHECK(ok, ...) do { if (ok) passes++; else { fails++; g_print("FAIL %s:%d: ", __FILE__, __LINE__); \
	g_print(__VA_ARGS__); g_print("\n"); } } while (0)

/* As the window does: what's changed so far is one step. */
static void turn(void)
{
	while (g_main_context_iteration(NULL, FALSE))
		;
}

static FileUndoResult go(gboolean redo)
{
	g_autofree char *p = NULL;
	FileUndoResult r = rem_undo(redo, &p);
	rem_reload();
	return r;
}

static Reminder *titled(const char *t)
{
	for (guint i = 0; i < rem_reminders()->len; i++)
		if (!strcmp(((Reminder *)rem_reminders()->pdata[i])->title, t))
			return rem_reminders()->pdata[i];
	return NULL;
}

static Reminder *add(List *l, const char *t)
{
	Reminder *r = rem_reminder_new(l, t);
	rem_reminder_save(r);
	turn();
	return r;
}

static void retitle(Reminder *r, const char *t)
{
	g_free(r->title);
	r->title = g_strdup(t);
	rem_reminder_save(r);
}

static void undo_tests(void)
{
	g_print("undo\n");
	List *a = rem_default_list();
	turn();
	rem_undo_start();
	CHECK(go(FALSE) == FILE_UNDO_NONE, "nothing to undo");
	Reminder *r = add(a, "Milk");
	CHECK(go(FALSE) == FILE_UNDO_DONE && !titled("Milk"), "a new one goes");
	CHECK(go(TRUE) == FILE_UNDO_DONE && titled("Milk"), "and is back");
	r = titled("Milk");
	retitle(r, "Oat milk");
	turn();
	CHECK(go(FALSE) == FILE_UNDO_DONE && titled("Milk") && !titled("Oat milk"), "its old title");
	CHECK(go(TRUE) == FILE_UNDO_DONE && titled("Oat milk"), "its new one");

	/* done with its subtask: one step */
	r = titled("Oat milk");
	Reminder *sub = rem_reminder_new(a, "Barista one");
	sub->parent = g_strdup(r->uid);
	rem_reminder_save(sub);
	turn();
	retitle(r, "Oat milk!");        /* (its title first, in the same go: the file twice) */
	r->done = sub->done = TRUE;
	r->done_at = sub->done_at = 1000000;
	rem_reminder_save(r);
	rem_reminder_save(sub);
	turn();
	go(FALSE);
	CHECK(titled("Oat milk") && !titled("Oat milk")->done && !titled("Barista one")->done, "both not done, in one step");

	/* deleted with its subtask */
	rem_reminder_delete(titled("Oat milk"));
	turn();
	CHECK(!titled("Barista one"), "(deleted)");
	go(FALSE);
	CHECK(titled("Oat milk") && titled("Barista one") && titled("Barista one")->parent, "both back, one in the other");

	/* moved to another list, and that list deleted */
	List *b = rem_list_new("Shopping", rem_colours[1]);
	turn();
	rem_reminder_move(titled("Oat milk"), b);
	turn();
	CHECK(titled("Barista one")->list == b, "(moved)");
	rem_list_delete(b);
	turn();
	CHECK(!titled("Oat milk") && rem_lists()->len == 1, "(the list deleted)");
	CHECK(go(FALSE) == FILE_UNDO_DONE && rem_lists()->len == 2 && titled("Oat milk"), "a list deleted is back, with what was in it");
	Reminder *m = titled("Oat milk");
	CHECK(m && !strcmp(m->list->name, "Shopping") && !strcmp(m->list->colour, rem_colours[1]), "with its name and colour");
	go(FALSE);
	CHECK(titled("Oat milk")->list == rem_default_list() && titled("Barista one")->list == rem_default_list(), "moved back");
	go(FALSE);
	CHECK(rem_lists()->len == 1, "the new list gone");
	for (int i = 0; i < 3; i++)
		CHECK(go(TRUE) == FILE_UNDO_DONE, "redo %d", i);
	CHECK(rem_lists()->len == 1 && !titled("Oat milk"), "all of it again");
	for (int i = 0; i < 3; i++)
		go(FALSE);

	/* the arrows of a time: one step */
	r = titled("Oat milk");
	for (int i = 1; i < 6; i++) {
		r->due = 1800000000 + i * 60;
		r->due_time = TRUE;
		rem_undo_tag("info");
		rem_reminder_save(r);
		turn();
	}
	go(FALSE);
	CHECK(titled("Oat milk")->due == 0, "a time set by its arrows, in one step");

	/* changed by another program since */
	r = titled("Oat milk");
	retitle(r, "Soy milk");
	turn();
	g_autofree char *path = g_strdup(r->path), *text = NULL;
	g_file_get_contents(path, &text, NULL, NULL);
	g_autofree char *new = g_strconcat(text, "\r\n", NULL);
	g_file_set_contents(path, new, -1, NULL);
	CHECK(go(FALSE) == FILE_UNDO_CHANGED && titled("Soy milk"), "what something else wrote is left alone");

	for (int i = 0; i < 100; i++) {
		g_autofree char *t = g_strdup_printf("Item %d", i);
		add(rem_default_list(), t);
	}
	int n = 0;
	while (go(FALSE) == FILE_UNDO_DONE)
		n++;
	CHECK(n == 60, "sixty steps kept (%d)", n);
}

static void clear(const char *dir)
{
	GDir *d = g_dir_open(dir, 0, NULL);
	const char *f;
	while (d && (f = g_dir_read_name(d))) {
		g_autofree char *p = g_build_filename(dir, f, NULL);
		if (g_file_test(p, G_FILE_TEST_IS_DIR) && !g_file_test(p, G_FILE_TEST_IS_SYMLINK))
			clear(p);
		else
			g_unlink(p);
	}
	if (d)
		g_dir_close(d);
	g_rmdir(dir);
}

int main(void)
{
	g_autofree char *home = g_dir_make_tmp("reminders-test-XXXXXX", NULL);
	g_setenv("XDG_DATA_HOME", home, TRUE);
	rem_load();
	undo_tests();
	clear(home);
	g_print("%d passed, %d failed\n", passes, fails);
	return fails ? 1 : 0;
}
