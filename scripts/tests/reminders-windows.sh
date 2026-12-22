#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Reminders itself with nobody at it: reminders-windows.c gives its commands and answers its sheets while its files change, and looks at what's
# kept. Each scenario has a home, a bus and a network of its own, on a screen of the test's. In the build VM:
#   scripts/tests/reminders-windows.sh [SCENARIO...]
set -u
S=$(cd "$(dirname "$0")/../.." && pwd) W=$(mktemp -d /var/tmp/reminders-windows.XXXXXX) X= bad=0
trap '[ -n "$X" ] && kill $X 2>/dev/null; rm -rf "${W:?}"' EXIT
P="gtk+-3.0 libical x11"
cc -std=gnu11 -Wall -Wextra ${SAN--O1 -g -fsanitize=address -fno-omit-frame-pointer} -I$S/apps/reminders $(pkg-config --cflags $P) -o $W/reminders-windows \
	$S/scripts/tests/reminders-windows.c $S/apps/reminders/store.c $S/apps/reminders/alerts.c $(pkg-config --libs $P) -lm || exit 1
Xvfb -displayfd 5 -screen 0 1024x768x24 -nolisten tcp 5> $W/display > /dev/null 2>&1 & X=$!
for _ in $(seq 100); do [ -s $W/display ] && break; sleep .1; done
export DISPLAY=:$(cat $W/display) GDK_BACKEND=x11 G_DEBUG=${CRIT-fatal-criticals} NO_AT_BRIDGE=1 LC_ALL=C.UTF-8 TZ=Pacific/Auckland ASAN_OPTIONS=detect_leaks=0
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME DBUS_SESSION_BUS_ADDRESS WAYLAND_DISPLAY LANGUAGE
for s in ${@:-$($W/reminders-windows)}; do
	H=$W/home-$s; mkdir -p -m 700 $H/run
	HOME=$H XDG_RUNTIME_DIR=$H/run timeout -k 3 90 unshare -Urnpf --kill-child --mount-proc bash -c 'ip link set lo up; dbus-run-session -- $0 $1' $W/reminders-windows $s 2> $H/err; r=$?
	[ $r = 0 ] && continue
	echo "  FAIL $s: exit $r"; bad=1
	grep -m3 -A6 'ERROR: AddressSanitizer\|CRITICAL' $H/err | cut -c1-150
done
[ $bad = 0 ] && echo "reminders-windows: all passed" || echo "reminders-windows: FAILED"; exit $bad
