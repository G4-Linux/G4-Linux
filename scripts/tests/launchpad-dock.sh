#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# In the VM: launchpad-dock.sh [G4-SHELL]. Launchpad opened by a click in the Dock, whose icons are enlarged under the pointer
# then: it's whole once they're small again, and nothing of the white window behind it shows where they were. Without the
# effects (no compositor); EFFECTS=1: with them. A screen, a bus and a home of its own (own-screen.sh). SHOT=NAME keeps the pictures.
set -u; ROOT=$(cd "$(dirname "$0")/../.." && pwd); . "$ROOT/scripts/tests/own-screen.sh"
export OWN_SIZE=1024x768 G4_SHELL_TEST=1
own_folder lpdock; trap own_end EXIT
S=${1:-}; [ -n "$S" ] || { cp -r "$ROOT/shell" "$T/shell"; sed -i "s|^#define DATA \"/usr/share/g4linux\"|#define DATA \"$OWN_BR/usr/share/g4linux\"|" "$T/shell/g4-shell.c"; make -s -C "$T/shell" g4-shell CFLAGS=-O1 > "$T/make.log" 2>&1 || { tail -5 "$T/make.log"; exit 1; }; S=$T/shell/g4-shell; }
own_screen
if [ -n "${EFFECTS:-}" ]; then     # (it refuses a graphics chip that only pretends, as a real Mac should; here there's no other)
	sed 's/if (strstr(renderer, "softpipe") || strstr(renderer, "llvmpipe")) {/if (0) {/' "$ROOT/shell/g4-compositor.c" > "$T/c.c"
	gcc -O2 -std=gnu11 -I"$ROOT/shell" -o "$T/g4-compositor" "$T/c.c" $(pkg-config --cflags --libs gl x11 xcomposite xdamage xfixes xext cairo) -lm > "$T/c.log" 2>&1 || { grep error "$T/c.log" | head -5; exit 1; }
	G4_PACE=33 "$T/g4-compositor" --debug > "$T/comp.log" 2>&1 < /dev/null & own_started $!
	for i in $(seq 300); do grep -q renderer "$T/comp.log" && break; sleep .1; done; grep -q renderer "$T/comp.log" || { echo "the effects didn't start"; tail -3 "$T/comp.log"; exit 1; }; sleep 2
fi
"$S" > "$T/shell.log" 2>&1 < /dev/null & own_started $!
for i in $(seq 300); do [ -n "$(xdotool search --onlyvisible --name '^menubar$' 2>/dev/null)" ] && break; sleep .1; done; sleep 2
xmessage -geometry 1000x700+10+30 -bg white -fg white "x" > /dev/null 2>&1 & own_started $!
sleep 2
# How many points right above the Dock's bar (below Launchpad's own names), from side to side, are the white window's.
white() { own_shot "$T/$1.png"; [ -z "${SHOT:-}" ] || cp "$T/$1.png" "$SHOT-$1.png"; convert "$T/$1.png" -crop 1024x48+0+662 +repage -depth 8 rgb:- | python3 -c 'import sys; d = sys.stdin.buffer.read(); print(sum(d[i:i + 3] == b"\xff\xff\xff" for i in range(0, len(d), 3)))'; }
# (Launchpad is the second in the Dock: where the Dock says it is, as the pointer comes by)
found=; for x in $(seq 200 6 500); do xdotool mousemove "$x" 742; sleep .15; tail -1 "$T/shell.log" | grep -q "over Launchpad" && { found=$x; break; }; done
[ -n "$found" ] || { grep "dock: over" "$T/shell.log" | tail -3; echo "Launchpad isn't in the Dock"; exit 1; }
sleep 1; n=$(white before); echo "      with the pointer on it: $n points of the white window"
ok "the window is there, white" "$([ "$n" -gt 30000 ] && echo yes)" yes
xdotool click 1; for i in $(seq 40); do sleep .5; n=$(white open); [ "$n" -lt 30000 ] && break; done; sleep 3; n=$(white open); echo "      Launchpad open: $n"
ok "opened from the Dock: nothing of the window behind shows" "$([ "$n" -lt 20 ] && echo yes)" yes
xdotool key Escape; sleep 3; n=$(white closed); echo "      closed: $n"; ok "and the window is back" "$([ "$n" -gt 30000 ] && echo yes)" yes
echo "$LOOKED looked at, $FAILED failed"; [ "$FAILED" = 0 ]
