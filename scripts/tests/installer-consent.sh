#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# In the VM: sudo installer-consent.sh PATH/TO/g4-install. The installer writes only to the very disk that was
# agreed to, not to another that has taken its name, and refuses a disk that is too small or over 2 TB before
# anything on it is touched. Loop devices on files in a folder of its own; g4-install's own functions.
set -u; INST=$1; W=$(mktemp -d /var/tmp/consent.XXXX); pass=0; failed=0
off() { local l; for l in $(losetup -j "$1" -O NAME -n); do losetup -d "$l"; done; }
trap 'for i in "${W:?}"/*.img; do off "$i"; done; [ -z "${N:-}" ] || loopctl 0x4C81; rm -r "${W:?}"' EXIT
auto=0; ui=answers; MAC=PowerBook; TITLE=test; LOG=$W/log; exec 3>>"$LOG"
eval "$(sed -n '/^NEED_MIB=/p; /^declare -A A/p; /^ans() /p; /^say_line() /p; /^note() /p; /^starts() /p; /^mib() /p' "$INST")"
for f in msg fail part_of disk_id same_disk part_disk disk_fit choose_disk free_space choose_layout confirm new_part partition format; do
	eval "$(sed -n "/^$f() {/,/^}/p" "$INST")"
done
type same_disk disk_fit > /dev/null || exit 2
disks() { printf '%s\t1G\ttest\t%s\n' "$DEV" "$(disk_id "$DEV")"; }              # (the real one leaves loop devices out)
hformat() { dd if=/dev/zero of="${!#}" bs=1M count=1 status=none; }
wipefs() { [ -z "${SWAP_AT_WIPE:-}" ] || swap; command wipefs "$@"; }
partprobe() {   # this VM's kernel can't read Apple maps: its partitions, added by hand
	parted -sm "$1" unit B print | sed 1,2d | python3 -c '
import fcntl, struct, sys, os          # BLKPG: delete, then add, each partition
fd = os.open(sys.argv[1], os.O_RDONLY)
def blkpg(op, start, size, n):
    import ctypes
    p = ctypes.create_string_buffer(struct.pack("qqi64s64s", start, size, n, b"", b""), 152)
    fcntl.ioctl(fd, 0x1269, struct.pack("iiiP", op, 0, 152, ctypes.addressof(p)))
for l in sys.stdin:
    n, b, e, s = l.split(":")[:4]
    try: blkpg(2, 0, 0, int(n))
    except OSError: pass
    blkpg(1, int(b[:-1]), int(s[:-1]), int(n))' "$1"
	udevadm settle
}
swap() { losetup -d "$DEV"; sleep .5; losetup -P "$DEV" "$W/b.img" && touch "$W/swapped"; } 2>/dev/null
disk() { off "$W/$1.img" 2>/dev/null; rm -f "$W/$1.img"; truncate -s "$2" "$W/$1.img"; mkfs.ext4 -q -F -E nodiscard -N 1000 -O ^has_journal -L "$1" "$W/$1.img"; }
label() { blkid -p -s LABEL -o value "$W/$1.img"; }
agree() { A=([DISK]=$DEV [LAYOUT]=erase [CONFIRM]="erase $DEV $(disk_id "$DEV")"); }
go() { ( choose_disk; choose_layout; confirm; partition; [ -z "${SWAP_AT_FORMAT:-}" ] || { swap; partprobe "$DEV"; }; format; echo FORMATTED ) > "$W/out" 2>&1; }
check() { if eval "$2"; then echo "ok    $1"; pass=$((pass + 1)); else echo "FAIL  $1: $(tail -n 2 "$W/out")"; failed=$((failed + 1)); fi; }
fresh() { off "$W/a.img" 2>/dev/null; off "$W/b.img" 2>/dev/null; disk a 20G; disk b 20G; rm -f "$W/swapped"; DEV=/dev/$N; losetup -P "$DEV" "$W/a.img" || exit 2; }
# A loop device with a number nobody's "losetup -f" is given: between two disks its name is free, and in a
# shared VM another could take it.
N=loop$((10000 + $$ % 50000))
loopctl() { python3 -c 'import fcntl, os, sys; fcntl.ioctl(os.open("/dev/loop-control", os.O_RDWR), int(sys.argv[1], 16), int(sys.argv[2]))' "$1" "${N#loop}"; }
loopctl 0x4C80 || exit 2

fresh; agree; go
check "the disk agreed to is erased and formatted" 'grep -q FORMATTED "$W/out" && [ "$(blkid -p -s LABEL -o value "${DEV}p3")" = g4linux ]'
fresh; agree; swap; go
check "another disk (same size, no serial) with its name, before the installer starts: refused" 'grep -q ERROR "$W/out" && [ "$(label b)" = b ]'
fresh; A=([DISK]=$DEV [LAYOUT]=erase [CONFIRM]="erase $DEV"); go
check "agreement by name alone: refused" 'grep -q ERROR "$W/out" && [ "$(label a)" = a ]'
fresh; agree; ( choose_disk; choose_layout; confirm; swap; partition; echo WROTE ) > "$W/out" 2>&1
check "swapped after the agreement was checked: refused before the wipe" 'grep -q "ERROR.*any more" "$W/out" && [ "$(label b)" = b ]'
fresh; agree; parted -s "$W/b.img" mklabel mac unit MiB mkpart mine hfs 1 9 mkpart mine ext4 9 20479; mkfs.ext4 -q -F -E offset=$((9 * 1048576)) -L keep "$W/b.img" 1000000 2>/dev/null
SWAP_AT_FORMAT=1 go
check "swapped between partitioning and formatting: the new one can't take the name, and isn't formatted" '[ ! -e "$W/swapped" ] && [ "$(blkid -p -O $((9 * 1048576)) -s LABEL -o value "$W/b.img")" = keep ]'
fresh; agree; SWAP_AT_WIPE=1 go
check "swapped between the check and the wipe: the new one can't take the name, and isn't touched" '[ ! -e "$W/swapped" ] && [ "$(label b)" = b ]'
fresh; ( DISK=$DEV; DISK_ID=$(disk_id "$DEV"); same_disk "$(findmnt -no SOURCE /)" ) > "$W/out" 2>&1
check "a partition that is on another disk: refused" 'grep -q "ERROR.*isn.t on" "$W/out"'
off "$W/a.img"; off "$W/b.img"
while read -r t size; do
	disk "$t" "$size"; DEV=$(losetup -P --show -f "$W/$t.img"); agree; go
	check "a disk that is too $t ($size): refused, and untouched" 'grep -q "ERROR.*too small\|ERROR.*bigger than 2 TB" "$W/out" && [ "$(label "$t")" = "$t" ]'
	off "$W/$t.img"
done <<< $'small 4G\nbig 3T'
# The text installer: too small, said so, and another disk is asked for
disk small 4G; disk a 20G; S=$(losetup -P --show -f "$W/small.img"); DEV=$(losetup -P --show -f "$W/a.img"); G=$DEV
( ui=dialog; picks=("$S" "$G"); n=0; disks() { local d; for d in "$S" "$G"; do printf '%s\t1G\tx\t%s\n' "$d" "$(disk_id "$d")"; done; }
  D() { case "$*" in *"Choose the disk"*) cat "$W/pick" ;; *"can't be used"*) echo "$G" > "$W/pick"; echo TOLD >> "$W/told" ;; *) echo erase ;; esac; }
  echo "$S" > "$W/pick"; choose_disk; choose_layout; echo "chose $DISK $LAYOUT, id ok: $([ "$DISK_ID" = "$(disk_id "$G")" ] && echo yes)" ) > "$W/out" 2>&1
check "the text installer: a small disk is refused, then the next choice is taken" 'grep -q TOLD "$W/told" && grep -q "chose $G erase, id ok: yes" "$W/out" && [ "$(label small)" = small ]'
# What the installer says of a disk (its name, the Mac OS on it) and its ID are the same disk's. The real
# disks(), but it finds only the test's own loop device.
off "$W/a.img"; off "$W/small.img"
eval "$(sed -n '/^disks() {/,/^}/p' "$INST" | sed 's/zram|loop|sr/zram|sr/')"
for f in disk_model probe_disks; do eval "$(sed -n "/^$f() {/,/^}/p" "$INST")"; done
probe_only=1; MODEL=x MACHINE=x LIVE=/nonexistent; eval "$(sed -n '/^probe() {/,/^}/p' "$INST")"; installs() { :; }
lsblk() { case "$*" in "-dnpo NAME"*) echo "$DEV disk 0" ;; "-dno MODEL"*|"-dnpo "*) echo "$(command lsblk -dno SIZE "$DEV") by udev" ;; *) command lsblk "$@" ;; esac; }
name_of() { command blkid -p -s LABEL -o value "$DEV"; }
fresh; disks > "$W/out"
check "a disk's words and ID, nothing changed" 'grep -q "$(disk_id "$DEV")\$" "$W/out"'
( disk_model() { name_of; [ -e "$W/swapped" ] || swap; }; disks ) > "$W/out" 2>&1
check "swapped between its name being read and its ID: not listed with the other's ID" '[ -e "$W/swapped" ] && ! grep -q "$DEV" "$W/out"'
fresh; ( udevadm() { [ "$1" = info ] && echo disk/by-diskseq/1; }; disks ) > "$W/out" 2>&1
check "udev's record is of a disk that was there before: its model isn't used" 'grep -q "$DEV" "$W/out" && ! grep -q "by udev" "$W/out"'
fresh; ( disk_model() { name_of; }; parted() { [ -e "$W/swapped" ] || swap; command parted "$@"; }; probe ) > "$W/out" 2>&1
check "swapped while the list is made: made again, with the new disk's name and ID" '[ -e "$W/swapped" ] && [ "$(grep -c "^disk" "$W/out")" = 1 ] && grep "^disk" "$W/out" | grep -F "$(disk_id "$DEV")" | cut -f 4 | grep -qx b && tail -n 1 "$W/out" | grep -qx end'
fresh; ( disk_model() { name_of; }; sleep() { :; }; parted() { if [ "$(name_of)" = a ]; then swap; else losetup -d "$DEV"; command sleep .5; losetup -P "$DEV" "$W/a.img"; fi 2>/dev/null; }; probe; echo "exit $?" ) > "$W/out" 2>&1
check "changed over and over: no list, and it says so" 'grep -q "disks changed" "$W/out" && grep -q "exit 1" "$W/out" && ! grep -q "^disk\|^end" "$W/out"'
echo "$pass passed, $failed failed"; [ "$failed" = 0 ]
