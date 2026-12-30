/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * g4battery.h: how full the battery is, and how it's drawn when that isn't known.
 * Can what a battery says it holds when full be believed? The PMU's numbers have 16 bits, and a battery's
 * own controller can go below 0 in them: a PowerBook5,5 said 65399 mAh (-137) with 425 mAh in it, which was shown as 1 %.
 * No battery of these Macs holds as much as 32767 mAh. Above that, and at 0, how full it is isn't known: no percentage
 * then, and nothing said of a low battery.
 * Copies beside the programs that use it; scripts/tests/battery-capacity.py keeps them the same.
 */
#ifndef G4BATTERY_H
#define G4BATTERY_H
#include <cairo.h>
#include <glib.h>
#include <string.h>

/* max_charge in /proc/pmu/battery_N, in mAh */
static inline __attribute__((unused)) int g4_battery_full_known(double max_charge)
{
	return max_charge > 0 && max_charge <= 32767;
}

/* energy_full of NAME in /sys/class/power_supply: the kernel's PMU_battery_N has that max_charge times 1000 there. */
static inline __attribute__((unused)) int g4_battery_sys_full_known(const char *name, double energy_full)
{
	return strncmp(name, "PMU_battery", 11) ? energy_full > 0 : g4_battery_full_known(energy_full / 1000);
}

static inline __attribute__((unused)) double g4_battery_number(const char *dir, const char *file)
{
	g_autofree char *path = g_build_filename(dir, file, NULL), *s = NULL;
	return g_file_get_contents(path, &s, NULL, NULL) ? g_ascii_strtod(s, NULL) : -1;
}

/* The battery, as the menu bar, the login window and the lock screen show it: *PC is 0 to 100, or -1. TRUE: there is one
 * then, but how full it is isn't known. (The PMU's has energy_avg and no energy_now.) */
static inline __attribute__((unused)) gboolean g4_battery_look(double *pc, gboolean *charging)
{
	gboolean unknown = FALSE;
	*pc = -1;
	*charging = FALSE;
	g_autoptr(GDir) d = g_dir_open("/sys/class/power_supply", 0, NULL);
	for (const char *n; d && (n = g_dir_read_name(d));) {
		g_autofree char *dir = g_build_filename("/sys/class/power_supply", n, NULL);
		double full = g4_battery_number(dir, "energy_full"), now = g4_battery_number(dir, "energy_avg"),
		       capacity = g4_battery_number(dir, "capacity");
		if (now < 0)
			now = g4_battery_number(dir, "energy_now");
		if (g4_battery_sys_full_known(n, full) && now >= 0)
			*pc = CLAMP(100 * now / full, 0, 100);
		else if (full >= 0 && g4_battery_number(dir, "present") == 1)
			unknown = TRUE;
		else if (capacity >= 0)
			*pc = capacity;
		else
			continue;
		g_autofree char *path = g_build_filename(dir, "status", NULL), *s = NULL;
		*charging = g_file_get_contents(path, &s, NULL, NULL) && g_str_has_prefix(s, "Charging");
		break;
	}
	return unknown;
}

/* A question mark in place of the charge, in the colour that's set: X, Y is the top left of the battery's outline, 21 by 11 or so. */
static inline __attribute__((unused)) void g4_battery_question(cairo_t *cr, double x, double y)
{
	cairo_set_line_width(cr, 1.3);
	cairo_new_sub_path(cr);
	cairo_arc(cr, x + 11, y + 4.6, 1.9, -G_PI, G_PI * .4);
	cairo_line_to(cr, x + 11, y + 7.6);
	cairo_stroke(cr);
	cairo_rectangle(cr, x + 10.3, y + 8.6, 1.4, 1.4);
	cairo_fill(cr);
}
#endif
