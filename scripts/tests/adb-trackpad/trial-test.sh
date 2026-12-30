#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# trial.sh on a pretend Mac: does it always turn off what it turned on?       trial-test.sh   (anywhere with setsid; half a minute)
set -u
HERE=$(cd "$(dirname "$0")" && pwd); export G4_TRIAL_ROOT; G4_TRIAL_ROOT=$(mktemp -d "${TMPDIR:-/var/tmp}/trial.XXXXXX") || exit 1; trap 'rm -rf "$G4_TRIAL_ROOT"' EXIT
P=$G4_TRIAL_ROOT/sys/module/adbhid/parameters bad=0
t() { sh "$HERE/trial.sh" "$@" 2>&1; }
is() { local what=$1; shift; if "$@"; then echo "ok   $what"; else echo "FAIL $what: $(cat "$P/two_finger_scroll" 2>/dev/null)"; bad=$((bad + 1)); fi; }
now() { case "$(cat "$P/two_finger_scroll")" in Y | 1) [ "$1" = on ] ;; *) [ "$1" = off ] ;; esac; }
no() { ! t "$@" > /dev/null; }
is "a kernel without the switch: refused" no on
mkdir -p "$P" "$G4_TRIAL_ROOT/run" "$G4_TRIAL_ROOT/proc/bus/input"; echo 0 > "$P/two_finger_pads"; echo N > "$P/two_finger_scroll"; echo 60 > "$P/two_finger_step"
printf 'I: Bus=0017\nN: Name="ADB mouse"\nP: Phys=adb3:3.04/input\nS: Sysfs=\nU: Uniq=\nH: Handlers=mouse0 event2\n\n' > "$G4_TRIAL_ROOT/proc/bus/input/devices"
is "a trackpad that can't: refused" no on; is "... and nothing written" now off
echo 1 > "$P/two_finger_pads"
is "look says what there is" grep -q "trackpads that can: 1; on: N; a step: 60" <(t look)
for s in 4 601 x 1e2 -5 99999; do is "$s seconds: refused" no on "$s"; done; is "... and nothing written" now off
t on 5 > /dev/null; is "on" now on; sleep 5; is "off by itself" now off; is "... and no trial left" no keep
t on 5 > /dev/null; t keep > /dev/null; sleep 5; is "kept: still on" now on; t off > /dev/null; is "off at once" now off
t on 5 > /dev/null; sleep 1; t on 9 > /dev/null; sleep 3; is "on again meanwhile: the first one lets go" now on; sleep 6; is "... and the second turns it off" now off
t on 5 > /dev/null; t off > /dev/null; is "off before its time" now off
bash -c "sh '$HERE/trial.sh' on 5 > /dev/null; kill -KILL \$\$" 2> /dev/null; is "whoever started it is gone: on" now on; sleep 5; is "... and off by itself all the same" now off
(sleep 1; echo N > "$P/two_finger_scroll") & is "something else turned it off: it says so" grep -q "System Settings" <(t on 5); wait
t step 40 > /dev/null; is "a step of 40" grep -qx 40 "$P/two_finger_step"; is "a step of 5: refused" no step 5; is "anything else: refused" no maybe
echo "$bad failed"; [ $bad = 0 ]
