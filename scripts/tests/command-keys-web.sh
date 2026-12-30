#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Command and Option with the arrow keys and Delete, in what's written on a web page: the engine asks a text view's
# bindings, which are libg4-appearance's (apps/settings/appearance-module.c). By real key presses in the forge VM, with
# its own WebKitGTK:   bin/forge run scripts/tests/command-keys-web.sh          Exits 1 if anything failed.
cd "$(dirname "$0")/../.." || exit 2
T=$(mktemp -d /var/tmp/command-keys-web.XXXXXX) || exit 2; X=; C=; fails=0
cleanup() { [ -n "$C" ] && kill $C 2>/dev/null; sleep .5; [ -n "$X" ] && kill $X 2>/dev/null; rm -rf "${T:?}"; }
trap cleanup EXIT
gcc -O1 -g -Wall -Wextra -fPIC -shared -o $T/libg4-appearance.so apps/settings/appearance-module.c $(pkg-config --cflags --libs gtk+-3.0) &&
	gcc -O1 -g -Wall -o $T/page scripts/tests/command-keys-web.c $(pkg-config --cflags --libs webkit2gtk-4.1) || exit 2
Xvfb -displayfd 3 -screen 0 800x600x24 -nolisten tcp -noreset -r 3> $T/display > /dev/null 2>&1 & X=$!
for i in $(seq 100); do [ -s $T/display ] && break; sleep .2; done; n=$(cat $T/display); [ -n "$n" ] || { echo "Xvfb didn't start"; exit 2; }
mkdir -m 700 $T/runtime || exit 2
export DISPLAY=:$n HOME=$T XDG_CONFIG_HOME=$T XDG_CACHE_HOME=$T XDG_RUNTIME_DIR=$T/runtime DBUS_SESSION_BUS_ADDRESS=disabled:
export NO_AT_BRIDGE=1 GTK_MODULES=$T/libg4-appearance.so WEBKIT_DISABLE_COMPOSITING_MODE=1 LIBGL_ALWAYS_SOFTWARE=1
$T/page > $T/out 2> $T/err & C=$!
for i in $(seq 300); do grep -q '^\[one' $T/out && break; sleep .1; done; grep -q '^\[one' $T/out || { echo "the page didn't start"; tail -5 $T/err; exit 2; }
xdotool windowfocus --sync $(xdotool search --name '^cmdkeysweb$' | tail -1); sleep 1
is() { local g i; for i in $(seq 50); do g=$(tail -1 $T/out); [ "$g" = "$2" ] && break; sleep .1; done; [ "$g" = "$2" ] && echo "ok   $1" || { echo "FAIL $1: wanted $2 got $g"; fails=$((fails+1)); }; }
key() { local k; for k in "$@"; do xdotool key --clearmodifiers $k; sleep .2; done; }
key super+Down; is "Command-Down: the end of the text" "[one two/three four/five] 23-23"
key super+Up; is "Command-Up: its start" "[one two/three four/five] 0-0"
key Down super+Right; is "Command-Right: the line's end" "[one two/three four/five] 18-18"
key super+Left; is "Command-Left: its start" "[one two/three four/five] 8-8"
key shift+super+Right; is "Shift-Command-Right selects to the end" "[one two/three four/five] 8-18"
key super+Right alt+Left; is "Option-Left: a word back" "[one two/three four/five] 14-14"
key shift+alt+Right; is "Shift-Option-Right selects a word" "[one two/three four/five] 14-18"
key super+Left alt+Right super+BackSpace; is "Command-Delete: to the line's start" "[one two/ four/five] 8-8"
key super+Down alt+BackSpace; is "Option-Delete: the word before" "[one two/ four/] 14-14"
echo "$fails failed"; [ $fails = 0 ]
