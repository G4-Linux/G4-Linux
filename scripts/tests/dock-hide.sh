#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# In the VM: dock-hide.sh [TREE]. A Dock that hides (Hide=yes in ~/.config/g4linux/dock-place), with a real pointer and keys: gone
# as the desktop starts, and the windows have its room; back once the pointer has rested at its edge, not when it only passes, nor
# with a button held; there while a menu, a folder, the keyboard or Launchpad has it; gone again after; brought by a file dragged to
# the edge; never over a window that fills the screen; what's under the edge can be clicked; what a step of the slide costs, and
# that nothing's drawn and nothing wakes up while it's hidden; Reduce Motion; and turned off again. At each edge, Light and Dark,
# Modern and Classic, on screens of 800 x 600, 1024 x 768 and 1920 x 1200, with and without the effects.
# (TREE: another tree's shell. SHOT=FOLDER keeps the pictures.)
set -u; ROOT=$(cd "$(dirname "$0")/../.." && pwd); B=$(mktemp -d /var/tmp/dockhide-b.XXXXXX) || exit 2; trap 'rm -rf --one-file-system "${B:?}"' EXIT
all=0 bad=0
yes() { "$@" && echo yes; }
one() ( # SIDE SIZE LOOK STYLE EFFECTS
	export OWN_SIZE=$2; . "$ROOT/scripts/tests/own-screen.sh"; . "$ROOT/scripts/tests/own-procs.sh"; . "$ROOT/scripts/tests/dock-lib.sh"
	own_folder dockhide; trap 'comp_stop; own_end' EXIT; NAME=$1-$2-$4-
	dock_home; [ "$4" = modern ] || printf '[Dock]\nStyle=%s\n' "$4" > "$XDG_CONFIG_HOME/g4linux/dock-style"
	dock_place "$1" yes; own_screen; own_look "$3"; [ "$5" = no ] || dock_effects
	xdotool mousemove $((W / 2)) $((H / 2)); echo "$1 $2 $3 $4, effects: $5"; dock_start "$B/new"
	edge() { case $1 in left) xdotool mousemove 0 "$2" ;; right) xdotool mousemove $((W - 1)) "$2" ;; *) xdotool mousemove "$2" $((H - 1)) ;; esac; }
	# The strip the bar's in, and one of its points at the edge: in the middle of it, and beside it
	case $1 in left) strip=60x$((H - 22))+0+22 mid=$(((22 + H) / 2)) ;; right) strip=60x$((H - 22))+$((W - 60))+22 mid=$(((22 + H) / 2)) ;; *) strip=${W}x60+0+$((H - 60)) mid=$((W / 2)) ;; esac; end=$([ $1 = bottom ] && echo $W || echo $H)
	there() { grab "$1"; [ "$(differ bare "$1" "$strip")" -gt 8000 ] && echo there || echo hidden; }
	area() { xprop -root _NET_WORKAREA | sed 's/.*= //; s/,//g' | cut -d' ' -f1-4; }
	grab bare; dock_window under "Under" $((W / 2 - 200)) 80 400 300 ddeeff; under=$WIN
	ok "the windows have the whole screen, but for the menu bar" "$(area)" "0 22 $W $((H - 22))"
	xdotool windowunmap "$under"; sleep .5; grab bare
	# To the edge and back (two of the pictures have to be of one short moment: it's said how long after the pointer each was there)
	now() { date +%s%3N; }; late() { echo "      ($1: the picture was there $(($(date -r "$T/$1.png" +%s%3N) - t)) ms after the pointer)"; }
	t=$(now); edge $1 $mid; sleep .15; first=$(there early); late early; sleep 1.4; ok "at the edge: not at once, but it comes" "$first $(there out)" "hidden there"
	grep -a 'dock: came' "$T/shell.log" | tail -1 | sed 's/^/      /'
	along $mid; sleep 1.2; ok "it stays while the pointer's on it" "$(there on)" there
	t=$(now); away; sleep .2; a=$(there leaving); late leaving; sleep 1.6; ok "the pointer gone: a moment, and it goes" "$a $(there gone)" "there hidden"; ok "nothing's left of it" "$(differ bare gone "${W}x$((H - 22))+0+22")" 0
	grep -a 'dock: went' "$T/shell.log" | tail -1 | sed 's/^/      /'
	edge $1 $mid; sleep .12; away; sleep 1.2; ok "a pointer that only touches the edge doesn't bring it" "$(there touched)" hidden
	edge $1 60; sleep 1.5; a=$(there far); sleep 2; b=$(there far2); away; sleep 1.8; ok "beside the bar, at the edge: it comes, stays, and goes" "$a $b $(there far3)" "there there hidden"
	# What's under the edge
	dock_window atedge "At the edge" 300 120 300 300 eeffdd; case $1 in left) xdotool windowmove "$WIN" -40 120 ;; right) xdotool windowmove "$WIN" $((W - 260)) 120 ;; *) xdotool windowmove "$WIN" $((W / 2 - 150)) $((H - 260)) ;; esac
	sleep .7; read -r x y w h < <(place_of "$WIN")
	case $1 in left) q="0 $((y + 150))" ;; right) q="$((W - 1)) $((y + 150))" ;; *) q="$((W / 2)) $((H - 1))" ;; esac
	grab bare; xdotool mousemove $q; sleep .12; xdotool mousedown 1; sleep 1.3; a=$(there held); xdotool mouseup 1; away; sleep 1.2; echo "      $(cat "$T/window-atedge.log" | tr '\n' ';')"
	ok "a click at the edge goes to the window there, and holding it doesn't bring the Dock" "$(yes grep -q "screen ${q% *} ${q#* }" "$T/window-atedge.log") $a" "yes hidden"
	kill $WIN_PID; until_so 5 gone_window atedge; sleep .5; grab bare
	# Its menu, a folder, the keyboard, Launchpad
	edge $1 $mid; sleep 1.2; for ((p = mid; p > 60; p -= 7)); do along $p; sleep .1; grep -a 'dock: over' "$T/shell.log" | tail -1 | grep -q Mail && break; done; sleep .5; xdotool click 3; sleep .7; away; sleep 1.5
	a=$(there menu); xdotool key Escape; sleep 2; ok "with its menu open it stays, and goes after it" "$a $(there menu2)" "there hidden"
	xdotool key ctrl+alt+d; sleep .35; a=$(there keys); sleep 1.5; b=$(there keys2); xdotool key Escape; sleep 1.8; ok "for the keyboard it's there at once, and stays" "$a $b $(there keys3)" "there there hidden"
	xdotool key ctrl+alt+d; sleep .4; xdotool key End; sleep .2; xdotool key $([ $1 = bottom ] && echo Left || echo Up); sleep .2; xdotool key Return; sleep 2.2; a=$(there folder); xdotool key Escape; sleep 1.8; ok "with a folder open it stays" "$a $(there folder2)" "there hidden"
	xprop -root -f _G4_OPEN 8s -set _G4_OPEN launchpad; sleep 3; grab launchpad; xdotool key Escape; sleep 2.5; ok "Launchpad has it with it" "$(yes [ "$(differ bare launchpad "$strip")" -gt 8000 ]) $(there launchpad2)" "yes hidden"
	# A file dragged to the edge
	echo hello > "$HOME/Documents/Old thing.txt"; dock_file "$HOME/Documents/Old%20thing.txt" $((W / 2 - 100)) $((H / 2 - 60)); xdotool mousemove $((W / 2)) $((H / 2)); sleep .3; xdotool mousedown 1; sleep .2
	for p in 5 12 24 40; do xdotool mousemove $((W / 2 + p)) $((H / 2 + p)); sleep .1; done; edge $1 $((mid - 3)); sleep .1; edge $1 $mid; sleep 1.3; grab drag; a=$(yes [ "$(differ bare drag "$strip")" -gt 8000 ])
	for ((p = mid; p < end - 6; p += 7)); do along $p; sleep .12; grep -aq 'a drop would be the Trash' "$T/shell.log" && break; done; sleep .5; grab drag2; xdotool mouseup 1; sleep 1; away; kill $FILE_PID; sleep 2
	ok "a file dragged to the edge brings it, and the Trash takes it" "$a $(yes [ ! -e "$HOME/Documents/Old thing.txt" ]) $(there drag3)" "yes yes hidden"
	# While it's hidden: nothing drawn, nothing woken
	xdotool mousemove $((W / 2)) $((H / 2)); sleep 3; n=$(own_wakes $SHELL_PID 6); echo "      hidden and left alone: it woke up $n times in 6 s"; ok "hidden, it sleeps" "$(yes [ "$n" -le 14 ])" yes
	# A window that fills the screen
	dock_window film Film 0 0 $W $H 102030 full; film=$WIN_PID; sleep .5; grab film; edge $1 $mid; sleep 2; grab film2; ok "a film over the whole screen: it doesn't come" "$(differ film film2)" 0
	dock_window note Note 200 200 200 120 ffffff; edge $1 $mid; sleep 2; away; sleep 1; kill $WIN_PID; until_so 5 gone_window note; sleep 1
	n=$(grep -ac 'dock: came' "$T/shell.log"); xdotool mousemove $((W / 2)) $((H / 2)); sleep .3; edge $1 $mid; sleep 1.5; ok "nor once another window has been over it" "$(grep -ac 'dock: came' "$T/shell.log")" "$n"
	away; kill $film; until_so 5 gone_window film; sleep 1; edge $1 $mid; sleep 1.5; ok "the film over: it comes again" "$(there afterfilm)" there; away; sleep 1.8
	# Reduce Motion
	n=$(grep -ac 'dock: came' "$T/shell.log"); xprop -root -f _G4_ACCESS 8u -set _G4_ACCESS 'motion=reduced'; sleep .5; edge $1 $mid; sleep .75; a=$(there still); away; sleep .75; ok "Reduce Motion: there, and gone, without a slide" "$a $(there still2) $(grep -ac 'dock: came' "$T/shell.log")" "there hidden $n"; xprop -root -f _G4_ACCESS 8u -set _G4_ACCESS ''; sleep .3
	# Off again
	xdotool windowmap "$under"; dock_place "$1" no; sleep 2.5; ok "turned off: it's there, and has its room" "$(there off) $(yes [ "$(area)" != "0 22 $W $((H - 22))" ])" "there yes"
	dock_place "$1" yes; sleep .6; a=$(there shown); sleep 2.5; ok "turned on again: shown a moment, then it goes" "$a $(there hides) $(area)" "there hidden 0 22 $W $((H - 22))"
	ok "the menu bar and Dock never stopped" "$(yes kill -0 $SHELL_PID)" yes
	exit $FAILED
)
gone_window() { ! window_there "$1"; }
( . "$ROOT/scripts/tests/own-screen.sh"; . "$ROOT/scripts/tests/dock-lib.sh"; dock_build "${1:-$ROOT}" "$B/new" ) || exit 2
while read -r p s l y e; do
	[ -n "$p" ] || continue
	NAME=$p-$s-$l-$y-$e- one $p $s $l $y $e < /dev/null; r=$?; all=$((all + 1)); [ $r = 0 ] || bad=$((bad + 1))
done <<< "${ONLY:-bottom 1024x768 light modern no
right 800x600 dark classic no
left 1920x1200 light modern no
bottom 1024x768 dark classic yes
right 1024x768 light modern yes}"
echo "$all screens, $bad with something wrong"; [ $bad = 0 ]
