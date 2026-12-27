#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Build the live CD's initramfs: a static busybox of its own (live/initramfs/busybox.sh: only the commands that
# init uses, and none for the network), live/initramfs/init, the G4 in grey as pictures
# (for the time before there's a system) and the kernel's
# HFS+ modules (for a disc macOS burned, which has no ISO 9660: the kernel has that built in)
# and FireWire modules (for a CD drive or a disk on FireWire),
# packed as a compressed cpio archive. Runs inside the forge VM:
#   bin/forge initramfs        -> $WORK/live/initramfs.xz
#
# SYSTEM=FILE is the system image of the same disc (forge/iso.sh): of all it finds, the start takes that one first.
# For tests, BUSYBOX=FILE uses another static busybox, and OUT=FILE writes somewhere else.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$ROOT/forge/lib.sh"

out="${OUT:-$WORK/live/initramfs.xz}"
tmp="$(mktemp -d)"; trap 'sudo rm -rf "$tmp"; rm -f "$tmp.busybox" "$tmp.still"' EXIT
bb="${BUSYBOX:-$tmp.busybox}"
[ -n "${BUSYBOX:-}" ] || bash "$ROOT/live/initramfs/busybox.sh" "$bb"
file "$bb" 2>/dev/null | grep -q "statically linked" || { echo "$bb isn't a static busybox" >&2; exit 1; }

mkdir -p "$tmp"/{bin,dev,proc,sys,mnt/cdrom,mnt/lower,mnt/rw,mnt/root}
cp "$bb" "$tmp/bin/busybox"
install -m 0755 "$ROOT/live/initramfs/init" "$tmp/init"
[ -z "${SYSTEM:-}" ] || head -c 96 "$SYSTEM" > "$tmp/system"   # (squashfs's header: its time, its size)
# The G4 in grey while the disc is looked for, as the start-up screen draws it: a picture for each size of screen
# that a G4 Mac has, or is likely to be given. (Drawn by the start-up screen's own code, here: init says when.)
mkdir -p "$tmp/still"
cc -O2 -std=gnu99 -Wall -Wextra -Wno-unused-function -o "$tmp.still" "$ROOT/live/initramfs/still-picture.c" -lm
for size in 640x480 800x600 832x624 1024x600 1024x768 1152x768 1152x864 1152x870 1280x720 1280x768 1280x800 1280x854 1280x960 1280x1024 \
    1360x768 1366x768 1440x900 1440x960 1600x900 1600x1024 1600x1200 1680x1050 1920x1080 1920x1200; do
  "$tmp.still" "${size%x*}" "${size#*x}" | gzip -9n > "$tmp/still/$size.gz"
done
# (Of the kernel on the CD, from the same build. hfsplus needs nls_utf8 to mount anything,
# FireWire's three need crc-itu-t.)
krel="$(cat "$ROOT/out/kernel/current/release")"
# (What the kernel has built in needs no module: FireWire is, from r7 on.)
mkdir -p "$tmp/lib"
builtin="$(tar -xOf "$ROOT/out/kernel/current/modules.tar" "lib/modules/$krel/modules.builtin")"
for m in fs/nls/nls_utf8 fs/hfsplus/hfsplus lib/crc/crc-itu-t \
    drivers/firewire/firewire-core drivers/firewire/firewire-ohci drivers/firewire/firewire-sbp2; do
  ! grep -qxF "kernel/$m.ko" <<<"$builtin" || continue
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
