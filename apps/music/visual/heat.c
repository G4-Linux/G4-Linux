/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * The Mac's own temperature sensors, as the kernel shows them in /sys, looked for once and read when asked
 * (each reading is a few small files; Music asks every ten seconds, and only as the visualiser draws):
 *   therm_adt746x (PowerBooks, iBooks): temperatures/sensorN_temperature, and sensorN_location says what it measures
 *   hwmon (anything newer): hwmonN/tempN_input, in thousandths; hwmonN/name and tempN_label say what (a disk's is left out)
 *
 * Each has its own limit where the driver gives one, and the steps for that sensor follow it:
 *   hwmon's tempN_max and tempN_crit are the most it may reach: the first step comes 10 under the lower of them
 *   therm_adt746x's sensorN_limit is where its fan starts. For the processor that's ordinary warmth (50, and it idles at 47),
 *   the fan is at its fastest 8 over it and the controller's last resort is 15 over it: the steps come 9, 12 and 15 over
 *   (59, 62, 65; a 12-inch 1.5 GHz has been known to stop dead above 70). For the others, 2 under it, but never under
 *   HEAT_LESS: the 12-inch's graphics chip has 70, so 68.
 *
 * A Mac where the processor or the graphics chip has none (heat_blind) can't tell us, so view.c takes the first step from the
 * start, less detail, and draws fewer frames; a sensor it does have can still ask for more.
 *
 * The steps (heat.h) are cautious ones, chosen, not from a data sheet: a 12-inch PowerBook idles near 61 on its graphics chip and
 * its fan starts at 70. G4_VISUAL_SENSORS=DIR looks in there instead (sensor*_temperature, temp*_input), for tests.
 */
#include "heat.h"
#include <glib.h>
#include <stdlib.h>
#include <string.h>

static char *file[8];
static int milli[8], first[8], last[8], missed[8], part[8], files = -1;
static int seen;                        /* the parts that gave a reading last time */
enum { CPU = 1, GPU = 2 };

static int number(const char *path, int thousandths)
{
	g_autofree char *s = NULL;
	if (!g_file_get_contents(path, &s, NULL, NULL))
		return -1;
	int c = thousandths ? atoi(s) / 1000 : atoi(s);
	return c > 0 && c < 130 ? c : -1;       /* (one that isn't there reads nonsense) */
}

/* The same sensor's other file: sensor1_limit beside sensor1_temperature */
static int beside(const char *path, const char *end, const char *other, int thousandths)
{
	g_autofree char *stem = g_strndup(path, strlen(path) - strlen(end)), *p = g_strconcat(stem, other, NULL);
	return number(p, thousandths);
}

static int first_step(const char *path, const char *end, int hwmon, int what)
{
	if (!hwmon) {
		int fan = beside(path, end, "_limit", 0);
		return what == CPU ? (fan > 0 ? fan : 50) + 9 : MAX(HEAT_LESS, fan - 2);
	}
	int most = beside(path, end, "_max", 1), crit = beside(path, end, "_crit", 1);
	if (most < 40 || (crit >= 40 && crit < most))
		most = crit;
	return most >= 40 ? most - 10 : HEAT_LESS;
}

/* What a sensor measures, from the words beside it */
static int part_of(const char *dir, const char *path, const char *end, int hwmon)
{
	g_autofree char *stem = g_strndup(path, strlen(path) - strlen(end)), *p = g_strconcat(stem, hwmon ? "_label" : "_location", NULL);
	g_autofree char *q = g_build_filename(dir, "name", NULL), *what = NULL, *chip = NULL;
	g_file_get_contents(p, &what, NULL, NULL);
	if (hwmon)
		g_file_get_contents(q, &chip, NULL, NULL);
	if (chip && (g_str_has_prefix(chip, "nouveau") || g_str_has_prefix(chip, "radeon")))
		return GPU;
	return !what ? 0 : (strstr(what, "CPU") ? CPU : 0) | (strstr(what, "GPU") ? GPU : 0);
}

static void look(const char *dir, const char *start, const char *end, int thousandths)
{
	GDir *d = g_dir_open(dir, 0, NULL);
	const char *n;
	g_autofree char *q = g_build_filename(dir, "name", NULL), *chip = NULL;
	if (d && thousandths && g_file_get_contents(q, &chip, NULL, NULL) && g_str_has_prefix(chip, "drivetemp")) {
		g_dir_close(d);
		return;
	}
	while (d && files < 8 && (n = g_dir_read_name(d)))
		if (g_str_has_prefix(n, start) && g_str_has_suffix(n, end)) {
			milli[files] = thousandths;
			file[files] = g_build_filename(dir, n, NULL);
			part[files] = part_of(dir, file[files], end, thousandths);
			first[files] = first_step(file[files], end, thousandths, part[files]);
			files++;
		}
	if (d)
		g_dir_close(d);
}

static void find(void)
{
	files = 0;
	const char *test = g_getenv("G4_VISUAL_SENSORS");
	if (test) {
		look(test, "sensor", "_temperature", 0);
		look(test, "temp", "_input", 1);
		return;
	}
	look("/sys/devices/platform/temperatures", "sensor", "_temperature", 0);
	look("/sys/devices/temperatures", "sensor", "_temperature", 0);
	GDir *d = g_dir_open("/sys/class/hwmon", 0, NULL);
	const char *n;
	while (d && (n = g_dir_read_name(d))) {
		g_autofree char *one = g_build_filename("/sys/class/hwmon", n, NULL);
		look(one, "temp", "_input", 1);
	}
	if (d)
		g_dir_close(d);
}

static int warmest(int felt)
{
	int most = -1;
	if (files < 0)
		find();
	seen = 0;
	for (int i = 0; i < files; i++) {
		int c = number(file[i], milli[i]);
		if (c > 0) {
			last[i] = c;
			missed[i] = 0;
		} else if (last[i] && ++missed[i] <= 6) {
			c = last[i];            /* (the PowerBook's now and then gives none for once: not a sign of cooling) */
		}
		if (c > 0)
			seen |= part[i];
		if (c > 0)
			most = MAX(most, felt ? MAX(1, c + HEAT_LESS - first[i]) : c);
	}
	return most;
}

int heat_now(void) { return warmest(0); }
int heat_felt(void) { return warmest(1); }

int heat_blind(void) { return seen != (CPU | GPU); }

int heat_step(int step, int c)
{
	static const int at[4] = {0, HEAT_LESS, HEAT_SLOW, HEAT_REST};
	if (c < 0)
		return 0;
	while (step < 3 && c >= at[step + 1])
		step++;
	while (step > 0 && c <= at[step] - HEAT_BACK)
		step--;
	return step;
}
