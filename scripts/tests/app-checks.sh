# SPDX-License-Identifier: GPL-2.0-or-later
# Sourced by the same tests: checks that wait for a result, not for a time, so that a busy machine makes them slower, not
# wrong. S, for key, click, visible and running, is the app's own script (photos-app.sh...). With G4_TEST_WORDS=xx Photos'
# and Videos' run in a made-up language, every word of the app in [brackets] (app-brackets.py): what still goes by the
# English words fails there.
pass=0 fail=0
WAIT=${WAIT:-90}         # seconds a result may take
yes() { if [ "$1" = 0 ]; then echo "PASS  $2"; pass=$((pass + 1)); else echo "FAIL  $2"; fail=$((fail + 1)); fi; }
until_true() {           # COMMAND [SECONDS]: 0 as soon as it's true
	local end=$((SECONDS + ${2:-$WAIT}))
	until eval "$1"; do [ $SECONDS -ge $end ] && return 1; sleep .3; done
}
check() { until_true "$2"; yes $? "$1"; }         # WORDS COMMAND: true before long
now() { eval "$2"; yes $? "$1"; }                 # WORDS COMMAND: true at this moment
key() { $S x xdotool key --clearmodifiers "$1"; $S settled; shift; [ $# = 0 ] || key "$@"; }
click() { $S x xdotool mousemove "$1" "$2" click "${3:-1}"; $S settled; }
visible() { $S x xdotool search --onlyvisible --name "^\[*$1\]*\$" > /dev/null 2>&1; }     # a window of this name
in_language() {          # APP: from now on in the language asked for, if one is
	[ "${G4_TEST_WORDS:-}" = xx ] || return 0
	python3 -B languages/g4tr.py extract "$T/xx.pot" "apps/$1" > "$T/xx.log" 2>&1 &&
		python3 -B scripts/tests/app-brackets.py "$T/xx.pot" "$T/xx.po" &&
		python3 -B languages/g4tr.py compile "$T/xx.po" "$T/loc/xx/LC_MESSAGES/g4linux.mo" >> "$T/xx.log" 2>&1 || { cat "$T/xx.log"; exit 1; }
	export G4_LOCALEDIR=$T/loc LANGUAGE=xx
	echo "(in a made-up language, every word in brackets)"
}
running() { [ -n "$($S pid)" ]; }
# What a process has used: "TICKS SWITCHES", all its threads.
used() {
	echo "$(awk '{print $14 + $15}' "/proc/$1/stat") $(cat /proc/$1/task/*/status 2> /dev/null | awk '/^voluntary_ctxt_switches/ {n += $2} END {print n}')"
}
