#!/bin/bash
# qemu.sh VMLINUX CPIO [WHAT] [WORDS]: in the VM. Starts an emulated Mac with this kernel and build.sh's tiny system, runs WHAT in it
# (stress:30,forks:20,flip:30) and shows what it said. An emulator says whether registers and pages are right, not how fast anything is.
#   PLUGIN=count-plugin.so with "count" in WHAT: how many instructions the kernel spends on this and that
#   MODEL (7447a), MB (512), WAIT (900 s at most), LOG (where the whole output goes)
set -u
K=${1:?vmlinux} I=${2:?cpio} W=${3:-stress:30,forks:20,flip:30}; T=$(mktemp -d /var/tmp/kernel-switch-qemu.XXXXXX); LOG=${LOG:-$T/log}
nice -n 15 qemu-system-ppc -M mac99,via=pmu -cpu "${MODEL:-7447a}" -m "${MB:-512}" -nic none -display none -no-reboot -monitor none \
	${PLUGIN:+-plugin "$PLUGIN" -d plugin -D "$LOG.count"} \
	-kernel "$K" -initrd "$I" -append "console=ttyS0 panic=5 kt=$W ${4:-}" -serial "file:$LOG" 2> "$T/err" & q=$!
{ echo 500 > /proc/$q/oom_score_adj; } 2>/dev/null
for i in $(seq "${WAIT:-900}"); do [ -d /proc/$q ] || break; sleep 1; done
[ ! -d /proc/$q ] || { echo "stopped after $i s"; kill "$q"; }
wait "$q" 2>/dev/null
grep -aE '^KT|LOST|LEAK|BAD|RESULT|regs_by_line|fork_flush|Oops|BUG|WARNING|Kernel panic' "$LOG" | tr -d '\r' | { [ -n "${PLUGIN:-}" ] && grep -v 'KT did' || cat; } | head -60
# the marks and what was counted, in the same order; the first half is the warming up
[ -z "${PLUGIN:-}" ] || paste -d'|' <(grep -a 'KT did' "$LOG" | tr -d '\r') <(grep '^count:' "$LOG.count") | awk '{ l[NR]=$0 } END { for (i=NR/2+1; i<=NR; i++) print l[i] }'
grep -aq 'KT RESULT: good' "$LOG" && r=0 || { r=1; echo "FAILED; the end of its output:"; tail -n 15 "$LOG" | tr -d '\r'; }
grep -aqE 'Oops|BUG:|WARNING:' "$LOG" && r=1
rm -f "$T/err"; [ "$LOG" = "$T/log" ] && [ $r = 0 ] && rm -f "$LOG"; rmdir "$T" 2>/dev/null; exit $r
