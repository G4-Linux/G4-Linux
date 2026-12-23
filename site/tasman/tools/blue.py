#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""blue.py PICTURE: where the largest solid patch in the accent's blue is (a button, say): "X Y", its middle. Nothing, and
1, if there's none as large as a button. (shoot-details.sh: a button whose place depends on the words above it.)"""
import sys

from PIL import Image

STEP = 4
im = Image.open(sys.argv[1]).convert("RGB")
w, h = im.size[0] // STEP, im.size[1] // STEP
px = im.resize((w, h), Image.NEAREST).load()
blue = {(x, y) for y in range(h) for x in range(w) if px[x, y][2] > 170 and px[x, y][2] - px[x, y][0] > 110 and px[x, y][2] - px[x, y][1] > 60}
best = []
while blue:
    todo, patch = [blue.pop()], []
    while todo:
        x, y = todo.pop()
        patch.append((x, y))
        for n in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)):
            if n in blue:
                blue.remove(n)
                todo.append(n)
    best = max(best, patch, key=len)
xs, ys = [x for x, _ in best], [y for _, y in best]
if not best or (max(xs) - min(xs)) * STEP < 80 or (max(ys) - min(ys)) * STEP < 28:
    sys.exit(1)
print((min(xs) + max(xs)) * STEP // 2, (min(ys) + max(ys)) * STEP // 2)
