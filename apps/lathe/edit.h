/* SPDX-License-Identifier: GPL-2.0-or-later */
/* edit.h: the editor: a Buf drawn as a grid of fixed-width characters, only the lines on
 * screen. Any number of Edits can show one Buf (split view). It scrolls by copying what
 * stays (gdk_window_scroll, which G4 Linux's GTK does with XCopyArea), and draws each frame's
 * text with one request for each colour, whatever the number of words. */
#pragma once
#include <gtk/gtk.h>
#include "syntax.h"

#define EDIT_TYPE (edit_get_type())
G_DECLARE_FINAL_TYPE(Edit, edit, LATHE, EDIT, GtkWidget)

typedef struct { Pos at, anchor; int want; } Caret;     /* want: the column Up and Down aim for, in cells; -1 none */

/* A problem in the text (a compiler's or a language server's) */
typedef struct {
	Pos a, z;
	int severity;           /* 1 error, 2 warning, 3 and 4 remarks */
	int from;               /* 0 a build, 1 a language server */
	char *text;
} Problem;

/* A line of a comparison: its kind and its numbers in the old file and the new */
typedef struct { char kind; int was, now; } DiffLine;      /* kind: ' ', '+', '-', '@' */

/* How every editor looks and behaves (prefs.c) */
typedef struct {
	char *font;
	int size;               /* points */
	int tab;                /* a tab's width, and the indent where a file doesn't show its own */
	gboolean numbers, pairs, folding, spaces, wrap;         /* line numbers; close brackets; fold arrows; Tab gives spaces in new files; long lines go on below */
} EditLook;
extern EditLook edit_look;
void edit_look_changed(void);

GtkWidget *edit_new(Buf *b);
Buf *edit_buf(Edit *e);
/* Signals: "moved" (the cursor or selection), "typed" (guint: the character just typed),
 * "definition" (Shift-Command-click), "context" (GdkEvent*: the menu asked for). */

/* "undo", "comment", "line-up"...: the list is in edit.c. FALSE if there's no such command. */
gboolean edit_command(Edit *e, const char *what);
void edit_goto(Edit *e, int line, int col, int end_col);        /* in the middle if it wasn't showing; end_col -1: none */
void edit_select(Edit *e, Pos a, Pos z);
Caret edit_cursor(Edit *e);
int edit_cursors(Edit *e);
char *edit_selection(Edit *e);          /* NULL if nothing is selected */
Pos edit_word_start(Edit *e);
void edit_insert(Edit *e, const char *text);
void edit_type(Edit *e, const char *character);  /* as if typed */
void edit_replace(Edit *e, Pos a, Pos z, const char *text);
gboolean edit_rect_at(Edit *e, Pos p, GdkRectangle *r);
Pos edit_pos_at(Edit *e, double x, double y);
/* access.c: what a screen reader sees */
GType edit_access_get_type(void);
void edit_set_access(Edit *e, AtkObject *o);
void edit_access_changed(AtkObject *o, Pos a, const char *gone, int gone_len, const char *text, int len);
void edit_access_moved(AtkObject *o);
void edit_set_find(Edit *e, const Find *f);     /* mark its matches; the caller keeps it */
void edit_set_problems(Edit *e, GArray *problems);      /* of Problem; the caller keeps it */
void edit_set_diff(Edit *e, GArray *lines);             /* of DiffLine; the caller keeps it */
void edit_set_changes(Edit *e, GArray *changes);        /* of DiffLine: `now` and kind '+', '~', '-', for the gutter */
int edit_indent(Edit *e);               /* 0: tabs */
void edit_set_indent(Edit *e, int n);
char *edit_wrap_test(Edit *e, int n);
int edit_top(Edit *e);                  /* the first line showing */
void edit_set_top(Edit *e, int line);
GArray *edit_folds(Edit *e);            /* of int: folded lines, to remember; free it */
void edit_fold_line(Edit *e, int line);
gboolean edit_dark(void);
extern guint edit_frames, edit_lines_drawn;     /* for measuring */
