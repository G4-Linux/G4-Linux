#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Contacts' undo after a sync: nothing lost, nothing doubled, here or on the server. A CardDAV server of its own
# (Radicale, 127.0.0.1:5239, a made-up user), a home of its own, and only its own processes stopped. In the VM:
#   make -C apps/contacts contacts-test && scripts/tests/contacts-undo-sync.sh apps/contacts/contacts-test
set -u
T=$(realpath "$1") P=5239
W=$(mktemp -d /var/tmp/contacts-undo.XXXXXX) || exit 1
mkdir -p $W/home/.config/g4linux $W/run; chmod 700 $W/run
printf 'bob:%s\n' "$(htpasswd -nbB bob builder-test | cut -d: -f2)" > $W/users
printf '[server]\nhosts = 127.0.0.1:%s\n[auth]\ntype = htpasswd\nhtpasswd_filename = %s/users\nhtpasswd_encryption = bcrypt\n[storage]\nfilesystem_folder = %s/collections\n[logging]\nlevel = warning\n' $P $W $W > $W/config
python3 -m radicale --config $W/config > $W/log 2>&1 & S=$!
trap 'kill $S; echo "left in $W"' EXIT
for _ in $(seq 50); do curl -s -o /dev/null http://127.0.0.1:$P/ && break; sleep .2; done
kill -0 $S || { cat $W/log; exit 1; }
U=http://127.0.0.1:$P/bob/people/
curl -s -u bob:builder-test -X MKCOL $U -H "Content-Type: application/xml" -o /dev/null --data '<?xml version="1.0"?><d:mkcol xmlns:d="DAV:" xmlns:c="urn:ietf:params:xml:ns:carddav"><d:set><d:prop><d:resourcetype><d:collection/><c:addressbook/></d:resourcetype><d:displayname>People</d:displayname></d:prop></d:set></d:mkcol>'
export HOME=$W/home XDG_RUNTIME_DIR=$W/run; unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME DBUS_SESSION_BUS_ADDRESS
printf '[Account bob-1]\nname=Test Server\nprovider=other\nuser=bob\ncaldav=\ncarddav=http://127.0.0.1:%s/\ncalendars=false\ncontacts=true\nrefresh-minutes=15\n' $P > $HOME/.config/g4linux/accounts.ini
printf '[Passwords]\nbob-1=builder-test\n' > $HOME/.config/g4linux/account-passwords; chmod 600 $HOME/.config/g4linux/account-passwords
"$T" $U bob:builder-test || bad=1
# cut short at every step, and with no room to write
"$T" $U bob:builder-test --cut || bad=1
# a disk that is really full: 1 MB of memory as the data folder, in a name space of its own (nothing needs root)
if unshare -Urm true 2>/dev/null; then
	mkdir -p $HOME/.local/share/small
	XDG_DATA_HOME=$HOME/.local/share/small unshare -Urm bash -c 'mount -t tmpfs -o size=1m none "$XDG_DATA_HOME" && exec "$@"' - "$T" $U bob:builder-test --full || bad=1
else
	echo "NOT TESTED: a full disk (no name spaces for users here)"
fi
exit ${bad:-0}
