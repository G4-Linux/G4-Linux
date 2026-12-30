#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Command-X, C, V and A, and the arrow keys and Delete with Command or Option, in GTK's text fields (libg4-appearance),
# by real key presses in the forge VM:
#   bin/forge run scripts/tests/command-keys.sh          (SAN=1: with the address and undefined-behaviour sanitizers)
# In a field, a text view, a selectable label and a password's field, with Control the same; Command with another
# letter types nothing; a program's own Command-C is still its own; Option's characters, dead keys and other layouts
# type as they did. Exits 1 if anything failed.
cd "$(dirname "$0")/../.." || exit 2
T=$(mktemp -d /var/tmp/command-keys.XXXXXX) || exit 2; P="$(pkg-config --cflags --libs gtk+-3.0)"; S=; PRE=; fails=0; X=; C=
[ -n "${SAN:-}" ] && { S="-fsanitize=address,undefined -fno-omit-frame-pointer"; export ASAN_OPTIONS=detect_leaks=0; PRE=$(gcc -print-file-name=libasan.so); }
cleanup() { exec 7>&-; [ -n "$C" ] && kill $C 2>/dev/null; [ -n "$X" ] && kill $X 2>/dev/null; rm -rf "${T:?}"; }
trap cleanup EXIT
gcc -O1 -g -Wall -Wextra $S -fPIC -shared -o $T/libg4-appearance.so apps/settings/appearance-module.c $P && gcc -O1 -g -Wall $S -o $T/fields scripts/tests/command-keys.c $P || exit 2
# (a screen number Xvfb picks itself; a runtime folder of its own and no session bus: without them a program can find the
# shared one, and with it somebody else's window. -r: keys don't repeat. xdotool lets go of Control before the letter, and on a busy
# machine that can take so long that the bare letter would be typed again and again)
Xvfb -displayfd 3 -screen 0 800x600x24 -nolisten tcp -noreset -r 3> $T/display > /dev/null 2>&1 & X=$!
for i in $(seq 100); do [ -s $T/display ] && break; sleep .2; done; n=$(cat $T/display); [ -n "$n" ] || { echo "Xvfb didn't start"; exit 2; }
mkdir -m 700 $T/runtime || exit 2
export DISPLAY=:$n HOME=$T XDG_CONFIG_HOME=$T XDG_CACHE_HOME=$T XDG_RUNTIME_DIR=$T/runtime DBUS_SESSION_BUS_ADDRESS=disabled:
export NO_AT_BRIDGE=1 GTK_MODULES=$T/libg4-appearance.so
mkfifo $T/in; LD_PRELOAD=$PRE $T/fields < $T/in > $T/out 2> $T/err & C=$!; exec 7> $T/in
for i in $(seq 100); do grep -q ready $T/out && break; sleep .1; done; grep -q ready $T/out || { echo "the fields didn't start"; cat $T/err; exit 2; }
sleep 1; xdotool windowfocus --sync $(xdotool search --name '^cmdkeys$' | tail -1); sleep .5
c() { echo "$*" >&7; sleep .15; }
key() { local k; for k in "$@"; do xdotool key --clearmodifiers $k; sleep .25; done; }
codes() { local x; for x in "$@"; do case $x in *+*) xdotool keydown ${x%+*} key ${x#*+} keyup ${x%+*} ;; *) xdotool key $x ;; esac; sleep .15; done; }
is() { local n=$1 f=$2 w=$3 g i; for i in $(seq 30); do c say $f; g=$(tail -1 $T/out); [ "$g" = "$w" ] && break; done; [ "$g" = "$w" ] && echo "ok   $n" || { echo "FAIL $n: wanted [$w] got [$g]"; fails=$((fails+1)); }; }
for m in super ctrl; do
	for f in entry view; do
		c clip none; c set $f words; c focus $f; key $m+a $m+c; is "$f: $m-A, $m-C copies" $f "words|words|0"
		key $m+x; is "$f: $m-X cuts" $f "|words|0"; key $m+v $m+v; is "$f: $m-V, twice" $f "wordswords|words|0"
	done
	c clip none; c focus entry; c focus label; key $m+c; is "label: the keyboard comes to it, and nothing is selected" label "a label's words|none|0"
	c clip none; c focus label; key $m+a $m+c; is "label: $m-A, $m-C copies" label "a label's words|a label's words|0"
	c clip none; c set password secret; c focus password; key $m+a $m+c; is "password: $m-C copies nothing" password "secret|none|0"
	key $m+x; is "password: $m-X cuts nothing" password "secret|none|0"; c clip pasted; key $m+a $m+v; is "password: $m-V pastes" password "pasted|pasted|0"
done
for f in entry view; do
	c clip none; c set $f words; c focus $f; [ $f = view ] && key ctrl+End; key super+b super+shift+k super+Tab; is "$f: Command with another key types nothing" $f "words|none|0"
	key b; is "$f: the letter alone does" $f "wordsb|none|0"
	c set $f .; c focus $f; [ $f = view ] && key ctrl+End; setxkbmap us -variant mac; codes 108+26 26 108+42; is "$f: Option-e then e, Option-g" $f ".é©|none|0"
	setxkbmap us -variant intl; codes 48 26; is "$f: a dead accent, then e" $f ".é©é|none|0"; setxkbmap de; codes 29 47; is "$f: German" $f ".é©ézö|none|0"; setxkbmap us
done
# the arrow keys: where the cursor is, by a letter typed there; what's selected, by copying it
for f in entry view; do
	at() { c clip none; c set $f "$2"; c focus $f; [ $f = view ] && key ctrl+End; key $3; is "$f: $1" $f "$4"; }
	at "Command-Left, the line's start" "one two three" "super+Left x" "xone two three|none|0"
	at "Command-Right, its end" "one two three" "super+Left x super+Right y" "xone two threey|none|0"
	at "Command-Up, Command-Down" "one two three" "super+Up x super+Down y" "xone two threey|none|0"
	at "Option-Left, a word" "one two three" "alt+Left x alt+Left alt+Left y" "one ytwo xthree|none|0"
	at "Option-Right, a word" "one two three" "super+Left alt+Right x" "onex two three|none|0"
	at "Shift-Command-Left selects" "one two three" "shift+super+Left super+c" "one two three|one two three|0"
	at "Shift-Option-Left selects a word" "one two three" "shift+alt+Left super+x" "one two |three|0"
	at "Command-Delete, to the start" "one two three" "alt+Left super+BackSpace" "three|none|0"
	at "Command-Delete, what's selected" "one two three" "shift+alt+Left super+BackSpace" "one two |none|0"
	at "Option-Delete, the word before" "one two three" "alt+BackSpace" "one two |none|0"
	at "Option and forward delete, the word after" "one two three" "super+Left alt+Delete" " two three|none|0"
done
at "Command-Left, in the second of three lines" "one/two/three" "Up super+Left x super+Right y" "one/xtwoy/three|none|0"
at "Command-Up and Down, over the lines" "one/two/three" "Up super+Up x super+Down y" "xone/two/threey|none|0"
at "Shift-Command-Up selects all that's before" "one/two/three" "Up super+Left shift+super+Up BackSpace" "two/three|none|0"
at "Command-Delete, only this line's" "one/two/three" "Up super+Right super+BackSpace" "one//three|none|0"
at "Command-Delete on an empty line takes that line alone" "one//three" "Up super+BackSpace" "one/three|none|0"
at "Command-Delete at a line's start joins it to the one before" "one/two" "super+Left super+BackSpace" "onetwo|none|0"
# (how many letters fit in a line is the font's: the x has to be in the middle, neither at the paragraph's start nor at its end)
c set view "$(printf 'w%.0s' $(seq 60))"; c focus view; key ctrl+End super+Left x; g=
for i in $(seq 30); do c say view; g=$(tail -1 $T/out); [[ $g = *x* ]] && break; done
[[ ${g%%|*} =~ ^w+xw+$ ]] && echo "ok   view: Command-Left in a long line goes to the start of the line that's seen" || { echo "FAIL view: Command-Left in a long line: [$g]"; fails=$((fails+1)); }
c clip none; c focus label; key super+Left shift+super+Right super+c; is "label: Shift-Command-Right selects" label "a label's words|a label's words|0"
c clip none; c set password secret; c focus password; key super+Left x super+Right y super+a super+v; is "password: to its ends" password "none|none|0"
c clip none; c set own words; c focus own; key ctrl+a super+c; is "a program with its own Command-C keeps it" own "words|none|1"
key Caps_Lock; c set entry words; c focus entry; key super+a super+c; is "with Caps Lock" entry "words|words|1"; key Caps_Lock
grep -E 'CRITICAL|WARNING|Sanitizer|runtime error' $T/err | head -5 | grep . && fails=$((fails+1))
echo "$fails failed"; [ $fails = 0 ]
