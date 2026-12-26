#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Notes: whatever is done at once after a search's last letter is done to the note that was searched for, never to the one shown until then, and nothing
# that's typed is lost or goes into another note (notes-search-at-once.c). Homes, a screen and notes of its own. In the VM:
#   scripts/tests/notes-search-at-once.sh [CASE...]       APPS=FOLDER: another source tree's apps, with notes in it
#   SANITIZE=1: with the address and undefined behaviour sanitizers
set -u
S=$(cd "$(dirname "$0")/../.." && pwd) W=$(mktemp -d /var/tmp/notes-search.XXXXXX) || exit 1
X=
trap '[ -z "$X" ] || kill $X 2>/dev/null; wait 2>/dev/null; rm -rf "${W:?}"' EXIT
mkdir $W/a; cp -r "${APPS:-$S/apps}"/notes $W/a/ && rm -f $W/a/notes/*.o $W/a/notes/g4-notes
F=; [ -z "${SANITIZE:-}" ] || F="-fsanitize=address,undefined -fno-omit-frame-pointer"
export ASAN_OPTIONS=detect_leaks=0
make -s -C $W/a/notes -j2 CFLAGS="-O1 -g $F" LDFLAGS="$F" g4-notes > $W/make 2>&1 || { tail -20 $W/make; exit 1; }
P="gtk+-3.0 sqlite3 x11"
cc -std=gnu11 -O1 -g -Wall -Wextra $F -I$W/a/notes $(pkg-config --cflags $P) -o $W/test \
	$S/scripts/tests/notes-search-at-once.c $(ls $W/a/notes/*.o | grep -v '/\(main\|window\)\.o$') $(pkg-config --libs $P) -lm || exit 1
Xvfb -displayfd 3 -screen 0 1100x700x24 -nolisten tcp -noreset 3> $W/display > /dev/null 2>&1 & X=$!
for _ in $(seq 900); do [ -s $W/display ] && break; sleep .1; done
export DISPLAY=:$(cat $W/display) LC_ALL=C.UTF-8 TZ=UTC NO_AT_BRIDGE=1 GDK_BACKEND=x11 GTK_USE_PORTAL=0 DBUS_SESSION_BUS_ADDRESS=disabled:
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME WAYLAND_DISPLAY LANGUAGE
pass=0 fail=0 n=0
if [ $# = 0 ]; then
	while IFS= read -r c; do
		set -- "$@" "$c"
		# (those that begin with a search and PAUSE run twice: at once, and after a pause)
		! grep -A5 -F "CASE(\"$c\")" $S/scripts/tests/notes-search-at-once.c | grep -q 'PAUSE;' || set -- "$@" "$c, after a pause"
	done < <(sed -n 's/^\tCASE("\(.*\)").*/\1/p' $S/scripts/tests/notes-search-at-once.c)
fi
dot=iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==
for c in "$@"; do
	n=$((n + 1)); H=$W/home$n; mkdir -p $H/run $H/files; chmod 700 $H/run; echo $dot | base64 -d > $H/files/red.png
	HOME=$H XDG_RUNTIME_DIR=$H/run timeout ${LIMIT:-60} $W/test $H/files "$c" > $W/out 2> $W/err; r=$?
	odd=$(grep -aE "runtime error|AddressSanitizer|CRITICAL" $W/err | head -2 | cut -c1-200)
	[ $r -le 1 ] || odd="ended with $r ${odd:+($odd)}"
	if [ $r = 0 ] && [ -z "$odd" ]; then pass=$((pass + 1)); echo "ok   $c"; else fail=$((fail + 1)); echo "FAIL $c"; cat $W/out; [ -z "$odd" ] || echo "     $odd"; fi
	rm -rf "${H:?}"
done
echo "Notes, a search and what's done after it: $pass passed, $fail failed"
[ $fail = 0 ]
