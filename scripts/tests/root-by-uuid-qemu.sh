#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# g4linux.root=UUID (kernel/patches/linux/0021) in the emulated G4: the kernel finds the system's disk
# when its name has moved, takes root='s when there is a copy with the same UUID, and falls back to
# root= when no disk has it. Tiny disks holding only a busybox: each start takes a minute or two.
#   G4_KERNEL=vmlinux scripts/tests/root-by-uuid-qemu.sh      in the forge VM
set -u
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; WORK="${G4_WORK:-$HOME/work}"
KERNEL=${G4_KERNEL:-$ROOT/out/kernel/current/vmlinux}
. "$ROOT/scripts/tests/own-procs.sh"
QEMU_PG=; mkdir -p "$WORK/tmp"; T=$(mktemp -d "$WORK/tmp/root-uuid.XXXXXX"); fail=0
trap 'group_stop "$QEMU_PG"; rm -r "${T:?}"' EXIT
mkdir -p "$T/r/bin" "$T/r/dev" "$T/r/proc" "$T/cpio"
(cd "$T/cpio" && xz -dc "$WORK/live/initramfs.xz" | cpio -id --quiet 2>/dev/null)
bb=$(find "$T/cpio" -name busybox -type f | head -n 1); [ -n "$bb" ] || { echo "no busybox in $WORK/live/initramfs.xz"; exit 2; }
cp "$bb" "$T/r/bin/busybox"
cat > "$T/r/init" <<'EOF'
#!/bin/busybox sh
/bin/busybox mount -t devtmpfs dev /dev 2>/dev/null
echo "== started from $(/bin/busybox cat /name)" > /dev/ttyS0
while :; do /bin/busybox sleep 60; done
EOF
chmod 755 "$T/r/init"
U=1b4e28ba-2fa1-11d2-883f-b9a761bde3fb V=6fa459ea-ee8a-4ca4-894e-db77e160355e
img() { echo "$1" > "$T/r/name"; rm -f "$T/$1.img"; mke2fs -q -F -t ext4 -U "$2" -d "$T/r" "$T/$1.img" 24M; }
img mine $U; img copy $U; img other $V; truncate -s 24M "$T/blank.img"
start() {   # start WHAT WANT-DISK WANT-LINE ROOT UUID DISK...
	local what=$1 disk=$2 line=$3 root=$4 uuid=$5 i=0 n=0 d drives=(); shift 5
	for d in "$@"; do drives+=(-drive "file=$T/$d.img,format=raw,if=ide,index=$i"); i=$((i + 1)); done
	: > "$T/log"
	setsid nice -n 10 qemu-system-ppc -M mac99,via=pmu -cpu 7450 -m 256 "${drives[@]}" -kernel "$KERNEL" \
		-append "root=$root ro init=/init g4linux.root=$uuid console=ttyS0" -display none -serial "file:$T/log" \
		-monitor none > "$T/qemu.log" 2>&1 < /dev/null &
	QEMU_PG=$!
	until grep -qE '^== started|Kernel panic' "$T/log" || [ $n -gt 600 ]; do sleep 2; n=$((n + 2)); done
	group_stop "$QEMU_PG"; QEMU_PG=
	if grep -q "^== started from $disk" "$T/log" && { [ -z "$line" ] || grep -q "$line" "$T/log"; }; then echo "ok    $what"
	else echo "FAIL  $what:"; grep -aE 'g4linux.root|== started|panic|VFS' "$T/log" | tail -5; fail=1; fi
}
start "the name is still right" mine "" /dev/sda $U mine other
start "another disk is sda now: found by UUID" mine "wasn't it" /dev/sda $U other mine
start "an empty disk is sda now: found by UUID" mine "wasn't it" /dev/sda $U blank mine
start "a copy with the same UUID comes first: root='s is taken" mine "" /dev/sdb $U copy mine
start "no disk has the UUID: root= is used" other "no disk has" /dev/sda 00000000-0000-0000-0000-000000000001 other mine
start "an empty g4linux.root=: root= is used" mine "" /dev/sda "" mine other
start "two copies and root= gone: one is taken, and the log says which" copy "has the same UUID, taking sda" /dev/sdc $U copy mine

# Whole disks, as g4-install makes them: an Apple partition map, the system on partition 3, and on
# "split" a /home (partition 4) after it.
disk() {   # disk NAME UUID [HOME-UUID]
	echo "$1" > "$T/r/name"; rm -f "$T/$1.img"; truncate -s 80M "$T/$1.img"
	parted -s "$T/$1.img" mklabel mac unit MiB mkpart bootstrap hfs 1 9 mkpart g4linux ext4 9 41 ${3:+mkpart home ext4 41 79} 2>/dev/null
	mke2fs -q -F -t ext4 -U "$2" -E offset=$((9 * 1048576)) -d "$T/r" "$T/$1.img" 32M
	[ -z "${3:-}" ] || mke2fs -q -F -t ext4 -U "$3" -E offset=$((41 * 1048576)) -d "$T/r" "$T/$1.img" 38M
}
disk ours $U; disk theirs $V; disk clone $U; disk split $U 9c858901-8a57-4791-81fe-4c455b099bc9
start "partition 3 of another system's disk is root= now: not started from" ours "is sdb3 (root=/dev/sda3 wasn't it)" /dev/sda3 $U theirs ours
start "a cloned disk before ours: root='s is taken" ours "" /dev/sdb3 $U clone ours
start "a separate /home on the same disk: the system's partition is taken" split "" /dev/sda3 $U split theirs
start "the same, with the names moved" split "is sdb3" /dev/sda3 $U theirs split
exit $fail
