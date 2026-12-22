#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Calendar's sync cut short at every step: an event moved here and given a place on another device has both, once,
# however often it's done again. A CalDAV server and a home of its own; only its own processes stopped. In the VM:
#   make -C apps/calendar CFLAGS="-O2 -DSYNC_TEST" && scripts/tests/calendar-cut.sh apps/calendar/g4-calendar
set -u
C=$(realpath "$1")
# a port nobody has: two of these tests can run at once
P=$(python3 -c 'import socket; s = socket.socket(); s.bind(("127.0.0.1", 0)); print(s.getsockname()[1])')
W=$(mktemp -d /var/tmp/calendar-cut.XXXXXX) || exit 1
mkdir -p $W/home/.config/g4linux $W/run; chmod 700 $W/run
printf 'alice:%s\n' "$(htpasswd -nbB alice wonderland-test | cut -d: -f2)" > $W/users
printf '[server]\nhosts = 127.0.0.1:%s\n[auth]\ntype = htpasswd\nhtpasswd_filename = %s/users\nhtpasswd_encryption = bcrypt\n[storage]\nfilesystem_folder = %s/collections\n[logging]\nlevel = warning\n' $P $W $W > $W/config
python3 -m radicale --config $W/config > $W/log 2>&1 & S=$!
trap 'kill $S; echo "left in $W"' EXIT
for _ in $(seq 50); do curl -s -o /dev/null http://127.0.0.1:$P/ && break; sleep .2; done
kill -0 $S || { cat $W/log; exit 1; }
U=http://127.0.0.1:$P/alice/work A=alice:wonderland-test
curl -s -u $A -X MKCALENDAR $U/ -o /dev/null
export HOME=$W/home XDG_RUNTIME_DIR=$W/run TZ=Pacific/Auckland LC_ALL=C.UTF-8 G4_CALENDAR_NO_UNIQUE=1
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME DBUS_SESSION_BUS_ADDRESS
echo wonderland-test | "$C" --add-account http://127.0.0.1:$P/ alice "Test Server" > /dev/null
pass=0 fail=0
ok() { if eval "$2"; then pass=$((pass + 1)); else echo "FAIL step $n: $1"; fail=$((fail + 1)); fi; }
for n in $(seq 1 30); do
	# (a weekly one with a day taken out, half the time)
	x=; [ $((n % 2)) = 0 ] && x='RRULE:FREQ=WEEKLY;COUNT=5\r\nEXDATE:20270315T000000Z\r\n'
	printf "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:x\r\nBEGIN:VEVENT\r\nUID:cut-$n\r\nDTSTAMP:20261201T000000Z\r\nDTSTART:20270301T000000Z\r\nDTEND:20270301T010000Z\r\n${x}SUMMARY:Dentist $n\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n" |
		curl -s -u $A -X PUT --data-binary @- $U/cut-$n.ics -H "Content-Type: text/calendar" -o /dev/null
	"$C" --sync > /dev/null || echo "FAIL a sync"
	f=$(grep -rl "UID:cut-$n[^0-9]*\$" $HOME/.local/share/g4linux/calendars | grep -v g4base) D=${f%/*}
	sed -i 's/T000000Z\r*$/&/; s/^\(DTSTART.*\)20270301T000000Z/\120270301T030000Z/; s/^\(DTEND.*\)20270301T010000Z/\120270301T040000Z/' "$f"
	ok "moved here" 'grep -q "DTSTART.*T030000Z" "$f"'
	curl -s -u $A $U/cut-$n.ics | sed 's/^END:VEVENT/LOCATION:Queen St\r\nEND:VEVENT/' |
		curl -s -u $A -X PUT --data-binary @- $U/cut-$n.ics -H "Content-Type: text/calendar" -o /dev/null
	G4_SYNC_DIE=$n "$C" --sync > /dev/null 2>&1; st=$?
	ok "our time is there after the cut" 'grep -q "DTSTART.*T030000Z" "$f"'
	"$C" --sync > /dev/null || echo "FAIL a sync"; "$C" --sync > /dev/null || echo "FAIL a sync"
	ok "both here, once" '[ $(grep -l "Dentist $n[^0-9]*\$" $D/*.ics | wc -l) = 1 ] && grep -q "DTSTART.*T030000Z" "$f" && grep -q "LOCATION:Queen St" "$f"'
	curl -s -u $A $U/cut-$n.ics > $W/got.ics
	ok "both there" 'grep -q "DTSTART.*T030000Z" $W/got.ics && grep -q "LOCATION:Queen St" $W/got.ics'
	ok "no second version" '! cat $D/*.ics | grep -q "other version"'
	[ $st = 99 ] || break
done
ok "it was cut short" '[ $n -gt 4 ]'
echo "calendar cut at each of $((n - 1)) steps: $pass passed, $fail failed"
[ $fail = 0 ]
