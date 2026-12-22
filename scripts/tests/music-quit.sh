#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Music, asked to quit while a question of its own is open. The Dock's Quit and the sound menu's come over the bus, and don't
# know of the question. (Music ended at once and took the question with it, and what was being typed there.) The question stays
# now; once it's answered, Quit ends it, with its settings saved.
#   scripts/tests/music-quit.sh       (in the VM, with the address sanitizer; its own screen and bus)
set -u
S=$(cd "$(dirname "$0")/../.." && pwd); . "$S/scripts/tests/own-procs.sh"
T=$(mktemp -d "${TMPDIR:-/var/tmp}/music-quit.XXXXXX") || exit 1; X= B= A=; bad=0
trap 'group_stop $A $B $X; rm -rf "${T:?}"' EXIT
check() { if eval "$2"; then echo "PASS  $1"; else echo "FAIL  $1"; bad=1; fi; }
before() { local i; for i in $(seq "$1"); do eval "$2" && return 0; sleep .2; done; return 1; }
mkdir -p "$T/run" "$T/home/Music"; chmod 700 "$T/run"; cp -r "$S/apps/music" "$T/music"; make -s -C "$T/music" clean
nice make -s -j3 -C "$T/music" CFLAGS="-O1 -g -fno-omit-frame-pointer -fsanitize=address" LDFLAGS=-fsanitize=address \
	> "$T/build.log" 2>&1 || { tail "$T/build.log"; exit 1; }
setsid Xvfb -displayfd 5 -screen 0 1024x768x24 -nolisten tcp 5> "$T/display" > /dev/null 2>&1 < /dev/null & X=$!
echo '<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-BUS Bus Configuration 1.0//EN" "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig><type>session</type><listen>unix:path='"$T"'/run/bus</listen><auth>EXTERNAL</auth><policy context="default"><allow own="*"/><allow send_destination="*"/><allow receive_sender="*"/></policy></busconfig>' > "$T/bus.conf"
setsid dbus-daemon --config-file="$T/bus.conf" --nofork > "$T/bus.log" 2>&1 < /dev/null & B=$!
before 100 '[ -s "$T/display" ] && [ -S "$T/run/bus" ]' || exit 1
export DISPLAY=:$(cat "$T/display") DBUS_SESSION_BUS_ADDRESS="unix:path=$T/run/bus" HOME="$T/home" XDG_RUNTIME_DIR="$T/run" TMPDIR="$T" \
	LANG=C.UTF-8 NO_AT_BRIDGE=1 ASAN_OPTIONS=detect_leaks=0:exitcode=99
unset LC_ALL WAYLAND_DISPLAY XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME
wins() { xdotool search --onlyvisible --class . 2> /dev/null | wc -l; }
menu() { timeout 10 gdbus call --session --dest org.g4linux.Music --object-path /org/g4linux/Music --method org.gtk.Actions.Activate "$1" '[]' '{}' > /dev/null 2>&1; }
sound() { timeout 10 gdbus call --session --dest org.mpris.MediaPlayer2.g4music --object-path /org/mpris/MediaPlayer2 --method org.mpris.MediaPlayer2.Quit > /dev/null 2>&1; }
ended() { ! kill -0 "$A" 2> /dev/null; }
for how in menu sound; do
	setsid "$T/music/g4-music" > "$T/log" 2>&1 < /dev/null & A=$!
	before 150 '[ $(wins) = 1 ]'; sleep 2; menu new-playlist; before 50 '[ $(wins) = 2 ]'
	check "$how: Music has a question open" '[ $(wins) = 2 ]'
	[ $how = menu ] && menu quit || sound; before 15 ended
	check "$how: asked to quit, it's still there, and the question too" '! ended && [ $(wins) = 2 ]'
	xdotool windowfocus "$(xdotool search --onlyvisible --name "^New Playlist" 2> /dev/null | tail -1)" 2> /dev/null; sleep .3; xdotool key Escape; before 25 '[ $(wins) = 1 ]'
	rm -f "$HOME/.config/g4linux/music.conf"; [ $how = menu ] && menu quit || sound; before 50 ended
	r=none; ended && { wait "$A"; r=$?; }
	check "$how: the question answered, it quits ($r), and saves its settings" '[ "$r" = 0 ] && [ -s "$HOME/.config/g4linux/music.conf" ]'
	check "$how: no window or memory used after it was given back" '! grep -aE "ERROR: AddressSanitizer|Gtk-CRITICAL" "$T/log"'
	group_stop $A; A=
done
[ $bad = 0 ] && echo "music-quit: all passed" || echo "music-quit: FAILED"
exit $bad
