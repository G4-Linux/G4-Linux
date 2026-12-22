#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Notes keeps every picture that a note has, or may have: with the disk full, with notes.db damaged, gone, or an
# older one put back, and when another note that has it is deleted; and it doesn't open an empty window over notes
# that it can't read.
#   scripts/tests/notes-pictures.sh        in the forge VM (gcc, GTK 3, SQLite, Xvfb, xdotool, python3); needs no root
# Everything is in a folder of its own; the full disk is a small one in memory that only this test sees.
set -u
here=$(cd "$(dirname "$0")" && pwd); S=$(cd "$here/../.." && pwd)
if [ "${1:-}" = --full ]; then     # (inside: a disk of 3 MB of its own on $2, then the rest as a command)
	mount -t tmpfs -o size=3m tmpfs "$2" && shift 2 && exec "$@"
	exit 9
fi
W=$(mktemp -d "${TMPDIR:-/var/tmp}/notes-pictures.XXXXXX"); mkdir -p "$W/run" "$W/disk"; chmod 700 "$W/run"
pass=0 fail=0 XV= P=
trap 'for p in $P $XV; do kill "$p" 2>/dev/null; done; rm -rf "${W:?}"' EXIT
ok() { pass=$((pass + 1)); echo "ok    $1"; }
no() { fail=$((fail + 1)); echo "FAIL  $1"; }
is() { if [ "$2" = "$3" ]; then ok "$1"; else no "$1: '$2', not '$3'"; fi; }
export LANG=C.UTF-8 LC_ALL=C.UTF-8 DBUS_SESSION_BUS_ADDRESS=disabled: XDG_RUNTIME_DIR=$W/run NO_AT_BRIDGE=1 GSETTINGS_BACKEND=memory

gcc -std=gnu11 -O1 -Wall -Wextra ${CFLAGS_EXTRA:-} -I"$S/apps/notes" -o "$W/store" "$here/notes-store.c" $(pkg-config --cflags --libs gtk+-3.0 sqlite3) || exit 1

# home FOLDER: a library there, with one note that has two pictures, given months ago
home() {
	export HOME=$1 XDG_DATA_HOME=$1/share XDG_CONFIG_HOME=$1/config XDG_CACHE_HOME=$1/cache; mkdir -p "$HOME"
	N=$XDG_DATA_HOME/g4linux/notes; "$W/store" new=a.png,b.png > /dev/null; put a.png b.png
}
put() { local f; for f in "$@"; do for f in "$f" "view-$f"; do echo picture > "$N/pictures/$f"; touch -d '60 days ago' "$N/pictures/$f"; done; done; }
start() { "$W/store" "$@" 2>> "$W/log"; }
there() { (cd "$N/pictures" && ls | grep -v '^view-' | tr '\n' ' ' | sed 's/ $//'); }
both="a.png b.png"

home "$W/1"; start; is "opened as always: its pictures are there" "$(there)" "$both"

full() {
	home "$W/disk/home"; cat /dev/zero > "$W/disk/filler" 2>/dev/null
	start > "$W/said"; is "a full disk: Notes doesn't open its notes" "$?" 3
	case $(cat "$W/said") in *"disk is full"*) ok "...and says that the disk is full" ;; *) no "...and says that the disk is full: '$(cat "$W/said")'" ;; esac
	is "...and every picture is still there" "$(there)" "$both"
	rm "$W/disk/filler"; start "read=1" > "$W/said"; is "room again: the note is there" "$(cat "$W/said")" "read"
	is "...with its pictures" "$(there)" "$both"
	echo "$pass $fail" > "$W/count"
}
export W S here pass fail; export -f full home put start there is ok no; export both
if unshare -Urm bash "$0" --full "$W/disk" bash -c full; then read -r pass fail < "$W/count"
else echo "      (not tried: a full disk; this system gives a test no disk of its own)"; fi

home "$W/2"; printf 'this is not a database, not any longer' | dd of="$N/notes.db" conv=notrunc 2>/dev/null
start > /dev/null; is "notes.db damaged: Notes doesn't open it" "$?" 3; is "...and every picture is still there" "$(there)" "$both"

home "$W/2b"; is "the notes can be listed" "$(start list)" 1
python3 - "$N/notes.db" <<'PY'
import sqlite3, sys
d = sqlite3.connect(sys.argv[1]); size = d.execute("pragma page_size").fetchone()[0]
page = d.execute("select rootpage from sqlite_master where type = 'table' and name = 'notes'").fetchone()[0]; d.close()
f = open(sys.argv[1], "r+b"); f.seek((page - 1) * size); f.write(b"\0" * size); f.close()
PY
is "part of notes.db damaged: Notes knows that it couldn't list them all" "$(start list)" "0, not all of them"
is "...nor read the note" "$(start "read=1")" "can't be read"; start "later=2"; start
is "...and every picture is still there" "$(there)" "$both"

home "$W/3"; rm "$N/notes.db"; start; start; is "notes.db gone (its backup comes back later): every picture is still there" "$(there)" "$both"

home "$W/4"; cp "$N/notes.db" "$W/older.db"; start "new=c.png" > /dev/null; put c.png; cp "$W/older.db" "$N/notes.db"; start; start
is "an older notes.db put back: the pictures of the newer notes are still there" "$(there)" "$both c.png"

home "$W/5"; start "set=1:a.png"; start; is "taken out of its note: still there for a day" "$(there)" "$both"
start "later=2"; start; is "...and gone after it" "$(there)" "a.png"
start "set=1:" "set=1:a.png" "later=2"; start; is "taken out and put back: still there after a day" "$(there)" "a.png"

home "$W/6"; start "new=a.png" > /dev/null; start "set=1:b.png" "later=2"; start
is "in two notes, and taken out of one: still there" "$(there)" "$both"
start "set=2:" "later=2"; start; is "...and taken out of the other: gone" "$(there)" "b.png"

home "$W/8"; start "new=a.png" "gone=1" > /dev/null
is "in two notes, and one of them deleted for good: still there" "$(there)" "a.png"
start "gone=2"; is "...and the other too: gone" "$(there)" ""

# ---- Notes itself ----
mkdir -p "$W/app"; cp -R "$S/apps/notes/." "$W/app/"
make -s -C "$W/app" CFLAGS="-O1 ${CFLAGS_EXTRA:-}" 2>&1 | grep -E 'warning|error' && no "Notes builds without a warning"
exec 8> "$W/display"
Xvfb -displayfd 8 -screen 0 1024x768x24 -nolisten tcp > /dev/null 2>&1 < /dev/null & XV=$!
for k in $(seq 100); do [ -s "$W/display" ] && break; sleep .1; done
export DISPLAY=:$(cat "$W/display") GDK_BACKEND=x11 G4_NOTES_NO_UNIQUE=1
# windows PID: what kinds of window it shows
windows() { local x; for x in $(xdotool search --onlyvisible --pid "$1" 2>/dev/null); do xprop -id "$x" _NET_WM_WINDOW_TYPE 2>/dev/null | grep -oE 'DIALOG|NORMAL'; done | sort -u | tr '\n' ' ' | sed 's/ $//'; }

home "$W/7"; printf 'this is not a database, not any longer' | dd of="$N/notes.db" conv=notrunc 2>/dev/null
"$W/app/g4-notes" > "$W/log2" 2>&1 < /dev/null & P=$!
for k in $(seq 60); do [ -n "$(windows $P)" ] && break; sleep .25; done; sleep 1
is "Notes says that it can't open them, over no empty window" "$(windows $P)" "DIALOG"
xdotool windowfocus "$(xdotool search --onlyvisible --pid $P 2>/dev/null | tail -1)"; sleep .5; xdotool key Return
for k in $(seq 40); do kill -0 $P 2>/dev/null || break; sleep .25; done
if kill -0 $P 2>/dev/null; then no "...and ends"; else ok "...and ends"; fi; P=
is "...and every picture is still there" "$(there)" "$both"

# A note's words and picture copied into a new one with the keys, the first deleted, and its 30 days over.
export HOME=$W/9 XDG_DATA_HOME=$W/9/share XDG_CONFIG_HOME=$W/9/config XDG_CACHE_HOME=$W/9/cache; N=$XDG_DATA_HOME/g4linux/notes; mkdir -p "$HOME"
python3 -c 'import sys, gi; gi.require_version("GdkPixbuf", "2.0"); from gi.repository import GdkPixbuf as P
p = P.Pixbuf.new(P.Colorspace.RGB, False, 8, 60, 40); p.fill(0xff8800ff); p.savev(sys.argv[1], "png", [], [])' "$HOME/lake.png"
touch -d '60 days ago' "$HOME/lake.png"
G4_NOTES_TEST="new,type=The lake\n,picture=$HOME/lake.png,save" "$W/app/g4-notes" > "$W/log3" 2>&1 < /dev/null & P=$!
for k in $(seq 60); do grep -q 'test: save' "$W/log3" && break; sleep .25; done; sleep 1
xdotool windowfocus "$(xdotool search --onlyvisible --pid $P 2>/dev/null | tail -1)"; sleep .5
for k in ctrl+a ctrl+c ctrl+n ctrl+v; do xdotool key $k; sleep 1; done; sleep 1
kill $P; wait $P 2>/dev/null; P=
is "copied into a new note with Notes' own keys: both can be read" "$(start read=1 read=2 | tr '\n' ' ')" "read read "
is "...with one picture" "$(there | wc -w)" 1; was=$(there)
start "trash=1:31"; start
is "...and when the first note's 30 days are over, the second still has it" "$(there)" "$was"

echo "notes-pictures: $pass passed, $fail failed"
[ $fail = 0 ]
