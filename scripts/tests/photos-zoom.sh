#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Photos: an open photo zooms (View > Zoom In, Zoom Out, Actual Size, Zoom to Fit and their keys, Control and the wheel),
# is dragged about, and the next one is fitted again. The photo's colours say which of its pixels is where on the screen.
#   scripts/tests/photos-zoom.sh        in the forge VM (needs PIL, xdotool)
set -u
REPO=$(cd "$(dirname "$0")/../.." && pwd); S=$REPO/scripts/tests/photos-app.sh
export G4PHOTOS_DIR=$(mktemp -d "${G4_TEST_ROOT:-$HOME/work}/photos-zoom.XXXXXX") G4_PHOTOS_TEST=1; T=$G4PHOTOS_DIR
trap '$S stop > /dev/null 2>&1; $S wipe > /dev/null 2>&1' EXIT
pass=0 fail=0
key() { $S x xdotool key "$@"; sleep 1.2; }
shot() { $S shot "$1" > /dev/null; }
$S build | tail -1; $S data 3 0 | tail -1
python3 -I - "$T/home/Pictures/zz-colours.png" <<'P'
import sys; from PIL import Image
w, h = 2400, 1800; r = bytes(x * 255 // (w - 1) for x in range(w)); im = Image.merge("RGB", (Image.frombytes("L", (w, h), r * h), Image.frombytes("L", (w, h), b"".join(bytes([y * 255 // (h - 1)]) * w for y in range(h))), Image.new("L", (w, h), 200))); im.save(sys.argv[1])
P
$S start > /dev/null; $S photos --index > /dev/null 2>&1
setsid $S photos > "$T/run.log" 2>&1 < /dev/null &
sleep 5; key ctrl+4; key Left; key Return; key Right; sleep 1.5; shot fitted
key ctrl+plus; key ctrl+plus; sleep .8; shot twice
key ctrl+0; sleep 1; shot actual
read -r CX CY < <(python3 -I - "$T/shots/fitted.png" <<'P'
import sys; from PIL import Image
im = Image.open(sys.argv[1]).convert("RGB"); b = im.split()[2].point(lambda v: 255 if abs(v - 200) < 3 else 0); W, H = im.size
col = [x for x in range(W) if sum(1 for y in range(0, H, 8) if b.getpixel((x, y))) > H / 8 * .4]; row = [y for y in range(H) if sum(1 for x in range(0, W, 8) if b.getpixel((x, y))) > W / 8 * .3]
print((col[0] + col[-1]) // 2 if col else 0, (row[0] + row[-1]) // 2 if row else 0)
P
)
$S x xdotool mousemove "$CX" "$CY" mousedown 1 mousemove_relative -- -60 -20 mousemove_relative -- -60 -20 mouseup 1; sleep .8; shot dragged
key ctrl+9; shot fitted-again
key ctrl+minus; shot no-smaller
$S x xdotool mousemove "$((CX + 90))" "$((CY + 60))" keydown ctrl click 4 click 4 keyup ctrl; sleep 1.2; shot wheel
key Left; key Right; shot next-and-back
python3 -I - "$T/shots" "$CX" "$CY" <<'P'
import sys; from PIL import Image, ImageChops
d, cx, cy = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]); bad = 0
def at(n, x, y):          # which of the photo's pixels is at x,y: the middle of 9 x 9
    im = Image.open("%s/%s.png" % (d, n)).convert("RGB").crop((x - 4, y - 4, x + 5, y + 5)); p = list(im.getdata()); n = len(p)
    return sum(c[0] for c in p) / n / 255 * 2399, sum(c[1] for c in p) / n / 255 * 1799
def scale(n): a, b = at(n, cx - 150, cy), at(n, cx + 150, cy); return 300 / (b[0] - a[0]) if b[0] - a[0] > 1 else 0
def ok(what, good, say=""):
    global bad; bad += not good; print("%-5s %s%s" % ("ok" if good else "FAIL", what, "" if good else "   " + say))
def same(a, b): return ImageChops.difference(*(Image.open("%s/%s.png" % (d, n)).convert("RGB").crop((cx - 200, cy - 150, cx + 200, cy + 150)) for n in (a, b))).getbbox() is None
f = scale("fitted"); ok("the photo is open, fitted to the window", .1 < f < .5 and abs(at("fitted", cx, cy)[0] - 1200) < 25, "%.3f" % f)
s = scale("twice"); ok("Zoom In twice: 1.56 times as large, about the middle", abs(s / f - 1.5625) < .06 and abs(at("twice", cx, cy)[0] - 1200) < 25, "%.3f, %s" % (s / f, at("twice", cx, cy)))
s = scale("actual"); ok("Actual Size: a pixel for a pixel", abs(s - 1) < .06, "%.3f" % s)
a, b = at("actual", cx, cy), at("dragged", cx, cy); ok("dragged 120 left and 40 up, it follows the pointer", abs(b[0] - a[0] - 120) < 15 and abs(b[1] - a[1] - 40) < 15, "%s %s" % (a, b))
ok("Zoom to Fit: as at first", same("fitted", "fitted-again")); ok("Zoom Out of a fitted photo changes nothing", same("fitted", "no-smaller"))
s = scale("wheel"); a, b = at("fitted", cx + 90, cy + 60), at("wheel", cx + 90, cy + 60); ok("Control and the wheel: larger, what's under the pointer stays there", abs(s / f - 1.5625) < .06 and abs(a[0] - b[0]) < 25 and abs(a[1] - b[1]) < 25, "%.3f %s %s" % (s / f, a, b))
ok("another photo and back: fitted again", same("fitted", "next-and-back")); print("%d of 8 right" % (8 - bad)); sys.exit(bad > 0)
P
r=$?; [ -n "${KEEP_SHOTS:-}" ] && mkdir -p "$KEEP_SHOTS" && cp "$T"/shots/*.png "$KEEP_SHOTS/"
grep -aE "CRITICAL|WARNING|rror" "$T/run.log" | head -3; exit $r
