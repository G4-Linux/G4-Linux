#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A Mac whose disk has an error noted on it must still start, or nothing can ever mend it (kernel/patches/linux/0132).
#
# An emulated G4 goes down in three ways while deleted files are still in use, and so listed in ext4's orphan file:
#   cut      as when the power goes
#   forced   the same, after a forced remount to read-only: that must not mark a healthy disk as faulty
#   error    like cut, but an error was noted on the disk before
# After each of them the next start must reach the first program, e2fsck must mend what is left, and the start after that must
# find a healthy disk with the kept file as it was. In the VM, with a finished kernel; three to five minutes:
#
#   scripts/tests/ext4-starts-after-errors.sh VMLINUX
#
# BUSYBOX=FILE: a static busybox for the G4 (without it, the one of the build system).
set -uo pipefail
kernel="${1:?which kernel? VMLINUX}"; bb="${BUSYBOX:-$HOME/work/buildroot-ppc/bin/busybox}"
[ -s "$kernel" ] || { echo "no kernel: $kernel" >&2; exit 2; }
file "$bb" 2>/dev/null | grep -q "statically linked" || { echo "$bb isn't a static busybox" >&2; exit 2; }
for p in qemu-system-ppc mke2fs e2fsck dumpe2fs; do PATH=$PATH:/usr/sbin:/sbin command -v $p > /dev/null || { echo "no $p" >&2; exit 2; }; done
PATH=$PATH:/usr/sbin:/sbin; T=$(mktemp -d /var/tmp/ext4start.XXXX); trap 'rm -rf "${T:?}"' EXIT; bad=0

mkdir -p "$T/root"/{bin,dev,etc,proc,sys}; cp "$bb" "$T/root/bin/busybox"; ln -s /proc/mounts "$T/root/etc/mtab"
cat > "$T/root/go" <<'GO'
#!/bin/busybox sh
b=/bin/busybox; $b mount -t proc proc /proc; $b mount -t sysfs sysfs /sys; $b mount -t devtmpfs dev /dev 2>/dev/null; exec > /dev/console 2>&1
ro() { $b grep -qE '^[^ ]+ / ext4 ro[, ]' /proc/mounts; }
if [ "$how" = look ]; then
	ro && echo "GO: started, read-only"; echo "GO: kept $($b md5sum < /kept)"
else
	$b mount -o remount,rw / && $b seq 30000 > /kept; $b sync
	[ "$how" != error ] || echo "a test" > /sys/fs/ext4/sda/trigger_fs_error
	for i in 3 4 5 6 7 8 9; do eval "exec $i> /gone$i"; $b seq 5000 >&$i; $b rm /gone$i; done; $b sync
	[ "$how" != forced ] || { echo u > /proc/sysrq-trigger; n=0; until ro || [ $n = 60 ]; do $b sleep 1; n=$((n + 1)); done; ro && echo "GO: forced to read-only"; }
	echo "GO: going down"
fi
$b sleep 1; echo b > /proc/sysrq-trigger; $b sleep 60
GO
chmod 755 "$T/root/go"; kept=$(seq 30000 | md5sum)

start() {   # HOW: one start; what it says goes to $T/said
	timeout 240 qemu-system-ppc -M mac99,via=pmu -cpu 7447a -m 256 -kernel "$kernel" -append "root=/dev/sda ro init=/go how=$1 console=ttyS0 console=ttyPZ0 panic=1" \
		-drive "file=$T/disk,format=raw,if=ide,index=0,media=disk" -display none -monitor none -serial "file:$T/raw" -no-reboot -net none < /dev/null 2> /dev/null
	tr -d '\r' < "$T/raw" > "$T/said"
}
ok() { if eval "$2"; then echo "ok    $how: $1"; else echo "FAIL  $how: $1"; bad=1; grep -aE "^GO|^EXT4-fs|panic - " "$T/said" | cut -c1-160 | sed 's/^/        /'; fi; }
said() { grep -aqF "$1" "$T/said"; }
state() { dumpe2fs -h "$T/disk" 2>/dev/null | sed -n 's/^Filesystem state: *//p'; }

for how in cut forced error; do
	rm -f "$T/disk"; truncate -s 64M "$T/disk"
	mke2fs -q -F -t ext4 -O orphan_file,metadata_csum,metadata_csum_seed,64bit -d "$T/root" "$T/disk" || exit 2
	start "$how"; ok "went down with deleted files in use" 'said "GO: going down" && dumpe2fs -h "$T/disk" 2>/dev/null | grep -q orphan_present'
	[ $how != forced ] || ok "a healthy disk isn't marked as faulty" 'said "GO: forced to read-only" && [ "$(state)" = clean ]'
	[ $how != error ] || ok "(the error is noted on the disk)" '[ "$(state)" = "clean with errors" ]'
	start look; ok "the next start gets to the first program" 'said "GO: started, read-only"'
	e2fsck -fp "$T/disk" > "$T/fsck" 2>&1; r=$?; ok "e2fsck mends what is left (its answer: $r)" '[ $r -le 1 ]'
	start look; ok "the start after that too, and the kept file is as it was" 'said "GO: started, read-only" && said "GO: kept $kept"'
	e2fsck -fn "$T/disk" > "$T/fsck" 2>&1; r=$?; ok "and the disk is healthy" '[ $r = 0 ] && [ "$(state)" = clean ]'
done
[ $bad = 0 ] && echo "ext4-starts-after-errors: good" || echo "ext4-starts-after-errors: BAD"; exit $bad
