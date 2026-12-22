/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Markup on a picture (imgmarkup.c): a canvas and Markup's bar, which Pictures' window
 * shows in place of the picture while Markup is on. */
#pragma once

#include <gtk/gtk.h>
#include "markup.h"

typedef struct ImgMarkup ImgMarkup;

/* Called when Markup is done: saved is the file written (the picture itself or a copy), or
 * NULL when nothing had changed. Or it couldn't be written: error says why, and Markup
 * goes on, with everything still there. */
typedef void (*ImgMarkupDone)(gpointer data, const char *saved, const char *error);

ImgMarkup *imgmarkup_new(GtkWindow *win, const char *path, ImgMarkupDone done, gpointer data, GError **error);
void imgmarkup_free(ImgMarkup *im);
GtkWidget *imgmarkup_bar(ImgMarkup *im);
GtkWidget *imgmarkup_canvas(ImgMarkup *im);
Markup *imgmarkup_markup(ImgMarkup *im);
gboolean imgmarkup_busy(ImgMarkup *im);         /* being saved: not to be freed */
gboolean imgmarkup_changed(ImgMarkup *im);      /* something drawn, turned, cropped or sized */
void imgmarkup_save(ImgMarkup *im);             /* as Done */
void imgmarkup_rotate(ImgMarkup *im, int quarters);
void jpeg_keep_meta(const char *from, char **bytes, gsize *len);
gboolean imgmarkup_drawn(ImgMarkup *im);        /* it has been on the screen */
void imgmarkup_test_drag(ImgMarkup *im, MkTool t, double x0, double y0, double x1, double y1);
void imgmarkup_test(ImgMarkup *im, const char *what);
