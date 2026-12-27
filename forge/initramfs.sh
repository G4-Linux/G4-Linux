#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Build the live CD's initramfs: a static busybox of its own (live/initramfs/busybox.sh: only the commands that
# init uses, and none for the network), live/initramfs/init, the start-up screen's
# program (static too: it draws the G4 before there's a system) and the kernel's
# HFS+ modules (for a disc macOS burned, which has no ISO 9660: the kernel has that built in)
# and FireWire modules (for a CD drive or a disk on FireWire),
# packed as a compressed cpio archive. Runs inside the forge VM:
#   bin/forge initramfs        -> $WORK/live/initramfs.xz
#
# SYSTEM=FILE is the system image of the same disc (forge/iso.sh): of all it finds, the start takes that one first.
# For tests, BUSYBOX=FILE uses another static busybox, SPLASH=FILE another static g4-splash
# (none: it's left out), and OUT=FILE writes somewhere else.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$ROOT/forge/lib.sh"

out="${OUT:-$WORK/live/initramfs.xz}"
tmp="$(mktemp -d)"; trap 'sudo rm -rf "$tmp"; rm -f "$tmp.busybox"' EXIT
bb="${BUSYBOX:-$tmp.busybox}"
[ -n "${BUSYBOX:-}" ] || bash "$ROOT/live/initramfs/busybox.sh" "$bb"
file "$bb" 2>/dev/null | grep -q "statically linked" || { echo "$bb isn't a static busybox" >&2; exit 1; }

splash="${SPLASH:-}"
if [ -z "$splash" ]; then
  # (Without the release's name, which only comes later: it needs no font.)
  b="$(mktemp -d "$BR/var/tmp/g4-splash.XXXXXX")"; trap 'sudo rm -rf "$tmp" "$b"; rm -f "$tmp.busybox"' EXIT
  cp "$ROOT/splash/g4-splash.c" "$ROOT/splash/mark.h" "$b/"
  in_chroot "$BR" "cd ${b#"$BR"} && gcc -O2 -std=gnu99 -Wall -Wextra -DNO_WORDS -static -s -o g4-splash g4-splash.c -lm" ||
    { echo "the start-up screen's program couldn't be built for the initramfs" >&2; exit 1; }
  splash="$b/g4-splash"
fi
mkdir -p "$tmp"/{bin,dev,proc,sys,mnt/cdrom,mnt/lower,mnt/rw,mnt/root}
cp "$bb" "$tmp/bin/busybox"
install -m 0755 "$ROOT/live/initramfs/init" "$tmp/init"
[ -z "${SYSTEM:-}" ] || head -c 96 "$SYSTEM" > "$tmp/system"   # (squashfs's header: its time, its size)
if [ "$splash" != none ]; then
  file "$splash" | grep -q "PowerPC.*statically linked" ||
    { echo "$splash isn't a static program for the G4" >&2; exit 1; }
  install -m 0755 "$splash" "$tmp/bin/g4-splash"
fi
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
