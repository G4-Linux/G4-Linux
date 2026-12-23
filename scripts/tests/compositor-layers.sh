#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# What's covered isn't drawn (the wallpaper under Files' desktop window, everything under a
# program's window that a menu is over), and nobody can tell: xlayers' steps, played three
# times (every layer, G4_NO_OCCLUSION=1; the top window's alone, G4_OCCLUSION=top; as it is),
# must leave the same screens, pixel by pixel; the wallpaper must be seen wherever it
# should be, and be left out where it shouldn't. And the steps once more on a compositor that
# draws each box of each frame both ways itself and compares them (layers-check.sh), so what's
# only there for a moment is looked at too: windows opening, fading, dragged, minimising.
#   scripts/tests/compositor-layers.sh [COMPOSITOR.c]     (in the forge VM)
cd "$(dirname "$0")/../.."
. scripts/tests/own-procs.sh   # (processes stopped only by what was saved: no pattern kills)
SRC=${1:-shell/g4-compositor.c}
T=$(mktemp -d /tmp/compositor-layers.XXXXXX); mkdir -p $T/home/.config/g4linux; chmod 700 $T/home
cleanup() { [ -n "$XL" ] && kill $XL 2>/dev/null; comp_stop; [ -n "$X" ] && kill $X 2>/dev/null; wait 2>/dev/null; rm -rf $T; }
trap cleanup EXIT
sed -e 's/if (strstr(renderer, "softpipe") || strstr(renderer, "llvmpipe")) {/if (0) {/' \
    -e "s|/var/tmp/dock-test/trace|$T/trace|" "$SRC" > $T/c.c; touch $T/trace; patient $T/c.c
gcc -O2 -std=gnu11 -o $T/g4-compositor $T/c.c $(pkg-config --cflags --libs gl x11 xcomposite xdamage xfixes xext cairo) -lm 2>&1 | grep error && exit 2
scripts/tests/layers-check.sh $T/c.c > $T/checked.c || exit 2
gcc -O2 -std=gnu11 -o $T/g4-compositor-checked $T/checked.c $(pkg-config --cflags --libs gl x11 xcomposite xdamage xfixes xext cairo) -lm 2>&1 | grep error && exit 2
gcc -O2 -Wall -o $T/xlayers scripts/tests/xlayers.c -lX11 -lXext || exit 2
export HOME=$T/home XDG_RUNTIME_DIR=$T/home
printf 'shadows=1\nwobbly=1\n' > $T/home/.config/g4linux/effects
unset DBUS_SESSION_BUS_ADDRESS
play() {        # NAME [VAR=value]
	local n=$1 D= i; shift
	for i in $(seq 240 289); do [ -e /tmp/.X11-unix/X$i ] || [ -e /tmp/.X$i-lock ] || { D=$i; break; }; done
	[ -z "$D" ] && { echo "no free display"; exit 2; }
	Xvfb :$D -screen 0 1024x768x24 -nolisten tcp -noreset +extension Composite >/dev/null 2>&1 & X=$!
	export DISPLAY=:$D; x_up || { echo "Xvfb :$D didn't start"; exit 2; }
	setsid env "$@" ${PROGRAM:-$T/g4-compositor} --debug 2>$T/$n.log & COMP=$!; comp_up $T/$n.log
	kill -0 -- -"$COMP" 2>/dev/null || { echo "the compositor didn't start ($n):"; tail -3 $T/$n.log; exit 2; }
	mkdir $T/$n; XLAYERS_KEEP=$T/$n XLAYERS_WAIT="$X $(pgrep -g $COMP | tr '\n' ' ')" $T/xlayers > $T/$n.out & XL=$!
	while kill -0 $XL 2>/dev/null && kill -0 -- -"$COMP" 2>/dev/null; do sleep 0.5; done
	kill -0 -- -"$COMP" 2>/dev/null || { kill $XL 2>/dev/null; wait $XL; XL=; echo "FAIL: the compositor stopped ($n), after:"; tail -1 $T/$n.out; grep -A12 "LAYERS DIFFER" $T/$n.log || tail -3 $T/$n.log; exit 1; }
	wait $XL; i=$?; XL=
	[ $i = 0 ] || { echo "the scene didn't play ($n)"; tail -3 $T/$n.log; exit 2; }
	comp_stop; kill $X; wait $X 2>/dev/null; X=
}
play all G4_NO_OCCLUSION=1
play top G4_OCCLUSION=top
play now G4_AS_IT_IS=1
PROGRAM=$T/g4-compositor-checked play checked G4_AS_IT_IS=1
fail=0
bad() { echo "FAIL: $*"; fail=1; }
for n in top now; do
	diff $T/all.out $T/$n.out > $T/d && continue
	bad "other screens than with every layer drawn ($n):"; cat $T/d
	for i in $(paste -d'|' $T/all.out $T/$n.out | awk -F'|' '$1 != $2 { printf "%02d ", NR }'); do       # (where)
		for a in all $n; do gunzip -c $T/$a/$i.ppm.gz > $T/$a.ppm; done
		echo "   screen $i: $(compare -metric AE $T/all.ppm $T/$n.ppm /dev/null 2>&1 | cut -d' ' -f1) pixels, $(convert $T/all.ppm $T/$n.ppm -compose difference -composite -threshold 0 -trim -format '%wx%h%O' info:)"
	done
done
# (Where the wallpaper must be seen, and where it mustn't. A window shaped to nothing is drawn
# whole, with every layer and in every version so far: X would show none of it.)
while read -r _ red _ what; do
	case $what in
	"the wallpaper alone"|"a strip cut"*|"the desktop's window gone"*) [ "$red" -gt 50000 ] || bad "no wallpaper: $what ($red)";;
	*) [ "$red" = 0 ] || bad "the wallpaper shows: $what ($red)";;
	esac
done < $T/now.out
c() { grep -c "$2" $T/$1.log; }
echo "frames without the wallpaper: every layer $(c all 'without the wallpaper'), top window $(c top 'without the wallpaper'), as it is $(c now 'without the wallpaper'); of $(c now 'frame: ')"
echo "frames of one window alone: $(c all 'top window only'), $(c top 'top window only'), $(c now 'top window only')"
[ "$(c all 'without the wallpaper')" = 0 ] && [ "$(c top 'without the wallpaper')" = 0 ] || bad "the switches don't switch it off"
[ "$(c now 'without the wallpaper')" -ge 5 ] || bad "the wallpaper was drawn all the same"
seen=$(grep "checked .* boxes" $T/checked.log | tail -1); echo "$seen"
for what in see-through "round corners" "a shadow" glass faded "opening or closing" "the Dock" jelly "over it all"; do
	i=$(echo "$seen" | sed -n "s/.*[:,] $what \([0-9]*\).*/\1/p"); [ "${i:-0}" -ge 3 ] || bad "not looked at, or hardly: $what (${i:-0} boxes)"
done
grep -q "LAYERS DIFFER" $T/checked.log && bad "a frame differs"
[ "$(sed -n 's/.*checked [0-9]* boxes, \([0-9]*\) of.*/\1/p' $T/checked.log | tail -1)" -ge 100 ] 2>/dev/null || bad "too few boxes were compared"
[ $fail = 0 ] && echo "ok: $(wc -l < $T/now.out) screens, the same with fewer layers"
exit $fail
