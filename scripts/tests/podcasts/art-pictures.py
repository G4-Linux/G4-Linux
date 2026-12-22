#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""PNGs for art-test, small as files and some of them very large as pictures:  art-pictures.py DIR"""
import os, struct, sys, zlib


def png(name, w, h):
    def chunk(k, d):
        return struct.pack(">I", len(d)) + k + d + struct.pack(">I", zlib.crc32(k + d))
    z = zlib.compressobj(9)                       # (grey, 1 bit a pixel, a row at a time)
    row = b"\0" + b"\x55" * ((w + 7) // 8)
    data = b"".join(z.compress(row) for _ in range(h)) + z.flush()
    with open(os.path.join(sys.argv[1], name + ".png"), "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 1, 0, 0, 0, 0)) + chunk(b"IDAT", data) + chunk(b"IEND", b""))


os.makedirs(sys.argv[1], exist_ok=True)
png("no-thin", 1, 6000)
png("no-flat", 6000, 1)
png("no-huge", 20000, 20000)
png("no-wide", 65000, 300)
png("yes-square", 3000, 3000)
png("yes-small", 40, 40)
png("yes-tall", 600, 1800)
