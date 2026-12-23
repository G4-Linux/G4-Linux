#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# What an effect leaves on the screen once it's over (in the forge VM). A window pours into its
# Dock icon and out again, with the icon far below it and to the right: the funnel is there all
# the way down between the two. (The window's own box and the icon's were once redrawn each for
# itself, and the funnel was cut off at the window's bottom edge.) Then, after that, the overview,
# the desktops changing and the cube by hand, the screen is compared with the screen drawn whole
# again (SIGUSR1: the effects read again): the same, to the pixel. (The last picture of an effect
# once stayed until something else changed: a tiny window over the Dock's icon.)
#   scripts/tests/compositor-ends.sh [COMPOSITOR.c] [VAR=VALUE...]     (its environment)
cd "$(dirname "$0")/../.."
. scripts/tests/own-procs.sh   # (processes stopped only by what was saved: no pattern kills)
SRC=${1:-shell/g4-compositor.c}; [ $# -gt 0 ] && shift
T=$(mktemp -d /tmp/compositor-ends.XXXXXX); mkdir -p $T/home/.config/g4linux $T/wm; chmod 700 $T/home
stop() { comp_stop; }
cleanup() { stop; kill $CW $NW $WM 2>/dev/null; sleep 0.3; kill $X 2>/dev/null; wait 2>/dev/null; rm -rf $T; }
trap cleanup EXIT
sed 's/if (strstr(renderer, "softpipe") || strstr(renderer, "llvmpipe")) {/if (0) {/' "$SRC" > $T/c.c; patient $T/c.c
gcc -O2 -std=gnu11 -o $T/g4-compositor $T/c.c $(pkg-config --cflags --libs gl x11 xcomposite xdamage xfixes xext cairo) -lm 2>&1 | grep error && exit 2
gcc -O2 -o $T/xclicks scripts/tests/xclicks.c -lX11 || exit 2
# A window full of single pixels, each of its own colour: drawn half a pixel off, or smoothed, it shows.
cat > $T/noise.c <<'IN'
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <stdlib.h>
int main(int argc, char **argv)
{
	Display *d = XOpenDisplay(NULL); if (!d || argc < 6) return 2;
	int s = DefaultScreen(d), x = atoi(argv[2]), y = atoi(argv[3]), w = atoi(argv[4]), h = atoi(argv[5]);
	Window win = XCreateSimpleWindow(d, RootWindow(d, s), x, y, w, h, 0, 0, 0);
	Pixmap p = XCreatePixmap(d, win, 128, 128, DefaultDepth(d, s)); GC gc = XCreateGC(d, p, 0, NULL);
	srand(27); for (int j = 0; j < 128; j++) for (int i = 0; i < 128; i++) { XSetForeground(d, gc, (unsigned long)rand() & 0xffffff); XDrawPoint(d, p, gc, i, j); }
	XClassHint ch = {argv[1], argv[1]}; XSetClassHint(d, win, &ch);
	XSizeHints sh = {.flags = USPosition | PPosition, .x = x, .y = y}; XSetWMNormalHints(d, win, &sh);
	XSetWindowBackgroundPixmap(d, win, p); XSelectInput(d, win, StructureNotifyMask); XMapWindow(d, win);
	for (;;) { XEvent e; XNextEvent(d, &e); }
}
IN
gcc -O2 -o $T/noise $T/noise.c -lX11 || exit 2
cp -r apps/wm/. $T/wm/; (cd $T/wm && make g4-wm >/dev/null 2>&1) || { echo "g4-wm didn't build"; exit 2; }
export HOME=$T/home
D=; for n in $(seq 40 89); do [ -e /tmp/.X11-unix/X$n ] || [ -e /tmp/.X$n-lock ] || { D=$n; break; }; done
[ -z "$D" ] && { echo "no free display"; exit 2; }
Xvfb :$D -screen 0 1024x768x24 -nolisten tcp -noreset +extension Composite >/dev/null 2>&1 & X=$!
export DISPLAY=:$D; x_up || { echo "Xvfb :$D didn't start"; exit 2; }
$T/wm/g4-wm >$T/wm.log 2>&1 & WM=$!; wm_up || { echo "g4-wm didn't start"; exit 2; }
$T/noise NoiseTest 480 90 430 330 & NW=$!
# A light grey window (224,224,224), its bottom edge at about 330; its Dock icon at 800,716.
$T/xclicks window GenieTest 100 130 300 200 >/dev/null & CW=$!; sleep 1
env G4_PACE=33 G4_EFFECTS_SLOW=8 "$@" setsid $T/g4-compositor --debug 2>$T/comp.log & COMP=$!; comp_up $T/comp.log
grep "Genie: " $T/comp.log
grep -q "genie 1" $T/comp.log || { echo "   the compositor didn't start with the Genie on: $(tail -1 $T/comp.log)"; exit 2; }
win=$(xwininfo -root -tree | awk '/"GenieTest"/ {print $1; exit}'); [ -n "$win" ] || { echo "no window"; exit 2; }
xprop -id $win -f _NET_WM_ICON_GEOMETRY 32c -set _NET_WM_ICON_GEOMETRY 800,716,48,48
fail=0
shot() { import -window root $T/$1.png; }
# still SECONDS: after that, until the screen has been the same three times running, nobody busy (up to 60 s): on a busy VM an effect
# can stand for a second half way, and a picture taken then is of its middle, not of what it leaves.
still() { local a b= n=0 t=$SECONDS; sleep "$1"; while [ $((SECONDS - t)) -lt 60 ]; do a=$(import -window root rgb:- | md5sum); [ "$a" = "$b" ] && resting && n=$((n + 1)) || n=0; [ $n -ge 2 ] && return; b=$a; sleep 0.7; done; }
# watch WHAT LINE COMMAND...: the command, and pictures from then on until the log has its line LINE once more and nothing
# moves; then how wide the window's grey was at each height on the way, at most (below the window, above the icon). (As many
# pictures as there's time for, looked at afterwards: four or five of an effect can all miss it at one height.) Kept over the
# runs: a slow moment can hide a part of one. For each picture the log (pours) has its time and the widths at 300 (the window
# itself) and at the four heights: whether a height was missed because no picture was taken then, or wasn't drawn.
declare -A most shots taken
watch() {
	local y c a b= n=0 k=0 t=$SECONDS t0=$(date +%s%3N) what=$1 line=$2 had i row; local -A at; shift 2
	had=$(grep -c "$line" $T/comp.log)
	"$@" &
	while [ $((SECONDS - t)) -lt 90 ] && [ $k -lt 400 ]; do
		k=$((k + 1)); at[$k]=$(($(date +%s%3N) - t0)); import -window root -depth 8 rgb:$T/w$k.rgb
		a=$(md5sum < $T/w$k.rgb)
		if [ "$a" = "$b" ]; then rm $T/w$k.rgb; resting && n=$((n + 1)) || n=0; else n=0; fi
		b=$a
		[ $n -ge 2 ] && [ $(grep -c "$line" $T/comp.log) -gt $had ] && break
	done
	wait $!
	taken[$what]=$((${taken[$what]:-0} + k))
	for i in $(seq $k); do
		a=$T/w$i.rgb; [ -e $a ] || continue
		shots[$what]=$((${shots[$what]:-0} + 1)); row=
		for y in 300 440 520 620 690; do
			c=$(dd if=$a bs=3072 skip=$y count=1 2>/dev/null | od -An -v -tx1 -w3 | grep -c 'e0 e0 e0'); [ $c -gt ${most[$what $y]:-0} ] && most[$what $y]=$c; row="$row $y:$c"
		done
		echo "$what, run $run: picture $i at ${at[$i]} ms:$row" >> $T/pours; rm $a
	done
}
# left WHAT: the screen as it's left, and drawn whole again: the same.
left() {
	still 1; shot after; comp_signal USR1; still 1; shot whole
	local d=$(compare -metric AE $T/after.png $T/whole.png /dev/null 2>&1 | cut -d' ' -f1)
	[ "${d%%.*}" = 0 ] && echo "   ok: $1: just as the screen drawn whole" ||
		{ echo "   WRONG: $1: $d pixels differ from the screen drawn whole ($(convert $T/after.png $T/whole.png -compose difference -composite -threshold 0 -trim -format '%wx%h%O' info:))"; fail=1
		  [ -z "${KEEP:-}" ] || { cp $T/after.png "$KEEP/${1// /-}-after.png"; cp $T/whole.png "$KEEP/${1// /-}-whole.png"; }; }
}
for run in 1 2; do
	echo "$run. into the Dock, and out again"
	watch "pouring in" "Genie, minimising: " xdotool windowminimize $win; left "poured in $run"
	watch "pouring out" "Genie, restoring: " xdotool windowactivate $win; left "poured out $run"
	c=$(convert $T/after.png -crop 1x1+250+250 -format '%[fx:int(255*r)] %[fx:int(255*g)] %[fx:int(255*b)]' info:)
	[ "$c" = "224 224 224" ] && echo "   ok: the window is back" || { echo "   WRONG: the window isn't back ($c)"; fail=1; }
done
for w in "pouring in" "pouring out"; do for y in 440 520 620 690; do
	[ ${most[$w $y]:-0} -ge 10 ] && echo "   ok: $w: at $y, between the window and the Dock, up to ${most[$w $y]} pixels wide" ||
		{ echo "   WRONG: $w: nothing of the window at $y, between it and the Dock (${taken[$w]:-0} pictures taken, ${shots[$w]:-0} different)"; fail=1; grep "^$w," $T/pours | sed 's/^/   /'; grep "Genie, " $T/comp.log | sed 's/^g4-compositor: /   (compositor) /'; }
done; done
echo "3. the overview, opened and closed"
xdotool mousemove 940 600; xdotool key ctrl+Up; still 4; shot open; xdotool key Escape; still 4
[ "$(compare -metric AE $T/open.png $T/whole.png /dev/null 2>&1 | cut -d' ' -f1)" != 0 ] || { echo "   WRONG: the overview didn't open"; fail=1; }
left "the overview closed"
echo "4. to the next desktop and back"
n=$(grep -c "cube" $T/comp.log); xdotool set_desktop 1; still 7; left "on the next desktop"; xdotool set_desktop 0; still 7; left "back on the first"
echo "   (the cube in the log: $(($(grep -c "cube" $T/comp.log) - n)) lines)"
echo "5. a window opened and closed"
$T/noise SecondTest 200 380 300 200 & N2=$!; still 3; left "a window opened"; kill $N2; still 3; left "and closed"
exit $fail
