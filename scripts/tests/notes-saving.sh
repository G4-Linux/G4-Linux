#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Notes on a full disk: what was typed isn't lost. It says that the note can't be saved, keeps it on the screen,
# asks before it closes, and saves it once there's room.
#   scripts/tests/notes-saving.sh        in the forge VM (gcc, GTK 3, SQLite, Xvfb, xdotool, python3); needs no root
# Everything is in a folder of its own; the full disk is a small one in memory that only this test sees.
set -u
here=$(cd "$(dirname "$0")" && pwd); S=$(cd "$here/../.." && pwd)
if [ "${1:-}" = --full ]; then     # (inside: a disk of 3 MB of its own on $2, then the rest as a command)
	mount -t tmpfs -o size=3m tmpfs "$2" && shift 2 && exec "$@"
	exit 9
fi
W=$(mktemp -d "${TMPDIR:-/var/tmp}/notes-saving.XXXXXX"); mkdir -p "$W/run" "$W/disk" "$W/src"; chmod 700 "$W/run"
pass=0 fail=0 XV=
trap '[ -z "$XV" ] || kill "$XV" 2>/dev/null; rm -rf "${W:?}"' EXIT
ok() { pass=$((pass + 1)); echo "ok    $1"; }
no() { fail=$((fail + 1)); echo "FAIL  $1"; }
is() { if [ "$2" = "$3" ]; then ok "$1"; else no "$1: '$2', not '$3'"; fi; }
export LANG=C.UTF-8 LC_ALL=C.UTF-8 DBUS_SESSION_BUS_ADDRESS=disabled: XDG_RUNTIME_DIR=$W/run NO_AT_BRIDGE=1 GSETTINGS_BACKEND=memory
export GDK_BACKEND=x11 G4_NOTES_NO_UNIQUE=1 G4_NO_LINGER=1

cp -R "$S"/apps/notes/. "$W/src/"; rm -f "$W/src/g4-notes"
make -s -C "$W/src" CFLAGS="-O1 -g ${CFLAGS_EXTRA:-}" LDFLAGS="${CFLAGS_EXTRA:-}" g4-notes || exit 1
exec 8> "$W/display"
Xvfb -displayfd 8 -screen 0 1024x768x24 -nolisten tcp > "$W/xvfb.log" 2>&1 < /dev/null & XV=$!
for i in $(seq 100); do [ -s "$W/display" ] && break; sleep .1; done
[ -s "$W/display" ] || { echo "FAIL  there's no screen to test on"; exit 1; }
DISPLAY=:$(cat "$W/display"); export DISPLAY

windows() { xdotool search --onlyvisible --name '^Notes$' 2>/dev/null; }
count() { windows | wc -l; }
asked() { local i; for i in $(seq 160); do [ "$(count)" -gt 1 ] && return 0; sleep .25; done; return 1; }   # a question or a message is up
press() { local w; w=$(windows | grep -vx "$main" | tail -1); [ -z "$w" ] || { xdotool windowfocus "$w"; sleep .4; xdotool key "$1"; sleep .6; }; }
until_file() { local i; for i in $(seq 240); do [ -s "$1" ] && return 0; [ "$(count)" -gt 1 ] && press Return; sleep .25; done; return 1; }
kept() { python3 - "$(find "$HOME/share" -name notes.db)" "$1" <<'PY'
import sqlite3, sys
d = sqlite3.connect(sys.argv[1]); print(d.execute("select count(*) from notes where instr(body, ?)", (sys.argv[2],)).fetchone()[0])
PY
}
full() {
	export HOME=$W/disk/home XDG_DATA_HOME=$W/disk/home/share XDG_CONFIG_HOME=$W/disk/home/config XDG_CACHE_HOME=$W/cache; mkdir -p "$HOME"
	G4_NOTES_TEST="new,type=Shopping,save,new,type=Second,save,quit" timeout 60 "$W/src/g4-notes" >> "$W/log" 2>&1 < /dev/null
	is "two notes" "$(kept Shopping) $(kept Second)" "1 1"
	long=$(for i in $(seq 1100); do printf '\\nline %04d of a long evening of writing it all down' "$i"; done)
	G4_NOTES_TEST="dump=$W/ready,wait,wait,note=0,end,type=\\nTHE EVENING$long,wait,wait,note=1,dump=$W/screen,wait,quit,wait,wait,wait,wait" \
		"$W/src/g4-notes" >> "$W/log" 2>&1 < /dev/null & P=$!
	until_file "$W/ready"; main=$(windows | tail -1); cat /dev/zero > "$W/disk/filler" 2>/dev/null
	if asked; then ok "a full disk: Notes says that the note can't be saved"; else no "a full disk: Notes says that the note can't be saved"; fi
	until_file "$W/screen"; is "another note chosen: what was typed is still on the screen" "$(grep -ac 'THE EVENING' "$W/screen")" 1
	if asked; then ok "Quit asks first"; else no "Quit asks first"; fi
	rm "$W/disk/filler"; press Escape; sleep 2
	is "Cancel: still open" "$(kill -0 "$P" 2>/dev/null && count)" 1
	is "...and with room again, what was typed is saved" "$(kept 'THE EVENING')" 1
	is "...in its own note, and the other one is as it was" "$(kept Shopping) $(kept Second)" "1 1"
	kill "$P" 2>/dev/null; wait "$P" 2>/dev/null; echo "$pass $fail" > "$W/count"
}
export W pass fail; export -f full windows count asked press until_file kept ok no is
if unshare -Urm bash "$0" --full "$W/disk" bash -c full; then read -r pass fail < "$W/count"
else echo "      (not tried: this system gives a test no disk of its own)"; fi

grep -aE 'runtime error|AddressSanitizer|CRITICAL' "$W/log" | sort | uniq -c | head -5
if grep -qaE 'runtime error|AddressSanitizer|CRITICAL' "$W/log"; then no "nothing went wrong inside"; else ok "nothing went wrong inside"; fi
echo "$pass passed, $fail failed"; [ "$fail" = 0 ]
