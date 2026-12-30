#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Energy Saver's "Automatic" (shell/g4-power.c, shell/power-speed.h). First the rules on loads of every shape, in a model of a
# 12-inch PowerBook and of a 7447A, against the rules they replaced; then g4-power itself with a pretend processor and load.
# Runs on Linux, as anyone, in a minute: scripts/tests/power-speed.sh
set -u
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; T=$(mktemp -d); P=; L=
trap 'kill $P $L 2>/dev/null; rm -rf "${T:?}"' EXIT
fail=0
ok() { if [ "$1" = 0 ]; then echo "ok    $2"; else echo "FAIL  $2"; fail=1; fi; }
${CC:-gcc} -O2 -Wall -Wextra -Werror -o "$T/rules" "$ROOT/scripts/tests/power-speed.c" && "$T/rules"; ok $? "the rules, in the model"

F="$T/freq"; mkdir "$F"; echo 765000 > "$F/cpuinfo_min_freq"; echo 998000 > "$F/cpuinfo_max_freq"; echo userspace > "$F/scaling_governor"
printf 998000 > "$F/scaling_setspeed"; ln -s scaling_setspeed "$F/scaling_cur_freq"; echo 2 > "$T/busy"
${CC:-gcc} -O2 -Wall -Wextra -Werror -DCONF="\"$T/energy\"" -DSTATE="\"$T/state\"" -DCPUFREQ="\"$F\"" -DLOAD="\"$T/stat\"" -o "$T/g4-power" "$ROOT/shell/g4-power.c" -lm; ok $? "g4-power builds without a warning"
# the pretend /proc/stat: as busy as $T/busy says, in hundredths
python3 - "$T" <<'PY' &
import os, sys, time
t = sys.argv[1]; busy = idle = 100.0; last = time.monotonic()
while True:
    try: b = int(open(t + "/busy").read() or 0)
    except ValueError: b = 0
    n = time.monotonic(); d = (n - last) * 100; last = n; busy += d * b / 100; idle += d * (100 - b) / 100
    open(t + "/stat.new", "w").write("cpu  %d 0 0 %d 0 0 0 0 0 0\n" % (busy, idle)); os.rename(t + "/stat.new", t + "/stat"); time.sleep(0.01)
PY
L=$!; sleep 0.5
now() { local u; read -r u _ < /proc/uptime; echo $((10#${u/./} * 10)); }      # (by the clock that g4-power itself goes by: in a virtual machine the other one can go slower)
until_() { local a; a=$(now); while [ "$(cat "$1")" != "$2" ] && [ $(($(now) - a)) -lt "$3" ]; do sleep 0.02; done; echo $(($(now) - a)); }
"$T/g4-power" & P=$!
d=$(until_ "$F/scaling_cur_freq" 765000 36000); [ "$d" -ge 28800 ] && [ "$d" -le 32500 ]; ok $? "at rest, down after 30 quiet seconds on the power adapter ($d ms)     (this computer has no battery, or its adapter is in)"
sleep 1.2; a=$(stat -c %i "$T/state"); sleep 2.2; [ "$a" = "$(stat -c %i "$T/state")" ]; ok $? "the note for the menu bar isn't written again when nothing changed"
grep -q "^cpu_mhz=765" "$T/state"; ok $? "and says 765 MHz"
echo 100 > "$T/busy"; d=$(until_ "$F/scaling_cur_freq" 998000 3000); [ "$d" -le 1300 ]; ok $? "busy without a key: up within a second and a bit ($d ms)"
printf 'adapter = reduced\nbattery = reduced\n' > "$T/energy.new"; mv "$T/energy.new" "$T/energy"; d=$(until_ "$F/scaling_governor" powersave 3000); [ "$d" -le 1300 ]; ok $? "a setting saved is taken up within a second ($d ms)"
kill $P; a=$(now); wait $P; r=$?; d=$(($(now) - a)); [ $r = 0 ] && [ "$d" -le 1100 ] && [ ! -e "$T/state" ]; ok $? "it ends when it's asked to, and takes its note along ($d ms)"; P=
[ "$fail" = 0 ] && echo "power-speed: all passed"
exit "$fail"
