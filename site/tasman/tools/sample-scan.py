#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A page on a made-up scanner's glass, for the launch page's picture of Scan (shoot-apps.sh scan). In the forge VM:

    python3 site/tasman/tools/sample-scan.py FOLDER SOURCE            (SOURCE: the tree Scan comes from)

FOLDER/page.png is a leaf of a family album, A4 at 100 dots an inch: a photograph of the coast (one of our wallpapers) and a few
words under it. FOLDER/photo says where the photograph lies on it, as Scan's test step "mark" wants it (300ths of an inch).
FOLDER/scanner.py is the stand-in from Scan's own tests, with that page on its glass and a plain name: it answers on this
computer alone (127.0.0.1), and no real scanner is looked for."""
import os
import sys

from PIL import Image, ImageDraw, ImageFont, ImageOps

D, SRC = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
FONTS = os.environ.get("G4SITE_ROOT", os.path.expanduser("~/work/site27/root")) + "/usr/share/fonts/"
PHOTO = os.path.join(SRC, "branding", "art", "wallpapers", "g4", "large", "wharariki.jpg")
STANDIN = os.path.join(SRC, "apps", "scan", "tests", "scanner.py")
W, H, EDGE = 850, 1169, 85
TITLE = "Wharariki, January 2004"
WORDS = ("The wind took Dad's hat on the first day and brought it back on the third. We camped behind the dunes, out of the "
         "worst of it, and counted seal pups in the pools at low tide.",
         "Nana walked to the far end and back before breakfast, and told nobody. There was sand in the pavlova tin until Easter.")


def font(size, *names):
    for n in names:
        if os.path.exists(FONTS + n):
            return ImageFont.truetype(FONTS + n, size)
    sys.exit("sample-scan: no such font in %s: %s" % (FONTS, ", ".join(names)))


def wrapped(draw, text, face, width):
    line = ""
    for word in text.split():
        if line and draw.textlength(line + " " + word, font=face) > width:
            yield line
            line = word
        else:
            line = (line + " " + word).strip()
    yield line


# Scan's stand-in first: if it has changed, say so and make nothing
t = open(STANDIN, encoding="utf-8").read()
at, name = "\n\nclass Scanner(BaseHTTPRequestHandler):\n", "Example Office 100"
if t.count(at) != 1 or "def sheet(n):" not in t or name not in t:
    sys.exit("sample-scan: %s has changed: update this tool" % STANDIN)

os.makedirs(D, exist_ok=True)
page = Image.new("RGB", (W, H), "#fcfbf7")
draw = ImageDraw.Draw(page)
bold, plain = font(38, "dejavu/DejaVuSerif-Bold.ttf", "inter/Inter-SemiBold.ttf"), font(23, "dejavu/DejaVuSerif.ttf", "inter/Inter-Regular.ttf")
draw.text((EDGE, 74), TITLE, fill="#2b2a28", font=bold)
# (a print, with its white edge, stuck on the page)
x, y, w = EDGE, 152, W - 2 * EDGE
h = w * 2 // 3
draw.rectangle((x + 3, y + 4, x + w + 3, y + h + 4), fill="#dedbd2")
draw.rectangle((x, y, x + w, y + h), fill="#ffffff", outline="#d6d3ca")
page.paste(ImageOps.fit(Image.open(PHOTO).convert("RGB"), (w - 24, h - 24), Image.LANCZOS), (x + 12, y + 12))
top = y + h + 44
for part in WORDS:
    for line in wrapped(draw, part, plain, w):
        draw.text((EDGE, top), line, fill="#3a3936", font=plain)
        top += 36
    top += 18
page.save(os.path.join(D, "page.png"))
with open(os.path.join(D, "photo"), "w") as f:
    f.write("%d:%d:%d:%d\n" % (x * 3, y * 3, w * 3, h * 3))
t = t.replace(name, "Office Scanner").replace(at, '\n\ndef sheet(n):\n    return Image.open(%r).convert("RGB")\n%s' % (os.path.join(D, "page.png"), at))
with open(os.path.join(D, "scanner.py"), "w", encoding="utf-8") as f:
    f.write(t)
print("sample-scan: a page, and a scanner for it, in %s" % D)
