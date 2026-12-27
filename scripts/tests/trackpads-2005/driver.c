// SPDX-License-Identifier: GPL-2.0-or-later
/* The kernel's appletouch.c, up to where it talks to USB, given one packet a line: PRODUCT THRESHOLD < "TIME HEX". Says TIME X Y PRESSURE TOUCH FINGERS BUTTON for each. */
#include "pretend.h"
#include "appletouch-part.c"
int main(int argc, char **argv)
{
	static char hex[400]; static u8 data[256]; double t; struct input_dev in; struct urb urb = {0}; struct usb_device ud; struct usb_interface itf;
	struct atp dev = {.input = &in, .urb = &urb, .data = data, .udev = &ud, .intf = &itf}; unsigned v;
	if (argc != 3) return 2;
	for (unsigned i = 0; i < sizeof atp_table / sizeof *atp_table; i++) if (atp_table[i].idProduct == strtol(argv[1], NULL, 16)) dev.info = (void *)atp_table[i].driver_info;
	threshold = atoi(argv[2]); urb.context = &dev;
	if (!dev.info) return 2;
	while (scanf("%lf %399s", &t, hex) == 2) {
		for (urb.actual_length = 0; sscanf(hex + 2 * urb.actual_length, "%2x", &v) == 1; ) data[urb.actual_length++] = v;
		dev.info->callback(&urb);
		printf("%.3f %d %d %d %d %d %d\n", t, at[ABS_X], at[ABS_Y], at[ABS_PRESSURE], at[BTN_TOUCH], at[BTN_TOOL_FINGER] + 2 * at[BTN_TOOL_DOUBLETAP] + 3 * at[BTN_TOOL_TRIPLETAP], at[BTN_LEFT]);
	}
	return 0;
}
