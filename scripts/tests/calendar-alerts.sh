#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Calendar's alerts (g4-calendar --daemon) with a stand-in notification service
# (fake-notifications.py), on a bus and in a home of their own: an alert due in a
# moment, one missed while the Mac was off, one too old to give, a repeating event's,
# a reminder's (Reminders' alerts, linked into the same helper), Snooze and Show, one that's new, and a clock that's put right.
# Run in the VM after calendar-app.sh build:  bin/forge run scripts/tests/calendar-alerts.sh
set -u
HERE=$(dirname "$(realpath "$0")")
G=${G4CAL_BIN:-${G4CAL_DIR:-/var/tmp/g4cal}/build/apps/calendar/g4-calendar}
T=${G4CAL_DIR:-/var/tmp/g4cal}-alerts
rm -rf $T && mkdir -p $T/home $T/stub $T/runtime && chmod 700 $T/runtime
export HOME=$T/home XDG_DATA_HOME=$T/home/.local/share XDG_CONFIG_HOME=$T/home/.config XDG_CACHE_HOME=$T/home/.cache
export XDG_STATE_HOME=$T/home/.local/state XDG_RUNTIME_DIR=$T/runtime TZ=Pacific/Auckland LANG=en_NZ.UTF-8 LC_ALL=en_NZ.UTF-8
export G4_CALENDAR_SNOOZE_SECONDS=8 PATH=$T/stub:$PATH
pass=0 fail=0
ok() { if eval "$2"; then echo "PASS $1"; pass=$((pass + 1)); else echo "FAIL $1"; fail=$((fail + 1)); fi; }
# "Show" runs g4-calendar --show: a stand-in notes what it was asked.
printf '#!/bin/sh\necho "$@" >> %s/shown\n' $T > $T/stub/g4-calendar && chmod +x $T/stub/g4-calendar

utc() { date -u -d "@$1" +%Y%m%dT%H%M%SZ; }
now=$(date +%s)
C=$XDG_DATA_HOME/g4linux/calendars/local-test
mkdir -p $C && echo Home > $C/displayname
ev() {  # uid summary start end trigger [rrule]
	printf 'BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//test//EN\r\nBEGIN:VEVENT\r\nUID:%s\r\nDTSTAMP:20261201T000000Z\r\nDTSTART:%s\r\nDTEND:%s\r\nSUMMARY:%s\r\n%sBEGIN:VALARM\r\nACTION:DISPLAY\r\nDESCRIPTION:Reminder\r\nTRIGGER:%s\r\nEND:VALARM\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n' \
		"$1" "$(utc $3)" "$(utc $4)" "$2" "${6:+RRULE:$6$'\r\n'}" "$5" > $C/$1.ics
}
ev soon "Soon meeting" $((now + 900 + 25)) $((now + 4500)) -PT15M
ev missed "Missed while off" $((now + 600)) $((now + 4200)) -PT20M
ev old "Long over" $((now - 10800)) $((now - 7200)) -PT15M
ev daily "Daily check-in" $((now - 86400 * 3 + 300 + 20)) $((now - 86400 * 3 + 1200)) -PT5M "FREQ=DAILY;COUNT=10"
# A reminder, due in a moment (Reminders' own folder).
R=$XDG_DATA_HOME/g4linux/reminders/test-list
mkdir -p $R && echo Reminders > $R/displayname
printf 'BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//test//EN\r\nBEGIN:VTODO\r\nUID:todo-1\r\nDTSTAMP:20261201T000000Z\r\nSUMMARY:Buy milk\r\nDUE:%s\r\nEND:VTODO\r\nEND:VCALENDAR\r\n' "$(utc $((now + 35)))" > $R/todo-1.ics
# The helper last looked an hour ago (the Mac was off since).
mkdir -p $XDG_STATE_HOME/g4linux && printf '[Alerts]\nlast-look=%s\n' $((now - 3600)) > $XDG_STATE_HOME/g4linux/calendar-alerts.ini

dbus-daemon --session --fork --print-address=3 --print-pid=4 3>$T/bus 4>$T/bus.pid
export DBUS_SESSION_BUS_ADDRESS=$(cat $T/bus)
echo snooze > $T/press
python3 $HERE/fake-notifications.py $T/notes.log $T/press > $T/fake.log 2>&1 & FAKE=$!
sleep 1
$G --daemon > $T/daemon.log 2>&1 & HELPER=$!
sleep 4
ok "a missed alert is given when the helper starts" 'grep -q "Missed while off" $T/notes.log'
ok "Show and Snooze are offered" 'grep "Missed while off" $T/notes.log | head -1 | grep -q "\"snooze\", \"Snooze\""'
ok "one long over isn't given" '! grep -q "Long over" $T/notes.log'
sleep 12
ok "snoozed, it comes again" '[ "$(grep -c "Missed while off" $T/notes.log)" -ge 2 ]'
echo default > $T/press
sleep 40
ok "an alert due now is given on time" 'grep -q "Soon meeting" $T/notes.log'
ok "a repeating event's alert" 'grep -q "Daily check-in" $T/notes.log'
ok "a reminder's alert, from the same helper" 'grep -q "Buy milk" $T/notes.log'
sleep 2
ok "Show opens Calendar at the event" 'grep -q -- "--show" $T/shown 2>/dev/null'
ok "only one helper runs at a time" '$G --daemon; [ $? = 0 ]'
ok "each alert given once" '[ "$(grep -c "Soon meeting" $T/notes.log)" = 1 ]'
# A repeating reminder, "Completed" pressed: a done one stays, and it's due again next week.
echo done > $T/press
w=$((now - now % 60 + 120)); w=$((w - $(date +%s) < 8 ? w + 60 : w))
printf 'BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//test//EN\r\nBEGIN:VTODO\r\nUID:todo-2\r\nDTSTAMP:20261201T000000Z\r\nSUMMARY:Water the plants\r\nDUE:%s\r\nRRULE:FREQ=WEEKLY\r\nEND:VTODO\r\nEND:VCALENDAR\r\n' "$(utc $w)" > $R/todo-2.ics
sleep $((w - $(date +%s) + 12))
ok "a repeating reminder's alert" 'grep -q "Water the plants" $T/notes.log'
ok "completed, it's due again in a week" 'grep -q "^DUE.*$(TZ=Pacific/Auckland date -d "@$((w + 7 * 86400))" +%Y%m%dT%H%M%S)\|^DUE:$(utc $((w + 7 * 86400)))" $R/todo-2.ics'
ok "and this week's is kept as done" '[ "$(cat $R/*.ics | grep -c "^STATUS:COMPLETED")" -ge 1 ] && [ "$(cat $R/*.ics | grep -c "SUMMARY:Water the plants")" = 2 ]'
# Ticked in Reminders while its alert is still there (its file changes), and "Completed" pressed on that alert afterwards: next
# week's isn't done for that.
echo "done 9" > $T/press
w=$(($(date +%s) + 8))
sed "s/todo-2/todo-3/; s/^DUE[^:]*:.*/DUE:$(utc $w)\r/; s/Water the plants/Feed the cat/" $R/todo-2.ics > $T/todo-3; cp $T/todo-3 $R/todo-3.ics
sleep $((w - $(date +%s) + 3))
ok "another one's alert" 'grep -q "Feed the cat" $T/notes.log'
sed -i "s/^DUE:.*/DUE:$(utc $((w + 7 * 86400)))\r/" $R/todo-3.ics
sleep 10
ok "an old alert's Completed changes nothing" 'grep -q "^DUE:$(utc $((w + 7 * 86400)))" $R/todo-3.ics && [ "$(cat $R/*.ics | grep -c "SUMMARY:Feed the cat")" = 1 ]'
rm -f $T/press
# Started again: nothing said twice.
kill $HELPER 2>/dev/null; sleep 1
n=$(wc -l < $T/notes.log)
$G --daemon > $T/daemon2.log 2>&1 & HELPER=$!; sleep 5
ok "started again, nothing is said twice" '[ "$(wc -l < $T/notes.log)" = "$n" ]'
# One that's new, and due in a moment.
t=$(date +%s); ev new "Just added" $((t + 910)) $((t + 1800)) -PT15M
sleep 14
ok "a new event's alert is on time" 'grep -q "Just added" $T/notes.log'
# With nothing to say, nothing is written: a hard disk can rest.
noted() { stat -c "%i %y" $XDG_STATE_HOME/g4linux/calendar-alerts.ini; }
was=$(noted); sleep 63
ok "a quiet minute writes nothing" '[ "$(noted)" = "$was" ]'
# A clock ten years ahead when the helper starts, and put right a moment later.
kill $HELPER; sleep 1
cc -shared -fPIC -O1 -o $T/clock.so $HERE/clock-offset.c -ldl
echo 315360000 > $T/offset
CLOCK_OFFSET=$T/offset LD_PRELOAD=$T/clock.so $G --daemon > $T/daemon3.log 2>&1 & HELPER=$!; sleep 4
echo 0 > $T/offset
t=$(date +%s); ev right "Right again" $((t + 910)) $((t + 1800)) -PT15M
sleep 14
ok "alerts go on when the clock has been put right" 'grep -q "Right again" $T/notes.log'
kill $HELPER $FAKE 2>/dev/null
kill $(cat $T/bus.pid) 2>/dev/null
echo "--- notifications:"; cut -c1-150 $T/notes.log
echo "alert tests: $pass passed, $fail failed"
[ $fail = 0 ]
