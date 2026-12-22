/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A PDF, read by MuPDF on a thread of its own (pdfdoc.c). The window (pdfwin.c) never
 * touches MuPDF: it asks for pages at a scale, and paints what comes back. Everything
 * the thread sends comes to the hooks in the main loop. Coordinates on a page are in
 * points from its top left, as the page is shown (turned, if the page is). */
#pragma once

#include <gtk/gtk.h>
#include "markup.h"

typedef struct Doc Doc;

enum { WANT_VIEW, WANT_THUMB, N_WANTS };

typedef struct {
	char *title;
	int page, depth;
} OutlineItem;

typedef struct {
	void (*opened)(gpointer data, int pages, double w, double h, const char *error, gboolean password);
	/* Page sizes, as they're found: n pairs of width and height from first. */
	void (*sizes)(gpointer data, int first, int n, const float *wh);
	/* A page drawn, with every change up to that number in it. */
	void (*rendered)(gpointer data, int page, int kind, double scale, cairo_surface_t *s, guint change);
	void (*outline)(gpointer data, GPtrArray *items);
	/* Search: the hits on a page (quads: 8 floats each), or done with finished. */
	void (*found)(gpointer data, int id, int page, int nquads, const float *quads, int hits, gboolean finished);
	void (*selected)(gpointer data, int page, int nquads, const float *quads, char *text);
	/* A page looks different (an annotation, a turn, a crop): its pictures are old. */
	void (*changed)(gpointer data, int page, double w, double h);
	/* A change that came to nothing: error says why (NULL: an undo of one that had itself come to nothing). */
	void (*refused)(gpointer data, guint change, const char *error);
	/* Saved, with every change up to that number in it (or not, and why); copy: its name, if it was a copy. */
	void (*saved)(gpointer data, gboolean ok, guint change, const char *copy, const char *error);
} DocHooks;

Doc *doc_open(const char *path, const DocHooks *hooks, gpointer data);
void doc_close(Doc *d);
gboolean doc_same_file(Doc *d);                 /* is the file on the disk still the one read (or saved) here? */
void doc_password(Doc *d, const char *password);
/* The pages wanted at a scale, most wanted first; replaces the last list of that kind. */
void doc_want(Doc *d, int kind, const int *pages, int n, double scale);
void doc_search(Doc *d, const char *needle, int from, int id);   /* NULL: stop */
void doc_select(Doc *d, int page, double ax, double ay, double bx, double by, gboolean copy);
/* Changes. Each has a number, one up from the last, given back here; the thread makes it when it gets to it, which is
 * seconds later if it's drawing a page and the Mac is slow. So what isn't saved yet is known by the numbers, at once,
 * not by what the thread has said so far. (For a document that has opened.) */
guint doc_annot(Doc *d, const MkShape *s);
/* The highlighter, from a to b: the text there highlighted, or where there's none the stroke itself (s). */
guint doc_highlight(Doc *d, const MkShape *s, double ax, double ay, double bx, double by);
guint doc_undo(Doc *d, guint change);           /* the last one still standing */
guint doc_rotate(Doc *d, int page, int quarters);
guint doc_crop(Doc *d, int page, double x0, double y0, double x1, double y1);
guint doc_changes(Doc *d);                      /* the last one asked for (0: none yet) */
/* Everything asked for so far, saved: into the file itself (NULL), or as a copy. The program stays until it's
 * done, and a save asked for is done even if the window has gone. */
void doc_save(Doc *d, const char *copy);
/* For printing, in the main loop: the page drawn at scale, waiting for it. */
cairo_surface_t *doc_render_now(Doc *d, int page, double scale);
