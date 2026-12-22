#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# What a sync must never delete on the server: anything that wasn't surely deleted here. A file or a folder that can't be read,
# a disk that fails half way through a listing, an account that's removed while a sync is at work, a folder that's suddenly empty.
# For Calendar and Contacts, each against a server of its own (dav-common.sh). In the VM, with the programs in the source tree
# they were made from:
#   make -C apps/calendar && make -C apps/contacts && scripts/tests/dav-keep.sh apps/calendar/g4-calendar apps/contacts/g4-contacts
set -u
. "$(dirname "$0")/dav-common.sh"
SRC=$(dirname "$(dirname "$CAL")")
cc -shared -fPIC -DSHIM -O1 -o $W/shim.so $tests/dav-keep.c -ldl || exit 1
cc -std=gnu11 -O1 -I$SRC/dav -o $W/forget $tests/dav-keep.c $SRC/dav/{accounts,http,sync,merge}.c $(pkg-config --cflags --libs gtk+-3.0 libsoup-3.0 libxml-2.0) || exit 1

a_while() {     # FOLDER: as if its first look had been a while ago
	python3 - "$1/.g4sync.ini" <<'X'
import re, sys
s = open(sys.argv[1]).read()
open(sys.argv[1], "w").write(re.sub(r"^gone-here=(\d+)", lambda m: "gone-here=%d" % (int(m[1]) - 400), s, flags=re.M))
X
}

named() { curl -s -u $A -X PROPFIND -H "Depth: 0" --data '<d:propfind xmlns:d="DAV:"><d:prop><d:displayname/></d:prop></d:propfind>' $U-$1/ | grep -q "displayname>$2<"; }     # COLLECTION NAME

keep() {
	for c in one two three; do collection $c; done
	for n in 1 2 3 4 5 6 7 8; do put one item-$n; done
	for n in 1 2 3; do put two item-$n; done
	account
	ok "everything came" '[ $(ls $D/*.$ext | wc -l) = 8 ] && [ $(ls $(folder two)/*.$ext | wc -l) = 3 ]'

	# One file that can't be read: it stays on the server, whatever else is synced, and it's said once.
	chmod 000 $D/item-3.$ext; put one item-9; rm "${D:?}/item-8.$ext"
	sync
	ok "one that can't be read isn't deleted on the server" '[ $(there one) = 8 ] && get one item-3 > /dev/null'
	ok "one that was deleted is, and a new one comes" '[ $(deletes) = 1 ] && ! get one item-8 > /dev/null && [ -s $D/item-9.$ext ]'
	ok "and it's said" 'grep -q "can’t be read" $W/out'
	sync
	ok "once" '[ $(deletes) = 0 ] && ! grep -q "can’t be read" $W/out'
	chmod 600 $D/item-3.$ext; sed -i '/^UID/!s/item-3/item-3 changed/' $D/item-3.$ext
	sync
	ok "changed, once it can be read: sent" '[ $(deletes) = 0 ] && get one item-3 | grep -q "item-3 changed"'

	# A folder that can't be looked into: the others are synced all the same.
	chmod 300 $D; put two item-4
	sync; st=$?
	ok "a folder that can't be read deletes nothing, and that's an error" '[ $(there one) = 8 ] && [ $(deletes) = 0 ] && [ $st = 1 ] && grep -q "can’t be read" $W/out'
	ok "the other one goes on" '[ -s $(folder two)/item-4.$ext ]'
	chmod 700 $D

	# A disk that fails part way through the folder.
	for n in 0 1 3 7; do
		KEEP_DIR=/${D##*/} KEEP_FAIL=$n LD_PRELOAD=$W/shim.so sync
		ok "a disk that fails after $n names deletes nothing" '[ $(there one) = 8 ] && [ $(deletes) = 0 ]'
	done
	# And one that can't give the folder's own notes about the server.
	chmod 000 $D/.g4sync.ini
	sync
	ok "notes that can't be read: nothing is deleted, or made twice" '[ $(there one) = 8 ] && [ $(deletes) = 0 ] && [ $(ls -d $ROOT/*/ | wc -l) = 3 ]'
	chmod 600 $D/.g4sync.ini
	sync
	ok "then all is well again" '[ $(there one) = 8 ] && [ $(deletes) = 0 ] && [ $(ls $D/*.$ext | wc -l) = 8 ] && ! grep -q "g4-c" $W/out'

	# Everything gone at once: a second look first. What's put back is left alone.
	mkdir $W/aside-$kind; mv $D/*.$ext $W/aside-$kind/
	sync
	ok "everything gone: not deleted at the first look, and said" '[ $(there one) = 8 ] && [ $(deletes) = 0 ] && grep -q "gone from this computer" $W/out'
	sync
	ok "nor a moment later, nor said again" '[ $(there one) = 8 ] && [ $(deletes) = 0 ] && ! grep -q "gone from this computer" $W/out'
	mv $W/aside-$kind/*.$ext $D/; a_while $D
	sync
	ok "put back: nothing happens" '[ $(there one) = 8 ] && [ $(deletes) = 0 ] && [ $(ls $D/*.$ext | wc -l) = 8 ] && ! grep -q "^gone-here" $D/.g4sync.ini'
	T=$(folder two); rm "${T:?}"/item-[1-4]."${ext:?}"
	sync; item mine > $T/mine.$ext; sync
	ok "a new one is sent meanwhile, and the others wait" '[ $(there two) = 5 ] && [ $(deletes) = 0 ]'
	a_while $T; sync
	ok "really deleted: there too, after a while" '[ $(there two) = 1 ] && [ $(deletes) = 4 ]'
	rm "${T:?}/mine.$ext"; sync
	ok "the only one is deleted at once" '[ $(there two) = 0 ] && [ $(deletes) = 1 ]'

	# Renamed and deleted in the window while a sync is at work on it: the next one tells the server.
	KEEP_DIR=/${D##*/} KEEP_AT=3 KEEP_RUN="$W/forget --rename $D Choir" LD_PRELOAD=$W/shim.so sync; sync
	ok "renamed during a sync: there too" '[ "$(cat $D/displayname)" = Choir ] && named one Choir'
	echo "HOME=$HOME $W/forget --rename $D Band" > $W/refuse.meanwhile; echo "PROPPATCH meanwhile" > $W/refuse
	$W/forget --rename $D Singers; sync; : > $W/refuse; sync
	ok "renamed again while the server is told: there too" '[ "$(cat $D/displayname)" = Band ] && named one Band'
	T=$(folder three); for n in 1 2 3; do put three item-$n; done; sync
	KEEP_DIR=/${T##*/} KEEP_AT=2 KEEP_RUN="$W/forget --delete $T" LD_PRELOAD=$W/shim.so sync; sync
	ok "deleted during a sync: there too" '[ ! -e $T ] && [ "$(curl -s -o /dev/null -w "%{http_code}" -u $A -X PROPFIND -H "Depth: 0" $U-three/)" = 404 ]'

	# The account removed while a sync looks through its files: at each of them.
	for n in 1 2 5 8; do
		KEEP_DIR=/${D##*/} KEEP_AT=$n KEEP_RUN="$W/forget test-1" LD_PRELOAD=$W/shim.so sync; st=$?
		ok "removed at file $n: nothing is deleted there" '[ $(there one) = 8 ] && [ $(deletes) = 0 ]'
		ok "and nothing of it is left here, or said" '[ $st = 0 ] && [ -z "$(ls -A $ROOT)" ] && ! grep -q "g4-c" $W/out'
		account
		ok "added again: everything is back" '[ $(there one) = 8 ] && [ $(deletes) = 0 ] && [ $(ls $D/*.$ext | wc -l) = 8 ]'
	done
	# With something that wasn't sent: that goes to the Trash, not away.
	item unsent > $D/unsent.$ext
	KEEP_DIR=/${D##*/} KEEP_AT=4 KEEP_RUN="$W/forget test-1" LD_PRELOAD=$W/shim.so sync
	ok "one that wasn't sent is in the Trash" '[ $(there one) = 8 ] && [ $(deletes) = 0 ] && [ -n "$(find $HOME/.local/share/Trash/files -name unsent.$ext)" ] && [ -z "$(ls -A $ROOT)" ]'
}
both keep "what a sync may delete"
