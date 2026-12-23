#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The answers that cpu.c's tests must come to, worked out another way: Python's own hashlib and zlib, and a packer and an
unpacker written from the description of the format, not from the C. With a file name, checks that cpu.c has these numbers in it."""
import hashlib, math, re, struct, sys, zlib

M = 0xffffffff


def rnd(s):
    s ^= s << 13 & M
    s ^= s >> 17
    s ^= s << 5 & M
    return s


def fill_random(n, seed):
    s, out = seed * 2654435761 & M | 1, bytearray()
    while len(out) < n:
        s = rnd(s)
        out += struct.pack(">I", s * 1597334677 & M)
    return bytes(out[:n])


def mix():
    x = 1
    for _ in range(1024):
        x = rnd(x) * 1664525 + 1013904223 & M
    return x


def text(n):
    s, words = 1234, []

    def step():
        nonlocal s
        s = rnd(s)
        return s

    for _ in range(200):
        words.append(bytes(97 + step() % 26 for _ in range(2 + step() % 8)))
    out = bytearray()
    while len(out) < n:
        r, q = step() % 200, step() % 200
        out += words[r * q // 200]
        if len(out) < n:
            out += b" " if step() % 12 else b"\n"
    return bytes(out[:n])


def more(n):
    return bytes([255] * (n // 255) + [n % 255])


def pack(t):
    """Greedy, a table of 4096 places by a hash of four bytes; the last five bytes are never part of a copy."""
    table, out, p, start, end = [0] * 4096, bytearray(), 1, 0, len(t)
    while p < end - 12:
        h = (int.from_bytes(t[p:p + 4], "little") * 2654435761 & M) >> 20
        q, table[h] = table[h], p
        if t[q:q + 4] != t[p:p + 4]:
            p += 1
            continue
        m = 4
        while p + m < end - 5 and t[q + m] == t[p + m]:
            m += 1
        lit = t[start:p]
        out.append(min(len(lit), 15) << 4 | min(m - 4, 15))
        if len(lit) >= 15:
            out += more(len(lit) - 15)
        out += lit + struct.pack("<H", p - q)
        if m - 4 >= 15:
            out += more(m - 19)
        p += m
        start = p
    lit = t[start:]
    out.append(min(len(lit), 15) << 4)
    if len(lit) >= 15:
        out += more(len(lit) - 15)
    return bytes(out + lit)


def unpack(b):
    out, i = bytearray(), 0

    def length(n):
        nonlocal i
        while n >= 15:
            c = b[i]
            i += 1
            n += c
            if c != 255:
                break
        return n

    while i < len(b):
        token = b[i]
        i += 1
        lit = length(token >> 4)
        out += b[i:i + lit]
        i += lit
        if i >= len(b):
            break
        back = b[i] | b[i + 1] << 8
        i += 2
        for _ in range(length(token & 15) + 4):
            out.append(out[-back])
    return bytes(out)


def divisions(x, y):
    n = 0
    while y:
        x, y, n = y, x % y, n + 1
    return n


data = fill_random(4096, 53)
sha = struct.unpack(">8I", hashlib.sha256(data).digest())
t = text(65536)
packed = pack(t)
assert unpack(packed) == t, "the packer or the unpacker here is wrong"
primes = sum(all(n % k for k in range(2, math.isqrt(n) + 1)) for n in range(2, 16384))
assert math.gcd(1836311903, 1134903170) == 1
answers = {
    "mix": f"b->golden = 0x{mix():08x}u",
    "primes": f"b->golden = {primes};",
    "divisions": f'NS, {divisions(1836311903, 1134903170)}, 0, 0, gcd_prepare',
    "packed size": f"b->n[0] != {len(packed)} ",
    "packed crc": f"!= 0x{zlib.crc32(packed):08x}u)",
    "crc and sha256": f"b->t->a ? 0x{sha[0] ^ sha[7]:08x}u : 0x{zlib.crc32(data):08x}u",
}
work = {
    "the kernel's sha256": "n == 64 * K ? 0x%08x : 0x%08x".replace("0x%08x", "0x%08xu") % tuple(d[0] ^ d[7] for d in (struct.unpack(">8I", hashlib.sha256(fill_random(n, 97)).digest()) for n in (65536, 4096))),
}
bad = 0
source = open(sys.argv[1]).read() if len(sys.argv) > 1 else ""
if source:
    source += open(sys.argv[1].replace("cpu.c", "kernel-work.c")).read()
for name, a in {**answers, **work}.items():
    ok = a in source
    bad += not ok
    print(f"{'ok  ' if ok else 'FAIL' if source else '    '} {name}: {a}")
sys.exit(bool(bad and source))
