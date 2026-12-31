#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""For gimp-numbers.sh: files whose numbers a big-endian GIMP read wrongly, made here byte by byte.
  gimp-numbers.py make FOLDER     writes them, and jobs.scm, which GIMP runs
  gimp-numbers.py check FOLDER    what GIMP made of them, point by point, from its log and its PNG files"""
import os
import re
import struct
import sys
import zlib

W, H = 40, 24


def point(x, y):
    """The real picture: every point its own colour"""
    return x * 6, y * 10, (x + y) * 4


def picture():
    return b"".join(bytes(point(x, y)) for y in range(H) for x in range(W))


def tiff(pages):
    """A big-endian TIFF. pages: (width, height, points, tags); a tag's value is a number, or a list of doubles"""
    out, link = bytearray(b"MM\0*\0\0\0\0"), 4
    for w, h, data, more in pages:
        strip = len(out)
        out += data
        bits = len(out)
        out += struct.pack(">3H", 8, 8, 8)
        tags = {256: (4, 1, w), 257: (4, 1, h), 258: (3, 3, bits), 259: (3, 1, 1), 262: (3, 1, 2), 273: (4, 1, strip),
                277: (3, 1, 3), 278: (4, 1, h), 279: (4, 1, len(data)), 284: (3, 1, 1)}
        for tag, value in more.items():
            if isinstance(value, list):
                tags[tag] = (12, len(value), len(out))
                out += struct.pack(">%dd" % len(value), *value)
            else:
                tags[tag] = (4, 1, value)
        out += b"\0" * (len(out) % 2)
        out[link:link + 4] = struct.pack(">I", len(out))
        out += struct.pack(">H", len(tags))
        for tag, (kind, count, value) in sorted(tags.items()):
            short = kind == 3 and count == 1
            out += struct.pack(">HHI", tag, kind, count) + (struct.pack(">HH", value, 0) if short else struct.pack(">I", value))
        link = len(out)
        out += b"\0\0\0\0"
    return bytes(out)


def packbits(line):
    return b"".join(bytes([len(line[i:i + 128]) - 1]) + line[i:i + 128] for i in range(0, len(line), 128))


def psd(packed):
    """A Photoshop file with its resolution (150 by 150) and one layer over the whole picture"""
    planes = [bytes(point(x, y)[c] for y in range(H) for x in range(W)) for c in range(3)]
    lines = [[p[y * W:(y + 1) * W] for y in range(H)] for p in planes]

    def channel(rows):
        if not packed:
            return b"\0\0" + b"".join(rows)
        rows = [packbits(r) for r in rows]
        return b"\0\1" + b"".join(struct.pack(">H", len(r)) for r in rows) + b"".join(rows)

    resolution = struct.pack(">IHHIHH", 150 << 16, 1, 1, 150 << 16, 1, 1)
    resources = b"8BIM" + struct.pack(">HHI", 1005, 0, len(resolution)) + resolution
    channels = [channel(l) for l in lines]
    name = b"\x05Layer\0\0"
    extra = struct.pack(">II", 0, 0) + name
    layer = struct.pack(">4iH", 0, 0, H, W, 3) + b"".join(struct.pack(">hI", c, len(channels[c])) for c in range(3))
    layer += b"8BIMnorm" + bytes([255, 0, 0, 0]) + struct.pack(">I", len(extra)) + extra
    info = struct.pack(">h", 1) + layer + b"".join(channels)
    info += b"\0" * (len(info) % 2)
    layers = struct.pack(">I", len(info)) + info + struct.pack(">I", 0)
    flat = [r for l in lines for r in l]
    whole = channel(flat)
    return b"8BPS" + struct.pack(">H6xHIIHH", 1, 3, H, W, 8, 3) + struct.pack(">I", 0) + struct.pack(">I", len(resources)) + resources \
        + struct.pack(">I", len(layers)) + layers + whole


def otb(wide):
    """Nokia's, in black and white: a type, the sizes in one byte or in two, a depth of 1, then a bit for each point"""
    w, h = 72, 28
    bits = b"".join(bytes(0xF0 if (y // 4) % 2 else 0x0F for _ in range(w // 8)) for y in range(h))
    return (struct.pack(">BHHB", 0x10, w, h, 1) if wide else struct.pack(">4B", 0, w, h, 1)) + bits


def png():
    def part(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    lines = b"".join(b"\0" + picture()[y * W * 3:(y + 1) * W * 3] for y in range(H))
    return b"\x89PNG\r\n\x1a\n" + part(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 2, 0, 0, 0)) + part(b"IDAT", zlib.compress(lines)) + part(b"IEND", b"")


PREVIEW = b"\xff\0\0" * (W // 2 * (H // 2))
FILES = {
    "plain.png": png,
    "preview.tif": lambda: tiff([(W, H, picture(), {}), (W // 2, H // 2, PREVIEW, {254: 1})]),
    "map.tif": lambda: tiff([(W, H, picture(), {33550: [10.0, 20.0, 0.0], 33922: [0.0, 0.0, 0.0, 500.0, 600.0, 0.0]})]),
    "packed.psd": lambda: psd(True),
    "raw.psd": lambda: psd(False),
    "small.otb": lambda: otb(False),
    "wide.otb": lambda: otb(True),
}


def make(folder):
    for name, content in FILES.items():
        with open(os.path.join(folder, name), "wb") as f:
            f.write(content())
    with open(os.path.join(folder, "jobs.scm"), "w") as f:
        f.write('''(define D "%s/")
(define (one r) (if (pair? r) (car r) r))
(define (say . w) (gimp-message (apply string-append "RESULT " w)))
(define (size i) (string-append (number->string (one (gimp-image-get-width i))) "x" (number->string (one (gimp-image-get-height i)))
	" layers " (number->string (vector-length (one (gimp-image-get-layers i)))) " resolution " (number->string (round (car (gimp-image-get-resolution i))))))
(define (layers i) (one (gimp-image-get-layers i)))
(define (first-page i) (while (> (vector-length (layers i)) 1) (gimp-image-remove-layer i (vector-ref (layers i) 0))) (gimp-image-resize-to-layers i))
(define (look f) (catch (say f " NOT OPENED") (let ((i (one (gimp-file-load RUN-NONINTERACTIVE (string-append D f)))))
	(say f " " (size i)) (first-page i) (gimp-file-save RUN-NONINTERACTIVE i (string-append D f ".png")) (gimp-image-delete i))))
(define (there-and-back f x) (let ((g (string-append f "." x))) (catch (say g " NOT SAVED") (let ((i (one (gimp-file-load RUN-NONINTERACTIVE (string-append D f)))))
	(gimp-file-save RUN-NONINTERACTIVE i (string-append D g)) (gimp-image-delete i) (say g " saved")))
	(look g)))
''' % os.path.abspath(folder))
        for name in FILES:
            f.write('(look "%s")\n' % name)
        # (GIMP puts a preview into the TIFFs it saves; Photoshop's and JPEG's options are fractions and whole numbers)
        f.write('(there-and-back "plain.png" "tif")\n(there-and-back "plain.png" "psd")\n(there-and-back "plain.png" "jpg")\n(there-and-back "map.tif" "tif")\n(say "END")\n')


def tags(path):
    """The first page's tags in a TIFF: {tag: how many}"""
    d = open(path, "rb").read()
    e = ">" if d[:2] == b"MM" else "<"
    at = struct.unpack(e + "I", d[4:8])[0]
    n = struct.unpack(e + "H", d[at:at + 2])[0]
    return {t: c for t, _, c in (struct.unpack(e + "HHI", d[at + 2 + 12 * i:at + 10 + 12 * i]) for i in range(n))}


def check(folder):
    from PIL import Image
    log = open(os.path.join(folder, "log"), errors="replace").read()
    said = {f: re.sub(r"\.0*$", "", what) for f, what in re.findall(r"RESULT (\S+) ([^\n]*)", log)}
    wrong = 0

    def result(name, bad):
        nonlocal wrong
        wrong += bool(bad)
        print("%s  %s%s" % ("FAIL" if bad else "ok  ", name, ": " + bad if bad else ""))

    def same(name, near):
        path = os.path.join(folder, name + ".png")
        if not os.path.exists(path):
            return "no picture came of it"
        im = Image.open(path).convert("RGB")
        if im.size != (W, H):
            return "its picture is %dx%d" % im.size
        for y in range(H):
            for x in range(W):
                if max(abs(a - b) for a, b in zip(im.getpixel((x, y)), point(x, y))) > near:
                    return "the point %d, %d is %r, not %r" % (x, y, im.getpixel((x, y)), point(x, y))
        return ""

    def opened(name, what, title, near=0):
        got = said.get(name, "nothing said")
        result(title, "" if got == what and not same(name, near) else "%s (should be %s)%s" % (got, what, "; " + same(name, near) if same(name, near) else ""))

    whole = "%dx%d layers 1 resolution " % (W, H)
    opened("plain.png", whole + "72", "a PNG opens (none of the faults is in its way)")
    # (Without a window GIMP opens every page of a TIFF, on every computer. In its window one chooses,
    # and a page that it knows to be a preview isn't offered: it says so in its debugging notes.)
    known = log.count("Page 1 is a FILETYPE_REDUCEDIMAGE thumbnail")
    result("the previews in three TIFFs, two of them GIMP's own, are known as previews", "" if known == 3 else "%d of 3" % known)
    result("a TIFF with a preview: its real page", same("preview.tif", 0))
    result("a TIFF that GIMP saved with a preview: its real page", same("plain.png.tif", 0))
    opened("map.tif", whole + "72", "a map's TIFF opens")
    path = os.path.join(folder, "map.tif.tif")
    have = tags(path) if os.path.exists(path) else {}
    # (Right without a patch, though it doesn't look so: libtiff says how many in 4 bytes here, not in the 2 that GIMP's table asks for)
    result("saved again, it still has 3 and 6 of its coordinates", "" if (have.get(33550), have.get(33922)) == (3, 6) else "%r and %r" % (have.get(33550), have.get(33922)))
    opened("packed.psd", whole + "150", "a packed Photoshop file opens")
    opened("raw.psd", whole + "150", "one that isn't packed opens")
    opened("plain.png.psd", whole + "72", "a Photoshop file that GIMP saved opens")
    opened("plain.png.jpg", whole + "72", "a JPEG that GIMP saved opens", 60)
    for name, kind in (("small.otb", "one byte"), ("wide.otb", "two bytes")):
        got = said.get(name, "nothing said")
        result("an OTB with sizes of %s is 72x28" % kind, "" if got.startswith("72x28 ") else got)
    if "END" not in said and "RESULT END" not in log:
        result("GIMP got to the end", "it stopped before: " + " ".join(log.split())[-300:])
    if re.search(r"is invalid or out of range|default_value >=|assertion .*minimum", log):
        result("GIMP reads its own settings without a complaint", re.search(r"[^\n]*(is invalid or out of range|default_value >=|assertion [^\n]*minimum)[^\n]*", log)[0][-200:])
    return wrong


if __name__ == "__main__":
    if len(sys.argv) != 3 or sys.argv[1] not in ("make", "check"):
        sys.exit(__doc__)
    sys.exit(make(sys.argv[2]) if sys.argv[1] == "make" else min(check(sys.argv[2]), 100))
