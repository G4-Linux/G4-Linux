#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Does a page's memory really go out into the compressed memory by its own hand, and come back as it was (browser/putaway.h)?
# On our kernel, in an emulated G4 with 256 MB, or as many as MB says, and the compressed memory that system/zram-init.conf
# gives it. An emulator says whether it's right, never how fast it is. Runs in the forge VM:
#
#   scripts/tests/browser-putaway.sh VMLINUX [MB [MB-OF-THE-PAGE]]
set -eu
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"; WORK="${G4_WORK:-$HOME/work}"; BR="${G4_BUILDROOT:-$WORK/buildroot-ppc}"
kernel="$1" mb="${2:-256}" page="${3:-60}"
T="$(mktemp -d "$WORK/putaway.XXXXXX")"; trap 'rm -rf -- "$T"' EXIT
mkdir -p "$T/src" "$T/i"/{bin,lib,usr/lib,proc,sys,dev,etc}
cp "$ROOT/scripts/tests/browser-putaway.c" "$ROOT/browser/putaway.h" "$T/src/"
run() { sudo -n bwrap --ro-bind "$BR" / --bind "$T" /mnt --proc /proc --dev /dev --tmpfs /tmp --setenv PATH /usr/bin:/bin --setenv QEMU_CPU 7447a "$@"; }
run bash -c 'cd /mnt/src && gcc -O2 -mcpu=7450 -std=gnu11 -Wall -Wextra -Wno-unused-parameter $(pkg-config --cflags glib-2.0) -o ../i/bin/putaway browser-putaway.c $(pkg-config --libs glib-2.0) &&
	ldd ../i/bin/putaway | grep -o "/[^ ]*" | sort -u > ../libs && cp -L $(cat ../libs) ../i/usr/lib/ && cp /bin/busybox ../i/bin/busybox && readelf -l ../i/bin/putaway | grep -o "/lib[^]]*" > ../ld'
mkdir -p "$T/i$(dirname "$(cat "$T/ld")")"; [ -e "$T/i$(cat "$T/ld")" ] || cp "$T/i/usr/lib/$(basename "$(cat "$T/ld")")" "$T/i$(cat "$T/ld")"
# (as zram-init does it: the size by the same rule, from the same file)
size=$(sed -n 's/^size0="$(\(.*\))"$/\1/p' "$ROOT/branding/system/zram-init.conf"); [ -n "$size" ]
cat > "$T/i/init" <<I
#!/bin/busybox sh
/bin/busybox --install -s /bin; export PATH=/bin LD_LIBRARY_PATH=/usr/lib
mount -t proc proc /proc; mount -t sysfs sys /sys; mount -t devtmpfs dev /dev
size=\$($size)
echo lz4 > /sys/block/zram0/comp_algorithm; echo \${size}M > /sys/block/zram0/disksize; mkswap /dev/zram0 > /dev/null; swapon /dev/zram0
echo 150 > /proc/sys/vm/swappiness; echo 0 > /proc/sys/vm/page-cluster
echo "== \$(uname -r), \$(awk '/^MemTotal/ { print int(\$2 / 1024) }' /proc/meminfo) MB, \$size MB of compressed memory"
echo 'u:x:1000:1000:u:/:/bin/sh' > /etc/passwd; echo 'u:x:1000:' > /etc/group; ulimit -l 1024
su u -c '/bin/putaway $page'
echo "== the end"; poweroff -f
I
chmod 755 "$T/i/init"
(cd "$T/i" && find . | cpio -o -H newc --quiet | gzip -1 > "$T/initrd.gz")
timeout 240 qemu-system-ppc -M mac99,via=pmu -cpu 7450 -m "$mb" -kernel "$kernel" -initrd "$T/initrd.gz" -append "console=ttyS0 loglevel=3" -display none -monitor none -serial "file:$T/log" >/dev/null 2>&1 &
q=$!; until grep -q '^== the end' "$T/log" 2>/dev/null || ! kill -0 $q 2>/dev/null; do sleep 1; done; kill $q 2>/dev/null || true
tr -d '\r' < "$T/log" | sed -n '/^== /,$p'
grep -q '^0 faults' "$T/log"
