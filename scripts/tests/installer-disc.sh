#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# In the VM: sudo installer-disc.sh PATH/TO/g4-install. A disc with a spot that can't be read: the installer
# says so before anything is changed, wherever the spot is, and a good disc is read to its end. The spots give
# the kernel's own read errors (device-mapper's "error" under a file system); the functions are g4-install's.
set -u; INST=$1
[ "$(id -u)" = 0 ] || { echo "installer-disc.sh: run it with sudo (it needs loop devices)" >&2; exit 2; }
W=$(mktemp -d /var/tmp/disc.XXXX); N=g4disc$$; L=""; pass=0; failed=0
out() { ! mountpoint -q "$W/cd" || umount "$W/cd"; [ ! -e /dev/mapper/$N ] || dmsetup remove --retry $N; }
trap 'out; [ -z "$L" ] || losetup -d "$L"; rm -f "$W/cd.img" "$W/out" "$W/log"; rmdir "$W/cd" "$W"' EXIT
check() { if eval "$2"; then echo "ok    $1"; pass=$((pass + 1)); else echo "FAIL  $1: $(tail -n 3 "$W/out")"; failed=$((failed + 1)); fi; }
ui=answers; MAC=PowerBook; TITLE=test; LOG=$W/log; DISC=$W/cd/g4linux/root.sfs; DISK=/dev/none; exec 3>>"$LOG"
eval "$(sed -n '/^say_line() /p; /^note() /p' "$INST")"
for f in msg fail progress check_disc install_all; do eval "$(sed -n "/^$f() {/,/^}/p" "$INST")"; done
same_disk() { :; }; to_let_go() { :; }
type check_disc install_all > /dev/null || exit 2
# What comes after the check only says that it was reached.
for f in partition format choose_kernel copy_system configure bootloader finish; do eval "$f() { echo TOUCHED $f; }"; done

SIZE=$((50 * 1048576 + 4321))   # (not a round number: the last piece is a short one)
mkdir "$W/cd"; truncate -s 96M "$W/cd.img"; mkfs.ext4 -q -F "$W/cd.img"; mount -o loop "$W/cd.img" "$W/cd" || exit 2
mkdir "$W/cd/g4linux"; head -c "$SIZE" /dev/urandom > "$DISC"; sync
# The sector of the image that byte $1 of the file is in
sector() { filefrag -b512 -v "$DISC" | awk -v s=$(($1 / 512)) '$1 ~ /^[0-9]+:$/ { gsub(/[.:]/, " "); if (s >= $2 && s <= $3) { print $4 + s - $2; exit } }'; }
start=$(sector 0) mid=$(sector $((SIZE / 2))) last=$(sector $((SIZE - 1)))
umount "$W/cd"; L=$(losetup --show -f "$W/cd.img") || exit 2; all=$(blockdev --getsz "$L")
[ -n "$start" ] && [ -n "$mid" ] && [ -n "$last" ] || { echo "installer-disc.sh: no place found for the file" >&2; exit 2; }
# The disc in the drive, whole or with the page around sector $1 unreadable
disc() {
	out
	if [ -z "${1:-}" ]; then echo "0 $all linear $L 0"; else
		local a=$(($1 / 8 * 8)); [ "$a" = 0 ] || echo "0 $a linear $L 0"
		echo "$a 8 error"; echo "$((a + 8)) $((all - a - 8)) linear $L $((a + 8))"
	fi | dmsetup create --readonly $N && mount -o ro,noload /dev/mapper/$N "$W/cd" || exit 2
}
go() { ( install_all; echo DONE ) > "$W/out" 2>&1; }
sectors() { awk '{ print $3 }' "/sys/block/$(basename "$(readlink -f /dev/mapper/$N)")/stat"; }

disc; was=$(sectors); go
check "a good disc: read to its end, then the install begins" 'grep -q "^TOUCHED partition" "$W/out" && grep -q "^DONE" "$W/out" && [ $(($(sectors) - was)) -ge $((SIZE / 512)) ]'
check "...and it says how far it is, before anything else" '[ "$(head -n 1 "$W/out")" = "PROGRESS 1 Checking the disc (0%)" ] && [ "$(grep -c "^PROGRESS 1 Checking the disc" "$W/out")" = 7 ]'
for at in start mid last; do
	disc "${!at}"; go
	check "a spot that can't be read ($at): said, and nothing is touched" 'grep -q "^ERROR Part of the disc can.t be read, so nothing was changed" "$W/out" && ! grep -q "TOUCHED\|DONE" "$W/out"'
done
disc $((last + 4096)); go
check "a spot past the system's file: no reason to stop" 'grep -q "^DONE" "$W/out"'
out; DISC=$W/none; go
check "a system that wasn't started from a disc like ours: as before" 'grep -q "^DONE" "$W/out" && grep -q "isn.t checked" "$LOG"'
echo "$pass passed, $failed failed"; [ "$failed" = 0 ]
