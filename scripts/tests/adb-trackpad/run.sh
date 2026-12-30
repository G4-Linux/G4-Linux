#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Two fingers on the ADB trackpad (kernel/patches/linux/0106): the driver itself with a pretend ADB bus and input layer. Off, it asks and tells
# exactly what it did before, call by call, for random packets of every length from pads, mice, the keyboard and the buttons; on, two fingers turn a wheel.
#   scripts/tests/adb-trackpad/run.sh ADBHID.C [BEFORE.C [RECORDING...]]
# (drivers/macintosh/adbhid.c from a patched tree, and from one without 0106; what probe.py --watch --raw wrote on a real Mac)
set -u
here=$(cd "$(dirname "$0")" && pwd); T=$(mktemp -d); trap 'rm -r "${T:?}"' EXIT; bad=0 SRC=$1 OLD=${2:-}
make() { mkdir -p "$T/$1"; cp "$here/pretend.h" "$T/$1/"; sed -e '/^#include/d' "$2" > "$T/$1/driver.c"; cp "$here/$3.c" "$T/$1/"
	gcc -g -fsanitize=undefined,address -fno-sanitize-recover=all -Wall -Wno-unused -Wno-format-truncation ${4:-} -o "$T/$1/$3" "$T/$1/$3.c" || exit 2; }
make after "$1" fingers; "$T/after/fingers" || bad=1
if [ $# -gt 1 ]; then
	make after "$1" packets; make before "$2" packets; n=0; lines=0
	for seed in $(seq 1 60); do
		"$T/before/packets" $seed 3000 > "$T/b" && "$T/after/packets" $seed 3000 > "$T/a" || { echo "FAIL seed $seed: it ends early"; bad=1; }
		cmp -s "$T/a" "$T/b" || { echo "FAIL seed $seed: off isn't as before"; diff "$T/b" "$T/a" | head -5; bad=1; n=$((n + 1)); }; lines=$((lines + $(wc -l < "$T/b")))
	done
	echo "off, against the driver before: 60 Macs, 3000 packets each, $lines calls, $n of them different Macs"
fi
shift; [ $# -lt 2 ] || { shift; make after "$SRC" recorded -DTWO; make before "$OLD" recorded
	for f; do "$T/before/recorded" off < "$f" > "$T/b"; "$T/after/recorded" off < "$f" > "$T/a"; "$T/after/recorded" on < "$f" > "$T/o"; echo "$(basename "$f"): $(wc -l < "$T/b") packets"
		[ -s "$T/b" ] && cmp -s "$T/a" "$T/b" && echo "ok   off: every packet as before" || { echo "FAIL off isn't as before"; bad=1; }
		paste -d ' ' "$T/b" "$T/o" | awk -v v="${V:-0}" '
			# a touch: until no finger is left. b: before (columns 1 to 10), on: 11 to 20
			function done() { if (n) { t++; if (two) { tw++; printf "     step %d, %7.2f to %7.2f s, two fingers in %d of %d packets: the wheel turns %d down, %d across (120 a step); pointer %d %d, before %d %d\n", s, from, to, two, n, wy, wx, ox, oy, bx, by } else if (d || wy || wx) { print "FAIL one finger alone, step " s " at " from; f = 1 } } n = two = wx = wy = ox = oy = bx = by = d = 0 }
			$3 == 0 { done();  if ($4 $5 $6 != $14 $15 $16 || $17 $18 != "00") { print "FAIL a finger lifts at " $2; f = 1 } s = $1; next }
			{ if (!n++) { from = $2; s = $1 } to = $2; two += $3 == 2; bx += $4; by += $5; ox += $14; oy += $15; wy += $17; wx += $18; if ($4 " " $5 " " $6 != $14 " " $15 " " $16) d++; N[$1]++; WY[$1] += $17 < 0 ? -$17 : $17; WX[$1] += $18 < 0 ? -$18 : $18 }
			END { done(); for (i in N) printf "     step %d: %d packets, the wheel turned %.1f steps up and down, %.1f across, back and forth added up\n", i, N[i], WY[i] / 120, WX[i] / 120 | "sort"; close("sort"); printf "%s   on: %d touches, %d of them with two fingers; the others move the pointer as before and turn nothing\n", f ? "FAIL" : "ok", t, tw; exit f }' || bad=1
	done; }
exit $bad
