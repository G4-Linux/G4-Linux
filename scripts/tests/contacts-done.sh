#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Done in a card, in Contacts' window, while a sync is still bringing cards: another device's change to the same card stays, beside
# what was typed here. And short addresses stay when something else is changed. A home and a screen of its own, no server. In the VM:
#   make -C apps/contacts && scripts/tests/contacts-done.sh apps/contacts/g4-contacts
set -u
G=$(realpath "$1")
W=$(mktemp -d /var/tmp/contacts-done.XXXXXX) || exit 1
B=$W/home/.local/share/g4linux/contacts/home
mkdir -p $B $W/run; chmod 700 $W/run
export HOME=$W/home XDG_RUNTIME_DIR=$W/run LC_ALL=C.UTF-8 NO_AT_BRIDGE=1 G4_CONTACTS_NO_UNIQUE=1 DBUS_SESSION_BUS_ADDRESS=disabled:
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME WAYLAND_DISPLAY
S=
trap '[ -z "$S" ] || kill $S 2>/dev/null; wait 2>/dev/null; [ "${all_passed:-}" ] && rm -rf "${W:?}" || echo "left in $W"' EXIT
pass=0 fail=0
ok() { if eval "$2"; then pass=$((pass + 1)); else echo "FAIL $1"; fail=$((fail + 1)); fi; }
Xvfb -displayfd 3 -screen 0 1100x700x24 -nolisten tcp -noreset 3> $W/display > /dev/null 2>&1 & S="$S $!"
for _ in $(seq 100); do [ -s $W/display ] && break; sleep .1; done
export DISPLAY=:$(cat $W/display)

card() { printf 'BEGIN:VCARD\r\nVERSION:3.0\r\nUID:%s\r\nN:Doe;%s;;;\r\nFN:%s Doe\r\nTEL;TYPE=CELL:%s\r\nNOTE:%s\r\nEND:VCARD\r\n' "$1" "$2" "$2" "$3" "$4"; }
echo Home > $B/displayname
card jane-1 Jane "+64 21 555 0100" One > $B/jane-1.vcf
"$G" --show jane-1 > $W/log 2>&1 & S="$S $!" p=$!
for _ in $(seq 100); do w=$(xdotool search --onlyvisible --name '^Contacts$' 2>/dev/null | head -1); [ -n "$w" ] && break; sleep .1; done
sleep 1.5
xdotool windowfocus --sync $w; xdotool key ctrl+l; sleep .7
xdotool key End; xdotool type t; sleep .3
# The sync: a new telephone number and note for Jane, from another device; then more cards, for a while.
card jane-1 Jane "+64 21 555 0199" Two > $W/new; mv $W/new $B/jane-1.vcf
for n in $(seq 12); do card more-$n More "+64 21 555 0150" "$n" > $W/new; mv $W/new $B/more-$n.vcf; sleep .25; done & more=$!
sleep 1.6
xdotool key ctrl+l
sleep .4; cp $B/jane-1.vcf $W/after
wait $more
ok "what was typed is in the card" 'grep -q "^N:Doe;Janet;" $W/after'
ok "and the other device's number and note" 'grep -q "0199" $W/after && grep -q "NOTE:Two" $W/after'
sleep 1.5
ok "still, once the window has read it all" 'grep -q "^N:Doe;Janet;" $B/jane-1.vcf && grep -q "0199" $B/jane-1.vcf && grep -q "NOTE:Two" $B/jane-1.vcf'

# Somebody of whom only the country is known, and somebody with a post office box alone: their addresses stay.
only() {        # UID ADR: something is typed at the end of the first name, and Done
	local f=$B/$1.vcf a=$2
	printf 'BEGIN:VCARD\r\nVERSION:3.0\r\nUID:%s\r\nN:;Kim;;;\r\nFN:Kim\r\nADR;TYPE=HOME:%s\r\nEND:VCARD\r\n' "$1" "$2" > $W/new; mv $W/new $f
	"$G" --show $1 > $W/log-$1 2>&1 & S="$S $!" p=$! w=
	for _ in $(seq 100); do w=$(xdotool search --all --onlyvisible --pid $p --name '^Contacts$' 2>/dev/null | head -1); [ -n "$w" ] && break; sleep .1; done
	sleep 1.5
	xdotool windowfocus --sync $w; xdotool key ctrl+l; sleep .7
	xdotool key End; xdotool type berly; sleep .3
	xdotool key ctrl+l; sleep .7
	ok "with the name changed, the address $a stays" 'grep -q "^FN:Kimberly" $f && grep -q "$a" $f'
	stop
}
stop() { kill $p; wait $p 2>/dev/null; S=${S/ $p/}; }
stop
only country ";;;;;;Germany"
only box "PO Box 12;;;;;;"
echo "Done in a card: $pass passed, $fail failed"
[ $fail = 0 ] && all_passed=1
