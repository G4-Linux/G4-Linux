#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# The tables of AES's rounds by permutations, in forge/portage/patches/dev-libs/nettle: found anew from AES's definition, and proved
# for all 256 bytes. The idea is Mike Hamburg's ("Accelerating AES with Vector Permute Instructions", 2009): a byte is written as
# i*s + k*t, with i and k in the field of 16 elements, and with j = i + k and a fixed a, "infinity" being what 1/0 gives:
#     io = 1/(1/i + a/k) + j        jo = 1/(1/j + a/k) + i
# and the byte's inverse is a sum of something that depends on io alone and something that depends on jo alone.
# So every step is a table of 16 bytes, which vperm looks up in the same time whatever the byte is.
#   python3 scripts/tests/nettle-aes-tables.py        prints the tables as C
import sys

def mul(a, b, poly=0x11b):
    r = 0
    while b:
        if b & 1: r ^= a
        a <<= 1
        if a & 0x100: a ^= poly
        b >>= 1
    return r
INV = [0] * 256
for x in range(1, 256): INV[x] = next(y for y in range(1, 256) if mul(x, y) == 1)
def affine(x): return x ^ (x << 1 | x >> 7) & 255 ^ (x << 2 | x >> 6) & 255 ^ (x << 3 | x >> 5) & 255 ^ (x << 4 | x >> 4) & 255   # without its constant, 0x63
sub = sorted(x for x in range(256) if x == 0 or mul(mul(mul(mul(x, x), mul(x, x)), mul(mul(x, x), mul(x, x))), mul(mul(mul(x, x), mul(x, x)), mul(mul(x, x), mul(x, x)))) == x)   # x^16 = x: the 16 elements
assert len(sub) == 16
basis = []                                                                                  # as nibbles
for x in sub[1:]:
    span = {0}
    for b in basis: span |= {y ^ b for y in span}
    if x not in span: basis.append(x)
elem = [0] * 16
for n in range(16):
    for b in range(4): elem[n] ^= basis[b] * (n >> b & 1)
nib = {e: n for n, e in enumerate(elem)}
INF = 0x10
ninv = [INF] + [nib[INV[elem[n]]] for n in range(1, 16)]                                     # 1/n
def look(t, i): return 0 if i & 16 else t[i & 15]                                           # vperm (table, zeros, i)
def outs(i, k, ninva):
    j = i ^ k; ak = ninva[k]; io = look(ninv, ninv[i] ^ ak) ^ j; jo = look(ninv, ninv[j] ^ ak) ^ i; return io, jo

def tables(f, F):
    """U and V with U[io] ^ V[jo] = f(x) for each byte x, or None"""
    U, V = [None] * 16, [None] * 16; U[0] = 0 if any(not (F[x][0] & 16) and F[x][0] == 0 for x in range(256)) else 0
    eq = []
    for x in range(256):
        io, jo = F[x]; eq.append((None if io & 16 else io & 15, None if jo & 16 else jo & 15, f(x)))
    known = {("u", 0): 0}; todo = eq                                                       # (one of them is free: U[0] = 0)
    for _ in range(40):
        left = []
        for io, jo, v in todo:
            a = 0 if io is None else known.get(("u", io)); b = 0 if jo is None else known.get(("v", jo))
            if a is not None and b is not None:
                if a ^ b != v: return None
            elif a is not None: known[("v", jo)] = v ^ a
            elif b is not None: known[("u", io)] = v ^ b
            else: left.append((io, jo, v))
        if len(left) == len(todo): break
        todo = left
    if todo: return None
    return [known.get(("u", n), 0) for n in range(16)], [known.get(("v", n), 0) for n in range(16)]

def search():
    for a in range(1, 16):
        ninva = [INF] + [nib[mul(elem[a], INV[elem[n]])] for n in range(1, 16)]
        F2 = [[outs(i, k, ninva) for k in range(16)] for i in range(16)]
        if len({F2[i][k] for i in range(16) for k in range(16)}) < 256: continue
        for s in range(1, 256):
            for t in range(1, 256):
                if mul(s, INV[t]) in nib: continue
                F = [None] * 256
                for i in range(16):
                    for k in range(16): F[mul(elem[i], s) ^ mul(elem[k], t)] = F2[i][k]
                if tables(lambda x: INV[x], F): return a, s, t, ninva, F
a, s, t, ninva, F = search()
B = [0] * 256
for i in range(16):
    for k in range(16): B[mul(elem[i], s) ^ mul(elem[k], t)] = i << 4 | k
assert all(B[x ^ y] == B[x] ^ B[y] for x in range(256) for y in (1, 2, 4, 8, 16, 32, 64, 128))
S = [affine(INV[x]) for x in range(256)]; assert S[0x53] ^ 0x63 == 0xed and S[0] ^ 0x63 == 0x63 and S[1] ^ 0x63 == 0x7c
sb1, sb2, sbo = tables(lambda x: B[S[x]], F), tables(lambda x: B[mul(2, S[x])], F), tables(lambda x: S[x], F); assert sb1 and sb2 and sbo
for x in range(256):                                                                       # once more, as the vectors do it
    y = B[x]; io, jo = outs(y >> 4, y & 15, ninva)
    assert look(sb1[0], io) ^ look(sb1[1], jo) == B[S[x]] and look(sb2[0], io) ^ look(sb2[1], jo) == B[mul(2, S[x])] and look(sbo[0], io) ^ look(sbo[1], jo) == S[x]
out = {"inv": ninv, "inva": ninva, "in_lo": [B[n] for n in range(16)], "in_hi": [B[n << 4] for n in range(16)], "sb1_i": sb1[0], "sb1_j": sb1[1], "sb2_i": sb2[0], "sb2_j": sb2[1], "sbo_i": sbo[0], "sbo_j": sbo[1]}
for n, v in out.items(): print("static const v16 %s =\n  {%s,\n   %s};" % (n, ",".join("0x%02x" % x for x in v[:8]), ",".join("0x%02x" % x for x in v[8:])))
print("/* 0x63 in the new form: 0x%02x */" % B[0x63], file=sys.stderr)
