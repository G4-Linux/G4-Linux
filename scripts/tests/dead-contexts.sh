#!/bin/sh
# Does a process ever see another's memory, with a kernel that leaves dead contexts in the hash table
# (kernel/patches/to-test/0082)? As root on the Mac, or in an emulated one:
#   dead-contexts.sh [the program, built from dead-contexts.c]     some minutes; ends with "all passed" or what's wrong
# It changes dead_contexts while processes start and end, and puts it back. On a kernel without 0082 it runs all the same.
# First let it fail once: on a kernel in which sweep_dead_contexts() doesn't clear the entries.
# (An emulated Mac can't show a mistake with the TLB: QEMU empties its own at every change of a segment register.)
set -u
B=${1:-$(dirname "$0")/dead-contexts}
P=/sys/module/kernel/parameters/dead_contexts
[ -x "$B" ] || { echo "build it first: powerpc-unknown-linux-gnu-gcc -O2 -static -pthread -o dead-contexts dead-contexts.c" >&2; exit 2; }
complaints() { dmesg 2>/dev/null | grep -cE "Bad page|BUG:|Oops|bad_page"; }
was=; other=; before=$(complaints)
if [ -w $P ]; then was=$(cat $P); else echo "     this kernel has no dead_contexts: only the test itself is tried"; fi
end() { [ -z "$other" ] || kill "$other" 2>/dev/null; [ -z "$was" ] || echo "$was" > $P; }
trap end EXIT; trap 'exit 1' INT TERM HUP
bad=0
if [ -n "$was" ]; then
	for n in 1 64 1024; do echo "     dead_contexts=$n"; echo $n > $P; "$B" 35000 4 || { bad=1; break; }; done
	if [ $bad = 0 ]; then
		echo "     dead_contexts changes every second"
		( while :; do for n in 0 1 1024 0 64 3; do echo $n > $P; sleep 1; done; done ) & other=$!
		"$B" 70000 12 || bad=1
	fi
else
	"$B" "${ENDS:-35000}" 4 || bad=1
fi
[ "$(complaints)" = "$before" ] || { echo "     the kernel complained:"; dmesg | grep -E "Bad page|BUG:|Oops|bad_page" | tail -3; bad=1; }
[ $bad = 0 ] && echo "dead-contexts: all passed" || echo "dead-contexts: WRONG"
exit $bad
