#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The CD image's second partition map, for a USB stick the image is written to.

    usb-map.py ISO          add it to ISO (forge/iso.sh does, to the image it has just made)
    usb-map.py ISO OUT      the same in a copy, OUT; ISO stays as it is
    usb-map.py --check ISO  print both maps, and fail if the second isn't there or says something else

grub-mkrescue writes Apple's partition map in blocks of 2048 bytes, a CD's. A stick has blocks
of 512, and a Mac's firmware may look for the map there: at byte 512, where nothing is. A
disc for Macs has the map twice, once for each size of block, and so has ours with this.
The second lies in the 1536 bytes after the first block, which are empty, and has room for three
entries (at byte 2048 the other map begins): the map itself, the gap before the HFS+ side,
and the HFS+ side, which so has the same number, 3, in both. The first block, which
says 2048 to whoever asks (Linux, GRUB), isn't touched.
"""
import os, shutil, struct, sys

ROOM = range(1, 4)                              # the 512-byte blocks between the first block and the other map


def entry(block):
    sig, _, count, start, size, name, kind = struct.unpack(">HHIII32s32s", block[:80])
    return sig == 0x504D, count, start, size, name.rstrip(b"\0"), kind.rstrip(b"\0")


def read_map(head, step):
    """[(start, size, name, kind)] of the map with an entry every STEP bytes, or None."""
    parts, n, count = [], 1, 1
    while n <= count:
        ok, count, start, size, name, kind = entry(head[n * step:n * step + 512].ljust(512, b"\0"))
        if not ok or count > 62:
            return None
        parts.append((start, size, name, kind))
        n += 1
    return parts


def second(head):
    """The three entries, as bytes, made from the map that's there: the same places in blocks of 512."""
    if head[:4] != b"ER" + struct.pack(">H", 2048):
        sys.exit("no driver descriptor for blocks of 2048 bytes at the start: this isn't a G4 Linux CD image")
    big = read_map(head, 2048)
    if not big or len(big) < 3 or big[0][3] != b"Apple_partition_map" or big[2][3] != b"Apple_HFS":
        sys.exit("the partition map isn't what grub-mkrescue writes (the map, a gap, the HFS+ side): %s" % (big,))
    out = b""
    for n in range(3):
        start, size, name, kind = big[n]
        start, size = start * 4, size * 4
        if n == 0:                              # the map's own entry begins behind the first block, in any size of block
            start, size = 1, start + size - 1
        old = head[(n + 1) * 2048:(n + 1) * 2048 + 512]
        flags = old[80:512]                     # (where its data lies and the status bits: the same but for the size)
        out += (struct.pack(">HHIII", 0x504D, 0, 3, start, size) + old[16:80] +
                struct.pack(">II", struct.unpack(">I", flags[:4])[0] * 4, size) + flags[8:]).ljust(512, b"\0")
    return out


def show(head):
    for step in (512, 2048):
        parts = read_map(head, step)
        print("   the map in blocks of %d bytes: %s" % (step, "none" if not parts else ""))
        for n, (start, size, name, kind) in enumerate(parts or [], 1):
            print("      %d  from block %-7d %8d blocks (bytes %d to %d)  %s, %s" % (
                n, start, size, start * step, (start + size) * step - 1, kind.decode(), name.decode()))


def main():
    args = sys.argv[1:]
    check = args[:1] == ["--check"]
    if check:
        args = args[1:]
    if len(args) != 1 and (check or len(args) != 2):
        sys.exit(__doc__)
    iso, out = args[0], args[-1]
    with open(iso, "rb") as f:
        head = f.read(65536)
    want, room = second(head), head[512:2048]
    if check:
        show(head)
        if room != want:
            sys.exit("the map for a USB stick's blocks %s" % ("is missing" if not any(room) else "isn't the other one's"))
        print("   both say the same")
        return
    if room == want:
        print("   it has its second partition map already")
    elif any(room):
        sys.exit("something else is in the first 2048 bytes of %s, behind the first block" % iso)
    if out != iso:
        if os.path.exists(out):
            sys.exit(out + " exists already")
        shutil.copyfile(iso, out)
    with open(out, "r+b") as f:
        f.seek(512)
        f.write(want)
    print("   a second partition map, for a USB stick's blocks of 512 bytes (forge/usb-map.py)")


main()
