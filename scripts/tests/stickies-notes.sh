#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Stickies loses no note: with a damaged file, one that can't be read, and a full disk.
#   scripts/tests/stickies-notes.sh        in the forge VM (gcc, GTK 3, Xvfb, xdotool, python3); needs no root
# Everything is in a folder of its own; the full disk is a small one in memory that only this test sees.
set -u
here=$(cd "$(dirname "$0")" && pwd); S=$(cd "$here/../.." && pwd)
if [ "${1:-}" = --full ]; then     # (inside: a disk of 3 MB of its own on $2, then the rest as a command)
	mount -t tmpfs -o size=3m tmpfs "$2" && shift 2 && exec "$@"
	exit 9
fi
W=$(mktemp -d "${TMPDIR:-/var/tmp}/stickies-notes.XXXXXX"); mkdir -p "$W/run" "$W/disk" "$W/src"; chmod 700 "$W/run"
pass=0 fail=0 XV= P=
trap 'for p in $P $XV; do kill "$p" 2>/dev/null; done; rm -rf "${W:?}"' EXIT
ok() { pass=$((pass + 1)); echo "ok    $1"; }
no() { fail=$((fail + 1)); echo "FAIL  $1"; }
is() { if [ "$2" = "$3" ]; then ok "$1"; else no "$1: '$2', not '$3'"; fi; }
export LANG=C.UTF-8 LC_ALL=C.UTF-8 DBUS_SESSION_BUS_ADDRESS=disabled: XDG_RUNTIME_DIR=$W/run NO_AT_BRIDGE=1 GSETTINGS_BACKEND=memory
export GDK_BACKEND=x11 G4_STICKIES_NO_UNIQUE=1 G4_NO_LINGER=1

cp "$S"/apps/stickies/* "$W/src/"; rm -f "$W/src/g4-stickies"
make -s -C "$W/src" CFLAGS="-O1 -g ${CFLAGS_EXTRA:-}" LDFLAGS="${CFLAGS_EXTRA:-}" g4-stickies || exit 1
exec 8> "$W/display"
Xvfb -displayfd 8 -screen 0 1024x768x24 -nolisten tcp > "$W/xvfb.log" 2>&1 < /dev/null & XV=$!
for i in $(seq 100); do [ -s "$W/display" ] && break; sleep .1; done
[ -s "$W/display" ] || { echo "FAIL  there's no screen to test on"; exit 1; }
DISPLAY=:$(cat "$W/display"); export DISPLAY

# home FOLDER: three notes there. F is their file.
home() {
	export HOME=$1 XDG_DATA_HOME=$1/share XDG_CONFIG_HOME=$1/config XDG_CACHE_HOME=$1/cache
	F=$XDG_DATA_HOME/g4linux/stickies/stickies.ini; mkdir -p "$(dirname "$F")"
	python3 - "$F" <<'PY'
import sys
f = open(sys.argv[1], "w", encoding="utf-8")
for i, t in enumerate(["Milk, eggs\\nand bread", "The boiler: 555-0101", "Grüße an Zoë"]):
    f.write(f"[note-{i + 1}]\ncolour=Blue\nx={40 + i * 260}\ny=60\nwidth=220\nheight=150\nsize=0\n"
            f"folded=false\nfloating=false\nsee-through=true\ntext={t}\n\n")
PY
	cp "$F" "$W/as-it-was"
}
# damage PYTHON: the file's bytes, d, changed
damage() { python3 - "$F" "$1" <<'PY'
import sys
d = open(sys.argv[1], "rb").read(); v = {"d": d}; exec(sys.argv[2], v); open(sys.argv[1], "wb").write(v["d"])
PY
	cp "$F" "$W/as-it-was"; }
start() { G4_STICKIES_TEST=$1 "$W/src/g4-stickies" >> "$W/log" 2>&1 < /dev/null & P=$!; }
ended() { local i; for i in $(seq $(($1 * 5))); do kill -0 "$P" 2>/dev/null || { wait "$P"; P=; return 0; }; sleep .2; done; return 1; }
stop() { [ -z "$P" ] || { kill "$P" 2>/dev/null; wait "$P" 2>/dev/null; }; P=; }
windows() { xdotool search --onlyvisible --name '^Stickies$' 2>/dev/null | wc -l; }
press() { local w; w=$(xdotool search --onlyvisible --name '^Stickies$' 2>/dev/null | tail -1); xdotool windowfocus "$w"; sleep .4; xdotool key "$1"; }
says() { grep -c "^text=.*$1" "$F"; }
kept() { local f; for f in "$(dirname "$F")"/stickies-damaged-*; do cmp -s "$f" "$W/as-it-was" && { echo kept; return; }; done; echo "not kept"; }
texts() { echo "$(says 'Milk, eg') $(says 555-0101) $(says 'an Zo') of $(grep -c '^text=.' "$F")"; }

home "$W/1"; start save,quit; ended 15; is "opened and quit: the three notes as they were" "$(texts)" "1 1 1 of 3"
is "...and no second file" "$(kept)" "not kept"

n=1
while IFS='|' read -r what how; do
	n=$((n + 1)); home "$W/$n"; damage "$how"; start save,quit; ended 15
	is "$what: the three notes are there" "$(texts)" "1 1 1 of 3"
	is "...and the damaged file is kept" "$(kept)" kept
done <<'LIST'
a line cut short|d = d.replace(b"height=150\nsize=0", b"heig\nsize=0", 1)
a byte that isn't text|d = d.replace(b"The boiler", b"The \xff boiler")
the first note's name damaged|d = d.replace(b"[note-1]", b"[note\x01", 1)
zeros from one note into the next|a = d.index(b"gs\\nand bread"); b = d.index(b"te-2]"); d = d[:a] + bytes(b - a) + d[b:]
LIST

if [ "$(id -u)" != 0 ]; then
	home "$W/no"; chmod 000 "$F"; start save,quit; sleep 3
	is "a file that can't be read: Stickies says so, and shows no note" "$(windows)" 1
	press Return; if ended 10; then ok "...and quits"; else no "...and quits"; stop; fi
	chmod 600 "$F"; is "...and it's as it was" "$(cmp "$F" "$W/as-it-was" && echo same)" same
fi

full() {
	home "$W/disk/home"; start "type=EVENING ,colour=2,colour=2,colour=2,colour=2,quit"; cat /dev/zero > "$W/disk/filler" 2>/dev/null
	sleep 3; is "a full disk: Stickies says that the notes can't be saved" "$(windows)" 4
	sleep 3; is "Quit asks first" "$(windows)" 5
	rm "$W/disk/filler"; press Escape; sleep 2
	is "Cancel: still open" "$(kill -0 "$P" 2>/dev/null && windows)" 4
	is "...and with room again, what was typed is saved" "$(says EVENING)" 1
	stop; echo "$pass $fail" > "$W/count"
}
export W S here pass fail; export -f full home start stop windows press says ok no is
if unshare -Urm bash "$0" --full "$W/disk" bash -c full; then read -r pass fail < "$W/count"
else echo "      (not tried: a full disk; this system gives a test no disk of its own)"; fi

grep -aE 'runtime error|AddressSanitizer|CRITICAL' "$W/log" | sort | uniq -c | head -5
grep -qaE 'runtime error|AddressSanitizer|CRITICAL' "$W/log" && no "nothing went wrong inside" || ok "nothing went wrong inside"
echo "$pass passed, $fail failed"; [ "$fail" = 0 ]
