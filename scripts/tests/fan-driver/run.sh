#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The iBook's and PowerBook's fan driver (kernel/patches/linux/0104, also with 0105 on top) against a pretend ADT7460/ADT7467: a byte that is no
# temperature doesn't turn the fan up and isn't shown, several looks without one end at full speed, and nobody gets
# in between a register's number and its byte.
#   scripts/tests/fan-driver/run.sh THERM_ADT746X.C      (from a patched tree, drivers/macintosh/therm_adt746x.c)
set -u
src=$(cd "$(dirname "$1")" && pwd)/$(basename "$1"); T=$(mktemp -d); trap 'rm -r "${T:?}"' EXIT
cp "$(dirname "$0")/pretend.h" "$T/"; sed -e '/^#include/d' "$src" > "$T/driver.c"
cat > "$T/t.c" <<'C'
#include "pretend.h"
static struct i2c_client chip = { 0x2e, { &node, NULL }, NULL };
static struct thermostat *th;
static void somebody_reads_the_fan(void) { char b[80]; show_sensor1_fan_speed(&pdev.dev, NULL, b); }
static int bad, n;
static void is(const char *what, int ok) { printf("%s %s, %s\n", ok ? "ok  " : "FAIL", type ? "ADT7467" : "ADT7460", what); bad |= !ok; n += !ok; }
static void mac(int one, int two)       /* a Mac started with these temperatures, its fans standing still */
{
	if (th) free(th);
	memset(reg, 0, sizeof reg); fan_speed = -1; dead = wrong_n = meddle = warned = readagain = 0;
	reg[0x40] = 1; reg[0x25] = one; reg[0x26] = 30; reg[0x27] = two; reg[0x28] = reg[0x29] = reg[0x2a] = reg[0x2b] = 0xff; reg[0x5c] = reg[0x5d] = 0x22;
	probe_thermostat(&chip); th = chip.data;
}
static int at, ms128, slowest_seen, stops;       /* what the fan was told, in time */
static void time_goes_by(int ms) { at += ms; if (reg[0x30] == 128) ms128 += ms; if (reg[0x30] && reg[0x30] < slowest_seen) slowest_seen = reg[0x30]; if (!reg[0x30]) stops += ms; }
static void clock_starts(void) { at = ms128 = stops = 0; slowest_seen = 255; }
static void looks(int k) { looks_left = k; monitor_task(th); }
static void wrong(int r, int k, int as) { wrong_reg = r; wrong_n = k; wrong_as = as; }
static int fan(void) { return type || reg[0x30] == reg[0x31] ? reg[0x30] : -1; }
static int shows(int i) { char b[80] = ""; int e = (i == 1 ? show_sensor1_temperature : show_sensor2_temperature)(&pdev.dev, NULL, b); return e < 0 ? e : atoi(b); }
int main(void)
{
	for (type = 0; type < 2; type++) {
		mac(42, 45); looks(3); is("42 C: the fan stands still", fan() == 0 && shows(1) == 42 && shows(2) == 45);
		reg[0x25] = 53; looks(9); is("3 degrees over its limit: 118, as before", fan() == 118);
		reg[0x25] = 60; looks(2); is("10 degrees over: full speed, as before", fan() == 255);
		reg[0x25] = 44; looks(60); is("6 degrees under it: it stands still again, within 2 minutes", fan() == 0);
		mac(42, 45); reg[0x25] = 53; looks(9); reg[0x25] = 47; reg[0x27] = 67; looks(60); is("both 3 degrees under: it stands still, too", fan() == 0);
		mac(42, 45); reg[0x25] = 53; looks(9); reg[0x25] = 40; reg[0x27] = 68; looks(60); is("one 2 degrees under, the other cool: it runs on", fan() == 64);
		mac(42, 45); looks(2); wrong(0x25, 1, 0xff); looks(1); is("0xff once: the fan stands still", fan() == 0 && th->temps[1] == 42);
		mac(42, 45); looks(2); wrong(0x27, 2, 0xff); looks(1); is("0xff twice in one look, the other sensor: still the last temperature", fan() == 0 && th->temps[2] == 45);
		mac(42, 45); looks(2); wrong(0x25, 1, 0xff); is("0xff while somebody looks at it: 42 is shown", shows(1) == 42);
		wrong(0x25, 2, 0xff); is("the same, and no better the second time: 42 is shown", shows(1) == 42);
		mac(42, 45); looks(2); wrong(0x25, 4, -EIO); looks(2); is("an error for two looks: the fan stands still", fan() == 0 && th->temps[1] == 42 && !warned);
		mac(42, 45); looks(2); wrong(0x25, 1000, 0xff); looks(2); is("0xff for two looks: it stands still", fan() == 0);
		looks(1); is("for three: full speed, and it's said", fan() == 255 && warned == 1);
		looks(20); is("for longer: full speed, said once, and no made-up temperature", fan() == 255 && warned == 1 && shows(1) < 0 && shows(2) == 45);
		wrong_n = 0; looks(60); is("it reads again, 42 C: the fan stands still within 2 minutes", fan() == 0 && readagain == 1 && shows(1) == 42);
		mac(42, 45); looks(2); wrong(0x25, 1000, 0xff); looks(3); wrong_n = 0; reg[0x25] = 53; looks(60); is("it reads again, 53 C: 118 within 2 minutes", fan() == 118);
		mac(42, 45); looks(2); dead = 1; looks(5); dead = 0; wrong(0x27, 1000, -EIO); looks(1); is("the chip didn't answer at all: full speed is written as soon as it does", fan() == 255);
		mac(42, 45); looks(1); meddle = 1; looks(3); is("a program reads the fan's speed at the same time: the fan stands still", fan() == 0 && th->temps[1] == 42 && th->temps[2] == 45);
		is("and the temperature shown is the right one", shows(1) == 42 && shows(2) == 45);
		meddle = 0; reg[0x25] = 56; looks(1); meddle = 1; looks(12); is("the same while it's warm: the speed is right", fan() == 199);
		meddle = 0; mac(53, 45); looks(9); reg[0x30] = reg[0x31] = 7; reg[0x6a] = 99; reg[0x5c] = 0; pmac_sleep = 1; slept = 1; looks(9); is("after a sleep the chip has forgotten all: speed, manual mode and its own limit are set again", fan() == 118 && reg[0x6a] == 65 && (reg[0x5c] & 0xe0) == 0xe0);
		mac(42, 45); looks(2); reg[0x30] = reg[0x31] = 200; slept = 1; looks(1); is("the same while it's cool: the fan stands still", fan() == 0);
		mac(42, 45); is("the chip's own last limits: 80, 65, 80", reg[0x6b] == 80 && reg[0x6a] == 65 && reg[0x6c] == 80);
		if (type) {
			powerbook68 = 1;
			mac(42, 45); reg[0x25] = 51; clock_starts(); looks(9); is("a PowerBook6,8 one degree over: 112, not 64", fan() == 112);
			is("  after a second of 128 to start it", ms128 == 1000 && slowest_seen >= 112);
			reg[0x25] = 53; looks(9); is("  three degrees over: 118, as on the others", fan() == 118);
			reg[0x25] = 60; looks(2); is("  ten degrees over: full speed", fan() == 255);
			reg[0x25] = 48; clock_starts(); looks(120); is("  2 degrees under: it goes on at 112 and doesn't stop", fan() == 112 && !stops && slowest_seen == 112);
			reg[0x25] = 44; looks(60); is("  6 degrees under: it stands still", fan() == 0);
			reg[0x25] = 58; clock_starts(); looks(2); is("  suddenly 8 degrees over: 253 at once, no push", fan() == 253 && ms128 == 0);
			mac(42, 45); reg[0x25] = 51; looks(1); slept = 1; reg[0x25] = 42; looks(3); is("  a sleep in the middle of the push, and cool after it: it stands still", fan() == 0);
			powerbook68 = 0; lowest = 0;
		}
		is("every lock let go of, none taken twice", depth == 0 && deepest <= 1);
	}
	printf("%d failed\n", n);
	return bad;
}
C
gcc -Wall -Wno-unused-function -Wno-unused-variable -Wno-unused-const-variable -Wno-format-truncation -o "$T/t" "$T/t.c" || exit 2
"$T/t"
