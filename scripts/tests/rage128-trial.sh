#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# g4-rage128 (overlay/x11-drivers/xf86-video-r128) on pretend Macs: a Mac with another graphics
# chip is left alone, in one sentence; a Rage 128 is tried only where that is safe; and "on" does
# nothing without a yes. In a user namespace of its own, where it is root over nothing: neither X
# nor this machine's settings are touched. What it does on a screen: in QEMU, by hand.
#   scripts/tests/rage128-trial.sh          (Linux)
set -u
cd "$(dirname "$0")/../.."
if [ -z "${INSIDE:-}" ]; then exec env INSIDE=1 unshare --user --map-root-user --mount --pid --fork --mount-proc bash "$0" "$@"; fi
mount -t tmpfs tmpfs /run || exit 1
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
pass=0; fail=0
ok() { if [ "$1" = 0 ]; then echo "ok   $2"; pass=$((pass + 1)); else echo "FAIL $2: $(head -3 "$T/out")"; fail=$((fail + 1)); fi; }
# The command with a driver and a check program beside it, as from a folder (no X here)
mkdir "$T/kit"; cp overlay/x11-drivers/xf86-video-r128/files/g4-rage128 "$T/kit/"
echo "the chip's drawing engine doesn't answer" > "$T/kit/r128_drv.so"; printf '#!/bin/sh\nexit 0\n' > "$T/kit/rage128-chip"; chmod 755 "$T"/kit/*
# mac NAME FRAMEBUFFER VENDOR DEVICE [VENDOR DEVICE]
mac() {
	N=$1; S=$T/$1/sys; E=$T/$1/X11; mkdir -p "$S/class/graphics/fb0" "$E/xorg.conf.d"; echo "$2" > "$S/class/graphics/fb0/name"; echo 1024,768 > "$S/class/graphics/fb0/virtual_size"; shift 2
	local n=16 d=$S/bus/pci/devices/0000:00:0b.0; mkdir -p "$d"; echo 0x060000 > "$d/class"; echo 0x106b > "$d/vendor"; echo 0x0034 > "$d/device"
	while [ $# -gt 1 ]; do d=$S/bus/pci/devices/0000:00:$n.0; mkdir -p "$d"; echo 0x030000 > "$d/class"; echo "$1" > "$d/vendor"; echo "$2" > "$d/device"; n=$((n + 1)); shift 2; done
}
trial() { G4_SYS=$S G4_ETC=$E bash "$T/kit/g4-rage128" "$@" > "$T/out" 2>&1 < /dev/null; }
left_alone() { [ ! -e /run/rage128-trial ] && [ -z "$(ls "$E/xorg.conf.d" | grep trial)" ]; }
other() {      # another chip: one sentence for every command, and nothing touched
	mac "$@"; local c bad=0
	for c in check measure "on" "on 5 yes" keep off status watch back ""; do
		trial $c; { [ $? = 1 ] && [ "$(wc -l < "$T/out")" = 1 ] && grep -q "isn't an ATI Rage 128, so there is nothing to try here, and nothing was changed" "$T/out" && left_alone; } || { bad=1; break; }
	done; ok $bad "$1: said in one sentence, nothing done"
}
other "GeForce FX (12-inch)" nouveaudrmfb 0x10de 0x0329
other "GeForce4 MX (iMac G4)" nouveaudrmfb 0x10de 0x0189
other "Radeon 9700 (15-inch)" radeondrmfb 0x1002 0x4e56
other "Radeon 9200 (Mac mini)" radeondrmfb 0x1002 0x5962
other "Radeon 7500 (Titanium)" radeondrmfb 0x1002 0x4c57
other "Radeon M6 (Titanium)" radeondrmfb 0x1002 0x4c59
other "Rage Pro, older than the 128" "ATY Rage LT" 0x1002 0x4c50
other "no graphics chip" "OFfb" 
for c in "0x4c46 PowerBook" "0x4c45 PowerBook-E" "0x5046 Cube" "0x5245 Power-Mac-PCI" "0x5452 Xserve"; do
	mac "${c#* }" "ATY Rage128" 0x1002 "${c% *}"; trial check; ok $? "a Rage 128 (${c% *}): can try it"; left_alone; ok $? "   and only asking changed nothing"
done
mac two "ATY Rage128" 0x1002 0x5046 0x10de 0x0110; trial on 5 yes; [ $? != 0 ] && grep -q "more than one graphics card" "$T/out" && left_alone; ok $? "a second graphics card: left alone"
mac safe "OFfb ATY,Rage" 0x1002 0x5046; trial on 5 yes; [ $? != 0 ] && grep -q "Safe graphics" "$T/out" && left_alone; ok $? "Safe graphics: left alone"
mac own "ATY Rage128" 0x1002 0x5046; printf 'Section "Screen"\n\tIdentifier "Mine"\nEndSection\n' > "$E/xorg.conf.d/50-mine.conf"; trial on 5 yes; [ $? != 0 ] && grep -q "50-mine.conf" "$T/out" && left_alone; ok $? "the owner's own screens for X: left alone"
# (G4 Linux's own file, with the size the monitor asks for, isn't the owner's: the trial's X takes that size)
printf '# The size this Mac'"'"'s monitor asks for, from what it says of itself (g4-fb-size).\nSection "Monitor"\n\tIdentifier "G4 monitor"\n\tModeline "1920x1080" 148.500 1920 2008 2056 2200 1080 1084 1089 1125 +hsync +vsync\nEndSection\nSection "Screen"\n\tIdentifier "G4 screen"\nEndSection\n' > "$T/sized"
for f in 10-g4-graphics.conf 15-g4-screen.conf; do
	mac "sized-${f%%-*}" "ATY Rage128" 0x1002 0x5046; cp "$T/sized" "$E/xorg.conf.d/$f"; trial check; ok $? "a larger monitor ($f): can try it"
	(eval "$(sed -n '/^sized()/p;/^monitor()/,/^}/p;/^conf()/,/^}$/p' "$T/kit/g4-rage128")"; ETC=$E DEPTH=24 FILM= RUN=$T/run conf r128) > "$T/out"
	[ "$(grep -c 'Modeline "1920x1080" 148.500' "$T/out")" = 1 ] && grep -q 'Modes "1920x1080"' "$T/out" && ! grep -q "G4 monitor" "$T/out"; ok $? "   and the trial's X takes its size"
done
# (Above 125 MHz the driver offers its film picture only if it's asked to: by the film step, not by a desktop or a measurement.)
given() { (eval "$(sed -n '/^sized()/p;/^monitor()/,/^}/p;/^conf()/,/^}$/p' "$T/kit/g4-rage128")"; ETC=$E DEPTH=24 FILM=$1 RUN=$T/run conf r128) > "$T/out"; grep -c 'Option "FilmAbove125MHz" "on"' "$T/out"; }
[ "$(given "") $(given 1)" = "0 1" ] && [ "$(sed -n '/^film()/,/^}/p' "$T/kit/g4-rage128" | grep -c 'FILM=1')" = 1 ] && [ "$(grep -cE 'FILM=.' "$T/kit/g4-rage128")" = 2 ] && grep -q '^FILM= ' "$T/kit/g4-rage128"; ok $? "only the film step asks for the chip's film picture on a large screen"
mac mixed "ATY Rage128" 0x1002 0x5046; cp "$T/sized" "$E/xorg.conf.d/10-g4-graphics.conf"; printf 'Section "ServerLayout"\nEndSection\n' > "$E/xorg.conf"; trial on 5 yes; [ $? != 0 ] && grep -q "xorg.conf)" "$T/out" && left_alone; ok $? "the owner's own beside it: left alone"
mac plain "ATY Rage128" 0x1002 0x5046; cp "$T/kit/r128_drv.so" "$T/good"; echo "the driver as released" > "$T/kit/r128_drv.so"; trial on 5 yes; [ $? != 0 ] && grep -q "Software Update" "$T/out" && left_alone; ok $? "a driver without our patch: not started"; cp "$T/good" "$T/kit/r128_drv.so"
mac cube "ATY Rage128" 0x1002 0x5046
trial on; [ $? != 0 ] && grep -q "LOGS YOU OUT" "$T/out" && grep -q "Save your work" "$T/out" && grep -q "nothing was changed" "$T/out" && left_alone; ok $? "on, without a terminal or a yes: says what it does, and does nothing"
for a in no y "" YES; do
	printf '%s\n' "$a" | G4_SYS=$S G4_ETC=$E script -qec "bash $T/kit/g4-rage128 on" /dev/null > "$T/out" 2>&1; grep -q "Nothing was changed" "$T/out" && grep -q "LOGS YOU OUT" "$T/out" && left_alone; ok $? "on, answered '$a' in a terminal: nothing done"
done
trial on 0 yes; [ $? != 0 ] && left_alone; ok $? "on for 0 minutes: no"
trial on 61 yes; [ $? != 0 ] && left_alone; ok $? "on for 61 minutes: no"
trial keep; [ $? != 0 ] && grep -q "isn't on" "$T/out" && left_alone; ok $? "keep, when it isn't on"
trial off; [ $? = 0 ] && grep -q "isn't on: nothing was changed" "$T/out" && left_alone; ok $? "off, when it isn't on: nobody is logged out"
ln -s /run/rage128-trial/desktop.conf "$E/xorg.conf.d/05-rage128-trial.conf"; trial keep; [ $? != 0 ] && [ ! -e /run/rage128-trial ]; ok $? "after a restart the link leads nowhere: it isn't on"
d=$S/bus/pci/devices/0000:00:16.0; mkdir -p "$S/bus/pci/drivers/aty128fb"; ln -sfn "$S/bus/pci/drivers/aty128fb" "$d/driver"; G4_SYSFS=$S G4_XORG_DIR=$E/xorg.conf.d branding/system/g4-graphics > "$T/out" 2>&1; grep -q 'Driver "fbdev"' "$E/xorg.conf.d/10-g4-graphics.conf"; ok $? "g4-graphics: a Rage 128 is on fbdev, with that link there too"
grep -rn r128 branding/system/g4-graphics > "$T/out"; [ ! -s "$T/out" ]; ok $? "g4-graphics never names r128"
# The package takes a trial's archive (in /usr/local) away, and nothing else there.
sed -n '/^pkg_postinst() {/,/^}/p' overlay/x11-drivers/xf86-video-r128/*.ebuild > "$T/post"
installed() { EROOT=$T/root bash -ec 'xorg-3_pkg_postinst() { :; }; . "$1"; pkg_postinst' x "$T/post" > "$T/out" 2>&1; }
L=$T/root/usr/local; mkdir -p "$L"/{bin,lib/rage128}; touch "$L"/lib/rage128/{g4-rage128,rage128-chip,r128_drv.so,libexa.so,fbdev_drv.so} "$L/bin/mine"; ln -s ../lib/rage128/g4-rage128 "$L/bin/g4-rage128"
installed && [ "$(cd "$L" && find . | sort | tr '\n' ' ')" = ". ./bin ./bin/mine ./lib " ]; ok $? "installed over a trial's archive: that is taken away"
installed && [ -e "$L/bin/mine" ]; ok $? "...and where there's none, nothing is done"
mkdir "$L/lib/rage128"; touch "$L/lib/rage128/notes"; ln -s /home/me/g4-rage128 "$L/bin/g4-rage128"; installed && [ -e "$L/lib/rage128/notes" ] && [ -L "$L/bin/g4-rage128" ]; ok $? "...and somebody's own files stay"
echo "$pass passed, $fail failed"; [ $fail = 0 ]
