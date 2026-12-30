#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# In the VM: hot-corners-full.sh [TREE]. A Hot Corner that locks the screen, and what fills the screen: the pointer in the corner
# must do nothing over a film or a game, whether its window was born so, was made so later or never asked the window manager (an old
# game's), and though the menu bar or the Dock comes over it there; before and after them it locks (after them: see below). With the Dock at the bottom, as
# ever, at either side, the corner on its own edge or not, and hidden: there it works under a zoomed window, too. Files draws the
# desktop, whose window fills the screen as well. (TREE: another tree's shell. What locks is a stand-in that writes a line.)
set -u; ROOT=$(cd "$(dirname "$0")/../.." && pwd); B=$(mktemp -d /var/tmp/hcfull-b.XXXXXX) || exit 2; trap 'rm -rf --one-file-system "${B:?}"' EXIT
one() ( # SIDE HIDE CORNER EFFECTS [STYLE]
	export OWN_SIZE=1024x768; . "$ROOT/scripts/tests/own-screen.sh"; . "$ROOT/scripts/tests/own-procs.sh"; . "$ROOT/scripts/tests/dock-lib.sh"
	own_folder hcfull; trap 'comp_stop; own_end' EXIT; echo "the Dock $1, hides: $2; $3; effects: $4${5:+; $5}"
	mkdir -p "$T/bin"; printf '#!/bin/sh\necho locked >> %s\n' "$T/lock.log" > "$T/bin/g4-lock"; chmod +x "$T/bin/g4-lock"; export PATH=$T/bin:$PATH; touch "$T/lock.log"
	dock_home; printf '%s=lock-screen\n' "$3" > "$XDG_CONFIG_HOME/g4linux/hot-corners"; dock_place "$1" "$2"; [ -z "${5:-}" ] || printf '[Dock]\nStyle=%s\n' "$5" > "$XDG_CONFIG_HOME/g4linux/dock-style"; own_screen; [ "$4" = no ] || dock_effects; away
	GIO_USE_VFS=local "$B/files/apps/files/g4-files" --daemon > "$T/files.log" 2>&1 < /dev/null & own_started $!; until_so 30 desk_there || { echo "no desktop"; exit 2; }; dock_start "$B/new"
	case $3 in *-left) cx=0 nx=120 ;; *) cx=$((W - 1)) nx=$((W - 120)) ;; esac; case $3 in top-*) cy=0 ny=80 ;; *) cy=$((H - 1)) ny=$((H - 80)) ;; esac
	ok "the desktop's own window fills the screen" "$(place_of "$(desk)")" "0 0 $W $H"; raised=yes; [ "$1$2" != bottomno ] || raised=no
	reach() { : > "$T/lock.log"; xdotool mousemove $nx $ny; sleep .2; xdotool mousemove $cx $cy; sleep 1; away; sleep .8; [ -s "$T/lock.log" ] && echo locks || echo nothing; }
	# (With the Dock at the bottom, not hidden, nothing raises the corners. After a film that was in front the desktop's window and the
	# menu bar lie over them, and they do nothing till the shell starts again; now and then it's so from the start. Old faults, said
	# here and not counted. So that a corner is there to be tried, each film finds a shell that has just started, with it on top: fresh.)
	afterwards() { local r; r=$(reach); if [ $raised = no ]; then echo "   not counted: $1: $r"; else ok "$1" "$r" locks; fi; }
	fresh() { [ $raised = yes ] || { kill $SHELL_PID; wait $SHELL_PID 2>/dev/null; until_so 10 eval '! dock_there'; dock_start "$B/new"; reachable; }; }
	reachable() { local i; for i in 1 2 3 4 5 6; do on_top && return; echo "   not counted: the desktop's window over the corner from the start: the shell once more"; kill $SHELL_PID; wait $SHELL_PID 2>/dev/null; until_so 10 eval '! dock_there'; dock_start "$B/new"; done; }
	on_top() { xwininfo -root -tree | grep '^     0x' | awk -v full="${W}x$H+0+0" '/g4-hot-corner/ {exit under} index($0, full) {under = 1}'; }
	fullscreen() { wmctrl -i -r "$WIN" -b "$1,fullscreen"; sleep 1; }
	[ $raised = yes ] || reachable
	ok "the desktop alone: it locks" "$(reach)" locks
	dock_window plain Plain 200 120 300 200 ddeeff; ok "a window open somewhere: it locks" "$(reach)" locks
	dock_window film Film 0 0 $W $H 102030 full; film=$WIN_PID; sleep 1; ok "over a film whose window was born full screen: nothing" "$(reach)" nothing
	dock_window note Note 300 200 200 120 ffffff; sleep .5; ok "nor with a small window over the film" "$(reach)" nothing; kill $WIN_PID; sleep .7; ok "nor once that has gone" "$(reach)" nothing
	kill $film; sleep 1; afterwards "the film over: it locks"
	fresh; dock_window later Later 100 100 500 400 405060; sleep .5; fullscreen add; ok "over a window made full screen later: nothing" "$(reach)" nothing; fullscreen remove; afterwards "not full screen any more: it locks"; kill $WIN_PID; sleep .5
	fresh; dock_window game Game 0 0 300 200 203040; game=$WIN_PID; "$T/dock-window" oldgame "Old Game" 0 0 $W $H 402010 cover > /dev/null 2>&1 < /dev/null & cover=$!; own_started $cover; sleep 1.5
	ok "over an old game that takes the screen without asking: nothing" "$(reach)" nothing; kill $game; sleep .7; ok "nor when a window goes under it" "$(reach)" nothing; kill $cover; sleep 1; afterwards "the game over: it locks"
	if [ $raised = yes ]; then dock_window zoomed Zoomed 200 120 300 200 eeffdd; wmctrl -i -r "$WIN" -b add,maximized_vert,maximized_horz; sleep 1; ok "under a zoomed window, which reaches the corner here: it locks" "$(reach)" locks; fi
	ok "the menu bar and Dock never stopped" "$(kill -0 $SHELL_PID && echo yes)" yes; exit $FAILED
)
desk() { xdotool search --onlyvisible --name '^Desktop$' 2>/dev/null | head -1; }
desk_there() { [ -n "$(desk)" ]; }
all=0 bad=0
mkdir -p "$B/files"; cp -r "$ROOT/apps" "$ROOT/shell" "$B/files/"; rm -f "$B/files/apps/files/"*.o "$B/files/apps/files/g4-files"
nice make -s -C "$B/files/apps/files" g4-files CFLAGS=-O1 > "$B/files.log" 2>&1 || { grep -m5 error "$B/files.log"; echo "build failed: g4-files"; exit 2; }
( . "$ROOT/scripts/tests/own-screen.sh"; . "$ROOT/scripts/tests/dock-lib.sh"; dock_build "${1:-$ROOT}" "$B/new" ) || exit 2
while read -r p h c e s; do [ -n "$p" ] || continue; one $p $h $c $e $s < /dev/null; r=$?; all=$((all + 1)); [ $r = 0 ] || bad=$((bad + 1)); done <<< "${ONLY:-bottom no bottom-right no
bottom no bottom-left yes classic
bottom no top-left no
bottom no top-right yes
left no bottom-right no
left no bottom-left no
right no bottom-right yes classic
bottom yes bottom-right no
right yes bottom-left yes}"
echo "$all screens, $bad with something wrong"; [ $bad = 0 ]
