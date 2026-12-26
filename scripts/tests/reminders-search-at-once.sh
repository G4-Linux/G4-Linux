#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Reminders: whatever is done at once after a search's last letter is done to one that was found or to none, never to the one chosen until then, and
# nothing that's typed is lost (reminders-search-at-once.c). Homes, a screen and reminders of its own. In the VM:
#   scripts/tests/reminders-search-at-once.sh [CASE...]       APPS=FOLDER: another source tree's apps, with reminders in it
#   SANITIZE=1: with the address and undefined behaviour sanitizers
set -u
S=$(cd "$(dirname "$0")/../.." && pwd) W=$(mktemp -d /var/tmp/reminders-search.XXXXXX) || exit 1
X=
trap '[ -z "$X" ] || kill $X 2>/dev/null; wait 2>/dev/null; rm -rf "${W:?}"' EXIT
mkdir $W/a; cp -r "${APPS:-$S/apps}"/reminders $W/a/ && rm -f $W/a/reminders/*.[oa] $W/a/reminders/g4-reminders
F=; [ -z "${SANITIZE:-}" ] || F="-fsanitize=address,undefined -fno-omit-frame-pointer"
export ASAN_OPTIONS=detect_leaks=0
make -s -C $W/a/reminders -j2 CFLAGS="-O1 -g $F" LDFLAGS="$F" g4-reminders > $W/make 2>&1 || { tail -20 $W/make; exit 1; }
P="gtk+-3.0 libical x11"
cc -std=gnu11 -O1 -g -Wall -Wextra $F -I$W/a/reminders $(pkg-config --cflags $P) -o $W/test \
	$S/scripts/tests/reminders-search-at-once.c $(ls $W/a/reminders/*.o | grep -v '/\(main\|window\)\.o$') $(pkg-config --libs $P) -lm || exit 1
Xvfb -displayfd 3 -screen 0 1100x700x24 -nolisten tcp -noreset 3> $W/display > /dev/null 2>&1 & X=$!
for _ in $(seq 900); do [ -s $W/display ] && break; sleep .1; done
export DISPLAY=:$(cat $W/display) LC_ALL=C.UTF-8 TZ=UTC NO_AT_BRIDGE=1 GDK_BACKEND=x11 GTK_USE_PORTAL=0 DBUS_SESSION_BUS_ADDRESS=disabled:
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME WAYLAND_DISPLAY LANGUAGE
pass=0 fail=0 n=0
if [ $# = 0 ]; then
	while IFS= read -r c; do
		set -- "$@" "$c"
		# (those that begin with a search and PAUSE run twice: at once, and after a pause)
		! grep -A5 -F "CASE(\"$c\")" $S/scripts/tests/reminders-search-at-once.c | grep -q 'PAUSE;' || set -- "$@" "$c, after a pause"
	done < <(sed -n 's/^\tCASE("\(.*\)").*/\1/p' $S/scripts/tests/reminders-search-at-once.c)
fi
for c in "$@"; do
	n=$((n + 1)); H=$W/home$n; mkdir -p $H/run; chmod 700 $H/run
	HOME=$H XDG_RUNTIME_DIR=$H/run timeout ${LIMIT:-60} $W/test "$c" > $W/out 2> $W/err; r=$?
	odd=$(grep -aE "runtime error|AddressSanitizer|CRITICAL" $W/err | head -2 | cut -c1-200)
	[ $r -le 1 ] || odd="ended with $r ${odd:+($odd)}"
	if [ $r = 0 ] && [ -z "$odd" ]; then pass=$((pass + 1)); echo "ok   $c"; else fail=$((fail + 1)); echo "FAIL $c"; cat $W/out; [ -z "$odd" ] || echo "     $odd"; fi
	rm -rf "${H:?}"
done
echo "Reminders, a search and what's done after it: $pass passed, $fail failed"
[ $fail = 0 ]
