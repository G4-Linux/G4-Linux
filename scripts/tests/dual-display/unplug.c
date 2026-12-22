/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Preloaded into g4-settingsd by display_unplug.py: an output named in the file $G4_TEST_UNPLUGGED is
 * reported disconnected, its picture still on, as X does when a display is unplugged. (Xorg's dummy driver
 * says its outputs are always connected.) */
#define _GNU_SOURCE
#include <X11/extensions/Xrandr.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

XRROutputInfo *XRRGetOutputInfo(Display *dpy, XRRScreenResources *res, RROutput id)
{
	static XRROutputInfo *(*real)(Display *, XRRScreenResources *, RROutput);
	if (!real)
		real = (XRROutputInfo *(*)(Display *, XRRScreenResources *, RROutput))dlsym(RTLD_NEXT, "XRRGetOutputInfo");
	XRROutputInfo *o = real(dpy, res, id);
	const char *path = getenv("G4_TEST_UNPLUGGED");
	FILE *f = o && path ? fopen(path, "r") : NULL;
	char name[64] = "";
	if (f) {
		if (fgets(name, sizeof name, f) && !strcmp(strtok(name, "\n") ? name : "", o->name)) {
			o->connection = RR_Disconnected;
			o->nmode = 0;
		}
		fclose(f);
	}
	return o;
}
