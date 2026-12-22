#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# In the VM: one-window.sh [FOLDER with a g4-installer]. Install G4 Linux started twice, as when its icon is clicked
# twice before the window is there: one window, and it's the one in front. A screen, a bus and a home of its own
# (scripts/tests/own-screen.sh); fake-install in place of g4-install, slow at first, as from a disc.
set -u; SRC=$(cd "$(dirname "$0")/.." && pwd); . "$SRC/../../scripts/tests/own-screen.sh"
own_folder onewindow; trap own_end EXIT
B=${1:-}; [ -n "$B" ] || { B=$T/build; cp -r "$SRC" "$B" && make -s -C "$B" g4-installer CFLAGS=-O1 > "$T/make.log" 2>&1 || { tail -5 "$T/make.log"; exit 2; }; }
own_screen
export G4_INSTALL_BACKEND=$SRC/tests/fake-install FAKE_LOG=$T/told FAKE_SCENARIO=blank FAKE_SPEED=.2 G4_SETUP_SAY_PAGE=1
windows() { xdotool search --onlyvisible --class g4-installer 2>/dev/null | wc -l | tr -d ' '; }
front() { xprop -id "$(xdotool getactivewindow 2>/dev/null)" WM_CLASS 2>/dev/null | cut -d'"' -f2; }
until_one() { local i; for i in $(seq 100); do [ "$(windows)" -ge 1 ] && break; sleep .1; done; sleep "$1"; }
gone() { local i; for i in $(seq 100); do kill -0 "$1" 2>/dev/null || { echo gone; return; }; sleep .1; done; echo "still there"; }

"$B/g4-installer" > "$T/1.log" 2>&1 < /dev/null & A=$!; own_started $A
"$B/g4-installer" > "$T/2.log" 2>&1 < /dev/null & Z=$!; own_started $Z
until_one 4
ok "started twice at once: windows" "$(windows)" 1
for p in $A $Z; do kill -0 $p 2>/dev/null && first=$p || second=$p; done
ended=$(gone "${second:-$Z}"); [ "$ended" != gone ] || { wait "${second:-$Z}"; ended="$ended, status $?"; }
ok "...the one that wasn't needed has ended" "$ended" "gone, status 0"

xdotool key Return; sleep 1; xdotool key Return; sleep 1; before=$(grep -h '^page: ' "$T"/[12].log | tail -n 1)
xmessage -name other "In front of it" > /dev/null 2>&1 & X=$!; own_started $X
for i in $(seq 50); do [ "$(front)" = other ] && break; sleep .1; done
ok "another window comes to the front" "$(front)" other
"$B/g4-installer" > "$T/3.log" 2>&1 < /dev/null & Y=$!; own_started $Y
ok "started once more, with its window open: it ends by itself" "$(gone $Y)" gone; sleep 1
ok "...still one window" "$(windows)" 1
ok "...which is in front again" "$(front)" g4-installer
ok "...and where it was: $before" "$(grep -h '^page: ' "$T"/[12].log | tail -n 1)" "$before"
own_shot "${SHOT:-$T/shot.png}"

xdotool search --onlyvisible --class g4-installer windowclose; ok "closed: it ends" "$(gone "${first:-$A}")" gone
"$B/g4-installer" > "$T/4.log" 2>&1 < /dev/null & W=$!; own_started $W; until_one 1
ok "and opened again afterwards: windows" "$(windows)" 1
( unset DBUS_SESSION_BUS_ADDRESS; export DBUS_SESSION_BUS_ADDRESS=disabled:; exec "$B/g4-installer" > "$T/5.log" 2>&1 < /dev/null ) & V=$!; own_started $V; sleep 4
ok "without a message bus it opens all the same: windows" "$(windows)" 2
echo "$LOOKED looked at, $FAILED failed"; [ "$FAILED" = 0 ]
