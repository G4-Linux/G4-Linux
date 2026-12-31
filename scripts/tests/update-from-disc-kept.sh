#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# update-from-disc.sh's kept Macs: each lies on the very disc it was made from, whether that's named or not, and on no other. A kept Mac put on another disc
# is a Mac that nobody has, half of one and half of the other, and its update passes all the same.
# Tried here with discs, Macs and releases of a file or two: the script as it is, up to where the Mac's layers are put together.
#   bin/forge run scripts/tests/update-from-disc-kept.sh
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"; W=$(mktemp -d); trap 'rm -rf "${W:?}"' EXIT; n=0 fails=0
D=$W/work/update-from-disc; R=$W/releases; T=$W/tree/scripts/tests/update-from-disc.sh
mkdir -p "$D" "$W"/{stubs,tree/scripts/tests} "$R"/{2027,2027-u9/packages,other}; ln -s "$ROOT/forge" "$W/tree/forge"
# (The rest of it is the update itself. Here the Mac passes as soon as it's there.)
grep -q '^chroot_mount "\$T"$' "$ROOT/scripts/tests/update-from-disc.sh" || { echo "couldn't run: update-from-disc.sh has another form"; exit 2; }
{ sed '/^chroot_mount "\$T"$/,$d' "$ROOT/scripts/tests/update-from-disc.sh"; echo 'pass=1; mkdir -p "$R/changes/var/db/pkg"; exit 0'; } > "$T"
# (And it's this folder that it works in, not the one with the real Macs.)
[ "$(G4_WORK=$W/work bash -c ". '$ROOT/forge/lib.sh'"'; echo "$WORK"')" = "$W/work" ] || { echo "couldn't run: forge/lib.sh has another folder"; exit 2; }
echo 27 > "$R/2027/g4linux-2027.iso"; echo 27.1 > "$R/other/g4linux-27.1.iso"; echo '{"indexes": {}}' > "$R/2027-u9/update.json"; : > "$R/2027-u9/update.json.sig"; : > "$R/2027-u9/packages/Packages"
cat > "$W/stubs/sudo" <<'S'
#!/bin/bash
case "$*" in
  "mount "*overlay*) echo "$*" | sed -E 's/.*lowerdir=([^,]*),.*/\1/' > "$SAW" ;;
  "mount "*) cp "$4" "$5/a.sfs" ;;                                     # (the disc: its system is a file with the disc's name for itself)
  "unsquashfs "*) mkdir -p "$4/etc"; cp "$5" "$4/etc/disc" ;;
  "umount "*) rm -f "$2/a.sfs" ;;
  "rm -rf --one-file-system "*) for f in "${@:4}"; do case "$f" in "$ONLY"/*) rm -rf "$f" ;; *) echo "not in $ONLY: $f" ;; esac; done ;;
  "mv -T "*) mv -T "$3" "$4" ;;
  *) echo "not known here: sudo $*"; exit 1 ;;
esac
S
printf '#!/bin/sh\nexit 0\n' > "$W/stubs/gpg"; chmod 755 "$W"/stubs/*
check() { n=$((n + 1)); if [ "$2" = "$3" ]; then echo "PASS $1"; else echo "FAIL $1: wanted '$3', got '$2'"; fails=$((fails + 1)); fi; }
# try [NAME=VALUE...] [-- ISO]: what it ended with, and what the Mac was put together from ("-": it wasn't)
try() {
  local v=(); while [ $# -gt 0 ] && [ "$1" != -- ]; do v+=("$1"); shift; done; [ $# = 0 ] || shift
  rm -f "$W/saw"; env G4_WORK="$W/work" ONLY="$W" G4_RELEASES="$R" OWN_VIEW=1 PORT=$((20000 + RANDOM % 9000)) SAW="$W/saw" PATH="$W/stubs:$PATH" KEEP= STATE= "${v[@]}" timeout 30 bash "$T" 2027 9 "$@" > "$W/said" 2>&1 < /dev/null
  echo "$? $(sed "s|$D/||g" "$W/saw" 2>/dev/null || echo -)"; }
line() { echo "$1 $(stat -c '%s %Y' "$2")"; }
refused() { [ "$(wc -l < "$W/said")" = 1 ] && grep -q "$1" "$W/said" && echo "says so" || cat "$W/said"; }
A=$(line system "$R/2027/g4linux-2027.iso") B=$(line system-g4linux-27.1 "$R/other/g4linux-27.1.iso")

check "a Mac from the disc, kept" "$(try KEEP=one)" "0 system"
check "... it's written down which disc that was" "$(cat "$D/states/one.from") $([ -d "$D/states/one/var/db/pkg" ] && echo kept)" "$A kept"
check "one from another disc, kept" "$(try KEEP=two -- "$R/other/g4linux-27.1.iso")" "0 system-g4linux-27.1"
check "... that one is written down" "$(cat "$D/states/two.from")" "$B"
check "the first, no disc named: its own is taken" "$(try STATE=one)" "0 states/one:system"
check "the second, no disc named: its own is taken" "$(try STATE=two)" "0 states/two:system-g4linux-27.1"
check "each with its own disc named" "$(try STATE=one -- "$R/2027/g4linux-2027.iso"), $(try STATE=two -- "$R/other/g4linux-27.1.iso")" "0 states/one:system, 0 states/two:system-g4linux-27.1"
check "the second with the first's disc named: it stops" "$(try STATE=two -- "$R/2027/g4linux-2027.iso")" "2 -"; check "... in one sentence" "$(refused 'two was made from another disc')" "says so"
check "the first with the second's: it stops" "$(try STATE=one -- "$R/other/g4linux-27.1.iso")" "2 -"; check "... in one sentence" "$(refused 'one was made from another disc')" "says so"
for how in "no file" "an empty file"; do
  rm "$D/states/one.from"; [ "$how" = "no file" ] || : > "$D/states/one.from"
  check "$how for it: it stops" "$(try STATE=one)" "2 -"; check "... and says how to write it" "$(refused "doesn't say which disc one was made from")" "says so"
  [ -d "$D" ] && bash -c "$(sed 's/.*: echo /echo /' "$W/said")"; check "... which is right as it's said" "$(cat "$D/states/one.from"), $(try STATE=one)" "$A, 0 states/one:system"
done
check "a kept Mac kept once more: it stops" "$(try STATE=one KEEP=three)" "2 -"; check "... in one sentence" "$(refused "can't be kept again")" "says so"
check "no such Mac: it stops" "$(try STATE=four)" "2 -"; check "... and names those there are" "$(refused 'no Mac is kept as four: one two$')" "says so"
mv "$R/2027/g4linux-2027.iso" "$W/away.iso"; check "a kept Mac needs its disc's system, not the disc" "$(try STATE=one)" "0 states/one:system"; mv "$W/away.iso" "$R/2027/g4linux-2027.iso"
mv "$D/system" "$W/away"; check "its disc's system is gone: it stops" "$(try STATE=one)" "2 -"; check "... in one sentence" "$(refused "isn't in .*/system any more")" "says so"
check "... and with the disc it's unpacked again" "$(try STATE=one -- "$R/2027/g4linux-2027.iso") $(cat "$D/system/etc/disc")" "0 states/one:system 27"
echo "27, made again" > "$R/2027/g4linux-2027.iso"; check "a disc that was made again is another one: it stops" "$(try STATE=one -- "$R/2027/g4linux-2027.iso") $(cat "$D/system/etc/disc")" "2 - 27"
try > /dev/null; check "... also once that one is unpacked, and none named" "$(cat "$D/system/etc/disc") $(try STATE=one)" "27, made again 2 -"
echo "update-from-disc-kept: $n checks, $fails failed"; [ "$fails" = 0 ]
