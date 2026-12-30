#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Two fingers that scroll (kernel/patches/linux/0106), tried on a real Mac: on, and off again by itself after a minute unless
# somebody says it's good. What turns it off runs on its own, so it does so also if whoever started this is gone.
#   trial.sh look          the switch, whether this Mac's trackpad can, and the devices (anybody may)
#   trial.sh on [SECONDS]  on, for 60 seconds or as many as given (5 to 600); again: the time starts anew
#   trial.sh keep          it's good: it stays on until the Mac restarts
#   trial.sh off           off, now
#   trial.sh step N        how far fingers go for a step of a wheel: 60 as it comes, less is faster (10 to 1000)
# As root, on a Mac with the new kernel. It writes to the kernel's two files, and a note of its own in /run; nothing stays after a restart.
set -u
P=${G4_TRIAL_ROOT:-}/sys/module/adbhid/parameters NOTE=${G4_TRIAL_ROOT:-}/run/adb-trackpad-trial DEVICES=${G4_TRIAL_ROOT:-}/proc/bus/input/devices
die() { echo "trial.sh: $*" >&2; exit 1; }
number() { case "$1" in "" | *[!0-9]* | ?????*) return 1 ;; esac; [ "$1" -ge "$2" ] && [ "$1" -le "$3" ]; }
is() { [ "$(cat "$P/two_finger_scroll")" = "$1" ]; }
turn() { echo "$1" > "$P/two_finger_scroll" || die "the kernel didn't take it"; }
[ -r "$P/two_finger_scroll" ] || die "this kernel has no such switch"

case "${1:-look}" in
look)
	echo "trackpads that can: $(cat "$P/two_finger_pads"); on: $(cat "$P/two_finger_scroll"); a step: $(cat "$P/two_finger_step")"
	grep -A 4 'Name="ADB' "$DEVICES" | grep -E '^(N|P|H):'
	[ ! -e "$NOTE" ] || echo "a trial is running" ;;
on)
	s=${2:-60}; number "$s" 5 600 || die "how many seconds? 5 to 600"
	[ "$(cat "$P/two_finger_pads")" -gt 0 ] || die "this Mac's trackpad can't tell two fingers from one"
	me="$$ $(date +%s)"; (umask 077; echo "$me" > "$NOTE") || die "can't write $NOTE"
	# (first what turns it off, then on; a later "on" or "keep" changes the note, and this one lets go)
	setsid sh -c 'sleep "$1"; [ "$(cat "$2" 2>/dev/null)" = "$3" ] || exit 0; echo 0 > "$4"; rm -f "$2"' off "$s" "$NOTE" "$me" "$P/two_finger_scroll" < /dev/null > /dev/null 2>&1 &
	turn 1; sleep 2
	is Y || is 1 || { rm -f "$NOTE"; die "it's off again already: g4-settingsd set it as the account has it. Use the switch in System Settings instead"; }
	echo "on, for $s seconds" ;;
keep)
	[ -e "$NOTE" ] || die "no trial is running: it's $(cat "$P/two_finger_scroll")"
	rm -f "$NOTE"; is Y || is 1 || die "it was off already"
	echo "on until the Mac restarts" ;;
off)
	rm -f "$NOTE"; turn 0; echo "off" ;;
step)
	number "${2:-}" 10 1000 || die "how far? 10 to 1000"
	echo "$2" > "$P/two_finger_step" || die "the kernel didn't take it"; echo "a step: $(cat "$P/two_finger_step")" ;;
*)
	sed -n '5,9s/^# *//p' "$0"; exit 2 ;;
esac
