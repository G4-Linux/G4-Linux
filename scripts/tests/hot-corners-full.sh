#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# In the VM: hot-corners-full.sh [TREE]. A Hot Corner at the screen's foot that locks the screen, and what fills the screen: the
# pointer in the corner must do nothing over a film or a game, whether its window was born so, was made so later or never asked the
# window manager (an old game's); before and after them it locks. With the Dock at the bottom, as ever, at the side, and hidden: there
# it works under a zoomed window, too. (TREE: another tree's shell. What locks is a stand-in that writes a line.)
set -u; ROOT=$(cd "$(dirname "$0")/../.." && pwd); B=$(mktemp -d /var/tmp/hcfull-b.XXXXXX) || exit 2; trap 'rm -rf --one-file-system "${B:?}"' EXIT
one() ( # SIDE HIDE CORNER EFFECTS
	export OWN_SIZE=1024x768; . "$ROOT/scripts/tests/own-screen.sh"; . "$ROOT/scripts/tests/own-procs.sh"; . "$ROOT/scripts/tests/dock-lib.sh"
	own_folder hcfull; trap 'comp_stop; own_end' EXIT; echo "the Dock $1, hides: $2; $3; effects: $4"
	mkdir -p "$T/bin"; printf '#!/bin/sh\necho locked >> %s\n' "$T/lock.log" > "$T/bin/g4-lock"; chmod +x "$T/bin/g4-lock"; export PATH=$T/bin:$PATH; touch "$T/lock.log"
	dock_home; printf '%s=lock-screen\n' "$3" > "$XDG_CONFIG_HOME/g4linux/hot-corners"; dock_place "$1" "$2"; own_screen; [ "$4" = no ] || dock_effects; away; dock_start "$B/new"
	case $3 in bottom-left) cx=0 nx=120 ;; *) cx=$((W - 1)) nx=$((W - 120)) ;; esac
	reach() { : > "$T/lock.log"; xdotool mousemove $nx $((H - 80)); sleep .2; xdotool mousemove $cx $((H - 1)); sleep 1; away; sleep .8; [ -s "$T/lock.log" ] && echo locks || echo nothing; }
	fullscreen() { wmctrl -i -r "$WIN" -b "$1,fullscreen"; sleep 1; }
	ok "the desktop alone: it locks" "$(reach)" locks
	dock_window plain Plain 200 120 300 200 ddeeff; ok "a window open somewhere: it locks" "$(reach)" locks
	dock_window film Film 0 0 $W $H 102030 full; film=$WIN_PID; sleep 1; ok "over a film whose window was born full screen: nothing" "$(reach)" nothing
	dock_window note Note 300 200 200 120 ffffff; sleep .5; ok "nor with a small window over the film" "$(reach)" nothing; kill $WIN_PID; sleep .7; ok "nor once that has gone" "$(reach)" nothing
	kill $film; sleep 1; ok "the film over: it locks" "$(reach)" locks
	dock_window later Later 100 100 500 400 405060; sleep .5; fullscreen add; ok "over a window made full screen later: nothing" "$(reach)" nothing; fullscreen remove; ok "not full screen any more: it locks" "$(reach)" locks; kill $WIN_PID; sleep .5
	dock_window game Game 0 0 300 200 203040; game=$WIN_PID; "$T/dock-window" oldgame "Old Game" 0 0 $W $H 402010 cover > /dev/null 2>&1 < /dev/null & cover=$!; own_started $cover; sleep 1.5
	ok "over an old game that takes the screen without asking: nothing" "$(reach)" nothing; kill $game; sleep .7; ok "nor when a window goes under it" "$(reach)" nothing; kill $cover; sleep 1; ok "the game over: it locks" "$(reach)" locks
	if [ "$1$2" != bottomno ]; then dock_window zoomed Zoomed 200 120 300 200 eeffdd; wmctrl -i -r "$WIN" -b add,maximized_vert,maximized_horz; sleep 1; ok "under a zoomed window, which reaches the corner here: it locks" "$(reach)" locks; fi
	ok "the menu bar and Dock never stopped" "$(kill -0 $SHELL_PID && echo yes)" yes; exit $FAILED
)
all=0 bad=0
( . "$ROOT/scripts/tests/own-screen.sh"; . "$ROOT/scripts/tests/dock-lib.sh"; dock_build "${1:-$ROOT}" "$B/new" ) || exit 2
while read -r p h c e; do [ -n "$p" ] || continue; one $p $h $c $e < /dev/null; r=$?; all=$((all + 1)); [ $r = 0 ] || bad=$((bad + 1)); done <<< "${ONLY:-bottom no bottom-right no
bottom no bottom-left yes
left no bottom-right no
bottom yes bottom-right no
right yes bottom-left yes}"
echo "$all screens, $bad with something wrong"; [ $bad = 0 ]
