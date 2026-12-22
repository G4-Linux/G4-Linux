/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Gives X's test pointer the input driver's two properties, on and not paused, where there's no such driver (control-click-settings.sh). */
#include <X11/Xatom.h>
#include <X11/extensions/XInput2.h>
#include <string.h>

int main(void)
{
	Display *d = XOpenDisplay(NULL);
	int major = 2, minor = 2, n;
	if (!d || XIQueryVersion(d, &major, &minor) != Success) return 1;
	XIDeviceInfo *all = XIQueryDevice(d, XIAllDevices, &n);
	for (int i = 0; i < n; i++) {
		if (all[i].use != XISlavePointer || !strstr(all[i].name, "XTEST")) continue;
		unsigned char on = 1, paused = 0;
		XIChangeProperty(d, all[i].deviceid, XInternAtom(d, "G4 Control Click Enabled", False), XA_INTEGER, 8, XIPropModeReplace, &on, 1);
		XIChangeProperty(d, all[i].deviceid, XInternAtom(d, "G4 Control Click Paused", False), XA_INTEGER, 8, XIPropModeReplace, &paused, 1);
	}
	XIFreeDeviceInfo(all);
	XCloseDisplay(d);
	return 0;
}
