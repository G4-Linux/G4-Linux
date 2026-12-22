#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Build the live CD's initramfs: a static busybox, live/initramfs/init and the kernel's
# HFS+ modules (for a disc macOS burned, which has no ISO 9660: the kernel has that built in)
# and FireWire modules (for a CD drive or a disk on FireWire),
# packed as a compressed cpio archive. Runs inside the forge VM:
#   bin/forge initramfs        -> $WORK/live/initramfs.xz
#
# For tests, BUSYBOX=FILE uses another static busybox and OUT=FILE writes
# somewhere else.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$ROOT/forge/lib.sh"

bb="${BUSYBOX:-$BR/bin/busybox}"
out="${OUT:-$WORK/live/initramfs.xz}"
file "$bb" 2>/dev/null | grep -q "statically linked" ||
  { echo "no static busybox in the build root: bin/forge br emerge -1 sys-apps/busybox" >&2; exit 1; }

tmp="$(mktemp -d)"; trap 'sudo rm -rf "$tmp"' EXIT
mkdir -p "$tmp"/{bin,dev,proc,sys,mnt/cdrom,mnt/lower,mnt/rw,mnt/root}
cp "$bb" "$tmp/bin/busybox"
install -m 0755 "$ROOT/live/initramfs/init" "$tmp/init"
# (Of the kernel on the CD, from the same build. hfsplus needs nls_utf8 to mount anything,
# FireWire's three need crc-itu-t.)
krel="$(cat "$ROOT/out/kernel/current/release")"
mkdir -p "$tmp/lib"
for m in fs/nls/nls_utf8 fs/hfsplus/hfsplus lib/crc/crc-itu-t \
    drivers/firewire/firewire-core drivers/firewire/firewire-ohci drivers/firewire/firewire-sbp2; do
  tar -xOf "$ROOT/out/kernel/current/modules.tar" "lib/modules/$krel/kernel/$m.ko" > "$tmp/lib/${m##*/}.ko" ||
    { echo "the kernel $krel has no module $m" >&2; exit 1; }
done
# The console must exist before devtmpfs is mounted, for the kernel's own output.
sudo mknod -m 600 "$tmp/dev/console" c 5 1
sudo mknod -m 666 "$tmp/dev/null" c 1 3

mkdir -p "$(dirname "$out")"
(cd "$tmp" && find . -print0 | sort -z | sudo cpio --null -o -H newc --quiet) |
  xz --check=crc32 --lzma2=preset=9,dict=1MiB > "$out"
log "initramfs: $out ($(du -h "$out" | cut -f1))"
