#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Command and a click add to what's chosen in GTK's lists (libg4-appearance), by real clicks in the forge VM:
#   bin/forge run scripts/tests/command-click.sh          (BARE=1: without the module, to see it fail)
cd "$(dirname "$0")/../.." || exit 2
T=$(mktemp -d /var/tmp/command-click.XXXXXX) || exit 2; P="$(pkg-config --cflags --libs gtk+-3.0)"; X=; C=; fails=0
cleanup() { [ -n "$C" ] && kill $C 2>/dev/null; [ -n "$X" ] && kill $X 2>/dev/null; rm -rf "${T:?}"; }
trap cleanup EXIT
gcc -O1 -g -Wall -Wextra -fPIC -shared -o $T/libg4-appearance.so apps/settings/appearance-module.c $P && gcc -O1 -g -Wall -Wextra -o $T/lists scripts/tests/command-click.c $P || exit 2
for n in $(seq 280 299); do [ -e /tmp/.X11-unix/X$n ] || [ -e /tmp/.X$n-lock ] || break; done
Xvfb :$n -screen 0 800x600x24 -nolisten tcp -noreset > /dev/null 2>&1 & X=$!
export DISPLAY=:$n HOME=$T XDG_CONFIG_HOME=$T XDG_CACHE_HOME=$T NO_AT_BRIDGE=1; unset DBUS_SESSION_BUS_ADDRESS GTK_MODULES
[ -n "${BARE:-}" ] || export GTK_MODULES=$T/libg4-appearance.so
for i in $(seq 50); do [ -e /tmp/.X11-unix/X$n ] && break; sleep .2; done
$T/lists > $T/out 2> $T/err & C=$!
for i in $(seq 100); do grep -q ready $T/out && break; sleep .1; done; sleep 1
is() { local n=$1 want=$2 got i; for i in $(seq 30); do got=$(tail -1 $T/out); [[ "$got" = *"$want"* ]] && break; sleep .1; done
	[[ "$got" = *"$want"* ]] && echo "ok   $n" || { echo "FAIL $n: wanted [$want] got [$got]"; fails=$((fails+1)); }; }
click() { xdotool mousemove $1 $2; sleep .1; [ -z "${3:-}" ] || xdotool keydown $3; xdotool click ${4:-1}; [ -z "${3:-}" ] || xdotool keyup $3; sleep .6; }
click 100 20; is "a click chooses one" "table 0 |"
click 100 100 super; is "Command-click adds" "table 0,2 |"
click 100 20 super; is "... and takes away" "table 2 |"
click 100 140; is "a click alone starts again" "table 3 |"
click 220 20; is "icons: a click" "icons 0 |"; click 220 58 super; is "icons: Command-click adds" "icons 0,1 |"
click 500 20; is "rows: a click" "rows 0 |"; click 500 60 super; is "rows: Command-click adds" "rows 0,1 |"
click 100 20 super 3; is "Command and the right button: only the right button" "table 0 | icons 0,1 | rows 0,1 | menus 1"
[ -s $T/err ] && { grep -v portal $T/err | head -5; grep -q CRITICAL $T/err && fails=$((fails+1)); }
[ $fails = 0 ] && echo "all passed" || echo "$fails failed"; exit $((fails > 0))
