#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The compositor as a session starts (--after-wallpaper), in the forge VM: the picture on the
# screen (the boot screen, or the login window's) stays until the wallpaper is there, with
# nothing plain in between; with no wallpaper it starts after ten seconds; and without the
# option it starts at once, as from the G4 menu.
#   scripts/tests/compositor-login.sh [COMPOSITOR.c]
cd "$(dirname "$0")/../.."
. scripts/tests/own-procs.sh
SRC=${1:-shell/g4-compositor.c}
T=$(mktemp -d /tmp/compositor-login.XXXXXX); mkdir -p $T/home; chmod 700 $T/home
cleanup() { touch $T/enough; comp_stop; kill $X 2>/dev/null; wait 2>/dev/null; rm -rf $T; }
trap cleanup EXIT
sed 's/if (strstr(renderer, "softpipe") || strstr(renderer, "llvmpipe")) {/if (0) {/' "$SRC" > $T/c.c; patient $T/c.c
gcc -O2 -std=gnu11 -o $T/g4-compositor $T/c.c $(pkg-config --cflags --libs gl x11 xcomposite xdamage xfixes xext cairo) -lm 2>&1 | grep error && exit 2
gcc -O2 -o $T/firstframes scripts/tests/firstframes.c -lX11 || exit 2
export HOME=$T/home LANG=C.UTF-8
D=; for n in $(seq 140 189); do [ -e /tmp/.X11-unix/X$n ] || [ -e /tmp/.X$n-lock ] || { D=$n; break; }; done
fail=0; ok() { echo "   ok: $*"; }; no() { echo "   FAILED: $*"; fail=1; }
screen() { Xvfb :$D -screen 0 1024x768x24 -nolisten tcp -noreset +extension Composite > /dev/null 2>&1 & X=$!; export DISPLAY=:$D; x_up; xsetroot -solid '#00c800'; }
screen_off() { comp_stop; kill $X; wait $X 2>/dev/null; sleep 0.5; }
running() { grep -q "^g4-compositor: renderer" $T/comp.log; }
start() { : > $T/comp.log; setsid $T/g4-compositor --debug "$@" 2> $T/comp.log & COMP=$!; }
# The middle of the screen, again and again: each colour once, in the order seen.
look() { rm -f $T/enough; while [ ! -e $T/enough ]; do import -window root -crop 1x1+512+384 -depth 8 rgb:- 2>/dev/null | od -An -tx1 | tr -d ' '; done | uniq > $T/seen & LOOK=$!; }

echo "1. the wallpaper comes four seconds later"
screen; look; start --after-wallpaper; sleep 4
running && no "it took the screen before the wallpaper" || ok "it leaves the screen alone"
$T/firstframes --wallpaper ff00ff
for i in $(seq 300); do running && break; sleep 0.1; done
running && ok "with the wallpaper it starts" || no "it didn't start: $(tail -1 $T/comp.log)"
sleep 3; touch $T/enough; wait $LOOK
seen=$(tr '\n' ' ' < $T/seen)
[ "$seen" = "00c800 ff00ff " ] && ok "on the screen: the old picture, then the wallpaper" || no "on the screen: $seen"
screen_off

echo "2. no wallpaper ever comes"
screen; start --after-wallpaper; s=$SECONDS
for i in $(seq 250); do running && break; sleep 0.1; done
t=$((SECONDS - s)); running && [ $t -ge 9 ] && ok "it starts all the same, after $t s" || no "after $t s: $(tail -1 $T/comp.log)"
screen_off

echo "3. turned on in the G4 menu"
screen; start; s=$SECONDS
for i in $(seq 90); do running && break; sleep 0.1; done
running && ok "it starts at once" || no "not started after $((SECONDS - s)) s"
exit $fail
