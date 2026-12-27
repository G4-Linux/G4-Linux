#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# In the VM: sudo installer-consent.sh PATH/TO/g4-install. The installer writes only to the very disk that was
# agreed to, not to another that has taken its name, and refuses a disk that is too small or over 2 TB before
# anything on it is touched. Loop devices on files in a folder of its own; g4-install's own functions.
set -u; INST=$1
[ "$(id -u)" = 0 ] || { echo "installer-consent.sh: run it with sudo (it needs loop devices)" >&2; exit 2; }
W=$(mktemp -d /var/tmp/consent.XXXX); pass=0; failed=0
off() { local l; for l in $(losetup -j "$1" -O NAME -n); do losetup -d "$l"; done; }
loop() { losetup -P --show -f "$1" || { echo "installer-consent.sh: no loop device for $1" >&2; return 1; }; }   # ("|| exit 2" where it's used)
trap 'for i in "${W:?}"/*.img; do off "$i"; done; [ -z "${N:-}" ] || loopctl 0x4C81; rm -r "${W:?}"' EXIT
auto=0; ui=answers; MAC=PowerBook; TITLE=test; LOG=$W/log DISC=$W/none/g4linux/root.sfs; exec 3>>"$LOG"
eval "$(sed -n '/^NEED_MIB=/p; /^FW_LINE=/p; /^SYSTEM_MIB=/p; /^HOME_MIB=/p; /^has_home() /p; /^map_text() /p; /^FAR=/p; /^declare -A A/p; /^ans() /p; /^say_line() /p; /^note() /p; /^starts() /p; /^mib() /p' "$INST")"
for f in medium medium_disk started_on map_of keep_medium known_as_mapped msg fail part_of disk_id same_disk part_disk disk_module disk_fit fw_line home_split choose_disk free_space choose_layout confirm new_part partition format; do
	eval "$(sed -n "/^$f() {/,/^}/p" "$INST")"
done
type same_disk disk_fit > /dev/null || exit 2
to_let_go() { :; }     # (installer-disk-in-use.sh's)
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
fresh() { off "$W/a.img" 2>/dev/null; off "$W/b.img" 2>/dev/null; disk a 20G; disk b 20G; rm -f "$W/swapped"; DEV=/dev/$N; losetup -P "$DEV" "$W/a.img" || { echo "installer-consent.sh: no loop device" >&2; exit 2; }; }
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
	disk "$t" "$size"; DEV=$(loop "$W/$t.img") || exit 2; agree; go
	check "a disk that is too $t ($size): refused, and untouched" 'grep -q "ERROR.*too small\|ERROR.*bigger than 2 TB" "$W/out" && [ "$(label "$t")" = "$t" ]'
	off "$W/$t.img"
done <<< $'small 4G\nbig 3T'
# An older Mac (its firmware reads a disk's first 128 GiB only) with a bigger disk: /home on its own
eval "real_$(declare -f fw_line)"; fw_line() { [ "$(mib "$1")" -gt "$FW_LINE" ]; }   # (a loop device has no controller)
big() { off "$W/h.img" 2>/dev/null; rm -f "$W/h.img"; truncate -s "${1:-200G}" "$W/h.img"; DEV=$(loop "$W/h.img") || exit 2; }
ends() { LC_ALL=C parted -sm "$DEV" unit MiB print | awk -F: -v n="$1" '$6 == n { sub(/MiB/, "", $3); print int($3) }'; }
starts_at() { LC_ALL=C parted -sm "$DEV" unit B print | awk -F: -v n="$1" '$6 == n { sub(/B/, "", $2); print $2 }'; }
# (by place: once parted has read the disk, the partitions added by hand above are gone)
lab() { blkid -p -O "$(starts_at "$1")" -s LABEL -o value "$DEV" 2>/dev/null; }
big; agree; go
check "a 200 GB disk in an older Mac: the system whole below 128 GiB, /home after it" 'grep -q FORMATTED "$W/out" && [ "$(ends g4linux)" -le 131072 ] && [ "$(ends g4home)" -gt 200000 ] && [ "$(lab g4linux)" = g4linux ] && [ "$(lab g4home)" = g4home ]'
big 131072M; agree; go
check "a disk of exactly 128 GiB: one partition" 'grep -q FORMATTED "$W/out" && [ "$(lab g4linux)" = g4linux ] && [ -z "$(ends g4home)" ]'
big 131000M; agree; go
check "just under: one partition" 'grep -q FORMATTED "$W/out" && [ "$(lab g4linux)" = g4linux ] && [ -z "$(ends g4home)" ]'
big 131200M; agree; go
check "just over: the system below the line, /home after it" 'grep -q FORMATTED "$W/out" && [ "$(ends g4linux)" -le 131072 ] && [ "$(lab g4home)" = g4home ]'
big; parted -s "$DEV" mklabel mac unit MiB mkpart osx hfs+ 1 60000; A=([DISK]=$DEV [LAYOUT]=free [CONFIRM]="free $DEV $(disk_id "$DEV")"); go
check "the same, in its free space: the partition that was there is kept" 'grep -q FORMATTED "$W/out" && [ "$(ends osx)" = 60000 ] && [ "$(ends g4linux)" -le 131072 ] && [ -n "$(ends g4home)" ]'
big 131500M; parted -s "$DEV" mklabel mac unit MiB mkpart osx hfs+ 1 98000; A=([DISK]=$DEV [LAYOUT]=free [CONFIRM]="free $DEV $(disk_id "$DEV")"); go
check "free space that ends just past the line: one partition, up to it, no sliver of a /home" 'grep -q FORMATTED "$W/out" && [ "$(ends g4linux)" = 131072 ] && [ -z "$(ends g4home)" ] && [ "$(ends osx)" = 98000 ]'
big; parted -s "$DEV" mklabel mac unit MiB mkpart osx hfs+ 1 60000; A=([DISK]=$DEV [LAYOUT]=free [CONFIRM]="free $DEV $(disk_id "$DEV")")
( new_part() { :; }; choose_disk; choose_layout; confirm; partition; echo WROTE ) > "$W/out" 2>&1
check "a failure part-way, in the free space: says new, empty partitions may be left" 'grep -q "ERROR.*empty partitions may have been left" "$W/out" && [ "$(ends osx)" = 60000 ]'
big; agree; ( new_part() { :; }; choose_disk; choose_layout; confirm; partition; echo WROTE ) > "$W/out" 2>&1
check "the same when the whole disk is erased: doesn't say nothing was changed" 'grep -q ERROR "$W/out" && ! grep -q "Nothing that was there" "$W/out"'
( mkdir "$W/m"; off "$W/a.img"; disk a 1G; mount -o loop "$W/a.img" "$W/m"; mkdir "$W/m/home"; chattr +i "$W/m/home"; touch "$W/m/home/x" 2>/dev/null && echo WROTE
  off "$W/b.img"; disk b 1G; mount -o loop "$W/b.img" "$W/m/home" && touch "$W/m/home/x" && echo MOUNTED; umount "$W/m/home" "$W/m"; rmdir "$W/m" ) > "$W/out" 2>&1
check "the folder under /home: not written to while /home isn't mounted, as usual when it is" 'grep -q MOUNTED "$W/out" && ! grep -q WROTE "$W/out"'
# Stopped before the go-ahead: the text installer's last question answered Stop, and the graphical
# one closed before Install (it then never sends CONFIRM). Not a byte of the disk may change.
big 131200M; parted -s "$DEV" mklabel mac unit MiB mkpart osx hfs+ 1 60000; mkfs.ext4 -q -F -E nodiscard,offset=1048576 -L keep "$DEV" 1000000 2>/dev/null; sync
sum() { sync; blockdev --flushbufs "$DEV"; python3 -c '
import hashlib, os, sys                 # the holes skipped, their places counted
f = os.open(sys.argv[1], os.O_RDONLY); h = hashlib.sha256(); p = 0
while True:
    try: p = os.lseek(f, p, os.SEEK_DATA)
    except OSError: break
    e = os.lseek(f, p, os.SEEK_HOLE)
    while p < e:
        b = os.pread(f, min(1 << 20, e - p), p)
        if b.strip(b"\0"): h.update(b"%d:" % p + b)
        p += len(b)
print(h.hexdigest())' "$W/h.img"; }
was=$(sum)
for l in erase free; do
	( ui=dialog; dialog() { echo ASKED; return 1; }; USERNAME=a FULLNAME=a HOST=a KEYBOARD=a TZONE=a DISK=$DEV DISK_ID=$(disk_id "$DEV") LAYOUT=$l; confirm; partition; format; echo WROTE ) > "$W/out" 2>&1 < /dev/null
	check "stopped at the last question ($l): not a byte changed" '! grep -q "WROTE\|ERROR" "$W/out" && [ "$(sum)" = "$was" ]'
	A=([DISK]=$DEV [LAYOUT]=$l); go
	check "the graphical installer closed before Install ($l): not a byte changed" 'grep -q "ERROR.*Nothing was changed" "$W/out" && [ "$(sum)" = "$was" ]'
done
big; parted -s "$DEV" mklabel mac unit MiB mkpart osx hfs+ 1 128000; A=([DISK]=$DEV [LAYOUT]=free [CONFIRM]="free $DEV $(disk_id "$DEV")"); go
check "free space only past the line: refused, nothing made" 'grep -q "ERROR.*first 128 GB" "$W/out" && [ -z "$(ends g4linux)" ]'
fresh; agree; DISK=$DEV DISK_ID=$(disk_id "$DEV"); B=$(loop "$W/b.img") || exit 2; mkdir -p "$W/none"
( BOOTPART=$DEV ROOTPART=$DEV HOMEPART=$B; same_disk() { [ -z "${1:-}" ] || [ "$1" != "$B" ] || fail "$1 isn't on $DISK"; }; mkfs.ext4() { [ "${!#}" != "$B" ] || echo WROTE; }; format ) > "$W/out" 2>&1
check "/home's partition is on another disk: not formatted" 'grep -q "ERROR.*isn.t on" "$W/out" && ! grep -q WROTE "$W/out" && [ "$(label b)" = b ]'
off "$W/a.img"; off "$W/b.img"; big
fw_line() { real_fw_line "$@"; }; agree; go
check "a 200 GB disk with no such limit: one partition, as ever" 'grep -q FORMATTED "$W/out" && [ "$(ends g4linux)" -gt 200000 ] && [ -z "$(ends g4home)" ]'
off "$W/h.img"
# The text installer: too small, said so, and another disk is asked for
disk small 4G; disk a 20G; S=$(loop "$W/small.img") || exit 2; DEV=$(loop "$W/a.img") || exit 2; G=$DEV
( ui=dialog; picks=("$S" "$G"); n=0; disks() { local d; for d in "$S" "$G"; do printf '%s\t1G\tx\t%s\n' "$d" "$(disk_id "$d")"; done; }
  me=$BASHPID; asks() { echo . >> "$W/asks"; [ "$(wc -l < "$W/asks")" -le 10 ] || { echo "asked more than 10 times: stopped"; kill "$me"; }; }
  D() { asks >&2; case "$*" in *"Choose the disk"*) cat "$W/pick" ;; *"can't be used"*) echo "$G" > "$W/pick"; echo TOLD >> "$W/told" ;; *) echo erase ;; esac; }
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
check "changed over and over: no list, and it says so" 'grep -q "disks changed" "$W/out" && grep -q "exit 3" "$W/out" && ! grep -q "^disk\|^end" "$W/out"'
# An older Mac's big disk, in that list: which ways of using it would give /home its own partition, and
# free space the Mac couldn't start from isn't offered.
fw_line() { [ "$(mib "$1")" -gt "$FW_LINE" ]; }
seen() { ( disk_model() { echo x; }; probe ) > "$W/out" 2>&1; echo "$(grep -F "$(disk_id "$DEV")" "$W/out" | cut -f 1,6) $(grep '^home' "$W/out" | cut -f 3,4)" | tr '\t' ' '; }
off "$W/a.img"; off "$W/b.img"; was=
for l in "200G 60000" "200G 128000" "131500M 98000" "100G 60000"; do
	big "${l% *}"; parted -s "$DEV" mklabel mac unit MiB mkpart osx hfs+ 1 "${l#* }"; was="$was$(seen); "
done
check "a big disk in an older Mac: the list says where /home goes, and leaves out space past the line" '[[ "$was" =~ ^"disk 144"[0-9]{3}" erase free 40; disk 0 erase far 40; disk 33"[0-9]{3}" erase cut 40; disk 42"[0-9]{3}" ; "$ ]] || { echo "$was" >> "$W/out"; false; }'
off "$W/h.img"
echo "$pass passed, $failed failed"; [ "$failed" = 0 ]
