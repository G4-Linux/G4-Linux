#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The whole console of a start-up, as a person would see it under the default `quiet`, for
# a spotless boot: the emulated G4 starts a CD's own kernel and initramfs with its menu's
# first entry, plus a serial port as the last console, so that everything written to the
# console (/dev/console: the initramfs, OpenRC, the session) and every kernel message
# shown under quiet lands in the log. Screenshots every few seconds show the screen too.
# Runs in the forge VM:
#
#   scripts/tests/boot-console.sh NAME --iso FILE [--minutes N]      a live CD
#   scripts/tests/boot-console.sh NAME --disk FILE [--minutes N]     an installed disk
#   scripts/tests/boot-console.sh NAME --firmware --iso FILE|--disk FILE   the whole way:
#        Open Firmware and GRUB on the screen (screenshots every 2 s at first), no serial console
#
# For a test that puts something of its own into the live CD's system (scripts/tests/clib-start.sh):
#   --initramfs FILE   an archive (cpio) read after the CD's own initramfs: its files win
#   --append ARGS      more words for the kernel's command line
#   --until TEXT       end as soon as the console has said TEXT, not only when the minutes are over
#   --after N          ...but go on for N seconds more, for the pictures of what's drawn by then
#   --awake            press Shift before each picture, so that the screen doesn't go to sleep
#
# Writes out/boot/NAME/console.log (the console, as written), NAME/lines.txt (each line
# once, with when it first came, that isn't the kernel's own banner) and NAME/shot-*.png.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
WORK="${G4_WORK:-$HOME/work}"
name="${1:?name}"; shift
iso=""; disk=""; minutes=12; firmware=0; more=""; append=""; until=""; after=0; heard=""; awake=0
while [ $# -gt 0 ]; do
  case "$1" in
    --iso) iso="$2"; shift ;;
    --disk) disk="$2"; shift ;;
    --minutes) minutes="$2"; shift ;;
    --firmware) firmware=1 ;;
    --initramfs) more="$2"; shift ;;
    --append) append="$2"; shift ;;
    --until) until="$2"; shift ;;
    --after) after="$2"; shift ;;
    --awake) awake=1 ;;
    *) echo "unknown option $1" >&2; exit 2 ;;
  esac
  shift
done
OUT="$ROOT/out/boot/$name"; rm -rf "$OUT"; mkdir -p "$OUT"
T="$WORK/boot-console-$name"; mnt="$T/mnt"; loop=""; qpid=""
disk_down() {   # the installed disk's partition let go of (whatever looks at each new mount can keep it busy for a moment)
  local i
  if mountpoint -q "$mnt"; then
    for i in $(seq 15); do sudo umount "$mnt" 2>/dev/null && break; sleep 1; done
    ! mountpoint -q "$mnt" || return 1
  fi
  if [ -n "$loop" ]; then sudo losetup -d "$loop"; loop=""; fi
}
trap '[ -z "$qpid" ] || kill "$qpid" 2>/dev/null || true; disk_down || true' EXIT
# (Never through a disk an earlier run left mounted there: the rm runs as root.)
disk_down || { echo "$mnt is still mounted" >&2; exit 1; }
sudo rm -rf --one-file-system "$T"; mkdir -p "$T"

QEMU=(qemu-system-ppc -M mac99,via=pmu -cpu 7450 -m "${G4_QEMU_MEM:-1280}" -g 1024x768x32
      -netdev user,id=n0 -device sungem,netdev=n0)
args=""
if [ -n "$iso" ]; then
  QEMU+=(-drive "file=$iso,format=raw,if=ide,index=2,media=cdrom,readonly=on")
  if [ "$firmware" = 1 ]; then
    QEMU+=(-boot d -prom-env 'boot-device=cd:,\boot\grub\powerpc.elf')
  else
    # The CD's kernel, initramfs and its menu's first entry, as GRUB would start them.
    xorriso -osirrox on -indev "$iso" -extract /boot/vmlinux "$T/vmlinux" \
      -extract /boot/initramfs.xz "$T/initramfs.xz" -extract /boot/grub/grub.cfg "$T/grub.cfg" >/dev/null 2>&1
    args=$(awk '$1 == "linux" { $1 = ""; $2 = ""; sub(/^ +/, ""); print; exit }' "$T/grub.cfg")
    # (Archives follow each other on a boundary of 4 bytes, and the kernel unpacks them in turn.)
    if [ -n "$more" ]; then
      chmod u+w "$T/initramfs.xz"; truncate -s %4 "$T/initramfs.xz"; cat "$more" >> "$T/initramfs.xz"
    fi
    QEMU+=(-kernel "$T/vmlinux" -initrd "$T/initramfs.xz")
  fi
fi
if [ -n "$disk" ] && [ "$firmware" = 1 ]; then
  # An installed disk the whole way: Open Firmware starts GRUB from the disk's bootstrap
  # partition, as scripts/qemu-cd.sh --from-disk does.
  QEMU+=(-drive "file=$disk,format=raw,if=ide,index=0")
  bootpart=$(parted -sm "$disk" print 2>/dev/null | awk -F: '$6 == "bootstrap" { print $1 }' | tail -n 1)
  QEMU+=(-boot c -prom-env "boot-device=hd:${bootpart:-2},\\System\\Library\\CoreServices\\grub.elf")
elif [ -n "$disk" ]; then
  # An installed disk: its own kernel, initramfs (if it has one) and GRUB's default entry,
  # read from its G4 Linux partition. (By offset, from the Apple partition map: the VM's
  # kernel may not read that map, so a loop device's partitions can't be counted on.)
  QEMU+=(-drive "file=$disk,format=raw,if=ide,index=0")
  read -r off size < <(python3 "$ROOT/scripts/tests/apm-partition.py" "$disk" g4linux)
  loop=$(sudo losetup -f --show -r -o "$off" --sizelimit "$size" "$disk")
  mkdir -p "$mnt"
  if sudo mount -r -o noload "$loop" "$mnt" 2>/dev/null && [ -f "$mnt/boot/grub/grub.cfg" ]; then
    sudo cat "$mnt/boot/grub/grub.cfg" > "$T/grub.cfg"   # (ours to read: GRUB keeps it 0600)
    k=$(awk '$1 == "linux" { print $2; exit }' "$T/grub.cfg"); i=$(awk '$1 == "initrd" { print $2; exit }' "$T/grub.cfg")
    sudo cat "$mnt$k" > "$T/vmlinux"; [ -z "$i" ] || sudo cat "$mnt$i" > "$T/initrd"
    args=$(awk '$1 == "linux" { $1 = ""; $2 = ""; sub(/^ +/, ""); print; exit }' "$T/grub.cfg")
  fi
  disk_down
  [ -s "$T/vmlinux" ] || { echo "no /boot/grub/grub.cfg with a kernel on $disk" >&2; exit 1; }
  QEMU+=(-kernel "$T/vmlinux")
  [ -f "$T/initrd" ] && QEMU+=(-initrd "$T/initrd")
fi
args="$args${append:+ $append}"
[ "$firmware" = 1 ] || QEMU+=(-append "$args console=tty0 console=ttyS0")
shown="${args:-the menu, from Open Firmware}"
echo "$shown" > "$OUT/args.txt"
echo "== $name: $shown"

SOCK="$T/monitor"
"${QEMU[@]}" -display none -serial "file:$OUT/console.log" -monitor "unix:$SOCK,server,nowait" \
  2> "$OUT/qemu-stderr.log" &
qpid=$!
{ echo -1000 | sudo -n tee "/proc/$qpid/oom_score_adj" >/dev/null; } 2>/dev/null || true   # (as scripts/qemu-cd.sh)
shot() {
  local ppm="$T/screen.ppm"; rm -f "$ppm"
  [ "$awake" = 0 ] || { echo "sendkey shift" | socat - "UNIX-CONNECT:$SOCK" >/dev/null 2>&1 || true; }
  echo "screendump $ppm" | socat - "UNIX-CONNECT:$SOCK" >/dev/null 2>&1 || return 0
  # (On a busy machine it takes more than a second to be there. A picture that's missing is no reason to end: this
  # runs under "set -e".)
  local i; for i in $(seq 8); do sleep 1; [ ! -s "$ppm" ] || break; done
  [ -s "$ppm" ] || return 0
  python3 -c 'import sys; from PIL import Image; Image.open(sys.argv[1]).save(sys.argv[2])' "$ppm" "$OUT/$1.png" 2>/dev/null || true
}
start=$(date +%s); n=0
while kill -0 "$qpid" 2>/dev/null; do
  el=$(( $(date +%s) - start ))
  [ "$el" -ge $((minutes * 60)) ] && break
  if [ -n "$until" ] && [ -z "$heard" ] && grep -qaF "$until" "$OUT/console.log" 2>/dev/null; then heard=$el; fi
  [ -n "$heard" ] && [ $((el - heard)) -ge "$after" ] && break
  n=$((n + 1)); shot "shot-$(printf %03d $n)-$(printf %04d $el)s"
  # (often at first, for Open Firmware's and GRUB's text; then every 15 s)
  if [ "$firmware" = 1 ] && [ "$el" -lt 180 ]; then sleep 2; else sleep 15; fi
done
kill $qpid 2>/dev/null || true; wait $qpid 2>/dev/null || true
# Each console line once, in order; the kernel's own banner (its first lines) is not ours to
# hide under quiet, but everything else is listed.
tr -d '\r' < "$OUT/console.log" | sed 's/\x1b\[[0-9;?]*[a-zA-Z]//g' | awk 'NF && !seen[$0]++' > "$OUT/lines.txt"
echo "   $(wc -l < "$OUT/lines.txt") distinct console lines; $n screenshots: out/boot/$name/"
