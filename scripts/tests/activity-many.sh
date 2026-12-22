#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Activity Monitor when a program has run wild: 1,500 processes more than usual, and the usual limit of
# 1,024 open files. It opens, lists them all, and keeps only a few files open.
#   scripts/tests/isolate.sh scripts/tests/activity-many.sh     (in the VM; nobody else's processes seen)
set -u
[ "${G4_ISOLATED:-}" = 1 ] || { echo "run it in scripts/tests/isolate.sh"; exit 2; }
R=$(cd "$(dirname "$0")/../.." && pwd); mkdir -p "$HOME/work"; T=$(mktemp -d "$HOME/work/activity-many.XXXXXX"); f=0
ok() { if eval "$2"; then echo "PASS  $1"; else echo "FAIL  $1"; f=$((f+1)); fi; }
cp -a "$R/apps/activity" "$T/src"; make -s -C "$T/src" CFLAGS="${CFLAGS_EXTRA:--O2 -g}" LDFLAGS="${CFLAGS_EXTRA:-}" g4-activity > "$T/build.log" 2>&1 || { tail "$T/build.log"; exit 1; }
mkdir -p "$T/home"; export HOME=$T/home DISPLAY=:9 NO_AT_BRIDGE=1 G4_ACTIVITY_DEBUG=1 G4_ACTIVITY_NO_UNIQUE=1
Xvfb :9 -screen 0 1024x768x24 -nolisten tcp > /dev/null 2>&1 &
for i in $(seq 100); do xdotool getdisplaygeometry > /dev/null 2>&1 && break; sleep .2; done
S=(); for i in $(seq 1500); do sleep 9999 & S+=($!); done
ulimit -Sn 1024
"$T/src/g4-activity" --bench 20 | tee "$T/bench"
"$T/src/g4-activity" > "$T/log" 2>&1 & A=$!
for i in $(seq 200); do kill -0 $A 2> /dev/null || break; grep -q "^cost" "$T/log" && break; sleep .3; done
kill -USR1 $A 2> /dev/null; sleep 2
ok "it opens, and is still there after a few samples" 'kill -0 $A 2> /dev/null'
ok "every one of them is counted" '[ "$(sed -n "s/.*rows=\([0-9]*\).*/\1/p" "$T/log" | tail -1)" -ge 1500 ]'
n=$(ls /proc/$A/fd 2> /dev/null | wc -l); ok "files it holds open: $n" '[ $n -gt 0 ] && [ $n -lt 250 ]'
import -window root "$T/shot.png" 2> /dev/null
kill "${S[@]}"; wait "${S[@]}" 2> /dev/null
for i in $(seq 60); do kill -USR1 $A 2> /dev/null; sleep .5; [ "$(sed -n "s/.*rows=\([0-9]*\).*/\1/p" "$T/log" | tail -1)" -lt 1500 ] 2> /dev/null && break; done
ok "they end: they leave the list" '[ "$(sed -n "s/.*rows=\([0-9]*\).*/\1/p" "$T/log" | tail -1)" -lt 1500 ]'
ok "nothing it had to complain of" 'kill -0 $A && ! grep -qE "ERROR|CRITICAL|WARNING|runtime error|Too many" "$T/log"'
kill $A; echo "$([ $f = 0 ] && echo all passed || echo "$f failed")   ($T)"
exit $((f > 0))
