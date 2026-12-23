#!/usr/bin/env python3
"""Crop boxes from shoot-details.sh's window geometries (out/site27/shots/detail/NAME.geo: x y w h
in screen pixels): 16:10, the window with a margin of wallpaper around it, centred on it
and kept on the 2048x1536 screen. Fills in crops.json's boxes that are still empty, for
the captures that exist, and again those it made before (auto: true), as the windows may
have moved; a box set by hand is never changed. ("within": [x, y, w] is a box set by hand inside its window, from the
window's top left corner: found again wherever the window is.) Prints what it set.

    python3 site/tasman/tools/autobox.py [--margin 48]
"""
import json
import os
import sys
from collections import OrderedDict

HERE = os.path.dirname(os.path.abspath(__file__))
DETAIL = os.environ.get("G4SITE_DETAIL", os.path.join(HERE, "..", "..", "..", "out", "site27", "shots", "detail"))
SW, SH = 2048, 1536
margin = int(sys.argv[sys.argv.index("--margin") + 1]) if "--margin" in sys.argv else 48


def box(x, y, w, h):
    W = max(w + 2 * margin, (h + 2 * margin) * 1.6)
    W = min(W, SW, SH * 1.6)
    H = W / 1.6
    cx, cy = x + w / 2, y + h / 2
    x0 = min(max(0, cx - W / 2), SW - W)
    y0 = min(max(0, cy - H / 2), SH - H)
    return [int(x0), int(y0), int(W)]


path = os.path.join(HERE, "crops.json")
crops = json.load(open(path), object_pairs_hook=OrderedDict)
for name, spec in crops.items():
    if name.startswith("_") or (spec.get("box") and not spec.get("auto") and not spec.get("within")):
        continue                       # (a box set by hand stays; one made here is made again)
    geo = os.path.join(DETAIL, spec["from"] + ".geo")
    if not (os.path.exists(geo) and os.path.exists(os.path.join(DETAIL, spec["from"] + "-light.png"))):
        continue
    if spec.get("within"):
        x, y = map(int, open(geo).read().split()[:2])
        spec["box"] = [x + spec["within"][0], y + spec["within"][1], spec["within"][2]]
    else:
        spec["box"] = box(*map(int, open(geo).read().split()))
        spec["auto"] = True
    print("autobox: %s from %s: %s" % (name, spec["from"], spec["box"]))
json.dump(crops, open(path, "w"), indent=1, ensure_ascii=False)
