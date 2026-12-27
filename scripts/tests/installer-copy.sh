#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The installer's copy of the system from a disc with a place that can't be read: it asks for what's missing once more, and only once; it never ends
# well with a file missing; and its log has what the kernel said. Its own copy_system() with the real rsync, a small squashfs on a device whose bad
# place stays or goes (device-mapper), and a small disk. In the VM:
#   sudo scripts/tests/installer-copy.sh        (INSTALLER=FILE: another g4-install)
set -u; [ "$(id -u)" = 0 ] || { echo "run it with sudo (it needs loop devices and device-mapper)" >&2; exit 2; }
[ -n "${COPY_OWN:-}" ] || COPY_OWN=1 exec unshare -m --propagation private bash "$0" "$@"
S=$(cd "$(dirname "$0")/../.." && pwd); W=$(mktemp -d /var/tmp/install-copy.XXXXXX) || exit 2; N=g4-copy-$$ L= D= pass=0 failed=0
end() { umount "$W/target" "$W/live" 2>/dev/null; dmsetup remove $N 2>/dev/null; for l in $L $D; do losetup -d "$l"; done; rm -rf "${W:?}"; }
trap end EXIT
mkdir -p "$W/live" "$W/tree/usr/lib" "$W/tree/etc"
for i in $(seq 40); do head -c 300000 /dev/urandom > "$W/tree/usr/lib/lib$i.so"; done; for i in $(seq 200); do echo "setting $i" > "$W/tree/etc/$i.conf"; done
ln "$W/tree/usr/lib/lib1.so" "$W/tree/usr/lib/lib1.so.0"; ln -s lib2.so "$W/tree/usr/lib/lib2.so.0"
mksquashfs "$W/tree" "$W/sfs" -quiet -no-progress -noappend -comp xz -b 128K > /dev/null || exit 2; truncate -s %4096 "$W/sfs"; truncate -s 200M "$W/disk"; mkfs.ext4 -q "$W/disk"
L=$(losetup --show -r -f "$W/sfs") && D=$(losetup --show -f "$W/disk") || exit 2; size=$(blockdev --getsz "$L"); bad=$((size / 2 / 8 * 8))
whole="0 $size linear $L 0"; broken="0 $bad linear $L 0
$bad 8 error
$((bad + 8)) $((size - bad - 8)) linear $L $((bad + 8))"
disc() { dmsetup suspend $N && dmsetup reload $N --table "$1" && dmsetup resume $N; }
dmsetup create $N --readonly --table "$whole" && mount -t squashfs -o ro /dev/mapper/$N "$W/live" || exit 2

# The installer, taken whole up to its questions, with this test's folders; then its copy.
sed -e "s|^LIVE=[^ ]*|LIVE=$W/live|; s|^T=[^ ]*|T=$W/target|; s|^LOG=.*|LOG=$W/log|; s|^LOCK=[^ ]*|LOCK=$W/lock|" \
	-e '/^# ---- The questions, then the work ----/,$d' "${INSTALLER:-$S/installer/g4-install}" > "$W/install"
cat >> "$W/install" <<'X'
same_disk() { :; }; KERNEL_SKIP=() ROOTPART=$TO
rsync() { echo run >> "$HERE/runs"; command rsync "$@"; local r=$?; [ ! -e "$HERE/heals" ] || { rm "$HERE/heals"; touch "$HERE/healed"; until [ ! -e "$HERE/healed" ]; do sleep .1; done; }; return $r; }
copy_system; echo COPIED
X
grep -q "^LOG=$W/log" "$W/install" && grep -q '^copy_system() {' "$W/install" && ! grep -q '^choose_disk;' "$W/install" && bash -n "$W/install" || { echo "the installer isn't as this test expects it"; exit 2; }
go() {   # go [heals]: the copy onto an empty disk; the disc's bad place goes after the first try, or stays
	umount "$W/target" 2>/dev/null; mkfs.ext4 -q -F "$D"; rm -f "$W/log" "$W/runs" "$W/heals"; echo 3 > /proc/sys/vm/drop_caches; mount -o remount "$W/live" 2>/dev/null
	[ "${1:-}" != heals ] || touch "$W/heals"
	HERE=$W TO=$D bash "$W/install" --answers > "$W/said" 2>&1 & local p=$!
	while kill -0 $p 2>/dev/null; do [ ! -e "$W/healed" ] || { disc "$whole"; rm "$W/healed"; }; sleep .1; done; wait $p
}
runs() { wc -l < "$W/runs"; }
same() { mountpoint -q "$W/target" || mount "$D" "$W/target"; [ -z "$(rsync -aHnic --delete --exclude=/lost+found "$W/tree/" "$W/target/")" ]; }
check() { if eval "$2"; then echo "ok    $1"; pass=$((pass + 1)); else echo "FAIL  $1"; { tail -n 3 "$W/said"; tail -n 8 "$W/log"; } 2>/dev/null | cut -c1-200 | sed 's/^/      | /'; failed=$((failed + 1)); fi; }

echo "-- a good disc"; go
check "copied, in one go, and every file is right" 'grep -qx COPIED "$W/said" && [ $(runs) = 1 ] && same && ! grep -q "kernel: " "$W/log"'
echo "-- a place that can't be read the first time"; disc "$broken"; go heals
check "it's asked for once more, and every file is right" 'grep -qx COPIED "$W/said" && [ $(runs) = 2 ] && same'
check "the log says that it was needed, and what the kernel said" 'grep -q "Input/output error" "$W/log" && grep -q "kernel: .*\(I/O error\|SQUASHFS error\)" "$W/log" && grep -q "memory: MemTotal" "$W/log" && grep -q "the second time nothing was missing" "$W/log"'
echo "-- a place that can't be read at all"; disc "$broken"; go
check "it stops, after the second try and before a third" 'grep -qx "ERROR Copying the system failed." "$W/said" && ! grep -q COPIED "$W/said" && [ $(runs) = 2 ]'
check "...and the log has the kernel's last messages, twice" '[ $(grep -c "memory: MemTotal" "$W/log") = 2 ] && grep -q "kernel: .*\(I/O error\|SQUASHFS error\)" "$W/log"'
check "...and what was missing really is (the test's own check)" '! same'
echo "$pass passed, $failed failed"; [ "$failed" = 0 ]
