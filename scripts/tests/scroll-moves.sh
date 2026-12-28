#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Files' icons, Photos' grid and a PDF's pages move what's on the screen when they're scrolled, and draw only what comes into view: after every
# kind of scrolling, choosing, and previews that arrive meanwhile, the screen is, to the pixel, what drawing all of it again gives.
#   scripts/tests/scroll-moves.sh        in the forge VM (gcc, GTK 3, Xvfb, xdotool, ImageMagick, python3 with PIL); needs no root
# It says more with our own GTK, whose windows are moved by a copy (G4_GTK=its lib folder; ~/work/gtk3-g4 is found by itself).
set -u
here=$(cd "$(dirname "$0")" && pwd); S=$(cd "$here/../.." && pwd)
W=$(mktemp -d "${TMPDIR:-/var/tmp}/scroll-moves.XXXXXX"); mkdir -p "$W/run" "$W/home/Pictures" "$W/home/Many" "$W/home/share"; chmod 700 "$W/run"
XV= P=; trap 'for p in $P $XV; do kill "$p" 2>/dev/null; done; rm -rf "${W:?}"' EXIT
G=${G4_GTK:-$(ls -d /home/*/work/gtk3-g4/inst3/lib/x86_64-linux-gnu 2>/dev/null | head -1)}; echo "GTK: ${G:-no build of our own here; this one draws all again by itself}"
export LANG=C.UTF-8 LC_ALL=C.UTF-8 DBUS_SESSION_BUS_ADDRESS=disabled: XDG_RUNTIME_DIR=$W/run NO_AT_BRIDGE=1 GSETTINGS_BACKEND=memory GDK_BACKEND=x11
export HOME=$W/home XDG_DATA_HOME=$W/home/share XDG_CONFIG_HOME=$W/home/config XDG_CACHE_HOME=$W/home/cache G4_FILES_NO_UNIQUE=1 G4_NO_LINGER=1 GTK_OVERLAY_SCROLLING=0
cp -R "$S/apps/pictures" "$W/pictures"; make -s -B -j4 -C "$W/pictures" CFLAGS="-O1 -g ${CFLAGS_EXTRA:-}" LDFLAGS="${CFLAGS_EXTRA:-}" ${MUPDF_CFLAGS:+MUPDF_CFLAGS="$MUPDF_CFLAGS"} ${MUPDF_LIBS:+MUPDF_LIBS="$MUPDF_LIBS"} all > "$W/pictures.make" 2>&1 &
for a in files photos; do cp -R "$S/apps/$a" "$W/$a"; make -s -B -j4 -C "$W/$a" CFLAGS="-O1 -g ${CFLAGS_EXTRA:-}" LDFLAGS="${CFLAGS_EXTRA:-}" g4-$a > "$W/$a.make" 2>&1 & done; wait
for a in files photos pictures; do [ -x "$W/$a/g4-$a" ] || { tail -20 "$W/$a.make"; exit 1; }; done
python3 -I - "$W/home" <<'P'
import sys, colorsys; from PIL import Image, ImageDraw
h = sys.argv[1]
for i in range(150):
    im = Image.new("RGB", (240 + i % 5 * 40, 180 + i % 3 * 60), tuple(int(c * 255) for c in colorsys.hsv_to_rgb(i * .13 % 1, .6, .9))); d = ImageDraw.Draw(im)
    d.line((0, 0) + im.size, fill=(0, 0, 0), width=5); d.text((20, 90), "%03d" % i, fill=(0, 0, 0)); im.save("%s/Pictures/p%03d.jpg" % (h, i)); im.save("%s/Many/picture with quite a long name %03d.png" % (h, i))
    open("%s/Many/text %03d.txt" % (h, i), "w").write("x")
ims = [Image.open("%s/Pictures/p%03d.jpg" % (h, i)).resize((600, 800)) for i in range(9)]; ims[0].save(h + "/pages.pdf", "PDF", save_all=True, append_images=ims[1:])
P
cat > "$W/cover.c" <<'C'
#include <X11/Xlib.h>
#include <unistd.h>
int main(void)      /* a window over everything, and away again: all that's under it is drawn anew */
{
	Display *d = XOpenDisplay(0); XSetWindowAttributes a = {.override_redirect = 1, .background_pixel = 0x808080};
	Window w = XCreateWindow(d, DefaultRootWindow(d), 0, 0, 4000, 4000, 0, CopyFromParent, InputOutput, CopyFromParent, CWOverrideRedirect | CWBackPixel, &a);
	XMapRaised(d, w); XSync(d, 0); usleep(200000); XDestroyWindow(d, w); XSync(d, 0); return 0;
}
C
gcc -o "$W/cover" "$W/cover.c" -lX11 || exit 1
exec 8> "$W/display"; Xvfb -displayfd 8 -screen 0 1100x800x24 -nolisten tcp > "$W/xvfb.log" 2>&1 < /dev/null & XV=$!
for i in $(seq 100); do [ -s "$W/display" ] && break; sleep .1; done; DISPLAY=:$(cat "$W/display"); export DISPLAY
bad=0 good=0
same() { # NAME: the screen now, and drawn anew
	sleep .5; import -window root "$W/a.png"; "$W/cover"; sleep .7; import -window root "$W/b.png"
	if n=$(compare -metric AE "$W/a.png" "$W/b.png" null: 2>&1) && [ "${n%% *}" = 0 ]; then good=$((good + 1)); echo "ok    $1"
	else bad=$((bad + 1)); echo "FAIL  $1: $n pixels differ"; [ -z "${KEEP_SHOTS:-}" ] || { mkdir -p "$KEEP_SHOTS"; cp "$W/a.png" "$KEEP_SHOTS/$bad-a.png"; cp "$W/b.png" "$KEEP_SHOTS/$bad-b.png"; }; fi
}
moved() { import -window root "$W/m.png"; compare -metric AE "$W/m0.png" "$W/m.png" null: 2>&1 | grep -qv '^0' && good=$((good + 1)) || { bad=$((bad + 1)); echo "FAIL  $1: nothing moved"; }; }
wheel() { for b in "$@"; do xdotool click "$b"; sleep .04; done; }
go() { # PROGRAM ARGS...
	LD_LIBRARY_PATH=$G "$@" > "$W/log" 2>&1 < /dev/null & p=$!; P="$P $p"; w=
	for i in $(seq 150); do w=$(xdotool search --all --onlyvisible --pid $p --name . 2>/dev/null | tail -1); [ -n "$w" ] && break; sleep .1; done
	xdotool windowsize --sync "$w" 900 640 windowmove "$w" 40 40 windowfocus "$w"; sleep "${SETTLE:-3}"
}
go "$W/files/g4-files" "$W/home/Many"; xdotool mousemove 560 400; import -window root "$W/m0.png"
wheel 5 5 5; moved "Files"; same "Files: three notches down, while the previews come"
wheel 5 5 5 5 5 5 5 5 4 4 4 5 4; same "Files: down and up"
sleep 1; xdotool key --delay 40 Down Down Down Right Right; same "Files: chosen with the keys, brought into view"
xdotool key --delay 40 shift+Down shift+Down shift+Down; wheel 5 4 5 5; same "Files: several chosen, and scrolled"
xdotool key Next; sleep .1; xdotool key Next; same "Files: a page down, twice"; xdotool key End; same "Files: to the end"; wheel 4 4 4; same "Files: up from the end"
xdotool mousemove 300 200 mousedown 1 mousemove 420 330 mousemove 700 420; sleep .1; wheel 5; xdotool mousemove 705 400; sleep .2; xdotool mouseup 1; wheel 4 5 5; same "Files: chosen by a rectangle, scrolled meanwhile"
kill $p; wait $p 2>/dev/null; grep -aE "CRITICAL|Sanitizer|WARNING" "$W/log" | sort | uniq -c | head -4
LD_LIBRARY_PATH=$G "$W/photos/g4-photos" --index > /dev/null 2>&1
SETTLE=5 go "$W/photos/g4-photos"; xdotool mousemove 600 400; import -window root "$W/m0.png"
wheel 4 4 4; moved "Photos"; same "Photos: three notches up, while the tiles come"
wheel 4 4 4 4 4 4 5 5 4 5 4 4 4; same "Photos: up and down"; sleep 1; same "Photos: a moment later"
xdotool key --delay 40 Home; same "Photos: to the top, where its title is"; wheel 5 5; same "Photos: the title half out of view"
xdotool mousemove 500 300 click 1; sleep .3; xdotool key --delay 40 Down Down Right; wheel 5 4 5; same "Photos: one chosen, and scrolled"
kill $p; wait $p 2>/dev/null; grep -aE "CRITICAL|Sanitizer|WARNING" "$W/log" | sort | uniq -c | head -4
export G4_PICTURES_PDF_MODULE=$W/pictures/pdf.so
go "$W/pictures/g4-pictures" "$W/home/pages.pdf"; xdotool mousemove 600 400; import -window root "$W/m0.png"
wheel 5 5; moved "PDF"; same "PDF: two notches down"; wheel 5 5 5 5 5 5 5 5 5 5 5 4 4 5 5 5; same "PDF: over the end of a page, up and down"
xdotool key --delay 40 ctrl+plus; sleep .5; wheel 5 5 4 5 5 5; same "PDF: larger, and scrolled"; xdotool mousedown 1 mousemove 700 480 mouseup 1; wheel 5 4 4; same "PDF: after a drag across it"
xdotool key --delay 40 End; same "PDF: at the end"; wheel 4 4 4 4; same "PDF: up from the end"
kill $p; wait $p 2>/dev/null; grep -aE "CRITICAL|Sanitizer|WARNING" "$W/log" | sort | uniq -c | head -4
echo "$good right, $bad wrong"; [ $bad = 0 ]
