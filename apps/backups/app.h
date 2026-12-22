/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Backups (g4-backups): the window of g4-backup, which does the work (engine.h). */
#pragma once
#include <gtk/gtk.h>

#define RUN_DIR_REAL "/run/g4-backup"
#define STATE_DIR_REAL "/var/lib/g4linux/backup"

/* ---- client.c: asking g4-backup ---- */
typedef void (*EngineDone)(int status, const char *out, const char *err, gpointer u);
/* Runs g4-backup ARGS (as root, through pkexec, if root is said), and says how it went. line: each line it says
 * as it says it (or NULL). */
typedef void (*EngineLine)(const char *line, gpointer u);
void engine_ask(gboolean root, const char *const *args, EngineLine line, EngineDone done, gpointer u);

const char *reason(const char *err);                     /* what g4-backup said was wrong, for a person */
char *restore_reason(int st, const char *out, const char *err);    /* the same, and how much room there'd have to be */
#define CLOCK_WRONG 1767225600                             /* 2026: a backup dated before it was made with the clock wrong */
GHashTable *keys_parse(const char *text);
const char *key(GHashTable *k, const char *name);          /* "" if it isn't there */
gint64 key_num(GHashTable *k, const char *name);
char *name_escape(const char *raw);
void name_unescape(char *s);

typedef struct {
	char *name;             /* 000012_2026-12-22_10-15-00 */
	gint64 time;
	int problems, damaged;
} Snapshot;

/* The backups, open for reading as long as it's kept: at root/NAME/home/LOGIN */
typedef struct _Browse Browse;
typedef void (*BrowseReady)(Browse *b, const char *error, gpointer u);
Browse *browse_open(BrowseReady ready, gpointer u);
void browse_close(Browse *b);
const char *browse_unlinked(Browse *b);                    /* "LOGIN:NUMBER" of older backups that may be theirs, or NULL */
GPtrArray *browse_snaps(Browse *b);                        /* Snapshot*, newest first */
char *browse_path(Browse *b, const char *snap, const char *rel);
char *missing_words(const char *out);                      /* restore's "missing" lines, for a person; or NULL */

/* ---- app.c ---- */
extern GtkApplication *app;
extern GtkWindow *win;
extern GHashTable *status;
GtkWidget *label(const char *text, const char *cls, gboolean wrap);
void add_class(GtkWidget *w, const char *cls);
void tell(const char *what, const char *why);
/* A question with up to three answers (the last is the one Return means); GTK_RESPONSE_CANCEL, or 1, 2... */
int ask(const char *what, const char *why, const char *const *answers, gboolean destructive);
int ask_or(const char *no, const char *what, const char *why, const char *const *answers, gboolean destructive);   /* with other words for Cancel */
void ask_withdraw(void);                                   /* the question that's being asked has no point any more */
char *when_words(gint64 t);                                /* "Today at 10:15 am" */
void say_status(const char *text);
void offer_link(const char *login_number);                 /* are those older backups theirs? */
void toolbar_browse(gboolean browsing);

/* ---- look.c: browsing by date, preview, restoring ---- */
GtkWidget *look_new(void);
void look_open(const char *snap);                          /* a backup's name */
void look_go(const char *rel);
void look_find(const char *rel);                           /* its folder, with it chosen */
void look_session(Browse *b);                              /* NULL: closed */
void look_restore(gboolean elsewhere);
void look_restore_all(void);
gboolean look_closing(void);                               /* the window's to be closed: TRUE if it has to stay */
void look_up(void);
void look_hidden(gboolean show);
gboolean look_chosen(void);
GtkWidget *look_list(void);
void look_say(void);                                       /* (tests) */
