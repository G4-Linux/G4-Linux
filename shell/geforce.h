/* SPDX-License-Identifier: GPL-2.0-or-later */
/* geforce.h: is this Mac's graphics chip an NVIDIA, and is it one from before the GeForce FX? From the kernel's own word
 * for it (two small files in /sys, read when asked). For g4-welcome and g4-shell. */
#ifndef GEFORCE_H
#define GEFORCE_H
#include <glib.h>
#include <stdlib.h>

#define GEFORCE_CARD "/sys/class/drm/card0/device/"

/* The chip's number (0x0329), 0 if it isn't NVIDIA's or there's no driver for it */
static unsigned long geforce_chip(void)
{
	g_autofree char *vendor = NULL, *chip = NULL;
	return g_file_get_contents(GEFORCE_CARD "vendor", &vendor, NULL, NULL) && g_str_has_prefix(vendor, "0x10de") &&
		g_file_get_contents(GEFORCE_CARD "device", &chip, NULL, NULL) ? strtoul(chip, NULL, 16) : 0;
}

/* The GeForce 2 to 4 (NV10 to NV28; the same list is in g4-graphics) */
static gboolean old_geforce(unsigned long chip)
{
	switch (chip >> 4) {
	case 0x10: return chip <= 0x103;
	case 0x11: case 0x15: case 0x17: case 0x18: case 0x1a: case 0x1f: case 0x20: case 0x25: case 0x28: return TRUE;
	default: return FALSE;
	}
}
#endif
