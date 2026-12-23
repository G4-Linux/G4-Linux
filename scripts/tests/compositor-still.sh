#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Settings > Accessibility > Reduce motion (in the forge VM): "motion=reduced" in _G4_ACCESS on the root window
# leaves out the Genie, the cube and wobbly windows whatever the effects file says, at once and until it goes;
# and the overview's windows are in their places at once. Another word there (text=130) changes nothing.
#   scripts/tests/compositor-still.sh [COMPOSITOR.c]
cd "$(dirname "$0")/../.."
. scripts/tests/own-procs.sh   # (processes stopped only by what was saved: no pattern kills)
SRC=${1:-shell/g4-compositor.c}
T=$(mktemp -d /var/tmp/compositor-still.XXXXXX) || exit 2
mkdir -p $T/home/.config/g4linux; chmod 700 $T/home
printf 'fade=1\ngenie=1\ncube=1\nwobbly=1\n' > $T/home/.config/g4linux/effects
cleanup() { comp_stop; kill $W1 $W2 2>/dev/null; sleep 0.3; kill $X 2>/dev/null; wait 2>/dev/null; rm -rf "${T:?}"; }
trap cleanup EXIT
sed 's/if (strstr(renderer, "softpipe") || strstr(renderer, "llvmpipe")) {/if (0) {/' "$SRC" > $T/c.c
gcc -O2 -std=gnu11 -o $T/g4-compositor $T/c.c $(pkg-config --cflags --libs gl x11 xcomposite xdamage xfixes xext cairo) -lm 2>&1 | grep error && exit 2
gcc -O2 -o $T/xclicks scripts/tests/xclicks.c -lX11 || exit 2
export HOME=$T/home
Xvfb -displayfd 3 -screen 0 1024x768x24 -nolisten tcp -noreset +extension Composite 3> $T/display >/dev/null 2>&1 & X=$!   # (it picks a free number itself)
for k in $(seq 100); do [ -s $T/display ] && break; sleep 0.3; done
D=$(cat $T/display); [ -n "$D" ] || { echo "   Xvfb didn't start"; exit 2; }
export DISPLAY=:$D
G4_PACE=33 G4_EFFECTS_SLOW=12 setsid $T/g4-compositor --debug 2>$T/comp.log & COMP=$!
for k in $(seq 100); do grep -q 'effects:' $T/comp.log && break; kill -0 $COMP 2>/dev/null || break; sleep .3; done     # (a busy machine)
grep -q 'effects:' $T/comp.log || { echo "   the compositor didn't start: $(tail -3 $T/comp.log)"; exit 2; }
fail=0
last() { grep '^.*effects:' $T/comp.log | tail -1 | sed 's/.*effects: //'; }
count() { grep -c 'effects:' $T/comp.log; }
is() {   # WHAT WANTED: the effects as last said, within 10 s
	local i; for i in $(seq 50); do [[ "$(last)" == $2* ]] && { echo "   ok: $1"; return; }; sleep .2; done
	echo "   WRONG: $1: $(last)"; fail=1
}
say() { [ -n "$1" ] && xprop -root -f _G4_ACCESS 8u -set _G4_ACCESS "$1" || xprop -root -remove _G4_ACCESS; }
is "as the effects file says" "shadows 0 fade 1 genie 1 cube 1 wobbly 1"
say "text=130 motion=reduced"; is "reduced: no Genie, cube or wobble" "shadows 0 fade 1 genie 0 cube 0 wobbly 0"
comp_signal USR1; sleep 1; is "the effects read again: still none" "shadows 0 fade 1 genie 0 cube 0 wobbly 0"
say ""; is "off again: as the file says" "shadows 0 fade 1 genie 1 cube 1 wobbly 1"
n=$(count); say "text=130"; sleep 1; [ "$(count)" = "$n" ] && echo "   ok: larger text alone: nothing read again" || { echo "   WRONG: larger text read the effects again"; fail=1; }
$T/xclicks window One 60 60 400 300 >/dev/null & W1=$!
$T/xclicks window Two 500 300 400 300 >/dev/null & W2=$!
sleep 6
for w in $(xwininfo -root -tree | awk '/"(One|Two)"/ {print $1}'); do xprop -id $w -f WM_STATE 32c -set WM_STATE 1; done
sleep 1
moved() {   # how much changes between 0.6 s and 6 s after the overview is asked for
	xprop -root -f _G4_OVERVIEW 8s -set _G4_OVERVIEW all; sleep 0.6; import -window root $T/a.png; sleep 6; import -window root $T/b.png
	xprop -root -f _G4_OVERVIEW 8s -set _G4_OVERVIEW all; sleep 6
	compare -metric AE $T/a.png $T/b.png null: 2>&1 | cut -d' ' -f1
}
a=$(moved); say "motion=reduced"; sleep 1; b=$(moved)
echo "   the overview (12 times slower): $a pixels still to change without it, $b with it"
[ "${a%%.*}" -gt 2000 ] && [ "${b%%.*}" -lt 200 ] && echo "   ok: the overview's windows are in their places at once" || { echo "   WRONG: the overview"; fail=1; }
kill -0 $COMP 2>/dev/null && echo "   ok: the compositor is still up" || { echo "   WRONG: the compositor went"; fail=1; }
exit $fail
