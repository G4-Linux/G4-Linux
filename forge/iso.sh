#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Make the bootable G4 Linux CD. Runs inside the forge VM:
#
#   bin/forge iso        -> out/g4linux.iso, or out/g4linux-public.iso for a public image
#                           (needs bin/forge image first)
#   bin/forge run env G4_ISO=out/g4linux-cd.iso forge/iso.sh    another name
#
# (A Mac whose firmware can't start GRUB: "boot cd:,\start" at its prompt, Command-Option-O-F
# at the chime, starts Linux without it: forge/start-file.sh.)
# Open Firmware (hold C at the chime) boots GRUB from the CD's HFS+ side;
# GRUB loads the kernel and the initramfs; the initramfs mounts
# g4linux/root.sfs. The disc starts in both shapes it is burned in: the ISO as it is, and
# the one macOS sometimes makes of it, only the HFS+ side with a new partition map
# around it (scripts/tests/macos-burn.py), no ISO 9660 left. GRUB's own grub-mkrescue runs inside the build root, so
# the boot loader and its modules always come from the same GRUB.
# Read whole before it runs, so that editing it during a long build is safe.
{
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$ROOT/forge/lib.sh"
LIVE="${G4_LIVE:-$WORK/live}"   # root.sfs and release (tests use their own)
KOUT="$ROOT/out/kernel/current"
# A public edition's CD is named so, so the two are never mixed up.
EDITION="$(cat "$WORK/image-root/etc/g4linux-edition" 2>/dev/null || echo personal)"
[ "$EDITION" = public ] && ISO="${G4_ISO:-$ROOT/out/g4linux-public.iso}"
ISO="${G4_ISO:-${ISO:-$ROOT/out/g4linux.iso}}"
case "$ISO" in /*) ;; *) ISO="$ROOT/$ISO" ;; esac

[ -f "$LIVE/root.sfs" ] || { echo "no system image: run bin/forge image" >&2; exit 1; }
[ "$(cat "$LIVE/release")" = "$(cat "$KOUT/release")" ] ||
  { echo "the image was made with another kernel: run bin/forge image again" >&2; exit 1; }
[ -x "$BR/usr/bin/grub-mkrescue" ] && [ -x "$BR/usr/bin/xorriso" ] ||
  { echo "the build root needs GRUB and xorriso: bin/forge br emerge -1 sys-boot/grub dev-libs/libisoburn" >&2; exit 1; }

SYSTEM="$LIVE/root.sfs" OUT="$LIVE/initramfs.xz" "$ROOT/forge/initramfs.sh"

# Every file in the system image must read back. Not by mounting it here: this VM's
# kernel lacks xz's PowerPC filter (CONFIG_XZ_DEC_POWERPC), so a mounted test reports
# false "I/O errors" (it did for 2026.12.5). unsquashfs decodes it as a G4 does.
log "Checking every file in the system image reads back (unsquashfs)"
chk="$(mktemp -d)"
if ! sudo unsquashfs -n -no-xattrs -f -d "$chk/x" "$LIVE/root.sfs" > "$chk/log" 2>&1; then
  tail -5 "$chk/log" >&2; sudo rm -rf "${chk:?}"; echo "the system image doesn't read back" >&2; exit 1
fi
sudo rm -rf "${chk:?}"
log "Laying out the CD"
stage="/tmp/g4-cd"   # inside the build root
sudo rm -rf "$BR$stage"; sudo mkdir -p "$BR$stage/boot/grub" "$BR$stage/g4linux"
sudo install -m 0644 "$KOUT/vmlinux" "$BR$stage/boot/vmlinux"
sudo install -m 0644 "$LIVE/initramfs.xz" "$BR$stage/boot/initramfs.xz"
sudo install -m 0644 "$ROOT/live/cd/grub.cfg" "$BR$stage/boot/grub/grub.cfg"
# Tests add kernel arguments to every menu entry (G4_APPEND), such as a
# serial console the emulator can log.
[ -z "${G4_APPEND:-}" ] ||
  sudo sed -i "s|^\(\s*linux /boot/vmlinux .*\)\$|\1 $G4_APPEND|" "$BR$stage/boot/grub/grub.cfg"
# The 700 MB image is linked in, not copied (same disk).
sudo ln "$LIVE/root.sfs" "$BR$stage/g4linux/root.sfs" 2>/dev/null ||
  sudo cp "$LIVE/root.sfs" "$BR$stage/g4linux/root.sfs"
date -u +%Y-%m-%d | sudo tee "$BR$stage/g4linux/built" >/dev/null
# "start", which starts what the menu's first entry does, if the kernel's wrapper is there. It goes to the
# front of the disc: some firmware can't read as far as the end of root.sfs. (The disc is whole without it.)
front=""
if [ -d "$KOUT/wrapper" ]; then
  first="$(sed -n '\|^[[:space:]]*linux /boot/vmlinux |{s///p;q}' "$BR$stage/boot/grub/grub.cfg")"
  if "$ROOT/forge/start-file.sh" "$KOUT/wrapper" "$KOUT/vmlinux" "$LIVE/initramfs.xz" "$LIVE/start" "$first"; then
    sudo install -m 0644 "$LIVE/start" "$BR$stage/start"; rm -f "$LIVE/start"
    front="-find /start -exec sort_weight 5 --"
  else
    echo "   WARNING: this disc has no file \"start\"" >&2
  fi
fi

log "Writing the CD image (grub-mkrescue, emulated)"
chroot_mount "$BR"
# GRUB's core, which Open Firmware starts, must find the rest of GRUB. grub-mkrescue's
# looks only for ISO 9660 on the whole disc ("unknown filesystem" on a disc macOS burned),
# so ours takes its place: it reads HFS+ and Apple's partition map too, and looks for the
# disc by g4linux/root.sfs: the disc it started from, then that disc's partitions, then
# anywhere. grub-mkrescue has no option for this, so it is given an "xorriso" that puts our
# core into the tree it laid out, then runs the real one. (Modules: xzio and gcry_crc
# because --compress=xz packs the rest.)
core="/tmp/g4-core"
sudo rm -rf "$BR$core"; sudo mkdir -p "$BR$core"
sudo tee "$BR$core/early.cfg" >/dev/null <<'EOF'
search.file /g4linux/root.sfs root $root $root,
set prefix=($root)/boot/grub
EOF
sudo tee "$BR$core/xorriso" >/dev/null <<EOF
#!/bin/sh
for a; do
	c="\$a/boot/grub/powerpc-ieee1275/core.elf"
	[ ! -f "\$c" ] || cp $core/core.elf "\$c" || exit 1
done
exec xorriso "\$@"
EOF
sudo chmod 755 "$BR$core/xorriso"
in_chroot "$BR" "grub-mkimage -O powerpc-ieee1275 -p '()/boot/grub' -c $core/early.cfg -o $core/core.elf \
  iso9660 hfsplus part_apple search_fs_file xzio gcry_crc"
# (It's the build root's GRUB, not the image's: so its code is looked at here too.)
python3 -I "$ROOT/scripts/tests/grub-code.py" "$BR/usr/lib/grub/powerpc-ieee1275" "$BR$core/core.elf" >&2 ||
  { echo "build sys-boot/grub again, with forge/portage/patches/sys-boot/grub" >&2; exit 1; }
in_chroot "$BR" "grub-mkrescue --compress=xz --xorriso=$core/xorriso -o /tmp/g4linux.iso $stage -- -volid G4LINUX $front" 2>&1 |
  grep -vE '^xorriso : (UPDATE|NOTE)' || true
[ -s "$BR/tmp/g4linux.iso" ] || { echo "grub-mkrescue made no CD image" >&2; exit 1; }
# (Our core, under each name the firmware may start it by.)
for f in boot/grub/powerpc.elf System/Library/CoreServices/grub.elf; do
  rm -f "$LIVE/core.elf"
  xorriso -osirrox on -indev "$BR/tmp/g4linux.iso" -extract "/$f" "$LIVE/core.elf" >/dev/null 2>&1 || true
  cmp -s "$BR$core/core.elf" "$LIVE/core.elf" || { echo "the CD's /$f isn't G4 Linux's GRUB core" >&2; exit 1; }
done
rm -f "$LIVE/core.elf"
sudo rm -rf "$BR$stage" "$BR$core"
mkdir -p "$ROOT/out"
sudo mv "$BR/tmp/g4linux.iso" "$ISO.part"
sudo chown "$(id -u):$(id -g)" "$ISO.part"
# (On a USB stick a Mac may look for the partition map in blocks of 512 bytes, not a CD's 2048.)
python3 -I "$ROOT/forge/usb-map.py" "$ISO.part"
mv "$ISO.part" "$ISO"
size=$(stat -c %s "$ISO")
log "${ISO#$ROOT/}: $((size / 1048576)) MB"
# And the image on the CD is that same system image, byte for byte.
m="$(mktemp -d)"
if sudo mount -o loop,ro "$ISO" "$m" 2>/dev/null; then
  if ! sudo cmp -s "$m/g4linux/root.sfs" "$LIVE/root.sfs"; then sudo umount "$m"; echo "the CD's system image differs from the one checked" >&2; exit 1; fi
  sudo umount "$m"
fi
rmdir "$m"
# G4 Linux fits a CD-R (the user's requirement since G4 Linux 27): an 80-minute CD-R holds
# 703 MiB, and 700 keeps a margin. G4_ALLOW_DVD=1 lets a bigger personal build through.
if [ "$size" -gt $((700 * 1048576)) ]; then
  if [ "${G4_ALLOW_DVD:-0}" = 1 ]; then
    echo "   larger than a 700 MB CD-R: burn it to a DVD-R (G4_ALLOW_DVD=1)"
  else
    echo "the CD image is $((size / 1048576)) MiB, over a CD-R's 700: trim the disc (docs/park/disc-size.md), or G4_ALLOW_DVD=1 for a personal build" >&2
    exit 1
  fi
fi
exit
}
