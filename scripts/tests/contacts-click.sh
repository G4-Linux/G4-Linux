#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Contacts: a click that comes while the list of people is made again belongs to who was under the mouse, and a card that's saved doesn't have the
# list made again a second later. And whoever is dragged to a group is the one that goes into it (contacts-click.c). Homes, a screen and people
# of its own, no server. In the VM:
#   scripts/tests/contacts-click.sh [CASE...]       APPS=FOLDER: another source tree's apps, with contacts, dav and keychain in it
#   SANITIZE=1: with the address and undefined behaviour sanitizers
set -u
S=$(cd "$(dirname "$0")/../.." && pwd) W=$(mktemp -d /var/tmp/contacts-click.XXXXXX) || exit 1
X=
trap '[ -z "$X" ] || kill $X 2>/dev/null; wait 2>/dev/null; rm -rf "${W:?}"' EXIT
mkdir $W/a; cp -r "${APPS:-$S/apps}"/{contacts,dav,keychain} $W/a/ && rm -f $W/a/contacts/*.o $W/a/contacts/g4-contacts
F=; [ -z "${SANITIZE:-}" ] || F="-fsanitize=address,undefined -fno-omit-frame-pointer"
export ASAN_OPTIONS=detect_leaks=0
make -s -C $W/a/contacts -j2 CFLAGS="-O1 -g $F" LDFLAGS="$F" g4-contacts > $W/make 2>&1 || { tail -20 $W/make; exit 1; }
P="gtk+-3.0 libsoup-3.0 libxml-2.0 x11"; ! pkg-config --exists libsecret-1 || P="$P libsecret-1"
cc -std=gnu11 -O1 -g -Wall -Wextra $F -DHAVE_KEYCHAIN -I$W/a/contacts -I$W/a/keychain $(pkg-config --cflags $P) -o $W/test $S/scripts/tests/contacts-click.c \
	$(ls $W/a/contacts/*.o | grep -v '/\(main\|window\)\.o$') $(pkg-config --libs $P) -lm || exit 1
Xvfb -displayfd 3 -screen 0 1100x700x24 -nolisten tcp -noreset 3> $W/display > /dev/null 2>&1 & X=$!
for _ in $(seq 900); do [ -s $W/display ] && break; sleep .1; done
export DISPLAY=:$(cat $W/display) LC_ALL=C.UTF-8 NO_AT_BRIDGE=1 GDK_BACKEND=x11 GTK_USE_PORTAL=0 DBUS_SESSION_BUS_ADDRESS=disabled:
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME WAYLAND_DISPLAY LANGUAGE
pass=0 fail=0 n=0
[ $# -gt 0 ] || { mapfile -t all < <(sed -n 's/^\tCASE("\(.*\)").*/\1/p' $S/scripts/tests/contacts-click.c); set -- "${all[@]}"; }
for many in ${MANY:-20 60}; do for c in "$@"; do        # (a short list is filled at once, a long one as it's seen: g4rows.h)
	n=$((n + 1)); H=$W/home$n B=$W/home$n/.local/share/g4linux/contacts/home; mkdir -p $B $H/run; chmod 700 $H/run; echo Home > $B/displayname
	for i in $(seq -w 1 $many); do printf "BEGIN:VCARD\r\nVERSION:3.0\r\nUID:p0$i\r\nN:Person0$i;Robin;;;\r\nFN:Robin Person0$i\r\nEND:VCARD\r\n" > $B/p0$i.vcf; done
	HOME=$H XDG_RUNTIME_DIR=$H/run timeout ${LIMIT:-60} $W/test $B "$c" > $W/out 2> $W/err; r=$?
	odd=$(grep -aE "runtime error|AddressSanitizer|CRITICAL" $W/err | head -2 | cut -c1-200)
	[ $r -le 1 ] || odd="ended with $r ${odd:+($odd)}"
	if [ $r = 0 ] && [ -z "$odd" ]; then pass=$((pass + 1)); echo "ok   $many people: $c"; else fail=$((fail + 1)); echo "FAIL $many people: $c"; cat $W/out; [ -z "$odd" ] || echo "     $odd"; fi
	rm -rf "${H:?}"
done; done
echo "Contacts, a click while the list is made again: $pass passed, $fail failed"
[ $fail = 0 ]
