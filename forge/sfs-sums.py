#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""sfs-sums.py IMAGE: has every packed block of a squashfs image made with zstd a checksum? It goes through all of them: the files' data, the
fragments, and the tables (inodes, folders, fragments, numbers, attributes). It looks at each zstd frame from its header to its last byte, and at
whether the blocks fill the image with nothing left between them. Exits 1, and says why, if one has no checksum or something doesn't add up.
Blocks that don't get smaller are stored as they are, by squashfs's own rule, and can't have one, with xz neither: it says how many."""
import ctypes, mmap, struct, sys

Z = ctypes.CDLL("libzstd.so.1"); Z.ZSTD_decompress.restype = ctypes.c_size_t
Z.ZSTD_decompress.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_size_t]
def stop(why): sys.exit(f"{sys.argv[1]}: {why}")
f = open(sys.argv[1], "rb"); m = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
magic, inodes, _, bs, nfrag, comp, _, flags, nids, major, _, _, used, idt, xat, itab, dtab, ftab, etab = struct.unpack_from("<IIIIIHHHHHHQQQQQQQQ", m, 0)
if magic != 0x73717368 or major != 4: stop("not a squashfs 4 image")
if comp != 6: stop(f"not packed with zstd (it says {comp})")
NONE = 0xffffffffffffffff; count = {}

def frame(what, at, size):
    """a zstd frame at this place, this long: with a checksum?"""
    if m[at:at + 4] != b"\x28\xb5\x2f\xfd": stop(f"{what} at {at}: no zstd frame")
    d = m[at + 4]; p = at + 5 + (0 if d & 32 else 1) + (0, 1, 2, 4)[d & 3] + ((1 if d & 32 else 0), 2, 4, 8)[d >> 6]
    if not d & 4: stop(f"{what} at {at} has no checksum")
    while True:
        h = int.from_bytes(m[p:p + 3], "little"); p += 3 + (1 if h >> 1 & 3 == 1 else h >> 3)
        if h >> 1 & 3 == 3 or p > at + size: stop(f"{what} at {at}: damaged")
        if h & 1: break
    if p + 4 != at + size: stop(f"{what} at {at}: {size} bytes, but its frame has {p + 4 - at}")
def seen(what, raw): c = count.setdefault(what, [0, 0]); c[raw] += 1
def meta(what, at):
    """a block of a table: its contents, and where the next one starts"""
    h, = struct.unpack_from("<H", m, at); n = h & 0x7fff; at += 2; seen(what, h >> 15)
    if h & 0x8000: return m[at:at + n], at + n
    frame(what, at, n); out = ctypes.create_string_buffer(8192); k = Z.ZSTD_decompress(out, 8192, m[at:at + n], n)
    if k > 8192: stop(f"{what} at {at}: can't be unpacked")
    return out.raw[:k], at + n
def run(what, at, end):
    out = []
    while at < end: d, at = meta(what, at); out.append(d)
    if at != end: stop(f"{what}: ends at {at}, not at {end}")
    return b"".join(out)
def listed(what, at, n, each):
    """a table found by a list of its blocks: contents, and where its first block starts"""
    ptr = struct.unpack_from(f"<{(n * each + 8191) // 8192}Q", m, at)
    return run(what, ptr[0], at) if ptr else b"", (ptr[0] if ptr else at)
def data(what, at, size):
    n = size & 0xffffff
    if size >> 24: seen(what, 1)
    else: seen(what, 0); frame(what, at, n)
    spans.append((at, n))

spans = []
frags, first = listed("fragment table", ftab, nfrag, 16) if nfrag else (b"", None)
for i in range(nfrag): data("fragments", *struct.unpack_from("<QI", frags, 16 * i))
ends = [x for x in (first, etab, idt, xat, used) if x not in (None, NONE)]
if etab != NONE: ends.append(listed("inode numbers", etab, inodes, 8)[1])
ends.append(listed("user numbers", idt, nids, 4)[1])
if xat != NONE:
    xs, xn = struct.unpack_from("<QI", m, xat); ptr = struct.unpack_from(f"<{(xn * 16 + 8191) // 8192}Q", m, xat + 16)
    run("attributes", ptr[0], xat); run("attributes", xs, ptr[0]); ends.append(xs)
run("folders", dtab, min(x for x in ends if x >= dtab)); d = run("inodes", itab, dtab); p = 0; files = 0
for _ in range(inodes):
    t, = struct.unpack_from("<H", d, p); q = p + 16
    if t in (2, 9):
        if t == 2: at, fr, _, size = struct.unpack_from("<IIII", d, q); q += 16
        else: at, size, _, _, fr, _, _ = struct.unpack_from("<QQQIIII", d, q); q += 40
        n = size // bs if fr != 0xffffffff else (size + bs - 1) // bs; files += 1
        for s in struct.unpack_from(f"<{n}I", d, q):
            if s: data("files' data", at, s); at += s & 0xffffff
        p = q + 4 * n
    elif t == 1: p = q + 16
    elif t == 8:
        n, = struct.unpack_from("<H", d, q + 16); p = q + 24
        for _ in range(n): p += 12 + struct.unpack_from("<I", d, p + 8)[0] + 1
    elif t in (3, 10): p = q + 8 + struct.unpack_from("<I", d, q + 4)[0] + (4 if t == 10 else 0)
    elif t in (4, 5, 11, 12): p = q + 8 + (4 if t > 7 else 0)
    elif t in (6, 7, 13, 14): p = q + 4 + (4 if t > 7 else 0)
    else: stop(f"an inode of a kind it doesn't know ({t})")
if p != len(d): stop(f"the inodes end at {p}, not at {len(d)}")
at = 96 + (2 + (struct.unpack_from("<H", m, 96)[0] & 0x7fff) if flags & 1024 else 0)
for a, n in sorted(set(spans)):
    if a != at: stop(f"something between {at} and {a} belongs to no block")
    at = a + n
if at != itab: stop(f"something between {at} and {itab} belongs to no block")
raw = [sum(c[i] for w, c in count.items() if (w in ("files' data", "fragments")) == k) for k in (True, False) for i in (0, 1)]
print(f"   every packed block has its checksum: {raw[0]} of data and {raw[2]} of the tables, {files} files (stored as they are, without one: {raw[1]} and {raw[3]})")
