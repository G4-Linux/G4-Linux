/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * g4battery.h: can what a battery says it holds when full be believed? The PMU's numbers have 16 bits, and a battery's
 * own controller can go below 0 in them: a PowerBook5,5 said 65399 mAh (-137) with 425 mAh in it, which was shown as 1 %.
 * No battery of these Macs holds as much as 32767 mAh. Above that, and at 0, how full it is isn't known: no percentage
 * then, and nothing said of a low battery.
 * Copies beside the programs that use it; scripts/tests/battery-capacity.py keeps them the same.
 */
#ifndef G4BATTERY_H
#define G4BATTERY_H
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
#endif
