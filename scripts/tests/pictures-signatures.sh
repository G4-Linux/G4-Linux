#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Pictures' signatures, made with a pointer in two windows of it: a new one is added to those in the file, never put in
# their place; a file that can't be read isn't written over, and a damaged one is kept. Its own screen, bus and folder.
#   scripts/tests/pictures-signatures.sh PATH-TO-g4-pictures
# Needs Xvfb, xdotool and python3-pil. G4_KEEP=1 keeps the folder.
set -u
APP=$(realpath "$1")
REPO=$(cd "$(dirname "$0")/../.." && pwd)
T=$(mktemp -d "${TMPDIR:-/var/tmp}/pictures-signatures.XXXXXX") H=$T/home D=$T/files
mkdir -p "$T/build" "$H" "$D"
. "$REPO/scripts/tests/app-screen.sh"
. "$REPO/scripts/tests/app-checks.sh"
trap 'stop_screen > /dev/null; [ -n "${G4_KEEP:-}" ] && echo "kept: $T" || rm -rf "${T:?}"' EXIT
export ASAN_OPTIONS=detect_leaks=0${ASAN_OPTIONS:+:$ASAN_OPTIONS}
WAIT=40
SIGS=$H/.local/share/g4linux/signatures.ini
python3 -c "
from PIL import Image
for n in ('one', 'two'): Image.new('RGB', (1200, 900), (200, 210, 220)).save('$D/%s.png' % n)"

wid() { xdotool search --onlyvisible --name "$1" 2> /dev/null | head -1; }
kept() { grep -c '^signature' "$SIGS" 2> /dev/null; }
front() { xdotool windowactivate --sync "$(wid "^$1\$")"; settled; }
begin() {                                       # NAME...: Pictures afresh, a window for each, with Markup on
	stop_saved app
	local n
	for n in "$@"; do
		if [ "$n" = "$1" ]; then setsid "$APP" "$D/$n" > "$T/app.log" 2>&1 < /dev/null & save_proc app $!
		else "$APP" "$D/$n" > "$T/more.log" 2>&1 < /dev/null; fi
		until_true '[ -n "$(wid "^$n\$")" ]' || echo "no window for $n"
		front "$n"; xdotool key --clearmodifiers ctrl+shift+a; settled
	done
}
sign() {                                        # NAME: Create Signature…, from the menu beside the pen in its window
	local w k
	front "$1"; xdotool mousemove --window "$(wid "^$1\$")" 294 82 click 1; settled
	xdotool key Up Return; until_true '[ -n "$(wid "^Create a Signature")" ]' || { echo "no pad in $1"; return; }
	settled; w=$(wid "^Create a Signature")
	xdotool mousemove --window "$w" 100 110 mousedown 1
	for k in 1 2 3 4 5 6 7 8; do xdotool mousemove --window "$w" $((100 + k * 30)) $((110 + k % 2 * 40)); done
	xdotool mouseup 1; settled
	xdotool key Return; until_true '[ -z "$(wid "^Create a Signature")" ]' || echo "the pad stays in $1"
	settled
}

build_screen; gtk_look no; start_screen
begin one.png two.png
sign one.png; now "a signature is kept" '[ "$(kept)" = 1 ]'
sign two.png; now "another, made in a second window: both are" '[ "$(kept)" = 2 ]'
was=$(md5sum < "$SIGS"); chmod 000 "$SIGS"
begin one.png; sign one.png; chmod 600 "$SIGS"
now "one made while the file can't be read: the file as it was" '[ "$(md5sum < "$SIGS")" = "$was" ]'
sed -i '2i this line makes no sense' "$SIGS"
begin one.png; sign one.png
now "one made while the file is damaged: it's added to the others" '[ "$(kept)" = 3 ]'
now "...and the damaged file is kept" '[ "$(ls "$SIGS"-damaged-* 2> /dev/null | wc -l)" = 1 ]'
stop_saved app
now "nothing wrong said" '! grep -E "ERROR|runtime error|CRITICAL" "$T/app.log"'
echo "pictures-signatures: $pass passed, $fail failed"
[ $fail = 0 ]
