#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# In the VM: sudo installer-disk-in-use.sh PATH/TO/g4-install. A disk with a volume open on it (twice) and swap space in
# use can be erased: the installer closes them first. One it can't close is named, and nothing on the disk is changed.
# Only the installer's own steps, on a loop device of this test's.
set -u; INST=$1; [ "$(id -u)" = 0 ] || { echo "run it with sudo (it needs a loop device)" >&2; exit 2; }
# In a view of its own of the disks: a program that starts one meanwhile, as other tests do, would keep this disk open.
[ -n "${INUSE_OWN:-}" ] || INUSE_OWN=1 exec unshare -m --propagation private bash "$0" "$@"
W=$(mktemp -d /var/tmp/inuse.XXXX); LOG=$W/log; : > "$LOG"; pass=0; failed=0; SLEEPER=""
truncate -s 9G "$W/img"; DISK=$(losetup -P --show -f "$W/img") || exit 2; P=${DISK}p
end() {
	[ -z "$SLEEPER" ] || kill "$SLEEPER" 2>/dev/null; wait 2>/dev/null
	swapoff "${P}4" 2>/dev/null; umount "$W/a" "$W/b" 2>/dev/null; losetup -d "$DISK"; rm -f "$W/img" "$LOG" "$W/said"; rmdir "$W/a" "$W/b" "$W"
}
trap end EXIT
check() { if eval "$2"; then echo "ok    $1"; pass=$((pass + 1)); else echo "FAIL  $1: $(tail -n 2 "$W/said")"; tail -n 6 "$LOG" | sed "s|^|      |"; failed=$((failed + 1)); fi; }
exec 3>>"$LOG"; mkdir "$W/a" "$W/b"
ui=answers auto=1 DISK_ID=test NEED_MIB=8192 LEFT=
eval "$(sed -n '/^fail() {/,/^}/p; /^note() /p; /^part_of() {/,/^}/p; /^map_text() /p; /^known_as_mapped() {/,/^}/p; /^mib() /p; /^starts() /p; /^new_part() {/,/^}/p; /^let_go() {/,/^}/p; /^to_let_go() /p; /^partition() {/,/^}/p; /^format() {/,/^}/p' "$INST")"
# (The VM's kernel doesn't know Apple's partition maps, as a Mac's does: partx tells it.)
partprobe() { partx -d "$1" 2>/dev/null; partx -a "$1" 2>/dev/null; udevadm settle; }
say_line() { echo "$1 $2"; }; same_disk() { :; }; started_on() { return 1; }; home_split() { :; }; free_space() { echo "1200 9000"; }
declare -F to_let_go > /dev/null || { to_let_go() { :; }; echo "(this installer doesn't close anything)"; }
fresh() {   # a disk as another system left it: a volume, and swap space
	umount "$W/a" "$W/b" 2>/dev/null; swapoff "${P}4" 2>/dev/null
	wipefs -aq "$DISK"; parted -s "$DISK" mklabel mac mkpart boot hfs 1MiB 9MiB mkpart data ext4 9MiB 1100MiB mkpart swap linux-swap 1100MiB 1132MiB > /dev/null 2>&1; partprobe "$DISK"
	mkfs.ext4 -q -F -E lazy_itable_init=0,lazy_journal_init=0 -L old "${P}3" && mkswap "${P}4" > /dev/null && mount "${P}3" "$W/a" && echo mine > "$W/a/file" || { echo "the trial disk couldn't be made"; exit 2; }
}
sum() { dd if="$DISK" bs=1M count=1140 status=none | sha256sum; }
run() { ( to_let_go; partition ) > "$W/said" 2>&1; }

fresh; mount "${P}3" "$W/b"; swapon "${P}4"; LAYOUT=erase
check "a disk with a volume open twice and its swap space in use is erased" 'run && parted -s "$DISK" print | grep -q g4linux && ! parted -s "$DISK" print | grep -q data'
check "...and the log says what was closed" 'grep -q "closed: ${P}3" "$LOG" && grep -q "swap space on ${P}4" "$LOG"'
check "...nothing of it is still open" '! findmnt --source "${P}3" > /dev/null && ! grep -q "^${P}4 " /proc/swaps'

fresh; ( cd "$W/a" && exec sleep 600 ) & SLEEPER=$!; sleep 1; sync; before=$(sum)
check "a volume a program is in stops the installation" '! run'
check "...it's named, in words that help" 'grep -q "still using this disk (${P}3), so nothing was changed" "$W/said"'
sync; check "...and the disk is as it was" '[ "$(sum)" = "$before" ] && [ "$(cat "$W/a/file")" = mine ]'
kill "$SLEEPER"; wait "$SLEEPER" 2>/dev/null; SLEEPER=""
check "with that program gone it goes on" 'run'

fresh; unshare -m --propagation private sleep 600 & SLEEPER=$!; sleep 1
check "a program with a view of its own of the disks keeps it open: that program is named" '! run && grep -q "(${P}3, by [a-z]*), so nothing was changed" "$W/said"'
kill "$SLEEPER"; wait "$SLEEPER" 2>/dev/null; SLEEPER=""
check "...and with it gone it goes on" 'run'

fresh; ( exec 9< "${P}2"; sleep 4 ) & sleep .5
check "a partition that's only being looked at for a moment: it waits, and goes on" 'run'

fresh; LAYOUT=free
check "beside another system, its open volume stays open and as it was" 'run && [ "$(cat "$W/a/file")" = mine ] && findmnt --source "${P}3" > /dev/null'

fresh; LAYOUT=manual ROOTPART=${P}3 BOOTPART=${P}2; mount -t tmpfs none "$W/b"
check "partitions chosen by hand are closed too, and nothing else is" 'run && ! findmnt --source "${P}3" > /dev/null && findmnt "$W/b" > /dev/null'
umount "$W/b"
echo "$pass passed, $failed failed"; [ "$failed" = 0 ]
