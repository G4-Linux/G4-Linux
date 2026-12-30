#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A window that asks to draw straight to the screen (_NET_WM_BYPASS_COMPOSITOR=1, as SDL's
# games do), in the forge VM: given back to X while it's focused and nothing covers it,
# composited again the moment something does, it loses the focus, or the overview opens;
# after each step, what the compositor says it did, and the screen checked (screentruth).
# In full screen the desktop is set aside, and the compositor sleeps.
#   scripts/tests/compositor-bypass.sh [COMPOSITOR.c] [VAR=value...]
cd "$(dirname "$0")/../.."
. scripts/tests/own-procs.sh   # (processes stopped only by what was saved: no pattern kills)
SRC=${1:-shell/g4-compositor.c}; [ $# -gt 0 ] && shift
T=$(mktemp -d /tmp/compositor-bypass.XXXXXX); mkdir -p $T/wm $T/home; chmod 700 $T/home
PIDS=()
cleanup() { comp_stop; kill "${PIDS[@]}" 2>/dev/null; sleep 0.3; kill $X 2>/dev/null; wait 2>/dev/null; rm -rf $T; }
trap cleanup EXIT
sed 's/if (strstr(renderer, "softpipe") || strstr(renderer, "llvmpipe")) {/if (0) {/' "$SRC" > $T/c.c; patient $T/c.c
gcc -O2 -std=gnu11 -o $T/g4-compositor $T/c.c $(pkg-config --cflags --libs gl x11 xcomposite xdamage xfixes xext cairo) -lm 2>&1 | grep error && exit 2
gcc -O2 -o $T/screentruth scripts/tests/screentruth.c -lX11 || exit 2
gcc -O2 -o $T/xpopup scripts/tests/xpopup.c -lX11 || exit 2
cp -r apps/wm/. $T/wm/; (cd $T/wm && make g4-wm >/dev/null 2>&1) || exit 2
export HOME=$T/home
D=; for n in $(seq 40 89); do [ -e /tmp/.X11-unix/X$n ] || [ -e /tmp/.X$n-lock ] || { D=$n; break; }; done
Xvfb :$D -screen 0 1024x768x24 -nolisten tcp -noreset +extension Composite >/dev/null 2>&1 & X=$!
export DISPLAY=:$D; x_up || { echo "Xvfb :$D didn't start"; exit 2; }
xsetroot -solid '#3a5a80'
$T/wm/g4-wm >/dev/null 2>&1 & PIDS+=($!); wm_up || { echo "g4-wm didn't start"; exit 2; }
env "$@" setsid $T/g4-compositor --debug 2>$T/comp.log & COMP=$!; PIDS+=($!); comp_up $T/comp.log
grep -q renderer $T/comp.log || { echo "the compositor didn't start"; exit 2; }
xterm -class BypassGame -geometry 60x18+80+90 -e top -d 0.3 & PIDS+=($!)
xlogo -geometry 220x220+700+420 & PIDS+=($!)
for k in BypassGame XLogo; do timeout 30 xdotool search --sync --onlyvisible --class $k >/dev/null; done; sleep 1
game=$(xdotool search --class BypassGame | head -1); logo=$(xdotool search --class XLogo | head -1)
xprop -id $game -f _NET_WM_BYPASS_COMPOSITOR 32c -set _NET_WM_BYPASS_COMPOSITOR 1
fail=0
said() { grep -c "$1" $T/comp.log; }
step() {   # what was done, what the compositor should now be doing (direct|composited)
	sleep 1.4
	local d c now k
	for k in $(seq 15); do       # (up to 4 s more: a busy VM)
		d=$(said "draws straight to the screen") c=$(said "composited again") now=composited; [ $d -gt $c ] && now=direct
		[ $now = "$2" ] && break; sleep 0.3
	done
	# (In the overview windows are drawn small, in a grid: not their own pictures where
	# they are. There, only what the compositor does is checked.)
	local out="the screen wrong 0 times (not read: the overview)"
	[ "$3" = noread ] || out=$(SCREENTRUTH_REST="$X $(pgrep -g $COMP | tr '\n' ' ')" SCREENTRUTH_WAIT_MS=250 SCREENTRUTH_MIN_CHANGES=0 $T/screentruth 3 all 2>&1 | tail -1)
	if [ "$now" = "$2" ] && echo "$out" | grep -q "wrong 0 times"; then echo "   ok: $1: $now; $out"
	else echo "   WRONG: $1: $now (want $2); $out"; fail=1; fi
}
xdotool windowactivate --sync $game; step "the game focused" direct
$T/xpopup 300 200 160 90 5 & PIDS+=($!); step "a menu over it" composited
sleep 3; step "the menu gone" direct
xdotool windowmove --sync $logo 300 200; step "another window moved under it" direct
xdotool windowactivate --sync $logo; step "the other window focused" composited
xdotool windowactivate --sync $game; step "the game focused again" direct
xdotool windowmove $game 140 130; sleep 0.6; step "the game moved" direct      # (settled: its place on the screen is where it is now)
xdotool key F9; step "the overview" composited noread
xdotool key Escape; sleep 0.6; step "the overview gone" direct      # (its closing, then the half second)
# The game in full screen: the whole desktop is set aside, and the compositor sleeps while the game draws, however long. (It
# kept a time gone by from the half second before "direct", and never slept again: 41 % of a G4 while a film played.)
ticks() { local n=0 p; for p in $(pgrep -g $COMP); do n=$((n + $(sed 's/.*) //' /proc/$p/stat | awk '{print $12 + $13}'))); done; echo $n; }
aside() { local a=$(said "fills the screen: it") c=$(said "compositing again"); [ $a -gt $c ] && echo aside || echo compositing; }
full() {   # what was done, aside|compositing
	local k a b; for k in $(seq 25); do [ "$(aside)" = "$2" ] && break; sleep 0.3; done; sleep 1
	a=$(ticks); sleep 4; b=$(ticks)
	if [ "$(aside)" != "$2" ]; then echo "   WRONG: $1: $(aside) (want $2)"; fail=1
	elif [ "$2" = aside ] && [ $((b - a)) -gt 20 ]; then echo "   WRONG: $1: aside, but awake: $((b - a)) hundredths of a second of the processor in 4 s"; fail=1
	else echo "   ok: $1: $2; $((b - a)) hundredths of a second of the processor in 4 s"; fi
}
xdotool windowactivate --sync $logo; sleep 1          # (full screen first, then the focus: "direct" is about to begin when the desktop is set aside)
wmctrl -i -r $game -b add,fullscreen; xdotool windowactivate $game; full "the game in full screen" aside
$T/xpopup 300 200 160 90 5 & PIDS+=($!); sleep 6; full "a menu came and went over it" aside
wmctrl -i -r $game -b remove,fullscreen; full "full screen left" compositing
step "the game in its window again" direct
grep -E "straight to the screen|composited again" $T/comp.log | sed 's/^g4-compositor: /   (compositor) /'
exit $fail
