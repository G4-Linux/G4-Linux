/* SPDX-License-Identifier: GPL-2.0-or-later */
/* visual.h: all that Music needs of its visualiser. */
#pragma once
#include <gst/gst.h>
#include <gtk/gtk.h>

typedef struct {
	gboolean (*key)(GtkWidget *window, GdkEventKey *e, gpointer u); /* Music's own keys, for full screen (space, the next song...) */
	void (*left)(void);                     /* the visualiser has been left with Escape or Command-T: show the page again */
	void (*save)(void);                     /* the settings have changed */
	cairo_surface_t *(*art)(void);          /* the artwork of what plays, kept by Music; NULL: none, or not read yet */
	GKeyFile *settings;                     /* its group: [Visualiser] calm, effect, keep */
} VisualHost;

void visual_prepare(GstElement *playbin);       /* when the player is made, before it plays */
GtkWidget *visual_new(const VisualHost *host);  /* the page; it draws only while it shows */
void visual_set_full(gboolean full);            /* over the whole screen, or back in the page */
gboolean visual_is_full(void);
void visual_playing(gboolean playing);          /* playing, or paused or stopped */
/* What plays now, shown for a few seconds as it starts. Either may be NULL. */
void visual_song(const char *title, const char *artist);
