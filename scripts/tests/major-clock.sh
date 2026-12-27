#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A major update on a Mac with an empty clock battery (installer/g4-major): the clock starts in 1970 and jumps to today once the
# network is there. The new system still gets its whole time to reach the login window, and the previous one all its days.
# The tool's own functions, with a pretend clock: nothing is waited for, and nothing outside a folder in /tmp is touched.
#   scripts/tests/major-clock.sh [G4-MAJOR]          (bash 4 or later; a second)
cd "$(dirname "$0")/../.." || exit 1
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; pass=0 fail=0
sed '/^case "${1:-}" in$/,$d' "${1:-installer/g4-major}" > "$T/tool"; . "$T/tool"; set +e
STATE=$T/state SNAP=$T/previous PROGRESS=$T/progress LOG=$T/log GRACE_DAYS=14 WATCH_SECONDS=900; export G4_UPTIME=$T/up
TODAY=1820000000
# the pretend Mac: a clock that's set after $JUMP seconds, a login window after $WINDOW
up() { local u; read -r u _ < "$G4_UPTIME"; echo "$u"; }
sleep() { echo "$(( $(up) + $1 )) 0" > "$G4_UPTIME"; }
date() { case "$1" in +%s) if [ "$(up)" -ge "$JUMP" ]; then echo $((TODAY + $(up))); else up; fi ;; *) echo "(a time)" ;; esac; }
desktop_up() { [ "$(up)" -ge "$WINDOW" ]; }
health() { return 0; }; need_root() { :; }; spare_free() { :; }; grub_menu() { :; }; who() { :; }; pgrep() { return 1; }; sync() { :; }
reboot() { echo reboot >> "$T/reboots"; }; forget_now() { rm -rf "$SNAP"; }
mac() { rm -rf "$T/state" "$T/reboots" "$T/log"; mkdir -p "$SNAP"; echo "20 0" > "$G4_UPTIME"; JUMP=$1 WINDOW=$2; load; shift 2; put "$@"; }
is() { load; [ "$(get "$1")" = "$2" ]; }
ok() { if [ "$1" = 0 ]; then echo "ok   $2"; pass=$((pass + 1)); else echo "FAIL $2 (up $(up) s; $(tr '\n' ' ' < "$STATE/state"))"; fail=$((fail + 1)); fi; }
set_day() { load; [ "$(get confirmed 0)" -ge $TODAY ]; }

mac 0 200 state=trial trial=1;           (watch); is state confirmed && [ ! -e "$T/reboots" ];  ok $? "the clock is right all along: confirmed at the login window"
mac 60 200 state=trial trial=1;          (watch); is state confirmed && [ ! -e "$T/reboots" ];  ok $? "it jumps before the login window is there: no restart"
mac 100000000 200 state=trial trial=1;   (watch); is state confirmed && [ ! -e "$T/reboots" ];  ok $? "it's never set: confirmed all the same"
mac 60 5000 state=trial trial=1;         (watch); is state trial && [ -s "$T/reboots" ] && [ "$(up)" -ge 900 ]; ok $? "no login window: the next way, but only after its 15 minutes"
mac 600 200 state=trial trial=1;         (watch); is state confirmed && set_day;                ok $? "confirmed in 1970: its days begin when the clock is set"
mac 60 0 state=confirmed confirmed=300;  (count_days); set_day && [ -d "$SNAP" ];               ok $? "...or at a later start, and the previous system is still there"
mac 60 0 state=confirmed confirmed=$((TODAY - 15 * 86400)); (count_days); [ ! -d "$SNAP" ];      ok $? "after its days it goes, once the clock is set"
mac 60 0 state=confirmed confirmed=$((TODAY - 13 * 86400)); (count_days); [ -d "$SNAP" ];        ok $? "...and not before"
mac 100000000 0 state=confirmed confirmed=$((TODAY - 15 * 86400)); (count_days); [ -d "$SNAP" ] && [ "$(up)" -lt 4000 ]; ok $? "no clock at all: nothing goes, and the wait ends after an hour"
echo "$pass passed, $fail failed"; [ $fail = 0 ]
