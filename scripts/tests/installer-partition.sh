#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The installer's own partition() and format() on loop devices: they make the partitions a G4 needs, and write to nothing else. A whole disk; the
# free space between somebody's partitions, two of them with the names of the new ones; partitions chosen by hand; a /home of its own past the
# firmware's limit; and what must be refused before a byte is written. In the VM:
#   sudo scripts/tests/installer-partition.sh        (INSTALLER=FILE: another g4-install)
# The installer is taken whole, up to its questions, so that a function it's given later isn't missing here. hformat and hvol are the G4's own, from
# the build root (BR=FOLDER): Debian has no hfsutils any more.
set -u; [ "$(id -u)" = 0 ] || { echo "run it with sudo (it needs loop devices)" >&2; exit 2; }
S=$(cd "$(dirname "$0")/../.." && pwd); BR=${BR:-$(getent passwd "${SUDO_USER:-root}" | cut -d: -f6)/work/buildroot-ppc}
Q=$(command -v qemu-ppc-static || command -v qemu-ppc); [ -n "$Q" ] && [ -x "$BR/usr/bin/hformat" ] || { echo "it needs qemu-ppc, and hfsutils in $BR" >&2; exit 2; }
W=$(mktemp -d /var/tmp/partition.XXXXXX) || exit 2; DISK= OTHER= pass=0 failed=0
trap 'for l in $DISK $OTHER; do losetup -d "$l"; done; rm -rf "${W:?}"' EXIT
mkdir -p "$W/live/etc" "$W/bin"
for p in hformat hvol hmount humount; do printf '#!/bin/sh\nHOME=%s exec %s -cpu 7447a -L %s %s/usr/bin/%s "$@"\n' "$W" "$Q" "$BR" "$BR" $p > "$W/bin/$p"; done; chmod 755 "$W/bin/"*
export PATH=$W/bin:$PATH

# The installer, with a log and folders of this test's; after its functions, the two steps instead of the questions. PART: what else to set, or a stand-in.
sed -e "s|^LIVE=[^ ]*|LIVE=$W/live|; s|^T=[^ ]*|T=$W/target|; s|^LOG=.*|LOG=$W/log|; s|^LOCK=[^ ]*|LOCK=$W/lock|" \
	-e '/^# ---- The questions, then the work ----/,$d' "${INSTALLER:-$S/installer/g4-install}" > "$W/install"
cat >> "$W/install" <<'X'
eval "$PART"
partition; format
echo "MADE boot=$BOOTPART system=$ROOTPART home=${HOMEPART:-}"
X
grep -q "^LOG=$W/log" "$W/install" && grep -q '^partition() {' "$W/install" && grep -q '^format() {' "$W/install" && ! grep -q '^choose_disk;' "$W/install" && bash -n "$W/install" ||
	{ echo "the installer isn't as this test expects it"; exit 2; }
go() { PART="DISK=$DISK; DISK_ID=\$(disk_id $DISK); $1" bash "$W/install" --answers > "$W/said" 2>&1; }
check() { if eval "$2"; then echo "ok    $1"; pass=$((pass + 1)); else echo "FAIL  $1"; { tail -n 3 "$W/said"; tail -n 6 "$W/log"; } 2>/dev/null | sed 's/^/      | /'; failed=$((failed + 1)); fi; }

# "NUMBER FIRST-MIB MIB NAME TYPE" of each partition, from the map itself (parted leaves the type out)
map() { sync; python3 - "$W/img" <<'P'
import struct, sys
f = open(sys.argv[1], "rb"); n = count = 1
while n <= count:
    f.seek(n * 512); sig, _, count, start, blocks, name, kind = struct.unpack(">HHIII32s32s", f.read(80))
    assert sig == 0x504D
    if kind.rstrip(b"\0") != b"Apple_Free": print(n, start / 2048, blocks / 2048, name.rstrip(b"\0").decode() or "-", kind.rstrip(b"\0").decode())
    n += 1
P
}
sum() { sync; dd if="$W/img" bs=1M skip="$1" count="$2" status=none | sha256sum | cut -c1-16; }   # sum FIRST-MIB MIB
all() { sync; sha256sum < "$W/img" | cut -c1-16; }
fresh() {   # fresh SIZE [parted's words]: a new disk, with something in every partition of it
	[ -z "$DISK" ] || losetup -d "$DISK"; DISK=; udevadm settle; rm -f "$W/img" "$W/log"; truncate -s "$1" "$W/img"; shift
	[ $# = 0 ] || parted -s "$W/img" mklabel mac unit MiB "$@" || exit 2
	[ $# = 0 ] || map | while read -r _ first size _ kind; do [ "$kind" = Apple_partition_map ] || dd if=/dev/urandom of="$W/img" bs=1M seek="${first%.*}" count=$((${size%.*} < 40 ? ${size%.*} : 40)) conv=notrunc status=none; done
	DISK=$(losetup --show -f "$W/img") || exit 2; partprobe "$DISK"; udevadm settle; before=$(map 2>/dev/null)
}
now() { echo "${DISK}p$1"; }
fs() { blkid -p -s TYPE -s LABEL -o value "$1" 2>/dev/null | sort | tr '\n' ' '; }
boot_ok() {   # the boot partition: HFS by the G4's own tools, called bootstrap, with an ID for fstab
	hmount "$1" > /dev/null && [ "$(hvol "$1" | sed -n 's/^Volume name is "\(.*\)".*/\1/p')" = bootstrap ] && [ "$(dd if="$1" bs=1 skip=1140 count=8 status=none | tr -d '\0' | wc -c)" -gt 0 ]; }

echo "-- a whole disk, somebody's before"
fresh 900M mkpart Backup hfs 1 500 mkpart g4linux ext4 500 890; go LAYOUT=erase
check "it's done" 'grep -qx "MADE boot=$(now 2) system=$(now 3) home=" "$W/said"'
check "the map: the boot partition of 8 MB, and the system to the disk's end; nothing else" '[ "$(map | tr "\n" ";")" = "1 0.00048828125 0.03076171875 Apple Apple_partition_map;2 1.0 8.0 bootstrap Apple_Bootstrap;3 9.0 890.0 g4linux Apple_UNIX_SVR2;" ]'
check "the system's: ext4, called g4linux, and without errors" '[ "$(fs "$(now 3)")" = "ext4 g4linux " ] && e2fsck -fn "$(now 3)" > /dev/null 2>&1'
check "the boot partition's: HFS that the G4's own tools read, with an ID" 'boot_ok "$(now 2)"'

echo "-- the free space between somebody's partitions, two of them called bootstrap and g4linux"
fresh 2G mkpart Leopard hfs 1 300 mkpart bootstrap hfs 300 308 mkpart g4linux ext4 308 700 mkpart Files hfs 1700 2047 set 3 boot on
was="$(sum 1 699) $(sum 1700 347)"; go LAYOUT=free
check "it's done, in new partitions" 'grep -qx "MADE boot=$(now 6) system=$(now 7) home=" "$W/said"'
check "the four that were there: with their numbers, places, names and types" '[ "$(comm -12 <(map | sort) <(sort <<< "$before"))" = "$(sort <<< "$before")" ]'
check "...and bit for bit as they were" '[ "$(sum 1 699) $(sum 1700 347)" = "$was" ]'
check "the new ones: inside the free space, one after the other" 'map | awk "\$4 == \"bootstrap\" && \$2 >= 700 { b = \$2 + \$3; n++; if (\$3 != 8) bad = 1 } \$4 == \"g4linux\" && \$2 >= 700 { g = \$2; e = \$2 + \$3; n++ } END { exit !(n == 2 && !bad && g >= b && e <= 1700 && e > 1690) }"'
check "...and formatted" '[ "$(fs "$(now 7)")" = "ext4 g4linux " ] && boot_ok "$(now 6)"'

echo "-- by hand"
fresh 2G mkpart Leopard hfs 1 300 mkpart boot hfs 300 310 mkpart Linux ext4 310 1300 mkpart Files hfs 1300 2047
was="$(sum 0 300) $(sum 1300 748)"; go "LAYOUT=manual; ROOTPART=$(now 4); BOOTPART=$(now 3)"
check "it's done, in the two that were chosen" 'grep -qx "MADE boot=$(now 3) system=$(now 4) home=" "$W/said" && [ "$(fs "$(now 4)")" = "ext4 g4linux " ] && boot_ok "$(now 3)"'
check "the map and the others: bit for bit as they were" '[ "$(sum 0 300) $(sum 1300 748)" = "$was" ]'

echo "-- a disk past what the firmware can read (here: past 1200 MB)"
OLD='fw_line() { [ "$(mib "$1")" -gt "$FW_LINE" ]; }; FW_LINE=1200 SYSTEM_MIB=900 HOME_MIB=100 NEED_MIB=500'
fresh 2G; go "LAYOUT=erase; $OLD"
check "a third partition, for /home: the system ends below the line" 'grep -qx "MADE boot=$(now 2) system=$(now 3) home=$(now 4)" "$W/said" && map | awk "\$4 == \"g4linux\" { e = \$2 + \$3 } \$4 == \"g4home\" { h = \$2; l = \$2 + \$3 } END { exit !(e == 909 && h == e && l > 2040) }"'
check "...all three formatted" '[ "$(fs "$(now 3)")" = "ext4 g4linux " ] && [ "$(fs "$(now 4)")" = "ext4 g4home " ] && boot_ok "$(now 2)"'

echo "-- what must be refused, with the disk as it was to the last byte"
refused() { check "$1" "grep -q '^ERROR .*$2' '$W/said' && ! grep -q ^MADE '$W/said' && [ \"\$(all)\" = '$was' ] && [ \"\$(sha256sum < $W/other | cut -c1-16)\" = '$theirs' ]"; }
truncate -s 1G "$W/other"; parted -s "$W/other" mklabel mac unit MiB mkpart Linux ext4 1 1000; head -c 9000000 /dev/urandom | dd of="$W/other" bs=1M seek=1 conv=notrunc status=none
OTHER=$(losetup --show -f "$W/other") || exit 2; partprobe "$OTHER"; udevadm settle; theirs=$(sha256sum < "$W/other" | cut -c1-16)
fresh 2G mkpart Leopard hfs 1 300 mkpart boot hfs 300 310 mkpart Linux ext4 310 1300; was=$(all)
for l in erase free manual; do go "LAYOUT=$l; ROOTPART=$(now 4); BOOTPART=$(now 3); DISK_ID=\$(disk_id $OTHER)"; refused "another disk than the one agreed to ($l)" "the disk you chose any more"; done
go "LAYOUT=manual; ROOTPART=${OTHER}p2; BOOTPART=$(now 3)"; refused "a system partition on another disk" "so it was left alone"
echo "$pass passed, $failed failed"; [ "$failed" = 0 ]
