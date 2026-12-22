#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Music's visualiser: its sums, its tap on the sound, its care for heat, its flashes, and the real Music walked
# through on a screen of its own. Every sound in it is made from arithmetic. Needs gcc, python3 with numpy,
# ffmpeg, Xvfb, xdotool and Mesa's software OpenGL, as the forge VM has.
#   scripts/tests/music-visualiser.sh [kern] [tap] [heat] [flash] [ui] [end] [unseen]     (none named: all)
# kern: analysis, beats and every effect, plain C or AltiVec as built (address, undefined and thread sanitizers).
# tap: nothing taken, given back or waited for in the sound's path. heat: the steps, and sensors that lie.
# flash: the worst sound for it and two songs through every effect, under three flashes a second.
# ui: Music with the sanitizers in: opens, moves, fills the screen, pauses, and leaves things as they were.
# end: a full screen is never left dark: paused, at the end of the list, resting from heat, or opened when still.
# unseen: nothing is drawn on another desktop, under a window that hides it or under the lock, where the screen may go off.
# The ui, end and unseen parts run in scripts/tests/isolate.sh, which they start by themselves. KEEP=FOLDER (an existing one,
# under the home folder): the walk's pictures and Music's own words are copied there.
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$HERE/../../apps/music"; V="$SRC/visual"
what=${*:-kern tap heat flash ui end unseen}
for w in $what; do case $w in kern|tap|heat|flash|ui|end|unseen) ;; *) echo "music-visualiser: no part called $w"; exit 2 ;; esac; done
T="$(mktemp -d "${TMPDIR:-/var/tmp}/music-visualiser.XXXXXX")" || exit 1
PIDS=()
finish() {
	local p
	for p in ${PIDS[@]+"${PIDS[@]}"}; do kill "$p" 2>/dev/null; done
	[ -d "${G4_VISUALISER_KEEP:-}" ] && cp "$T"/*.ppm "$T/music.log" "$G4_VISUALISER_KEEP/" 2>/dev/null
	rm -rf "${T:?}"
}
trap finish EXIT
bad=0
ok() { echo "ok    $*"; }
no() { echo "FAIL  $*"; bad=1; }
CORE="$V/kern.c $V/ring.c $V/listen.c $V/vis.c $V/fx.c"
SAN="-fsanitize=address,undefined"
export ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1
# run NAME PROGRAM...: its own words only if it fails
run() {
	local n=$1; shift
	if "$@" > "$T/said" 2>&1; then ok "$n"; else no "$n"; grep -v "^ok" "$T/said" | head -40; fi
}
songs() { [ -f "$T/songs/album.s16" ] || python3 "$V/test/songs.py" "$T/songs" || { no "test songs made"; exit 1; }; }

part_kern() {
	gcc -std=gnu11 -g -O1 -Wall -Wextra $SAN -o "$T/kern" "$V/test/kerntest.c" $CORE -lm || { no "kern: builds"; return; }
	run "kern: analysis, beats and effects (address, undefined)" "$T/kern"
	gcc -std=gnu11 -g -O1 -fsanitize=thread -o "$T/kern-t" "$V/test/kerntest.c" $CORE -lm 2> "$T/said" || { no "kern: builds for threads"; cat "$T/said"; return; }
	run "kern: the same (thread)" "$T/kern-t"
}
part_tap() {
	mkdir -p "$T/tap"
	gcc -std=gnu11 -O2 -g -Wall -Wextra -o "$T/taptest" "$V/test/taptest.c" "$V/ring.c" "$V/kern.c" \
		$(pkg-config --cflags --libs gstreamer-1.0 gstreamer-audio-1.0) -lm || { no "tap: builds"; return; }
	run "tap: the sound's path takes no memory and never waits" "$T/taptest" "$T/tap"
}
part_heat() {
	gcc -std=gnu11 -g -Wall -Wextra $SAN -o "$T/heattest" "$V/test/heattest.c" $(pkg-config --cflags --libs glib-2.0) || { no "heat: builds"; return; }
	run "heat: steps, limits, and sensors that lie or aren't there" "$T/heattest"
}
part_flash() {
	songs
	gcc -std=gnu11 -O2 -Wall -Wextra -o "$T/render" "$V/test/render.c" $CORE -lm || { no "flash: builds"; return; }
	local s e n=0 fx
	fx=$(sed -n '/^const Effect effects\[\]/,/^};/s/^[[:space:]]*{"\([a-z]*\)".*/\1/p' "$V/fx.c")
	[ "$(echo $fx | wc -w)" -ge 6 ] || { no "flash: the effects' names not found in fx.c"; return; }
	for s in strobe dance rock; do for e in $fx; do echo "$s $e"; done; done > "$T/pairs"
	xargs -P 3 -L 1 bash -c 'r=$("$0/render" "$0/songs/$1.s16" --effect "$2" --seconds 30 --size 640x480 --flashes 2>&1 | grep flashes); echo "$1 $2 $r"' "$T" \
		< "$T/pairs" > "$T/flashes"
	# (whole and quarter of the picture: under three a second; a patch of 2%: no more than three)
	if awk -v want="$(wc -l < "$T/pairs")" '{ w = q = p = -1
		for (i = 1; i < NF; i++) { v = $(i+1) + 0     # (in light, then in red: the higher)
			if ($i == "whole" && v > w) w = v; if ($i == "quarter" && v > q) q = v; if ($i == "part" && v > p) p = v }
		if (w < 0 || q < 0 || p < 0 || w >= 3 || q >= 3 || p > 3) { print; b = 1 } n++ } END { exit b || n != want }' "$T/flashes" > "$T/said"
	then ok "flash: $(wc -l < "$T/pairs") runs, under three a second in each"
	else no "flash: too many, or not counted"; cat "$T/said"; fi
}
# Music on a screen of its own with a window manager: music_up SECONDS (of the first song; 60: both songs, whole). M: its number
music_up() {
	if [ ! -x "$T/m/g4-music" ]; then
		cp -r "$SRC" "$T/m"; make -s -C "$T/m" clean
		make -s -j3 -C "$T/m" CFLAGS="-O1 -g $SAN -fno-omit-frame-pointer" LDFLAGS="$SAN" > "$T/said" 2>&1 || { no "$1: builds"; tail -20 "$T/said"; return 1; }
		cp -r "$HERE/../../apps/wm" "$T/wm"; make -s -C "$T/wm" clean
		make -s -j3 -C "$T/wm" > "$T/said" 2>&1 || { no "$1: g4-wm builds"; tail -20 "$T/said"; return 1; }
	fi
	songs
	mkdir -p "$T/lib" "$T/home/.config/g4linux" "$T/home/.config/gtk-3.0" "$T/run"; chmod 700 "$T/run"
	ffmpeg -nostdin -loglevel error -t "$2" -i "$T/songs/waltz.wav" -metadata title="Kitchen Waltz" -metadata artist="Quiet Coast" -metadata album="Made Up" "$T/lib/2.flac"
	[ "$2" = 60 ] && ffmpeg -nostdin -loglevel error -i "$T/songs/dance.wav" -metadata title="Harbour Bridge at Midnight" -metadata artist="The Test Tones" -metadata album="Made Up" "$T/lib/1.flac"
	printf '[Settings]\ngtk-enable-animations = false\n' > "$T/home/.config/gtk-3.0/settings.ini"
	mkdir "$T/cool"; echo "CPU TOPSIDE" > "$T/cool/sensor1_location"; echo "GPU ON DIE" > "$T/cool/sensor2_location"
	echo 50 | tee "$T/cool/sensor1_temperature" > "$T/cool/sensor2_temperature"
	export HOME="$T/home" XDG_CONFIG_HOME="$T/home/.config" XDG_CACHE_HOME="$T/home/.cache" XDG_DATA_HOME="$T/home/.local/share" XDG_RUNTIME_DIR="$T/run"
	export NO_AT_BRIDGE=1 GTK_A11Y=none G4_MUSIC_SOFTWARE_GL=1 G4_MUSIC_DEBUG=1 LP_NUM_THREADS=2 G4_VISUAL_SENSORS="$T/cool" G4_VISUAL_EFFECT=undertow
	Xvfb -displayfd 3 -screen 0 1024x768x24 -noreset +extension GLX 3> "$T/display" > "$T/xvfb.log" 2>&1 & PIDS+=($!)
	local i; for i in $(seq 100); do [ -s "$T/display" ] && break; sleep .1; done
	[ -s "$T/display" ] || { no "$1: a screen"; return 1; }
	export DISPLAY=":$(cat "$T/display")"
	dbus-daemon --session --nofork --nopidfile --address="unix:path=$T/bus" > "$T/bus.log" 2>&1 & PIDS+=($!)
	export DBUS_SESSION_BUS_ADDRESS="unix:path=$T/bus"
	for i in $(seq 50); do [ -S "$T/bus" ] && break; sleep .1; done
	"$T/wm/g4-wm" > "$T/wm.log" 2>&1 & PIDS+=($!)      # (a window over the whole screen needs one)
	sleep 2
	"$T/m/g4-music" --library "$T/lib" --view songs $3 > "$T/music.log" 2>&1 & M=$!; PIDS+=($M)
	for i in $(seq 90); do grep -q "saved and shown" "$T/music.log" && break; sleep 1; done
	sleep 4
	return 0
}
shot() { ffmpeg -nostdin -loglevel error -y -f x11grab -video_size 1024x768 -i "$DISPLAY" -frames:v 1 -pix_fmt rgb24 "$T/$1.ppm"; }
key() { xdotool key --clearmodifiers "$@"; }
# differ A B X Y W H: how much of that part differs between two pictures, in parts of a hundred
# lit A X Y W H: that part's average light, and how much of it is as bright as words are, in parts of ten thousand
look() { python3 - "$T" "$@" <<'P'
import sys, numpy as np
def ppm(n):
    b = open(f'{sys.argv[1]}/{n}.ppm', 'rb').read(); f = b.split(None, 4); w, h = int(f[1]), int(f[2])
    return np.frombuffer(b[-w * h * 3:], np.uint8).reshape(h, w, 3).astype(int)
what, *a = sys.argv[2:]; x, y, w, h = map(int, a[-4:]); cut = lambda n: ppm(n)[y:y+h, x:x+w]
if what == 'differ': print(int(100 * (np.abs(cut(a[0]) - cut(a[1])).max(axis=2) > 6).mean() + .5))
else: p = cut(a[0]); print(int(p.mean() + .5), int(1e4 * (p.min(axis=2) > 200).mean()))
P
}
more() { local d; d=$(look differ $2 $3 $4); [ "${d:-0}" -ge "$5" ] && ok "$1 ($d%)" || no "$1 (${d:-?}% differs, under $5%)"; }
less() { local d; d=$(look differ $2 $3 $4); [ "${d:-100}" -le "$5" ] && ok "$1 ($d%)" || no "$1 (${d:-?}% differs, over $5%)"; }
# never dark: a picture to be seen, and words at the bottom left
seen() {
	local l t; read -r l _ <<< "$(look lit $2 0 60 1024 560)"; read -r _ t <<< "$(look lit $2 ${3:-30 640 500 110})"
	[ "${l:-0}" -ge 4 ] && [ "${t:-0}" -ge 60 ] && ok "$1 (light $l of 255, words $t)" || no "$1 (light ${l:-?} of 255, words ${t:-?})"
}
full() { [ -n "$(xdotool search --onlyvisible --name '^Visualiser$' 2>/dev/null)" ]; }
clean() {
	kill -0 $M 2>/dev/null && ok "$1: Music still runs" || no "$1: Music ended"
	if grep -q "runtime error\|AddressSanitizer" "$T/music.log"; then no "$1: the sanitizers"; grep -A12 "runtime error\|AddressSanitizer" "$T/music.log" | head -40
	else ok "$1: the sanitizers found nothing"; fi
}
apart() {   # PART: in isolate.sh, by itself
	[ -n "${G4_ISOLATED:-}" ] && return 1
	G4_VISUALISER_KEEP=${KEEP:-} bash "$HERE/isolate.sh" bash "$HERE/music-visualiser.sh" "$1" || bad=1
}
part_ui() {
	apart ui && return
	music_up ui 60 --play || return
	# Music's window, and where in it the visualiser goes: the middle of its right-hand part
	local i id; id=$(xdotool search --onlyvisible --pid $M 2>/dev/null | tail -1)
	[ -n "$id" ] || { no "ui: Music's window"; tail -20 "$T/music.log"; return; }
	eval "$(xdotool getwindowgeometry --shell "$id" | grep -E '^(X|Y|WIDTH|HEIGHT)=')"
	local in="$((X + WIDTH / 2)) $((Y + HEIGHT * 3 / 10)) $((WIDTH * 4 / 10)) $((HEIGHT * 4 / 10))" side="$((X + 12)) $((Y + HEIGHT * 7 / 10)) 90 60"
	shot start
	# (the first time, it asks how lively it should be; Return is the calmer one)
	local was; was=$(xdotool search --onlyvisible --pid $M 2>/dev/null | wc -l)
	key super+t
	for i in $(seq 40); do [ "$(xdotool search --onlyvisible --pid $M 2>/dev/null | wc -l)" -gt "$was" ] && break; sleep .5; done
	sleep 2; shot ask; key Return; sleep 4
	if cat "$T"/home/.config/g4linux/music*.conf 2>/dev/null | grep -q "^calm=true"; then ok "ui: the first time it asks, and keeps the answer (asked after $i half seconds)"
	else no "ui: the first time it asks, and keeps the answer"; fi
	shot page1; sleep 2; shot page2
	more "ui: Command-T shows it in the window" start page1 "$in" 50
	more "ui: and it moves" page1 page2 "$in" 20
	less "ui: the sidebar stays" start page1 "$side" 2
	key f; sleep 5; shot full1; key Right; sleep 6; shot full2
	more "ui: F fills the screen" start full1 "$side" 50
	more "ui: an arrow changes the effect" full1 full2 "300 200 400 300" 30
	key Escape; sleep 3; shot back
	less "ui: Escape: back in the window" start back "$side" 2
	key space; sleep 12; shot still1; sleep 3; shot still2
	less "ui: paused in the window, it settles and is still" still1 still2 "$in" 0
	key space; sleep 5; shot again
	more "ui: playing, it moves again" still2 again "$in" 20
	key super+t; sleep 3; shot left1; sleep 2; shot left2
	less "ui: Command-T again leaves the list as it was" start left1 "$in" 3
	less "ui: and nothing goes on moving" left1 left2 "$in" 0
	clean ui
}
part_end() {
	apart end && return
	mkdir -p "$T/home/.config/g4linux"; printf '[Visualiser]\ncalm=false\n' > "$T/home/.config/g4linux/music-test.conf"     # (asked already)
	music_up end 50 "" || return
	local i top="600 0 424 44"
	key super+t; sleep 3; key f; sleep 4; shot none; seen "end: full screen with nothing playing" none
	key space; sleep 3; key f; sleep 1; key f; sleep 8; shot play1; key space; sleep 10; shot pause1; sleep 3; shot pause2
	seen "end: paused in full screen" pause2
	more "end: and it goes on, slowly" pause1 pause2 "200 100 600 450" 3
	key x; sleep 1; shot bar1; sleep 6; shot bar2
	more "end: any key shows the controls" pause2 bar1 "$top" 60; more "end: which go again" bar1 bar2 "$top" 60
	echo 75 > "$T/cool/sensor2_temperature"; key space; sleep 26; shot hot1; seen "end: resting from heat, in full screen" hot1
	key Escape; sleep 2; key f; sleep 5; shot hot2; seen "end: and full screen opened while it rests" hot2
	echo 50 > "$T/cool/sensor2_temperature"
	for i in $(seq 160); do grep -q "the list has ended" "$T/music.log" && break; sleep .5; done
	sleep 6; shot over; seen "end: the list has ended" over
	full && ok "end: still full screen, for some seconds" || no "end: still full screen, for some seconds"
	for i in $(seq 40); do full || break; sleep .5; done
	full && no "end: then it leaves full screen by itself" || ok "end: then it leaves full screen by itself"
	key f; sleep 13; shot after; seen "end: full screen again: it stays, and says so" after
	full && ok "end: and isn't thrown out" || no "end: and isn't thrown out"
	clean end
}
# draws NAME yes|no: does it draw, in the next seven seconds? (Its costs are told every five, while it does.)
draws() {
	local at n; at=$(stat -c %s "$T/music.log"); sleep 7; n=$(tail -c +$((at + 1)) "$T/music.log" | grep -c "frames a second")
	[ "$([ "$n" -gt 0 ] && echo yes || echo no)" = "$2" ] && ok "unseen: $1" || no "unseen: $1 (told $n times what it cost)"
}
part_unseen() {
	apart unseen && return
	mkdir -p "$T/home/.config/g4linux"     # (asked already; and the music goes round)
	printf '[Visualiser]\ncalm=false\n[Music]\nrepeat=1\n' > "$T/home/.config/g4linux/music-test.conf"
	# comp: holds the compositor's place (the window manager then leaves other desktops' windows mapped). cover: a window over
	# everything. idle: for how many seconds the X server thinks nobody has been there
	gcc -O1 -o "$T/x" -xc - -lXss -lX11 <<'C' || { no "unseen: builds"; return; }
#include <X11/Xlib.h>
#include <X11/extensions/scrnsaver.h>
#include <stdio.h>
int main(int c, char **v)
{
	Display *d = XOpenDisplay(NULL);
	if (c < 2 || !d)
		return 1;
	Window r = DefaultRootWindow(d);
	if (v[1][0] == 'i') {
		XScreenSaverInfo *i = XScreenSaverAllocInfo();
		XScreenSaverQueryInfo(d, r, i);
		return printf("%lu\n", i->idle / 1000) < 0;
	}
	Window w = XCreateSimpleWindow(d, r, 0, 0, DisplayWidth(d, 0), DisplayHeight(d, 0), 0, 0, WhitePixel(d, 0));
	if (v[1][0] == 'c' && v[1][2] == 'm')
		XSetSelectionOwner(d, XInternAtom(d, "_NET_WM_CM_S0", False), w, CurrentTime);
	else
		XMapRaised(d, w);
	XFlush(d);
	for (XEvent e;;)
		XNextEvent(d, &e);
}
C
	music_up unseen 60 --play || return
	"$T/x" comp & PIDS+=($!)
	local c idle; sleep 1; key super+t; sleep 6
	draws "it draws in the window in front" yes
	xdotool set_desktop 1; sleep 3; draws "not on another desktop" no
	xdotool set_desktop 0; sleep 3; draws "again when that desktop is shown" yes
	"$T/x" cover & c=$!; PIDS+=($c); sleep 4; draws "not under a window that hides all of it" no
	kill $c; sleep 3; draws "again when that has gone" yes
	key f; sleep 5; draws "over the whole screen" yes
	xprop -root -f _G4_LOCK_STATE 8s -set _G4_LOCK_STATE locked; sleep 3; draws "not under the lock" no
	sleep 24; idle=$("$T/x" idle)
	[ "${idle:-0}" -ge 30 ] && ok "unseen: and the screen may go off then (nobody there for $idle s)" || no "unseen: the screen is kept on under the lock (nobody there for ${idle:-?} s only)"
	xprop -root -f _G4_LOCK_STATE 8s -set _G4_LOCK_STATE unlocked; sleep 3; draws "again when it's unlocked" yes
	clean unseen
}
for w in $what; do part_$w; done
[ $bad = 0 ] && echo "music-visualiser: all passed ($(echo $what))"
exit $bad
