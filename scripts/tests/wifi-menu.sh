#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The Wi-Fi menu looks like the bar's other menus: the networks' names begin where the other rows' do, the tick is in the
# column before them, and how strong each is stands at the right, one under the other. With a make-believe iwd
# (mock-iwd.py) and a Wi-Fi card that is only a folder. In the build VM: scripts/tests/wifi-menu.sh   (SHOTS=FOLDER: pictures)
[ -n "${INNER:-}" ] || exec env INNER=1 unshare -rm "$0" "$@"
. "$(dirname "$0")/own-screen.sh"; own_folder wifi-menu; trap own_end EXIT
mount -t tmpfs none /sys/class/net && mkdir -p /sys/class/net/wlan0/phy80211 || exit 2
mkdir -p "$T/data" "$XDG_CONFIG_HOME/g4linux"; touch "$XDG_CONFIG_HOME/g4linux/welcomed"; cp -as "$OWN_BR/usr/share/g4linux/." "$T/data/" 2>/dev/null
cp -r "${SHELL_FROM:-$OWN_ROOT/shell}" "$T/shell"; sed -i "s|^#define DATA \"/usr/share/g4linux\"|#define DATA \"$T/data\"|" "$T/shell/g4-shell.c"
nice make -s -j6 -C "$T/shell" g4-shell CFLAGS="-O1 -g" > "$T/make.log" 2>&1 || { grep error "$T/make.log" | head -5; exit 2; }; grep 'g4-shell.c.*warning' "$T/make.log"
# (one of the three is joined, and a fourth has a very long name)
sed "s/^state = {\"connected\": None/state = {\"connected\": STATION + \"\/4b69776920486f6d65_psk\"/; s/^    STATION + \"\/43616665_open\"/    STATION + \"\/6c6f6e67_psk\": (\"A name as long as a network's may be\", \"psk\", -6400),\n&/" "$OWN_ROOT/scripts/tests/mock-iwd.py" > "$T/iwd.py"
own_screen; export G4_SHELL_TEST=1 G4_IWD_BUS=session
python3 "$T/iwd.py" > "$T/mock" 2>&1 & own_started $!; for i in $(seq 50); do grep -q 'is up' "$T/mock" && break; sleep .1; done
"$T/shell/g4-shell" > "$T/log" 2>&1 < /dev/null & own_started $!; SH=$!
for i in $(seq 100); do xdotool search --name '^menubar$' > /dev/null 2>&1 && break; sleep .2; done; sleep 3
cat > "$T/rows.py" <<'P'
# FILE X0 Y0 X1 Y1 GAP: the rows of an open menu in a picture: for each, where its words begin (past the tick's column), if there is a tick, and where what's at the right ends
import subprocess, sys
f, x0, y0, x1, y1 = sys.argv[1], *map(int, sys.argv[2:6]); w, h = x1 - x0, y1 - y0
d = subprocess.run(["convert", f, "-crop", f"{w}x{h}+{x0}+{y0}", "+repage", "-colorspace", "gray", "-depth", "8", "gray:-"], capture_output=True).stdout
bg = max(set(d), key=d.count); dark = [[abs(d[y * w + x] - bg) > 40 for x in range(w)] for y in range(h)]
rows, at = [], None
for y in range(h + 1):
    on = y < h and any(dark[y])
    if on and at is None: at = y
    if not on and at is not None:
        cols = [x for x in range(w) if any(dark[k][x] for k in range(at, y))]
        if y - at > 5 and cols: rows.append((at, y, cols))
        at = None
for a, b, c in rows:
    runs = [[c[0], c[0]]]
    for x in c[1:]:
        if x - runs[-1][1] <= 5: runs[-1][1] = x
        else: runs.append([x, x])
    print(a, *("%d-%d" % tuple(r) for r in runs))
P
cat > "$T/menu.py" <<'P'
# the shell's menu that is open: its place and size
from Xlib import display, X
d = display.Display()
for c in d.screen().root.query_tree().children:
    a = c.get_attributes(); g = c.get_geometry()
    if a.map_state == X.IsViewable and a.override_redirect and 150 < g.width < 600 and g.height > 100 and g.y < 60: print(g.x, g.y, g.width, g.height); break
P
for x in $(seq 740 8 780); do xdotool mousemove $x 11 click 1; sleep .6; at=$(python3 "$T/menu.py"); [ -n "$at" ] && break; xdotool key Escape; sleep .2; done
ok "the Wi-Fi menu is open" "$([ -n "$at" ] && echo yes)" yes; read -r X Y W H <<< "$at"; echo "   at $at"; own_shot "$T/m.png"; [ -z "${SHOTS:-}" ] || cp "$T/m.png" "$SHOTS/wifi-menu.png"
python3 "$T/rows.py" "$T/m.png" $((X + 3)) $((Y + 3)) $((X + W - 3)) $((Y + H - 3)) > "$T/rows"; sed 's/^/   /' "$T/rows"
# (a row: its height, then its parts from left to right; the tick's column is the first 24 points; a line across isn't a row)
begins() { awk '{for (i = 2; i <= NF; i++) {split($i, a, "-"); if (a[1] > 24) {print a[1]; break}}}' "$T/rows"; }; nets() { sed -n 2,5p "$T/rows"; }
ok "a heading, four networks and Wi-Fi Settings" "$(grep -c . "$T/rows")" 6
ok "every row's words begin within two points of each other" "$(begins | sort -n | awk 'NR == 1 {a = $1} {b = $1} END {print (b - a <= 2 ? "yes" : "no: " a " to " b)}')" yes
ok "one tick, in the column before them, at the network that's joined" "$(awk '{split($2, a, "-"); if (a[1] <= 24) print NR}' "$T/rows" | tr '\n' ' ')" "2 "
ok "how strong each is, one under the other at the right" "$(nets | awk '{split($NF, a, "-"); print a[2]}' | sort -n | awk -v w=$((W - 6)) 'NR == 1 {a = $1} {b = $1} END {print (b - a <= 1 && b > w - 30 ? "yes" : "no: " a " to " b " of " w)}')" yes
[ -z "${SHOTS:-}" ] || { xdotool mousemove $((X + 80)) $((Y + 62)); sleep .5; own_shot "$SHOTS/wifi-menu-over.png"; }
xdotool mousemove $((X + 80)) $((Y + 84)) click 1; sleep 1; ok "a click on one that isn't joined joins it" "$(grep '^joined' "$T/mock")" "joined Cafe"
ok "the shell is still up" "$(kill -0 $SH 2>/dev/null; echo $?)" 0; ok "without a complaint" "$(grep -c 'CRITICAL\|assertion' "$T/log")" 0
echo "$LOOKED looked at, $FAILED failed"; [ $FAILED = 0 ]
