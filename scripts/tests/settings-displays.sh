#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# System Settings' Displays pane on two screens: X.Org's dummy driver (16 virtual outputs; DUMMY0 stands for the built-in
# screen, DUMMY1 an external one), with g4-wm. Resolutions, keeping them or going back, arranging by dragging, mirroring, the
# night tint's gamma, the brightness through the helper, and an external screen of Apple's with a brightness of its own.
#   bin/forge run scripts/tests/settings-displays.sh [screens] [tint] [apple]      (all; about four minutes)
#   scripts/tests/settings-displays.sh start      only the two screens, for another test in the same system
# In a system of its own (isolate.sh), like settings-checks.sh; controls are found by their names (ui.py).
set -u
REPO=$(cd "$(dirname "$0")/../.." && pwd)
S=$REPO/scripts/tests/settings-app.sh
export G4_BUILDROOT=${G4_BUILDROOT:-$HOME/work/buildroot-ppc} G4S_OUT=${G4S_OUT:-$REPO/out/settings}
if [ -z "${G4_ISOLATED:-}" ] && [ "${1:-}" != start ]; then
	exec "$REPO/scripts/tests/isolate.sh" bash -c 'dbus-run-session -- bash "$0" "$@" 2>&1 | grep -v -e dbus-daemon -e xdg-desktop-portal -e pw.conf -e "^SpiRegistry" -e "^$"; exit ${PIPESTATUS[0]}' "$REPO/scripts/tests/settings-displays.sh" "$@"
fi
T=/tmp/g4s
R=$T/root
C=$T/config/g4linux
unset NO_AT_BRIDGE; export G4S_A11Y=1 DISPLAY=:79 G4S_DISPLAY=:79 G4_SETTINGS_BUILTIN=DUMMY0
[ "${1:-}" = start ] || { "$S" build && "$S" root > /dev/null && "$S" polkit-on; } || exit 2
ok=0; bad=0
pass() { echo "PASS  $*"; ok=$((ok + 1)); }
fail() { echo "FAIL  $*"; bad=$((bad + 1)); }

# Two screens that aren't there (Xorg's dummy driver)
dummy() {
	cat <<-'X'
	Section "Device"
	    Identifier "dummy"
	    Driver "dummy"
	    VideoRam 65536
	EndSection
	Section "Monitor"
	    Identifier "mon"
	    HorizSync 5.0 - 1000.0
	    VertRefresh 5.0 - 200.0
	EndSection
	Section "Screen"
	    Identifier "screen"
	    Device "dummy"
	    Monitor "mon"
	    DefaultDepth 24
	    SubSection "Display"
	        Depth 24
	        Virtual 4096 2048
	    EndSubSection
	EndSection
	Section "ServerFlags"
	    Option "AutoAddDevices" "false"
	EndSection
	X
}
up() {
	mkdir -p $G4S_OUT; dummy > $T/dummy.conf
	sudo Xorg :79 -config $T/dummy.conf -noreset -nolisten tcp -logfile $T/xorg79.log > /dev/null 2>&1 &
	for _ in $(seq 1 40); do xdpyinfo > /dev/null 2>&1 && break; sleep .5; done
	xrandr --output DUMMY0 --mode 1024x768
	for m in 1280x1024 1024x768 800x600; do xrandr --addmode DUMMY1 $m; done
	xrandr --addmode DUMMY0 800x600
	xrandr --output DUMMY1 --mode 1280x1024 --right-of DUMMY0
	[ "$(xrandr | grep -cE '^DUMMY[01] connected .*[0-9]x[0-9]')" = 2 ] || { echo "no two screens here"; tail -n 5 $T/xorg79.log; exit 2; }
}

# ui VERB ROLE NAME: a control, by its name; tab, choose and check for short.
ui() { python3 "$REPO/scripts/tests/ui.py" g4-settings "$@" 2>> $T/ui.log || { fail "$(tail -n 1 $T/ui.log | cut -c1-300)"; return 1; }; }
tab() { ui click "radio button" "$1"; sleep .6; }
choose() { ui choose "$1" "$2"; sleep "${3:-.8}"; }
check() { ui click "check box" "$1"; sleep .6; }
# within SECONDS COMMAND...: true as soon as the command is (a busy machine takes its time).
within() { local n=$(($1 * 5)); shift; while ! "$@" > /dev/null 2>&1; do n=$((n - 1)); [ $n -gt 0 ] || return 1; sleep .2; done; }
# The Arrangement's drawing area, and the middle of a screen in it, fitted as the pane fits it (view_fit in pane-displays.c), from xrandr.
area() {
	ui at "check box" "Mirror displays" > /dev/null || return      # (which waits until it's there)
	read AX AY AW AH < <(python3 "$REPO/scripts/tests/ui.py" g4-settings tree 2>/dev/null | sed -n 's/^ *drawing area *(\([0-9]*\), \([0-9]*\), \([0-9]*\), \([0-9]*\))$/\1 \2 \3 \4/p' | head -n 1); [ -n "$AH" ] || fail "the Arrangement isn't showing"
}
middle() {
	xrandr | awk -v want="$1" -v X="$AX" -v Y="$AY" -v W="$AW" -v H="$AH" '/ connected/ { for (i = 3; i <= NF; i++) if ($i ~ /^[0-9]+x[0-9]+\+[0-9]+\+[0-9]+$/) {
			split($i, a, /[x+]/); n++; name[n] = $1; w[n] = a[1]; h[n] = a[2]; x[n] = a[3]; y[n] = a[4] } }
		END { minx = miny = 1e9; maxx = maxy = -1e9
			for (i = 1; i <= n; i++) { if (x[i] < minx) minx = x[i]; if (y[i] < miny) miny = y[i];
				if (x[i] + w[i] > maxx) maxx = x[i] + w[i]; if (y[i] + h[i] > maxy) maxy = y[i] + h[i] }
			k = (W - 40) / (maxx - minx); if ((H - 40) / (maxy - miny) < k) k = (H - 40) / (maxy - miny); if (k > .16) k = .16
			x0 = (W - (maxx - minx) * k) / 2 - minx * k; y0 = (H - (maxy - miny) * k) / 2 - miny * k
			for (i = 1; i <= n; i++) if (name[i] == want) printf "%d %d\n", X + x0 + (x[i] + w[i] / 2) * k, Y + y0 + (y[i] + h[i] / 2) * k }'
}
shot() { import -window root $G4S_OUT/check-$1.png; }
geom() { xrandr | sed -n "s/^$1 connected \(primary \)\{0,1\}\([0-9x+]*\).*/\2/p"; }
saved() { sed -n "s/^$1=//p" $C/displays 2>/dev/null; }
# keep: answer the "Keep these display settings?" question with Keep.
question() { d=$(xdotool search --onlyvisible --name '^Keep Display Settings$' 2>/dev/null | head -n 1); [ -n "$d" ]; }
keep() {
	within 10 question || { fail "no question whether to keep it"; return 1; }
	# (No picture here, and not by name: it only waits 15 seconds, and a busy machine needs that for less.)
	xdotool windowactivate --sync "$d" 2>/dev/null; xdotool windowfocus "$d"; sleep .3; xdotool key Return; sleep 1.5
}
size_is() { [ "$(geom DUMMY1)" = "$1" ]; }
item() { echo "${1/x/ × }"; }      # as the pop-up writes a size

screens() {
	rm -f $C/displays
	$S start displays > /dev/null; sleep 1; area
	shot displays-two
	[ "$(geom DUMMY0)" = 1024x768+0+0 ] && [ "$(geom DUMMY1)" = 1280x1024+1024+0 ] && pass "two screens: built-in 1024x768, external 1280x1024 to its right" || fail "start: $(geom DUMMY0) $(geom DUMMY1)"
	# A click on the external screen in the Arrangement chooses it.
	read mx my < <(middle DUMMY1); xdotool mousemove $mx $my click 1; sleep .8
	# The external's sizes as the pane lists them: distinct, biggest first; the two after the one it has.
	sizes=$(xrandr | sed -n '/^DUMMY1 /,/^[A-Z]/p' | awk '/^   [0-9]+x[0-9]+ /{split($1,a,"x"); print a[1]*a[2], $1}' | sort -rn -k1,1 -s | awk '!seen[$2]++{print $2}')
	s1=$(echo "$sizes" | grep -A2 -x 1280x1024 | sed -n 2p); s2=$(echo "$sizes" | grep -A2 -x 1280x1024 | sed -n 3p)
	tab Resolution
	choose Resolution "$(item $s1)"
	keep
	within 5 size_is "$s1+1024+0" && pass "external to $s1, kept" || fail "DUMMY1: $(geom DUMMY1), wanted $s1"
	saved DUMMY1 | grep -q "^$s1@[0-9.]*+1024+0$" && saved DUMMY0 | grep -q '^1024x768@[0-9.]*+0+0$' && grep -q '^\[Screens DUMMY0 DUMMY1\]' $C/displays &&
		pass "saved: [Screens DUMMY0 DUMMY1] DUMMY0=$(saved DUMMY0) DUMMY1=$(saved DUMMY1)" || fail "displays: $(cat $C/displays 2>&1)"
	choose Resolution "$(item $s2)"
	within 5 size_is "$s2+1024+0" && within 10 question && pass "then $s2, while it asks" || fail "second size: $(geom DUMMY1), wanted $s2 and the question"
	shot keep-countdown
	within 40 size_is "$s1+1024+0" && pass "unanswered: back to $s1" || fail "no revert: $(geom DUMMY1)"
	! question && saved DUMMY1 | grep -q "^$s1@" && pass "the question is gone, and the file still has $s1" || fail "saved: $(saved DUMMY1)"
	# Drag the external screen from beside the built-in to below it.
	tab Arrangement; area
	read mx my < <(middle DUMMY1); read bx by < <(middle DUMMY0)
	xdotool mousemove $mx $my mousedown 1; sleep .3
	# (to under the built-in: its middle, a screen's height lower)
	tx=$bx; ty=$((by + (by - AY) + 20))
	for i in 1 2 3 4 5 6 7 8 9 10; do xdotool mousemove $((mx + (tx - mx) * i / 10)) $((my + (ty - my) * i / 10)); sleep .05; done
	sleep .3; xdotool mouseup 1; sleep 1.5
	g=$(geom DUMMY1)
	[ "${g##*+}" = 768 ] && [ "${g%%+*}" = "$s1" ] && pass "dragged below: the external now at $g, touching the built-in's bottom edge" || fail "drag: $g"
	saved DUMMY1 | grep -q '+768$' && pass "the new place saved ($(saved DUMMY1))" || fail "saved: $(saved DUMMY1)"
	shot arranged-below
	check "Mirror displays"
	keep
	d0=$(geom DUMMY0); d1=$(geom DUMMY1)
	[ "$d0" = "$d1" ] && [ "${d0#*+}" = "0+0" ] && pass "mirror: both the same ($d0), at 0,0" || fail "mirror: $d0 $d1"
	shot mirrored
	check "Mirror displays"
	keep
	d0=$(geom DUMMY0); d1=$(geom DUMMY1)
	[ "${d0#*+}" = "0+0" ] && [ "$d1" != "$d0" ] && [ "${d1##*+}" = 0 ] && pass "mirror off: side by side again ($d0, $d1)" || fail "unmirror: $d0 $d1"
}

tint() {
	$S stop > /dev/null; $S start displays > /dev/null; ui at "radio button" "Night Tint" > /dev/null || return
	gamma() { xrandr --verbose | sed -n '/^DUMMY0 /,/^[A-Z]/p' | sed -n 's/^\tGamma: *//p' | head -n 1; }
	kept() { sed -n "s/^$1=//p" $C/displays 2>/dev/null; }
	[ "$(gamma)" = 1.0:1.0:1.0 ] && pass "gamma straight to begin with" || fail "gamma: $(gamma)"
	# Brightness: elogind can't here (no backlight of its own, a remote session): the helper.
	bl=$R/sys/class/backlight/nv_backlight/brightness; echo 11 | sudo tee $bl > /dev/null
	tab "Built-in Display"; ui slide Brightness .5; xdotool key --delay 80 Home Right Right Right Right
	at5() { [ "$(sudo cat $bl)" = 5 ]; }
	within 10 at5 && pass "brightness 5 of 16 (through the helper, as elogind refused)" || fail "brightness: $(sudo cat $bl)"
	tab "Night Tint"; choose "Warmer colours after dark" On
	[ "$(kept mode)" = on ] && pass "night tint On: displays [Night Tint] mode=on" || fail "tint: $(grep -A4 'Night Tint' $C/displays)"
	g1=$(gamma); [ -n "$g1" ] && [ "$g1" != 1.0:1.0:1.0 ] && pass "the screens' gamma warmer: $g1" || fail "gamma on: $g1"
	ui slide Warmth .5; xdotool key End; sleep .8
	g2=$(gamma); [ "$(kept warmth)" = 100 ] && [ "$g2" != "$g1" ] && pass "warmth 100: warmth=100, gamma $g2" || fail "warmth: $g2 $(kept warmth)"
	shot tint-on
	choose "Warmer colours after dark" Scheduled
	[ "$(kept mode)" = scheduled ] && [ "$(kept from)" = 21:00 ] && [ "$(kept to)" = 07:00 ] &&
		pass "Scheduled: mode=scheduled, from=21:00, to=07:00" || fail "scheduled: $(grep -A5 'Night Tint' $C/displays)"
	h=$(TZ=Pacific/Auckland date +%-H); [ "$h" -ge 21 ] || [ "$h" -lt 7 ] && want=warm || want=straight
	g3=$(gamma); { [ $want = warm ] && [ "$g3" != 1.0:1.0:1.0 ]; } || { [ $want = straight ] && [ "$g3" = 1.0:1.0:1.0 ]; } &&
		pass "at $(date +%H:%M) the schedule says $want: gamma $g3" || fail "schedule: $g3 at $(date +%H:%M)"
	shot tint-scheduled
	choose "Warmer colours after dark" Off
	[ "$(gamma)" = 1.0:1.0:1.0 ] && [ "$(kept mode)" = off ] && pass "Off: gamma straight again, mode=off" || fail "off: $(gamma)"
}

# An external screen whose EDID says that Apple made it, and the kernel's appledisplay beside the laptop's own backlight.
apple() {
	$S stop > /dev/null; L=$R/sys/class/backlight
	sudo mkdir -p $L/appledisplay0; for f in max_brightness=255 actual_brightness=200 brightness=200 type=raw; do echo "${f#*=}" | sudo tee $L/appledisplay0/${f%%=*} > /dev/null; done
	echo 11 | sudo tee $L/nv_backlight/brightness > /dev/null
	python3 - <<-'PY' || { fail "no EDID for DUMMY1"; return; }
	import ctypes as c, sys
	x, r = c.CDLL("libX11.so.6"), c.CDLL("libXrandr.so.2")
	x.XOpenDisplay.restype = c.c_void_p; x.XDefaultRootWindow.restype = x.XInternAtom.restype = c.c_ulong
	class Res(c.Structure): _fields_ = [("t", c.c_ulong), ("ct", c.c_ulong), ("ncrtc", c.c_int), ("crtcs", c.c_void_p), ("noutput", c.c_int), ("outputs", c.POINTER(c.c_ulong))]
	class Out(c.Structure): _fields_ = [("t", c.c_ulong), ("crtc", c.c_ulong), ("name", c.c_char_p)]
	r.XRRGetScreenResources.restype = c.POINTER(Res); r.XRRGetOutputInfo.restype = c.POINTER(Out)
	d = c.c_void_p(x.XOpenDisplay(None)); res = r.XRRGetScreenResources(d, c.c_ulong(x.XDefaultRootWindow(d)))
	e = bytearray(128); e[8:12] = b"\x06\x10\x16\x92"; e[54:72] = b"\0\0\0\xfc\0" + b"Cinema\n".ljust(13)
	done = 0
	for i in range(res[0].noutput):
	    o = c.c_ulong(res[0].outputs[i])
	    if r.XRRGetOutputInfo(d, res, o)[0].name == b"DUMMY1":
	        r.XRRChangeOutputProperty(d, o, c.c_ulong(x.XInternAtom(d, b"EDID", 0)), c.c_ulong(19), 8, 0, bytes(e), 128); done = 1
	x.XSync(d, 0); sys.exit(not done)
	PY
	has_tab() { python3 "$REPO/scripts/tests/ui.py" g4-settings tree 2>/dev/null | grep -q "radio button.*Brightness"; }
	pick() { tab Arrangement; area; read mx my < <(middle $1); xdotool mousemove $mx $my click 1; sleep .8; }
	at() { [ "$(sudo cat $L/$1/brightness)" -${3:-eq} "$2" ]; }
	$S start displays > /dev/null; sleep 1
	pick DUMMY1; tab Brightness; ui slide Brightness .5; xdotool key --delay 80 Home; xdotool key End
	within 10 at appledisplay0 255 && at nv_backlight 11 && pass "Apple's external screen: its own light goes to 255, the laptop's stays at 11" || fail "external: $(sudo cat $L/*/brightness | tr '\n' ' ')"
	shot apple-external
	pick DUMMY0; tab Brightness; ui slide Brightness .5; xdotool key --delay 80 Home Right Right
	within 10 at nv_backlight 3 && at appledisplay0 255 && pass "the built-in screen: its own goes to 3, Apple's stays at 255" || fail "built-in: $(sudo cat $L/*/brightness | tr '\n' ' ')"
	# A desktop Mac: no light of its own.
	$S stop > /dev/null; sudo mv $L/nv_backlight $R/nv_backlight.away; $S start displays > /dev/null; sleep 1
	pick DUMMY1; has_tab && pass "a desktop Mac: a brightness for Apple's screen" || fail "a desktop Mac: no brightness for Apple's screen"
	pick DUMMY0; ! has_tab && pass "and none for the other one" || fail "a brightness for a screen that has none"
	$S stop > /dev/null; sudo mv $R/nv_backlight.away $L/nv_backlight; sudo rm $L/appledisplay0/*; sudo rmdir $L/appledisplay0
}

up
[ "${1:-}" != start ] || exit 0
for part in "${@:-screens tint apple}"; do
	for p in $part; do case $p in screens | tint | apple) $p ;; *) sed -n '3,8p' "$0"; exit 2 ;; esac; done
done
$S stop > /dev/null
echo "== $ok passed, $bad failed"
[ $bad = 0 ]
