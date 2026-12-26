#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# In the emulated G4 (emu-install.sh here): G4 Linux was started from a copy of the disc on the Mac's only disk.
pass() { echo "PASS $*"; }
fail() { echo "FAIL $*"; }
. /emu/common.sh
at() { findmnt -no SOURCE /mnt/live/cdrom; }
g4-install --probe > /tmp/probe; echo "SHOW kernel $(uname -r) on $(tr -d '\0' < /proc/device-tree/model), started from $(at)"
sed 's/^/SHOW probe: /; s/\t/ | /g' /tmp/probe
A=$(awk -F'\t' '$1 == "disk" { print $2 }' /tmp/probe) M=$(at); m=${M##*[!0-9]}
[ "$m" = 7 ] && pass "started from partition 7 of a disk, $M" || fail "started from $M"
[ "$A" = "${M%7}" ] && [ "$(field "$A" 6)" -ge 8990 ] && pass "--probe lists that disk, with its free space" || fail "--probe: $A"
grep -qxF "medium	$A	$M" /tmp/probe && pass "...and says what G4 Linux was started from" || fail "no line for what G4 Linux was started from"
[ "$(grep -c '^macos' /tmp/probe)" = 2 ] && ! grep '^macos' /tmp/probe | grep -q "$M" && pass "the disc's copy isn't taken for a Mac OS" || fail "$(grep '^macos' /tmp/probe | tr '\n\t' '; ')"
s() { head -c 1048576 "$A" | sha1sum; }
was=$(s)
answers "$A" "erase $A $(id_of "$A")" | g4-install --answers > /tmp/o 2>&1
grep -q "^ERROR G4 Linux was started from this disk, so it can't be erased" /tmp/o && [ "$(s)" = "$was" ] && pass "erasing it is refused, and its map is as it was" || fail "erasing: $(tail -n 1 /tmp/o)"
answers "$A" "free $A $(id_of "$A")" | sed 's/^LAYOUT=.*/LAYOUT=free/' | g4-install --answers 2>&1 | tee /tmp/o | sed -u 's/^/SHOW /'
tail -n 1 /tmp/o | grep -q '^DONE' && pass "installed in the free space" || { fail "it didn't finish: $(tail -n 1 /tmp/o)"; tail -n 30 /var/log/g4-install.log | sed 's/^/SHOW log: /'; }
parted -s "$A" unit s print | sed 's/^/SHOW /'
grep -E 'boot: |boot-device: |the firmware|Mac OS on this disk|closed: ' /var/log/g4-install.log | sed 's/^/SHOW log: /'
diff <(LC_ALL=C parted -sm "$A" unit s print | awk -F: '$1 ~ /^[0-9]+$/ { print $1, $2 + 0, $4 + 0 }' | sort -n) \
	<(for p in /sys/class/block/${A##*/}[0-9]*; do echo "$(cat $p/partition) $(cat $p/start) $(cat $p/size)"; done | sort -n) &&
	pass "the kernel has every partition as the map has it, without a restart" || fail "the kernel's partitions aren't the map's"
[ "$(at)" = "$M" ] && head -c 4 /mnt/live/cdrom/g4linux/root.sfs | grep -q hsqs && pass "the disc's copy is still open, under its own name" || fail "the disc's copy: $(at)"
echo "EMU END"
