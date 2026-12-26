#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# G4 Linux started from a copy of the disc on a partition of the Mac's own disk: that disk is offered, with its free space only. It can't be erased,
# and the partition G4 Linux was started from is never written to, closed or moved, whatever is asked for. This tree's whole installer is run
# (--probe, --answers, and the text one with a stand-in for dialog), on a loop device laid out as such a Mac's disk; the copy of the system and
# what follows it are left out. Also: what the kernel knows of new partitions beside one in use. In the VM:
#   sudo scripts/tests/installer-started-here.sh        (INSTALLER=FILE: another g4-install)
set -u; [ "$(id -u)" = 0 ] || { echo "run it with sudo (it needs a loop device)" >&2; exit 2; }
# In a view of its own of the disks: /mnt/live is the test's, and nobody else has its partitions open.
[ -n "${HERE_OWN:-}" ] || HERE_OWN=1 exec unshare -m --propagation private bash "$0" "$@"
S=$(cd "$(dirname "$0")/../.." && pwd); W=$(mktemp -d /var/tmp/started-here.XXXXXX) || exit 2; DISK= pass=0 failed=0
end() { umount /mnt/live/cdrom 2>/dev/null; [ -z "$DISK" ] || losetup -d "$DISK"; umount /mnt 2>/dev/null; rm -rf "${W:?}"; }
trap end EXIT
mount -t tmpfs none /mnt && mkdir -p /mnt/live/cdrom /mnt/live/lower/etc $W/disc/g4linux $W/bin $W/dialog || exit 2
echo 'PRETTY_NAME="G4 Linux 27 Tasman"' > /mnt/live/lower/etc/os-release
head -c 20000000 /dev/urandom > $W/disc/g4linux/root.sfs; xorriso -as mkisofs -quiet -V G4LINUX -o $W/disc.iso $W/disc 2>/dev/null || exit 2

# The installer as it is, but: it knows this test's disk only, and has files and a target of its own; the copy and what follows are only noted.
sed -e 's|^LOG=.*|LOG=$HERE/log|; s|^LOCK=.*|LOCK=$HERE/lock|; s|^T=/mnt/target.*|T=$HERE/target|' \
	-e 's/(\$2 == "disk" || \$2 == "rbc")/$1 == ENVIRON["HERE_DISK"]/; s/grep -vE .^\/dev\/(zram|loop|sr). |/cat |/' \
	-e "/^# ---- The questions, then the work ----/i . $W/stand-ins" "${INSTALLER:-$S/installer/g4-install}" > $W/g4-install
cat > $W/stand-ins <<'X'
for f in choose_kernel copy_system configure bootloader finish; do eval "$f() { note \"stand-in: $f\"; }"; done
hformat() { note "hformat ${*: -1}"; head -c 65536 /dev/urandom | dd of="${*: -1}" bs=4k conv=notrunc status=none; }
D() { # dialog's: what it asked goes to a file; the answers are in $HERE/say, "TITLE=ANSWER"
	local title=; while [ $# -gt 0 ]; do [ "$1" != --title ] || title=$2; printf '%s|%s\n' "$title" "$1" >> "$HERE/asked"; shift; done
	[ "$ui" = dialog ] && sed -n "s|^$title=||p" "$HERE/say"
}
ask() { return 0; }; ask_keyboard() { KEYBOARD=us; }; ask_account() { USERNAME=test FULLNAME=Test PASSWORD=test1 HOST=mac; }; ask_timezone() { TZONE=UTC; }; reboot() { :; }
dialog() { case "$*" in *--gauge*) cat > /dev/null ;; esac; }
X
export HERE=$W; ln -s /bin/true $W/dialog/dialog
grep -q 'ENVIRON\["HERE_DISK"\]' $W/g4-install && grep -q '^LOG=.HERE/log' $W/g4-install && ! grep -q 'grep -vE .^/dev/(zram' $W/g4-install && bash -n $W/g4-install || { echo "the installer isn't as this test expects it"; exit 2; }

# A disk as Mac OS X's Disk Utility leaves it: "KIND MIB" for each part, with the free space in the map as well, as there. "mac": a volume with
# something in it; "medium": the disc's copy; "own": a partition someone made for Linux.
map() { python3 - "$W/img" "$@" <<'P'
import os, struct, sys
img, parts = sys.argv[1], [p.split(":") for p in sys.argv[2:]]
size = sum(int(m) for _, m in parts) * 2048 + 2048
f = open(img, "wb"); f.truncate(size * 512)
name = {"mac": b"Apple_HFS", "medium": b"Apple_HFS", "free": b"Apple_Free", "own": b"Apple_UNIX_SVR2"}
rows = [(1, 63, b"Apple", b"Apple_partition_map")]; at = 64
rows.append((at, 2048 - 64, b"", b"Apple_Free")); at = 2048
for kind, m in parts:
    rows.append((at, int(m) * 2048, b"" if kind == "free" else kind.encode(), name[kind])); at += int(m) * 2048
f.seek(0); f.write(struct.pack(">2sHI", b"ER", 512, size))
for n, (start, blocks, label, kind) in enumerate(rows, 1):
    f.seek(n * 512); f.write(struct.pack(">HHIII32s32sIII", 0x504D, 0, len(rows), start, blocks, label, kind, 0, blocks, 0x33).ljust(512, b"\0"))
for n, ((start, blocks, label, kind), p) in enumerate(zip(rows[2:], parts), 3):
    if p[0] in ("mac", "own"):
        f.seek(start * 512); f.write(os.urandom(6 << 20)); f.seek((start + blocks) * 512 - (6 << 20)); f.write(os.urandom(6 << 20))
        f.seek(start * 512 + 1024); f.write(b"H+")
    elif p[0] == "medium":
        f.seek(start * 512); f.write(open(os.path.dirname(img) + "/disc.iso", "rb").read())
P
}
# What each part of the disk holds: "FROM-MIB SUM" (its first and last 40 MB, where this test put something)
sums() { sync; blockdev --flushbufs $DISK; local a; for a in "$@"; do set -- ${a/:/ }; { dd if=$W/img bs=1M skip=$1 count=40 status=none; dd if=$W/img bs=1M skip=$(($1 + $2 - 40)) count=40 status=none; } | sha256sum | cut -c1-16; done; }
map_sum() { sync; dd if=$W/img bs=1M count=1 status=none | sha256sum | cut -c1-16; }
fresh() {   # fresh KIND:MIB...: the disk, its copy of the disc open, as after the start. PLACES: where the parts are; MEDIUM: the copy's partition
	umount /mnt/live/cdrom 2>/dev/null; [ -z "$DISK" ] || losetup -d $DISK; DISK=; udevadm settle; rm -f $W/log; map "$@"
	DISK=$(losetup -f --show $W/img) || exit 2; export HERE_DISK=$DISK; partprobe $DISK; udevadm settle
	local at=1 n=3 p; PLACES=(); MEDIUM=; for p in "$@"; do
		case $p in free:*) ;; *) PLACES+=("$at:${p#*:}") ;; esac
		[ "${p%:*}" != medium ] || MEDIUM=${DISK}p$n; at=$((at + ${p#*:})) n=$((n + 1)); done
	mount -t iso9660 -o ro $MEDIUM /mnt/live/cdrom || { echo "the trial disk couldn't be made"; exit 2; }
	before=$(sums "${PLACES[@]}") mapped=$(map_sum)
}
check() { if eval "$2"; then echo "ok    $1"; pass=$((pass + 1)); else echo "FAIL  $1"; tail -n 3 $W/said | sed 's/^/        /'; tail -n 8 $W/log | sed 's/^/      | /'; failed=$((failed + 1)); fi; }
probe() { bash $W/g4-install --probe > $W/said 2>&1; }
id() { sed -n "s|^disk\t$DISK\t.*\t\([^\t]*\)\t[^\t]*$|\1|p" $W/probed; }
answers() { probe; cp $W/said $W/probed; printf '%s\n' "DISK=$DISK" "LAYOUT=$1" "CONFIRM=$1 $DISK $(id)" USERNAME=test PASSWORD=test1 | PATH=${2:-$PATH} bash $W/g4-install --answers > $W/said 2>&1; }
by_hand() { : > $W/asked; printf '%s\n' "How to use $DISK=manual" "Where to install=$DISK" "The system partition=$1" "The boot partition=$2" "Stop?=" > $W/say; PATH=$W/dialog:$PATH script -qec "bash $W/g4-install" /dev/null > $W/said 2>&1 < /dev/null; }     # (it writes to its terminal)
said() { grep -q "$1" $W/said; }
kept() { [ "$(sums "${PLACES[@]}")" = "$before" ]; }
untouched() { kept && [ "$(map_sum)" = "$mapped" ]; }
in_use() { [ "$(findmnt -no SOURCE /mnt/live/cdrom)" = $MEDIUM ] && cmp -s /mnt/live/cdrom/g4linux/root.sfs $W/disc/g4linux/root.sfs; }
as_mapped() { # every partition in the map is where the kernel has it, and there are no others
	diff <(LC_ALL=C parted -sm $DISK unit s print | awk -F: '$1 ~ /^[0-9]+$/ { print $1, $2 + 0, $4 + 0 }' | sort -n) \
		<(for p in /sys/class/block/${DISK##*/}/${DISK##*/}p*; do echo "$(cat $p/partition) $(cat $p/start) $(cat $p/size)"; done | sort -n); }
new_at() { # the two new partitions, in MiB: inside FROM..TO
	LC_ALL=C parted -sm $DISK unit MiB print | awk -F: -v a=$1 -v b=$2 '$6 == "bootstrap" || $6 == "g4linux" { n++; if ($2 + 0 < a || $3 + 0 > b + .1) bad = 1 } END { exit !(n == 2 && !bad) }'; }

beside() {   # beside WORDS FROM TO PART...: what must hold on every such disk
	local what=$1 from=$2 to=$3; shift 3; echo "-- $what"
	fresh "$@"; probe
	check "the disk is listed, with its free space" 'said "^disk.$DISK" && [ "$(awk -F"\t" "\$1 == \"disk\" { print \$6 }" $W/said)" -ge $((to - from - 3)) ]'
	check "...and what G4 Linux was started from" 'grep -qxF "medium	$DISK	$MEDIUM" $W/said'
	answers erase
	check "it can't be erased, with a sentence that says why" 'said "^ERROR G4 Linux was started from this disk, so it can.t be erased" && ! said ^DONE'
	check "...and the whole disk is as it was" 'untouched && in_use'
	answers free
	check "installing in the free space goes through" 'said ^DONE && grep -q "stand-in: finish" $W/log'
	check "...with both new partitions in it, and formatted" 'new_at $from $to && [ "$(blkid -p -o value -s LABEL $(sed -n "s/.* system: //p" $W/log))" = g4linux ]'
	check "...the kernel knows them, without a restart, exactly as the map has them" 'as_mapped'
	check "...every other partition is the same, bit by bit" 'kept'
	check "...and the disc's copy is still open, with its own number" in_use
}
#      where the biggest free space is       the disk's parts
beside "as that Mac's: free space before the disc's copy" 813 9813    mac:300 free:128 mac:384 free:9000 medium:200 free:16
beside "the disc's copy in front of the free space"       829 9829    mac:300 free:128 mac:200 medium:200 free:9000 mac:60
beside "the free space in two, the disc's copy between"   9501 18601  mac:300 free:9000 medium:200 free:9100 mac:60

echo "-- by hand"
D1="mac:300 free:128 own:8 own:8300 medium:200 free:64"
fresh $D1; by_hand ${DISK}p6 ${DISK}p5
check "the disc's copy isn't among the partitions to choose from, all the others are" \
	'! grep -qxF "The system partition|$MEDIUM" $W/asked && ! grep -qxF "The boot partition|$MEDIUM" $W/asked && [ "$(grep -cxE "The system partition\\|${DISK}p[356]" $W/asked)" = 3 ]'
check "...erasing isn't offered, and it says why" '! grep -qxF "How to use $DISK|erase" $W/asked && grep -q "^How to use $DISK|G4 Linux was started from this disk, so it can.t be erased" $W/asked'
PLACES=(1:300 8737:200); check "...and the two chosen are used, nothing else" 'grep -q "stand-in: finish" $W/log && [ "$(sums "${PLACES[@]}")" = "$(sed -n "1p;4p" <<<"$before")" ] && in_use'
for which in system boot; do
	fresh ${D1/medium:200/medium:8400}; if [ $which = system ]; then by_hand $MEDIUM ${DISK}p5; else by_hand ${DISK}p6 $MEDIUM; fi
	check "the disc's copy as the $which partition all the same: refused, and the whole disk is as it was" '! grep -q "stand-in" $W/log && grep -q "FAILED:" $W/log && untouched && in_use'
	sed -n 's/.*FAILED: /        /p' $W/log
done

echo "-- no room"
fresh mac:9000 medium:200 free:300; by_hand x y
check "too little free space: said so, and only by hand is left" 'grep -q "^How to use $DISK|.*less than 8 GB of free space" $W/asked && ! grep -qxF "How to use $DISK|free" $W/asked'
answers free; check "...and refused by the answers" 'said "^ERROR .*less than 8 GB of free space" && untouched && in_use'

echo "-- a kernel that isn't told of the new partitions"
P=$(command -v parted)
stand() { printf '#!/bin/bash\n%s "$@"; r=$?; case "$*" in *" set "*) %s ;; esac; exit $r\n' "$P" "$1" > $W/bin/parted; printf '#!/bin/sh\n' > $W/bin/partprobe; chmod 755 $W/bin/*; }
for how in none elsewhere; do
	fresh mac:300 free:128 mac:384 free:9000 medium:200 free:16
	# (the second: its number is still an older partition's, over the second Mac OS X)
	# (udev looks into a partition that has just come: it can't be taken away for that moment)
	gone="udevadm settle; for i in 1 2 3 4 5 6 7 8 9; do partx -d --nr 4 $DISK 2> /dev/null; [ -e /sys/class/block/${DISK##*/}p4 ] || break; sleep .3; done"
	if [ $how = none ]; then stand "$gone"; else stand "$gone; addpart $DISK 4 $((429 * 2048)) $((300 * 2048))"; fi
	answers free "$W/bin:$PATH"
	check "$([ $how = none ] && echo "it has no such partition" || echo "it has an older one of that number"): stopped before anything is formatted, and said so" \
		'said "^ERROR The new partitions on $DISK can.t be used until" && ! grep -q "hformat\|stand-in" $W/log && kept && in_use'
done
sed -n 's/^ERROR /        /p' $W/said
echo "$pass passed, $failed failed"; [ "$failed" = 0 ]
