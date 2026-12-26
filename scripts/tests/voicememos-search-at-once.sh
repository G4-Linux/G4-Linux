#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Voice Memos: whatever is done at once after a search's last letter is done to what was found, never to the recording shown before; and one that's
# clicked after the last letter is the one meant (voicememos-search-at-once.c). Homes and a screen of its own; no sound card is needed. In the VM:
#   scripts/tests/voicememos-search-at-once.sh [CASE...]       APPS=FOLDER: another source tree's apps, with voicememos in it
#   SANITIZE=1: with the address and undefined behaviour sanitizers
set -u
S=$(cd "$(dirname "$0")/../.." && pwd) W=$(mktemp -d /var/tmp/voicememos-search.XXXXXX) || exit 1
X=
trap '[ -z "$X" ] || kill $X 2>/dev/null; wait 2>/dev/null; rm -rf "${W:?}"' EXIT
F=; [ -z "${SANITIZE:-}" ] || F="-fsanitize=address,undefined -fno-omit-frame-pointer"
export ASAN_OPTIONS=detect_leaks=0
A=$(cd "${APPS:-$S/apps}/voicememos" && pwd) || exit 1
cc -std=gnu11 -O1 -g -Wall -Wextra $F -I"$A" -o $W/test $S/scripts/tests/voicememos-search-at-once.c "$A/memos.c" $(pkg-config --cflags --libs gtk+-3.0 x11) -lm || exit 1
Xvfb -displayfd 5 -screen 0 1100x700x24 -nolisten tcp -noreset 5> $W/display > /dev/null 2>&1 & X=$!
for _ in $(seq 900); do [ -s $W/display ] && break; sleep .1; done
export DISPLAY=:$(cat $W/display) GDK_BACKEND=x11 NO_AT_BRIDGE=1 LC_ALL=C.UTF-8 TZ=Pacific/Auckland GTK_USE_PORTAL=0
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME XDG_MUSIC_DIR WAYLAND_DISPLAY DBUS_SESSION_BUS_ADDRESS LANGUAGE
pass=0 fail=0 n=0
[ $# -gt 0 ] || { mapfile -t all < <(sed -n 's/^\tCASE("\(.*\)").*/\1/p' $S/scripts/tests/voicememos-search-at-once.c); set -- "${all[@]}"; }
for c in "$@"; do
	n=$((n + 1)); H=$W/home$n M="$W/home$n/Music/Voice Memos"; mkdir -p -m 700 $H/run "$M"; t=1797000400
	for m in Alpha "Bravo wharf" Charlie "Delta wharfs"; do echo "$m" > "$M/$m.opus"; touch -d @$t "$M/$m.opus"; t=$((t - 100)); done
	HOME=$H XDG_RUNTIME_DIR=$H/run timeout -k 3 ${LIMIT:-60} unshare -Urnpf --kill-child --mount-proc \
		bash -c 'ip link set lo up; dbus-run-session -- "$@"' x $W/test "$c" > $W/out 2> $W/err; r=$?
	odd=$(grep -aE "runtime error|AddressSanitizer|CRITICAL" $W/err | head -2 | cut -c1-200)
	[ $r -le 1 ] || odd="ended with $r ${odd:+($odd)}"
	if [ $r = 0 ] && [ -z "$odd" ]; then pass=$((pass + 1)); echo "ok   $c"; else fail=$((fail + 1)); echo "FAIL $c"; cat $W/out; [ -z "$odd" ] || echo "     $odd"; fi
	rm -rf "${H:?}"
done
echo "Voice Memos, at once after a search: $pass passed, $fail failed"
[ $fail = 0 ]
