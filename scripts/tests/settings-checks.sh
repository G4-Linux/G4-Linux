#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# System Settings driven with xdotool on the forge VM's headless screen, and the files
# it writes checked: each pane's settings land where the desktop reads them.
# Controls are found by their names (ui.py), not their places, so a new layout doesn't break this.
#   bin/forge run scripts/tests/settings-checks.sh [SECTION...]
# It runs in a system of its own (isolate.sh): it installs polkit rules, restarts polkit and ends
# programs by name, none of which may reach the VM the other builders use.
# Sections: general desktop effects keyboard energy lock users password datetime wifi network access search
# (all of them when none is named). Screenshots: out/settings/check-*.png.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
S=$HERE/settings-app.sh
if [ -z "${G4_ISOLATED:-}" ]; then
	export G4_BUILDROOT=${G4_BUILDROOT:-$HOME/work/buildroot-ppc} G4S_OUT=${G4S_OUT:-$(cd "$HERE/../.." && pwd)/out/settings}
	exec "$HERE/isolate.sh" bash -c 'dbus-run-session -- bash "$0" "$@" 2>&1 | grep -v -e dbus-daemon -e xdg-desktop-portal -e pw.conf -e "^SpiRegistry" -e "^$"; exit ${PIPESTATUS[0]}' "$0" "$@"
fi
unset NO_AT_BRIDGE; export G4S_A11Y=1
"$S" build && "$S" root && "$S" polkit-on || exit 2
T=/tmp/g4s
R=$T/root
C=$T/config/g4linux
export DISPLAY=:78
ME=$(id -un)
ok=0; bad=0
pass() { echo "PASS  $*"; ok=$((ok + 1)); }
fail() { echo "FAIL  $*"; bad=$((bad + 1)); }
# Coordinates below are relative to the window's client area (its toolbar's top left),
# found each time the window opens (it takes each pane's height, and moves to fit).
OX=0; OY=0
# Settings' own window: the widest it has (a small helper window of GTK's can be listed first).
main_window() {
	local i
	for i in $(timeout 5 xdotool search --onlyvisible --classname g4-settings 2>/dev/null); do
		echo "$(xwininfo -id "$i" 2>/dev/null | sed -n 's/^ *Width: *//p') $i"
	done | sort -rn | awk 'NR == 1 { print $2 }'
}
locate() {
	local w x y; w=$(main_window)
	[ -n "$w" ] || return
	# (xwininfo: xdotool counts the frame's offset twice under a reparenting window manager)
	x=$(xwininfo -id "$w" | sed -n 's/.*Absolute upper-left X: *//p'); y=$(xwininfo -id "$w" | sed -n 's/.*Absolute upper-left Y: *//p')
	OX=$x; OY=$y
}
title() { local w; w=$(main_window); [ -n "$w" ] && xdotool getwindowname "$w"; }
key() { xdotool key --delay 60 "$@"; sleep .3; }
type() { xdotool type --delay 40 "$1"; sleep .3; }
shot() { local w h; w=$(main_window); [ -n "$w" ] || return
	locate; h=$(xwininfo -id "$w" | sed -n 's/.*Height: *//p'); import -window root -crop "$(xwininfo -id "$w" | sed -n "s/^ *Width: *//p")x$h+$OX+$OY" +repage $REPO_OUT/check-$1.png; }
REPO_OUT=${G4S_OUT:-$HERE/../../out/settings}
# ui VERB ROLE NAME: a control, by its name (ui.py); button, tab, check, radio and choose for short.
ui() { python3 "$HERE/ui.py" g4-settings "$@" 2>> $T/ui.log || { fail "$(tail -1 $T/ui.log | cut -c1-300)"; return 1; }; }
button() { ui click "push button" "$1"; sleep "${2:-.4}"; }
tab() { ui click "radio button" "$1"; sleep .5; }
check() { ui click "check box" "$1"; sleep "${2:-.4}"; }
radio() { ui click "radio button" "$1"; sleep "${2:-.4}"; }
choose() { ui choose "$1" "$2"; sleep "${3:-.6}"; }
# within SECONDS COMMAND...: true as soon as the command is (a busy machine takes its time).
within() { local n=$(($1 * 5)); shift; while ! "$@" > /dev/null 2>&1; do n=$((n - 1)); [ $n -gt 0 ] || return 1; sleep .2; done; }
last_ran() { [ "$(sudo tail -1 $R/ran 2>/dev/null)" = "$1" ]; }
root_prop() { xprop -root "$1" 2>/dev/null | sed -n 's/^[^=]*= "\(.*\)"$/\1/p'; }
value() { sed -n "s/^$2=//p" "$1" 2>/dev/null | tail -1; }   # value FILE KEY
start() { rm -f $T/fx.log; xprop -root -remove _G4_OPEN 2>/dev/null; xprop -root -remove _G4_WALLPAPER 2>/dev/null; $S start "$@" > /dev/null; locate; }

general() {
	echo "== General (the accent and the icons, with the real g4-settingsd)"
	local i=$R/usr/share/icons d n
	rm -f $C/appearance
	# (the pretend system belongs to root, as a real one does)
	sudo -n mkdir -p "$i" $R/etc/gtk-3.0 && sudo -n chown "$ME" "$i" $R/etc/gtk-3.0 || { fail "no folder for the icons"; return; }
	printf '[Settings]\ngtk-theme-name=G4\ngtk-icon-theme-name=G4\n' > $R/etc/gtk-3.0/settings.ini
	for d in G4 G4-Dark G4-purple G4-Dark-purple; do mkdir -p "$i/$d"; echo "[Icon Theme]" > "$i/$d/index.theme"; done
	start general            # (this brings the screen up, which the daemon needs)
	XDG_CONFIG_HOME=$T/config G4_SETTINGS_ROOT=$R $T/build/g4-settingsd > $T/settingsd.log 2>&1 < /dev/null & d=$!
	sleep 1.5
	kill -0 $d 2>/dev/null || { fail "g4-settingsd: $(tail -2 $T/settingsd.log)"; return; }
	icons() { python3 -c 'import gi; gi.require_version("Gtk", "3.0"); from gi.repository import Gtk; print(Gtk.Settings.get_default().props.gtk_icon_theme_name)' 2>/dev/null; }
	button Dark 1; button Light 1
	[ "$(value $C/appearance mode)" = light ] && [ -z "$(value $C/appearance accent)" ] && pass "no accent in the file until one is chosen" || fail "accent before one is chosen: $(value $C/appearance accent)"
	button Purple 1
	[ "$(icons)" = G4-purple ] && pass "accent Purple: programs told of the icons G4-purple" || fail "accent Purple: icons $(icons)"
	[[ "$(root_prop _G4_APPEARANCE)" = "light accent=#"*" mode=light tint=purple" ]] && pass "and the Dock (_G4_APPEARANCE tint=purple)" || fail "_G4_APPEARANCE: $(root_prop _G4_APPEARANCE)"
	button Dark 1
	[ "$(icons)" = G4-Dark-purple ] && pass "Dark: G4-Dark-purple" || fail "Dark: icons $(icons)"
	button Green 1
	[ "$(icons)" = G4-Dark ] && pass "Green, whose icons aren't installed: G4-Dark" || fail "Green: icons $(icons)"
	n=$(python3 "$HERE/ui.py" g4-settings tree | grep -c 'Tint app icons')
	[ "$n" = 0 ] && pass "Tint app icons: not shown without the icons for it" || fail "Tint app icons shown without them"
	for d in G4-blue-apps G4-purple-apps; do mkdir -p "$i/$d"; echo "[Icon Theme]" > "$i/$d/index.theme"; done
	start general; button Light 1; button Purple 1
	[ "$(icons)" = G4-purple ] && pass "Tint app icons off to begin with" || fail "before the switch: icons $(icons)"
	check "Tint app icons" 1
	[ "$(icons)" = G4-purple-apps ] && [[ "$(root_prop _G4_APPEARANCE)" = *" tint=purple apps=1" ]] &&
		pass "Tint app icons on: G4-purple-apps, and apps=1 for the Dock" || fail "switched on: $(icons), $(root_prop _G4_APPEARANCE)"
	button Blue 1
	[ "$(icons)" = G4-blue-apps ] && pass "Blue with it on: G4-blue-apps" || fail "Blue: icons $(icons)"
	check "Tint app icons" 1
	[ "$(icons)" = G4 ] && [ "$(value $C/appearance tint-apps)" = no ] && pass "off again: G4" || fail "off again: $(icons)"
	shot general
	kill $d 2>/dev/null
}

desktop() {
	echo "== Desktop & Dock"
	rm -f $C/wallpaper $C/dock-size $C/dock-style $C/dock-place
	start desktop
	ui click "list item" AltiVec; sleep .4
	[ "$(cat $C/wallpaper 2>/dev/null)" = "$R/usr/share/g4linux/wallpapers/AltiVec.jpg" ] &&
		pass "wallpaper: ~/.config/g4linux/wallpaper names AltiVec.jpg" || fail "wallpaper file: $(cat $C/wallpaper 2>&1)"
	[ "$(root_prop _G4_WALLPAPER)" = "$R/usr/share/g4linux/wallpapers/AltiVec.jpg" ] &&
		pass "wallpaper: the menu bar asked to change it (_G4_WALLPAPER, as g4-shell --wallpaper)" || fail "_G4_WALLPAPER: $(root_prop _G4_WALLPAPER)"
	tab Dock; ui slide Size .765; sleep .8
	size=$(value $C/dock-size Size); mag=$(value $C/dock-size Magnify)
	[ -n "$size" ] && [ "$size" -ge 75 ] && [ "$size" -le 85 ] && [ "$mag" = $((size + 8)) ] &&
		pass "dock: Size=$size, Magnify=$mag (above the size, as g4-shell keeps it)" || fail "dock-size: Size=$size Magnify=$mag"
	[ "$(root_prop _G4_OPEN)" = dock ] && pass "dock: the menu bar told (_G4_OPEN dock)" || fail "_G4_OPEN: $(root_prop _G4_OPEN)"
	shot desktop
	check Magnification .8
	[ "$(value $C/dock-size Magnify)" = 0 ] && pass "magnification off: Magnify=0" || fail "Magnify: $(value $C/dock-size Magnify)"
	grep -q '^\[Dock\]' $C/dock-size && pass "dock-size is a [Dock] key file (g4-shell's load_dock_size)" || fail "no [Dock] group"
	# The edge of the screen it's at.
	rm -f $C/dock-place; xprop -root -remove _G4_OPEN; radio Right .8
	[ "$(value $C/dock-place Side)" = right ] && [ "$(root_prop _G4_OPEN)" = dock ] && pass "position Right: dock-place Side=right, the menu bar told" || fail "dock-place: $(cat $C/dock-place 2>&1), $(root_prop _G4_OPEN)"
	printf 'Kept=1\n' >> $C/dock-place; start desktop; tab Dock; shot dock-side; radio Left .8
	[ "$(value $C/dock-place Side)" = left ] && [ "$(value $C/dock-place Kept)" = 1 ] && pass "opened again and Left: Side=left, the file's other lines kept" || fail "dock-place: $(cat $C/dock-place)"
	xprop -root -remove _G4_OPEN; check "Hide the Dock automatically" .8
	[ "$(value $C/dock-place Hide)" = yes ] && [ "$(value $C/dock-place Side)" = left ] && [ "$(root_prop _G4_OPEN)" = dock ] && pass "hidden automatically: Hide=yes, still at the left, the menu bar told" || fail "dock-place: $(cat $C/dock-place), $(root_prop _G4_OPEN)"
	shot dock-hide; check "Hide the Dock automatically" .8; [ "$(value $C/dock-place Hide)" = no ] && pass "and off again: Hide=no" || fail "dock-place: $(cat $C/dock-place)"
	radio Bottom .8; [ "$(value $C/dock-place Side)" = bottom ] && pass "Bottom again: Side=bottom" || fail "dock-place: $(cat $C/dock-place)"
	# The Dock's programs kept ready: off to begin with, written where g4-shell reads it, and the menu bar told.
	rm -f $C/dock-ready; printf 'MemTotal: 1030000 kB\nMemAvailable: 800000 kB\n' > $T/meminfo; export G4_MEMINFO=$T/meminfo
	start desktop; tab Dock
	check "Keep the Dock's programs ready" .8
	[ "$(cat $C/dock-ready)" = on ] && [ "$(root_prop _G4_OPEN)" = ready ] && pass "programs kept ready: dock-ready on, the menu bar told" || fail "dock-ready: $(cat $C/dock-ready 2>&1), $(root_prop _G4_OPEN)"
	shot dock-ready
	start desktop; tab Dock; check "Keep the Dock's programs ready" .8
	[ "$(cat $C/dock-ready)" = off ] && pass "opened again it's on; clicked: off" || fail "dock-ready: $(cat $C/dock-ready 2>&1)"
	printf 'MemTotal: 640000 kB\nMemAvailable: 500000 kB\n' > $T/meminfo; rm $C/dock-ready
	start desktop; tab Dock; python3 "$HERE/ui.py" g4-settings click "check box" "Keep the Dock's programs ready" > /dev/null 2>&1; sleep .5
	[ ! -e $C/dock-ready ] && pass "a Mac with 640 MB: the switch is off and stays so" || fail "dock-ready written: $(cat $C/dock-ready)"
	shot dock-ready-small
	unset G4_MEMINFO; start desktop; tab Dock
	# The Dock's style: a stand-in g4-shell notes the SIGTERM that restarts the real one.
	rm -f $T/shell.log
	printf '#!/bin/bash\ntrap "echo term >> /tmp/g4s/shell.log; exit 0" TERM\nwhile :; do sleep 1 & wait $!; done\n' > $T/bin/g4-shell; chmod 755 $T/bin/g4-shell
	setsid $T/bin/g4-shell < /dev/null > /dev/null 2>&1 &
	sleep .5
	radio Classic 1; radio Modern 1      # (Modern is what it starts as)
	grep -qx 'Style=modern' $C/dock-style && grep -qx '\[Dock\]' $C/dock-style && pass "Dock style Modern: dock-style [Dock] Style=modern" || fail "dock-style: $(cat $C/dock-style 2>&1)"
	grep -q term $T/shell.log 2>/dev/null && pass "g4-shell ended, for the session to start it afresh with the new style" || fail "g4-shell not told"
	shot dock-style
	radio Classic 1
	grep -qx 'Style=classic' $C/dock-style && pass "Classic again: Style=classic" || fail "dock-style: $(cat $C/dock-style)"
	# The glass: dragged, the Dock is restarted once, when the slider's let go.
	rm -f $T/shell.log
	setsid $T/bin/g4-shell < /dev/null > /dev/null 2>&1 &
	sleep .5
	ui drag Glass .8 .1; sleep 1.2
	sh=$(value $C/dock-style Shade)
	[ -n "$sh" ] && [ "$sh" -le 15 ] && grep -qx 'Style=classic' $C/dock-style && pass "glass dragged light: Shade=$sh, the style kept" || fail "dock-style: $(cat $C/dock-style)"
	[ "$(grep -c term $T/shell.log 2>/dev/null)" = 1 ] && pass "the Dock restarted once for the whole drag" || fail "restarts: $(grep -c term $T/shell.log 2>/dev/null)"
	setsid $T/bin/g4-shell < /dev/null > /dev/null 2>&1 &
	sleep .3; key Right Right Right; sleep 1.5
	[ "$(value $C/dock-style Shade)" = $((sh + 3)) ] && [ "$(grep -c term $T/shell.log)" = 2 ] &&
		pass "three steps with the arrow keys: Shade=$((sh + 3)), one restart once they rest" || fail "keys: $(value $C/dock-style Shade), $(grep -c term $T/shell.log) restarts"
	shot dock-glass
	pkill -f "$T/bin/g4-shell"; rm -f $T/bin/g4-shell
}

effects() {
	echo "== Desktop Effects (a stand-in g4-compositor)"
	pkill -f "$T/bin/g4-compositor"; rm -f $C/effects $C/effects-on $C/no-effects
	start desktop
	setsid $T/bin/g4-compositor < /dev/null > /dev/null 2>&1 &
	sleep .5
	tab "Desktop Effects"
	check "Smooth effects"
	[ -e $C/effects-on ] && [ ! -e $C/no-effects ] && pass "smooth effects on: effects-on, no no-effects (g4-session starts it at login)" || fail "effects-on/no-effects"
	[ "$(grep -c started $T/fx.log)" = 1 ] && pass "the compositor already running: not started twice" || fail "started: $(cat $T/fx.log)"
	check "Wobbly windows"
	[ "$(tr '\n' ' ' < $C/effects)" = "shadows=0 fade=1 genie=1 cube=1 wobbly=1 " ] &&
		pass "wobbly windows: effects has all five keys, wobbly=1 and the others as they were" || fail "effects: $(cat $C/effects)"
	grep -q usr1 $T/fx.log && pass "the compositor told (SIGUSR1)" || fail "no SIGUSR1: $(cat $T/fx.log)"
	check "Window shadows"
	[ "$(value $C/effects shadows)" = 1 ] && [ "$(value $C/effects wobbly)" = 1 ] && pass "window shadows on: shadows=1, wobbly still 1" || fail "effects: $(cat $C/effects)"
	# How windows go into the Dock: kept with the effects, whichever of them is changed after it.
	tab Dock; radio "Scale effect" .8
	[ "$(value $C/effects scale)" = 1 ] && [ "$(value $C/effects genie)" = 1 ] && [ "$(value $C/effects wobbly)" = 1 ] && pass "minimise with Scale: scale=1, the others as they were" || fail "effects: $(tr '\n' ' ' < $C/effects)"
	shot dock-minimise; tab "Desktop Effects"; check "Wobbly windows"
	[ "$(value $C/effects scale)" = 1 ] && [ "$(value $C/effects wobbly)" = 0 ] && pass "another effect changed: still scale=1" || fail "effects: $(tr '\n' ' ' < $C/effects)"
	tab Dock; radio "Genie effect" .8
	grep -q scale $C/effects && fail "effects: $(tr '\n' ' ' < $C/effects)" || pass "the Genie again: the file as before"
	tab "Desktop Effects"
	shot effects
	check "Smooth effects" 1
	[ -e $C/no-effects ] && [ ! -e $C/effects-on ] && pass "smooth effects off: no-effects, effects-on gone" || fail "off files"
	grep -q term $T/fx.log && ! pgrep -f "$T/bin/g4-compositor" > /dev/null && pass "the compositor stopped (SIGTERM)" || fail "not stopped: $(cat $T/fx.log)"
	check "Smooth effects" 1
	[ "$(grep -c started $T/fx.log)" = 2 ] && pass "on again: the compositor started" || fail "not restarted: $(cat $T/fx.log)"
	pkill -f "$T/bin/g4-compositor"; sleep .3
	# One that leaves the desktop to X, as the real one does where OpenGL can't show a frame.
	cp $T/bin/g4-compositor $T/standin
	printf '#!/bin/bash\necho "declined $*" >> %s/fx.log\nprintf "code=test\\nwhy=a test reason\\n" > %s/effects-problem\nexit 1\n' $T $C > $T/bin/g4-compositor
	check "Smooth effects"; check "Smooth effects" 1; [ -e $C/no-effects ] || check "Smooth effects" 1     # (off, whatever it showed)
	rm -f $T/fx.log $C/effects-problem
	check "Smooth effects" 1.5; shot effects-declined
	[ "$(cat $T/fx.log)" = "declined --try" ] && pass "turned on: started with --try (asked for by hand)" || fail "started: $(cat $T/fx.log 2>&1)"
	[ -e $C/effects-on ] && pass "it declines: still wanted, for after an update (effects-on)" || fail "effects-on gone"
	check "Smooth effects" 1.5
	[ "$(grep -c declined $T/fx.log)" = 2 ] && pass "and the switch had gone back to off: one click tries again" || fail "tries: $(cat $T/fx.log)"
	mv $T/standin $T/bin/g4-compositor; rm -f $C/effects-problem
}
keyboard() {
	echo "== Keyboard & Trackpad"
	setxkbmap us; xset r rate 660 25; xset r on; rm -f $C/input
	start keyboard
	tab Layout; choose "Keyboard layout" "New Zealand"; sleep 1.5
	setxkbmap -query | grep -q '^layout: *nz$' && pass "layout New Zealand: X's keymap is nz (setxkbmap -query)" || fail "layout: $(setxkbmap -query | grep layout)"
	[ "$(value $C/input layout)" = nz-mac ] && pass "input: layout=nz-mac (g4-setup's name)" || fail "input: $(cat $C/input 2>&1)"
	tab Keyboard
	ui slide "Key repeat rate" .5; sleep .3; key End
	xset q | grep -q 'repeat rate:  50' && pass "key repeat fastest: 50 a second (xset q)" || fail "rate: $(xset q | grep 'repeat rate')"
	ui slide "Delay until repeat" .5; sleep .3; key End
	xset q | grep -q 'auto repeat delay:  200' && pass "delay shortest: 200 ms" || fail "delay: $(xset q | grep 'repeat delay')"
	[ "$(value $C/input repeat-rate)" = 50 ] && [ "$(value $C/input repeat-delay)" = 200 ] && [ "$(value $C/input repeat)" = yes ] &&
		pass "input: repeat=yes, repeat-delay=200, repeat-rate=50" || fail "input: $(cat $C/input)"
	shot keyboard
	ui slide "Key repeat rate" .5; sleep .3; key Home
	xset q | grep -q 'auto repeat:  off' && [ "$(value $C/input repeat)" = no ] && pass "key repeat Off: X's auto repeat off, repeat=no" || fail "off: $(xset q | grep 'auto repeat:')"
	head -1 $C/input | grep -q '^# Keyboard & Trackpad' && pass "input starts with its comment" || fail "header: $(head -1 $C/input)"
	sudo rm -f $R/ran
	tab Layout; button "Use at the Login Screen Too" 1.5
	[ "$(sudo tail -1 $R/ran 2>/dev/null)" = "g4-setup --keyboard nz-mac" ] && pass "Use at the Login Screen Too: helper ran g4-setup --keyboard nz-mac" ||
		fail "login layout: $(sudo cat $R/ran 2>&1)"
	shot keyboard-login
	xset r on; setxkbmap us
}

energy() {
	echo "== Energy Saver (the real g4-power, through pkexec)"
	sudo mkdir -p /etc/g4linux; printf 'adapter = automatic\nbattery = reduced\n' | sudo tee /etc/g4linux/energy > /dev/null
	sudo ln -sfn /etc/g4linux/energy $R/etc/g4linux/energy
	rm -f $C/lock
	start energy
	tab "On Battery"; radio Highest 2
	grep -q '^battery = highest' /etc/g4linux/energy && grep -q '^adapter = automatic' /etc/g4linux/energy &&
		pass "battery Highest: pkexec /usr/bin/g4-power --set battery highest wrote /etc/g4linux/energy" || fail "energy: $(cat /etc/g4linux/energy)"
	tab "On Power Adapter"; radio Reduced 2
	grep -q '^adapter = reduced' /etc/g4linux/energy && pass "adapter Reduced" || fail "energy: $(cat /etc/g4linux/energy)"
	shot energy
	tab Display; ui slide "Turn the display off after" .5; sleep .3; key End
	[ "$(value $C/lock display-sleep)" = 0 ] && pass "display off after Never: lock's display-sleep=0" || fail "display-sleep: $(value $C/lock display-sleep)"
	key Home Right Right Right
	[ "$(value $C/lock display-sleep)" = 5 ] && pass "display off after 5 minutes: display-sleep=5" || fail "display-sleep: $(value $C/lock display-sleep)"
	choose "Require the password" "After 5 seconds"
	[ "$(value $C/lock require-password)" = 5 ] && pass "require the password after 5 seconds: require-password=5" || fail "require-password: $(value $C/lock require-password)"
	head -2 $C/lock | grep -q 'g4-lock' && [ "$(grep -c '=' $C/lock)" = 2 ] &&
		pass "a new lock file: its comment and only the two settings changed (g4-lock's defaults for the rest)" || fail "lock: $(cat $C/lock)"
	shot energy-display
}

lock() {
	echo "== Lock Screen"
	rm -f $C/lock $T/g4-lock.log
	printf '#!/bin/sh\necho "g4-lock $*" >> /tmp/g4s/g4-lock.log\n' > $T/bin/g4-lock; chmod 755 $T/bin/g4-lock
	start lock
	sleep 2
	pid=$(pgrep -f "savers/drift --window 0x" | head -1)
	[ -n "$pid" ] && pass "preview: drift runs with --window (pid $pid)" || fail "no drift preview: $(pgrep -af drift)"
	[ -n "$pid" ] && [ "$(ps -o ni= -p $pid | tr -d ' ')" = 19 ] && [ "$(ps -o pgid= -p $pid | tr -d ' ')" = "$pid" ] &&
		pass "preview: at nice 19, in a process group of its own (as g4-lock runs savers)" || fail "nice/pgid: $(ps -o ni=,pgid= -p $pid)"
	win=$(tr '\0' '\n' < /proc/$pid/environ 2>/dev/null | sed -n 's/^G4_SAVER_WINDOW=//p')
	[ -n "$win" ] && xwininfo -id "$win" 2>/dev/null | grep -q 'Width: 240' && pass "preview: its window ($win) is the pane's 240 x 180" || fail "window: $win $(xwininfo -id $win 2>&1 | grep -E 'Width|Height')"
	shot lock-drift
	ui click label "Black screen"; sleep 1
	[ "$(value $C/lock saver)" = blank ] && pass "Black screen: saver=blank" || fail "saver: $(value $C/lock saver)"
	! pgrep -f "savers/drift --window" > /dev/null && pass "the preview's drift stopped" || fail "drift still running"
	ui click label "Spinning Cube"; sleep 2
	[ "$(value $C/lock saver)" = cube ] && pass "Spinning Cube: saver=cube" || fail "saver: $(value $C/lock saver)"
	shot lock-cube
	ui click label "Drifting Wallpaper"; sleep 1
	[ "$(value $C/lock saver)" = drift ] && pass "Drifting Wallpaper again: saver=drift" || fail "saver: $(value $C/lock saver)"
	choose "Start the screen saver" "After 5 minutes"
	[ "$(value $C/lock screen-saver)" = 5 ] && pass "start the screen saver after 5 minutes: screen-saver=5" || fail "screen-saver: $(value $C/lock screen-saver)"
	check "Show it on battery too"
	[ "$(value $C/lock saver-on-battery)" = yes ] && pass "on battery too: saver-on-battery=yes" || fail "saver-on-battery: $(value $C/lock saver-on-battery)"
	tab Lock; choose "Require the password" Never
	[ "$(value $C/lock require-password)" = never ] && pass "require the password Never: require-password=never" || fail "require-password: $(value $C/lock require-password)"
	check "Lock when the lid closes"
	[ "$(value $C/lock lock-on-lid)" = yes ] && pass "lock when the lid closes: lock-on-lid=yes" || fail "lock-on-lid: $(value $C/lock lock-on-lid)"
	button "Lock Screen Now" 1
	grep -qx "g4-lock --now" $T/g4-lock.log 2>/dev/null && pass "Lock Screen Now: g4-lock --now" || fail "lock now: $(cat $T/g4-lock.log 2>&1)"
	shot lock-lower
	# The settings g4-lock reads, and nothing else: its parser takes every line.
	[ "$(grep -v '^#' $C/lock | cut -d= -f1 | sort | tr '\n' ' ')" = "lock-on-lid require-password saver saver-on-battery screen-saver " ] &&
		pass "lock holds exactly the five settings changed" || fail "lock: $(cat $C/lock)"
	rm -f $T/bin/g4-lock
}

users() {
	echo "== Users & Login"
	rm -f $T/home/.face; sudo rm -f $R/ran $R/var/lib/g4linux/pictures/$ME.png
	start users
	ui click text "Full name"; sleep 1; key ctrl+a; type "Aroha Tester"; key Return
	within 10 last_ran "usermod -c Aroha Tester -- $ME" && pass "full name: helper ran usermod -c 'Aroha Tester' -- $ME" || fail "name: $(sudo cat $R/ran 2>&1)"
	tab Login
	check "Log in as" 1.5
	grep -qx "autologin=$ME" $R/etc/g4linux/login.conf && pass "log in automatically: login.conf autologin=$ME" || fail "autologin: $(grep autologin $R/etc/g4linux/login.conf)"
	shot users-auto
	check "Log in as" 1.5
	grep -qx "autologin=" $R/etc/g4linux/login.conf && pass "automatic login off: autologin=" || fail "autologin off: $(grep autologin $R/etc/g4linux/login.conf)"
	tab Account; button "Choose a Picture" 1.5
	shot users-chooser
	key ctrl+l; sleep .5; type "$R/usr/share/g4linux/wallpapers/tasman.jpg"; key Return
	within 15 test -s $T/home/.face; sleep .5
	size=$(python3 -c "import struct; d=open('$T/home/.face','rb').read(); print('%dx%d' % struct.unpack('>II', d[16:24]) if d[:8]==b'\x89PNG\r\n\x1a\n' else 'not a PNG')" 2>&1)
	[ "$size" = 256x256 ] && pass "picture: ~/.face, a 256 x 256 PNG cut from the middle (the lock screen's)" || fail "face: $size"
	sudo cmp -s $T/home/.face $R/var/lib/g4linux/pictures/$ME.png && pass "picture: the login window's copy, /var/lib/g4linux/pictures/$ME.png" || fail "login copy missing"
	shot users-picture
	ui click "drawing area" "Your picture"; sleep .8
	shot users-menu
	ui click "menu item" "Remove Picture"; sleep 1.5
	[ ! -e $T/home/.face ] && sudo test ! -e $R/var/lib/g4linux/pictures/$ME.png && pass "Remove Picture: ~/.face and the login window's copy gone" || fail "remove: $(ls -la $T/home/.face 2>&1)"
}

password() {
	echo "== Change Password (a stand-in passwd with pam_passwdqc's prompts)"
	export G4_SETTINGS_PASSWD=$HERE/settings-fake-passwd
	rm -f $T/passwd.log
	start users
	button "Change Password" 1
	entry() { ui click "password text" "$1"; sleep .2; key ctrl+a; type "$2"; }
	fill() { entry "Old password" "$1"; entry "New password" "$2"; entry Verify "$3"; key Return; sleep "${4:-2.5}"; }
	fill old-secret LongEnough1 Different1 .8
	shot password-mismatch
	[ ! -e $T/passwd.log ] && pass "new and verify differ: refused before passwd runs" || fail "passwd ran on a mismatch"
	fill old-secret short short
	shot password-weak
	[ ! -e $T/passwd.log ] && pass "a weak new password: passwd refused it (its second 'Enter new password:' stops it)" || fail "weak accepted: $(cat $T/passwd.log)"
	fill wrong-old LongEnough1 LongEnough1
	shot password-wrong
	[ ! -e $T/passwd.log ] && pass "the wrong current password: not changed" || fail "changed with the wrong old one"
	fill old-secret Tasman-27-ok Tasman-27-ok 3
	shot password-done
	[ "$(cat $T/passwd.log 2>/dev/null)" = "old-secret -> Tasman-27-ok" ] && pass "changed: passwd got the old one, then the new one twice" || fail "passwd.log: $(cat $T/passwd.log 2>&1)"
	key Return
	unset G4_SETTINGS_PASSWD
}

datetime() {
	echo "== Date & Time"
	rm -f $C/clock; sudo rm -f $R/ran $R/set-time
	start datetime
	tab Clock; check "Use a 24-hour clock" 1
	[ "$(value $C/clock 24-hour)" = yes ] && pass "24-hour clock: clock has 24-hour=yes" || fail "clock: $(cat $C/clock 2>&1)"
	[ "$(root_prop _G4_OPEN)" = clock ] && pass "the menu bar's clock told (_G4_OPEN clock)" || fail "_G4_OPEN: $(root_prop _G4_OPEN)"
	tab "Date & Time"; check "Set the date and time automatically" 1.5
	[ "$(sudo cat $R/ran 2>/dev/null | tr '\n' ';')" = "rc-update del chronyd default;" ] && [ ! -e $R/etc/runlevels/default/chronyd ] &&
		pass "network time off: chronyd out of the default runlevel" || fail "ntp: $(sudo cat $R/ran 2>&1)"
	shot datetime-manual
	button "Set…" 1.2      # (in the row that came)
	shot datetime-set
	key Return; sleep 1.5
	t=$(sudo cat $R/set-time 2>/dev/null); now=$(date +%s)
	[ -n "$t" ] && [ $((now - t)) -lt 120 ] && [ $((t - now)) -lt 120 ] && pass "Set… (as it was): set-time $t, within the minute" || fail "set-time: '$t' now $now"
	tab "Time Zone"; choose Region UTC; sleep 1.5
	[ "$(cat $R/etc/timezone)" = UTC ] && [ "$(readlink $R/etc/localtime)" = ../usr/share/zoneinfo/UTC ] && pass "region UTC: the time zone UTC" || fail "zone: $(cat $R/etc/timezone)"
	shot datetime-utc
	choose Region Pacific; choose "Closest city" Auckland 1.8
	[ "$(cat $R/etc/timezone)" = Pacific/Auckland ] && pass "Pacific, then Auckland" || fail "zone: $(cat $R/etc/timezone)"
	[ "$(sudo grep -c . $R/ran)" = 1 ] || true
	tab "Date & Time"; check "Set the date and time automatically" 1.5
	[ -e $R/etc/runlevels/default/chronyd ] && sudo grep -q "rc-service chronyd start" $R/ran && pass "network time on again: rc-update add, rc-service start" || fail "ntp on: $(sudo cat $R/ran)"
	shot datetime
}

wifi() {
	echo "== Wi-Fi and Software Update"
	start update
	ui click "toggle button" "Advanced"; sleep .6; button "Open the Software Update Window" 1
	[ "$(root_prop _G4_OPEN)" = update ] && pass "Software Update…: the menu bar's window (_G4_OPEN update)" || fail "_G4_OPEN: $(root_prop _G4_OPEN)"
	button "About This" 1
	[ "$(root_prop _G4_OPEN)" = about ] && pass "About This PowerBook…: _G4_OPEN about" || fail "_G4_OPEN: $(root_prop _G4_OPEN)"
	xprop -root -remove _G4_OPEN
	button "Show All" 1; button Wi-Fi 1
	[ "$(root_prop _G4_OPEN)" = wifi ] && pass "choosing Wi-Fi opens the menu bar's Wi-Fi window (_G4_OPEN wifi)" || fail "_G4_OPEN: $(root_prop _G4_OPEN)"
	xprop -root -remove _G4_OPEN
	button "Wi-Fi Settings"
	[ "$(root_prop _G4_OPEN)" = wifi ] && pass "Wi-Fi Settings…: _G4_OPEN wifi" || fail "_G4_OPEN: $(root_prop _G4_OPEN)"
}

network() {
	echo "== Network (an address by hand; whether it works is network-address.py's)"
	local d=$R/etc/dhcpcd.conf before i; before=$(cat $d)
	start network
	shot network-automatic
	choose "Gets its address" "By Hand"
	[ "$(ui state "push button" Apply 2> /dev/null; ui tree | grep -c "Subnet mask")" != 0 ] && pass "By Hand shows the address, mask, router and DNS" || fail "no fields"
	i=0
	for v in 192.168.1.20 255.255.255.0 192.168.7.1 "192.168.1.1, 1.1.1.1"; do
		i=$((i + 1)); set -- "IP address" "Subnet mask" Router "DNS servers"; ui focus text "${!i}"; key ctrl+a; type "$v"
	done
	button Apply 1; shot network-wrong
	[ "$(cat $d)" = "$before" ] && pass "a router in another network: nothing written" || fail "written: $(cat $d)"
	button OK 1
	ui focus text Router; key ctrl+a; type 192.168.1.1; button Apply
	within 10 grep -q '^static domain_name_servers=192.168.1.1 1.1.1.1$' $d; sleep 1; shot network-by-hand
	[ "$(sed -n '/^interface eth0$/,/^static dom/p' $d | xargs)" = "interface eth0 static ip_address=192.168.1.20/24 static routers=192.168.1.1 static domain_name_servers=192.168.1.1 1.1.1.1" ] &&
		pass "put right, then Apply: in dhcpcd.conf" || fail "dhcpcd.conf: $(cat $d)"
	start network; ui tree | grep -q "By Hand | Gets its address" && pass "By Hand still, after starting anew" || fail "not By Hand after starting anew"; shot network-again
	choose "Gets its address" "Automatically (DHCP)"; button Apply; within 10 sh -c "! grep -q eth0 $d"
	[ "$(cat $d)" = "$before" ] && pass "automatically again: dhcpcd.conf as it was" || fail "dhcpcd.conf: $(cat $d)"
}

access() {
	echo "== Accessibility (each control's line in ~/.config/g4linux/access, and what the real g4-settingsd makes of it)"
	local a=$C/access d c
	rm -f $a $C/appearance
	# (the module g4-settingsd names in every program: it has pop-ups fit text of another size)
	mkdir -p $T/gtk/modules && cp $T/build/libg4-appearance.so $T/gtk/modules/ || { fail "no libg4-appearance"; return; }
	local GTK_PATH=$T/gtk; export GTK_PATH
	start access
	XDG_CONFIG_HOME=$T/config G4_SETTINGS_ROOT=$R $T/build/g4-settingsd > $T/settingsd.log 2>&1 < /dev/null & d=$!
	sleep 1.5
	kill -0 $d 2>/dev/null || { fail "g4-settingsd: $(tail -2 $T/settingsd.log)"; return; }
	within 30 python3 "$HERE/ui.py" g4-settings at "combo box" "Text size" || { fail "the pane didn't show"; kill $d; return; }
	is() { [ "$(value $a "$1")" = "$2" ]; }
	says() { [[ " $(root_prop _G4_ACCESS) " = *" $1 "* ]]; }
	[ ! -e $a ] && [ -z "$(root_prop _G4_ACCESS)" ] && pass "opened: nothing written, nothing said" || fail "opened: $(cat $a 2>&1), $(root_prop _G4_ACCESS)"
	choose "Text size" "Larger (130%)"
	within 20 is text-size 130 && within 20 says text=130 && pass "Text size: the file, and every program told" || fail "text: $(cat $a), $(root_prop _G4_ACCESS)"
	choose "Pointer size" Large
	within 20 says pointer=48 && pass "Pointer size Large: 48" || fail "pointer: $(root_prop _G4_ACCESS)"
	choose "Pointer size" Standard; choose "Text size" Standard
	bare() { ! says text=130 && ! says pointer=48; }
	within 20 bare && pass "both Standard again" || fail "Standard: $(root_prop _G4_ACCESS)"
	check "Increase contrast"
	within 20 says contrast=1 && pass "Increase contrast" || fail "contrast: $(root_prop _G4_ACCESS)"
	check "Reduce motion"
	within 20 says motion=reduced && pass "Reduce motion" || fail "motion: $(root_prop _G4_ACCESS)"
	shot access
	check "Increase contrast"; check "Reduce motion"
	tab Keyboard
	for c in "Reach every control with Tab" "Sticky keys: press Shift, Control, Option and Command one at a time" \
		 "Slow keys: a key counts only when it's held" "Ignore the same key pressed again quickly"; do
		rm -f $T/was; cp $a $T/was 2>/dev/null; check "$c"
		changed() { ! cmp -s $a $T/was; }
		within 20 changed && pass "$c: written" || fail "$c: not written: $(cat $a)"
		check "$c"; sleep .5
	done
	unsaid() { [ -z "$(root_prop _G4_ACCESS)" ]; }
	within 20 unsaid && pass "all off again: nothing said" || fail "all off: $(root_prop _G4_ACCESS)"
	kill $d 2>/dev/null
}

search() {
	echo "== Show All, back and forward, search"
	start
	[ "$(title)" = "System Settings" ] && pass "opens at Show All" || fail "title: $(title)"
	shot home
	button Sound 1
	[ "$(title)" = Sound ] && pass "Sound's picture opens Sound in place" || fail "title: $(title)"
	button Back 1
	[ "$(title)" = "System Settings" ] && pass "Back: Show All again" || fail "back: $(title)"
	button Forward 1
	[ "$(title)" = Sound ] && pass "Forward: Sound again" || fail "forward: $(title)"
	button "Show All" 1
	[ "$(title)" = "System Settings" ] && pass "Show All button" || fail "show all: $(title)"
	ui click text Search; sleep .3; type bright; sleep .8
	shot search-bright
	key Return; sleep 1
	[ "$(title)" = Displays ] && pass "search 'bright', Return: Displays (its keywords have brightness)" || fail "search: $(title)"
	key ctrl+bracketleft; sleep .8
	[ "$(title)" = "System Settings" ] && pass "Command-[ goes back" || fail "cmd-[: $(title)"
	ui click text Search; sleep .3; key ctrl+a; type "time zone"; sleep .8
	shot search-timezone
	key Return; sleep 1
	[ "$(title)" = "Date & Time" ] && pass "search 'time zone': Date & Time" || fail "search: $(title)"
}

for s in ${@:-general desktop effects keyboard energy lock users password datetime wifi network access search}; do "$s"; done
$S stop > /dev/null
echo "== $ok passed, $bad failed"
[ $bad = 0 ]
