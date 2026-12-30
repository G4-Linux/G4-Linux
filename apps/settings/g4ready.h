/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * g4ready.h: the Dock's programs kept ready (ready.h, in g4-shell): whether it's on, where, and which can.
 * Copies beside the programs that use it (g4-shell, System Settings); scripts/tests/ready-same.py keeps them the same.
 */
#ifndef G4READY_H
#define G4READY_H
#include <glib.h>
#include <stdio.h>
#include <string.h>

/* On or off until its owner chooses (System Settings > Desktop & Dock, ~/.config/g4linux/dock-ready: "on" or "off"). */
#define G4_READY_DEFAULT FALSE

/* Only on a Mac with 768 MB or more (what the kernel leaves of 768 MB is well over this, and 640 MB is under it), and
 * only while 600 MB are to be had. Under a quarter of the memory left, or under 200 MB, those that wait go. In kB. */
#define G4_READY_TOTAL (700 * 1000)
#define G4_READY_AVAILABLE (600 * 1024)
#define G4_READY_SHORT(total) MAX((total) / 4, 200 * 1024)

/* The programs that can wait out of sight, each tried: it calls linger_can_wait (linger.h); or it runs all the time as it
 * is (Files, which draws the desktop), and makes a window ahead of time when it's asked to (its action "get-ready").
 *
 * Not on it, because each does something at its start that has to be left until it's shown:
 *   Mail      gets mail for every account at once, again whenever the network changes, and puts mail that was still to be
 *             sent on its way; asks about mail it doesn't know was sent; and stays until what it's sending has gone. While
 *             it waits: its window from what's on the disk, and none of these.
 *   Calendar  fetches the calendars at its start and by a timer each minute, and moves its "today" by another. While it
 *             waits: neither, and both looked at as it's shown. (Alerts come from g4-calendar --daemon, waiting or not.) */
static const struct { const char *cmd, *id; gboolean runs; } G4_READY[] = {
	{"g4-files", "org.g4linux.Files", TRUE},
	{"g4-settings", "org.g4linux.Settings", FALSE},
	{"g4-calculator", "org.g4linux.Calculator", FALSE},
	{"g4-text", "org.g4linux.Text", FALSE},
	{"g4-notes", "org.g4linux.Notes", FALSE},
};

static inline G_GNUC_UNUSED char *g4_ready_file(void)
{
	return g_build_filename(g_get_user_config_dir(), "g4linux", "dock-ready", NULL);
}

static inline G_GNUC_UNUSED gboolean g4_ready_on(void)
{
	g_autofree char *f = g4_ready_file(), *s = NULL;
	if (!g_file_get_contents(f, &s, NULL, NULL))
		return G4_READY_DEFAULT;
	g_strstrip(s);
	return !strcmp(s, "on") ? TRUE : !strcmp(s, "off") ? FALSE : G4_READY_DEFAULT;
}

/* MemTotal and MemAvailable, in kB (0: not known). */
static inline G_GNUC_UNUSED void g4_ready_memory(long *total, long *available)
{
	const char *from = g_getenv("G4_MEMINFO");      /* (for the tests) */
	FILE *f = fopen(from ? from : "/proc/meminfo", "r");
	char line[128];
	*total = *available = 0;
	while (f && fgets(line, sizeof line, f))
		if (sscanf(line, "MemTotal: %ld", total) != 1 && sscanf(line, "MemAvailable: %ld", available) == 1)
			break;
	if (f)
		fclose(f);
}
#endif
