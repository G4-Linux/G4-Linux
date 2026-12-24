#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Does g4-report --facts find the sensors and the keyboard light in Open Firmware's device
# tree? On pretend trees: a PowerBook5,4 (lmu-controller), a 5,6 (lmu-micro, on a bus of its
# own), a 5,8 (its light is the PMU's) and a Mac mini (none). Linux only.
#   scripts/tests/report-facts.sh
set -u
cd "$(dirname "$0")/../.." || exit 1
T=$(mktemp -d) || exit 1; trap 'rm -rf "$T"' EXIT
bad=0
tree() { # MODEL: an empty device tree of that model
	rm -rf "$T/dt"; mkdir -p "$T/dt"; printf '%s\0' "$1" > "$T/dt/model"; printf '%s\0MacRISC3\0' "$1" > "$T/dt/compatible"
}
sensors() { # NODE COMPATIBLE PLACE...
	mkdir -p "$T/dt/$1"; printf '%s\0' "$2" > "$T/dt/$1/compatible"; : > "$T/dt/$1/hwsensor-params-version"
	local d="$T/dt/$1/hwsensor-location"; shift 2; printf '%s\0' "$@" > "$d"
}
want() { # WHAT LINE: the facts have exactly this line, once
	if [ "$(grep -cxF -- "$2" "$T/out")" = 1 ]; then echo "ok: $1"; else echo "NOT ok: $1: no line \"$2\""; bad=$((bad + 1)); fi
}
root=; [ "$(id -u)" = 0 ] || root=sudo   # (g4-report runs as root, and through its own sudo G4_DT wouldn't reach it)
facts() { $root env G4_DT="$T/dt" bash installer/g4-report --facts > "$T/out" 2>/dev/null; }

tree PowerBook5,4
sensors pci@f2000000/mac-io@17/via-pmu@16000 pmu BATTERY
sensors uni-n@f8000000/i2c@f8001000/fan@15c adt7460 "CPU/INTREPID BOTTOMSIDE" "CPU BOTTOMSIDE" "PWR SUPPLY BOTTOMSIDE"
mkdir -p "$T/dt/uni-n@f8000000/i2c@f8001000/lmu-controller@84"
facts
want "5,4: the battery's sensor" "sensors at pci@f2000000/mac-io@17/via-pmu@16000, compatible pmu: BATTERY"
want "5,4: the fan controller's, after it" "sensors at uni-n@f8000000/i2c@f8001000/fan@15c, compatible adt7460: CPU/INTREPID BOTTOMSIDE CPU BOTTOMSIDE PWR SUPPLY BOTTOMSIDE"
want "5,4: the keyboard light" "keyboard light controller (LMU): uni-n@f8000000/i2c@f8001000/lmu-controller@84"

tree PowerBook5,6
mkdir -p "$T/dt/uni-n@f8000000/i2c@f8001000/i2c-bus@0/lmu-micro@84"
facts
want "5,6: the keyboard light" "keyboard light controller (LMU): uni-n@f8000000/i2c@f8001000/i2c-bus@0/lmu-micro@84"
want "5,6: no sensors in this tree" "no sensors in the device tree (hwsensor-params-version)"

tree PowerBook5,8; facts
want "5,8: the PMU has the light" "keyboard light controller (LMU): none, the PMU has the light on this model"
tree PowerMac10,1; facts
want "mini: no keyboard light" "keyboard light controller (LMU): none"

# The folder it looks in by itself must not be a link: find stays outside one.
d=$(sed -n 's/^DT="${G4_DT:-\(.*\)}"$/\1/p' installer/g4-report)
if [ -n "$d" ] && [ "$d" != /proc/device-tree ] && [ ! -L "$d" ]; then echo "ok: looks in $d, no link"; else echo "NOT ok: looks in \"$d\""; bad=$((bad + 1)); fi
[ $bad = 0 ] && echo "report-facts: all fine" || { echo "report-facts: $bad wrong"; exit 1; }
