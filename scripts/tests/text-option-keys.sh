#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Command and Option with the arrow keys, Shift and Delete in Text itself, by real key presses: the cursor goes, and the words stay where they
# are (GtkSourceView's own Option-Left and Right carry the word along). What's typed at each place is read back from the saved file.
#   scripts/tests/text-option-keys.sh [FOLDER WITH ANOTHER apps/text]       in the forge VM (gcc, GTK 3, GtkSourceView, Xvfb, xdotool); needs no root
set -u
S=$(cd "$(dirname "$0")/../.." && pwd); W=$(mktemp -d "${TMPDIR:-/var/tmp}/text-option-keys.XXXXXX"); mkdir -p "$W/run" "$W/src" "$W/home"; chmod 700 "$W/run"; bad=0 XV= P=
trap 'for p in $P $XV; do kill "$p" 2>/dev/null; done; rm -rf "${W:?}"' EXIT
export LANG=C.UTF-8 LC_ALL=C.UTF-8 DBUS_SESSION_BUS_ADDRESS=disabled: XDG_RUNTIME_DIR=$W/run NO_AT_BRIDGE=1 GSETTINGS_BACKEND=memory
export HOME=$W/home XDG_DATA_HOME=$W/home/share XDG_CONFIG_HOME=$W/home/config XDG_CACHE_HOME=$W/home/cache GDK_BACKEND=x11 G4_TEXT_NO_UNIQUE=1 G4_NO_LINGER=1
cp -R "${1:-$S/apps/text}/." "$W/src/"; rm -f "$W/src/g4-text"; make -s -C "$W/src" CFLAGS="-O1 -g" g4-text || exit 2
gcc -O1 -fPIC -shared -o "$W/libg4-appearance.so" "$S/apps/settings/appearance-module.c" $(pkg-config --cflags --libs gtk+-3.0) || exit 2; export GTK_MODULES=$W/libg4-appearance.so
exec 8> "$W/display"; Xvfb -displayfd 8 -screen 0 1024x768x24 -nolisten tcp -noreset -r > "$W/xvfb.log" 2>&1 < /dev/null & XV=$!
for i in $(seq 100); do [ -s "$W/display" ] && break; sleep .1; done; [ -s "$W/display" ] || { echo "there's no screen to test on"; exit 2; }
DISPLAY=:$(cat "$W/display"); export DISPLAY; F=$W/keys.txt; printf 'one two three\nfour five six' > "$F"
"$W/src/g4-text" "$F" > "$W/log" 2>&1 < /dev/null & P=$!
for i in $(seq 100); do w=$(xdotool search --onlyvisible --name keys.txt 2>/dev/null | tail -1); [ -n "$w" ] && break; sleep .2; done; [ -n "$w" ] || { echo "Text didn't open"; cat "$W/log"; exit 2; }
sleep 1; xdotool windowfocus "$w"; sleep .5
step() { # step WHAT WANTED KEY...: the keys, then Command-S; the file is to be WANTED (| is a new line)
	local n=$1 want=$2 got i; shift 2; for k in "$@"; do xdotool key "$k"; sleep .15; done; xdotool key super+s
	for i in $(seq 25); do got=$(tr '\n' '|' < "$F"); [ "${got%|}" = "$want" ] && break; sleep .2; done
	if [ "${got%|}" = "$want" ]; then echo "ok    $n"; else echo "FAIL  $n: [${got%|}], not [$want]"; bad=$((bad + 1)); fi; }
step "Command-Down: the end of the text" "one two three|four five sixb" super+Down b
step "Option-Left: before the word, and no word moves" "one two three|four five csixb" alt+Left c
step "Option-Left twice more" "one two three|four dfive csixb" alt+Left alt+Left d
step "Option-Right: after the word" "one two three|four dfivee csixb" alt+Right e
step "Command-Left: the line's start" "one two three|ffour dfivee csixb" super+Left f
step "Command-Right: the line's end" "one two three|ffour dfivee csixbg" super+Right g
step "Command-Up: the start of the text" "hone two three|ffour dfivee csixbg" super+Up h
step "Shift-Option-Right: chosen, and typed over" "hi two three|ffour dfivee csixbg" shift+alt+Right i
step "Option-Delete: the word before" "hi two three|ffour dfivee " super+Down alt+BackSpace
step "Command-Delete: to the line's start" "hi two three" super+BackSpace BackSpace
[ $bad = 0 ] && echo "ALL PASSED" || { echo "$bad wrong"; exit 1; }
