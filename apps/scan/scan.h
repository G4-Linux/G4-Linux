/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Scan: G4 Linux's own, for scanners on the network. Printers with a scanner have spoken
 * eSCL (AirScan) for years: plain HTTP and XML, no driver. Scan finds them through Avahi,
 * shows what's on the glass, and saves the part chosen as a PDF or a JPEG.
 *
 *   escl.c     what a scanner can do (its XML), and a scan, a step at a time
 *   find.c     the scanners there are, from Avahi over D-Bus
 *   doc.c      a page's JPEG: its size, cutting it, and pages put in a PDF as they came
 *   window.c   the window
 *
 * Places on the glass are in the protocol's own unit, 1/300 of an inch. */
#pragma once

#include <gtk/gtk.h>

#define SCAN_APP_ID "org.g4linux.Scan"
#define PER_INCH 300

/* ---- escl.c ---- */

typedef enum { IN_GLASS, IN_FEEDER, IN_FEEDER_BOTH, IN_COUNT } InputKind;
typedef enum { INK_COLOUR, INK_GREY, INK_BW, INK_COUNT } Ink;

typedef struct {
	gboolean there;
	int min_w, min_h, max_w, max_h;
	GArray *res;                    /* int, rising */
	gboolean ink[INK_COUNT];
	gboolean jpeg, ext;             /* sends JPEG; wants DocumentFormatExt */
} Input;

typedef struct {
	char *name;
	Input in[IN_COUNT];
} Caps;

gboolean caps_parse(const char *xml, gsize len, Caps *c);
char *name_tidy(const char *from);              /* a name from the network, on one line */
void caps_clear(Caps *c);
int caps_res(const Input *in, int want);        /* the nearest it has, not below if it can be helped */

typedef struct {
	InputKind in;
	Ink ink;
	int res, x, y, w, h;
} Ask;

char *ask_xml(const Input *in, const Ask *a);
/* "ScannerAdfEmpty" and the like, or NULL; *state: "Idle", "Processing"... (both to be freed) */
char *status_parse(const char *xml, gsize len, char **state);
/* A job's address, whatever the scanner calls itself in it: on the host we already talk to. */
char *job_uri(const char *base, const char *location);

typedef void (*CapsDone)(Caps *c, const char *error, gpointer data);    /* c is the caller's to keep */
void escl_caps(const char *base, GCancellable *stop, CapsDone done, gpointer data);

typedef struct {
	void (*page)(GBytes *jpeg, gpointer data);
	void (*done)(const char *error, gpointer data);         /* NULL: all well; not called once stopped */
	gpointer data;
} ScanCalls;
void escl_scan(const char *base, const Caps *c, const Ask *a, GCancellable *stop, const ScanCalls *calls);

/* ---- find.c ---- */

typedef struct {
	char *id, *name, *base;         /* base: "http://192.168.1.20:80/eSCL" */
} Scanner;
void scanner_free(Scanner *s);
/* changed: after each found or gone. FALSE from it all: Avahi isn't running (once, NULL list). */
void find_start(void (*changed)(GPtrArray *scanners, gpointer data), gpointer data);
void find_stop(void);
char *base_from_text(const char *typed);        /* an address someone typed; NULL if it can't be one */

/* ---- doc.c ---- */

typedef struct {
	GBytes *jpeg;
	int w, h, parts;                /* pixels; 1 grey, 3 colour */
	int dpi;
} Page;

gboolean jpeg_look(const guint8 *d, gsize n, int *w, int *h, int *parts);
Page *page_new(GBytes *jpeg, int dpi);          /* NULL: not a JPEG a PDF can hold */
void page_shelve(Page *p);                      /* its bytes on the disk rather than in memory, if there's room */
void page_free(Page *p);
gboolean page_cut(Page *p, int x, int y, int w, int h);         /* in pixels: made again, smaller */
GBytes *page_dated(const Page *p, gint64 when);         /* its JPEG, with the date in it */
cairo_surface_t *page_surface(const Page *p, int max_w, int max_h);
gboolean pdf_write(GPtrArray *pages, const char *path, GError **error);

/* ---- window.c ---- */

int scan_run(int argc, char **argv);
