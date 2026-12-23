#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# While an effect plays, no window is shown half new and half old (in the forge VM). The menu bar changes just as a window
# goes into the Dock, comes back, opens or closes, and g4-shell draws it twice, its words and then the program's name again:
# it's on the screen at once, whole. (With a screen or words large enough the first counted as a large drawing, which waits
# until the effect has played, and the second didn't: "PhotosWindow", for as long as the effect lasted.) Another window's large
# drawing still waits, so that the effect is smooth, and a small one after it waits with it; a small one by itself doesn't.
#   scripts/tests/compositor-bar.sh [COMPOSITOR.c] [VAR=VALUE...]     (its environment: G4_TFP=0, its copying way)
cd "$(dirname "$0")/../.."
. scripts/tests/own-procs.sh
SRC=${1:-shell/g4-compositor.c}; [ $# -gt 0 ] && shift
T=$(mktemp -d /tmp/compositor-bar.XXXXXX); mkdir -p $T/home/.config/g4linux $T/wm; chmod 700 $T/home; X=; WM=; G=; B=; O=
cleanup() { comp_stop; kill $B $G $O $WM 2>/dev/null; sleep 0.3; kill $X 2>/dev/null; wait 2>/dev/null; rm -rf $T; }
trap cleanup EXIT
sed 's/if (strstr(renderer, "softpipe") || strstr(renderer, "llvmpipe")) {/if (0) {/' "$SRC" > $T/c.c
gcc -O2 -std=gnu11 -o $T/g4-compositor $T/c.c $(pkg-config --cflags --libs gl x11 xcomposite xdamage xfixes xext cairo) -lm 2>&1 | grep error && exit 2
gcc -O2 -Wall -Wextra -o $T/xbar scripts/tests/xbar.c -lX11 && gcc -O2 -o $T/xclicks scripts/tests/xclicks.c -lX11 || exit 2
cp -r apps/wm/. $T/wm/; (cd $T/wm && make g4-wm >/dev/null 2>&1) || { echo "g4-wm didn't build"; exit 2; }
export HOME=$T/home
# (each waited for, up to a minute: a fixed second or two is too short on a busy VM)
until_ok() { local k; for k in $(seq 200); do "$@" >/dev/null 2>&1 && return 0; sleep 0.3; done; echo "waited for nothing: $*"; exit 2; }
Xvfb -displayfd 3 -screen 0 1024x768x24 -nolisten tcp -noreset +extension Composite 3> $T/display >/dev/null 2>&1 & X=$!
until_ok test -s $T/display; export DISPLAY=:$(cat $T/display)
$T/wm/g4-wm >$T/wm.log 2>&1 & WM=$!; there() { xprop -root _NET_SUPPORTING_WM_CHECK | grep -q 'window id'; }; until_ok there
mkfifo $T/in $T/out; $T/xbar < $T/in > $T/out & B=$!; exec 5> $T/in 6< $T/out
$T/xclicks window BarGenie 100 330 300 200 >/dev/null & G=$!
until_ok xdotool search --onlyvisible --class '^BarGenie$'; until_ok xdotool search --onlyvisible --name '^XbarWin$'
env G4_PACE=33 G4_EFFECTS_SLOW=16 "$@" setsid $T/g4-compositor --debug 2>$T/comp.log & COMP=$!
until_ok grep -q '^g4-compositor: effects:' $T/comp.log; grep -o 'zero copy [a-z]*' $T/comp.log; sleep 1
win=$(xdotool search --onlyvisible --class '^BarGenie$' | head -1)
xprop -id $win -f _NET_WM_ICON_GEOMETRY 32c -set _NET_WM_ICON_GEOMETRY 300,716,48,48
fail=0 n=1 was=0
look() { local a; echo "look $1" >&5; read -r a <&6; echo "$a"; }
is() { if [ "$2" = "$3" ]; then echo "   ok: $1"; else echo "   WRONG: $1: the screen has colours $2 (the large part, the small part), not $3"; fail=1; fi; }
# during WHAT COMMAND...: the command, and in the middle of its effect the drawing. (The window's old colours, or its large
# drawing not there yet, show that the effect is still playing.)
during() {
	local what=$1 k bar all; shift; was=$n; n=$((n % 6 + 1)); echo "$what"
	for k in bar win; do echo "large $k $was" >&5; echo "small $k $was" >&5; done
	for k in $(seq 100); do [ "$(look bar) $(look win)" = "$was $was $was $was" ] && break; sleep 0.2; done; sleep 0.3
	"$@"; sleep 0.8
	if [ -n "${SMALL:-}" ]; then
		echo "small win $n" >&5; sleep 0.5; is "a small drawing by itself: at once" "$(look win)" "$was $n"; return
	fi
	echo "large bar $n" >&5; echo "large win $n" >&5; sleep 0.3; echo "small bar $n" >&5; echo "small win $n" >&5; sleep 0.5
	bar=$(look bar); all=$(look win)
	is "the menu bar: new at once, all of it" "$bar" "$n $n"
	is "another window's large drawing, and a small one after it: both wait" "$all" "$was $was"
	for k in $(seq 150); do [ "$(look win)" = "$n $n" ] && break; sleep 0.2; done
	is "and when the effect has played, it's all new" "$(look win)" "$n $n"
}
two() { $T/xclicks window BarOther 400 330 250 200 >/dev/null & O=$!; }
during "into the Dock" xdotool windowminimize $win
during "out of the Dock" xdotool windowactivate $win
during "a window opens" two
during "and closes" kill $O
SMALL=1 during "into the Dock again" xdotool windowminimize $win
[ $fail = 0 ] || tail -5 $T/comp.log | sed 's/^/   /'
exit $fail
