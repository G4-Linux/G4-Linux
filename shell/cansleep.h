/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Whether this Mac can sleep: the kernel offers the PMU's own sleep ("deep"), as g4-sleep and elogind
 * (20-g4linux-sleep.conf) require, and Energy Saver doesn't say SLEEP=no. Without "deep", sleep would be s2idle,
 * which hangs a G4: the G4 menu greys Sleep, and the login window leaves it out. */
#include <glib.h>
#include <string.h>
#ifndef MEM_SLEEP
#define MEM_SLEEP "/sys/power/mem_sleep"        /* (a test's own) */
#endif
static gboolean mac_can_sleep(void)
{
	g_autofree char *modes = NULL, *conf = NULL;
	if (!g_file_get_contents(MEM_SLEEP, &modes, NULL, NULL))
		return FALSE;
	g_auto(GStrv) w = g_strsplit_set(g_strstrip(modes), " []", -1);
	gboolean deep = FALSE;
	for (char **i = w; *i; i++)
		if (!strcmp(*i, "deep"))
			deep = TRUE;
	if (deep && g_file_get_contents("/etc/g4linux/power.conf", &conf, NULL, NULL)) {
		g_auto(GStrv) lines = g_strsplit(conf, "\n", -1);
		for (char **l = lines; *l; l++)
			if (!strcmp(g_strstrip(*l), "SLEEP=no"))
				deep = FALSE;
	}
	return deep;
}
