#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Pictures' saves: a PDF marked up and a photo cropped, saved over, with the disk "full" (a limit on a file's
# size), and what the camera wrote kept. On a screen of its own, with no bus. Needs Xvfb, python3-pil and mutool.
#   scripts/tests/pictures-safe.sh PATH-TO-g4-pictures       (its pdf.so beside it, or G4_PICTURES_PDF_MODULE)
set -u
APP="$(realpath "$1")"
. "$(dirname "$0")/own-procs.sh"
T="$(mktemp -d "${TMPDIR:-/var/tmp}/pictures-safe.XXXXXX")"
SCREEN=; trap 'group_stop $SCREEN; rm -rf "${T:?}"' EXIT
# (The PDF part it was built with: not the installed one's, nor none at all, which only shows as a message.)
export G4_PICTURES_PDF_MODULE="${G4_PICTURES_PDF_MODULE:-$(dirname "$APP")/pdf.so}" G4_PICTURES_TIMING=1
[ -f "$G4_PICTURES_PDF_MODULE" ] || { echo "FAIL  no $G4_PICTURES_PDF_MODULE: build Pictures with MuPDF"; exit 1; }
mkdir -m 700 "$T/run"
export HOME="$T" XDG_CACHE_HOME="$T/.cache" XDG_CONFIG_HOME="$T/.config" XDG_RUNTIME_DIR="$T/run" DBUS_SESSION_BUS_ADDRESS=disabled:
export G4_PICTURES_NO_UNIQUE=1 NO_AT_BRIDGE=1 ASAN_OPTIONS=detect_leaks=0
setsid Xvfb -displayfd 5 -screen 0 1024x768x24 -nolisten tcp 5> "$T/display" > /dev/null 2>&1 < /dev/null & SCREEN=$!
for i in $(seq 300); do [ -s "$T/display" ] && break; sleep .2; done
export DISPLAY=":$(cat "$T/display")"
printf '#!/bin/bash\ntrap "" XFSZ; ulimit -f $LIMIT; exec "$@"\n' > "$T/limit.sh"; chmod +x "$T/limit.sh"
good=0 bad=0
check() { if [ "$2" = "$3" ]; then echo "PASS  $1"; good=$((good + 1)); else echo "FAIL  $1: $2, not $3"; bad=$((bad + 1)); fi; }
python3 - "$T" <<'P'
import sys, zlib
from PIL import Image, ImageDraw
t = sys.argv[1]
im = Image.effect_noise((1200, 900), 60).convert("RGB"); ImageDraw.Draw(im).rectangle((0, 0, 200, 900), fill=(255, 0, 0))
small = Image.new("RGB", (160, 120), (255, 0, 0))
import io, struct
b = io.BytesIO(); small.save(b, "JPEG"); thumb = b.getvalue()
def tiff(e):       # the camera's block by hand: way up 1, its make, the date, and its little preview
    make = b"Test Camera\0"; date = b"2019:07:14 09:30:00\0"
    I = lambda n: struct.pack(e + "I", n); H = lambda n: struct.pack(e + "H", n)
    ifd0 = 8; n0 = 3; end0 = ifd0 + 2 + n0 * 12 + 4; mk = end0; dt = mk + len(make); ifd1 = dt + len(date)
    n1 = 2; th = ifd1 + 2 + n1 * 12 + 4
    ent = lambda tag, ty, c, v: H(tag) + H(ty) + I(c) + v
    r = (b"II" if e == "<" else b"MM") + H(42) + I(ifd0) + H(n0)
    r += ent(0x10f, 2, len(make), I(mk)) + ent(0x112, 3, 1, H(1) + H(0)) + ent(0x132, 2, len(date), I(dt)) + I(ifd1)
    r += make + date + H(n1) + ent(0x201, 4, 1, I(th)) + ent(0x202, 4, 1, I(len(thumb))) + I(0) + thumb
    return b"Exif\0\0" + r
im.save(t + "/little.jpg", quality=90, exif=tiff("<")); im.save(t + "/big.jpg", quality=90, exif=tiff(">"))
im.save(t + "/book.pdf", "PDF", save_all=True, append_images=[im.rotate(90, expand=True)] * 3)
P
info() { python3 - "$1" <<'P'
import sys
from PIL import Image
im = Image.open(sys.argv[1]); im.load(); e = im.getexif(); r = open(sys.argv[1], "rb").read()
print("%dx%d" % im.size, e.get(0x10f), e.get(0x132), "way", e.get(0x112), "pictures", r.count(b"\xff\xd8\xff"))
P
}
# Pictures run until it says it has saved, or couldn't, however busy the machine (5 minutes at most)
run() {
	local p i
	: > "$T/log"
	setsid "$@" > "$T/log" 2>&1 < /dev/null & p=$!
	for i in $(seq 1500); do
		[ -n "$(said)" ] && break
		kill -0 $p 2> /dev/null || break
		sleep .2
	done
	group_stop $p; wait $p 2> /dev/null
}
said() { grep -aoE '^g4-pictures: (not )?saved' "$T/log" | tail -1 | cut -d' ' -f2-; }
sum() { md5sum < "$1" | cut -c1-12; }
for f in little big; do
	G4_PICTURES_TEST="markup mk-crop=0.5:0:0.5:1 mk-rect=20:20:200:200 mk-done" run "$APP" "$T/$f.jpg"
	check "$f-endian photo cropped: camera and date kept, its preview gone" "$(info "$T/$f.jpg" | cut -d' ' -f2-)" "Test Camera 2019:07:14 09:30:00 way 1 pictures 1"
done
chmod 640 "$T/big.jpg"; was=$(sum "$T/big.jpg"); jwas=$was
LIMIT=8 G4_PICTURES_TEST="markup mk-rect=20:20:200:200 mk-done" run "$T/limit.sh" "$APP" "$T/big.jpg"
check "a photo that can't be written: it says so, and it's as it was" "$(said) $(sum "$T/big.jpg")" "not saved $was"
G4_PDF_TEST="markup,tool=rect,drag=1:100:100:300:300,save" run "$APP" "$T/book.pdf"
check "Pictures' PDF part is there" "$(grep -c 'PDF part loaded' "$T/log")" 1
check "a PDF saved: whole, marked, 4 pages" "$(mutool info "$T/book.pdf" 2>&1 | grep -c '^Pages: 4') $(grep -ac '/Annot' "$T/book.pdf" | sed 's/^[1-9].*/marked/')" "1 marked"
was=$(sum "$T/book.pdf"); size=$(stat -c %s "$T/book.pdf")
for l in 4 $((size / 1024)) $((size / 1024 + 1)); do
	LIMIT=$l G4_PDF_TEST="markup,tool=rect,drag=2:100:100:300:300,drag=3:100:100:200:300,save" run "$T/limit.sh" "$APP" "$T/book.pdf"
	check "a PDF that can't be written (at $l KB): it says so, and it's as it was" "$(said) $(sum "$T/book.pdf")" "not saved $was"
done
G4_PDF_TEST="markup,tool=rect,drag=2:100:100:300:300,drag=3:100:100:200:300,save" run "$APP" "$T/book.pdf"
check "...and the same marks without the limit are saved" "$([ "$(sum "$T/book.pdf")" != "$was" ] && mutool info "$T/book.pdf" | grep -c '^Pages: 4')" 1
G4_PICTURES_TEST="markup mk-rect=20:20:200:200 mk-done" run "$APP" "$T/big.jpg"
check "...the photo too, its permissions kept" "$([ "$(sum "$T/big.jpg")" != "$jwas" ] && stat -c %a "$T/big.jpg")" 640
check "nothing left behind" "$(ls -A "$T" | grep -c g4-saving)" 0
echo "pictures-safe: $good passed, $bad failed"
[ $bad = 0 ]
