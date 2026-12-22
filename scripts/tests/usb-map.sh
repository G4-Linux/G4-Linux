#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The CD image's second partition map, for a USB stick (forge/usb-map.py): on a small image made with the options
# grub-mkrescue gives xorriso, and on a finished ISO if one is named, which is only read.
#
#   bin/forge run bash scripts/tests/usb-map.sh [ISO]
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
iso="${1:-}"; [ -z "$iso" ] || iso="$(realpath "$iso")"
map() { python3 -I "$ROOT/forge/usb-map.py" "$@"; }
T="$(mktemp -d)"; trap 'rm -rf "${T:?}"' EXIT; cd "$T" || exit 1
n=0 bad=0
ok() { n=$((n + 1)); echo "ok    $*"; }
no() { n=$((n + 1)); bad=$((bad + 1)); echo "FAIL  $*"; }
check() { if [ "$1" = 0 ]; then shift; ok "$*"; else shift; no "$*"; fi; }
sum() { sha256sum < "$1" | cut -c1-64; }
be32() { printf '%d' "0x$(od -An -tx1 -j "$2" -N 4 "$1" | tr -d ' \n')"; }
text() { dd if="$1" bs=1 skip="$2" count="$3" 2>/dev/null | tr -d '\0'; }
# both maps of an image, read here by hand: every partition of the small one lies where the other says, and HFS+ is there
both() {
  local f=$1 i small big at end
  [ "$(text "$f" 0 2)$(od -An -tx1 -j 2 -N 2 "$f" | tr -d ' ')" = ER0800 ] || { echo "the first block doesn't say 2048"; return 1; }
  for i in 1 2 3; do
    small=$((i * 512)) big=$((i * 2048))
    [ "$(text "$f" $small 2)$(be32 "$f" $((small + 4)))" = PM3 ] || { echo "no entry $i of 3 at byte $small"; return 1; }
    [ "$(text "$f" $((small + 48)) 32)" = "$(text "$f" $((big + 48)) 32)" ] || { echo "entry $i is of another kind"; return 1; }
    [ "$(be32 "$f" $((small + 88)))" = "$(be32 "$f" $((big + 88)))" ] || { echo "entry $i has another state"; return 1; }
    end=$(((  $(be32 "$f" $((small + 8))) + $(be32 "$f" $((small + 12))) ) * 512))
    [ $end = $((( $(be32 "$f" $((big + 8))) + $(be32 "$f" $((big + 12))) ) * 2048)) ] || { echo "entry $i ends elsewhere"; return 1; }
    [ $i = 1 ] || [ $(($(be32 "$f" $((small + 8))) * 512)) = $(($(be32 "$f" $((big + 8))) * 2048)) ] || { echo "entry $i begins elsewhere"; return 1; }
  done
  [ "$(text "$f" $((3 * 512 + 48)) 32)" = Apple_HFS ] || { echo "entry 3 isn't the HFS+ side"; return 1; }
  at=$(($(be32 "$f" $((3 * 512 + 8))) * 512)); [ "$(text "$f" $((at + 1024)) 2)" = "H+" ] || { echo "no HFS+ volume at byte $at"; return 1; }
}

mkdir -p disc/System/Library/CoreServices disc/g4linux; echo label > disc/System/Library/CoreServices/.disk_label
echo '<CHRP-BOOT>' > disc/System/Library/CoreServices/BootX; head -c 300000 /dev/zero > disc/g4linux/root.sfs
xorriso -as mkisofs -quiet --protective-msdos-label -r -hfsplus -apm-block-size 2048 -hfsplus-file-creator-type chrp tbxi /System/Library/CoreServices/BootX \
  -hfs-bless-by p /System/Library/CoreServices -V G4LINUX -o cd.iso disc > xorriso.log 2>&1 || { cat xorriso.log; exit 1; }
before=$(sum cd.iso)
map --check cd.iso > check.log 2>&1; [ $? = 1 ] && grep -q "is missing" check.log; check $? "an image as grub-mkrescue leaves it has no map for blocks of 512 bytes, and --check says so"
map cd.iso stick.iso > add.log 2>&1; check $? "the map is added to a copy"
[ "$(sum cd.iso)" = "$before" ]; check $? "the image it was made from stays as it was"
[ "$(stat -c %s cd.iso)" = "$(stat -c %s stick.iso)" ] && cmp -s -n 512 cd.iso stick.iso && cmp -s -i 2048 cd.iso stick.iso; check $? "only bytes 512 to 2047 are different"
why=$(both stick.iso); check $? "both maps give the same places, kinds and states, and the HFS+ volume is where they say${why:+: $why}"
map --check stick.iso > check.log 2>&1; check $? "--check finds both"
after=$(sum stick.iso); map stick.iso > again.log 2>&1 && [ "$(sum stick.iso)" = "$after" ]; check $? "a second time nothing changes"
cp cd.iso place.iso; map place.iso > /dev/null 2>&1; cmp -s place.iso stick.iso; check $? "in place it's the same as in a copy"
map cd.iso stick.iso > there.log 2>&1; [ $? != 0 ] && [ "$(sum stick.iso)" = "$after" ]; check $? "a copy that exists isn't written over"
cp cd.iso full.iso; printf 'code' | dd of=full.iso bs=1 seek=1000 conv=notrunc 2>/dev/null; full=$(sum full.iso)
map full.iso > full.log 2>&1; [ $? != 0 ] && grep -q "something else" full.log && [ "$(sum full.iso)" = "$full" ]; check $? "what else lies in that room is left alone, and it says so"
head -c 200000 /dev/zero > empty.iso; map empty.iso > /dev/null 2>&1; [ $? != 0 ] && cmp -s empty.iso <(head -c 200000 /dev/zero); check $? "a file that isn't a CD image is left alone"
cp cd.iso other.iso; printf 'Apple_Free' | dd of=other.iso bs=1 seek=$((3 * 2048 + 48)) conv=notrunc 2>/dev/null; other=$(sum other.iso)
map other.iso > /dev/null 2>&1; [ $? != 0 ] && [ "$(sum other.iso)" = "$other" ]; check $? "an image with other partitions is left alone"
grep -q 'python3 -I "$ROOT/forge/usb-map.py" "$ISO.part"' "$ROOT/forge/iso.sh"; check $? "forge/iso.sh adds it to every CD image"
if [ -n "$iso" ]; then why=$(both "$iso"); check $? "$(basename "$iso") has both, and they agree${why:+: $why}"; fi
echo "$n checks, $bad failed"
[ $bad = 0 ]
