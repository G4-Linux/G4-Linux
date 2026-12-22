# SPDX-License-Identifier: GPL-2.0-or-later
# For dav-keep.sh and dav-etag.sh (sourced, with CALENDAR and CONTACTS as arguments): a CalDAV and CardDAV server of the test's own
# (Radicale, a made-up user, behind dav-refuse.py, which can answer badly and counts what it's asked), and a home of its own, in $W.
# Only what it starts itself is stopped. "both FUNCTION" runs FUNCTION for Calendar, then for Contacts:
#   $kind calendars or contacts, $ROOT their folder here, $ext ics or vcf, $D the folder of the collection "one" (after "account")
CAL=$(realpath "$1") CARD=$(realpath "$2") tests=$(dirname "$(realpath "$0")")
# ports nobody has: two of these tests can run at once
read -r P F <<< "$(python3 -c 'import socket; s = [socket.socket() for _ in "ab"]; [x.bind(("127.0.0.1", 0)) for x in s]; print(*[x.getsockname()[1] for x in s])')"
W=$(mktemp -d /var/tmp/dav-test.XXXXXX) || exit 1
mkdir -p $W/home/.config/g4linux $W/run; chmod 700 $W/run; : > $W/out
printf 'alice:%s\n' "$(htpasswd -nbB alice wonderland-test | cut -d: -f2)" > $W/users
printf '[server]\nhosts = 127.0.0.1:%s\n[auth]\ntype = htpasswd\nhtpasswd_filename = %s/users\nhtpasswd_encryption = bcrypt\n[storage]\nfilesystem_folder = %s/collections\n[logging]\nlevel = warning\n' $P $W $W > $W/config
python3 -m radicale --config $W/config > $W/log 2>&1 & S=$! R=$!
python3 $tests/dav-refuse.py $F $P $W/refuse > $W/front.log 2>&1 & S="$S $!"
trap 'kill $S; echo "left in $W"' EXIT
for p in $P $F; do for _ in $(seq 50); do curl -s -o /dev/null http://127.0.0.1:$p/ && break; sleep .2; done; done
kill -0 $R || { cat $W/log; exit 1; }
A=alice:wonderland-test
export HOME=$W/home XDG_RUNTIME_DIR=$W/run TZ=Pacific/Auckland LC_ALL=C.UTF-8 G4_CALENDAR_NO_UNIQUE=1 DBUS_SESSION_BUS_ADDRESS=disabled:
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME
pass=0 fail=0
ok() { if eval "$2"; then pass=$((pass + 1)); else echo "FAIL $kind: $1"; sed 's/^/  | /' $W/out; fail=$((fail + 1)); fi; }

item() {  # NAME [TEXT [LINE]]: one event or card, with TEXT as its title and one more line
	if [ $kind = calendars ]; then
		printf 'BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:x\r\nBEGIN:VEVENT\r\nUID:%s\r\nDTSTAMP:20261201T000000Z\r\nDTSTART:20270301T000000Z\r\nDTEND:20270301T010000Z\r\nSUMMARY:%s\r\n%sEND:VEVENT\r\nEND:VCALENDAR\r\n' "$1" "${2:-$1}" "${3:+$3$'\r\n'}"
	else
		printf 'BEGIN:VCARD\r\nVERSION:3.0\r\nUID:%s\r\nN:%s;Ana;;;\r\nFN:Ana %s\r\n%sEND:VCARD\r\n' "$1" "${2:-$1}" "${2:-$1}" "${3:+$3$'\r\n'}"
	fi
}
collection() {
	if [ $kind = calendars ]; then
		curl -s -u $A -X MKCALENDAR $U-$1/ -o /dev/null
	else
		curl -s -u $A -X MKCOL $U-$1/ -H "Content-Type: application/xml" -o /dev/null --data "<?xml version=\"1.0\"?><d:mkcol xmlns:d=\"DAV:\" xmlns:c=\"urn:ietf:params:xml:ns:carddav\"><d:set><d:prop><d:resourcetype><d:collection/><c:addressbook/></d:resourcetype><d:displayname>$1</d:displayname></d:prop></d:set></d:mkcol>"
	fi
}
# On the server, as another device: COLLECTION NAME...
put() { item "${@:2}" | curl -s -u $A -X PUT --data-binary @- $U-$1/$2.$ext -H "Content-Type: $ctype" -o /dev/null; }
get() { curl -s -f -u $A $U-$1/$2.$ext; }
there() { curl -s -u $A -X PROPFIND -H "Depth: 1" $U-$1/ | grep -o "href>[^<]*\.$ext<" | wc -l; }
# Here.
folder() { grep -l "^href=.*-$1/" $ROOT/*/.g4sync.ini 2>/dev/null | head -1 | xargs -r dirname; }
sync() { : > $W/refuse.count; "$G" --sync > $W/out 2>&1; }
deletes() { grep -c DELETE $W/refuse.count; }
account() {     # made anew, and what the server has is here
	printf '[Account test-1]\nname=Test Server\nprovider=other\nuser=alice\ncaldav=http://127.0.0.1:%s/\ncarddav=http://127.0.0.1:%s/\ncalendars=true\ncontacts=true\nrefresh-minutes=15\n' $F $F > $HOME/.config/g4linux/accounts.ini
	printf '[Passwords]\ntest-1=wonderland-test\n' > $HOME/.config/g4linux/account-passwords; chmod 600 $HOME/.config/g4linux/account-passwords
	sync
	D=$(folder one)
	[ -n "$D" ] || { echo "FAIL $kind: nothing came"; cat $W/out; exit 1; }
}
both() {
	for kind in calendars contacts; do
		ROOT=$HOME/.local/share/g4linux/$kind
		if [ $kind = calendars ]; then G=$CAL ext=ics ctype=text/calendar U=http://127.0.0.1:$P/alice/cal
		else G=$CARD ext=vcf ctype=text/vcard U=http://127.0.0.1:$P/alice/card; fi
		"$1"
	done
	echo "$2: $pass passed, $fail failed"
	[ $fail = 0 ]
}
