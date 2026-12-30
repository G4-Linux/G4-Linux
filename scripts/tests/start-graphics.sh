#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# g4-start-graphics: which way of starting a Mac's graphics stays, and when. On pretend Macs (/sys, device tree, command
# line, /etc/default/grub), with a stand-in for grub-mkconfig and for the desktop.
#   bin/forge run scripts/tests/start-graphics.sh
set -u
cd "$(dirname "$0")/../.." || exit 1
P=$PWD/branding/system/g4-start-graphics; T=$(mktemp -d) || exit 1; bad=0; desk=; n=0
trap '[ -z "$desk" ] || kill $desk 2>/dev/null; rm -rf "${T:?}"' EXIT
check() { if [ "$2" = "$3" ]; then echo "ok   $1"; else echo "FAIL $1: '$2', not '$3'"; bad=$((bad + 1)); fi; }
SAFE="nouveau.modeset=0 radeon.modeset=0 video=aty128fb:off g4linux.graphics=safe"
mkdir -p "$T/bin"
# (grub-mkconfig: the menu has the words that a shell gets from the file. With "broken" beside it, it fails.)
cat > "$T/bin/grub-mkconfig" <<'X'
#!/bin/sh
[ ! -e "${G4_DEFAULT_GRUB%/*}/broken" ] || exit 1
. "$G4_DEFAULT_GRUB"; echo made >> "${G4_DEFAULT_GRUB%/*}/made"
printf 'menuentry x {\n\tlinux /boot/vmlinux root=/dev/sda3 ro %s\n}\n' "$GRUB_CMDLINE_LINUX_DEFAULT" > "$2"
X
printf '#!/bin/sh\n[ "$*" = "-o -x g4-shell" ] && cat "%s/desk" 2>/dev/null\n' "$T" > "$T/bin/pgrep"      # (somebody's desktop: none yet)
chmod +x "$T/bin/grub-mkconfig" "$T/bin/pgrep"
mac() { # DEVICE DRIVER MODEL: another Mac (in M) with that NVIDIA chip, Apple's own, and the installer's /etc/default/grub
	n=$((n + 1)); M="$T/mac$n"; D="$M/sys/bus/pci/devices/0000:00:10.0"
	mkdir -p "$D/of_node" "$M/dt" "$M/sys/bus/pci/drivers/nouveau"; : > "$D/of_node/NVDA,BMP"
	echo 0x030000 > "$D/class"; echo 0x10de > "$D/vendor"; echo "$1" > "$D/device"; driver "$2"
	printf '%s\0MacRISC2\0' "$3" > "$M/dt/compatible"
	printf '# Written by g4-install.\nGRUB_TIMEOUT=3\nGRUB_CMDLINE_LINUX_DEFAULT="quiet splash"\nGRUB_TOP_LEVEL="/boot/x"' > "$M/grub"
	cp "$M/grub" "$M/grub.was"; [ "${4:-}" = "no menu" ] || echo "menuentry old { linux /boot/vmlinux root=/dev/sda3 }" > "$M/grub.cfg"
}
driver() { rm -f "$D/driver"; [ "$1" = none ] || ln -s ../../../bus/pci/drivers/nouveau "$D/driver"; }
run() { # WORDS OF THIS START, COMMAND
	echo "root=/dev/sda3 ro $1" > "$M/cmdline"
	PATH="$T/bin:$PATH" G4_SYSFS="$M/sys" G4_DT="$M/dt" G4_CMDLINE="$M/cmdline" G4_DEFAULT_GRUB="$M/grub" G4_GRUB_CFG="$M/grub.cfg" \
		G4_INPUT="$T/input" G4_USED=1 G4_LOOK=1 timeout 20 bash "$P" "$2"
}
# What the keyboard and the mouse say: KIND WHICH VALUE, in this machine's own order of bytes, 16 bytes each as on a G4.
event() { python3 -c 'import struct, sys; a = [int(x) for x in sys.argv[1:]]; sys.stdout.buffer.write(struct.pack("=IIHHi", 1, 2, *a))' "$@"; }
mkdir -p "$T/input"; : > "$T/input/event0"; : > "$T/input/event1"
default() { sh -c '. "$1"; echo "$GRUB_CMDLINE_LINUX_DEFAULT"' sh "$M/grub"; }
menu() { sed -n 's/.*root=[^ ]* ro //p' "$M/grub.cfg"; }
here() { run quiet here; echo $?; }

echo "1. which Macs"
mac 0x0171 none PowerMac3,5; check "a Power Mac G4's GeForce 4 MX" "$(here)" 0
mac 0x0179 none PowerBook6,1; check "the first 12-inch's 420 Go" "$(here)" 0
mac 0x0189 none PowerMac6,1; check "a 17-inch iMac G4 of 2003 with the GeForce 4 MX" "$(here)" 0
mac 0x0329 nouveau PowerMac6,1; check "...with the GeForce FX: no" "$(here)" 1
mac 0x0171 nouveau PowerMac4,5; check "the 17-inch iMac G4 of 2002: no" "$(here)" 1
mac 0x0110 nouveau PowerMac4,2; check "a GeForce2 MX: no" "$(here)" 1
mac 0x0171 none PowerMac3,5; rm "${D:?}/of_node/NVDA,BMP"; check "a PC's card: no" "$(here)" 1

echo "2. nobody at the desktop"
mac 0x0171 nouveau PowerMac3,5; run quiet update; check "an update: nothing is kept" "$(default)" "quiet splash"
run "nouveau.modeset=1 g4linux.graphics=own" used & w=$!; sleep 3
check "a start with its own driver: it waits" "$(kill -0 $w 2>/dev/null && echo waits, "$(default)")" "waits, quiet splash"
sleep 600 & desk=$!; echo $desk > "$T/desk"; sleep 4
check "...the desktop is there by itself (automatic login), and nobody at it: it waits" "$(kill -0 $w 2>/dev/null && echo waits, "$(default)")" "waits, quiet splash"
{ event 2 0 1; event 0 0 0; event 1 30 0; event 0 0 0; } > "$T/input/event1"; sleep 4
check "...the mouse is knocked, a key let go of: it waits" "$(kill -0 $w 2>/dev/null && echo waits, "$(default)")" "waits, quiet splash"
{ event 1 30 1; event 0 0 0; } > "$T/input/event0"
wait $w; check "...until a key is pressed: then it stays" "$(default)" "quiet splash nouveau.modeset=1"
sleep 1

echo "3. somebody at the desktop"
check "...in GRUB's menu, too" "$(menu)" "quiet splash nouveau.modeset=1"
check "the file as it was, and one line more" "$(diff <(cat "$M/grub.was"; echo) "$M/grub" | grep -c '^[<>]')" 1
run "quiet splash nouveau.modeset=1" used; check "the next start: nothing to do" "$(grep -c made "$M/made")" 1
cp "$M/grub" "$M/kept"; run "quiet splash nouveau.modeset=1" update; check "an update: it stays" "$(cmp "$M/grub" "$M/kept" && default)" "quiet splash nouveau.modeset=1"
run "quiet splash nouveau.modeset=1 g4linux.graphics=nogl" used; check "a start without 3D changes nothing" "$(default)" "quiet splash nouveau.modeset=1"
driver none; run "quiet splash nouveau.modeset=1 $SAFE" used
check "after Safe graphics was used, that stays, in its place" "$(default), $(menu)" "quiet splash $SAFE, quiet splash $SAFE"
check "...in one line still" "$(diff <(cat "$M/grub.was"; echo) "$M/grub" | grep -c '^[<>]')" 1
mac 0x0171 none PowerMac3,5; run "quiet splash" used; check "Open Firmware's screen by the kernel's own choice: nothing to keep" "$(default)" "quiet splash"
run "quiet splash nouveau.modeset=1 g4linux.graphics=own" used; check "its own driver asked for, and not there: nothing to keep" "$(default)" "quiet splash"
mac 0x0171 nouveau PowerMac3,5; run "quiet splash" update
check "an update on a Mac that shows a picture with it: it stays" "$(default), $(menu)" "quiet splash nouveau.modeset=1, quiet splash nouveau.modeset=1"
mac 0x0171 none PowerMac3,5; run "quiet splash $SAFE" update; check "an update in Safe graphics, with a kernel that would start its driver: that stays" "$(default)" "quiet splash $SAFE"
mac 0x0171 nouveau PowerMac3,5; : > "$M/broken"; run "quiet splash" update; check "GRUB's menu can't be made: it says so" $? 1
check "...the old menu and the old file stay" "$(cmp "$M/grub" "$M/grub.was" && cat "$M/grub.cfg")" "menuentry old { linux /boot/vmlinux root=/dev/sda3 }"
check "...and no other file is left" "$(ls "$M" | tr '\n' ' ')" "broken cmdline dt grub grub.cfg grub.was sys "
mac 0x0329 nouveau PowerBook6,2; run "quiet splash" update; run "quiet splash $SAFE" used
check "the 12-inch with the GeForce FX: nothing, whatever it's started with" "$(cmp "$M/grub" "$M/grub.was" && cat "$M/grub.cfg")" "menuentry old { linux /boot/vmlinux root=/dev/sda3 }"

echo "4. the installer"
mac 0x0329 none PowerBook6,2 "no menu"
run "g4linux.live quiet" installed; check "started as usual: nothing" "$? $(default)" "0 quiet splash"
run "g4linux.live $SAFE" installed; check "from Safe graphics: the new system starts so" "$? $(default)" "0 quiet splash $SAFE"
run "g4linux.live $SAFE" installed; check "...once, if it's asked twice" "$(grep -c 'g4-start-graphics$' "$M/grub")" 1
run "quiet splash $SAFE" used; check "...and goes on so" "$(default)" "quiet splash $SAFE"
driver nouveau; run "quiet splash g4linux.graphics=own" used; check "...until its own driver was chosen, and used" "$(default)" "quiet splash"
mac 0x0171 none PowerMac3,5 "no menu"; run "g4linux.live $SAFE" installed; check "a GeForce 4 MX from Safe graphics" "$(default)" "quiet splash $SAFE"
driver nouveau; run "quiet splash nouveau.modeset=1 g4linux.graphics=own" used; check "...then with its own driver" "$(default)" "quiet splash nouveau.modeset=1"
mac 0x0171 nouveau PowerMac3,5 "no menu"; run "g4linux.live nouveau.modeset=1 g4linux.graphics=own" installed
check "a GeForce 4 MX with its own driver" "$(default)" "quiet splash nouveau.modeset=1"
rm "${M:?}/grub"; run "g4linux.live" used; check "the disc itself: nothing to keep, nothing to wait for" $? 0
echo; [ $bad = 0 ] && echo "start-graphics: all fine" || { echo "start-graphics: $bad wrong"; exit 1; }
