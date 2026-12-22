#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The Dock used from the keyboard (Control-Option-D, then the arrows) while the pointer moves elsewhere: the icon chosen keeps its name over
# it, and the Dock stays where it is. Let go of (Escape), the pointer has it again. In the build VM, on a screen, a bus and a home of its own:
#   scripts/tests/dock-keys.sh [FOLDER]        (its pictures go there; G4_BUILDROOT: the build root, for the pictures and the theme)
[ -n "${DOCK_KEYS_BUS:-}" ] || DOCK_KEYS_BUS=1 exec dbus-run-session -- bash "$0" "$@"
cd "$(dirname "$0")/../.." || exit 2
T=$(mktemp -d /var/tmp/dock-keys.XXXXXX) || exit 2; BR=${G4_BUILDROOT:-$HOME/work/buildroot-ppc}; D=${1:-$T}; X=; S=; bad=0
cleanup() { for p in $S $X; do kill $p 2>/dev/null; done; wait 2>/dev/null; rm -rf "${T:?}"; }
trap cleanup EXIT
mkdir -p $T/data "$D" $T/home/.config/g4linux $T/home/.config/gtk-3.0; mkdir -m 700 $T/runtime
cp -as $BR/usr/share/g4linux/. $T/data/ 2>/dev/null
printf '[Settings]\ngtk-theme-name = G4\ngtk-icon-theme-name = G4\ngtk-font-name = Inter 10\ngtk-enable-animations = false\n' > $T/home/.config/gtk-3.0/settings.ini
touch $T/home/.config/g4linux/welcomed; cp -a shell $T/shell
sed -i "s|^#define DATA \"/usr/share/g4linux\"|#define DATA \"$T/data\"|" $T/shell/g4-shell.c
make -s -C $T/shell g4-shell CFLAGS="-O1 -g" 2>&1 | grep -E 'warning|error' && exit 2
Xvfb -displayfd 3 -screen 0 1024x768x24 -nolisten tcp -noreset 3> $T/display > /dev/null 2>&1 & X=$!
for i in $(seq 100); do [ -s $T/display ] && break; sleep .2; done; [ -s $T/display ] || { echo "Xvfb didn't start"; exit 2; }
export DISPLAY=:$(cat $T/display) HOME=$T/home XDG_CONFIG_HOME=$T/home/.config XDG_CACHE_HOME=$T/home/.cache XDG_DATA_HOME=$T/home/.local/share XDG_RUNTIME_DIR=$T/runtime
export XDG_DATA_DIRS=$BR/usr/share:/usr/share LANG=C.UTF-8 NO_AT_BRIDGE=1 GTK_MODULES= G4_SHELL_TEST=1
$T/shell/g4-shell 2> $T/log > /dev/null & S=$!
for i in $(seq 100); do xdotool search --name '^menubar$' > /dev/null 2>&1 && break; sleep .3; done; sleep 4
look() { sleep 1.2; import -window root -crop 1024x118+0+650 +repage "$D/dock-$1.png"; }        # (the Dock, and the names over it)
differ() { compare -metric AE "$D/dock-$1.png" "$D/dock-$2.png" null: 2>&1 | cut -d' ' -f1 | cut -d. -f1; }
is() { if [ "$2" "$3" "$4" ]; then echo "ok   $1 ($2 pixels)"; else echo "FAIL $1: $2 pixels, not $3 $4"; bad=1; fi; }
xdotool mousemove 500 300; look rest
xdotool key ctrl+alt+d; sleep .5; xdotool key Right; sleep .2; xdotool key Right; look chosen
is "chosen with the keys, an icon is ringed and has its name over it" "$(differ rest chosen)" -gt 500
for x in 480 420 300 180 90 200 640; do xdotool mousemove $x 330; sleep .1; done; look moved
is "the pointer moved about elsewhere: the Dock and the name are as they were" "$(differ chosen moved)" -eq 0
xdotool key Right; look next
is "another chosen: the name goes along" "$(differ moved next)" -gt 500
xdotool key Escape; look after
is "let go of: as at first" "$(differ rest after)" -eq 0
xdotool mousemove 400 740; sleep .3; xdotool mousemove 404 742; look pointer
is "and the pointer has it again: its icon larger, with its name" "$(differ rest pointer)" -gt 2000
xdotool key ctrl+alt+d; sleep .5; xdotool key Right; look both; for x in 500 300 640; do xdotool mousemove $x 330; sleep .1; done; look away
is "the keys while the pointer is over the Dock, and it moves off: nothing changes" "$(differ both away)" -eq 0
xdotool key Escape; look last
is "let go of with the pointer elsewhere: as at first" "$(differ rest last)" -eq 0
kill -0 $S 2>/dev/null && echo "ok   the shell is still up" || { echo "FAIL the shell went"; tail -5 $T/log; bad=1; }
exit $bad
