/* SPDX-License-Identifier: GPL-2.0-or-later */
/* guide.h: Guide, G4 Linux's user guide */
#ifndef GUIDE_H
#define GUIDE_H
#include <gtk/gtk.h>
#include "page.h"

#define APP_ID "org.g4linux.Guide"
#define SIZE_NORMAL 11
#define SIZE_LEAST 8
#define SIZE_MOST 24

/* view.c: a page, drawn in a text view */
GtkWidget *view_new(void (*follow)(const char *link));
void view_show(GtkWidget *v, Page *p, const Book *book, double size, const char *found);
void view_go(GtkWidget *v, int block);          /* that block at the top */
int view_place(GtkWidget *v);                   /* where the top of what's seen is, for coming back to it */
void view_go_place(GtkWidget *v, int place);
void view_message(GtkWidget *v, const char *title, const char *text, double size);

/* window.c */
extern GtkApplication *app;
extern gint64 app_started;
void window_show(void);
void window_open(const char *link);             /* "page", "page#heading"; NULL: the first page */
void window_open_for(const char *program);
void window_search(const char *words);
char *window_dump(void);
void window_step(const char *step);
#endif
