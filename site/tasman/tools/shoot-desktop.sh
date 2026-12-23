#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The desktop itself for the launch page, at 2x: Minerale with windows open, the menu
# bar with a menu down, the Dock magnified, Launchpad, Search, All Windows and the cube.
# On the screen shots.sh makes, with g4-shell running ("shots.sh shell"), the 2x
# wallpaper ("shots.sh wall") and the sample home.
#   bin/forge run site/tasman/tools/shoot-desktop.sh [light|dark] [SHOT...]
set -u
. "$(dirname "$0")/repo.sh"; R=$REPO
SRC=${G4SITE_SRC:-$R}      # (the tree the programs come from: shots.sh)
S=$(cd "$(dirname "$0")" && pwd)/shots.sh
T=${G4SITE_TMP:-$HOME/work/site27/s1}
B=$T/build
H=${G4SITE_HOME:-$T/home/aroha}
OUT=${G4SITE_OUT:-$R/out/site27/shots/raw}
export DISPLAY=${G4SITE_DISPLAY:-:281}
MODE=${1:-light}; shift
s() { "$S" "$@"; }
wait_win() {
	for _ in $(seq 1 60); do
		xdotool search --onlyvisible --name "$1" > /dev/null 2>&1 && { sleep "${2:-2}"; return 0; }
		sleep .5
	done
	echo "no window '$1'"; return 1
}
shot() { s still "$OUT/$1-$MODE.png" ${2:-} ${3:-} ${4:-} ${5:-} && echo "$1-$MODE"; }
open_windows() {
	# Files on the photographs, Music's covers and a note: a desktop as people have it.
	# (Logical pixels on the 1024 x 768 desktop: Music low on the right, a note above it,
	# Files in front on the left; clear of the menu bar and the Dock.)
	s run $B/music/g4-music --library $H/Music --view albums; wait_win '^Music$' 4
	s place '^Music$' 580 372 424 300
	s run $B/notes/g4-notes; wait_win '^Notes$' 3
	s place '^Notes$' 500 320 488 48
	s run $B/files/g4-files --view icons $H/Pictures; wait_win '^Pictures$' 3
	s place '^Pictures$' 560 390 28 120
	sleep 3
}
close_windows() {
	for w in '^Pictures$' '^Notes$' '^Music$'; do s close "$w" > /dev/null; done
	sleep 1; for p in files/g4-files notes/g4-notes music/g4-music; do s stop $B/$p > /dev/null; done; sleep 1
}

[ ! -e /var/lib/g4-help/state ] || echo "shoot-desktop: a Help session is under way in this VM: its menu bar item shows"
if [ $MODE = dark ]; then
	# Dark, with the shell started again in it (the menu bar and the Dock), and the 2x wallpaper.
	s mode dark > /dev/null; sleep 6; s shell $T/wall2x/aoraki-dusk.jpg > /dev/null; s wall > /dev/null; sleep 2
fi
for what in "$@"; do
	case $what in
	hero)
		# The desktop itself, nothing open, Files in front (as after a click on the desktop):
		# the menu bar with Files' menus, the Dock and Aoraki at sunset. Files draws the desktop
		# (g4-files --daemon) from the root's picture: the 2x one (setroot), drawn 1:1 at scale 1
		# (no icons are on it: ~/Desktop empty, disks not shown, files.conf).
		s stop $B/files/g4-files > /dev/null; sleep 1
		printf '[Desktop]\nShow=true\nHardDisks=false\nExternalDisks=false\nDiscs=true\nServers=true\n' > $H/.config/g4linux/files.conf
		rm -f $H/Desktop/*
		$T/setroot $T/wall2x/aoraki-dusk.jpg
		s run env GDK_SCALE=1 $B/files/g4-files --daemon > /dev/null; sleep 10
		xdotool mousemove 700 600 click 1; sleep 2
		# (After the shell starts, the Dock makes its frosted glass from the wallpaper: give it time.)
		xdotool mousemove 1024 700; sleep 15; shot desktop-hero
		s stop $B/files/g4-files > /dev/null; sleep 1 ;;
	windows)
		open_windows; shot desktop-windows; close_windows ;;
	menubar)
		s run $B/files/g4-files --view list $H/Documents; wait_win '^Documents$' 3
		s place '^Documents$' 640 420 150 90; sleep 2
		# The File menu, down: the menu bar's second title (x in device pixels).
		xdotool mousemove 250 22 click 1; sleep 1.5
		shot menubar 0 0 1400 900
		xdotool key Escape; sleep .5; s close '^Documents$' > /dev/null; sleep 1 ;;
	dock)
		# The pointer over the Dock's middle: magnified (the Dock's own window, 2x), with the compositor: without it the
		# enlarged icons are cut out in steps.
		s glass > /dev/null || echo "no glass"
		xdotool mousemove 1024 1480; sleep 1; xdotool mousemove 1060 1484; sleep 1.5
		shot dock 224 1200 1600 336
		xdotool mousemove 1024 600; sleep 1; s noglass ;;
	launchpad)
		s x $B/shell2/g4-shell --open launchpad; sleep 4; shot launchpad
		xdotool key Escape; sleep 1.5 ;;
	search)
		s x $B/shell2/g4-shell --open search; sleep 1.5
		xdotool type --delay 80 'mineral'; sleep 2.5; shot search
		xdotool key Escape; sleep 1 ;;
	allwindows)
		# All Windows is the compositor's: started for this shot, and stopped after it.
		open_windows
		# (The desktop at the screen's own 2x size, named on the root, for the compositor to draw.)
		$T/setroot $T/wall2x/aoraki-dusk.jpg
		s glass > /dev/null || echo "no glass"
		xdotool key F9; sleep 4; shot allwindows; xdotool key F9; sleep 2
		s noglass; close_windows ;;
	shadows)
		# The same desktop of windows, with the compositor's shadows and round corners.
		open_windows
		# (The desktop at the screen's own 2x size, named on the root, for the compositor to draw.)
		$T/setroot $T/wall2x/aoraki-dusk.jpg
		s glass > /dev/null || echo "no glass"; xdotool mousemove 2044 760; sleep 1
		shot desktop-windows; s noglass; close_windows ;;
	*) echo "shoot-desktop: no shot $what" ;;
	esac
done
if [ $MODE = dark ]; then
	s mode light > /dev/null; sleep 6; s shell $T/wall2x/aoraki-dusk.jpg > /dev/null; s wall > /dev/null
fi
true
