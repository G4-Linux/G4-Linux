#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# In the emulated G4 (emu-install.sh): classic Mac files on HFS and HFS+, as its kernel shows
# them, and moved off with Files (/emu/g4-files, if given): as the kernel doesn't show
# whether a file has a resource fork, every original must stay.
pass() { echo "PASS $*"; }
fail() { echo "FAIL $*"; }
cd /tmp || exit 1; mkdir -p hfs plus out; modprobe hfs 2>/dev/null; modprobe hfsplus 2>/dev/null; export HOME=/root
truncate -s 20M hfs.img; hformat -l Classic hfs.img > /dev/null
# A MacBinary file with both forks and a type, in by hcopy -m
python3 - <<'PY'
import struct, binascii
name, data, rsrc = b"both", b"data of both\n", b"a resource fork\n"
h = bytearray(128); h[1] = len(name); h[2:2 + len(name)] = name; h[65:73] = b"TEXTttxt"
struct.pack_into(">II", h, 83, len(data), len(rsrc)); h[122] = h[123] = 129
struct.pack_into(">H", h, 124, binascii.crc_hqx(bytes(h[:124]), 0))
pad = lambda b: b + b"\0" * (-len(b) % 128)
open("/tmp/both.bin", "wb").write(bytes(h) + pad(data) + pad(rsrc))
PY
hmount hfs.img > /dev/null && hcopy -m both.bin :both; hls -l | sed 's/^/SHOW hfs: /'; humount > /dev/null
mount -o loop,uid=0 hfs.img hfs && pass "HFS mounts" || fail "HFS doesn't mount"
[ -f /emu/hfsplus.img ] && { cp /emu/hfsplus.img plus.img; mount -t hfsplus -o loop,force plus.img plus && pass "HFS+ mounts" || fail "HFS+ doesn't mount"; }
for f in hfs/* plus/*; do
	[ -f "$f" ] || continue
	echo "SHOW $f: $(getfattr -d -m - -e hex "$f" 2>/dev/null | grep = | tr '\n' ' ') rsrc: $(stat -c %s "$f/rsrc" "$f/..namedfork/rsrc" 2>&1 | tr '\n' ' ')"
done
if [ -x /emu/g4-files ]; then
	X :5 -nolisten tcp > /dev/null 2>&1 & X=$!; sleep 20
	mkdir -p /home/moved; export DISPLAY=:5 G4_FILES_NO_UNIQUE=1 NO_AT_BRIDGE=1 LANG=C.UTF-8
	for f in hfs/both plus/plain plus/typed plus/both plus/forked plus/folder; do
		[ -e "$f" ] || continue
		mkdir -p "/home/moved/${f%/*}"; timeout 300 dbus-run-session -- /emu/g4-files --op move "/home/moved/${f%/*}" "/tmp/$f" > o 2>&1
		grep -a "still on the Mac disk" o | sed 's/^/SHOW /'
		[ -e "$f" ] && kept=kept || kept=gone
		[ -e "/home/moved/$f" ] && [ $kept = kept ] && pass "$f: copied, the original kept" || fail "$f: the original is $kept"
	done
	kill $X
else echo "SHOW (no g4-files given: only looked)"; fi
umount hfs plus 2>/dev/null
echo "EMU END"
