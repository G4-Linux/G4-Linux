#!/bin/bash
# encrypted-disk.sh VMLINUX MODULES.TAR [WORDS]: in the VM. Does an encrypted disk work with this kernel? An emulated Mac with the system's own
# cryptsetup and mke2fs: luksFormat with the usual settings on a file, open, a file system, write, close, open again, read, a wrong
# password; then LUKS1, and LUKS1 with the cipher of before 2013. The modules come by themselves, as on a Mac. Nothing of the build root is written to.
#   BR (the build root), WAIT (900 s at most), LOG (where the whole output goes)
set -eu
K=${1:?vmlinux} M=${2:?modules.tar} BR=${BR:-$HOME/work/buildroot-ppc}
T=$(mktemp -d /var/tmp/encrypted-disk.XXXXXX); trap 'rm -rf "${T:?}"' EXIT; LOG=${LOG:-$T/log}; R=$T/root
mkdir -p "$R"/{usr/bin,usr/lib,dev,proc,sys,tmp,run/cryptsetup,etc,mnt}; for d in bin sbin; do ln -s usr/bin "$R/$d"; done; ln -s bin "$R/usr/sbin"; ln -s usr/lib "$R/lib"
take() { local d; for d in $2; do [ -e "$BR/$d/$1" ] && { cp -L "$BR/$d/$1" "$R/$3/$1"; need "$R/$3/$1"; return; }; done; echo "missing in the build root: $1"; exit 1; }
need() { local l; for l in $(readelf -d "$1" 2>/dev/null | sed -n 's/.*NEEDED.*\[\(.*\)\]/\1/p'); do [ -e "$R/usr/lib/$l" ] || take "$l" "$L" usr/lib; done; }
L="usr/lib lib $(cd "$BR" && echo usr/lib/gcc/*/*)"; take ld.so.1 "$L" usr/lib; take libgcc_s.so.1 "$L" usr/lib
for p in cryptsetup mke2fs kmod; do take $p "usr/bin bin usr/sbin sbin" usr/bin; done
cp "$BR/bin/busybox" "$R/usr/bin/"; ln -s kmod "$R/usr/bin/modprobe"; ln -s kmod "$R/usr/bin/lsmod"
for a in sh mount umount dd cat grep sha256sum sync reboot sleep ls dmesg truncate sort tr tail cut mkdir mknod; do ln -s busybox "$R/usr/bin/$a"; done
tar -xf "$M" -C "$R/usr"; V=$(ls "$R/usr/lib/modules"); PATH=$PATH:/sbin:/usr/sbin depmod -b "$R" "$V"
cat > "$R/init" <<'I'
#!/bin/sh
export PATH=/usr/bin DM_DISABLE_UDEV=1
mount -t devtmpfs dev /dev; exec > /dev/console 2>&1 < /dev/console; mount -t proc proc /proc; mount -t sysfs sys /sys; mount -t tmpfs -o size=100m tmp /tmp
bad=0; ok() { r=$?; if [ $r = 0 ]; then echo "ED ok: $1"; else echo "ED BAD: $1 (exit $r)"; bad=1; fi; }
echo "ED begins: $(cat /proc/version)"; cd /tmp; echo -n "a good password" > key; echo -n "another" > wrong; truncate -s 48M disk
# An emulated Mac without a disk or a network has no randomness yet, and cryptsetup only looks whether there is some: a read that waits makes the kernel collect it.
dd if=/dev/random of=/dev/null bs=32 count=1 2>/dev/null; echo "ED random numbers after $(cut -d" " -f1 /proc/uptime) s"
# What udev does at a Mac's start: the devices that load their module when they're opened (device-mapper's is one of them)
mkdir -p /dev/mapper; m=$(grep "^dm_mod " /usr/lib/modules/*/modules.devname); set -- $m; n=${3#c}; mknod /dev/$2 c ${n%:*} ${n#*:}; ok "device-mapper's place"
: < /dev/mapper/control; ok "opening it loads its module"
lsmod | grep -q "^dm_mod" || { echo "ED by hand: $(modprobe -v dm_mod 2>&1; echo "exit $?")"; dmesg | tail -4; }
round() { # NAME OPTIONS
	n=$1; shift; echo "ED == $n"
	cryptsetup luksFormat -q --key-file key "$@" disk; ok "$n: luksFormat"
	cryptsetup luksDump disk | grep -iE "cipher|pbkdf|sector|version"
	cryptsetup open --key-file key disk $n; ok "$n: open"
	[ -e /dev/mapper/$n ] || { cryptsetup open --debug --key-file key disk $n 2>&1 | grep -iE "dm |device-mapper|cipher|crypto|fail|error" | tail -15; dmesg | tail -5; return; }
	/usr/bin/mke2fs -q -t ext4 /dev/mapper/$n && mount -t ext4 /dev/mapper/$n /mnt; ok "$n: a file system on it"
	dd if=/dev/urandom of=/tmp/what bs=64k count=128 2>/dev/null; sum=$(sha256sum < /tmp/what); cat /tmp/what > /mnt/what; ok "$n: write"
	sync; umount /mnt && cryptsetup close $n; ok "$n: close"
	[ ! -e /dev/mapper/$n ]; ok "$n: it's gone"
	! cryptsetup open --key-file wrong disk $n 2>/dev/null; ok "$n: a wrong password doesn't open it"
	cryptsetup open --key-file key disk $n && mount -t ext4 /dev/mapper/$n /mnt; ok "$n: open again"
	[ "$(sha256sum < /mnt/what)" = "$sum" ]; ok "$n: what was written is there"
	umount /mnt; cryptsetup close $n; }
# The cipher and its key are cryptsetup's own choice. Only the work of turning the password into a key is made small: an emulated Mac takes minutes for it.
round luks2 --pbkdf-memory 32768 --pbkdf-force-iterations 4; round luks1 --type luks1 --pbkdf-force-iterations 1000
# as cryptsetup made them until 2013
round older --type luks1 --cipher aes-cbc-essiv:sha256 --key-size 256 --hash sha1 --pbkdf-force-iterations 1000
echo "ED modules: $(lsmod | grep -oE '^(xts|dm_crypt|dm_mod|essiv|cbc|ecb|aes[a-z_]*|gf128mul)' | sort | tr '\n' ' ')"; dmesg | grep -iE "device-mapper|crypt|xts" | tail -5
[ $bad = 0 ] && echo "ED RESULT: good" || echo "ED RESULT: BAD"; sync; sleep 1; reboot -f
I
chmod 755 "$R/init" "$R"; ( cd "$R" && find . | cpio -o -H newc -R 0:0 2>/dev/null ) > "$T/cpio"
nice -n 15 qemu-system-ppc -M mac99,via=pmu -cpu 7447a -m 512 -nic none -display none -no-reboot -monitor none -kernel "$K" -initrd "$T/cpio" \
	-append "console=ttyS0 panic=5 ${3:-}" -serial "file:$LOG" 2> "$T/err" & q=$!
for i in $(seq "${WAIT:-900}"); do [ -d /proc/$q ] || break; sleep 1; done
[ ! -d /proc/$q ] || { echo "stopped after $i s"; kill "$q"; }
wait "$q" 2>/dev/null || true
tr -d '\r' < "$LOG" | grep -aE '^ED|ipher|PBKDF|Version|sector|Oops|BUG:|WARNING:|Kernel panic|device-mapper|not (found|supported)|[Ff]ailed' | head -70
grep -aq 'ED RESULT: good' "$LOG" && ! grep -aqE 'Oops|BUG:|WARNING:' "$LOG" || { echo "FAILED; the end of its output:"; tail -n 15 "$LOG" | tr -d '\r'; exit 1; }
