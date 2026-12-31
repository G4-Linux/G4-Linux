#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Does g4-report --facts find the sensors and the keyboard light in Open Firmware's device
# tree? On pretend trees: a PowerBook5,4 (lmu-controller), a 5,6 (lmu-micro, on a bus of its
# own), a 5,8 (its light is the PMU's) and a Mac mini (none). And a pretend hard disk, whose
# model and serial number must stay out. And the interrupts: only with two processors. And a
# GeForce's own table, whole but for a screen's serial number. Linux only.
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
facts() { $root env G4_DT="$T/dt" G4_BLOCK="$T/block" G4_PROC="$T/proc" bash installer/g4-report --facts > "$T/out" 2>/dev/null; }

mkdir -p "$T/block"/{sda,sdb}/{queue,device}; echo 117210240 > "$T/block/sda/size"; echo 0 > "$T/block/sdb/size"
echo "[mq-deadline] kyber none" > "$T/block/sda/queue/scheduler"; echo "PRETEND DISK" > "$T/block/sda/device/model"; echo PRETEND-NUMBER > "$T/block/sda/device/serial"
echo 1 > "$T/block/sda/queue/rotational"; echo 1024 > "$T/block/sda/queue/read_ahead_kb"; echo 512 > "$T/block/sda/queue/max_sectors_kb"; echo 32767 > "$T/block/sda/queue/max_hw_sectors_kb"

# interrupts CPUS...: a pretend /proc with those processors; the disk's interrupt 16 has called for nothing, 41 hasn't, 50 has no such file
interrupts() {
	rm -rf "$T/proc"; mkdir -p "$T/proc/irq"/{16,41,50}; { printf '    '; printf '       %s' "$@"; echo; printf ' 16:'; printf '        617' "$@"; echo '     MPIC 1   13 Level     pata-macio'; } > "$T/proc/interrupts"
	for i in 16 41 50; do echo 3 > "$T/proc/irq/$i/smp_affinity"; done
	printf 'count 1264\nunhandled 1\nlast_unhandled 4294782728 ms\n' > "$T/proc/irq/16/spurious"; printf 'count 0\nunhandled 0\nlast_unhandled 0 ms\n' > "$T/proc/irq/41/spurious"
}
interrupts CPU0

tree PowerBook5,4
sensors pci@f2000000/mac-io@17/via-pmu@16000 pmu BATTERY
sensors uni-n@f8000000/i2c@f8001000/fan@15c adt7460 "CPU/INTREPID BOTTOMSIDE" "CPU BOTTOMSIDE" "PWR SUPPLY BOTTOMSIDE"
mkdir -p "$T/dt/uni-n@f8000000/i2c@f8001000/lmu-controller@84"
printf '\0\320\200\014' > "$T/dt/pci@f2000000/mac-io@17/via-pmu@16000/pmu-version"
facts
want "5,4: the power manager's firmware" "pmu-version: 00d0800c"
want "5,4: the battery's sensor" "sensors at pci@f2000000/mac-io@17/via-pmu@16000, compatible pmu: BATTERY"
want "5,4: the fan controller's, after it" "sensors at uni-n@f8000000/i2c@f8001000/fan@15c, compatible adt7460: CPU/INTREPID BOTTOMSIDE CPU BOTTOMSIDE PWR SUPPLY BOTTOMSIDE"
want "5,4: the keyboard light" "keyboard light controller (LMU): uni-n@f8000000/i2c@f8001000/lmu-controller@84"
want "a hard disk" "disk sda: 60 GB, scheduler mq-deadline, rotational 1, read_ahead_kb 1024, max_sectors_kb 512, max_hw_sectors_kb 32767"
if grep -qE 'PRETEND|disk sdb' "$T/out"; then echo "NOT ok: the disk's model or number, or an empty card reader"; bad=$((bad + 1)); else echo "ok: neither its model nor its number, and no empty card reader"; fi

tree PowerBook5,6
mkdir -p "$T/dt/uni-n@f8000000/i2c@f8001000/i2c-bus@0/lmu-micro@84"
facts
want "5,6: the keyboard light" "keyboard light controller (LMU): uni-n@f8000000/i2c@f8001000/i2c-bus@0/lmu-micro@84"
want "5,6: no sensors in this tree" "no sensors in the device tree (hwsensor-params-version)"

tree PowerBook5,8; facts
want "5,8: the PMU has the light" "keyboard light controller (LMU): none, the PMU has the light on this model"
tree PowerMac10,1; facts
want "mini: no keyboard light" "keyboard light controller (LMU): none"
if grep -qE 'pata-macio|^interrupt |two processors' "$T/out"; then echo "NOT ok: one processor: something about interrupts"; bad=$((bad + 1)); else echo "ok: one processor: nothing about interrupts"; fi

tree PowerMac3,6; interrupts CPU0 CPU1; facts
want "two processors: the counts, as the kernel has them" "$(sed -n 2p "$T/proc/interrupts")"
want "two processors: one that was called for nothing" "interrupt 16: may go to 3, count 1264 unhandled 1 last_unhandled 4294782728 ms"
want "two processors: one that wasn't" "interrupt 41: may go to 3, count 0 unhandled 0 last_unhandled 0 ms"
if [ "$(grep -c '^interrupt ' "$T/out")" = 2 ]; then echo "ok: nothing about one without such a file"; else echo "NOT ok: $(grep -c '^interrupt ' "$T/out") interrupts, not 2"; bad=$((bad + 1)); fi

# A GeForce's table: 3000 bytes with two screens' descriptions in it (one with a wrong sum), and 70,000 bytes.
if grep -q "GeForce's table" "$T/out"; then echo "NOT ok: a GeForce's table on a Mac without one"; bad=$((bad + 1)); else echo "ok: no GeForce, no table"; fi
tree PowerMac3,5; mkdir -p "$T/dt/pci@f0000000/NVDA,Parent@10"
python3 - "$T" <<'PY'
import random, sys
random.seed(17); b = bytearray(random.randbytes(3000))
e = bytearray(bytes.fromhex("00ffffffffffff000610159278563412") + bytes(112)); e[54:72] = bytes.fromhex("302a009851002a4030701300782d1100001e")
e[72:90] = b"\0\0\0\xff\0SECRETSERIAL1"; e[90:108] = b"\0\0\0\xfc\0Studio LCD\n  "; e[127] = -sum(e[:127]) % 256
b[1000:1128] = e; e[127] ^= 1; b[2000:2128] = e
open(sys.argv[1] + "/table", "wb").write(b)
PY
cp "$T/table" "$T/dt/pci@f0000000/NVDA,Parent@10/NVDA,BMP"; facts
want "a GeForce's table: where, how big" "GeForce's table at pci@f0000000/NVDA,Parent@10/NVDA,BMP: 3000 bytes, screens described in it: 2; packed (zlib), in hex:"
if python3 - "$T" <<'PY'
import re, sys, zlib
t = open(sys.argv[1] + "/out").read()
got = zlib.decompress(bytes.fromhex("".join(re.search(r"in hex:\n((?:[0-9a-f]+\n)+)", t).group(1).split())))
was = open(sys.argv[1] + "/table", "rb").read()
changed = [i for i in range(3000) if got[i] != was[i]]
allowed = {a + i for a in (1000, 2000) for i in [*range(12, 16), *range(77, 90)]} | {1127}
assert len(got) == 3000 and set(changed) <= allowed, changed
assert b"SECRET" not in got and b"\x78\x56\x34\x12" not in got and b"Studio LCD" in got
assert sum(got[1000:1128]) % 256 == 0 and got[2127] == was[2127]
PY
then echo "ok: ...as it is, but for the screens' serial numbers, and its sum is right again"; else echo "NOT ok: the GeForce's table isn't as it should be"; bad=$((bad + 1)); fi
head -c 70000 /dev/urandom > "$T/dt/pci@f0000000/NVDA,Parent@10/NVDA,BMP"; facts
if grep -qF "NVDA,BMP: 65536 bytes" "$T/out"; then echo "ok: no more than 64 KB of one"; else echo "NOT ok: a table of 70,000 bytes"; bad=$((bad + 1)); fi

# The folder it looks in by itself must not be a link: find stays outside one.
d=$(sed -n 's/^DT="${G4_DT:-\(.*\)}"$/\1/p' installer/g4-report)
if [ -n "$d" ] && [ "$d" != /proc/device-tree ] && [ ! -L "$d" ]; then echo "ok: looks in $d, no link"; else echo "NOT ok: looks in \"$d\""; bad=$((bad + 1)); fi
[ $bad = 0 ] && echo "report-facts: all fine" || { echo "report-facts: $bad wrong"; exit 1; }
