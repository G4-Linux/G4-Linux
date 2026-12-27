#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# "Let the graphics chip move windows" (System Settings, Displays, on a Mac with a Rage 128): the choice that stays, and its
# guard (g4-rage128's choose, boot, guard and answer), over many pretend starts of a pretend Mac. A start whose desktop doesn't
# come up or isn't used, for whatever reason, must be followed by one on the usual driver, by itself. In namespaces of its own,
# with stand-ins for X, the desktop and the service: nothing of this machine's is touched. On a screen: in QEMU, by hand.
#   scripts/tests/rage128-choice.sh          (Linux; about two minutes)
set -u
cd "$(dirname "$0")/../.."
if [ -z "${INSIDE:-}" ]; then exec env INSIDE=1 unshare --user --map-root-user --mount --pid --fork --mount-proc bash "$0" "$@"; fi
T=$(mktemp -d); mount -t tmpfs tmpfs /run && mount -t tmpfs tmpfs /var/log || exit 1; trap 'rm -rf "$T"' EXIT
pass=0; fail=0
ok() { if [ "$1" = 0 ]; then echo "ok   $2"; pass=$((pass + 1)); else echo "FAIL $2: $(tr '\n' ' ' < "$ST" 2>/dev/null)$(tail -3 /run/rage128-trial/log 2>/dev/null)"; fail=$((fail + 1)); fi; }
S=$T/sys E=$T/X11 ST=$T/var/rage128 K=$T/kit; mkdir -p "$S/class/graphics/fb0" "$E/xorg.conf.d" "$K" "$T/bin" "$S/bus/pci/devices/0000:00:10.0" "$S/bus/pci/drivers/aty128fb"
echo "ATY Rage128" > "$S/class/graphics/fb0/name"; echo 1024,768 > "$S/class/graphics/fb0/virtual_size"
d=$S/bus/pci/devices/0000:00:10.0; echo 0x030000 > "$d/class"; echo 0x1002 > "$d/vendor"; echo 0x5046 > "$d/device"; ln -s "$S/bus/pci/drivers/aty128fb" "$d/driver"
sed "s|^PATH=/|PATH=$T/bin:/|" overlay/x11-drivers/xf86-video-r128/files/g4-rage128 > "$K/g4-rage128"; echo "the chip's drawing engine doesn't answer" > "$K/r128_drv.so"; echo an EXA > "$T/libexa.so"
# X (it answers while $T/x says so), the desktop, the check program, and the service that starts X again
printf 'import time\ntime.sleep(999)\n' > "$T/X"; cp /bin/sleep "$T/g4-shell"
printf '#!/bin/bash\ncase $1 in alive) [ "$(cat %s/x)" = answers ] ;; seen) cat %s/seen ;; esac\n' "$T" "$T" > "$K/rage128-chip"
printf '#!/bin/bash\necho "$*" >> %s/restarts\n' "$T" > "$T/bin/rc-service"; chmod 755 "$K"/* "$T/bin/rc-service"
run() { G4_SYS=$S G4_ETC=$E G4_STATE=$ST G4_EXA=$T/libexa.so G4_USED=2 G4_LOOK=1 G4_COMES=5 bash "$K/g4-rage128" "$@" > "$T/out" 2>&1 < /dev/null; }
is() { local k; for k; do grep -qx "$k" "$ST" || return 1; done; }
last() { grep -q "^last=$1 20" "$ST"; }
chips() { [ -e "$E/xorg.conf.d/05-rage128-trial.conf" ] && grep -q 'Driver "r128"' "$E/xorg.conf.d/05-rage128-trial.conf"; }       # (what X would take)
# start: the Mac starts (nothing in /run, X's log new); true if it's a start on the chip's driver
start() { pkill -x g4-shell; pkill -f "$T/X"; rm -rf /run/rage128-trial "$T/restarts" "$T/x" "$T/seen" /var/log/Xorg.0.log; run boot; chips; }
x_up() { echo answers > "$T/x"; echo "[1] (II) R128(0): up" > /var/log/Xorg.0.log; python3 "$T/X" :0 -auth "$T/auth" > /dev/null 2>&1 & sleep .3; }
login() { "$T/g4-shell" 999 & }
used() { echo "64 0" > "$T/seen"; }
fresh() { rm -f "$ST" "$E"/xorg.conf.d/*; }

! start && [ ! -e "$ST" ] && [ ! -e /run/rage128-trial ]; ok $? "nobody chose it: a start touches nothing"
run choose on && is choice=try mark=0 && ! chips; ok $? "chosen: noted, and nothing changes until a restart"
run answer keep; [ $? != 0 ] && is choice=try mark=0; ok $? "it can't be kept before it has run"
start && is choice=try mark=1 starts=1; ok $? "the next start is on it, with the mark on the disk before X"
grep -q 'ModulePath "/run/rage128-trial/modules,/usr/lib/xorg/modules"' "$E/xorg.conf.d/05-rage128-trial.conf" && [ -s /run/rage128-trial/modules/libexa.so ]; ok $? "...with the driver's own EXA, which draws a text at once"
run boot; is mark=1 starts=1 && chips; ok $? "g4-graphics run once more on the same start: nothing is counted twice"
x_up; login; used; run guard; is choice=try mark=2 fine=1 && last fine && [ -e /run/rage128-trial/ask ]; ok $? "the desktop is there and used: the question is put"
run answer keep && is choice=on mark=0 misses=0 && last kept && [ ! -e /run/rage128-trial/ask ]; ok $? "Keep: it stays"
start && is mark=1 starts=2 && { x_up; login; used; run guard; } && is choice=on mark=0 fine=2 && [ ! -e /run/rage128-trial/ask ]; ok $? "...at the next start too, without a question"
start; ! start && is choice=on mark=0 misses=1 && last no-desktop; ok $? "a start that came to nothing: the next one is on the usual driver"
start && is mark=1 misses=1; ok $? "...and the one after that tries again"
x_up; login; used; run guard; is choice=on mark=0 misses=0; ok $? "...and if that's well, it's forgotten"
start; ! start; start; ! start && is choice=off misses=2 && last no-desktop; ok $? "two in a row that came to nothing: the choice is off"
! start && ! start && is choice=off; ok $? "...and stays off"

fresh; run choose on; start; ! start && is choice=off && last no-desktop; ok $? "the first start with it came to nothing: off at once"
fresh; run choose on; start; x_up; login; used; run guard; ! start && is choice=off mark=0 && last no-answer; ok $? "nobody answered the question: the usual driver"
fresh; run choose on; start; x_up; login; used; run guard; run answer back && is choice=off && last refused && ! start; ok $? "Go Back: the usual driver from the next start"
for what in "black screen" "nobody logged in" "nothing touched since the login"; do
	fresh; run choose on; start; x_up; used; [ "$what" = "nobody logged in" ] || login
	case $what in black*) echo "1 0" > "$T/seen" ;; nothing*) echo "64 99" > "$T/seen" ;; esac
	run guard & g=$!; sleep 7; is mark=1; r=$?; kill $g 2>/dev/null; pkill -f "g4-rage128 guard"; wait $g 2>/dev/null
	[ $r = 0 ] && ! start && is choice=off; ok $? "X is there, but $what: that's not enough, and the next start is on the usual driver"
done

fresh; run choose on; start; echo "Fatal server error: R128(0)" > /var/log/Xorg.0.log; run guard; is choice=off mark=0 && last no-x && ! chips && [ "$(wc -l < "$T/restarts")" = 1 ]; ok $? "X stops as it starts: back at once, without a restart"
fresh; run choose on; start; x_up; login; used; run guard; run answer keep; start; echo "Caught signal 11, R128(0)" > /var/log/Xorg.0.log; run guard; is choice=on mark=0 misses=1 && ! chips; ok $? "...with a driver that was kept: for this start"
run boot; ! chips && is mark=0; ok $? "...which g4-graphics, run by hand, doesn't undo"
fresh; run choose on; start; x_up; login; used; echo "64 99" > "$T/seen"; (sleep 3; echo frozen > "$T/x") & run guard; is choice=off && last x-stopped && ! chips && [ -s "$T/restarts" ]; ok $? "X freezes before the desktop was used: back at once"
fresh; run choose on; start; run guard; is choice=try mark=0 starts=0 && [ ! -e "$T/restarts" ]; ok $? "a start without any X (no desktop on this Mac just now): nothing was tried"

# (a Mac with an empty clock battery: it starts in 1970, and the clock jumps to today once the network is there)
printf '#!/bin/bash\n[ "$1" = +%%s ] || exec /bin/date "$@"\nn=$(($(cat %s/jump) + 1)); echo $n > %s/jump; [ $n -gt 2 ] || { echo 3600; exit; }; exec /bin/date +%%s\n' "$T" "$T" > "$T/bin/date"; chmod 755 "$T/bin/date"
fresh; run choose on; start; echo 0 > "$T/jump"; x_up; echo no > "$T/x"; login; used; (sleep 3; echo answers > "$T/x") & run guard; is choice=try mark=2 fine=1 && [ ! -e "$T/restarts" ]; ok $? "the clock jumps while the desktop comes up: it's given its time all the same"
rm "$T/bin/date"

fresh; run choose on; start; printf 'Section "Screen"\nEndSection\n' > "$E/xorg.conf.d/50-mine.conf"; before=$(cat "$ST"); ! start && [ "$(cat "$ST")" = "$before" ]; ok $? "the owner's own settings for X since: left alone, and nothing is counted"
rm "$E/xorg.conf.d/50-mine.conf"; mv "$K/r128_drv.so" "$T/"; ! start; ok $? "the driver is gone: the usual one"; mv "$T/r128_drv.so" "$K/"
fresh; run choose on; mount -t tmpfs -o ro tmpfs "$(dirname "$ST")" 2>/dev/null; ! start; ok $? "no choice to read: the usual driver"; umount "$(dirname "$ST")"
mount --bind "$T/var" "$T/var" && mount -o remount,bind,ro "$T/var"; ! start && is choice=try mark=0; ok $? "a disk that takes no mark: the usual driver"; umount "$T/var"
printf 'choice=on\nmark=$(touch %s/bad)\nstarts=1;x\nfine=99999999999999999999\nlast=`id`\n' "$T" > "$ST"; start; is choice=on mark=1 starts=1 fine=0 && [ ! -e "$T/bad" ]; ok $? "a damaged note: only what it can be is read"
fresh; run choose on; run choose off && is choice=off && last asked && ! start; ok $? "chosen, and taken back before the restart"
fresh; run choose on; start; x_up; run off; is choice=off && ! chips && [ -s "$T/restarts" ]; ok $? "g4-rage128 off ends the choice, too"

g() { printf '#!/bin/sh\necho "$*" >> %s/asked\n' "$T" > "$T/rage"; chmod 755 "$T/rage"; rm -f "$T/asked"; echo "$1" > "$T/cmdline"
	G4_SYSFS=$S G4_XORG_DIR=$E/xorg.conf.d G4_CMDLINE=$T/cmdline G4_RAGE=$T/rage G4_FB_SIZE=/bin/false sh branding/system/g4-graphics ${2:-}  > /dev/null 2>&1; [ "$(cat "$T/asked" 2>/dev/null)" = "${3:-}" ]; }
g "quiet" "" boot && grep -q 'Driver "fbdev"' "$E/xorg.conf.d/10-g4-graphics.conf"; ok $? "g4-graphics: the usual driver as ever, then it asks for the choice"
g "quiet g4linux.graphics=safe" "" "" && g quiet --show ""; ok $? "...not with Safe graphics, nor when it's only to show"
ln -sfn "$S/bus/pci/drivers/radeon" "$d/driver"; mkdir -p "$S/bus/pci/drivers/radeon"; g quiet "" ""; ok $? "...nor on a Mac with another chip"
echo "$pass passed, $fail failed"; pkill -x g4-shell; pkill -f "$T/X"; [ $fail = 0 ]
