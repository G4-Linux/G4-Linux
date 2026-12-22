#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A photo taken with Camera shows in Photos by itself (Camera puts it in Photos' folder for the month), and so does what Scan makes
# (it's put in Pictures). If Photos is open meanwhile, it's there as soon as Photos is in front again (Photos looked at most once a
# minute, so one just taken wasn't); and one that comes while photos are being imported is there when that ends. Its own screen,
# bus and folder.
#   scripts/tests/photos-camera.sh       (in the VM; a minute)
set -u
S=$(cd "$(dirname "$0")/../.." && pwd); . "$S/scripts/tests/own-procs.sh"
T=$(mktemp -d "${TMPDIR:-/var/tmp}/photos-camera.XXXXXX") || exit 1; X= B= A=; bad=0
trap 'group_stop $A $B $X; rm -rf "${T:?}"' EXIT
check() { if eval "$2"; then echo "PASS  $1"; else echo "FAIL  $1"; bad=1; fi; }
before() { local i; for i in $(seq "$1"); do eval "$2" && return 0; sleep .2; done; return 1; }
CARD=$T/EOS/DCIM/100PHOTO; mkdir -p "$T"/{run,home/Pictures/2019} "$T/home/Pictures/Photos/$(date +%Y/%m)" "$CARD"; chmod 700 "$T/run"
cp -r "$S/apps/photos" "$T/photos"; make -s -C "$T/photos" clean; nice make -s -j3 -C "$T/photos" > "$T/build.log" 2>&1 || { tail "$T/build.log"; exit 1; }
printf '#define _GNU_SOURCE\n#include <dlfcn.h>\n#include <unistd.h>\nint fsync(int fd) { usleep(500000); return ((int (*)(int))dlsym(RTLD_NEXT, "fsync"))(fd); }\n' > "$T/slow.c"
gcc -shared -fPIC -o "$T/slow.so" "$T/slow.c" -ldl || exit 1
cat > "$T/pic.py" <<'P'
import os, sys, time                              # DAY FILE...: a picture in each FILE, by another name first, as Camera saves one
from PIL import Image
for i, f in enumerate(sys.argv[2:]):
    d, n = os.path.split(f); os.makedirs(d, exist_ok=True); t = d + "/.g4-saving-1-" + n
    Image.effect_noise((640, 480), 20 + 5 * i).convert("RGB").save(t, "JPEG"); w = (int(sys.argv[1]) or time.time()) + i * 60; os.utime(t, (w, w)); os.rename(t, f)
P
python3 "$T/pic.py" 1563000000 "$T/home/Pictures/2019/"{a,b,c}.jpg "$CARD"/IMG_00{01,02,03,04,05,06,07,08,09,10,11,12}.JPG
setsid Xvfb -displayfd 5 -screen 0 1024x768x24 -nolisten tcp 5> "$T/display" > /dev/null 2>&1 < /dev/null & X=$!
echo '<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-BUS Bus Configuration 1.0//EN" "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig><type>session</type><listen>unix:path='"$T"'/run/bus</listen><auth>EXTERNAL</auth><policy context="default"><allow own="*"/><allow send_destination="*"/><allow receive_sender="*"/></policy></busconfig>' > "$T/bus.conf"
setsid dbus-daemon --config-file="$T/bus.conf" --nofork > "$T/bus.log" 2>&1 < /dev/null & B=$!
before 100 '[ -s "$T/display" ] && [ -S "$T/run/bus" ]' || exit 1
export DISPLAY=:$(cat "$T/display") DBUS_SESSION_BUS_ADDRESS="unix:path=$T/run/bus" HOME="$T/home" XDG_RUNTIME_DIR="$T/run" TMPDIR="$T" \
	LANG=C.UTF-8 NO_AT_BRIDGE=1 G4_PHOTOS_TEST=1 G4_PHOTOS_CARDS="$T/EOS"
unset LC_ALL WAYLAND_DISPLAY XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME XDG_PICTURES_DIR
rows() { python3 -c 'import sqlite3, sys; print(sqlite3.connect("file:" + sys.argv[1] + "?mode=ro", uri=True).execute("SELECT count(*) FROM photos WHERE deleted = 0 AND path LIKE ?", (sys.argv[2],)).fetchone()[0])' \
	"$HOME/.local/share/g4linux/photos/library.db" "$1" 2> /dev/null || echo none; }
window() { xdotool search --onlyvisible --class . 2> /dev/null | tail -1; }
takes() { python3 "$T/pic.py" 0 "$HOME/Pictures/Photos/$(date +%Y/%m)/Photo $(date +%Y-%m-%d) at $1.jpg"; }

LD_PRELOAD="$T/slow.so" setsid "$T/photos/g4-photos" > "$T/log" 2>&1 < /dev/null & A=$!
before 300 '[ "$(rows %)" = 3 ]'; before 100 '[ -n "$(window)" ]'; W=$(window)
away() { xdotool windowfocus "$(xwininfo -root | sed -n 's/.*Window id: \(0x[0-9a-f]*\).*/\1/p')"; sleep 1.5; }       # (another window in front)
back() { sleep .5; xdotool windowfocus "$W"; before 40 '[ "$(rows "'"$1"'")" = 1 ]'; }
xdotool mousemove 1020 760 windowfocus "$W"; sleep 1
away; takes 15.05.09; back "%at 15.05.09.jpg"
check "Photos in front again: the photo just taken is there" '[ "$(rows "%at 15.05.09.jpg")" = 1 ]'
away; python3 "$T/pic.py" 0 "$HOME/Pictures/Scan.jpg"; back "%/Pictures/Scan.jpg"
check "...and again: a picture just scanned" '[ "$(rows "%/Pictures/Scan.jpg")" = 1 ]'
timeout 10 gdbus call --session --dest org.g4linux.Photos --object-path /org/g4linux/Photos --method org.gtk.Actions.Activate quit '[]' '{}' > /dev/null 2>&1
before 75 '! kill -0 "$A" 2> /dev/null'; group_stop $A; A=; sleep 1

LD_PRELOAD="$T/slow.so" setsid "$T/photos/g4-photos" --import "$T/EOS" > "$T/log" 2>&1 < /dev/null & A=$!
before 300 'grep -q "import button at [0-9,]* (12 new)" "$T/log"'
for i in $(seq 10); do
	xdotool mousemove $(sed -n 's/.*import button at \([0-9]*\),\([0-9]*\).*/\1 \2/p' "$T/log" | tail -1) click 1
	before 15 '[ "$(rows "%/IMG_%")" -ge 1 ] 2> /dev/null' && break
	xdotool mousemove 265 275 click 1; sleep .5      # (a photo chosen: it says once more where the button is, now that it's laid out)
done
n=$(rows "%/IMG_%"); takes 15.07.30; before 150 '[ "$(rows %)" = 18 ]'
check "one taken during an import ($n of 12 in by then), and all of the card's too" '[ "$(rows "%at 15.07.30.jpg")" = 1 ] && [ "$(rows "%/IMG_%")" = 12 ] && [ "$(rows %)" = 18 ]'
[ $bad = 0 ] && echo "photos-camera: all passed" || echo "photos-camera: FAILED"
exit $bad
