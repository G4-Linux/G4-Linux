#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Zoom (System Settings > Accessibility) in the forge VM, under the memory checker, on a screen of its own: Command-Option with =, -
# and 8 make the screen larger, smaller, and normal and back, on every keyboard System Settings offers, pressed as that keyboard
# has them (= and 8 are with Shift on many), the layout changing under it as it does from Settings. And its strip, where nothing
# enlarges the whole screen, goes away while the screen is locked or has a screen saver, and is back after.
#   scripts/tests/zoom.sh [SETTINGSDIR]      (default apps/settings; an older copy, to see it fail)
[ "$(uname)" = Linux ] || { echo "run this in the forge VM (bin/forge run)"; exit 2; }
cd "$(dirname "$0")/../.." || exit 2
SRC=$(realpath "${1:-apps/settings}"); T=$(mktemp -d /var/tmp/zoom.XXXXXX); X=; Z=; fail=0
trap '[ -n "$Z" ] && kill $Z 2>/dev/null; [ -n "$X" ] && kill $X 2>/dev/null; wait 2>/dev/null; rm -rf --one-file-system "$T"' EXIT
ok() { if [ "$2" = "$3" ]; then echo "   ok: $1"; else echo "   FAILED: $1: wanted '$3', got '$2'"; fail=1; fi; }
gcc -std=gnu11 -O1 -g -fsanitize=address,undefined -o $T/g4-zoom $SRC/zoom.c $(pkg-config --cflags --libs x11 xext xrender xfixes xdamage) 2> $T/build.log || { grep -m3 error $T/build.log; exit 2; }
Xvfb -displayfd 5 -screen 0 1024x768x24 -noreset -nolisten tcp 5> $T/display > /dev/null 2>&1 & X=$!
for i in $(seq 100); do [ -s $T/display ] && break; sleep .1; done
export DISPLAY=:$(cat $T/display) HOME=$T LANG=C.UTF-8 DBUS_SESSION_BUS_ADDRESS=disabled: ASAN_OPTIONS=detect_leaks=0
$T/g4-zoom 2> $T/err & Z=$!
size() { xprop -root _G4_ZOOM | sed -n 's/.*= //p'; }
# press SIGN: the key that has it, with Shift if it's on its upper half; then the size, once it has changed.
press() {
	local key was=$(size) i; key=$(xmodmap -pke | awk -v s=$1 '{ for (i = 4; i <= 5; i++) if ($i == s) { print (i == 5 ? "shift+" : "") $2; exit } }')
	xdotool key "super+alt+$key"
	for i in $(seq 50); do [ "$(size)" != "$was" ] && break; sleep .1; done
	size=$(size); said="$said ${size:-normal}"
}
sleep 1
echo "== Its keys, on each keyboard"
while read -r name layout variant; do
	setxkbmap -layout $layout -variant "${variant#-}"; sleep 1
	said=; press equal; press equal; press minus; press 8; press 8; press 8
	ok "$name: = = - 8 8 8" "${said# }" "1250 1562 1249 normal 1249 normal"
done < <(sed -n 's/^\t{"\([a-z-]*\)", [^"]*"[^"]*")*, "\([a-z]*\)", \(NULL\|"\([a-z_]*\)"\).*/\1 \2 -\4/p' apps/settings/apply.c)
echo "== The strip, and the lock"
strip() { xwininfo -name Zoom 2>/dev/null | sed -n 's/.*Map State: //p'; }
screen_is() { local i; xprop -root -f _G4_LOCK_STATE 8s -set _G4_LOCK_STATE $1; for i in $(seq 50); do [ "$(strip)" = $2 ] && break; sleep .1; done; }
press equal; sleep .3; ok "larger: the strip is there" "$(strip)" IsViewable
for state in locked saver; do
	screen_is $state IsUnMapped; ok "$state: it's away" "$(strip)" IsUnMapped
	press equal; press minus; sleep .3; ok "$state, the keys pressed: still away" "$(strip)" IsUnMapped
	screen_is unlocked IsViewable; ok "unlocked: back" "$(strip)" IsViewable
done
kill -0 $Z 2>/dev/null && ok "still running, no complaint" "$(grep -m1 -E 'ERROR: AddressSanitizer|runtime error' $T/err)" "" || ok "still running" "stopped: $(grep -m1 ERROR $T/err)" ""
[ $fail = 0 ] && echo "ZOOM: passed" || echo "ZOOM: FAILED"
exit $fail
