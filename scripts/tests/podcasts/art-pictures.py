#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""PNGs for art-test, small as files and some of them very large as pictures:  art-pictures.py DIR"""
import os, struct, sys, zlib


def png(name, w, h, kind=(1, 0), laced=0, words=0):
    def chunk(k, d):
        return struct.pack(">I", len(d)) + k + d + struct.pack(">I", zlib.crc32(k + d))
    z = zlib.compressobj(9)                       # (grey, 1 bit a pixel, a row at a time)
    bits = kind[0] * {0: 1, 2: 3, 6: 4}[kind[1]]
    row = b"\0" + (b"\x55" * ((w * bits + 7) // 8) if kind[1] < 2 else bytes((200, 100, 50, 255)[:bits // 8]) * w)
    data = b"".join(z.compress(row) for _ in range(h)) + z.flush()
    packed = zlib.compress(b"a" * 7900000, 9) if words else b""       # (some KB; 7.9 MB once it's unpacked)
    more = b"".join(chunk(b"zTXt", b"w%d\0\0" % i + packed) for i in range(words))
    with open(os.path.join(sys.argv[1], name + ".png"), "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, *kind, 0, 0, laced)) + more + chunk(b"IDAT", data) + chunk(b"IEND", b""))


os.makedirs(sys.argv[1], exist_ok=True)
png("no-thin", 1, 6000)
png("no-flat", 6000, 1)
png("no-huge", 20000, 20000)
png("no-wide", 65000, 300)
png("yes-square", 3000, 3000)
png("yes-small", 40, 40)
png("yes-tall", 600, 1800)
png("yes-colour", 3000, 3000, (8, 2))         # (27 MB decoded; these two a row at a time)
png("yes-clear", 3000, 3000, (8, 6))
png("no-laced", 5000, 3100, (8, 6), 1)        # (needs all of it at once: over the limit on any G4)
png("yes-words", 1200, 1200, (8, 2), 0, 40)   # (words that would take 316 MB: here, and in the loader's way)
png("yes-words-small", 40, 40, (8, 2), 0, 40)
