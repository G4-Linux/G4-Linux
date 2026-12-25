#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Typing in Notes: a letter in a text without lists never asks where a letter stands (GTK would lay that paragraph out again for the answer, which
# is what made typing slow), a list's marks are where they belong, and what's drawn piece by piece is what's there when all of it is drawn.
#   scripts/tests/notes-typing.sh          in the forge VM (gcc, GTK 3, SQLite, Xvfb, python3); needs no root
#   PROGRAM=.../g4-notes                   tries that one instead of building it
#   BEFORE=.../g4-notes                    and compares each picture with that one's
#   CHANCE="1 2 3" TIMES=60               with these seeds, that many things somebody might do; CASES="lists rtl": these notes only
# Everything is in a folder of its own.
set -u
here=$(cd "$(dirname "$0")" && pwd); S=$(cd "$here/../.." && pwd)
W=$(mktemp -d "${TMPDIR:-/var/tmp}/notes-typing.XXXXXX"); mkdir -p "$W/run" "$W/src"; chmod 700 "$W/run"
pass=0 fail=0 XV=
trap '[ -z "$XV" ] || kill "$XV" 2>/dev/null; [ -n "${KEEP:-}" ] || rm -rf "${W:?}"' EXIT
ok() { pass=$((pass + 1)); echo "ok    $1"; }
no() { fail=$((fail + 1)); echo "FAIL  $1"; }
export LANG=C.UTF-8 LC_ALL=C.UTF-8 DBUS_SESSION_BUS_ADDRESS=disabled: XDG_RUNTIME_DIR=$W/run NO_AT_BRIDGE=1 GSETTINGS_BACKEND=memory
export GDK_BACKEND=x11 G4_NOTES_NO_UNIQUE=1 G4_NO_LINGER=1

if [ -z "${PROGRAM:-}" ]; then
	cp -R "$S"/apps/notes/. "$W/src/"; rm -f "$W/src/g4-notes" "$W"/src/*.o
	make -s -C "$W/src" CFLAGS="-O1 -g ${CFLAGS_EXTRA:-}" LDFLAGS="${CFLAGS_EXTRA:-}" g4-notes || exit 1
	PROGRAM=$W/src/g4-notes
fi
if [ -z "${GTK_THEME:-}" ]; then     # (with the tree's own theme: under GTK's, the words would be white on white)
	mkdir -p "$W/data/themes"; ln -s "$S/branding/desktop/theme" "$W/data/themes/G4"; export GTK_THEME=G4 XDG_DATA_DIRS=$W/data:/usr/local/share:/usr/share
fi
MODULE=${MODULE:-$W/typing.so}
[ -e "$MODULE" ] || gcc -std=gnu11 -O1 -Wall -Wextra -shared -fPIC -o "$MODULE" "$here/notes-typing.c" $(pkg-config --cflags --libs gtk+-3.0) -ldl || exit 1
if [ -z "${DISPLAY_IS:-}" ]; then
	exec 8> "$W/display"
	Xvfb -displayfd 8 -screen 0 1280x900x24 -noreset -nolisten tcp > "$W/xvfb.log" 2>&1 < /dev/null & XV=$!
	for i in $(seq 100); do [ -s "$W/display" ] && break; sleep .1; done
	[ -s "$W/display" ] || { echo "FAIL  there's no screen to test on"; exit 1; }
	DISPLAY=:$(cat "$W/display")
else DISPLAY=$DISPLAY_IS; fi
export DISPLAY

# one library with a note for each case
library() { export HOME=$1 XDG_DATA_HOME=$1/share XDG_CONFIG_HOME=$1/config XDG_CACHE_HOME=$1/cache; }
mkdir "$W/keep"; library "$W/keep"
# (RUN: what starts a program for another processor)
G4_NOTES_TEST="wait,quit" timeout 120 ${RUN:-} "$PROGRAM" >> "$W/log" 2>&1 < /dev/null
python3 -I - "$XDG_DATA_HOME/g4linux/notes" > "$W/cases" <<'PY' || exit 1
import os, sqlite3, struct, sys, zlib
n = sys.argv[1]; d = sqlite3.connect(n + "/notes.db"); d.execute("delete from notes"); os.makedirs(n + "/pictures", exist_ok=True)
def png(name, w, h):
    rows = b"".join(b"\0" + b"".join(bytes([x * 5 % 256, y * 3 % 256, 90]) for x in range(w)) for y in range(h))
    chunk = lambda t, b: struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b))
    b = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b"")
    for f in (name, "view-" + name): open(n + "/pictures/" + f, "wb").write(b)
png("one.png", 200, 120); png("small.png", 24, 16)
WORDS = "A page of words, as a letter has them, so that a line is broken now and then. "
HE = "\u05e9\u05dc\u05d5\u05dd \u05d6\u05d4\u05d5 \u05e2\u05de\u05d5\u05d3 \u05e9\u05dc \u05de\u05d9\u05dc\u05d9\u05dd \u05db\u05de\u05d5 \u05d1\u05de\u05db\u05ea\u05d1. "
def t(k, words=WORDS): return (words * (k // len(words) + 1))[:k].strip()
def p(s, text, l=0, done=0): return f'<p s="{s}" l="{l}" d="{done}"><r>{text}</r></p>'
B, D, N, C = "bullet", "dash", "number", "check"
plain = [p("title", "Plain words"), p("heading", "A heading")] + [p("body", t(k)) for k in (80, 400, 10, 700, 250, 0, 90, 400, 400, 60)] + [p("subheading", "Under it"), p("mono", t(200))]
lists = [p("title", "Lists")] + [p(B, t(30 + 40 * i), i % 4) for i in range(6)] + [p(D, t(70), i) for i in range(3)] + [p(N, t(20 + 60 * (i % 3)), (0, 0, 1, 1, 2, 0, 0, 3, 0, 0, 0, 0)[i]) for i in range(12)] + [p(C, t(90 if i % 2 else 25), i % 3, i % 2) for i in range(8)]
mixed = [p("title", "Mixed")] + sum(([p("body", t(150)), p(B, t(60)), p(B, ""), p("body", ""), p(C, t(220), 1, i % 2), p("body", t(40)), p(N, "one"), p(N, t(100)), p("heading", "Next")] for i in range(5)), []) + [p(C, "last")]
long = [p("title", "Long"), p("body", t(6000)), p("body", t(100)), p(B, t(3000)), p("body", t(300)), p(N, "end")]
pictures = [p("title", "Pictures"), p("body", t(100)), '<p s="body"><img src="one.png"/></p>', p(B, "before"), f'<p s="{B}"><img src="small.png"/><r>after a small one</r></p>', f'<p s="{C}" d="1"><img src="one.png"/><r>after a large one</r></p>', f'<p s="{N}"><r>in the middle </r><img src="one.png"/><r>of it</r></p>', p("body", t(300)), '<p s="body"><img src="one.png"/><img src="small.png"/></p>', p(N, "last")]
rtl = [p("title", HE), p("body", t(300, HE)), p(B, t(200, HE)), p(C, t(40, HE), 1, 1), p(N, t(90, HE)), p("body", "Both: " + HE + "and on. " + HE), p(D, "Both: " + HE + "and on."), p("body", t(120, HE)), p(N, HE)]
table = [p("title", "A table"), p("body", t(120)), '<p s="body"><table><tr><td>a</td><td>b</td></tr><tr><td>1</td><td>2</td></tr></table></p>', p(B, "under it"), p("body", t(200)), p(C, "last", 0, 1)]
empty = [p("title", "")]
for i, (name, x) in enumerate((("plain", plain), ("lists", lists), ("mixed", mixed), ("long", long), ("pictures", pictures), ("rtl", rtl), ("table", table), ("empty", empty)), 1):
    d.execute("insert into notes (id, folder, title, snippet, plain, body, picture, pinned, created, modified) values (?, 1, ?, '', ?, ?, NULL, 0, ?, ?)", (i, name, name, "<note>" + "".join(x) + "</note>", 1700000000 + i, 1700000000 + i))
    print(i, name)
for f in ("one.png", "small.png"): d.execute("insert into pictures values (5, ?)", (f,))
d.commit()
PY

scrolls=; for y in 5 11 18 40 47 101 233 230 260 400 390 640 900 1300 99999 99990 0; do scrolls="$scrolls;scroll $y"; done
steps() { case $1 in
	plain) echo "shot plain$scrolls;at 4 3;type now ;at 3 200;type here;back;back;return;type on;at 3 400;type the end;shot plain-typed;select 3 10 5 20;select 2 0 2 5;undo;undo;redo;shot plain-undone;at 8 1;scroll 170;type half" ;;
	lists) echo "shot lists$scrolls;at 2 10;type more words here;return;type new;return;return;at 14 0;return;back;shot lists-typed;tick 23;tick 24;tick 25;at 18 5;indent;indent;outdent;select 10 2 16 3;checklist;shot lists-ticks;undo;undo;redo;bulleted-list;scroll 133;at 20 4;type x" ;;
	mixed) echo "shot mixed$scrolls;at 1 100;type plain;at 2 10;type list;at 4 0;type into nothing;at 3 0;type now a word;shot mixed-typed;select 0 0 30 0;undo;at 47 4;type end;return;return;type off;shot mixed-end;scroll 77;at 5 3;type q" ;;
	long) echo "shot long$scrolls;at 1 3000;type middle;at 1 6000;type end;at 3 1500;type list;shot long-typed;scroll 1111;scroll 700;scroll 713;select 1 10 1 2000;undo;at 5 1;type z" ;;
	pictures) echo "shot pictures$scrolls;at 4 3;type a;at 5 1;type b;at 6 14;type c;return;type d;shot pictures-typed;select 2 0 3 3;undo;undo;scroll 90;tick 5" ;;
	rtl) echo "shot rtl$scrolls;at 1 50;type שלום;at 2 20;type מה;at 3 2;type x;tick 3;at 5 9;type ab;shot rtl-typed;select 1 3 4 4;undo;redo" ;;
	table) echo "shot table$scrolls;at 1 10;type words;at 3 3;type more;tick 5;shot table-typed;undo" ;;
	empty) echo "shot empty;type A title;return;type and words;checklist;type a tick;return;type b;return;return;bulleted-list;type c;shot empty-typed;undo;undo;undo;undo" ;;
esac; }
# one PROGRAM NOTE STEPS OUT: a start with that note
one() {
	cp -a "$W/keep" "$4.home"; library "$4.home"; mkdir -p "$4.pics" "$XDG_CONFIG_HOME/g4linux"      # (a copy for each start)
	# (columns of a given width: left alone, the list's grows once a note is saved and its row says a time, not a date)
	printf '[Notes]\nnote=%s\nwidth=960\nheight=640\nfolders-width=150\nlist-width=260\n' "$2" > "$XDG_CONFIG_HOME/g4linux/notes.ini"
	LD_PRELOAD="${PRELOAD:-}${PRELOAD:+ }$MODULE" GTK_MODULES="$MODULE" TY_STEPS=$3 TY_PICS="$4.pics" timeout "${LONGEST:-600}" ${RUN:-} "$1" > "$4" 2>> "$W/log" < /dev/null
}
words() { sed '/MARK/d; s/, asked .*//' "$1"; }
compare() { # what a note did, and with BEFORE the same by that program
	local r odd=; TY_ASKED=1 one "$PROGRAM" "$1" "$3" "$W/$2.now"; r=$?
	if [ "$(tail -1 "$W/$2.now")" != end ]; then no "$2: Notes ended early ($r): $(tail -1 "$W/$2.now")"; return; fi
	if [ $r = 0 ]; then ok "$2: $(grep -c picture "$W/$2.now") steps, each with its marks and the same as when all of it is drawn again"
	elif grep -q "MARK" "$W/$2.now"; then no "$2: $(grep -c MARK "$W/$2.now") marks missing or too many: $(grep -m2 MARK "$W/$2.now" | tr '\n' ';')"
	else odd="$(grep -c ANOTHER "$W/$2.now") of $(grep -c picture "$W/$2.now") steps look otherwise when all of it is drawn again"; fi
	[ -n "${BEFORE:-}" ] || { [ -z "$odd" ] || no "$2: $odd: $(grep -m2 ANOTHER "$W/$2.now" | tr '\n' ';')"; return; }
	one "$BEFORE" "$1" "$3" "$W/$2.before"
	# (GTK itself leaves a row of the line under a misspelt word behind at some sizes, and a line without a direction of its own as it was)
	if [ -z "$odd" ]; then :
	elif words "$W/$2.now" | grep ANOTHER | cmp -s - <(words "$W/$2.before" | grep ANOTHER); then ok "$2: $odd, and just so before: that's GTK's own"
	else no "$2: $odd, and not so before: $(grep -m2 ANOTHER "$W/$2.now" | tr '\n' ';')"; fi
	if words "$W/$2.now" | cmp -s - <(words "$W/$2.before"); then ok "...and the same pictures as before"
	else no "...and other pictures than before: $(words "$W/$2.now" | diff - <(words "$W/$2.before") | grep -c '^<') steps, the first: $(words "$W/$2.now" | diff - <(words "$W/$2.before") | sed -n 2p)"; fi
	for f in "$W/$2".now.pics/*.png; do [ -e "$f" ] && { cmp -s "$f" "$W/$2.before.pics/${f##*/}" || no "...${f##*/} isn't the same picture"; }; done
}
while read -r id name; do
	case " ${CASES:-$name} " in *" $name "*) ;; *) continue ;; esac
	compare "$id" "$name" "$(steps "$name")"
	if [ "$name" = plain ]; then
		n=$(grep -c "^letter" "$W/plain.now") m=$(grep "^letter" "$W/plain.now" | grep -vc "asked 0$")
		[ "$n" -gt 10 ] && [ "$m" = 0 ] && ok "...none of the $n letters asked where one stands" || no "...$m of $n letters asked where one stands"
	fi
	[ "${LARGE:-1}" = 0 ] || TY_DPI=160 compare "$id" "$name-large" "$(steps "$name")"
	for c in ${CHANCE:-1 2}; do compare "$id" "$name-by-chance-$c" "size $((800 + c * 37 % 400)) $((420 + c * 53 % 300));shot by-chance;chance $c ${TIMES:-60}"; done
done < "$W/cases"
echo "$pass passed, $fail failed"; [ -z "${KEEP:-}" ] || echo "kept: $W"; [ "$fail" = 0 ]
