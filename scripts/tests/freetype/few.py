#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""few.py OUT FONT...: each font again with only a few of its characters, as web sites send them. All glyphs and OpenType features
stay; only the character table is made anew. So a script has glyphs that only a feature reaches, or none that hinting is measured on."""
import os, struct, sys

SETS = {"digits": "30-39", "caps": "41-43,54", "marks": "300-36f", "viet": "102-103,1a0-1a1,1af-1b0,1ea0-1ef9", "cyrillic": "444,434,449", "greek": "3b2,3c6",
        "extended": "100-24f,1e00-1eff", "raised": "b2,b3,b9,2070-208e", "hindi": "902,903,93c,941", "punctuation": "21,2c,2e,3f"}


def characters(cmap):
    """{character: glyph} of the best Unicode table."""
    best = {}
    for i in range(struct.unpack(">H", cmap[2:4])[0]):
        platform, encoding, at = struct.unpack(">HHL", cmap[4 + 8 * i:12 + 8 * i])
        form, got = struct.unpack(">H", cmap[at:at + 2])[0], {}
        if platform not in (0, 3) or (platform == 3 and encoding not in (1, 10)):
            continue
        if form == 12:
            for g in range(struct.unpack(">L", cmap[at + 12:at + 16])[0]):
                a, b, glyph = struct.unpack(">LLL", cmap[at + 16 + 12 * g:at + 28 + 12 * g])
                got.update((c, glyph + c - a) for c in range(a, b + 1))
        elif form == 4:
            n = struct.unpack(">H", cmap[at + 6:at + 8])[0] // 2
            row = lambda k: struct.unpack(">%dH" % n, cmap[k:k + 2 * n])
            ends, starts, deltas, offsets = row(at + 14), row(at + 16 + 2 * n), row(at + 16 + 4 * n), row(at + 16 + 6 * n)
            for k in range(n):
                for c in range(starts[k], min(ends[k], 0xfffe) + 1):
                    glyph = c
                    if offsets[k]:
                        p = at + 16 + 6 * n + 2 * k + offsets[k] + 2 * (c - starts[k])
                        glyph = struct.unpack(">H", cmap[p:p + 2])[0]
                        if not glyph:
                            continue
                    glyph = (glyph + deltas[k]) & 0xffff
                    if glyph:
                        got[c] = glyph
        if len(got) > len(best):
            best = got
    return best


def main(out, fonts):
    made = 0
    for path in fonts:
        data = open(path, "rb").read()
        if data[:4] not in (b"\0\1\0\0", b"OTTO", b"true"):
            continue
        tables = {}
        for i in range(struct.unpack(">H", data[4:6])[0]):
            tag, _, at, size = struct.unpack(">4sLLL", data[12 + 16 * i:28 + 16 * i])
            tables[tag] = data[at:at + size]
        if b"cmap" not in tables:
            continue
        every = characters(tables[b"cmap"])
        for name, ranges in SETS.items():
            few = {}
            for part in ranges.split(","):
                a, _, b = part.partition("-")
                few.update((c, every[c]) for c in range(int(a, 16), int(b or a, 16) + 1) if c in every)
            if not few:
                continue
            groups = b"".join(struct.pack(">LLL", c, c, few[c]) for c in sorted(few))
            tables[b"cmap"] = struct.pack(">HHHHL", 0, 1, 3, 10, 12) + struct.pack(">HHLLL", 12, 0, 16 + len(groups), 0, len(few)) + groups
            at, head, body = 12 + 16 * len(tables), b"", b""
            for tag in sorted(tables):
                table = tables[tag]
                head += struct.pack(">4sLLL", tag, 0, at + len(body), len(table))
                body += table + b"\0" * (-len(table) % 4)
            base = os.path.splitext(os.path.basename(path))[0]
            with open("%s/%s-%s.ttf" % (out, base, name), "wb") as f:
                f.write(data[:4] + struct.pack(">HHHH", len(tables), 0, 0, 0) + head + body)
            made += 1
    print(made, "fonts with few characters")


main(sys.argv[1], sys.argv[2:])
