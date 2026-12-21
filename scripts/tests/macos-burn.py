#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The disc macOS burns from a G4 Linux ISO, as an image file.

    macos-burn.py ISO OUT

macOS (seen with 26.7, on a CD-R read back) doesn't write the ISO as it is: it writes only
its HFS+ partition, with a new Apple partition map around it, "DiskImages". Nothing of
ISO 9660 is left, so a disc that starts only through ISO 9660 doesn't start at all:

    2048-byte blocks: the map (1+3), the HFS+ partition from block 4, Apple_Free (4)
    512-byte blocks:  the map (1+15), the same partition from 16, Apple_Free (16)
"""
import shutil, struct, sys

iso, out = sys.argv[1:]
src = open(iso, "rb")

def entry(data):
    sig, _, count, start, blocks = struct.unpack(">HHIII", data[:16])
    return sig, count, start, blocks, data[48:80].rstrip(b"\0")

src.seek(0)
if src.read(4) != b"ER" + struct.pack(">H", 2048):
    sys.exit("no Apple driver map of 2048-byte blocks on " + iso)
hfs, i, count = None, 1, 1
while i <= count:
    src.seek(i * 2048)
    sig, count, start, blocks, kind = entry(src.read(512))
    if sig != 0x504D:
        sys.exit("a damaged partition map on " + iso)
    if kind == b"Apple_HFS":
        hfs = (start, blocks)
    i += 1
if not hfs:
    sys.exit("no HFS+ partition on " + iso)
start, blocks = hfs
src.seek(start * 2048 + 1024)
if src.read(2) not in (b"H+", b"HX"):
    sys.exit("no HFS+ volume where the map says, on " + iso)

def part(count, start, blocks, name, kind):
    return struct.pack(">HHIII32s32sIII", 0x504D, 0, count, start, blocks, name, kind, 0, blocks, 0x33).ljust(512, b"\0")

head = bytearray(4 * 2048)
head[0:8] = struct.pack(">2sHI", b"ER", 2048, blocks + 8)
small = [(1, 15, b"Apple", b"Apple_partition_map"), (16, blocks * 4, b"DiskImages", b"Apple_HFS"),
         (16 + blocks * 4, 16, b"", b"Apple_Free")]
big = [(1, 3, b"Apple", b"Apple_partition_map"), (4, blocks, b"DiskImages", b"Apple_HFS"),
       (4 + blocks, 4, b"", b"Apple_Free")]
for size, parts in ((512, small), (2048, big)):
    for n, (s, b, name, kind) in enumerate(parts, 1):
        head[n * size:n * size + 512] = part(len(parts), s, b, name, kind)
with open(out, "wb") as f:
    f.write(head)
    src.seek(start * 2048)
    left = blocks * 2048
    while left:
        data = src.read(min(left, 1 << 22))
        if not data:
            sys.exit(iso + " ends inside its HFS+ partition")
        f.write(data)
        left -= len(data)
    f.write(bytes(4 * 2048))
print("%s: the HFS+ partition (%d blocks) of %s, as macOS burns it" % (out, blocks, iso))
