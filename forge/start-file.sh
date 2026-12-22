#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# start-file.sh PARTS VMLINUX INITRAMFS OUT ARGUMENTS: "start", the CD's second way to start, for a Mac
# whose firmware can't start GRUB. At Open Firmware's prompt (Command-Option-O-F at the chime):
#
#   boot cd:,\start
#
# It's Linux's own wrapper for Macs (arch/powerpc/boot), one program with the kernel, the initramfs and the
# kernel's ARGUMENTS inside; more can be typed after its name (kernel/start-arguments.c). PARTS is
# out/kernel/<version>/wrapper, which kernel/build.sh makes.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$ROOT/forge/lib.sh"; . "$ROOT/kernel/kernel.env"
[ $# = 5 ] || { sed -n '3,11s/^# \{0,1\}//p' "$0" >&2; exit 2; }
parts="$1" kernel="$2" initramfs="$3" out="$4" arguments="$5"
CROSS="$WORK/toolchains/gcc-$GCC_VERSION-nolibc/powerpc-linux/bin/powerpc-linux-"
tmp="$(mktemp -d)"; trap 'rm -rf "${tmp:?}"' EXIT

# The firmware reads the file to 8 MB (its load-base) and moves the program from there to where it's linked:
# at 32 MB the two don't overlap, as they would at the wrapper's usual 4 MB. The kernel is unpacked behind it.
gzip -n -9 < "$kernel" > "$tmp/kernel.gz"
flags=contents,alloc,load,readonly,data
"${CROSS}objcopy" --add-section .kernel:vmlinux.strip="$tmp/kernel.gz" --set-section-flags .kernel:vmlinux.strip=$flags \
  --add-section .kernel:initrd="$initramfs" --set-section-flags .kernel:initrd=$flags "$parts/empty.o" "$tmp/inside.o"
"${CROSS}ld" -m elf32ppc -T "$parts/zImage.lds" -Ttext 0x2000000 --wrap=platform_init --no-warn-rwx-segments \
  -z noexecstack -o "$tmp/start" "$parts"/{of,epapr,start-arguments}.o "$tmp/inside.o" "$parts/wrapper.a"
# The kernel's arguments have a place of their own in it, which is empty.
room=$(("0x$("${CROSS}objdump" -h "$tmp/start" | awk '$2 == "__builtin_cmdline" { print $3 }')"))
[ "${#arguments}" -lt "$room" ] || { echo "start: no room for the kernel's arguments" >&2; exit 1; }
{ printf '%s' "$arguments"; head -c $((room - ${#arguments})) /dev/zero; } > "$tmp/arguments"
"${CROSS}objcopy" --update-section __builtin_cmdline="$tmp/arguments" "$tmp/start"
grep -qaF "$arguments" "$tmp/start"
install -m 0644 "$tmp/start" "$out"
