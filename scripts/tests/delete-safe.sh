#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Voice Memos and Font Book: what's deleted goes to the Trash; when the Trash can't take it, it's
# asked about first, and Cancel (the default) keeps it. Photos: its self-test (albums and Undo among it).
#   scripts/tests/delete-safe.sh     (in the VM; its files go in a new folder in ~/work, its screen is :249)
set -u
S=$(cd "$(dirname "$0")/../.." && pwd); mkdir -p "$HOME/work"
T=$(mktemp -d "$HOME/work/delete-safe.XXXXXX") || exit 1
D=${TEST_DISPLAY:-:249}; [ -e "/tmp/.X${D#:}-lock" ] && { echo "display $D is taken"; exit 1; }
f=0; ok() { if eval "$2"; then echo "PASS  $1"; else echo "FAIL  $1"; f=$((f + 1)); fi; }
pids=(); APP=; trap 'for p in $APP "${pids[@]}"; do kill "$p" 2> /dev/null; done' EXIT
cp -a "$S/apps" "$T/apps"
for a in voicememos fontbook photos; do make -s -C "$T/apps/$a" CFLAGS="-O1 -g -fsanitize=address,undefined" LDFLAGS="-fsanitize=address,undefined" > "$T/$a.build" 2>&1 || { cat "$T/$a.build"; exit 1; }; done
export HOME="$T/home" XDG_RUNTIME_DIR="$T/run" XDG_DATA_HOME="$T/home/.local/share" XDG_CONFIG_HOME="$T/home/.config" XDG_CACHE_HOME="$T/home/.cache" DISPLAY=$D NO_AT_BRIDGE=1 LC_ALL=C.UTF-8 GTK_THEME=Adwaita ASAN_OPTIONS=detect_leaks=0
unset DBUS_SESSION_BUS_ADDRESS
M="$HOME/Music/Voice Memos" F="$XDG_DATA_HOME/fonts"; mkdir -p "$M" "$F" "$XDG_CONFIG_HOME" "$T/run"; chmod 700 "$T/run"
"$T/apps/photos/g4-photos" --self-test > "$T/photos.log" 2>&1; ok "Photos: its self-test, with Undo for albums" '[ $? = 0 ] && grep -q "Undo Delete Album" $T/photos.log && ! grep -q ^FAIL $T/photos.log'
Xvfb "$D" -screen 0 1024x768x24 -nolisten tcp > /dev/null 2>&1 & pids+=($!); sleep 2; xset r off 2> /dev/null
top() { local w; w=$(xdotool search --onlyvisible --class . 2> /dev/null | tail -1); [ -n "$w" ] && xdotool windowfocus "$w"; sleep .5; }
key() { local k; for k in "$@"; do xdotool key --clearmodifiers "$k"; sleep .5; done; }
wins() { xdotool search --onlyvisible --class . 2> /dev/null | wc -l; }
till() { local i; for i in $(seq 240); do eval "$1" && return 0; sleep .25; done; return 1; }
run() { "$T/apps/$1/$2" > "$T/$1.log" 2>&1 & APP=$!; till "[ \$(wins $2) -gt 0 ]" || { echo "FAIL  $1: no window in a minute"; exit 1; }; sleep 4; top "$2"; }
quit() { kill "$APP"; wait "$APP" 2> /dev/null; APP=; ! grep -qE "ERROR|runtime error|CRITICAL" "$T/$1.log"; }
trash() { mv "$XDG_DATA_HOME/Trash" "$T/trash-$RANDOM" 2> /dev/null; [ "${1:-}" = broken ] && echo x > "$XDG_DATA_HOME/Trash"; return 0; }

for n in One Two; do ffmpeg -v error -f lavfi -i sine=440 -t 2 -c:a libopus "$M/$n.opus" < /dev/null; done
left() { ls "$M"/*.opus 2> /dev/null | wc -l; }
trash broken; run voicememos g4-voicememos; n=$(wins g4-voicememos)
key ctrl+BackSpace; till '[ $(wins g4-voicememos) -gt $n ]'; top g4-voicememos; ok "Voice Memos, the Trash not working: it asks, and nothing's gone yet" '[ $(wins g4-voicememos) -gt $n ] && [ $(left) = 2 ]'
key Return; till '[ $(wins g4-voicememos) = $n ]'; ok "...Return is Cancel: the recording is kept" '[ $(left) = 2 ] && [ $(wins g4-voicememos) = $n ]'
top g4-voicememos; key ctrl+BackSpace; till '[ $(wins g4-voicememos) -gt $n ]'; top g4-voicememos; key Tab space; till '[ $(left) = 1 ]'; ok "...Delete: that one is gone, the other isn't" '[ $(left) = 1 ]'
trash; top g4-voicememos; key ctrl+BackSpace; till '[ $(left) = 0 ]'; ok "...the Trash working: it's there, and nothing was asked" '[ $(left) = 0 ] && [ $(ls $XDG_DATA_HOME/Trash/files | wc -l) = 1 ] && [ $(wins g4-voicememos) = $n ]'
ok "...nothing for the sanitizers to say" 'quit voicememos'

src=$(fc-list : file | grep -oE '^[^:]+\.ttf' | sort | head -1); fam=$(fc-scan -f '%{family[0]}' "$src")
python3 - "$src" "$F/Aaa.ttf" "$fam" <<'P'
import sys
d = open(sys.argv[1], "rb").read(); n = sys.argv[3]; new = ("AAA Test Font " * 9)[:len(n)]
for e in ("utf-16-be", "latin-1"): d = d.replace(n.encode(e), new.encode(e))
open(sys.argv[2], "wb").write(d)
P
trash broken; run fontbook g4-fontbook; n=$(wins g4-fontbook); key ctrl+f; xdotool type --delay 40 AAA; sleep 1; key Down; sleep 1
remove() { top g4-fontbook; key Delete; till '[ $(wins g4-fontbook) -gt $n ]'; top g4-fontbook; key Return; }
remove; till '[ $(wins g4-fontbook) -gt $n ] && sleep 1.5'; top g4-fontbook; ok "Font Book, the Trash not working: it asks first" '[ $(wins g4-fontbook) -gt $n ] && [ -e $F/Aaa.ttf ]'
key Return; sleep 2; ok "...Return is Cancel: the font is kept" '[ -e $F/Aaa.ttf ] && [ $(wins g4-fontbook) = $n ]'
trash; top g4-fontbook; key ctrl+f; key Down; sleep 1; remove; till '! [ -e $F/Aaa.ttf ]'; ok "...the Trash working: it goes there" '! [ -e $F/Aaa.ttf ] && [ -e $XDG_DATA_HOME/Trash/files/Aaa.ttf ]'
ok "...nothing for the sanitizers to say" 'quit fontbook'
echo "$([ $f = 0 ] && echo all passed || echo "$f failed")   ($T)"; exit $((f > 0))
