/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Undo and Redo: what the last operations did, as steps that take them back.
 *
 * ops.c notes a step for each thing it changes; a job's steps, the last first, undo it.
 * Running them (ops_run_steps) makes the opposite steps, which redo it, and so on. The
 * steps are kept for as long as Files runs, the last twenty operations of every window.
 *
 *   STEP_MOVE A B     what is at A goes to B (a move or a rename, taken back)
 *   STEP_TRASH A      A goes to the Trash (a copy or a new folder, taken back)
 *   STEP_RESTORE A    what went to the Trash from A comes back; INO says which, as
 *                     several items may have come from there
 *   STEP_MKDIR A      the folder A is made (a merge took it away when it was empty)
 *   STEP_RMDIR A      and taken away, if it is empty
 *
 * MOVE and TRASH note which item was put at A, and only ever act on that one: something
 * else may have been saved or copied there since, under the same name.
 */
#include "files.h"

typedef struct {
	GList *steps;
	char *name;     /* "Move of “X”" */
} Deed;

#define KEPT 20

static GList *undos, *redos;    /* Deed, the latest first */
static gboolean running;        /* one at a time: the next depends on how it ends */

Step *step_new(StepKind kind, GFile *a, GFile *b, guint64 ino)
{
	Step *s = g_new0(Step, 1);
	s->kind = kind;
	s->a = g_object_ref(a);
	s->b = b ? g_object_ref(b) : NULL;
	s->ino = ino;
	if (kind == STEP_MOVE || kind == STEP_TRASH)
		s->which = which_item(a);
	return s;
}

static void step_free(gpointer p)
{
	Step *s = p;
	g_object_unref(s->a);
	g_clear_object(&s->b);
	g_free(s);
}

void steps_free(GList *steps)
{
	g_list_free_full(steps, step_free);
}

static void deed_free(gpointer p)
{
	Deed *d = p;
	steps_free(d->steps);
	g_free(d->name);
	g_free(d);
}

static void push(GList **list, GList *steps, const char *name)
{
	if (!steps)
		return;
	Deed *d = g_new0(Deed, 1);
	d->steps = steps;
	d->name = g_strdup(name);
	*list = g_list_prepend(*list, d);
	GList *old = g_list_nth(*list, KEPT);
	if (old) {
		old->prev->next = NULL;
		old->prev = NULL;
		g_list_free_full(old, deed_free);
	}
}

/* An operation is done: it can be undone, and what was undone before can't be redone.
 * Takes STEPS and NAME. */
void undo_push(GList *steps, char *name)
{
	push(&undos, steps, name);
	g_list_free_full(redos, deed_free);
	redos = NULL;
	g_free(name);
	files_menus_undo();
}

/* What Undo (or Redo) would act on, or NULL. */
const char *undo_label(gboolean redo)
{
	GList *l = redo ? redos : undos;
	return l && !running ? ((Deed *)l->data)->name : NULL;
}

void undo_run(GtkWindow *parent, gboolean redo)
{
	GList **list = redo ? &redos : &undos;
	if (running || !*list) {
		if (!ops_test_mode)
			gdk_display_beep(gdk_display_get_default());
		return;
	}
	Deed *d = (*list)->data;
	*list = g_list_delete_link(*list, *list);
	running = TRUE;
	ops_run_steps(parent, g_steal_pointer(&d->steps), d->name, redo);
	deed_free(d);
	files_menus_undo();
}

/* It has run: STEPS are its opposite. */
void undo_done(gboolean redo, GList *steps, const char *name)
{
	running = FALSE;
	push(redo ? &undos : &redos, steps, name);
	files_menus_undo();
}
