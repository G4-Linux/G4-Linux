#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# grub-memory.sh IMAGE KERNEL.EXEC [MB...]: in the VM: starts a G4 Linux CD (the ISO, or the disc a Mac burns
# from it: macos-burn.py), or a disk G4 Linux was installed on, in the emulated Mac, as far as Linux, and says
# whether GRUB read or wrote any memory that isn't its own.
# A real Mac's Open Firmware stops such a program there ("Invalid memory access"); the emulated Mac's lets it
# pass, so that an image starts there proves nothing about this. The image is only read.
# KERNEL.EXEC: GRUB's kernel with its names, of the build the image was made with
# (/usr/lib/grub/powerpc-ieee1275/kernel.exec). MB: the Mac's memory; 256, 512 and 1280 when none is given.
# About two minutes for each. G4_WAIT: how many seconds Linux may take to be started, 600 by itself.
set -u
here=$(cd "$(dirname "$0")" && pwd); image=$1 exec=$2; shift 2; [ $# -gt 0 ] || set -- 256 512 1280
T=$(mktemp -d "${TMPDIR:-/var/tmp}/grub-memory.XXXXXX"); q=; trap '[ -z "$q" ] || kill $q 2>/dev/null; rm -rf "${T:?}"' EXIT
gcc -shared -fPIC -O2 -o "$T/grub-memory.so" "$here/grub-memory.c" || exit 2
if parted -sm "$image" print 2>/dev/null | grep -q ':bootstrap:'; then      # (an installed disk)
	part=$(parted -sm "$image" print 2>/dev/null | awk -F: '$6 == "bootstrap" { print $1 }' | tail -n 1)
	start=(-drive "file=$image,format=raw,if=ide,index=0,snapshot=on" -boot c -prom-env "boot-device=hd:$part,\\System\\Library\\CoreServices\\grub.elf")
else
	start=(-drive "file=$image,format=raw,if=ide,index=2,media=cdrom,readonly=on" -boot d)
	if [ "$(dd if="$image" bs=1 skip=32769 count=5 2>/dev/null | tr -d '\0')" = CD001 ]; then start+=(-prom-env 'boot-device=cd:,\boot\grub\powerpc.elf')
	else start+=(-prom-env 'boot-device=cd:2,\\:tbxi'); fi      # (as a Mac burns it, macos-burn.py: the HFS+ side alone)
fi
at() { readelf -sW "$exec" | awk -v n="$1" '$8 == n && !d { print "0x" $2; d = 1 }'; }
claim=$(at grub_ieee1275_claim) region=$(at grub_mm_init_region); [ -n "$claim" ] && [ -n "$region" ] || { echo "$exec has no names"; exit 2; }
bad=0
for mb; do
	rm -f "$T/touched" "$T/log"
	TMPDIR=$T qemu-system-ppc -M mac99,via=pmu -cpu 7450 -m "$mb" -g 1024x768x32 -nic none "${start[@]}" -prom-env 'auto-boot?=true' \
		-display none -serial null -monitor none -no-reboot -plugin "$T/grub-memory.so,out=$T/touched" \
		-d exec,cpu,nochain -dfilter "$claim+0x4,$region+0x4" -D "$T/log" 2>"$T/err" & q=$!
	{ echo 500 > /proc/$q/oom_score_adj; } 2>/dev/null; linux=
	for i in $(seq "${G4_WAIT:-600}"); do sleep 1; [ ! -s "$T/touched" ] || { linux=1; break; }; [ -d /proc/$q ] || break; done
	sleep 1; kill $q 2>/dev/null; wait $q 2>/dev/null; q=
	echo "$mb MB of memory: ${linux:+Linux started after $i s}"; [ -n "$linux" ] || { echo "   FAILED: Linux wasn't started in $i s"; grep -v terminating "$T/err" | head -3; bad=1; }
	[ -z "${G4_KEEP:-}" ] || cp "$T/touched" "$T/log" "$G4_KEEP/"
	[ ! -s "$T/touched" ] || python3 -I "$here/grub-memory.py" "$image" "$exec" "$T/log" "$T/touched" || bad=1
done
[ $bad = 0 ] && echo "GRUB keeps to its own memory" || echo "FAILED: GRUB would stop a real Mac"
exit $bad
