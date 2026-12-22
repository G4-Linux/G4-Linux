/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Lathe: G4 Linux's code editor. A window is a project (a folder) or a few loose files:
 * its files at the left, tabs and up to two editors side by side, a terminal below. One
 * process draws every window; a later g4-lathe hands its files over and exits. */
#pragma once
#include "edit.h"
#include "file.h"

#define APP_ID "org.g4linux.Lathe"
#define APP_NAME "Lathe"             /* the name people see: here and in the .desktop file */
#define APP_VERSION "1.0"

extern GtkApplication *app;
extern gint64 app_started;

typedef struct Win Win;
typedef struct Doc Doc;
typedef struct Tree Tree;
typedef struct Git Git;
typedef struct Search Search;
typedef struct Panel Panel;
typedef struct Lsp Lsp;

/* A file (or a comparison) that's open, in one view or two */
struct Doc {
	Win *w;
	char *path;             /* NULL: not saved yet */
	char *name;
	Buf *b;
	Format fmt;
	gboolean exists, asking;
	gint64 mtime;           /* the file's, when read or saved */
	gint64 unread;          /* the file's, when it couldn't be read again: tried once, and said once */
	GPtrArray *views;       /* of View */
	GArray *problems;       /* of Problem */
	GArray *changes;        /* of DiffLine: lines changed since the last commit */
	GArray *diff;           /* of DiffLine: a comparison */
	char *diff_of;          /* ...of this file */
	gboolean diff_staged;
	char *recovery;         /* the unsaved text's copy, without its extension */
	guint recovery_timer, look_timer;
	int lsp_version;        /* 0: the server doesn't know of it */
};

typedef struct {
	Doc *d;
	Edit *e;
	GtkWidget *page;        /* the notebook's child */
	GtkWidget *label, *dot;
} View;

struct Win {
	GtkWindow *win;
	char *root;             /* the project's folder; NULL: loose files */
	GPtrArray *docs;
	GtkWidget *nb[2];       /* the two sides; the second hidden until used */
	int side_on;            /* the side used last */
	GtkWidget *across, *halves, *down;      /* paneds: sidebar | (left | right) / panel */
	GtkWidget *side, *side_stack, *side_tab[3], *stack, *title, *subtitle;
	GtkWidget *b_side, *b_split, *b_panel, *b_run;
	GtkWidget *status, *s_place, *s_lang, *s_indent, *s_enc, *s_problems;
	gint64 said;            /* when win_say last spoke */
	/* the find bar */
	GtkWidget *find, *find_text, *find_with, *find_case, *find_word, *find_regex, *find_count, *find_replace;
	Find *finding;
	/* a file changed on disk */
	GtkWidget *info, *info_label;
	Doc *info_doc;
	Tree *tree;
	Git *git;
	Search *search;
	Panel *panel;
	Lsp *lsp;
	GPtrArray *files;       /* the project's files, from its folder (palette.c) */
	gint64 files_at;
	gboolean files_busy, closing;
	GCancellable *gone;     /* cancelled when the window goes */
	GtkWidget *dragged;     /* the page that has just left a side */
	guint session_timer, find_timer, focus_later, trust_timer;
	gboolean trust_asked;   /* once in a window is enough */
	int still_x, still_y;   /* where the pointer rested when a tab or the palette came under it */
};

/* ---- window.c ---- */
Win *win_new(const char *root);
Win *win_front(void);
void app_open(GFile *f);                /* a file, or a folder: a project */
void app_startup(void);
void app_quit(void);
GList *app_wins(void);
View *win_view(Win *w);                 /* the view in use, or NULL */
void view_focus(View *v);
int text_px(int px);
void tips_rest(Win *w);                 /* the tabs' tips go, until the pointer moves */
View *win_open(Win *w, const char *path, int line, int col, int end_col);  /* line -1: where it was; NULL if it can't */
View *win_show_doc(Win *w, Doc *d);     /* in a tab, made if need be */
Doc *win_find_doc(Win *w, const char *path);
Doc *doc_new(Win *w, const char *name);
void doc_changed_name(Doc *d);
gboolean doc_save(Doc *d);
void doc_look(Doc *d);                  /* its problems, changes: draw them */
void win_status(Win *w);
void wins_look(void);           /* the menus' ticks follow the preferences */
void win_say(Win *w, const char *s);    /* in the status line, until something else is there to say */
void win_check(Win *w);                 /* files changed by other programs */
void win_renamed(Win *w, const char *was, const char *now);     /* a file or folder: its tabs follow */
void win_run(Win *w, const char *action);       /* "win.save"... */
void win_show_side(Win *w, int which);  /* 0 files, 1 search, 2 changes */
void tell(Win *w, const char *what, const char *why);
int ask(Win *w, const char *what, const char *why, ...) G_GNUC_NULL_TERMINATED;        /* label, response... */
extern gboolean ask_wary;               /* the next ask()'s Return means Cancel */
char *ask_text(Win *w, const char *what, const char *ok, const char *start);
char *path_in(const char *root, const char *path);      /* the path within the project, for people to read */
void add_class(GtkWidget *w, const char *c);
GtkWidget *glyph_button(const char *icon, const char *tip, const char *action);

/* The menus' commands, for the palette: label, action, key */
int menu_count(void);
gboolean menu_nth(int i, const char **group, const char **label, const char **action, const char **key);

/* ---- tree.c: the project's files ---- */
GtkWidget *tree_new(Win *w);
void tree_free(Win *w);
void tree_root(Win *w);                 /* the project's folder changed */
void tree_select(Win *w, const char *path);
const char *mark_colour(char m);
void tree_marks(Win *w);                /* git's marks changed */
void tree_command(Win *w, const char *what);    /* "new-file", "new-folder", "rename", "trash" */

/* ---- palette.c: Go to File, and the commands ---- */
void palette_dump(Win *w, GString *s);
gboolean palette_shown(Win *w);
void palette_show(Win *w, const char *start);   /* "": files; ">": commands; ":": a line */
int fuzzy(const char *want, const char *s);     /* how well it matches; -1: not at all */
void files_need(Win *w);                        /* read the list again if it's old */
void files_stale(Win *w);
void list_rows(GtkWidget *list, int h);
int list_row(GtkWidget *list);

/* ---- search.c: Find in Project ---- */
GtkWidget *search_new(Win *w);
void search_free(Win *w);
void search_show(Win *w, const char *text);
const char *search_note(Win *w);

/* ---- git.c ---- */
void git_free(Win *w);
void git_look(Win *w);                  /* read the state again, soon */
char git_mark(Win *w, const char *path);        /* 'M', 'A', 'U', 'D', 'C'... or 0; a folder's: 'M' if anything in it */
GtkWidget *git_new(Win *w);
void git_doc(Doc *d);                   /* the lines changed since the last commit */
void git_diff(Win *w, const char *path, gboolean staged);
void git_counts(Win *w, int *ahead, int *behind);
void git_net(Win *w, const char *what);         /* "push" or "pull" */
void git_branches(Win *w, GtkWidget *from);
const char *git_branch(Win *w);
void git_step(Win *w, const char *what, const char *arg);        /* tests */
void git_dump(Win *w, GString *s);

const char *git_risky(Win *w);           /* the project's settings nobody has said yes to, or NULL */
void git_allow(Win *w, const char *risky);

/* ---- trust.c: may programs that came with the project run? ---- */
gboolean project_trusted(const char *dir);
gboolean project_ask(Win *w, const char *dir);  /* TRUE: yes */
gboolean trust_has(const char *group, const char *dir, const char *what);
void trust_set(const char *group, const char *dir, const char *what);

/* ---- panel.c: the terminal, and tasks ---- */
GtkWidget *panel_new(Win *w);
void panel_free(Win *w);
void panel_show(Win *w, gboolean on);
gboolean panel_shown(Win *w);
void panel_terminal(Win *w);            /* a new shell */
void panel_task(Win *w, const char *id);        /* "build", "run"... */
void panel_menu(Win *w, GtkWidget *from);
gboolean panel_has_focus(Win *w);
gboolean panel_busy(Win *w);
void panel_look(void);                  /* its font or colours changed */
void panel_doc(Doc *d);                 /* the last build's problems in it */
gboolean panel_next(Win *w);            /* the next of those; FALSE if there are none */

/* ---- lsp.c: language servers ---- */
void lsp_free(Win *w);
void lsp_trusted(Win *w);                /* its servers may start */
void lsp_opened(Doc *d);
void lsp_closed(Doc *d);
void lsp_saved(Doc *d);
void lsp_complete(View *v, gboolean asked);
void lsp_definition(View *v);
gboolean lsp_key(View *v, GdkEventKey *k);      /* the list of completions takes it */
void lsp_typed(View *v, gunichar c);
void lsp_moved(View *v);
void lsp_changed(Doc *d);
void lsp_view_gone(View *v);
int lsp_shown(Win *w);                  /* tests: how many completions are listed */

/* ---- session.c: what was open, and what wasn't saved ---- */
void session_save(Win *w);
void session_soon(Win *w);
gboolean session_restore(Win *w);       /* the project's tabs */
gboolean session_start(void);           /* the projects open last time; FALSE if none */
void session_open_list(void);           /* remember which are open now */
char **session_recent(void);
void session_note_recent(const char *root);
void recovery_changed(Doc *d);          /* keep a copy of its text, soon */
void recovery_drop(Doc *d);
int recovery_restore(void);             /* after a crash: how many came back */

/* ---- prefs.c ---- */
typedef struct {
	char *servers;          /* "c=clangd;python=pylsp": language servers, off when empty */
	int width, height, side;
} Prefs;
extern Prefs prefs;
void prefs_load(void);
void prefs_save(void);
void prefs_show(GtkWindow *parent);
