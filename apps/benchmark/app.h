/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Benchmark's window (g4-benchmark). It measures nothing itself: g4-bench does, as a program of its own. */
#ifndef APP_H
#define APP_H
#include <gtk/gtk.h>
#include "json.h"

enum group { PROCESSOR, MEMORY, ALTIVEC_, SYSTEM, DISK_, GROUPS };
extern const char *const group_names[GROUPS];
struct plain { enum group group; const char *test, *title, *against; };
extern const struct plain plain[];
const struct plain *plain_of(const char *test);
int group_of(const char *test);

/* reference.c, made by tests/reference.py from two runs of one Mac: a full run is held against its full run, a quick one against its quick one */
struct measured { const char *test; double full, quick; };
extern const struct measured reference[];
extern const char reference_name[], reference_date[];
double reference_of(const char *test, gboolean full);		/* NAN where it wasn't measured */

/* results.c: a page for a result, and one for two compared */
GtkWidget *label(const char *text, const char *cls, gboolean wrap);
void add_class(GtkWidget *w, const char *cls);
gboolean result_is(const struct json *j);			/* one of g4-bench's that this can show */
gboolean result_full(const struct json *j);
gint64 result_time(const struct json *j);
char *result_mac(const struct json *j);				/* "PowerBook G4 (12-inch, Late 2003), 984 MHz" */
char *result_when(const struct json *j);			/* "Full test, 23 December 2026, 14:15" */
GtkWidget *result_page(const struct json *j, gboolean every);
GtkWidget *compare_page(const struct json *c, const struct json *before, const struct json *after, gboolean every);
#endif
