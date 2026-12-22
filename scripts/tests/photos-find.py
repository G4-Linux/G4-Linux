#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Where something is on a screenshot, for Photos' tests: prints "X Y" (or "0 0").

    photos-find.py IMAGE accent     the chosen photo (its blue frame)
    photos-find.py IMAGE magenta    a tile of pure magenta (Files' thumbnail, made up)
    photos-find.py IMAGE button     the blue (suggested) button below the toolbar
    photos-find.py IMAGE photo FILE the photo in FILE, as the viewer shows it (as large as fits); fails if it isn't there
"""
import sys
from PIL import Image, ImageChops, ImageOps, ImageStat

im = Image.open(sys.argv[1]).convert("RGB")
W, H = im.size
px = im.load()
mode = sys.argv[2]


def blue(c):
    return c[2] > 190 and c[0] < 80 and 80 < c[1] < 170


if mode == "photo":
    # (the viewer's space, right of the sidebar and below the toolbar, to within a few pixels of its height)
    photo = ImageOps.exif_transpose(Image.open(sys.argv[3])).convert("RGB")
    best = (999, 0, 0)
    for bottom in range(676, 694, 2):
        k = min(774 / photo.width, (bottom - 109) / photo.height)
        w, h = int(photo.width * k), int(photo.height * k)
        x, y = 218 + (774 - w) // 2, 109 + (bottom - 109 - h) // 2
        a, b = im.crop((x, y, x + w, y + h)).resize((64, 48)), photo.resize((64, 48))
        best = min(best, (sum(ImageStat.Stat(ImageChops.difference(a, b)).mean) / 3, x + w // 2, y + h // 2))
    print(best[1], best[2], "%.1f" % best[0])
    sys.exit(best[0] > 8)
if mode == "magenta":
    test = lambda c: c[0] > 230 and c[1] < 30 and c[2] > 230
    area = (218, 106, W, H)
elif mode == "button":
    test = blue
    area = (218, 106, W, 170)
else:
    test = blue
    area = (218, 106, W - 20, H - 70)
pts = [(x, y) for y in range(area[1], area[3]) for x in range(area[0], area[2]) if test(px[x, y])]
if not pts:
    print(0, 0)
else:
    xs = [p[0] for p in pts]
    ys = [p[1] for p in pts]
    print((min(xs) + max(xs)) // 2, (min(ys) + max(ys)) // 2)
