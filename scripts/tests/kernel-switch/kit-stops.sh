#!/bin/bash
# kit-stops.sh: in the VM: does kit.sh stop what it started, whatever happens? It's started as on a Mac: as root, detached, its programs as
# another user. The programs are stand-ins that ignore SIGTERM, leave a child in a session of its own, and run for as long as they're told.
# Looks at the programs' own process IDs. About two and a half minutes, nearly all of it waiting.
set -u
H=$(cd "$(dirname "$0")" && pwd); R=$(mktemp -d /var/tmp/kswitch-stops.XXXXXX); bad=0
cp "$H/kit.sh" "$R/run.sh"; chmod 755 "$R" "$R/run.sh"; mkdir "$R/sensors"; echo 45 > "$R/sensors/sensor1_temperature"; cd "$R" || exit 2
cat > stand.c <<'C'
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
int main(int c, char **v) { int s = getenv("STAND") ? atoi(getenv("STAND")) : 3; (void)c; signal(SIGTERM, SIG_IGN); if (fork() == 0) setsid(); printf("stand-in %s %d for %d s\n", v[0], getpid(), s); fflush(stdout); sleep(s); return 0; }
C
gcc -O1 -o stress stand.c && for p in swtime fresh forks; do cp stress $p; done; rm stand.c
left() { sudo -n ls -l /proc/[0-9]*/exe 2>/dev/null | grep -c " $R/"; }
as() { sudo -n env STAND="$1" LIMIT="$2" SENSORS="$R/sensors" setsid -f nohup "$R/run.sh" "$3" "${4:-3}" > /dev/null 2>&1; }
until_done() { for i in $(seq "$1"); do sleep 1; grep -q '^== done\|^GUARD: left' out.txt 2>/dev/null && break; done; sleep 3; }
is() { # NAME PATTERN: in out.txt, and nothing left
	l=$(left); if grep -q "$2" out.txt && [ "$l" = 0 ] && [ ! -e pid ]; then echo "ok: $1"; else echo "BAD: $1 (left running: $l)"; tail -n 8 out.txt; bad=1; fi; }
as 3 100 all; until_done 60; is "runs through" "all of the kit's programs are gone"
as 300 10 stress; until_done 60; is "longer than the guard's limit" "GUARD: longer than 10 s"
as 300 100 stress; sleep 6; [ "$(left)" -ge 2 ] || { echo "BAD: nothing was running"; bad=1; }
sudo -n kill -KILL "$(cat pid)"; until_done 40; is "the kit itself is killed" "GUARD: the kit was gone"
as 300 100 stress; sleep 5; sudo -n touch stop; until_done 40; is "told to stop" "STOPPED: asked to"; sudo -n rm -f stop
as 14 100 stress; sleep 5; echo 67 > sensors/sensor1_temperature; sleep 4; [ -e pause ] && echo "ok: too warm: pauses" || { echo "BAD: no pause"; bad=1; }
echo 50 > sensors/sensor1_temperature; until_done 60; is "goes on when it's cooler, and ends by itself" "going on at 50 C"
as 300 100 stress; sleep 5; echo 75 > sensors/sensor1_temperature; until_done 40; is "much too warm" "STOPPED: the processor has 75 C"
echo 45 > sensors/sensor1_temperature; as 300 100 time; sleep 22; echo 67 > sensors/sensor1_temperature; until_done 40; is "too warm while timing" "STOPPED: the processor has 67 C"
cd /; sudo -n rm -f "$R"/{run.sh,stress,swtime,fresh,forks,out.txt,prog,pid,pause} "$R/sensors/sensor1_temperature"; sudo -n rmdir "$R/sensors" "$R"
l=$(sudo -n ls -l /proc/[0-9]*/exe 2>/dev/null | sed -n "s#.* /proc/\([0-9]*\)/exe -> $R/.*#\1#p"); [ -z "$l" ] || { echo "stopping what was left:" $l; sudo -n kill -KILL $l; bad=1; }
[ $bad = 0 ] && echo "RESULT good" || echo "RESULT BAD"; exit $bad
