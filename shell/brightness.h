/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The screen's brightness, for the picture its keys bring up (g4-shell).
 *
 * The keys (F1 and F2 on the laptops) are pbbuttonsd's: it changes the level, and reads
 * the keyboard by itself, whoever else hears the keys. So a press is what says a person
 * did it: dimming at rest, the light sensor, the lid, waking and Settings' slider have
 * none, and show nothing. The level is the kernel's (/sys/class/backlight: radeon_bl0
 * on the Radeons, nv_backlight on the GeForce PowerBooks), read again only while the
 * picture is up, as pbbuttonsd fades to the new one in up to half a second. (The kernel's
 * notice of a change, poll() on actual_brightness, isn't enough: for nv_backlight,
 * pbbuttonsd asks the PMU, and the kernel then says nothing.) */
#ifndef G4_BRIGHTNESS_H
#define G4_BRIGHTNESS_H
#include <glib.h>
#include <math.h>
#include <stdlib.h>

/* The folder of this Mac's backlight, or NULL: a desktop Mac. The firmware's, then the
 * platform's, then the graphics driver's, as Settings picks; a screen of Apple's on USB (appledisplay)
 * comes last: the keys are for a laptop's own. Looked for each time (the
 * graphics driver can come after the desktop), which is a folder's listing. */
static char *brightness_dir(void)
{
	const char *top = g_getenv("G4_BACKLIGHT_DIR");       /* (the tests' pretend one) */
	if (!top) top = "/sys/class/backlight";
	g_autoptr(GDir) d = g_dir_open(top, 0, NULL);
	char *found = NULL;
	int best = 99;
	for (const char *n; d && (n = g_dir_read_name(d));) {
		g_autofree char *tf = g_build_filename(top, n, "type", NULL), *type = NULL;
		int rank = 2;
		if (g_file_get_contents(tf, &type, NULL, NULL))
			rank = g_str_has_prefix(type, "firmware") ? 0 : g_str_has_prefix(type, "platform") ? 1 : 2;
		if (g_str_has_prefix(n, "appledisplay"))
			rank = 3;
		if (rank < best) {
			best = rank;
			g_free(found);
			found = g_build_filename(top, n, NULL);
		}
	}
	return found;
}

static int brightness_number(const char *dir, const char *what)
{
	g_autofree char *f = g_build_filename(dir, what, NULL), *s = NULL;
	return g_file_get_contents(f, &s, NULL, NULL) ? atoi(s) : -1;
}

/* 0 to 1, or -1: no backlight. */
static double brightness_read(void)
{
	g_autofree char *dir = brightness_dir();
	if (!dir)
		return -1;
	int max = brightness_number(dir, "max_brightness"), v = brightness_number(dir, "actual_brightness");
	if (v < 0) v = brightness_number(dir, "brightness");
	return max > 0 && v >= 0 ? CLAMP((double)v / max, 0, 1) : -1;
}

/* How many of the sixteen blocks are lit: one at least while the screen is lit at all. */
static int brightness_blocks(double level)
{
	return level <= 0 ? 0 : MAX(1, (int)lround(level * 16));
}
#endif
