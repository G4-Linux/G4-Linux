#!/bin/sh
# What a switch costs on this Mac, and whether a register is ever lost.
#   setsid -f nohup /var/tmp/kswitch-kit/run.sh > /dev/null 2>&1      (as root or not; about 4 minutes, more if it has to cool down; out.txt when it says "== done")
#   run.sh time|stress|all [SECONDS of stress]
# Nothing is installed. Everything stays in this folder. A guard of its own ends it all after LIMIT seconds, also when this script is gone.
D=$(cd "$(dirname "$0")" && pwd) || exit 1; cd "$D" || exit 1
WHAT=${1:-all} STRESS=${2:-60} LIMIT=${LIMIT:-600} HOT=${HOT:-66}
case $D in /var/tmp/*) ;; *) [ -n "$ANYWHERE" ] || { echo "put this folder under /var/tmp first"; exit 1; } ;; esac
[ -e pid ] && kill -0 "$(cat pid)" 2>/dev/null && { echo "it's running already"; exit 1; }
echo $$ > pid; : > prog; chmod 666 prog
rm -f out.txt; exec >> out.txt 2>&1

# mine: the process IDs of whatever still runs one of this folder's own programs
mine() { ls -l /proc/[0-9]*/exe 2>/dev/null | sed -n "s#.* /proc/\([0-9]*\)/exe -> $D/\(stress\|swtime\|fresh\|forks\)\$#\1#p"; }
stop() { for s in TERM KILL KILL; do l=$(mine); [ -z "$l" ] && return 0; kill -CONT $l 2>/dev/null; kill -$s $l 2>/dev/null; sleep 1; done; [ -z "$(mine)" ]; }
# does the list see what it should? The program's own process must be on it while it runs.
sees() { p=$(cat prog 2>/dev/null); alive "$p" || return 0; for q in $(mine); do [ "$q" = "$p" ] && return 0; done; return 1; }

# the guard
if [ "$KSWITCH_GUARD" != off ]; then
	export D LIMIT; KIT=$$ setsid sh -c '
	mine() { ls -l /proc/[0-9]*/exe 2>/dev/null | sed -n "s#.* /proc/\([0-9]*\)/exe -> $D/\(stress\|swtime\|fresh\|forks\)\$#\1#p"; }
	n=0; why="the kit was gone"
	while kill -0 "$KIT" 2>/dev/null; do sleep 2; n=$((n+2)); [ $n -ge $LIMIT ] && { why="longer than $LIMIT s"; kill -KILL "$KIT"; break; }; done
	k=0; while l=$(mine); [ -n "$l" ] && [ $k -lt 5 ]; do k=$((k+1)); echo "GUARD: $why: stopping" $l >> "$D/out.txt"; kill -KILL $l; sleep 1; done
	[ $k = 0 ] || echo "GUARD: left running: $(mine | wc -l)" >> "$D/out.txt"; [ "$(cat "$D/pid" 2>/dev/null)" != "$KIT" ] || rm -f "$D/pid"' > /dev/null 2>&1 < /dev/null &
fi

T=${SENSORS:-/sys/devices/platform/temperatures}; t1() { cat $T/sensor1_temperature 2>/dev/null; }
U=; if [ "$(id -u)" = 0 ]; then
	for x in /proc/[0-9]*; do case $(readlink "$x/exe" 2>/dev/null) in */g4-shell) U=$(stat -c %U "$x"); break ;; esac; done
	[ -n "$U" ] || U=nobody
	chown "$U" . 2>/dev/null
fi
alive() { [ -n "$1" ] && [ -d "/proc/$1" ] && ! grep -q '^State:.*Z' "/proc/$1/status" 2>/dev/null; }
end() {
	echo "$1"; p=$(cat prog 2>/dev/null); stop; s=$?
	if alive "$p"; then kill -KILL "$p"; sleep 1; s=2; fi
	if [ $s = 0 ]; then echo "all of the kit's programs are gone"; else echo "STILL RUNNING, or not seen by the kit: $(mine) $p"; fi
	[ -n "$U" ] && chown root .
	rm -f prog pause; echo "== done $(date)"; rm -f pid; exit
}

# go SECONDS PROGRAM ...: as the desktop's user, with a limit, stopping for heat
go() {
	l=$1; shift; b=$(date +%s); rm -f pause
	if [ -n "$U" ]; then runuser -u "$U" -- sh -c 'echo $$ > prog; exec "$@"' sh "$@" & else sh -c 'echo $$ > prog; exec "$@"' sh "$@" & fi
	w=$!
	while kill -0 $w 2>/dev/null; do
		sleep 1; e=$(( $(date +%s) - b )); c=$(t1)
		[ $e -ge $l ] && end "STOPPED: $1 took longer than $l s (process $(cat prog))"
		if [ "${c:-0}" -ge "$HOT" ]; then
			case " $* " in *./stress*|*./forks*) ;; *) end "STOPPED: the processor has $c C (process $(cat prog))" ;; esac
			[ "$c" -ge $((HOT+6)) ] && end "STOPPED: the processor has $c C (process $(cat prog))"
			[ -e pause ] || { echo "PAUSED at $c C, after $e s"; : > pause; }
		elif [ -e pause ] && [ "$c" -le $((HOT-7)) ]; then rm -f pause; echo "going on at $c C, after $e s"; fi
		[ -e pause ] && l=$((l+1))
		[ $e = 3 ] && { sees || end "STOPPED: the kit doesn't see its own program, so it couldn't stop it"; }
		[ -e stop ] && end "STOPPED: asked to (process $(cat prog))"
	done
	wait $w; r=$?; echo "-- $1: exit $r after $(( $(date +%s) - b )) s, processor $(t1) C"
}

echo "== $(date) $(uname -rv)"; echo "command line: $(cat /proc/cmdline)"; grep -E '^(cpu|clock|revision|bogomips|timebase|machine|L2|motherboard)' /proc/cpuinfo | sort -u
echo "load $(cat /proc/loadavg), processor $(t1) C, as ${U:-$(id -un)}"; grep -E '^Mem(Total|Free|Avail)' /proc/meminfo
dmesg 2>/dev/null | grep -iE 'hash|kup|kernel userspace|altivec|vector' | tail -8

if [ "$WHAT" != stress ]; then
	# What the desktop does by itself, in 15 seconds
	s() { awk '/^ctxt/{c=$2}/^processes/{p=$2}/^intr/{i=$2}/^pgfault/{f=$2}/^pgmajfault/{m=$2}END{print c,p,i,f,m}' /proc/stat /proc/vmstat; }
	a=$(s); sleep 15; set -- $a $(s)
	echo "in one second of this desktop at rest: $(( ($6-$1)/15 )) switches, $(( ($7-$2)/15 )) new processes, $(( ($8-$3)/15 )) interrupts, $(( ($9-$4)/15 )) page faults"
	echo "page faults of what runs here since it was started (faults, from the disk, program):"
	for x in /proc/[0-9]*/stat; do sed 's/^\([0-9]*\) (\(.*\)) \(.*\)$/\3 \2/' "$x" 2>/dev/null; done | awk '$8 > 2000 { print $8, $10, $NF }' | sort -rn | head -14
	echo "== time"; go 170 ./swtime
fi
[ "$WHAT" = time ] || { echo "== stress"; go $((STRESS+60)) nice -n 10 ./stress -t "$STRESS" -p 6 -T 3; go 80 nice -n 10 ./forks -t 20 -p 3; }
dmesg 2>/dev/null | grep -iE 'oops|bug:|warning:' | tail -5
end "everything ran"
