#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Calendar: what's done at once after a search's last letter, or while what was found hides the day, is done to the event that's highlighted there or
# to none, never to the hidden one; what's deleted can be brought back; and nothing that's typed is lost (calendar-search-at-once.c). Homes, a screen
# and events of its own, no server. In the VM:
#   scripts/tests/calendar-search-at-once.sh [CASE...]       APPS=FOLDER: another source tree's apps, with calendar, dav, keychain and reminders in it
#   SANITIZE=1: with the address and undefined behaviour sanitizers
set -u
S=$(cd "$(dirname "$0")/../.." && pwd) W=$(mktemp -d /var/tmp/calendar-search.XXXXXX) || exit 1
X=
trap '[ -z "$X" ] || kill $X 2>/dev/null; wait 2>/dev/null; rm -rf "${W:?}"' EXIT
mkdir $W/a; cp -r "${APPS:-$S/apps}"/{calendar,dav,keychain,reminders} $W/a/ && rm -f $W/a/{calendar,reminders}/*.o $W/a/calendar/g4-calendar
F=; [ -z "${SANITIZE:-}" ] || F="-fsanitize=address,undefined -fno-omit-frame-pointer"
export ASAN_OPTIONS=detect_leaks=0
make -s -C $W/a/calendar -j2 CFLAGS="-O1 -g $F" LDFLAGS="$F" g4-calendar > $W/make 2>&1 || { tail -20 $W/make; exit 1; }
P="gtk+-3.0 libical libsoup-3.0 libxml-2.0 x11"; ! pkg-config --exists libsecret-1 || P="$P libsecret-1"
cc -std=gnu11 -O1 -g -Wall -Wextra $F -DHAVE_KEYCHAIN -I$W/a/calendar -I$W/a/keychain -I$W/a/reminders $(pkg-config --cflags $P) -o $W/test \
	$S/scripts/tests/calendar-search-at-once.c $(ls $W/a/calendar/*.o | grep -v '/\(main\|window\)\.o$') $(pkg-config --libs $P) -lm || exit 1
Xvfb -displayfd 3 -screen 0 1100x700x24 -nolisten tcp -noreset 3> $W/display > /dev/null 2>&1 & X=$!
for _ in $(seq 900); do [ -s $W/display ] && break; sleep .1; done
export DISPLAY=:$(cat $W/display) LC_ALL=C.UTF-8 TZ=UTC NO_AT_BRIDGE=1 GDK_BACKEND=x11 GTK_USE_PORTAL=0 DBUS_SESSION_BUS_ADDRESS=disabled:
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME WAYLAND_DISPLAY LANGUAGE
pass=0 fail=0 n=0
if [ $# = 0 ]; then
	while IFS= read -r c; do
		set -- "$@" "$c"
		# (those that begin with a search and PAUSE run twice: at once, and after a pause)
		! grep -A5 -F "CASE(\"$c\")" $S/scripts/tests/calendar-search-at-once.c | grep -q 'PAUSE;' || set -- "$@" "$c, after a pause"
	done < <(sed -n 's/^\tCASE("\(.*\)").*/\1/p' $S/scripts/tests/calendar-search-at-once.c)
fi
event() {       # UID TIME TITLE MORE
	printf "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//test//test//EN\r\nBEGIN:VEVENT\r\nUID:$1\r\nDTSTAMP:20261201T000000Z\r\nDTSTART:$(date -u +%Y%m%d)T$2Z\r\nDURATION:PT45M\r\nSUMMARY:$3\r\n${4:-}END:VEVENT\r\nEND:VCALENDAR\r\n" > $B/$1.ics
}
for c in "$@"; do
	n=$((n + 1)); H=$W/home$n B=$W/home$n/.local/share/g4linux/calendars/home; mkdir -p $B $H/run; chmod 700 $H/run; echo Home > $B/displayname
	event e1 070000 Alpha; event e2 080000 "Bravo wharf"; event e3 090000 Charlie; event e4 100000 "Delta wharf" "LOCATION:Pier 4\r\n"
	event e5 110000 "Foxtrot quay" "RRULE:FREQ=DAILY;COUNT=5\r\n"
	HOME=$H XDG_RUNTIME_DIR=$H/run timeout ${LIMIT:-60} $W/test $B "$c" > $W/out 2> $W/err; r=$?
	odd=$(grep -aE "runtime error|AddressSanitizer|CRITICAL" $W/err | head -2 | cut -c1-200)
	[ $r -le 1 ] || odd="ended with $r ${odd:+($odd)}"
	if [ $r = 0 ] && [ -z "$odd" ]; then pass=$((pass + 1)); echo "ok   $c"; else fail=$((fail + 1)); echo "FAIL $c"; cat $W/out; [ -z "$odd" ] || echo "     $odd"; fi
	rm -rf "${H:?}"
done
echo "Calendar, a search and what's done after it: $pass passed, $fail failed"
[ $fail = 0 ]
