#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Repeat rules (rrule.h, in Calendar, Reminders and Today): the right times for thousands of made-up rules, and none that takes long, also
# one that never comes true: every second, minute, hour, day, month or year on a 30 February. Then, with a Calendar to try it on, that
# neither its list nor its helper stops at an event with such a rule. A home and a session bus of its own. In the VM:
#   make -C apps/calendar && scripts/tests/repeat-rules.sh [apps/calendar/g4-calendar]
set -u
CAL=${1:+$(realpath "$1")} tests=$(dirname "$(realpath "$0")")
SRC=${2:-$(dirname "$(dirname "$tests")")/apps}
W=$(mktemp -d /var/tmp/repeat-rules.XXXXXX) || exit 1
pass=0 fail=0
trap '[ "${all_passed:-}" ] && rm -rf "${W:?}" || echo "left in $W"' EXIT
ok() { if eval "$2"; then pass=$((pass + 1)); else echo "FAIL $1"; fail=$((fail + 1)); fi; }
for f in calendar/rrule.h today/rrule.h; do ok "$f is the same as Reminders'" 'cmp $SRC/reminders/rrule.h $SRC/$f'; done
ok "repeat.h is the same in Reminders and Today" 'cmp $SRC/reminders/repeat.h $SRC/today/repeat.h'

build() { cc -std=gnu11 -Wall -Wextra -Werror "$@" -I$SRC/reminders $tests/repeat-rules.c $(pkg-config --cflags --libs glib-2.0 libical); }
build -O2 -o $W/rules || exit 1
build -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -o $W/rules-checked || exit 1
ok "the right times" '$W/rules'
ok "nothing outside its memory" '$W/rules-checked 1400 > $W/checked || { grep -v "s of processor" $W/checked; false; }'

if [ -n "$CAL" ]; then
	mkdir -p $W/home/.local/share/g4linux/calendars/home $W/run; chmod 700 $W/run
	export HOME=$W/home XDG_RUNTIME_DIR=$W/run TZ=Pacific/Auckland LC_ALL=C.UTF-8 G4_CALENDAR_NO_UNIQUE=1 DBUS_SESSION_BUS_ADDRESS=disabled:
	unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME DISPLAY WAYLAND_DISPLAY
	event() {       # NAME RULE: on 1 December 2026 at 1 pm here
		printf 'BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:x\r\nBEGIN:VEVENT\r\nUID:%s\r\nDTSTAMP:20261201T000000Z\r\nDTSTART:20261201T000000Z\r\nDTEND:20261201T010000Z\r\nSUMMARY:%s\r\nRRULE:%s\r\nBEGIN:VALARM\r\nACTION:DISPLAY\r\nTRIGGER:-PT15M\r\nEND:VALARM\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n' "$1" "$1" "$2" > $W/$1.ics
	}
	printf Home > $HOME/.local/share/g4linux/calendars/home/displayname
	event swim 'FREQ=WEEKLY'
	cp $W/swim.ics $HOME/.local/share/g4linux/calendars/home/
	for f in SECONDLY MINUTELY HOURLY DAILY WEEKLY MONTHLY YEARLY; do
		r='BYMONTH=2;BYMONTHDAY=30'; [ $f = WEEKLY ] && r=BYMONTH=13
		event never-$f "FREQ=$f;$r"
		event never-$f-counted "FREQ=$f;$r;COUNT=5"
		for n in never-$f never-$f-counted; do
			cp $W/$n.ics $HOME/.local/share/g4linux/calendars/home/
			timeout 20 "$CAL" --list 2026-12-22 > $W/list 2>&1; st=$?
			ok "$n: a day's list ends ($st), and has the others" '[ $st = 0 ] && grep -q swim $W/list && ! grep -q never $W/list'
			# (one at a time)
			rm "${HOME:?}/.local/share/g4linux/calendars/home/$n.ics"
		done
	done
	cp $W/never-*.ics $HOME/.local/share/g4linux/calendars/home/
	unset DBUS_SESSION_BUS_ADDRESS
	dbus-run-session -- bash -c '"$0" --daemon > "$1/daemon" 2>&1 & p=$!; t() { awk "{print \$14 + \$15}" /proc/$p/stat; }
		sleep 20; a=$(t); sleep 5; echo $(($(t) - a)) > "$1/used"; kill $p' "$CAL" $W
	ok "the helper goes back to sleep ($(cat $W/used)/100 s of processor in 5 s, 20 s after it began)" '[ -s $W/used ] && [ $(cat $W/used) -lt 10 ]'
fi
echo "repeat rules, and the programs with them: $pass passed, $fail failed"
[ $fail = 0 ] && all_passed=1
