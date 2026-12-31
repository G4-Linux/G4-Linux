#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The volume keys (g4-shell), in the forge VM: the picture of the volume comes up low in the middle of the screen with its
# blocks lit to the level, follows each press, goes dark when muted, comes back when it's not, and is gone a moment later.
# (With no sound here the shell keeps a level of its own, as G4_SHELL_TEST has it.)
#   scripts/tests/volume-keys.sh [SHELLDIR]
cd "$(dirname "$0")/../.."
. scripts/tests/own-procs.sh
SRC=${1:-shell}; BR=$HOME/work/buildroot-ppc
T=$(mktemp -d /var/tmp/volume-keys.XXXXXX); X=; S=; fail=0
cleanup() { group_stop $S; [ -n "$X" ] && kill $X 2>/dev/null; wait 2>/dev/null; rm -rf $T; }
trap cleanup EXIT
mkdir -p $T/home/.config/g4linux $T/data/shell $T/run; chmod 700 $T/run; touch $T/home/.config/g4linux/welcomed
cp -as $BR/usr/share/g4linux/. $T/data/ 2>/dev/null; rm -f $T/data/shell/dock.conf; cp $SRC/dock.conf $T/data/shell/
cp -r $SRC $T/shell; sed -i "s|^#define DATA \"/usr/share/g4linux\"|#define DATA \"$T/data\"|" $T/shell/g4-shell.c
make -C $T/shell g4-shell > $T/build.log 2>&1 || { tail -5 $T/build.log; exit 2; }
export XDG_DATA_DIRS=$BR/usr/share:/usr/local/share:/usr/share HOME=$T/home XDG_CONFIG_HOME=$T/home/.config XDG_RUNTIME_DIR=$T/run NO_AT_BRIDGE=1 GTK_THEME=G4 G4_SHELL_TEST=1
D=; for n in $(seq 261 290); do [ -e /tmp/.X11-unix/X$n ] || [ -e /tmp/.X$n-lock ] || { D=$n; break; }; done
Xvfb :$D -screen 0 1024x768x24 -noreset -nolisten tcp > /dev/null 2>&1 & X=$!; sleep 1; export DISPLAY=:$D
# The picture: a 200x200 window, 70% of the way down the middle; its lit blocks, as drawn.
up() { xwininfo -root -tree | grep -q ' 200x200+412+437' && xwininfo -id $(xwininfo -root -tree | awk '/ 200x200\+412\+437/{print $1; exit}') | grep -q IsViewable && echo up || echo none; }
lit() {
	import -window root $T/s.png
	convert $T/s.png -crop 160x1+433+601 +repage -colorspace Gray txt:- | awk -F'[:, ()]+' '$2 == 0 && $1 % 10 == 4 { if ($3 + 0 > 170 || $4 + 0 > 170) n++ } END { print n + 0 }'
}
ok() { if [ "$2" = "$3" ]; then echo "   ok: $1"; else echo "   FAILED: $1: wanted '$3', got '$2'"; fail=1; fi; }
shown() { sleep .4; lit; }
setsid dbus-run-session -- $T/shell/g4-shell > $T/log 2>&1 & S=$!; sleep 5; kill -0 $S || { tail -5 $T/log; exit 2; }
ok "nothing at log-in" "$(up)" none
xdotool key XF86AudioRaiseVolume; a=$(shown); ok "volume up: the picture" "$(up)" up; ok "with blocks lit: $a of 16" "$([ "$a" -ge 1 ] && echo yes)" yes
xdotool key XF86AudioLowerVolume XF86AudioLowerVolume XF86AudioLowerVolume; b=$(shown); ok "three times down: fewer ($b)" "$([ "$b" -lt "$a" ] && echo yes)" yes
xdotool key XF86AudioMute; ok "mute: its blocks dark" "$(shown)" 0; ok "and the picture there" "$(up)" up
xdotool key XF86AudioMute; ok "once more: as many as before" "$(shown)" "$b"
sleep 2.5; ok "gone a moment later" "$(up)" none
[ $fail = 0 ] && echo "== passed" || echo "== FAILED"; exit $fail
