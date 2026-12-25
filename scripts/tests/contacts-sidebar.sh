#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Contacts lists everybody once when it starts, and the sidebar shows the right people: a group that's chosen, chosen again,
# renamed and deleted while it's chosen, and after an import. A home and a screen of its own, no server. In the VM:
#   make -C apps/contacts && scripts/tests/contacts-sidebar.sh apps/contacts/g4-contacts
set -u
G=$(realpath "$1") here=$(dirname "$(realpath "$0")")
W=$(mktemp -d /var/tmp/contacts-sidebar.XXXXXX) || exit 1
B=$W/home/.local/share/g4linux/contacts/home
mkdir -p $B $W/run; chmod 700 $W/run
gcc -O1 -shared -fPIC -o $W/sees.so "$here/contacts-sidebar.c" $(pkg-config --cflags --libs gtk+-3.0) || exit 1
export HOME=$W/home XDG_RUNTIME_DIR=$W/run LC_ALL=C.UTF-8 NO_AT_BRIDGE=1 G4_CONTACTS_NO_UNIQUE=1 DBUS_SESSION_BUS_ADDRESS=disabled:
export GTK_MODULES=$W/sees.so SEES=$W/sees
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME WAYLAND_DISPLAY
S= p=
trap '[ -z "$S$p" ] || kill $S $p 2>/dev/null; wait 2>/dev/null; [ "${all_passed:-}" ] && rm -rf "${W:?}" || echo "left in $W"' EXIT
pass=0 fail=0
is() { if [ "$2" = "$3" ]; then echo "ok    $1"; pass=$((pass + 1)); else echo "FAIL  $1: '$2', not '$3'"; fail=$((fail + 1)); fi; }
Xvfb -displayfd 3 -screen 0 1100x700x24 -nolisten tcp -noreset 3> $W/display > /dev/null 2>&1 & S=$!
for _ in $(seq 100); do [ -s $W/display ] && break; sleep .1; done
export DISPLAY=:$(cat $W/display)

card() { printf 'BEGIN:VCARD\r\nVERSION:3.0\r\nUID:p%s\r\nN:Person%s;Robin;;;\r\nFN:Robin Person%s\r\nEND:VCARD\r\n' $1 $1 $1; }
echo Home > $B/displayname
for n in $(seq -w 1 14); do card $n > $B/p$n.vcf; done
{ printf 'BEGIN:VCARD\r\nVERSION:3.0\r\nUID:g1\r\nN:Band\r\nFN:Band\r\nX-ADDRESSBOOKSERVER-KIND:group\r\n'; for n in 03 07 11; do printf 'X-ADDRESSBOOKSERVER-MEMBER:urn:uuid:p%s\r\n' $n; done; printf 'END:VCARD\r\n'; } > $B/g1.vcf
{ card 50; card 51; } > $W/more.vcf

start() { "$G" "$@" >> $W/log 2>&1 & p=$!; for _ in $(seq 200); do w=$(xdotool search --all --onlyvisible --pid $p --name '^Contacts$' 2>/dev/null | head -1); [ -n "$w" ] && break; sleep .1; done; sleep 1.5; }
stop() { kill $p; wait $p 2>/dev/null; p=; }
look() { rm -f $SEES; kill -USR1 $p; for _ in $(seq 50); do [ -s $SEES ] && break; sleep .1; done; }
chosen() { sed -n "s/^$1 [0-9]* [0-9]* \*//p" $SEES; }
people() { sed -n 's/^people [0-9]* [0-9]* \**Robin Person//p' $SEES | tr '\n' ' '; }
dialog() { for _ in $(seq 50); do d=$(xdotool search --all --onlyvisible --pid $p --name '.*' 2>/dev/null | grep -vx "$w" | tail -1); [ -n "$d" ] && break; sleep .1; done; sleep .5; xdotool windowfocus $d; sleep .3; }
home() { for _ in $(seq 50); do [ "$(xdotool search --all --onlyvisible --pid $p --name '.*' 2>/dev/null | wc -l)" = 1 ] && break; sleep .1; done; xdotool windowfocus $w; sleep .5; look; }
click() { look; xdotool mousemove $(sed -n "s/^$1 \([0-9]* [0-9]*\) \**$2\$/\1/p" $SEES) click ${3:-1}; sleep .7; look; }
all="01 02 03 04 05 06 07 08 09 10 11 12 13 14 "

start; look
is "the window comes with everybody, and the first one chosen" "$(people)|$(chosen side)|$(chosen people)" "$all|All Contacts|Robin Person01"
is "...each listed once" "$(sed -n 's/^made //p' $SEES)" 14
click people "Robin Person05"; click side "All Contacts"
is "the row that's chosen already, clicked: the same person stays chosen" "$(people)|$(chosen people)" "$all|Robin Person05"
click side Band
is "a group: its people, the first one chosen" "$(people)|$(chosen side)|$(chosen people)" "03 07 11 |Band|Robin Person03"
click people "Robin Person07"; click side Band 3; xdotool key Down Return; sleep .7; dialog; xdotool type Orchestra; xdotool key Return; home
is "renamed while it's chosen: the same people" "$(people)|$(chosen side)|$(chosen people)" "03 07 11 |Orchestra|Robin Person07"
click side "All on My Mac"
is "the whole address book" "$(people)|$(chosen side)" "$all|All on My Mac"
click side Orchestra
is "...and back to the group" "$(people)|$(chosen side)" "03 07 11 |Orchestra"
click side Orchestra 3; xdotool key Up Return; sleep .7; dialog; xdotool key alt; xdotool key Tab; xdotool key Return; home
is "deleted while it's chosen: the address book it was in, with everybody" "$(people)|$(chosen side)|$(grep -c 'side.*Orchestra' $SEES)" "$all|All on My Mac|0"
click side "All Contacts"
is "all contacts, chosen for real" "$(people)|$(chosen side)" "$all|All Contacts"
stop
"$G" $W/more.vcf >> $W/log 2>&1 & p=$!
for _ in $(seq 100); do [ "$(xdotool search --all --onlyvisible --pid $p --name '.*' 2>/dev/null | wc -l)" -gt 1 ] && break; sleep .1; done
sleep 1.5; xdotool windowfocus $(xdotool search --all --onlyvisible --pid $p --name '.*' | tail -1); sleep .3; xdotool key Return; sleep 1.5; look
is "after an import: the new ones too" "$(people)" "${all}50 51 "
stop
is "nothing went wrong inside" "$(grep -aE 'runtime error|AddressSanitizer|CRITICAL' $W/log | head -3)" ""
echo "Contacts' sidebar: $pass passed, $fail failed"
[ $fail = 0 ] && all_passed=1
