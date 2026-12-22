#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The menu beside Mac OS (g4-macos-boot), run by a firmware: the emulator's own starts a small
# disk whose bootstrap partition has the menu as its BootX, with a pretend GRUB beside it and
# a pretend Mac OS X on the next partition. Each of those is a boot script that writes who it
# is into the emulated Mac's memory, where the test looks.
#   nothing pressed, and Return: GRUB;  X: the other partition
# The emulator's firmware has no $boot, as a Mac's does, so here the menu is given one, made
# of what the emulator's own "boot" does. What only a Mac can show: its own firmware.
# Runs inside the forge VM, with the build root's hfsutils:  scripts/tests/macos-menu.sh
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
. "$ROOT/forge/lib.sh"
Q=$(command -v qemu-ppc-static || command -v qemu-ppc)
[ -n "$Q" ] && [ -x "$BR/usr/bin/hformat" ] || { echo "needs qemu-ppc, and hfsutils in the build root" >&2; exit 2; }
T="$(mktemp -d /var/tmp/macos-menu.XXXXXX)" || exit 2
qpid=
trap '[ -z "$qpid" ] || kill "$qpid" 2>/dev/null; rm -rf "${T:?}"' EXIT
hfs() { local p=$1; shift; HOME="$T" "$Q" -cpu 7447a -L "$BR" "$BR/usr/bin/$p" "$@" >/dev/null; }

# The menu, for the bootstrap partition 2 and a Mac OS X on partition 3.
C=System/Library/CoreServices
mkdir -p "$T/2/$C" "$T/3/$C"; touch "$T/2/$C/grub.elf" "$T/3/$C/BootX"
printf '<dict>\n\t<key>ProductVersion</key>\n\t<string>10.5.8</string>\n</dict>\n' > "$T/3/$C/SystemVersion.plist"
G4_MODEL=PowerBook6,2 G4_MACOS_ROOTS="/dev/sda2=$T/2 /dev/sda3=$T/3" sh "$ROOT/branding/system/g4-macos-boot" --script 2 /dev/sda |
  awk '{print} /^<BOOT-SCRIPT>$/ {print ": $boot $load go ;"}' > "$T/menu"
grep -q "Press X" "$T/menu" || { echo "g4-macos-boot made no menu"; exit 1; }
printf '<CHRP-BOOT>\n<BOOT-SCRIPT>\n" This is GRUB" type cr h# 47525542 h# 700000 l!\n</BOOT-SCRIPT>\n</CHRP-BOOT>\n' > "$T/GRUB"
printf '<CHRP-BOOT>\n<BOOT-SCRIPT>\n" This is the other" type cr h# 4f544852 h# 700000 l!\n</BOOT-SCRIPT>\n</CHRP-BOOT>\n' > "$T/OTHER"

# volume FILE NAME BOOTX [GRUB]: a blessed HFS volume of 4 MB
volume() {
  truncate -s 4M "$1" && hfs hformat -l "$2" "$1" && hfs hmount "$1" || return 1
  hfs hmkdir :System && hfs hmkdir :System:Library && hfs hmkdir :System:Library:CoreServices &&
    hfs hcopy -r "$3" :System:Library:CoreServices:BootX && hfs hattrib -t tbxi -c chrp :System:Library:CoreServices:BootX &&
    { [ -z "${4:-}" ] || hfs hcopy -r "$4" :System:Library:CoreServices:grub.elf; } &&
    hfs hattrib -b :System:Library:CoreServices && hfs humount
}
volume "$T/v2" bootstrap "$T/menu" "$T/GRUB" && volume "$T/v3" "Macintosh HD" "$T/OTHER" || { echo "no volumes"; exit 1; }
truncate -s 16M "$T/disk" && parted -s "$T/disk" mklabel mac unit MiB mkpart bootstrap hfs 1 5 mkpart macosx hfs 5 9 set 2 boot on || exit 1
dd if="$T/v2" of="$T/disk" bs=1M seek=1 conv=notrunc status=none; dd if="$T/v3" of="$T/disk" bs=1M seek=5 conv=notrunc status=none

fail=0
# start KEY WHO WHAT: the Mac starts, KEY is pressed again and again (or none is), and WHO is
# what starts
start() {
  local who
  rm -f "$T/monitor"
  qemu-system-ppc -M mac99,via=pmu -cpu 7450 -m 256 -drive "file=$T/disk,format=raw,if=ide,index=0" \
    -boot c -prom-env 'boot-device=hd:2,\System\Library\CoreServices\BootX' -nic none \
    -monitor "unix:$T/monitor,server=on,wait=off" -display none -serial null 2>"$T/err" &
  qpid=$!
  who=$(python3 - "$T/monitor" "$1" <<'PY'
import re, socket, sys, time
for i in range(100):
    try: s = socket.socket(socket.AF_UNIX); s.connect(sys.argv[1]); break
    except OSError: time.sleep(.1)
s.settimeout(.2); end = time.time() + 60; got = ""
while time.time() < end:
    s.sendall((("sendkey %s\n" % sys.argv[2]) if sys.argv[2] else "").encode() + b"xp /1wx 0x700000\n")
    time.sleep(.5)
    try: got += s.recv(65536).decode("latin-1")
    except TimeoutError: pass
    w = re.findall(r"0+700000: 0x([0-9a-f]{8})", got)
    if w and w[-1] in ("47525542", "4f544852"):
        print({"47525542": "GRUB", "4f544852": "OTHER"}[w[-1]]); break
PY
)
  kill "$qpid" 2>/dev/null; wait "$qpid" 2>/dev/null; qpid=
  if [ "$who" = "$2" ]; then echo "PASS  $3"; else echo "FAIL  $3 (${who:-nothing} starts)"; cat "$T/err"; fail=1; fi
}
start "" GRUB "nothing pressed: GRUB, by itself"
start ret GRUB "Return: GRUB"
start x OTHER "X: the other partition"
exit "$fail"
