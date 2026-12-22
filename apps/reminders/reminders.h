/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Reminders: G4 Linux's reminders, in the spirit of the Mac's: lists with colours, the
 * smart lists (Today, Scheduled, All, Flagged), and reminders with a due date and
 * time, notes, a priority, a flag and subtasks.
 *
 * They're kept as iCalendar to-dos (VTODO), one file each, in a folder for each list
 * under ~/.local/share/g4linux/reminders, the "vdir" layout that calendar programs
 * and CalDAV sync tools (vdirsyncer) read and write: each folder has its name in
 * "displayname" and its colour in "color". G4 Linux's Calendar can share them, and a
 * sync with iCloud or Fastmail can carry them later.
 *
 * g4-reminders --daemon, started with the session, says when each is due, through the
 * desktop's notifications (org.freedesktop.Notifications). */
#pragma once

#include <gio/gio.h>
#include "fileundo.h"

#define REMINDERS_APP_ID "org.g4linux.Reminders"
#define REMINDERS_VERSION "1.0"

/* ---- The store: store.c (GLib only: the daemon has no windows) ---- */

typedef struct List List;
typedef struct Reminder Reminder;

struct List {
	char *id;               /* its folder's name */
	char *dir;
	char *name;
	char *colour;           /* "#rrggbb" */
};

struct Reminder {
	List *list;
	char *uid, *path;
	gpointer cal;           /* the file's icalcomponent: what Reminders doesn't use is kept */
	char *title, *notes;
	gint64 due;             /* seconds since 1970, local; 0 for none */
	gboolean due_time;      /* with a time of day; else the day only */
	gboolean done;
	gint64 done_at;
	int priority;           /* iCalendar's: 0 none, 1 high, 5 medium, 9 low */
	gboolean flagged;
	char *repeat;           /* an iCalendar rule ("FREQ=WEEKLY"), or NULL; it needs a due date */
	char *parent;           /* the uid of the reminder it's a subtask of, or NULL */
	gint64 created;
	gint64 stamp;           /* the file's, when last read or written */
	gboolean unsaved;       /* new, and not yet written */
	gboolean failed;        /* its last change couldn't be written: it's only here */
};

/* The colours a list can have: the G4's rainbow, and two quieter ones. */
extern const char *const rem_colours[];
extern const char *const rem_colour_names[];
#define N_COLOURS 8

const char *rem_root(void);
void rem_load(void);
GPtrArray *rem_lists(void);           /* List*: "Reminders" first, then by name */
GPtrArray *rem_reminders(void);       /* Reminder*: every one, oldest first */
List *rem_list_by_id(const char *id);
Reminder *rem_find(const char *uid);
List *rem_default_list(void);           /* "Reminders", made if there are no lists */
List *rem_list_new(const char *name, const char *colour);
void rem_list_rename(List *l, const char *name);
void rem_list_set_colour(List *l, const char *colour);
void rem_list_delete(List *l);
Reminder *rem_reminder_new(List *l, const char *title);
gboolean rem_reminder_save(Reminder *r);
extern void (*rem_not_saved)(void);           /* called when one can't be written (the window says so) */
/* Done: TRUE if it repeats, and so is now due its next time (this one is kept, completed, on its own). */
gboolean rem_reminder_complete(Reminder *r);
void rem_reminder_delete(Reminder *r);        /* its subtasks too */
void rem_reminder_move(Reminder *r, List *to);
GPtrArray *rem_subtasks(Reminder *r);         /* Reminder*, unowned */
/* Read again what's changed on disk (another program, the daemon): TRUE if anything has.
 * It frees reminders that have gone: call it when nothing holds one. */
gboolean rem_reload(void);
/* Call back (on the main loop, after a moment's quiet) when the files change; the
 * callback calls rem_reload() when it's ready to. */
void rem_watch(GCallback changed, gpointer data);

/* Undo: from rem_undo_start() on (the window's only: the daemon and Calendar don't), what's changed in one go
 * can be undone in one go. rem_undo_tag(): the next change, soon after another of the same tag in the same
 * file, is one with it (a time being set by its arrows). After FILE_UNDO_DONE the files have changed: call
 * rem_reload(). path: the reminder's file that was put back or changed, or NULL. */
void rem_undo_start(void);
void rem_undo_tag(const char *tag);
FileUndoResult rem_undo(gboolean redo, char **path);

/* When to say a reminder is due: its time, or 9 in the morning of its day. 0: never. */
gint64 reminder_alarm(Reminder *r);
gboolean reminder_is_today(Reminder *r);        /* due today, or before and not done */
gboolean reminder_overdue(Reminder *r);
/* "Today, 3:00 pm", "Tomorrow", "Fri 19 Dec 2026, 9:30 am"... */
char *reminder_due_text(Reminder *r);

/* How often: the choices offered, and any other rule (from another program, kept as it is). */
typedef enum {
	REPEAT_NEVER, REPEAT_DAY, REPEAT_WEEKDAY, REPEAT_WEEK, REPEAT_TWO_WEEKS, REPEAT_MONTH, REPEAT_YEAR, REPEAT_OTHER,
} Repeat;
extern const char *const rem_repeat_names[];
Repeat rem_repeat_of(const char *rule);
char *rem_repeat_rule(Repeat how, gint64 due);  /* the 31st monthly: the last day of shorter months */

/* ---- Saying when they're due: alerts.c (also a library: see reminder-alerts.h) ---- */

#include "reminder-alerts.h"

/* ---- The window: window.c ---- */

int reminders_app_run(int argc, char **argv);
