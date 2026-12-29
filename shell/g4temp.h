/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * g4temp.h: temperatures in the owner's unit, one switch for the whole Mac (System Settings > General, or °C/°F in the
 * Today panel). ~/.config/g4linux/temperature holds "unit=fahrenheit" or "unit=celsius"; without it the region decides,
 * as it does for dates. Read again whenever the file changes: a program open meanwhile shows the new unit.
 * Copies beside the programs that use it; scripts/tests/temperature-unit.sh keeps them the same.
 */
#ifndef G4TEMP_H
#define G4TEMP_H
#include <locale.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define G4TEMP_MAY static inline __attribute__((unused))

/* "~/.config/g4linux/temperature"; 0 if there's no telling where that is */
G4TEMP_MAY int g4_temp_file(char *path, size_t n)
{
	const char *x = getenv("XDG_CONFIG_HOME"), *h = getenv("HOME");
	int k = x && *x == '/' ? snprintf(path, n, "%s/g4linux/temperature", x) : h && *h ? snprintf(path, n, "%s/.config/g4linux/temperature", h) : -1;
	return k > 0 && (size_t)k < n;
}

/* Where people say it's 70 degrees out on a fine day */
G4TEMP_MAY int g4_region_fahrenheit(void)
{
	static const char in[] = " US PR GU VI AS MP UM BS BZ KY LR PW FM MH ";
	const char *l = setlocale(LC_TIME, NULL), *c = l ? strchr(l, '_') : NULL;
	if (!c || !c[1] || !c[2] || (c[3] && c[3] != '.' && c[3] != '@'))
		return 0;
	char k[5] = {' ', c[1], c[2], ' ', 0};
	return strstr(in, k) != NULL;
}

G4TEMP_MAY int g4_fahrenheit(void)
{
	static struct timespec at;
	static long long size = -1;
	static int unit;        /* 0: the region's; 1: Celsius; 2: Fahrenheit */
	char p[4096], line[80];
	struct stat s;
	if (!g4_temp_file(p, sizeof p) || stat(p, &s) != 0) {
		size = -1;
		return g4_region_fahrenheit();
	}
	if (size != s.st_size || at.tv_sec != s.st_mtim.tv_sec || at.tv_nsec != s.st_mtim.tv_nsec) {
		FILE *f = fopen(p, "re");
		unit = 0;
		while (f && fgets(line, sizeof line, f)) {
			if (!strncmp(line, "unit=fahrenheit", 15)) unit = 2;
			else if (!strncmp(line, "unit=celsius", 12)) unit = 1;
		}
		if (f) fclose(f);
		size = s.st_size; at = s.st_mtim;
	}
	return unit ? unit == 2 : g4_region_fahrenheit();
}

/* Celsius in the owner's unit; a difference between two temperatures; and the unit's letter */
G4TEMP_MAY double g4_temp(double c) { return g4_fahrenheit() ? c * 9 / 5 + 32 : c; }
G4TEMP_MAY double g4_temp_step(double c) { return g4_fahrenheit() ? c * 9 / 5 : c; }
G4TEMP_MAY const char *g4_temp_unit(void) { return g4_fahrenheit() ? "°F" : "°C"; }
#endif
