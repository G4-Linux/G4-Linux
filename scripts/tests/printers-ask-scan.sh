#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# System Settings asks before it deletes a printer. The printers are looked at again every few seconds, also while the question is up: what's
# deleted is the printer asked about, or none if it has gone (printers-ask-scan.c). No CUPS is asked and nothing is run as root. A screen and a
# home of its own. In the VM:
#   scripts/tests/printers-ask-scan.sh [CASE...]       APPS=FOLDER: another source tree's apps, with settings in it
#   SANITIZE=1: with the address and undefined behaviour sanitizers;  G4_BUILDROOT: the build root (CUPS's headers)
set -u
S=$(cd "$(dirname "$0")/../.." && pwd) W=$(mktemp -d /var/tmp/printers-ask.XXXXXX) || exit 1
X=
trap '[ -z "$X" ] || kill $X 2>/dev/null; wait 2>/dev/null; rm -rf "${W:?}"' EXIT
F=; [ -z "${SANITIZE:-}" ] || F="-fsanitize=address,undefined -fno-omit-frame-pointer"
export ASAN_OPTIONS=detect_leaks=0
A=$(cd "${APPS:-$S/apps}/settings" && pwd) || exit 1
I=${G4_BUILDROOT:-$HOME/work/buildroot-ppc}/usr/include
[ -e "$I/cups/cups.h" ] || { echo "no CUPS headers in $I"; exit 1; }
mkdir $W/inc && cp -R "$I/cups" $W/inc/
P="gtk+-3.0 gmodule-2.0 gio-unix-2.0 x11 xrandr"
cc -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-function -Wno-deprecated-declarations $F -I"$A" -I"$A/../../shell" -I$W/inc $(pkg-config --cflags $P) -rdynamic \
	-o $W/test $S/scripts/tests/printers-ask-scan.c "$A/util.c" "$A/ui.c" $(pkg-config --libs $P) -l:libcups.so.2 -lm || exit 1
Xvfb -displayfd 5 -screen 0 1100x700x24 -nolisten tcp -noreset 5> $W/display > /dev/null 2>&1 & X=$!
for _ in $(seq 900); do [ -s $W/display ] && break; sleep .1; done
export DISPLAY=:$(cat $W/display) GDK_BACKEND=x11 NO_AT_BRIDGE=1 LC_ALL=C.UTF-8 TZ=Pacific/Auckland GTK_USE_PORTAL=0 CUPS_SERVER=$W/no-server
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME WAYLAND_DISPLAY DBUS_SESSION_BUS_ADDRESS LANGUAGE
pass=0 fail=0 n=0
[ $# -gt 0 ] || { mapfile -t all < <(sed -n 's/^\tCASE("\(.*\)").*/\1/p' $S/scripts/tests/printers-ask-scan.c); set -- "${all[@]}"; }
for c in "$@"; do
	n=$((n + 1)); H=$W/home$n; mkdir -p -m 700 $H/run
	HOME=$H XDG_RUNTIME_DIR=$H/run timeout -k 3 ${LIMIT:-60} dbus-run-session -- $W/test "$c" > $W/out 2> $W/err; r=$?
	odd=$(grep -aE "runtime error|AddressSanitizer|CRITICAL" $W/err | head -2 | cut -c1-200)
	[ $r -le 1 ] || odd="ended with $r ${odd:+($odd)}"
	if [ $r = 0 ] && [ -z "$odd" ]; then pass=$((pass + 1)); echo "ok   $c"; else fail=$((fail + 1)); echo "FAIL $c"; cat $W/out; [ -z "$odd" ] || echo "     $odd"; fi
	rm -rf "${H:?}"
done
echo "Printers, asked while they're looked at again: $pass passed, $fail failed"
[ $fail = 0 ]
