#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# In the emulated G4 (emu-install.sh): what --probe says, and what the installer must refuse.
pass() { echo "PASS $*"; }
fail() { echo "FAIL $*"; }
. /emu/common.sh
g4-install --probe > /tmp/probe; echo "SHOW kernel $(uname -r) on $(tr -d '\0' < /proc/device-tree/model)"
sed 's/^/SHOW probe: /; s/\t/ | /g' /tmp/probe
[ "$(tail -n 1 /tmp/probe)" = end ] && pass "--probe finishes" || fail "--probe stopped early"
[ "$(grep -c '^disk' /tmp/probe)" = 2 ] && pass "it lists the two disks, and not the disc" || fail "it lists $(grep -c '^disk' /tmp/probe) disks"
A=$(disk_with FIRST-0001) B=$(disk_with SECOND-0002)
for d in "$A" "$B"; do
	id=$(id_of "$d") want="$(cat /sys/block/${d##*/}/diskseq)"
	[ -n "$d" ] && [ "${id##*:}" = "$want" ] && [ "$(cut -d: -f2 <<<"$id")" = "$(blockdev --getsize64 "$d")" ] && pass "$d is known by $id" || fail "$d: '$id'"
	[ "$(field "$d" 9)" = ok ] && pass "$d is big enough" || fail "$d: $(field "$d" 9)"
done
[ "$(id_of "$A")" != "$(id_of "$B")" ] && pass "no two alike" || fail "the two disks have one identity"
s() { head -c 50000000 "$1" | sha1sum; }
was="$(s "$A")$(s "$B")"
refuse() { answers "$A" "$1" | g4-install --answers > /tmp/o 2>&1; grep -q '^ERROR' /tmp/o && ! grep -q '^DONE' /tmp/o && pass "refused: $2 ($(grep -m1 '^ERROR' /tmp/o | cut -c7-80))" || fail "not refused: $2: $(tail -n 1 /tmp/o)"; }
refuse "" "no agreement at all"
refuse "erase $A" "a disk by its name alone"
refuse "erase $A $(id_of "$B")" "another disk's identity"
refuse "erase $A FIRST-0001:$(blockdev --getsize64 "$A"):99999" "the same disk, plugged in anew"
refuse "free $A $(id_of "$A")" "agreed to the other layout"
[ "$(s "$A")$(s "$B")" = "$was" ] && pass "neither disk was changed" || fail "a disk was changed"
[ -n "${GO_ON:-}" ] || echo "EMU END"
