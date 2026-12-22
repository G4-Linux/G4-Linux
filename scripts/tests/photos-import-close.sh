#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Photos, closed in the middle of an import, asks first: what isn't copied yet is only on the card. (It ended at once, without a
# word, and the photo it was at could never be imported again: the half that was left stood in its way.) Its own screen, bus and
# folder; the disk is made slow, so that there's a middle.
#   scripts/tests/photos-import-close.sh       (in the VM; a minute)
set -u
S=$(cd "$(dirname "$0")/../.." && pwd); . "$S/scripts/tests/own-procs.sh"
T=$(mktemp -d "${TMPDIR:-/var/tmp}/photos-import-close.XXXXXX") || exit 1; X= B= A=; bad=0
trap 'group_stop $A $B $X; rm -rf "${T:?}"' EXIT
check() { if eval "$2"; then echo "PASS  $1"; else echo "FAIL  $1"; bad=1; fi; }
before() { local i; for i in $(seq "$1"); do eval "$2" && return 0; sleep .2; done; return 1; }
CARD=$T/EOS/DCIM/100PHOTO; mkdir -p "$T"/{run,home/Pictures} "$CARD"; chmod 700 "$T/run"
cp -r "$S/apps/photos" "$T/photos"; make -s -C "$T/photos" clean; nice make -s -j3 -C "$T/photos" > "$T/build.log" 2>&1 || { tail "$T/build.log"; exit 1; }
printf '#define _GNU_SOURCE\n#include <dlfcn.h>\n#include <unistd.h>\nint fsync(int fd) { usleep(500000); return ((int (*)(int))dlsym(RTLD_NEXT, "fsync"))(fd); }\n' > "$T/slow.c"
gcc -shared -fPIC -o "$T/slow.so" "$T/slow.c" -ldl || exit 1
python3 - "$CARD" <<'P'
import os, sys
from PIL import Image
for i in range(12):
    f = "%s/IMG_%04d.JPG" % (sys.argv[1], i); Image.effect_noise((640, 480), 20 + 5 * i).convert("RGB").save(f); os.utime(f, (1563000000 + i * 60,) * 2)
P
setsid Xvfb -displayfd 5 -screen 0 1024x768x24 -nolisten tcp 5> "$T/display" > /dev/null 2>&1 < /dev/null & X=$!
echo '<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-BUS Bus Configuration 1.0//EN" "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig><type>session</type><listen>unix:path='"$T"'/run/bus</listen><auth>EXTERNAL</auth><policy context="default"><allow own="*"/><allow send_destination="*"/><allow receive_sender="*"/></policy></busconfig>' > "$T/bus.conf"
setsid dbus-daemon --config-file="$T/bus.conf" --nofork > "$T/bus.log" 2>&1 < /dev/null & B=$!
before 100 '[ -s "$T/display" ] && [ -S "$T/run/bus" ]' || exit 1
export DISPLAY=:$(cat "$T/display") DBUS_SESSION_BUS_ADDRESS="unix:path=$T/run/bus" HOME="$T/home" XDG_RUNTIME_DIR="$T/run" TMPDIR="$T" \
	LANG=C.UTF-8 NO_AT_BRIDGE=1 G4_PHOTOS_TEST=1 G4_PHOTOS_CARDS="$T/EOS"
unset LC_ALL WAYLAND_DISPLAY XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME XDG_PICTURES_DIR
here() { find "$HOME/Pictures/Photos" -name "IMG_*.JPG" 2> /dev/null | wc -l; }
halves() { find "$HOME/Pictures/Photos" -name "*.part" 2> /dev/null | wc -l; }
wins() { xdotool search --onlyvisible --class . 2> /dev/null | wc -l; }
quit() { timeout 10 gdbus call --session --dest org.g4linux.Photos --object-path /org/g4linux/Photos --method org.gtk.Actions.Activate quit '[]' '{}' > /dev/null 2>&1; }
ended() { ! kill -0 "$A" 2> /dev/null; }
well() { ended && wait "$A"; }                  # (it has ended, and not by a crash)
answer() { xdotool windowfocus "$(xdotool search --onlyvisible --class . 2> /dev/null | tail -1)" 2> /dev/null; sleep .3; xdotool key "$1"; }
begin() {                                       # Photos open at the card, and its button to import everything pressed
	local i
	LD_PRELOAD="$T/slow.so" setsid "$T/photos/g4-photos" --import "$T/EOS" > "$T/log" 2>&1 < /dev/null & A=$!
	before 300 'grep -q "import button at [0-9,]* ('"$1"' new)" "$T/log"'
	for i in $(seq 10); do
		xdotool mousemove $(sed -n 's/.*import button at \([0-9]*\),\([0-9]*\).*/\1 \2/p' "$T/log" | tail -1) click 1
		before 15 '[ $(find "$HOME/Pictures/Photos" -type f 2> /dev/null | wc -l) -gt '$((12 - $1))' ]' && return
		xdotool mousemove 265 275 click 1; sleep .5      # (a photo chosen: it says once more where the button is, now that it's laid out)
	done
	echo "      (the import didn't begin)"; tail -3 "$T/log"
}
begin 12; before 100 '[ $(here) -ge 2 ]'; quit; before 15 'ended || [ $(wins) = 2 ]'
check "closed in the middle of an import, it asks ($(here) of 12 copied)" '! ended && [ $(wins) = 2 ]'
answer Escape; before 100 '[ $(here) = 12 ] || ended'
check "Cancel: it goes on to the end ($(here) of 12)" '[ $(here) = 12 ] && ! ended'
before 25 '[ $(wins) = 1 ]'; quit; before 50 ended; check "...and then closes without a question" well
group_stop $A; A=; rm -rf "$HOME/Pictures/Photos" "$HOME/.local" "$HOME/.cache"
begin 12; before 100 '[ $(here) -ge 2 ]'; quit; before 15 'ended || [ $(wins) = 2 ]'; answer alt+s; before 50 ended
n=$(here); check "Stop Importing: it stops, and closes ($n of 12 copied)" 'well && [ $n -ge 2 ] && [ $n -lt 12 ]'
check "...with nothing half copied" '[ $(halves) = 0 ]'
group_stop $A; A=; begin $((12 - n)); before 100 '[ $(here) = 12 ]'; before 25 '[ $(wins) = 1 ]'; sleep 1
check "the rest can be imported the next time ($(here) of 12)" '[ $(here) = 12 ] && [ $(halves) = 0 ] && [ $(wins) = 1 ]'
[ $bad = 0 ] && echo "photos-import-close: all passed" || echo "photos-import-close: FAILED"
exit $bad
