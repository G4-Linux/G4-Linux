#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A server that takes a change without saying which version that made of it (no ETag: it's allowed not to). The next change here mustn't
# go over what another device wrote meanwhile: nothing is sent over something, or deleted, without saying which version is meant.
# For Calendar and Contacts, each against a server of its own (dav-common.sh). In the VM:
#   make -C apps/calendar && make -C apps/contacts && scripts/tests/dav-etag.sh apps/calendar/g4-calendar apps/contacts/g4-contacts
set -u
. "$(dirname "$0")/dav-common.sh"

title() { sed -i "/^UID/!s/$2/$3/" $D/$1.$ext; }  # NAME WAS IS
line() { sed -i "s/^END:\(VEVENT\|VCARD\)/$2\r\nEND:\1/" $D/$1.$ext; }
theirs() { get one $1 | sed "s/^END:\(VEVENT\|VCARD\)/$2\r\nEND:\1/" | curl -s -u $A -X PUT --data-binary @- $U-one/$1.$ext -H "Content-Type: $ctype" -o /dev/null; }
both_have() { get one $1 | tr -d '\r' > $W/there; tr -d '\r' < $D/$1.$ext > $W/here; shift; for l; do grep -qx "$l" $W/there && grep -qx "$l" $W/here || return 1; done; }
guarded() { ! grep -q "^\(PUT\|DELETE\) -" $W/refuse.count; }
one_more() { guarded || bare=$((bare + 1)); }

etag() {
	if [ $kind = calendars ]; then t=SUMMARY: a=LOCATION:Wharf b=DESCRIPTION:Bring\ tea; else t="FN:Ana " a=TITLE:Baker b=NOTE:Bring\ tea; fi
	bare=0
	collection one
	for n in 1 2 3 4 5 6; do put one item-$n; done
	account
	echo "PUT no-etag" > $W/refuse

	# Changed here, and sent; changed on another device; changed here again.
	title item-1 item-1 Dentist; sync; one_more
	ok "sent" 'get one item-1 | grep -q "Dentist"'
	theirs item-1 "$a"
	line item-1 "$b"; sync; one_more
	ok "both changes are kept" 'both_have item-1 "${t}Dentist" "$a" "$b"'
	sync; one_more
	ok "and nothing is left to do" 'grep -q "sent 0" $W/out && [ $(ls $D/*.$ext | wc -l) = 6 ] && [ $(there one) = 6 ]'

	# New here, then the same.
	item new-1 > $D/new-1.$ext; sync; one_more
	theirs new-1 "$a"
	title new-1 new-1 Ferry; sync; one_more
	ok "a new one: both changes are kept" 'both_have new-1 "${t}Ferry" "$a"'

	# The same thing changed on both: theirs, and ours beside it.
	title item-2 item-2 Ours; sync; one_more
	get one item-2 | sed "/^UID/!s/Ours/Theirs/" | curl -s -u $A -X PUT --data-binary @- $U-one/item-2.$ext -H "Content-Type: $ctype" -o /dev/null
	title item-2 Ours Later; sync; one_more
	ok "the same thing changed on both: both versions" 'get one item-2 | grep -q Theirs && [ $(there one) = 8 ] && cat $D/*.$ext | grep -q "Later.*(other version)"'

	# Sent, changed there, and deleted here: their change isn't thrown away.
	title item-3 item-3 Gym; sync; one_more
	theirs item-3 "$a"
	rm "${D:?}/item-3.$ext"; sync; one_more
	ok "deleted here, changed there: it's back, with their change" 'both_have item-3 "${t}Gym" "$a"'
	rm "${D:?}/item-3.$ext"; sync; one_more
	ok "and can be deleted" '! get one item-3 > /dev/null && [ ! -e $D/item-3.$ext ]'

	# It can't be asked which version it has just then: the change waits.
	printf 'PUT no-etag\nREPORT 500\nGET 500\n' > $W/refuse
	title item-4 item-4 Choir; sync; one_more
	theirs item-4 "$a"
	line item-4 "$b"; sync; one_more
	ok "not sent while nobody can say what it would go over" 'get one item-4 | grep -q "$a" && grep -q "$b" $D/item-4.$ext'
	echo "PUT no-etag" > $W/refuse
	sync; one_more
	ok "then both changes" 'both_have item-4 "${t}Choir" "$a" "$b"'
	ok "nothing went without saying which version was meant ($bare)" '[ $bare = 0 ]'

	# (and as usual, where the server says it)
	: > $W/refuse
	title item-5 item-5 Lunch; sync; one_more
	ok "sent, and not asked for again" 'get one item-5 | grep -q Lunch && [ $(grep -c REPORT $W/refuse.count) = 0 ]'

	# Another device changes something in the very moment that ours is sent.
	get one item-6 | sed "s/^END:\(VEVENT\|VCARD\)/$a\r\nEND:\1/" > $W/item-6
	echo "curl -s -u $A -X PUT --data-binary @$W/item-6 $U-one/item-6.$ext -H 'Content-Type: $ctype' -o /dev/null" > $W/refuse.meanwhile
	echo "PUT meanwhile" > $W/refuse
	title item-5 Lunch Brunch; sync
	: > $W/refuse
	ok "both are on the server" 'get one item-5 | grep -q Brunch && get one item-6 | grep -q "$a"'
	sync
	ok "changed elsewhere in the same moment: it comes with the next sync" 'grep -q "$a" $D/item-6.$ext'
	sync
	ok "and then there's nothing to look for" '[ $(grep -c "^PUT\|^REPORT\|^GET\|^DELETE" $W/refuse.count) = 0 ]'
}
both etag "changes over the right version"
