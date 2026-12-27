#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The emulated PowerPC programs in the forge VM: which there are, and one of them stopped with everything it started (a build
# that's no longer wanted, say). The VM is shared, so what's stopped is named by its number, never by a pattern.
#   bin/forge run scripts/stop-emulated.sh             what runs: number, whose, for how long, in which system, and what
#   bin/forge run scripts/stop-emulated.sh NUMBER...   each of these and what it started, politely first; the rest stays
# Only a program that is emulated, or that has emulated ones under it (emerge's chroot, a script), can be named.
set -u
emulated() { pgrep -f '^/usr/libexec/qemu-binfmt/ppc-binfmt-P '; }
if [ $# = 0 ]; then
	n=0
	for p in $(emulated); do
		set -- $(ps -o ppid=,user:16=,etime= "$p"); [ $# = 3 ] || continue      # (it has ended since)
		# (the uppermost only: what it started goes with it)
		tr '\0' ' ' 2>/dev/null < "/proc/$1/cmdline" | grep -q '^/usr/libexec/qemu-binfmt/' && continue
		n=$((n + 1)); printf '%8s  %-12s %11s  %s\n          %.150s\n' "$p" "$2" "$3" "$(sudo readlink "/proc/$p/root")" "$(ps -o args= "$p" | cut -d' ' -f3-)"
	done
	echo "$n running"; exit 0
fi
tree() { local c; echo "$1"; for c in $(ps -o pid= --ppid "$1"); do tree "$c"; done; }   # PID and everything under it
all="" bad=0
for p in "$@"; do
	[[ $p =~ ^[0-9]+$ ]] && [ "$p" -gt 1 ] && [ -d "/proc/$p" ] || { echo "no program $p" >&2; bad=1; continue; }
	under=$(tree "$p"); known=$(emulated)
	grep -qxF "$under" <<<"$known" || { echo "$p isn't an emulated program, and has none under it: left alone" >&2; bad=1; continue; }
	grep -qx "$$" <<<"$under" && { echo "$p is what this was started from: left alone" >&2; bad=1; continue; }
	all="$all $under"
done
[ -n "$all" ] || exit $((bad ? 1 : 0))
sudo kill -TERM $all 2>/dev/null
for _ in $(seq 25); do sudo kill -0 $all 2>/dev/null || break; sleep 0.2; done
sudo kill -KILL $all 2>/dev/null
echo "stopped: $(wc -w <<<"$all") programs"
exit $bad
