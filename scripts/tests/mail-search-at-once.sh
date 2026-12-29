#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Mail: whatever is done at once after a search's last letter is done to what was found, never to the message chosen before; and a message that's
# clicked after the last letter is the one meant (mail-search-at-once.c). And the arrow keys, Home and End move through the list. Homes, a screen and letters of its own; no server is reached. In the VM:
#   scripts/tests/mail-search-at-once.sh [CASE...]       APPS=FOLDER: another source tree's apps, with mail and keychain in it
#   SANITIZE=1: with the address and undefined behaviour sanitizers
set -u
S=$(cd "$(dirname "$0")/../.." && pwd) W=$(mktemp -d /var/tmp/mail-search.XXXXXX) || exit 1
X=
trap '[ -z "$X" ] || kill $X 2>/dev/null; wait 2>/dev/null; rm -rf "${W:?}"' EXIT
mkdir $W/apps; cp -r "${APPS:-$S/apps}"/{mail,keychain} $W/apps/ && rm -f $W/apps/mail/*.o $W/apps/mail/g4-mail
F=; [ -z "${SANITIZE:-}" ] || F="-fsanitize=address,undefined -fno-omit-frame-pointer"
export ASAN_OPTIONS=detect_leaks=0
cd $W/apps/mail || exit 1
make -s -j4 WEBKIT=0 CFLAGS="-O1 -g $F" LDFLAGS="$F" g4-mail > $W/make 2>&1 || { tail -20 $W/make; exit 1; }
P="gtk+-3.0 x11 gio-2.0 sqlite3 openssl libcurl"
C="cc -std=gnu11 -O1 -g -Wall -Wextra $F -I. -I../keychain -DHAVE_KEYCHAIN -DMAIL_OAUTH_CONF=\"/nowhere\" $(pkg-config --cflags $P)"
$C -Dmain=mail_main -c -o main-test.o main.c &&
$C -o $W/test $S/scripts/tests/mail-search-at-once.c $(ls *.o | grep -vE '^(main|window|test|bar-test)\.o$') $(pkg-config --libs $P) -Wl,--wrap=viewer_print -lm || exit 1
Xvfb -displayfd 5 -screen 0 1100x700x24 -nolisten tcp -noreset 5> $W/display > /dev/null 2>&1 & X=$!
for _ in $(seq 900); do [ -s $W/display ] && break; sleep .1; done
export DISPLAY=:$(cat $W/display) GDK_BACKEND=x11 NO_AT_BRIDGE=1 LC_ALL=C.UTF-8 TZ=Pacific/Auckland GTK_USE_PORTAL=0 G4_MAIL_NO_UNIQUE=1
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME WAYLAND_DISPLAY DBUS_SESSION_BUS_ADDRESS LANGUAGE
pass=0 fail=0 n=0
[ $# -gt 0 ] || { mapfile -t all < <(sed -n 's/^\tCASE("\(.*\)").*/\1/p' $S/scripts/tests/mail-search-at-once.c); set -- "${all[@]}"; }
for c in "$@"; do
	n=$((n + 1)); H=$W/home$n; mkdir -p -m 700 $H/run
	HOME=$H XDG_RUNTIME_DIR=$H/run timeout -k 3 ${LIMIT:-60} unshare -Urnpf --kill-child --mount-proc \
		bash -c 'ip link set lo up; dbus-run-session -- "$@"' x $W/test "$c" > $W/out 2> $W/err; r=$?
	odd=$(grep -aE "runtime error|AddressSanitizer|CRITICAL" $W/err | head -2 | cut -c1-200)
	[ $r -le 1 ] || odd="ended with $r ${odd:+($odd)}"
	if [ $r = 0 ] && [ -z "$odd" ]; then pass=$((pass + 1)); echo "ok   $c"; else fail=$((fail + 1)); echo "FAIL $c"; cat $W/out; [ -z "$odd" ] || echo "     $odd"; fi
	rm -rf "${H:?}"
done
echo "Mail, at once after a search: $pass passed, $fail failed"
[ $fail = 0 ]
