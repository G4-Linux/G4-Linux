#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# An old file imported in Calendar's window, and Undo: the events it replaced are back, those it brought are gone, on the server too,
# with no second version of anything. A CalDAV server, a home and a screen of its own. In the VM:
#   make -C apps/calendar && scripts/tests/calendar-import.sh apps/calendar/g4-calendar
set -u
C=$(realpath "$1")
P=$(python3 -c 'import socket; s = socket.socket(); s.bind(("127.0.0.1", 0)); print(s.getsockname()[1])')
W=$(mktemp -d /var/tmp/calendar-import.XXXXXX) || exit 1
mkdir -p $W/home/.config/g4linux $W/run; chmod 700 $W/run
printf 'alice:%s\n' "$(htpasswd -nbB alice wonderland-test | cut -d: -f2)" > $W/users
printf '[server]\nhosts = 127.0.0.1:%s\n[auth]\ntype = htpasswd\nhtpasswd_filename = %s/users\nhtpasswd_encryption = bcrypt\n[storage]\nfilesystem_folder = %s/collections\n[logging]\nlevel = warning\n' $P $W $W > $W/config
S=
trap '[ -z "$S" ] || kill $S 2>/dev/null; wait 2>/dev/null; [ "${all_passed:-}" ] && rm -rf "${W:?}" || echo "left in $W"' EXIT
python3 -m radicale --config $W/config > $W/log 2>&1 & S="$S $!"
for _ in $(seq 50); do curl -s -o /dev/null http://127.0.0.1:$P/ && break; sleep .2; done
U=http://127.0.0.1:$P/alice/work A=alice:wonderland-test
curl -s -u $A -X MKCALENDAR $U/ -o /dev/null
export HOME=$W/home XDG_RUNTIME_DIR=$W/run TZ=Pacific/Auckland LC_ALL=C.UTF-8 G4_CALENDAR_NO_UNIQUE=1 NO_AT_BRIDGE=1 DBUS_SESSION_BUS_ADDRESS=disabled:
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME WAYLAND_DISPLAY
pass=0 fail=0
ok() { if eval "$2"; then pass=$((pass + 1)); echo "PASS $1"; else echo "FAIL $1"; fail=$((fail + 1)); fi; }
until_true() { for _ in $(seq 100); do eval "$1" && return; sleep .2; done; return 1; }
event() { printf 'BEGIN:VEVENT\r\nUID:%s\r\nDTSTAMP:20261201T000000Z\r\nDTSTART:20270301T000000Z\r\nDTEND:20270301T010000Z\r\nSUMMARY:%s\r\nEND:VEVENT\r\n' "$1" "$2"; }
calendar() { printf 'BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:x\r\n'; cat; printf 'END:VCALENDAR\r\n'; }
there() { curl -s -u $A $U/$1.ics; }

event dentist "Dentist at four" | calendar | curl -s -u $A -X PUT --data-binary @- $U/dentist.ics -H "Content-Type: text/calendar" -o /dev/null
(event dentist Dentist; event choir Choir; event piano Piano) | calendar > $W/old.ics
echo wonderland-test | "$C" --add-account http://127.0.0.1:$P/ alice "Test Server" > /dev/null
"$C" --sync > /dev/null
f=$(grep -rl "UID:dentist" $HOME/.local/share/g4linux/calendars | grep -v g4base) D=${f%/*}
ok "an event is here from the server" 'grep -q "^SUMMARY:Dentist at four" $f'
# (it goes into the server's calendar)
printf '[Calendar]\ndefault-calendar=%s\n' "${D##*/}" >> $HOME/.config/g4linux/calendar.ini

Xvfb -displayfd 3 -screen 0 1100x760x24 -nolisten tcp -noreset 3> $W/display > /dev/null 2>&1 & S="$S $!"
until_true '[ -s $W/display ]'; export DISPLAY=:$(cat $W/display)
"$C" $W/old.ics > $W/window.log 2>&1 & S="$S $!" p=$!
windows() { xdotool search --all --onlyvisible --pid $p --name "$1" 2>/dev/null; }
until_true '[ -n "$(windows "^Import$")" ]'; sleep 1
# (past the list of calendars and Cancel, to Import)
xdotool windowfocus $(windows "^Import$" | tail -1); sleep .5; xdotool key Tab Tab space
ok "the file's events are here" 'until_true "[ -e $D/choir.ics ] && [ -e $D/piano.ics ]" && grep -q "^SUMMARY:Dentist.\$" $f'
ok "and on the server" 'until_true "there choir | grep -q Choir && there piano | grep -q Piano && ! there dentist | grep -q four"'
sleep 1; import -window root $W/imported.png 2>/dev/null

xdotool windowfocus $(windows "^Calendar$" | tail -1); sleep .3; xdotool key ctrl+z
ok "Undo: the changed one is back" 'until_true "grep -q four $f"'
ok "the new ones are gone" 'until_true "[ ! -e $D/choir.ics ] && [ ! -e $D/piano.ics ]"'
ok "on the server too" 'until_true "there dentist | grep -q four && ! there choir | grep -q Choir && ! there piano | grep -q Piano"'
sleep 1; "$C" --sync > /dev/null
ok "and after another sync, with no second version" '[ "$(cat $D/*.ics | grep -c "^SUMMARY")" = 1 ] && grep -q "four" $f && ! grep -rq "other version" $D'
echo "an import and Undo: $pass passed, $fail failed"
[ $fail = 0 ] && all_passed=1
