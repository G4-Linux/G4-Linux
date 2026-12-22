// SPDX-License-Identifier: GPL-2.0-or-later
// start-arguments.c: a part of the CD's file "start" (forge/start-file.sh). Linux's wrapper for Macs passes on the
// arguments put into it, or else the ones typed at Open Firmware's prompt. With this it's both, the typed ones last:
//
//   boot cd:,\start loglevel=7        (Linux's messages on the screen)
//
// Safe graphics is all four of its menu entry's: nouveau.modeset=0 radeon.modeset=0 video=aty128fb:off
// g4linux.graphics=safe.
#include "types.h"
#include "string.h"
#include "ops.h"

extern char __start___builtin_cmdline[], __stop___builtin_cmdline[];    // (zeros behind the arguments put in)
void __real_platform_init(unsigned long, unsigned long, unsigned long, unsigned long, unsigned long);
void __wrap_platform_init(unsigned long, unsigned long, unsigned long, unsigned long, unsigned long);

static void add_typed(void)
{
	char *arguments = __start___builtin_cmdline;
	int used = strlen(arguments), room = __stop___builtin_cmdline - arguments - used - 2;
	void *chosen = finddevice("/chosen");

	if (used && room > 0 && chosen && getprop(chosen, "bootargs", arguments + used + 1, room) > 1)
		arguments[used] = ' ';
}

// The wrapper's own start, by its linker's --wrap: what it calls once it can speak to the firmware.
void __wrap_platform_init(unsigned long r3, unsigned long r4, unsigned long r5, unsigned long r6, unsigned long r7)
{
	__real_platform_init(r3, r4, r5, r6, r7);
	platform_ops.fixups = add_typed;
}
