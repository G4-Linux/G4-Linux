#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Two displays (forge VM): the menu bar and the Dock on the main display (and Launchpad,
# Search, the Dock's stacks and the screenshot toolbar with it, wherever it sits), the
# wallpaper on each, g4-wm's work area per display, and all of them following when Displays
# makes another display the main one or the displays are swapped round. Xorg's dummy driver gives two real
# RandR outputs (Xvfb takes no RandR monitors, and GTK no longer reads Xinerama). This tree's
# g4-shell, g4-wm and System Settings are built for the VM, reading G4 Linux's data from the
# build root. Then a display unplugged with windows on it, and plugged in again; and two that nobody has arranged, at login.
#   scripts/tests/dual-display.sh
set -u
cd "$(dirname "$0")/../.."
BR=$(ls -d /home/*/work/buildroot-ppc | head -1)
T=$(mktemp -d /tmp/dual-display.XXXXXX); trap 'rm -rf $T' EXIT
mkdir -p $T/shell && cp shell/*.h $T/shell/
sed "s|#define DATA \"/usr/share/g4linux\"|#define DATA \"$BR/usr/share/g4linux\"|" shell/g4-shell.c > $T/shell/g4-shell.c
gcc -O1 -std=gnu11 -w -o $T/g4-shell $T/shell/g4-shell.c $(pkg-config --cflags --libs gtk+-3.0 alsa x11 xcomposite xext xrandr xi) -lm || exit 2
cp -r apps/wm $T/wm && (cd $T/wm && make -s clean && make -s g4-wm) >/dev/null 2>&1 || exit 2
cp -r apps/settings $T/settings && (cd $T/settings && make -s clean && make -s g4-settings g4-settingsd) >/dev/null 2>&1 || exit 2
gcc -shared -fPIC -O1 -o $T/unplug.so scripts/tests/dual-display/unplug.c -ldl || exit 2
fails=0
# (Each says how it ended with its status, and must have looked at something: one that stops on a mistake of its own prints
# no FAIL. What it said last is shown then.)
run() { # run PROGRAM ARGUMENT...
	local p=$1 rc n; shift
	echo "== $p"
	python3 "scripts/tests/dual-display/$p" "$@" > $T/said 2>&1; rc=$?
	grep -E "^(ok|FAIL|==|[0-9]+ failed)" $T/said; n=$(grep -c "^ok" $T/said)
	[ $rc = 0 ] && [ "$n" -gt 0 ] && ! grep -q "^FAIL" $T/said && return
	fails=$((fails + 1)); echo "FAIL  $p ended with $rc after $n that were right"; grep -q "^FAIL" $T/said || tail -n 8 $T/said | sed 's/^/      /'
}
[ $# = 0 ] || { for p; do run "$p" $T/settings/g4-settingsd; done; echo "$fails failed"; [ $fails = 0 ]; exit; }      # (login_arrange.py alone)
run shell_dualhead.py $T/g4-shell $T/wm/g4-wm
run shell_dualhead_live.py $T/g4-shell $T/wm/g4-wm $T/settings/g4-settings
run shell_popups.py $T/g4-shell $T/wm/g4-wm
run display_unplug.py $T/settings/g4-settingsd $T/wm/g4-wm $T/unplug.so $T/g4-shell
run login_arrange.py $T/settings/g4-settingsd
echo "5 programs, $fails failed"
[ $fails = 0 ]
