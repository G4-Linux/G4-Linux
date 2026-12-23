#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# In the VM: dock-cut-out.sh [G4-SHELL]. The Dock without the effects (no compositor), as most Macs have it: its enlarged icons
# stand in front of a white window, and round each of them it's that window that shows, not a square of the wallpaper.
# A screen, a bus and a home of its own (own-screen.sh). SHOT=NAME keeps the pictures (NAME-still.png, NAME-hop1.png...).
# SCALE=2: on a screen of twice the size, everything drawn at twice the size (as for pictures and films).
set -u; ROOT=$(cd "$(dirname "$0")/../.." && pwd); . "$ROOT/scripts/tests/own-screen.sh"
K=${SCALE:-1}; export GDK_SCALE=$K OWN_SIZE=$((1024 * K))x$((768 * K))
own_folder dockcut; trap own_end EXIT
S=${1:-}; [ -n "$S" ] || { cp -r "$ROOT/shell" "$T/shell"; sed -i "s|^#define DATA \"/usr/share/g4linux\"|#define DATA \"$OWN_BR/usr/share/g4linux\"|" "$T/shell/g4-shell.c"; make -s -C "$T/shell" g4-shell CFLAGS=-O1 > "$T/make.log" 2>&1 || { tail -5 "$T/make.log"; exit 2; }; S=$T/shell/g4-shell; }
own_screen
mkdir -p "$XDG_CONFIG_HOME/g4linux"; python3 - "$T/wall.png" <<'PY'
import struct, sys, zlib          # a wallpaper of one strong green: nothing else on the screen has it
c = lambda t, b: struct.pack('>I', len(b)) + t + b + struct.pack('>I', zlib.crc32(t + b))
open(sys.argv[1], 'wb').write(b'\x89PNG\r\n\x1a\n' + c(b'IHDR', struct.pack('>IIBBBBB', 64, 48, 8, 2, 0, 0, 0)) + c(b'IDAT', zlib.compress((b'\0' + b'\0\xa0\0' * 64) * 48)) + c(b'IEND', b''))
PY
echo "$T/wall.png" > "$XDG_CONFIG_HOME/g4linux/wallpaper"
"$S" > "$T/shell.log" 2>&1 < /dev/null & own_started $!
for i in $(seq 150); do [ -n "$(xdotool search --onlyvisible --name '^menubar$' 2>/dev/null)" ] && break; sleep .1; done; sleep 1
xmessage -geometry $((1000 * K))x$((700 * K))+$((10 * K))+$((30 * K)) -bg white -fg white "x" > /dev/null 2>&1 & own_started $!
sleep 2; for x in 400 430 460 480 500; do xdotool mousemove $((x * K)) $((745 * K)); sleep .1; done; sleep 1.5
# How many points of these rows are the Dock's, and how many of those the wallpaper's.
look() { # NAME FIRST-ROW ROWS
	own_shot "$T/$1.png"; [ -z "${SHOT:-}" ] || cp "$T/$1.png" "$SHOT-$1.png"
	convert "$T/$1.png" -crop "$((800 * K))x$(($3 * K))+$((112 * K))+$(($2 * K))" +repage -sample "800x$3!" -depth 8 rgb:"$T/strip.rgb"
	read -r green icons < <(python3 - "$T/strip.rgb" <<'PY'
import sys
d = open(sys.argv[1], 'rb').read(); px = [d[i:i + 3] for i in range(0, len(d), 3)]
print(sum(p[1] > 120 and p[0] < 40 and p[2] < 40 for p in px), sum(p != b'\xff\xff\xff' for p in px))
PY
)
}
look still 660 53; echo "      above the bar: $icons points of the Dock's, $green of them wallpaper"
ok "the icons under the pointer are enlarged, above the bar" "$([ "$icons" -gt 1500 ] && echo yes)" yes
ok "no wallpaper round them" "$([ "$green" -lt 60 ] && echo yes)" yes
# A program opened: its icon hops. (Eight pictures, to have it off the ground in one; the rows over the enlarged icons, under the name.)
xdotool click 1; most=0 least=0
for i in 1 2 3 4 5 6 7 8; do sleep .06; look "hop$i" 678 14; [ "$icons" -gt "$most" ] && most=$icons; [ "$green" -gt "$least" ] && least=$green; done
echo "      hopping: up to $most points of it above where it stood, up to $least of wallpaper"
ok "an icon that hops is whole" "$([ "$most" -gt 100 ] && echo yes)" yes
ok "no wallpaper round it" "$([ "$least" -lt 60 ] && echo yes)" yes
echo "$LOOKED looked at, $FAILED failed"; [ "$FAILED" = 0 ]
