#!/bin/bash
# grub-anywhere.sh ISO OUTDIR: in the VM. GRUB started from a disc without the system on it
# (both of the core's first guesses miss), and the real disc's image on a hard disk.
set -u
T=$(mktemp -d ~/work/disc/grubany.XXXX); q=; trap '[ -z "$q" ] || kill $q; rm -rf "$T"' EXIT; mkdir -p "$2"
cp "$1" $T/cd.iso; cp "$1" $T/hd.img
python3 - $T/cd.iso <<'PY'
import sys, mmap
f = open(sys.argv[1], "r+b"); m = mmap.mmap(f.fileno(), 0)
# The name in the discs' own directories only (ISO 9660, Rock Ridge, HFS+), same length;
# GRUB's core and its settings, which say /g4linux/root.sfs, stay as they are.
for what, old, new in (("ISO 9660", b"ROOT.SFS;1", b"ROOT.SFZ;1"), ("Rock Ridge", b"NM\x0d\x01\x00root.sfs", b"NM\x0d\x01\x00root.sfz"),
                       ("its menu", b"try it (install from the dock)", b"WRONG DISC: search has missed "),
                       ("HFS+", "root.sfs".encode("utf-16-be"), "root.sfz".encode("utf-16-be"))):
    n = i = 0
    while (i := m.find(old, i)) >= 0: m[i:i+len(old)] = new; n += 1; i += len(old)
    print(what, n)
PY
qemu-system-ppc -M mac99,via=pmu -cpu 7450 -m 512 -g 1024x768x32 -nic none \
  -drive file=$T/cd.iso,format=raw,if=ide,index=2,media=cdrom,readonly=on -drive file=$T/hd.img,format=raw,if=ide,index=0 \
  -boot d -prom-env 'boot-device=cd:,\boot\grub\powerpc.elf' -prom-env 'auto-boot?=true' -display none -serial file:$2/any-serial.log -monitor unix:$T/m,server,nowait & q=$!
mon() { echo "$1" | socat - UNIX-CONNECT:$T/m >/dev/null 2>&1; }
shot() { mon "screendump $T/s.ppm"; sleep 1; python3 -c 'import sys; from PIL import Image; Image.open(sys.argv[1]).save(sys.argv[2])' $T/s.ppm "$2"; }
for i in 1 2 3; do sleep 28; shot x "$2/any-$i.png"; done
