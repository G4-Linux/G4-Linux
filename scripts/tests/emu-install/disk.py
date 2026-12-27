#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A Mac's only disk, with a copy of the disc on its last partition, as an image file (emu-install.sh here).

    disk.py make OUT MACOS.iso DISC.iso    two volumes of MACOS.iso, 9 GB of free space, then DISC.iso's volume; it prints each
                                           partition: NUMBER FIRST-SECTOR SECTORS
    disk.py sums DISK N...                 the contents of partitions N..., each as a sum of all its blocks

The volumes are the HFS+ sides of the two ISO images. The map is as Mac OS X's Disk Utility writes it: the free space is in it too.
"""
import hashlib, os, struct, sys

def entries(f, size):
    n, count = 1, 1
    while n <= count:
        f.seek(n * size)
        sig, _, count, start, blocks, name, kind = struct.unpack(">HHIII32s32s", f.read(80))
        if sig != 0x504D:
            sys.exit("a damaged partition map")
        yield n, start, blocks, kind.rstrip(b"\0")
        n += 1

def volume(iso):
    f = open(iso, "rb")
    for _, start, blocks, kind in entries(f, 2048):
        if kind == b"Apple_HFS":
            f.seek(start * 2048 + 1024)
            if f.read(2) in (b"H+", b"HX"):
                return f, start * 2048, blocks * 4
    sys.exit("no HFS+ volume on " + iso)

if sys.argv[1] == "make":
    out, macos, disc = sys.argv[2:]
    mib = 2048
    parts = [volume(macos), 128 * mib, volume(macos), 9000 * mib, volume(disc), 16 * mib]
    rows, at = [(1, 63, b"Apple", b"Apple_partition_map"), (64, 262144, b"", b"Apple_Free")], 262208
    for p in parts:
        n = p if isinstance(p, int) else p[2]
        rows.append((at, n, b"" if isinstance(p, int) else b"Apple_HFS_Untitled_%d" % (len(rows) + 1), b"Apple_Free" if isinstance(p, int) else b"Apple_HFS"))
        at += n
    with open(out, "wb") as f:
        f.truncate(at * 512)
        f.write(struct.pack(">2sHI", b"ER", 512, at))
        for n, (start, blocks, name, kind) in enumerate(rows, 1):
            f.seek(n * 512)
            f.write(struct.pack(">HHIII32s32sIII", 0x504D, 0, len(rows), start, blocks, name, kind, 0, blocks, 0x33).ljust(512, b"\0"))
            print(n, start, blocks)
        for (start, *_), p in zip(rows[2:], parts):
            if isinstance(p, int):
                continue
            src, offset, blocks = p
            src.seek(offset); f.seek(start * 512)
            left = blocks * 512
            while left:
                d = src.read(min(left, 1 << 22))
                if not d:
                    break
                f.write(d); left -= len(d)
else:
    f = open(sys.argv[2], "rb")
    where = {str(n): (start, blocks) for n, start, blocks, _ in entries(f, 512)}
    for n in sys.argv[3:]:
        start, blocks = where.get(n, (0, 0))
        h, left = hashlib.sha256(b"%d %d" % (start, blocks)), blocks * 512
        f.seek(start * 512)
        while left:
            d = f.read(min(left, 1 << 22)); h.update(d); left -= len(d)
        print(n, h.hexdigest())
