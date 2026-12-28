#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Text's lists have levels: Tab at the start of an item puts it a level in, Shift-Tab a level out, Return on an empty one a level
# out and at last ends the list; the numbers follow each other; a tab inside an item is a tab; saved and opened again they're the same.
#   scripts/tests/text-lists.sh        in the forge VM (gcc, GTK 3, GtkSourceView, Xvfb, xdotool, python3); needs no root
set -u
here=$(cd "$(dirname "$0")" && pwd); S=$(cd "$here/../.." && pwd)
W=$(mktemp -d "${TMPDIR:-/var/tmp}/text-lists.XXXXXX"); mkdir -p "$W/run" "$W/src" "$W/home"; chmod 700 "$W/run"
pass=0 fail=0 XV= P=
trap 'for p in $P $XV; do kill "$p" 2>/dev/null; done; rm -rf "${W:?}"' EXIT
is() { if [ "$2" = "$3" ]; then pass=$((pass + 1)); echo "ok    $1"; else fail=$((fail + 1)); printf 'FAIL  %s:\n%s\n   and not\n%s\n' "$1" "$2" "$3"; fi; }
export LANG=C.UTF-8 LC_ALL=C.UTF-8 DBUS_SESSION_BUS_ADDRESS=disabled: XDG_RUNTIME_DIR=$W/run NO_AT_BRIDGE=1 GSETTINGS_BACKEND=memory
export HOME=$W/home XDG_DATA_HOME=$W/home/share XDG_CONFIG_HOME=$W/home/config XDG_CACHE_HOME=$W/home/cache GDK_BACKEND=x11 G4_TEXT_NO_UNIQUE=1 G4_NO_LINGER=1
cp -R "$S"/apps/text/. "$W/src/"; rm -f "$W/src/g4-text"
make -s -C "$W/src" CFLAGS="-O1 -g ${CFLAGS_EXTRA:-}" LDFLAGS="${CFLAGS_EXTRA:-}" g4-text || exit 1
exec 8> "$W/display"; Xvfb -displayfd 8 -screen 0 1024x768x24 -nolisten tcp > "$W/xvfb.log" 2>&1 < /dev/null & XV=$!
for i in $(seq 100); do [ -s "$W/display" ] && break; sleep .1; done; DISPLAY=:$(cat "$W/display"); export DISPLAY
# Each paragraph of the file: its level by the indent, then its text, a tab as >
list() { python3 -I - "$1" <<'P'
import re, sys
t = open(sys.argv[1], encoding="latin-1").read(); t = t[t.find("\\pard"):] if "\\pard" in t else t
li = 0
for p in re.split(r"\\par(?![a-z])|\\\n", t)[:-1]:
    m = re.findall(r"\\li(-?\d+)", p); li = int(m[-1]) if m else 0 if "\\pard" in p else li
    p = re.sub(r"\\tab ?|\t", ">", p); p = re.sub(r"\\u8226 ?|\\bullet ?|\\'95", "*", p); p = re.sub(r"\\[a-z]+-?\d* ?|[{}\n]", "", p)
    print("%d %s" % (round(li / 720), p.strip()))
P
}
type_in() { # FILE, then words: @key presses it, anything else is typed
	local f=$1 w; shift; G4_TEXT_TEST= "$W/src/g4-text" "$f" > "$W/log" 2>&1 < /dev/null & local p=$!; P="$P $p"
	for i in $(seq 100); do w=$(xdotool search --onlyvisible --pid $p --name . 2>/dev/null | tail -1); [ -n "$w" ] && break; sleep .1; done
	sleep 1.2; xdotool windowfocus "$w"; sleep .3
	for w in "$@"; do case $w in @*) xdotool key --delay 30 "${w#@}" ;; *) xdotool type --delay 15 "$w" ;; esac; sleep .12; done
	xdotool key ctrl+s; sleep .8; xdotool key ctrl+q; for i in $(seq 40); do kill -0 $p 2>/dev/null || break; sleep .1; done; kill $p 2>/dev/null; wait $p 2>/dev/null
	grep -aE "CRITICAL|Sanitizer|WARNING" "$W/log" | head -3
}
head='{\rtf1\ansi '; item='\pard\li720\fi-360 '
printf '%s%s\\bullet\\tab Bread\\par}' "$head" "$item" > "$W/b.rtf"; printf '%s%s1.\\tab One\\par}' "$head" "$item" > "$W/n.rtf"
type_in "$W/b.rtf" @End @Return @Tab "white" @Return "rye" @Tab "bag" @Return @Return "Milk" @Return @Return "Bye"
is "Tab puts an item a level in, and Return comes out again, level by level" "$(list "$W/b.rtf" | sed '/^0 $/d')" "$(printf '1 *>Bread\n2 *>white\n2 *>rye>bag\n1 *>Milk\n0 Bye')"
type_in "$W/n.rtf" @End @Return "Two" @Return "Three" @Return "Four" @Up @Up @Home @Right @Right @Tab
is "a numbered item a level in: it starts at 1, and those after it follow on" "$(list "$W/n.rtf" | sed '/^0 $/d')" "$(printf '1 1.>One\n2 1.>Two\n1 2.>Three\n1 3.>Four')"
printf '%s%s\\bullet\\tab Bread\\tab\\par}' "$head" "$item" > "$W/t.rtf"; type_in "$W/t.rtf" @End @Return @Return "Bye"
is "a tab left at an item's end doesn't keep the list from ending" "$(list "$W/t.rtf" | sed '/^0 $/d')" "$(printf '1 *>Bread\n0 Bye')"
cp "$W/n.rtf" "$W/n2.rtf"; type_in "$W/n2.rtf" @Down @End @shift+Tab
is "opened again its levels are there, and Shift-Tab takes the item out from its end" "$(list "$W/n2.rtf" | sed '/^0 $/d')" "$(printf '1 1.>One\n1 2.>Two\n1 3.>Three\n1 4.>Four')"
cp "$W/n2.rtf" "$W/n3.rtf"; type_in "$W/n3.rtf" @Down @Home @shift+Down @shift+End @Tab
is "two items at once, a level in" "$(list "$W/n3.rtf" | sed '/^0 $/d')" "$(printf '1 1.>One\n2 1.>Two\n2 2.>Three\n1 2.>Four')"
type_in "$W/n3.rtf" @Down @Home @shift+Down @shift+End @shift+Tab
is "and out again: as before" "$(list "$W/n3.rtf" | sed '/^0 $/d')" "$(printf '1 1.>One\n1 2.>Two\n1 3.>Three\n1 4.>Four')"
echo "$pass right, $fail wrong"; [ $fail = 0 ]
