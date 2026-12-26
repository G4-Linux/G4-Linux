#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Notes with 600 notes: only the rows that are seen are filled, wherever somebody scrolls to, and otherwise the list is as
# it always was: its order and its length, its headings, the note that's chosen, the search, the keys, Delete, and the gallery.
#   scripts/tests/notes-long-list.sh        in the forge VM (gcc, GTK 3, SQLite, Xvfb, xdotool, python3); needs no root
#   PROGRAM=.../g4-notes                    tries that one instead of building it
# Everything is in a folder of its own.
set -u
here=$(cd "$(dirname "$0")" && pwd); S=$(cd "$here/../.." && pwd)
W=$(mktemp -d "${TMPDIR:-/var/tmp}/notes-long.XXXXXX"); mkdir -p "$W/run" "$W/src"; chmod 700 "$W/run"
pass=0 fail=0 XV=
trap '[ -z "$XV" ] || kill "$XV" 2>/dev/null; rm -rf "${W:?}"' EXIT
ok() { pass=$((pass + 1)); echo "ok    $1"; }
no() { fail=$((fail + 1)); echo "FAIL  $1"; }
is() { if [ "$2" = "$3" ]; then ok "$1"; else no "$1: '$2', not '$3'"; fi; }
export LANG=C.UTF-8 LC_ALL=C.UTF-8 DBUS_SESSION_BUS_ADDRESS=disabled: XDG_RUNTIME_DIR=$W/run NO_AT_BRIDGE=1 GSETTINGS_BACKEND=memory
export GDK_BACKEND=x11 G4_NOTES_NO_UNIQUE=1 G4_NO_LINGER=1

if [ -z "${PROGRAM:-}" ]; then
	cp -R "$S"/apps/notes/. "$W/src/"; rm -f "$W/src/g4-notes" "$W"/src/*.o
	make -s -C "$W/src" CFLAGS="-O1 -g ${CFLAGS_EXTRA:-}" LDFLAGS="${CFLAGS_EXTRA:-}" g4-notes || exit 1
	PROGRAM=$W/src/g4-notes
fi
exec 8> "$W/display"
Xvfb -displayfd 8 -screen 0 1024x768x24 -noreset -nolisten tcp > "$W/xvfb.log" 2>&1 < /dev/null & XV=$!
for i in $(seq 100); do [ -s "$W/display" ] && break; sleep .1; done
[ -s "$W/display" ] || { echo "FAIL  there's no screen to test on"; exit 1; }
DISPLAY=:$(cat "$W/display"); export DISPLAY

# home NAME: 600 notes, two pinned; every third has the word "wharf", every fifth a picture
home() {
	export HOME=$W/$1 XDG_DATA_HOME=$W/$1/share XDG_CONFIG_HOME=$W/$1/config XDG_CACHE_HOME=$W/$1/cache; mkdir -p "$HOME"
	G4_NOTES_TEST="wait,quit" timeout 60 "$PROGRAM" >> "$W/log" 2>&1 < /dev/null
	N=$XDG_DATA_HOME/g4linux/notes; conf=$(grep -rl '^\[Notes\]' "$XDG_CONFIG_HOME" | head -1)
	python3 - "$N" <<'PY'
import sqlite3, sys, zlib, struct
n = sys.argv[1]; d = sqlite3.connect(n + "/notes.db"); d.execute("delete from notes")
def png(name, c):
    rows = b"".join(b"\0" + b"".join(bytes([(x * c) % 256, (y * 3) % 256, c * 9 % 256]) for x in range(120)) for y in range(90))
    chunk = lambda t, b: struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b))
    b = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 120, 90, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b"")
    for f in (name, "view-" + name): open(n + "/pictures/" + f, "wb").write(b)
import os; os.makedirs(n + "/pictures", exist_ok=True)
for i in range(1, 601):
    word = " by the wharf" if i % 3 == 0 else ""; pic = f"p{i}.png" if i % 5 == 0 else None
    if pic: png(pic, i % 23 + 1); d.execute("insert into pictures values (?, ?)", (i, pic))
    t = f"Note {i}{word}"
    d.execute("insert into notes (id, folder, title, snippet, plain, body, picture, pinned, created, modified) values (?, 1, ?, ?, ?, ?, ?, ?, ?, ?)",
              (i, t, "and a line under it", t + "\nand a line under it", t + "\nand a line under it", pic, i in (77, 301), 1700000000 + i, 1700000000 + i * 60))
d.commit()
PY
}
open_at() { sed -i '/^note=/d;/^gallery=/d' "$conf"; printf 'note=%s\ngallery=%s\n' "$1" "${2:-0}" >> "$conf"; }
notes() { G4_NOTES_TEST=$1 timeout 90 "$PROGRAM" 2>> "$W/log" >> "$W/log" < /dev/null; }
# what the list should be: want [WHERE [CHOSEN]]
want() { python3 - "$N/notes.db" "${1:-1}" "${2:-0}" "${3:-list}" <<'PY'
import sqlite3, sys
d = sqlite3.connect(sys.argv[1]); chosen = int(sys.argv[3]); searching = sys.argv[2] != "1"; was = None
for i, p in d.execute(f"select id, pinned from notes where deleted = 0 and {sys.argv[2]} order by " + ("" if searching else "pinned desc, ") + "modified desc"):
    if sys.argv[4] == "cards": print(f"card {i}" + (" chosen" if i == chosen else "")); continue
    h = "Pinned: " if p and was is None else "Notes: " if not p and was else ""
    print(f"{h}{i}" + (" chosen" if i == chosen else "")); was = p
PY
}
same() { # NAME FILE WANTED: the rows of the list
	grep -v '^card\|^note\|^at\|^high\|^empty\|^sight\|^moved' "$2" > "$W/got"; if cmp -s "$W/got" "$3"; then ok "$1"; else no "$1: $(diff "$W/got" "$3" | head -3 | tr '\n' '|')"; fi; }

home a; open_at 200
notes "settled,rows=$W/1,search=wharf,wait,settled,rows=$W/2,search=,wait,settled,rows=$W/3,note=450,rows=$W/4,delete,settled,rows=$W/5,note=333,pin,settled,rows=$W/6,quit"
came=$(sed -n 's/^test: drawn, \([0-9]*\) rows empty.*/\1/p' "$W/log" | tail -1)
if [ "${came:-0}" -gt 550 ]; then ok "600 notes: the window is drawn with most of their rows still empty"; else no "600 notes: only ${came:-0} rows were empty when the window was drawn"; fi
python3 - "$N/notes.db" > "$W/ids" <<'PY'
import sqlite3, sys
d = sqlite3.connect(sys.argv[1]); print(*d.execute("select id from notes where deleted != 0").fetchone())
PY
gone=$(cat "$W/ids"); cp "$N/notes.db" "$W/after.db"
sqlite() { python3 -c 'import sqlite3,sys; d=sqlite3.connect(sys.argv[1]); d.execute(sys.argv[2]); d.commit()' "$@"; }
last=$(grep ' chosen' "$W/6" | sed 's/^.*: //; s/ chosen//')
sqlite "$N/notes.db" "update notes set pinned = 0 where id = $last"; sqlite "$N/notes.db" "update notes set deleted = 0 where id = $gone"
want 1 200 > "$W/w"; same "...but they're all there, in order, under their headings, with the note it was left at chosen" "$W/1" "$W/w"
is "...which is the one shown" "$(grep '^note' "$W/1")" "note 200"
want "plain like '%wharf%'" "$(want "plain like '%wharf%'" | head -1)" > "$W/w"; same "a search finds the 200 with its word, and chooses the first" "$W/2" "$W/w"
want 1 301 > "$W/w"; same "the search emptied: all of them again" "$W/3" "$W/w"
is "a note far down, chosen" "$(sed -n 451p "$W/4")" "$gone chosen"
sqlite "$N/notes.db" "update notes set deleted = 9 where id = $gone"
want 1 $((gone - 1)) > "$W/w"; same "...and deleted: gone, and the one under it chosen" "$W/5" "$W/w"
sqlite "$N/notes.db" "update notes set pinned = 1 where id = $last"
want 1 "$last" > "$W/w"; same "one from the middle, pinned: at the top, and still chosen" "$W/6" "$W/w"

home d; open_at 0; rm -f "$W"/[1-6]
notes "note=450,focuslist,settled,wait,rows=$W/1,delete,settled,wait,rows=$W/2,pin,settled,wait,rows=$W/3,quit"
at=$(sed -n 's/^at //p' "$W/1"); if [ "${at:-0}" -gt 15000 ]; then ok "the list, scrolled to a note far down"; else no "the list isn't scrolled to a note far down: ${at:-?}"; fi
is "...and one deleted there: it stays where it is" "$(sed -n 's/^at //p' "$W/2")" "$at"
is "...and one pinned: too" "$(sed -n 's/^at //p' "$W/3")" "$at"

home e; open_at 0; rm -f "$W"/[1-6]
it() { sed -n "s/^$2 //p" "$W/$1"; }     # FILE WHAT: where the list is, how high, how many rows are empty, and how many of those in sight
notes "wait,rows=$W/1,jump,wait,settled,rows=$W/2,quit"
is "to the end in one go: the rows there are filled" "$(($(it 2 at) > 15000)) $(it 2 sight)" "1 0"
if [ "$(it 2 empty)" -gt 500 ]; then ok "...and those in between aren't"; else no "...but only $(it 2 empty) in between are empty"; fi
notes "hurry,hurried,settled,rows=$W/3,read,hurried,settled,rows=$W/4,quit"
is "scrolled quickly, with no time left over: it goes on to the last note, and none in sight is empty" "$(it 3 at) $(it 3 sight)" "$(it 2 at) 0"
notes "wait,settled,drag,hurried,rows=$W/5,settled,rows=$W/6,quit"
if [ "$(it 5 empty)" -gt 300 ]; then ok "dragged to its end where each picture takes 60 ms: that isn't standing still, and those that go by stay empty"; else no "dragged with slow pictures: only $(it 5 empty) are still empty"; fi
is "...and at the end those in sight are filled" "$(it 6 at) $(it 6 sight)" "$(it 2 at) 0"
is "read from top to bottom: all are filled" "$(it 4 empty)" 0
is "...and the list is as long as with the empty ones, and as after the jump" "$(it 1 high) $(it 2 high)" "$(it 4 high) $(it 4 high)"
is "...with its last note at the same place" "$(it 2 at)" "$(it 4 at)"

# flicked through: the titles, drawn just as the filled rows show them
notes "wait,settled,flick,flicked,settled,titles=$W/t,quit"
is "flicked through: the rows' titles are drawn, and are the same to the pixel once it stands still and all are filled" "$(sed 's/flicked [1-9][0-9]* empty/flicked, empty/' "$W/t")" "flicked, empty, titles; still 0 empty, 0 other"

# a screen reader: every row says what it is, empty or filled, and the same
notes "wait,settled,rows=$W/5,say=$W/s1,read,hurried,settled,say=$W/s2,search=wharf,wait,settled,say=$W/s3,quit"
python3 - "$N/notes.db" > "$W/w" <<'PY'
import sqlite3, sys
for t, s in sqlite3.connect(sys.argv[1]).execute("select title, snippet from notes where deleted = 0 order by pinned desc, modified desc"): print(t, "|", s)
PY
said() { python3 - "$1" "$W/w" "${2:-}" <<'PY'
import sys
got = open(sys.argv[1]).read().splitlines(); want = [l.split(" | ") for l in open(sys.argv[2]).read().splitlines() if sys.argv[3] in l]
if sys.argv[3]: got.sort(); want.sort()
print(sum(t in g and s in g for g, (t, s) in zip(got, want)), "of", len(want), "rows," if len(got) == len(want) else f"rows (but {len(got)}),", "said twice:", sum(g.count(t + " ") > 1 for g, (t, s) in zip(got, want)))
PY
}
is "a screen reader hears each row's title and line, those of $(it 5 empty) empty ones too" "$(said "$W/s1")" "600 of 600 rows, said twice: 0"
is "...and of the filled ones, from their labels" "$(said "$W/s2")" "600 of 600 rows, said twice: 0"
is "...and after a search" "$(said "$W/s3" wharf)" "200 of 200 rows, said twice: 0"

# ...and one that's filled while it has the focus isn't said again: the focus is told once, and no change of name
rm -f "$W"/h "$W"/s4
notes "settled,focuslist,listen,say=$W/s4,wait,wait,wait,settled,heard=$W/h,quit" & P=$!
for i in $(seq 100); do win=$(xdotool search --onlyvisible --name '^Notes$' 2>/dev/null | tail -1); [ -n "$win" ] && break; sleep .1; done
for i in $(seq 100); do [ -s "$W/s4" ] && break; sleep .1; done; xdotool windowfocus "$win"; sleep .2; xdotool key End; wait "$P"
last=$(tail -1 "$W/w" | sed 's/ | /.*/')
if tr '\n' '|' < "$W/h" | grep -qE "^(focus, filled: Note 600[^|]*\|)*(focus, empty: $last *\|)+now, filled: $last *\|$"; then ok "the End key: the focus comes to an empty row, which says its title and line, and nothing is said when it's filled"
else no "the End key: a reader heard $(tr '\n' '|' < "$W/h")"; fi

# letters that another font lends make a row higher than the others: nothing moves under the reader's eyes
if fc-list :lang=zh family | grep -q .; then
	sqlite "$N/notes.db" "update notes set title = '你好，世界 ' || id, snippet = '今天天气很好' where id % 7 = 0"
	notes "wait,settled,rows=$W/1,jump,wait,settled,rows=$W/2,back,hurried,settled,rows=$W/3,jump,wait,settled,rows=$W/4,quit"
	if [ "$(it 3 high)" -gt "$(it 1 high)" ]; then ok "with Chinese titles some rows are higher than the others: the list is $(($(it 3 high) - $(it 1 high))) pixels longer once they're filled"; else no "the Chinese titles aren't higher here: the next ones test nothing ($(it 1 high), $(it 3 high))"; fi
	is "...read from its end to its top: nothing moves by itself" "$(it 3 moved)" 0
	is "...and to the end in one go is to the last note, all filled" "$(($(it 2 high) - $(it 2 at))) $(it 2 sight)" "$(($(it 4 high) - $(it 4 at))) 0"
else echo "skip  no Chinese font here: rows of different heights"; fi

home b; rm -f "$W"/[1-6]; open_at 0; want 1 1 > "$W/w1"; sed 's/^1 chosen$/1/; s/^2$/2 chosen/' "$W/w1" > "$W/w2"
notes "focuslist,wait,wait,wait,rows=$W/1,wait,wait,rows=$W/2,type= and more,wait,wait,rows=$W/3,quit" & P=$!
for i in $(seq 100); do win=$(xdotool search --onlyvisible --name '^Notes$' 2>/dev/null | tail -1); [ -n "$win" ] && break; sleep .1; done
sleep 1.2; xdotool windowfocus "$win"; sleep .2; xdotool key End
for i in $(seq 100); do [ -s "$W/1" ] && break; sleep .1; done; xdotool key Up; wait "$P"
same "the End key goes to the last note" "$W/1" "$W/w1"; same "...and Up to the one over it" "$W/2" "$W/w2"
want 1 2 > "$W/w"; same "typing in it: it moves to the top, under those that are pinned" "$W/3" "$W/w"
is "...third in the list" "$(sed -n 3p "$W/3")" "Notes: 2 chosen"

home c; open_at 100 1
notes "settled,rows=$W/1,open=590,wait,rows=$W/2,quit"
want 1 100 cards > "$W/w"; grep '^card' "$W/1" > "$W/got"; if cmp -s "$W/got" "$W/w"; then ok "the gallery has all 600 cards, and the note's own is chosen"; else no "the gallery: $(diff "$W/got" "$W/w" | head -3 | tr '\n' '|')"; fi
far=$(sed -n 591p "$W/w" | sed 's/card //'); is "a card far down opens its note" "$(grep '^note' "$W/2")" "note $far"

grep -aE 'runtime error|AddressSanitizer|CRITICAL|WARNING' "$W/log" | sort | uniq -c | head -5
if grep -qaE 'runtime error|AddressSanitizer|CRITICAL' "$W/log"; then no "nothing went wrong inside"; else ok "nothing went wrong inside"; fi
echo "notes-long-list: $pass passed, $fail failed"; [ "$fail" = 0 ]
