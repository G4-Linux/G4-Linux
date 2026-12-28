#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Copied in Notes, pasted in Text: titles, bold words and lists with their levels come along; words out of one item are only
# words; from one document of Text to another nothing is lost, in the middle of a paragraph too.
#   scripts/tests/notes-to-text.sh        in the forge VM (gcc, GTK 3, GtkSourceView, SQLite, Xvfb, xdotool, xclip, python3); needs no root
set -u
here=$(cd "$(dirname "$0")" && pwd); S=$(cd "$here/../.." && pwd)
W=$(mktemp -d "${TMPDIR:-/var/tmp}/notes-to-text.XXXXXX"); mkdir -p "$W/run" "$W/home"; chmod 700 "$W/run"
pass=0 fail=0 XV= P=
trap 'for p in $P $XV; do kill "$p" 2>/dev/null; done; rm -rf "${W:?}"' EXIT
is() { if [ "$2" = "$3" ]; then pass=$((pass + 1)); echo "ok    $1"; else fail=$((fail + 1)); printf 'FAIL  %s:\n%s\n   and not\n%s\n' "$1" "$2" "$3"; fi; }
export LANG=C.UTF-8 LC_ALL=C.UTF-8 DBUS_SESSION_BUS_ADDRESS=disabled: XDG_RUNTIME_DIR=$W/run NO_AT_BRIDGE=1 GSETTINGS_BACKEND=memory
export HOME=$W/home XDG_DATA_HOME=$W/home/share XDG_CONFIG_HOME=$W/home/config XDG_CACHE_HOME=$W/home/cache GDK_BACKEND=x11
export G4_TEXT_NO_UNIQUE=1 G4_NOTES_NO_UNIQUE=1 G4_NO_LINGER=1
for a in notes text; do cp -R "$S/apps/$a" "$W/$a"; make -s -B -C "$W/$a" CFLAGS="-O1 -g ${CFLAGS_EXTRA:-}" LDFLAGS="${CFLAGS_EXTRA:-}" g4-$a || exit 1; done
exec 8> "$W/display"; Xvfb -displayfd 8 -screen 0 1024x768x24 -nolisten tcp > "$W/xvfb.log" 2>&1 < /dev/null & XV=$!
for i in $(seq 100); do [ -s "$W/display" ] && break; sleep .1; done; DISPLAY=:$(cat "$W/display"); export DISPLAY
# Each paragraph of a file: its level by the indent, its size if it isn't 12, then its text, a tab as |, bold words in <>
list() { python3 -I - "$1" <<'P'
import re, sys
t = open(sys.argv[1], encoding="latin-1").read(); t = t[t.find("\\pard"):].replace("\\\n", "\\par ")
li, b, fs, stack, line = 0, False, 24, [], []
def end():
    global line
    if line:
        out = ""; was = False
        for c, bold, size in line: out += ("<" if bold else ">") * (bold != was) + c; was = bold
        size = [z for c, k, z in line if c not in "•|"][:1] or [24]
        print("%d %s%s" % (round(li / 720), "" if size[0] == 24 else "%g " % (size[0] / 2), out + ">" * was))
    line = []
for m in re.finditer(r"\\([a-z]+)(-?\d+)? ?|\\'([0-9a-f]{2})|([{}])|([^\\{}])", t):
    w, n, x, g, c = m.groups()
    if w == "pard": li = 0
    elif w == "par": end()
    elif w == "li": li = int(n)
    elif w == "fs": fs = int(n)
    elif w == "b": b = n != "0"
    elif g == "{": stack.append((b, fs))
    elif g == "}" and stack: b, fs = stack.pop()
    c = "|" if w == "tab" or c == "\t" else "•" if w == "bullet" else chr(int(n) & 0xffff) if w == "u" else bytes([int(x, 16)]).decode("cp1252") if x else c
    if c and c != "\n": line.append((c, b, fs))
end()
P
}
start() { # PROGRAM ARGS...: its window's number in $w
	"$@" > "$W/log.$RANDOM" 2>&1 < /dev/null & p=$!; P="$P $p"; w=
	for i in $(seq 100); do w=$(xdotool search --all --onlyvisible --pid $p --name . 2>/dev/null | tail -1); [ -n "$w" ] && break; sleep .1; done; sleep 1.2
}
keys() { xdotool windowfocus "$1"; sleep .3; shift; for k in "$@"; do case $k in @*) xdotool key --delay 30 "${k#@}" ;; *) xdotool type --delay 15 "$k" ;; esac; sleep .15; done; }
new() { printf '{\\rtf1\\ansi \\pard %s}' "$2" > "$W/$1.rtf"; start "$W/text/g4-text" "$W/$1.rtf"; }
# (the first key is only to see that the window has the keyboard)
paste() { keys "$w" "$@" @ctrl+v; sleep .5; keys "$w" @ctrl+s; sleep .5; kill $p 2>/dev/null; wait $p 2>/dev/null; }
copied() { timeout 3 xclip -o -selection clipboard -t text/rtf > "$W/$1.rtf"; }
rtf='{\rtf1\ansi {\fonttbl\f0\fnil Helvetica;}\f0\fs24 '

start env G4_NOTES_TEST="new,type=Trip\\nBread\\nwhite\\nrye\\nMilk\\nBye ,wait,wait" "$W/notes/g4-notes"; N=$w; sleep 2.6
keys "$N" @Home @ctrl+b x @ctrl+b @ctrl+Home @Down @shift+Down @shift+Down @shift+Down @shift+Down @ctrl+shift+7 @ctrl+Home @Down @Down @Home @shift+Down @shift+Down @Tab
keys "$N" @ctrl+a @ctrl+c; sleep .3; copied note; want=$(printf '0 24 <Trip>\n1 •|Bread\n2 •|white\n2 •|rye\n1 •|Milk\n0 <x>Bye ')
is "Notes gives its title, its list with the levels and the bold words" "$(list "$W/note.rtf")" "$want"
new a ""; paste @ctrl+End
is "...and Text has them, saved" "$(list "$W/a.rtf")" "$want"
keys "$N" @ctrl+Home @Down @Home @shift+End @ctrl+c; sleep .3; copied item
is "the words of one item are only the words" "$(list "$W/item.rtf")" "0 Bread"

# from here on what's pasted is known: it needs no Notes
printf '%s' "$rtf"'\pard\li720\fi-360 \bullet\tab One\par \pard\li1440\fi-360 \bullet\tab Two\par}' | xclip -i -selection clipboard -t text/rtf
new b "\\qr Left right\\par"; paste @ctrl+Home @ctrl+Right
grep -c '\\qr' "$W/b.rtf" > "$W/n"
is "a list pasted inside a paragraph: both ends stay that paragraph's, the second item is a list's" "$(list "$W/b.rtf" | sed 's/ *$//') $(cat "$W/n")" "$(printf '0 Left•|One\n2 •|Two\n0  right') 2"
printf '%s' "$rtf"'\pard\li720\fi-360 plain {\b bold}}' | xclip -i -selection clipboard -t text/rtf
new c "\\li1440\\fi-360 \\bullet\\tab An item\\par"; paste @ctrl+Home @ctrl+Right @ctrl+Right @ctrl+Right
is "words pasted into an item keep their looks and take on its level" "$(list "$W/c.rtf")" "2 •|An itemplain <bold>"

# Text to Text: two windows of their own; part of the first
printf '%s' "$rtf"'\pard\qc\fs48\b Head\par \pard\li720\fi-360\fs24\b0 1.\tab One\par 2.\tab {\i Two}\par \pard End\par}' > "$W/d.rtf"; start "$W/text/g4-text" "$W/d.rtf"
keys "$w" @ctrl+End @Up @Home @ctrl+shift+Home @ctrl+c; sleep .3; copied part; new e ""; paste @ctrl+End
is "one document's piece in another: sizes, bold, the list" "$(list "$W/e.rtf")" "$(printf '0 24 <Head>\n1 1.|One\n1 2.|Two')"
is "...and it's centred, and italic" "$(grep -o '\\qc' "$W/e.rtf") $(grep -o '\\i ' "$W/e.rtf")" '\qc \i '
if grep -haE "CRITICAL|Sanitizer|WARNING" "$W"/log.*; then is "nothing went wrong inside" no yes; fi
echo "$pass right, $fail wrong"; [ $fail = 0 ]
