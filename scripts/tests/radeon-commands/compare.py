#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""compare.py A B [LINES]: two recordings of what a Radeon's driver handed to the kernel (record.h): the same, or where not.
Buffers are known by their place in a submission, not by their handle. A difference in a buffer is told by page; for a kept one, by word.
Ends with 0: the same, 1: not, 2: one of them can't be read."""
import struct, sys, collections
KEEP = 65536   # (record.h)
KIND = {1: 'relocs', 2: 'commands', 3: 'flags', 4: 'constants'}
def read(path):
    d = open(path, 'rb').read(); at = 0; out = []
    def u():
        nonlocal at; at += 4; return struct.unpack_from('>I', d, at - 4)[0]
    while at < len(d):
        assert d[at:at+4] == b'G4CS', at; at += 4; n = u(); cs = {'n': n, 'bufs': []}
        for _ in range(u()):
            k, l = u(), u(); cs[KIND[k]] = struct.unpack_from('>%dI' % l, d, at); at += 4 * l
        for i in range(len(cs['relocs']) // 4):
            h, size = u(), u(); pages, keep = [], []
            for _ in range((size + 4095) // 4096):
                pages.append(u())
                if size <= KEEP: keep.append(d[at:at+4096]); at += 4096
            cs['bufs'].append((h, size, pages, keep, cs['relocs'][4*i+1:4*i+4]))
        out.append(cs)
    return out
def packets(ib):
    """(index, register) of every word: which register a word goes to, or the kind of its packet."""
    at, where = 0, []
    while at < len(ib):
        h = ib[at]; t = h >> 30; n = ((h >> 16) & 0x3fff) + 1; where.append('header')
        if t == 0:
            r = (h & 0x1fff) << 2; one = h >> 15 & 1; where += ['%04X' % (r if one else r + 4*i) for i in range(n)]; at += n + 1
        elif t == 3: where += ['P3:%02X[%d]' % (h >> 8 & 255, i) for i in range(n)]; at += n + 1
        else: at += 1
    return where[:len(ib)]
def compare(a, b, show=12):
    told = collections.Counter(); lines = []
    if len(a) != len(b): lines.append('submissions: %d and %d' % (len(a), len(b))); told['number of submissions'] += 1
    for x, y in zip(a, b):
        n = x['n']; ia, ib = x['commands'], y['commands']
        if ia != ib:
            if len(ia) != len(ib): told['length of commands'] += 1; lines.append('#%d commands: %d and %d words' % (n, len(ia), len(ib)))
            w = packets(ia)
            for i, (p, q) in enumerate(zip(ia, ib)):
                if p != q: told['word for ' + w[i]] += 1; lines.append('#%d word %d (%s): %08x %08x' % (n, i, w[i], p, q)); 
                if p != q and len(ia) != len(ib): break
        if x.get('flags') != y.get('flags'): told['flags'] += 1; lines.append('#%d flags: %s %s' % (n, x.get('flags'), y.get('flags')))
        if len(x['bufs']) != len(y['bufs']): told['number of buffers'] += 1; lines.append('#%d buffers: %d and %d' % (n, len(x['bufs']), len(y['bufs']))); continue
        for i, (p, q) in enumerate(zip(x['bufs'], y['bufs'])):
            if p[1] != q[1]: told['size of a buffer'] += 1; lines.append('#%d buffer %d: %d and %d bytes' % (n, i, p[1], q[1])); continue
            if p[4] != q[4]: told['domains of a buffer'] += 1; lines.append('#%d buffer %d: domains %s %s' % (n, i, p[4], q[4]))
            for j, (s, t) in enumerate(zip(p[2], q[2])):
                if s == t: continue
                if p[3]:
                    va, vb = struct.unpack('>1024I', p[3][j]), struct.unpack('>1024I', q[3][j]); bad = [k for k in range(1024) if va[k] != vb[k]]
                    told['words in a buffer (new one 0)' if all(vb[k] == 0 for k in bad) else 'words in a buffer'] += len(bad)
                    lines.append('#%d buffer %d (%d bytes) page %d: %d words, first at %d: %08x %08x' % (n, i, p[1], j, len(bad), bad[0], va[bad[0]], vb[bad[0]]))
                else: told['pages in a big buffer'] += 1; lines.append('#%d buffer %d (%d bytes) page %d: another sum %08x %08x' % (n, i, p[1], j, s, t))
    return told, lines
if __name__ == '__main__':
    try: a, b = read(sys.argv[1]), read(sys.argv[2])
    except Exception as e: print('can\'t be read:', repr(e)); sys.exit(2)
    if not a or not b: print('nothing in it'); sys.exit(2)
    show = int(sys.argv[3]) if len(sys.argv) > 3 else 12
    told, lines = compare(a, b)
    print('%d submissions, %d words of commands, %d buffers, %d pages: %s' % (len(a), sum(len(c['commands']) for c in a), sum(len(c['bufs']) for c in a), sum(len(x[2]) for c in a for x in c['bufs']), 'the same' if not lines else 'NOT the same'))
    for k, v in told.most_common(): print('  %6d %s' % (v, k))
    for l in lines[:show]: print('   ', l)
    sys.exit(bool(lines))
