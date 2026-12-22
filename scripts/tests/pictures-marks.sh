#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Pictures' markup, with a pointer and keys: what's drawn on a PDF or a photo is in the file after Save, however long the
# page takes to draw, and nothing drawn goes without a question. Its own screen, bus and folder; it waits for results.
#   scripts/tests/pictures-marks.sh PATH-TO-g4-pictures [pdf|photo]       (its pdf.so beside it)
# Needs Xvfb, xdotool, python3-pil and mutool. LAYERS=60: how slow the PDF's page is. G4_KEEP=1 keeps the folder.
set -u
APP=$(realpath "$1") PART=${2:-all}
REPO=$(cd "$(dirname "$0")/../.." && pwd)
T=$(mktemp -d "${TMPDIR:-/var/tmp}/pictures-marks.XXXXXX") H=$T/home D=$T/files
mkdir -p "$T/build" "$H" "$D"
. "$REPO/scripts/tests/app-screen.sh"
. "$REPO/scripts/tests/app-checks.sh"
trap 'stop_screen > /dev/null; [ -n "${G4_KEEP:-}" ] && echo "kept: $T" || rm -rf "${T:?}"' EXIT
export G4_PICTURES_PDF_MODULE=$(dirname "$APP")/pdf.so G4_PICTURES_TIMING=1 ASAN_OPTIONS=detect_leaks=0${ASAN_OPTIONS:+:$ASAN_OPTIONS}
[ -f "$G4_PICTURES_PDF_MODULE" ] || { echo "FAIL  no pdf.so beside $APP"; exit 1; }

python3 - "$D" "${LAYERS:-60}" <<'P'
import sys, zlib
from PIL import Image
d, layers = sys.argv[1], int(sys.argv[2])
# Three pages: the first is LAYERS sheets of see-through paint one on another, so it's slow to draw on any machine.
paint = "/G gs " + "".join("%.2f %.2f %.2f rg 0 0 595 842 re f\n" % (i % 7 / 7, i % 5 / 5, i % 3 / 3) for i in range(layers))
objs, kids = ["<</Type/Catalog/Pages 2 0 R>>", None, "<</Type/Font/Subtype/Type1/BaseFont/Helvetica>>",
              "<</Type/ExtGState/ca .05/BM/Luminosity>>"], []
for n in range(3):
    s = zlib.compress(((paint if not n else "") + "0 g BT /F 24 Tf 72 700 Td (Page %d) Tj ET" % (n + 1)).encode())
    objs.append(b"<</Length %d/Filter/FlateDecode>>stream\n" % len(s) + s + b"\nendstream")
    kids.append(len(objs) + 1)
    objs.append("<</Type/Page/Parent 2 0 R/MediaBox[0 0 595 842]/Contents %d 0 R/Resources<</Font<</F 3 0 R>>/ExtGState<</G 4 0 R>>>>>>" % len(objs))
objs[1] = "<</Type/Pages/Count 3/Kids[%s]>>" % " ".join("%d 0 R" % k for k in kids)
out, at = b"%PDF-1.5\n", []
for i, o in enumerate(objs):
    at.append(len(out)); out += b"%d 0 obj" % (i + 1) + (o if isinstance(o, bytes) else o.encode()) + b"endobj\n"
x = len(out)
out += b"xref\n0 %d\n0000000000 65535 f \n" % (len(objs) + 1) + b"".join(b"%010d 00000 n \n" % a for a in at)
out += b"trailer<</Size %d/Root 1 0 R>>\nstartxref\n%d\n%%%%EOF\n" % (len(objs) + 1, x)
open(d + "/slow.pdf", "wb").write(out)
grey = Image.effect_noise((3000, 2250), 40).convert("RGB")
e = Image.Exif(); e[0x10f] = "Test Camera"; e[0x132] = "2019:07:14 09:30:00"
grey.save(d + "/photo.jpg", quality=92, exif=e)
grey.resize((900, 1200)).save(d + "/scan.pdf", "PDF")
r = open(d + "/scan.pdf", "rb").read()
open(d + "/broken.pdf", "wb").write(r[:r.rindex(b"xref\n0")])      # (its table lost: MuPDF makes a new one as it opens)
P
mutool clean -E aes-128 -O boss "$D/scan.pdf" "$D/locked.pdf"
printf '#!/bin/bash\ntrap "" XFSZ; ulimit -S -f 4; exec "$@"\n' > "$T/limit.sh"; chmod +x "$T/limit.sh"      # a disk with 4 KB left

# ---- What there is to see
windows() { xdotool search --onlyvisible --pid "$(saved_procs app | tail -1)" 2> /dev/null | wc -l; }
gone() { [ -z "$(saved_procs app)" ]; }
asks() { [ "$(windows)" -gt "${1:-1}" ]; }             # a question or a message is up, over so many windows
titled() { xdotool search --onlyvisible --name "$1" > /dev/null 2>&1; }
marks() { mutool show "$1" pages/1/Annots 2> /dev/null | grep -o '[0-9]* 0 R' | wc -l; }
# How much red there is on the PDF's first page as another program draws it; 0 if that finds anything wrong with the file
ink() {
	[ -z "$(mutool draw -q -r 72 -F ppm -o "$T/ink.ppm" "$1" 1 2>&1 | grep -v "ICC support")" ] || { echo 0; return; }
	python3 -c "
import sys
from PIL import Image
print(sum(1 for p in Image.open(sys.argv[1]).convert('RGB').getdata() if p[0] > 170 and p[1] < 110 and p[2] < 110))" "$T/ink.ppm"
}
red() { python3 - "$1" <<'P'
import sys
from PIL import Image
im = Image.open(sys.argv[1]); im.load()
print("marked" if sum(1 for p in im.convert("RGB").resize((400, 300)).getdata() if p[0] > 170 and p[1] < 110 and p[2] < 110) > 40 else "plain")
P
}
about() { python3 -c "import sys; from PIL import Image; im = Image.open(sys.argv[1]); im.load(); e = im.getexif(); print('%dx%d' % im.size, e.get(0x10f), e.get(0x132))" "$1"; }
sum() { md5sum < "$1"; }
drawing() {                                             # the PDF's thread is at work
	local t
	for t in /proc/"$(saved_procs app | tail -1)"/task/*; do
		[ "$(cat "$t/comm" 2> /dev/null)" = pdf ] && [ "$(sed 's/.*) //' "$t/stat" 2> /dev/null | cut -c1)" = R ] && return 0
	done
	return 1
}
shot() { "$T/build/vmshot" "$T/shots/$1.png" > /dev/null; }
blue() {                                                # the button there is the blue one (Markup's Done)
	"$T/build/vmshot" "$T/dot.png" "$1" "$2" 4 4 > /dev/null
	python3 -c "import sys; from PIL import Image; r, g, b = Image.open('$T/dot.png').convert('RGB').getpixel((1, 1)); sys.exit(not (r < 90 and b > 190))"
}

# ---- What a person does
keys() { xdotool key --clearmodifiers "$@"; }
drag() {
	local k
	xdotool mousemove "$1" "$2" mousedown 1
	for k in 1 2 3 4 5 6; do xdotool mousemove $(($1 + ($3 - $1) * k / 6)) $(($2 + ($4 - $2) * k / 6)); done
	xdotool mouseup 1
}
begin() {                                               # [VAR=VALUE...] FILE...
	stop_saved app; cat "$T/app.log" >> "$T/all.log" 2> /dev/null; rm -rf "${H:?}/.local/state/g4linux"
	setsid env "$@" > "$T/app.log" 2>&1 < /dev/null &
	save_proc app $!
}
pdf() {                                                 # NAME [TOOL [FROM]]: a PDF open, its page shown, a tool chosen
	F=$D/$1.pdf; cp "$D/${3:-slow}.pdf" "$F"
	begin G4_PDF_TEST="markup,tool=${2:-rect}" "$APP" "$F"
	until_true 'grep -q "first page shown" "$T/app.log"'; until_true 'grep -q "pdf test: tool=" "$T/app.log"'; settled
}
busy() { keys ctrl+plus; until_true drawing 20; }       # the page being drawn afresh, larger
photo() {                                               # NAME [MORE STEPS]: a photo open, a box drawn on it
	F=$D/$1.jpg; cp "$D/photo.jpg" "$F"
	begin G4_PICTURES_TEST="markup mk-rect=300:300:2400:1800 ${2:-}" "$APP" "$F"
	until_true 'grep -q "test: mk-rect" "$T/app.log"'; [ -n "${2:-}" ] || settled
}

build_screen; gtk_look "${DARK:-no}"; start_screen

if [ "$PART" != photo ]; then
echo "== The window goes on laying itself out"          # (its scroll bars once went unheard after its first layout, and at times all of it)
slider() {                                              # how far down the scroll bar's knob begins
	"$T/build/vmshot" "$T/bar.png" 936 108 2 620 > /dev/null
	python3 -c "from PIL import Image; m = Image.open('$T/bar.png').convert('L'); print(next((y for y in range(m.height) if m.getpixel((0, y)) < 225), -1))"
}
F=$D/first.pdf; cp "$D/scan.pdf" "$F"; begin "$APP" "$F"; until_true 'grep -q "first page shown" "$T/app.log"'; settled
was=$(slider); xdotool mousemove 500 400 click --repeat 12 --delay 40 5; settled; shot scrolled
check "scrolled down: the scroll bar goes along" '[ "$was" -ge 0 ] && [ "$(slider)" -gt $((was + 20)) ]'
xdotool mousemove 110 88 click 1; settled; xdotool mousemove 716 88 click 1
check "the sidebar hidden, then Markup: its bar comes" 'blue 880 118'; shot first

echo "== A PDF whose page is slow to draw"
pdf one; busy; drag 420 330 600 450; keys ctrl+s
check "a box drawn, and saved at once: it's in the file" '[ "$(marks "$F")" = 1 ]'
check "...and the title has no dot any more" 'titled "^one.pdf"'
i=$(ink "$F"); busy; drag 440 480 560 560; keys ctrl+s
check "a second one, saved from the same window" '[ "$(marks "$F")" = 2 ]'
now "...and both can be seen" '[ "$i" -gt 20 ] && [ "$(ink "$F")" -gt "$i" ]'
busy; drag 440 580 560 640; keys ctrl+z ctrl+s; until_true 'titled "^one.pdf"'
now "one drawn, undone at once and saved: not in the file" '[ "$(marks "$F")" = 2 ]'
busy; drag 440 580 560 640; keys ctrl+w; until_true 'asks || gone'; shot asks
now "one drawn, then Close: it asks" asks
keys Escape; until_true '! asks'; now "...Cancel: the window's still there, the change too" 'titled "^• one.pdf"'
keys ctrl+w; until_true asks; keys alt+d
check "...Don't Save: closed" gone
now "...and the file is as it was" '[ "$(marks "$F")" = 2 ]'

pdf two; busy; drag 420 330 600 450; keys ctrl+w; until_true 'asks || gone'; keys Return
check "drawn on, Close, Save: closed by itself" gone
now "...with the box in the file" '[ "$(marks "$F")" = 1 ]'
pdf three; busy; drag 420 330 600 450; keys ctrl+s ctrl+w; until_true 'asks || gone'
check "Save, then Close at once: closed without a question" gone     # (its window goes a moment before it does)
now "...with the box in the file" '[ "$(marks "$F")" = 1 ]'
pdf four; busy; drag 420 330 600 450; keys ctrl+q; until_true 'asks || gone'
now "Quit asks too" asks; keys Return; check "...and saves" 'gone && [ "$(marks "$F")" = 1 ]'

pdf five; busy; drag 420 330 600 450; xdotool mousemove 835 127 click 1
check "Duplicate: the box is in the copy" '[ "$(marks "$D/five copy.pdf")" = 1 ]'
now "...not in the file" '[ "$(marks "$F")" = 0 ]'
until_true 'titled "^five copy.pdf .page"'; xdotool search --onlyvisible --name '^• five.pdf' windowactivate --sync; settled
drag 440 480 560 560; keys ctrl+s
check "...and saved after that, with another: both are" '[ "$(marks "$F")" = 2 ] && [ "$(ink "$F")" -gt "$(ink "$D/five copy.pdf")" ]'

pdf six; "$APP" "$F" > "$T/again.log" 2>&1 < /dev/null; settled
now "opened again: the same window" '[ "$(windows)" = 1 ]'
drag 420 330 600 450; until_true 'titled "^• six.pdf"'; cp "$D/scan.pdf" "$D/new.pdf" && mv "$D/new.pdf" "$F"; was=$(sum "$F"); keys ctrl+s
check "changed by another program meanwhile: it says so" asks; shot changed
now "...and leaves the file alone" '[ "$(sum "$F")" = "$was" ]'
keys Return; until_true '! asks'; xdotool mousemove 835 127 click 1
check "...Duplicate keeps the box" '[ "$(marks "$D/six copy.pdf")" = 1 ]'

F=$D/seven.pdf; cp "$D/slow.pdf" "$F"; was=$(sum "$F")
begin G4_PDF_TEST=markup,tool=rect "$T/limit.sh" "$APP" "$F"
until_true 'grep -q "first page shown" "$T/app.log"'; until_true 'grep -q "pdf test: tool=" "$T/app.log"'; settled
drag 420 330 600 450; keys ctrl+s
check "no room on the disk: it says so" asks; shot full
now "...the file is as it was" '[ "$(sum "$F")" = "$was" ]'
keys Return; until_true '! asks'; now "...and the change isn't taken for saved" 'titled "^• seven.pdf"'
prlimit --fsize=unlimited --pid "$(saved_procs app | tail -1)"; keys ctrl+s
check "...room made, and Save again: it's in the file" '[ "$(marks "$F")" = 1 ]'

F=$D/side.pdf; cp "$D/scan.pdf" "$F"; begin "$APP" "$F"; until_true 'grep -q "first page shown" "$T/app.log"'; settled
keys ctrl+plus; settled; xdotool mousemove 110 88 click 1; settled; xdotool mousemove 716 88 click 1
check "zoomed in, the sidebar hidden, then Markup: its bar comes" 'blue 880 118'; shot bar

pdf menus; drag 420 330 600 450; until_true 'titled "^• menus.pdf"'; settled
xdotool mousemove 764 88 click 1; settled; keys Down Down Down Return
check "Save, chosen from the window's own menu" '[ "$(marks "$F")" = 1 ]'
settled; xdotool mousemove 268 125 click 1; settled; keys Down Down Return; settled
xdotool mousemove 425 125 click 1; settled; shot widths; keys Down Down Down Down Return; settled
xdotool mousemove 468 125 click 1; settled; shot colours; keys Down Right Right Return; settled
drag 440 480 560 560; keys ctrl+s; until_true '[ "$(marks "$F")" = 2 ]'
now "an oval, chosen from the shapes' menu" 'mutool show -g "$F" grep | grep -q "/Subtype */Circle"'
mutool show -g "$F" grep | grep -E "/Subtype */(Circle|Square)" | cut -c1-300

F=$D/paper.pdf; cp "$D/slow.pdf" "$F"
begin G4_PDF_TEST="markup,tool=rect,drag=1:100:100:300:300,print=$T/print.pdf" "$APP" "$F"
until_true 'mutool info "$T/print.pdf" 2> /dev/null | grep -q "^Pages: 3"' 300
now "drawn, and printed before the page is drawn again: it's on the paper" '[ "$(ink "$T/print.pdf")" -gt 20 ]'
now "...(where there's no red without it)" '[ "$(ink "$F")" = 0 ]'

pdf eight highlight scan; drag 420 330 640 330; keys ctrl+s
check "the highlighter on a scanned page, which has no text" '[ "$(marks "$F")" = 1 ]'
cp "$T/print.pdf" "$D/printed.pdf"                       # (another make: cairo's, with its objects packed together)
for kind in broken locked printed; do
	pdf "$kind one" rect $kind; drag 420 330 600 450; keys ctrl+s
	check "a $kind PDF: saved" '[ "$(marks "$F")" = 1 ]'
	i=$(ink "$F"); drag 440 480 560 560; keys ctrl+s; check "...and again" '[ "$(marks "$F")" = 2 ] && [ "$i" -gt 20 ] && [ "$(ink "$F")" -gt "$i" ]'
done
fi

if [ "$PART" != pdf ]; then
echo "== A photo"
photo one; keys ctrl+s
check "a box drawn, and Save: it's in the photo" '[ "$(red "$F")" = marked ]'
photo two; was=$(sum "$F"); keys ctrl+w; until_true 'asks || gone'; shot photo-asks
now "Close asks" asks; keys Escape; until_true '! asks'; now "...Cancel: still there" '! gone'
keys ctrl+w; until_true asks; keys alt+d
check "...Don't Save: closed" gone
now "...the photo as it was" '[ "$(sum "$F")" = "$was" ]'
photo three; keys ctrl+w; until_true 'asks || gone'; keys Return
check "Close, Save: closed by itself, with the box in the photo" 'gone && [ "$(red "$F")" = marked ]'
photo four mk-done; until_true 'grep -q "test: mk-done" "$T/app.log"'; keys ctrl+w; until_true 'asks || gone'
now "Done, then Close at once: closed without a question" gone
now "...with the box in the photo" '[ "$(red "$F")" = marked ]'
photo five; keys ctrl+shift+a; until_true asks 20; now "Markup turned off: it asks" asks
keys Return; check "...and saves; the window stays" '[ "$(red "$F")" = marked ] && ! gone'
photo six; xdotool mousemove 136 322 click 1; until_true asks 20; now "another picture chosen in the sidebar: it asks" asks
keys Return; check "...saves, and shows the other" '[ "$(red "$F")" = marked ] && ! titled "^six.jpg"'
photo seven; keys ctrl+q; until_true 'asks || gone'
now "Quit asks" asks; keys alt+d; check "...Don't Save: gone" gone
photo eight; chmod 444 "$F"; was=$(sum "$F"); keys ctrl+w; until_true 'asks || gone'; keys Return; until_true 'grep -q "not saved" "$T/app.log"'; settled
shot photo-refused
now "a photo that can't be changed: it says so, and stays" 'asks && [ "$(sum "$F")" = "$was" ]'
keys Return; until_true '! asks'; chmod 644 "$F"; keys ctrl+s
check "...the box still there to be saved, once it can" '[ "$(red "$F")" = marked ]'

# Save Rotated Copy, in the file chooser: the name it suggests, then the photo's own, and Replace
turn_and_save() {                                       # NAME AS [LIMIT]
	F=$D/$1; [ -f "$F" ] || { cp "$D/photo.jpg" "$F"; was=$(sum "$F"); begin ${3:-} "$APP" "$F"; until_true 'titled "^$1"'; settled; keys ctrl+r; }
	keys ctrl+s; until_true 'titled "^Save Rotated Copy"'; settled
	[ -z "$2" ] || { keys ctrl+a; xdotool type "$2"; }
	keys Return; [ -z "$2" ] || { until_true 'asks 2'; settled; keys Return; }
	until_true '! titled "^Save Rotated Copy"'
}
turned="2250x3000 Test Camera 2019:07:14 09:30:00"
turn_and_save turned.jpg ""
check "Rotate Right, Save Rotated Copy: turned, its camera and date kept" '[ "$(about "$D/turned rotated.jpg" 2> /dev/null)" = "$turned" ]'
now "...the photo as it was" '[ "$(sum "$F")" = "$was" ]'
turn_and_save turned.jpg turned.jpg
check "...over the photo itself: the same" '[ "$(about "$F")" = "$turned" ]'; settled; shot turned
keys ctrl+s; settled; now "...and shown as it is now, with nothing left to save" '! asks'
turn_and_save full.jpg full.jpg "$T/limit.sh"
check "...and with no room on the disk: it says so" asks; shot photo-full
now "...the photo as it was" '[ "$(sum "$F")" = "$was" ]'
fi

stop_saved app; cat "$T/app.log" >> "$T/all.log"
now "nothing left behind" '[ "$(ls -A "$D" | grep -c g4-saving)" = 0 ]'
now "no critical warning, no sanitizer report" '! grep -E "CRITICAL|AddressSanitizer|runtime error" "$T/all.log"'
echo "pictures-marks: $pass passed, $fail failed"
[ $fail = 0 ]
