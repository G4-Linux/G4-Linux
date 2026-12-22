#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# What Camera films goes to the Videos folder. If Videos is open meanwhile, it's there as soon as Videos is in front again (Videos
# looked at most once in 20 seconds, so a short one just filmed wasn't). Its own screen and folder, and no bus.
#   scripts/tests/videos-camera.sh       (in the VM; a minute)
set -u
S=$(cd "$(dirname "$0")/../.." && pwd); . "$S/scripts/tests/own-procs.sh"
T=$(mktemp -d "${TMPDIR:-/var/tmp}/videos-camera.XXXXXX") || exit 1; X= A=; bad=0
trap 'group_stop $A $X; rm -rf "${T:?}"' EXIT
check() { if eval "$2"; then echo "PASS  $1"; else echo "FAIL  $1"; bad=1; fi; }
before() { local i; for i in $(seq "$1"); do eval "$2" && return 0; sleep .2; done; return 1; }
mkdir -p "$T"/{run,home/Videos}; chmod 700 "$T/run"; V=$T/home/Videos
cp -r "$S/apps/videos" "$T/videos"; make -s -C "$T/videos" clean; nice make -s -j3 -C "$T/videos" > "$T/build.log" 2>&1 || { tail "$T/build.log"; exit 1; }
film() { ffmpeg -v error -f lavfi -i "$2=duration=3:size=320x240:rate=10" -c:v mpeg4 "$V/.g4-saving-1-$1" < /dev/null && mv "$V/.g4-saving-1-$1" "$V/$1"; }   # (as Camera saves one)
film old.mov testsrc || exit 1
setsid Xvfb -displayfd 5 -screen 0 1024x768x24 -nolisten tcp 5> "$T/display" > /dev/null 2>&1 < /dev/null & X=$!
before 100 '[ -s "$T/display" ]' || exit 1
export DISPLAY=:$(cat "$T/display") DBUS_SESSION_BUS_ADDRESS=disabled: HOME="$T/home" XDG_RUNTIME_DIR="$T/run" TMPDIR="$T" LANG=C.UTF-8 NO_AT_BRIDGE=1
unset LC_ALL WAYLAND_DISPLAY XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME XDG_VIDEOS_DIR
shown() { find "$HOME/.cache/thumbnails" -name "*.png" -printf "%f\n" 2> /dev/null | sort -u | wc -l; }      # (its card shows, so its thumbnail is made)
window() { xdotool search --onlyvisible --class . 2> /dev/null | tail -1; }
setsid "$T/videos/g4-videos" > "$T/log" 2>&1 < /dev/null & A=$!
before 150 '[ -n "$(window)" ]'; W=$(window); before 150 '[ $(shown) = 1 ]'
check "the library is open, with the one video there is" '[ $(shown) = 1 ]'
xdotool mousemove 1020 760 windowfocus "$W"; before 50 '[ $(shown) = 1 ]'; sleep 21; ROOT=$(xwininfo -root | sed -n 's/.*Window id: \(0x[0-9a-f]*\).*/\1/p')
xdotool windowfocus "$ROOT"; sleep 1; xdotool windowfocus "$W"; sleep 1.5       # (looked through now)
xdotool windowfocus "$ROOT"; sleep .5; film "Video 2026-12-22 at 15.05.09.mov" testsrc2; xdotool windowfocus "$W"; before 100 '[ $(shown) = 2 ]'
check "Videos in front again: what was just filmed is there" '[ $(shown) = 2 ]'
[ $bad = 0 ] && echo "videos-camera: all passed" || echo "videos-camera: FAILED"
exit $bad
