#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Passwords: whatever is done at once after a search's last letter is done to what was found, never to the one chosen before; and one that's clicked
# after the last letter is the one meant (passwords-search-at-once.c). Homes, a screen and a keychain of its own. In the VM:
#   scripts/tests/passwords-search-at-once.sh [CASE...]       APPS=FOLDER: another source tree's apps, with passwords and keychain in it
#   SANITIZE=1: with the address and undefined behaviour sanitizers
set -u
S=$(cd "$(dirname "$0")/../.." && pwd) W=$(mktemp -d /var/tmp/passwords-search.XXXXXX) || exit 1
X=
trap '[ -z "$X" ] || kill $X 2>/dev/null; wait 2>/dev/null; rm -rf "${W:?}"' EXIT
mkdir $W/apps; cp -r "${APPS:-$S/apps}"/{passwords,keychain} $W/apps/
F=; [ -z "${SANITIZE:-}" ] || F="-fsanitize=address,undefined -fno-omit-frame-pointer"
export ASAN_OPTIONS=detect_leaks=0
make -s -C $W/apps/keychain > $W/make 2>&1 || { tail -20 $W/make; exit 1; }
cd $W/apps/passwords || exit 1
cc -std=gnu11 -O1 -g -Wall -Wextra $F -I. -I../keychain -DLOCK_AUTH='"/bin/false"' -Dmain=passwords_main $(pkg-config --cflags gtk+-3.0) \
	-o $W/test $S/scripts/tests/passwords-search-at-once.c ../keychain/kc-client.c $(pkg-config --libs gtk+-3.0) || exit 1
cat > $W/session <<'E'
printf right | $1/apps/keychain/g4-keychaind --login > /dev/null 2>&1 &
for _ in $(seq 100); do [ "$($1/apps/keychain/g4-keychain status 2>/dev/null)" = unlocked ] && break; sleep .1; done
k() { printf secret | $1/apps/keychain/g4-keychain set $2 $3 $4@example.org $3; }
k $1 password Alpha mere; k $1 password Bravo-wharf hone; k $1 password Charlie aroha; k $1 web https://Delta-wharfs tane
$1/test "$2"
E
Xvfb -displayfd 5 -screen 0 1100x700x24 -nolisten tcp -noreset 5> $W/display > /dev/null 2>&1 & X=$!
for _ in $(seq 900); do [ -s $W/display ] && break; sleep .1; done
export DISPLAY=:$(cat $W/display) GDK_BACKEND=x11 NO_AT_BRIDGE=1 LC_ALL=C.UTF-8 TZ=Pacific/Auckland GTK_USE_PORTAL=0
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME WAYLAND_DISPLAY DBUS_SESSION_BUS_ADDRESS LANGUAGE
pass=0 fail=0 n=0
[ $# -gt 0 ] || { mapfile -t all < <(sed -n 's/^\tCASE("\(.*\)").*/\1/p' $S/scripts/tests/passwords-search-at-once.c); set -- "${all[@]}"; }
for c in "$@"; do
	n=$((n + 1)); H=$W/home$n; mkdir -p -m 700 $H/run
	HOME=$H XDG_RUNTIME_DIR=$H/run timeout -k 3 ${LIMIT:-60} unshare -Urnpf --kill-child --mount-proc \
		bash -c 'ip link set lo up; dbus-run-session -- bash "$@"' x $W/session $W "$c" > $W/out 2> $W/err; r=$?
	odd=$(grep -aE "runtime error|AddressSanitizer|CRITICAL" $W/err | head -2 | cut -c1-200)
	[ $r -le 1 ] || odd="ended with $r ${odd:+($odd)}"
	if [ $r = 0 ] && [ -z "$odd" ]; then pass=$((pass + 1)); echo "ok   $c"; else fail=$((fail + 1)); echo "FAIL $c"; cat $W/out; [ -z "$odd" ] || echo "     $odd"; fi
	rm -rf "${H:?}"
done
echo "Passwords, at once after a search: $pass passed, $fail failed"
[ $fail = 0 ]
