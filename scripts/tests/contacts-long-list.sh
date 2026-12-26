#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Contacts with 700 people: only the rows that are seen are filled, and the keys, the search and the one who's chosen
# are as they always were. A home and a screen of its own, no server. In the VM:
#   make -C apps/contacts && scripts/tests/contacts-long-list.sh apps/contacts/g4-contacts [FOLDER, for a picture of each step]
# SLOW=4 waits four times as long after each key: for a computer with much else to do
set -u
sleep() { command sleep "$(awk "BEGIN { print $1 * ${SLOW:-1} }")"; }
G=$(realpath "$1") shots=${2:-}
W=$(mktemp -d /var/tmp/contacts-long.XXXXXX) || exit 1
B=$W/home/.local/share/g4linux/contacts/home
mkdir -p $B $W/run; chmod 700 $W/run
export HOME=$W/home XDG_RUNTIME_DIR=$W/run LC_ALL=C.UTF-8 NO_AT_BRIDGE=1 G4_CONTACTS_NO_UNIQUE=1 DBUS_SESSION_BUS_ADDRESS=disabled:
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME WAYLAND_DISPLAY
S= p=
trap '[ -z "$S$p" ] || kill $S $p 2>/dev/null; wait 2>/dev/null; [ "${all_passed:-}" ] && rm -rf "${W:?}" || echo "left in $W"' EXIT
pass=0 fail=0
ok() { if eval "$2"; then pass=$((pass + 1)); else echo "FAIL $1"; fail=$((fail + 1)); fi; }
shot() { [ -z "$shots" ] || { xdotool mousemove 1099 699; sleep .3; import -window root "$shots/$1.png"; }; }
Xvfb -displayfd 3 -screen 0 1100x700x24 -nolisten tcp -noreset 3> $W/display > /dev/null 2>&1 & S=$!
for _ in $(seq 100); do [ -s $W/display ] && break; sleep .1; done
export DISPLAY=:$(cat $W/display)

echo Home > $B/displayname
for n in $(seq -w 1 700); do printf 'BEGIN:VCARD\r\nVERSION:3.0\r\nUID:p%s\r\nN:Person%s;Robin;;;\r\nFN:Robin Person%s\r\nNOTE:%s\r\nEND:VCARD\r\n' $n $n $n "$((10#$n % 7 ? 0 : 1))wharf" > $B/p$n.vcf; done
start() { "$G" "$@" >> $W/log 2>&1 & p=$!; for _ in $(seq 200); do w=$(xdotool search --all --onlyvisible --pid $p --name '^Contacts$' 2>/dev/null | head -1); [ -n "$w" ] && break; sleep .1; done; sleep 1; xdotool windowfocus --sync $w; }
stop() { kill $p; wait $p 2>/dev/null; p=; }
# who's shown: their first name gets a letter more, so their file says who it was
mark() { xdotool key ctrl+l; sleep .8; xdotool key End; xdotool type "$1"; sleep .3; xdotool key ctrl+l; sleep 1; grep -l "^N:[^;]*;Robin$1;" $B/*.vcf | sed 's|.*/||; s|\.vcf||' | tr '\n' ' '; }

start --show p650; shot 1
ok "somebody far down the list is shown at once" '[ "$(mark a)" = "p650 " ]'
sleep 2; shot 2
eval "$(xdotool getwindowgeometry --shell $w)"; xdotool mousemove $((X + 300)) $((Y + 200)) click 1; sleep .5; xdotool key End; sleep 1; shot 3
ok "the End key goes to the last person" '[ "$(mark b)" = "p700 " ]'
sleep .5; shot 4; xdotool mousemove $((X + 320)) $((Y + 52)) click 1; sleep .3; xdotool type person33; sleep 1.5; shot 5
ok "a search shows the first it finds" '[ "$(mark c)" = "p330 " ]'
stop
start; xdotool key End; sleep 1.5; shot 6
first=$(mark d); ok "without a name, the first is shown ($first)" '[ "$first" = "p001 " ]'
ok "nothing went wrong inside" '! grep -qaE "runtime error|AddressSanitizer|CRITICAL" $W/log'
stop
echo "Contacts with 700 people: $pass passed, $fail failed"
[ $fail = 0 ] && all_passed=1
