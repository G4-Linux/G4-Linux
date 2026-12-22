#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# start-file-qemu.sh IMAGE START [MB...]: in the VM: starts a G4 Linux CD in the emulated Mac by its file
# "start" (forge/start-file.sh), as "boot cd:,\start" does at Open Firmware's prompt, and says whether Linux
# comes, with which arguments, and whether the program that unpacks it read or wrote any memory that isn't its
# own (a real Mac's firmware stops such a program; the emulated Mac's doesn't). IMAGE: the ISO, or the disc a
# Mac burns from it (macos-burn.py); it is only read. START: the same file "start". MB: the Mac's memory; 1280,
# 512 and 256 when none is given; from the second on, an argument is typed after the name too. G4_WAIT: how many
# seconds Linux may take to come (600). G4_SHOTS=DIR: a picture of the screen for each, G4_LATER seconds (60)
# after that.
set -u
here=$(cd "$(dirname "$0")" && pwd); image=$1 start=$2; shift 2; [ $# -gt 0 ] || set -- 1280 512 256
T=$(mktemp -d "${TMPDIR:-/var/tmp}/start-file.XXXXXX"); q=
trap '[ -z "$q" ] || kill $q 2>/dev/null; rm -rf "${T:?}"' EXIT
gcc -shared -fPIC -O2 -o "$T/memory.so" "$here/grub-memory.c" || exit 2
claim=$(readelf -sW "$start" | awk '$8 == "of_claim" { print "0x" $2; exit }')
[ -n "$claim" ] || { echo "$start has no names"; exit 2; }
bad=0 typed=
for mb; do
	rm -f "$T/touched" "$T/log" "$T/serial" "$T/low"
	TMPDIR=$T qemu-system-ppc -M mac99,via=pmu -cpu 7450 -m "$mb" -g 1024x768x32 -nic none \
		-drive "file=$image,format=raw,if=ide,index=2,media=cdrom,readonly=on" -boot d \
		-prom-env 'boot-device=cd:,\start' -prom-env "boot-file=$typed" -prom-env 'auto-boot?=true' -display none \
		-serial "file:$T/serial" -monitor "unix:$T/monitor,server,nowait" -no-reboot -plugin "$T/memory.so,out=$T/touched" \
		-d exec,cpu,nochain -dfilter "$claim+0x4" -D "$T/log" 2>"$T/err" & q=$!
	{ echo 500 > /proc/$q/oom_score_adj; } 2>/dev/null; linux=
	for i in $(seq "${G4_WAIT:-600}"); do sleep 1; [ ! -s "$T/touched" ] || { linux=1; break; }; [ -d /proc/$q ] || break; done
	if [ -n "$linux" ]; then echo "$mb MB of memory: Linux runs after $i s"; else
		echo "$mb MB of memory: FAILED: Linux didn't run in $i s"; bad=1
		grep -v terminating "$T/err" | head -3; tr -d '\r' < "$T/serial" | tail -n 5
	fi
	ask() { echo "$1" | socat - "UNIX-CONNECT:$T/monitor" > /dev/null 2>&1; sleep 2; }
	[ -z "$linux" ] || { sleep 5; ask "pmemsave 0 0x2000000 \"$T/low\""; }
	if [ -n "${G4_SHOTS:-}" ]; then
		[ -z "$linux" ] || sleep "${G4_LATER:-60}"
		ask "screendump $T/s.ppm"; cp "$T/serial" "$G4_SHOTS/start-$mb.log"
		python3 -c 'import sys; from PIL import Image; Image.open(sys.argv[1]).save(sys.argv[2])' "$T/s.ppm" "$G4_SHOTS/start-$mb.png"
	fi
	kill $q 2>/dev/null; wait $q 2>/dev/null; q=
	[ ! -s "$T/touched" ] || python3 -I - "$start" "$T/log" "$T/touched" "$T/low" "$typed" <<'PY' || bad=1
import re, struct, sys
d = open(sys.argv[1], "rb").read()
head = struct.unpack(">8I", d[52:84])                   # (the program is one piece)
begin, end = head[2], head[2] + head[5]
own, claims, regs, stack = [(begin, end, "the program")], [], {}, 0
def seen():                                             # of_claim(address, size, 0)
    global stack
    if regs:
        stack = max(stack, regs[1]); claims.append((regs[3], regs[3] + regs[4]))
for line in open(sys.argv[2], errors="replace"):
    if line.startswith("NIP "): seen(); regs = {}
    elif line.startswith("GPR"):
        p = line.split(); regs.update((int(p[0][3:]) + i, int(v, 16)) for i, v in enumerate(p[1:5]))
seen()
# It asks for a place of the same size 1 MB further on when the firmware refuses one.
for this, after in zip(claims, claims[1:] + [None]):
    if after != (this[0] + (1 << 20), this[1] + (1 << 20)) and this[0] >= end: own.append(this + ("claimed",))
if not begin <= stack < end: own.append(((stack & ~4095) - 0x8000, (stack & ~4095) + 0x2000, "the firmware's stack"))
touched, bad = 0, []
for line in open(sys.argv[3]):
    kind, a, b, at = line.split(); a, b, at = int(a, 16), int(b, 16), int(at, 16)
    if not begin <= at < end or kind in "RW": continue   # (what the firmware and Linux touch isn't its doing)
    touched += b - a; parts = [(a, b)]
    for x, y, _ in own: parts = [q for p, r in parts for q in ((p, min(r, x)), (max(p, y), r)) if q[0] < q[1]]
    bad += [(kind, p, r, at) for p, r in parts]
print("   its own: " + ", ".join(f"{a:#x}-{b:#x} ({what})" for a, b, what in sorted(own)))
print(f"   {touched >> 10} KB touched, {sum(r - p for _, p, r, _ in bad)} bytes of it not its own")
for kind, p, r, at in bad[:20]: print(f"   {'reads' if kind == 'r' else 'WRITES'} {p:#x}-{r:#x} ({r - p} bytes), at {at:#x}")
# The arguments, where Linux itself keeps them (it runs in the first 32 MB, "start" lies behind them). Behind
# them are the ones the kernel is built with.
want = max(re.findall(rb"g4linux\.live[ -~]*", d), key=len, default=b"?") + (b" " + sys.argv[5].encode() if sys.argv[5] else b"")
got = sorted(set(re.findall(rb"g4linux\.live[ -~]*", open(sys.argv[4], "rb").read())))
right = [g for g in got if (g + b" ").startswith(want + b" ")]
print("   Linux's arguments: " + (right[0].decode() if right else f"NOT {want.decode()!r} but {got}"))
sys.exit(1 if bad or not touched or len(own) < 2 or not right else 0)
PY
	typed="g4linux.typed=1"
done
[ $bad = 0 ] && echo "start starts Linux, and keeps to its own memory" || echo "FAILED"
exit $bad
