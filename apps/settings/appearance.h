/* SPDX-License-Identifier: GPL-2.0-or-later */
/* appearance.h: Light, Dark or Auto, and the accent and highlight colours, chosen in the
 * General pane. System Settings writes the choice; g4-settingsd makes a
 * GTK theme of it (~/.local/share/themes/G4-Appearance-1 or -2: G4's colours and rules
 * with the accent set) and tells every GTK program to use it through XSETTINGS, which
 * they follow at once. For Auto it changes the theme at sunset and sunrise where this
 * Mac is (its time zone's place, from zone1970.tab).
 *
 *   ~/.config/g4linux/appearance
 *     mode=light|dark|auto
 *     accent=blue|purple|pink|red|orange|yellow|green|graphite
 *     tint-apps=yes|no      the apps' icons in the accent too (if the icons for that are installed)
 *     highlight=accent|blue|purple|pink|red|orange|yellow|green|graphite
 *
 * GLib only, for the daemon. */
#pragma once

#include <glib.h>
#include <time.h>

typedef enum { APPEAR_LIGHT, APPEAR_DARK, APPEAR_AUTO } AppearMode;

typedef struct {
	const char *id, *name;
	unsigned light, dark;      /* the accent, 0xRRGGBB, in each appearance */
} AccentColor;

#define N_ACCENTS 8
extern const AccentColor accents[N_ACCENTS];

typedef struct {
	AppearMode mode;
	int accent;                /* accents[] (blue until one is chosen) */
	gboolean accent_chosen;    /* somebody chose it; until then the file has no accent */
	int highlight;             /* accents[], or -1: the accent's */
	gboolean tint_apps;        /* Tint app icons */
	gboolean contrast, ring;   /* Accessibility's (access.h): g4-settingsd fills them in; not kept in this file */
} Appearance;

void appearance_load(Appearance *a);
gboolean appearance_save(const Appearance *a);
/* Dark now? (Auto: from sunset to sunrise.) */
gboolean appearance_is_dark(const Appearance *a, time_t now);
/* The icon theme for this choice, where the person's is G4's: G4 or G4-Dark, then -ACCENT
 * (folders, Files and the Trash in it; blue is G4's own), then -apps with Tint app icons:
 * the nearest of these that is installed. */
char *appearance_icons(const Appearance *a, gboolean dark);
/* The icons for Tint app icons are installed. */
gboolean appearance_can_tint(void);
/* When Auto next changes, or 0 if it never does (polar day or night). */
time_t appearance_next_change(const Appearance *a, time_t now);

/* Sunrise and sunset on the day of t, in minutes after local midnight, where the time
 * zone's city is. FALSE: the sun doesn't rise or set that day (then *always_up says
 * which). */
gboolean sun_times(time_t t, int *rise, int *set, gboolean *always_up);
/* The place: from the time zone (TZ, /etc/timezone, /etc/localtime), else Auckland. */
void sun_place(double *lat, double *lon, char **zone_name);

/* The CSS of a theme for this choice: G4's colours (light or dark) and rules, from
 * the G4 theme in theme_dir (.../themes/G4/gtk-3.0), and the accent. */
char *appearance_css(const Appearance *a, gboolean dark, const char *theme_dir);
/* The colours alone (colors-light/dark.css and the accent), for libg4-appearance to lay over the theme at a
 * switch, so no program reads its theme again (see appearance-module.c). */
char *appearance_colours_css(const Appearance *a, gboolean dark, const char *theme_dir);
/* The folder G4's theme is in (searching XDG_DATA_DIRS), or NULL. */
char *g4_theme_dir(void);
