#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# In the VM: dock-hide-after.sh [TREE]. A Dock that hides, after things that end without a word to it: the screen locked from a Hot
# Corner on the Dock's own edge, and unlocked; something over the whole screen just as the pointer reached the edge, which goes or gets small; a program that's
# killed while something is dragged from it at the edge. The pointer still brings the Dock, and it still goes. And while it's hidden
# a picture of a window (Command-Shift-4, Space, a click) is of the window that's seen there. (TREE: another tree's shell.)
set -u; ROOT=$(cd "$(dirname "$0")/../.." && pwd); B=$(mktemp -d /var/tmp/dockafter-b.XXXXXX) || exit 2; trap 'rm -rf --one-file-system "${B:?}"' EXIT
one() ( # SIDE EFFECTS
	export OWN_SIZE=1024x768; . "$ROOT/scripts/tests/own-screen.sh"; . "$ROOT/scripts/tests/own-procs.sh"; . "$ROOT/scripts/tests/dock-lib.sh"
	own_folder dockafter; trap 'comp_stop; own_end' EXIT; echo "$1, effects: $2"
	case $1 in left) corner=bottom-left strip=60x640+0+40 near="6 390" edge="0 390" way="0,600 0,700 0,767" low="150 400" ;; right) corner=bottom-right strip=60x640+964+40 near="1017 390" edge="1023 390" way="1023,600 1023,700 1023,767" low="870 400" ;;
		*) corner=bottom-right strip=700x60+162+708 near="512 760" edge="512 767" way="900,767 960,767 1023,767" low="300 700" ;; esac
	mkdir -p "$T/bin" "$HOME/Pictures" "$HOME/Desktop"; dock_home; printf '%s=lock-screen\n' $corner > "$XDG_CONFIG_HOME/g4linux/hot-corners"
	printf '#!/bin/sh\necho locked >> %s/lock.log\nexec %s/dock-window lock Lock 0 0 1024 768 000000 cover 3000\n' "$T" "$T" > "$T/bin/g4-lock"; chmod +x "$T/bin/g4-lock"; export PATH=$T/bin:$PATH; touch "$T/lock.log"
	dock_place $1 yes; own_screen; [ "$2" = no ] || dock_effects; away; dock_start "$B/new"; dock_window under Under 300 200 300 200 ddeeff; under=$WIN; sleep 1; grab bare
	seen() { grab now; [ "$(differ bare now $strip)" -gt 6000 ] && echo there || echo hidden; }
	come() { xdotool mousemove $near; sleep .1; xdotool mousemove $edge; sleep 1.2; seen; }
	back() { away; sleep 1.8; seen; }
	ok "to begin with it comes and goes" "$(come) $(back)" "there hidden"
	for i in 1 2; do            # (a corner that has acted isn't ready again before it's been seen to be left: once more there and away)
		[ $i = 1 ] || { q=${way##* }; xdotool mousemove ${q/,/ }; sleep .3; away; sleep 2.2; }
		: > "$T/lock.log"; for q in $way; do xdotool mousemove ${q/,/ }; sleep .05; done; sleep 1.5; away; sleep 4; ok "locked from the corner along its edge, and unlocked: it comes and goes" "$(tail -1 "$T/lock.log") $(come) $(back)" "locked there hidden"; done
	xdotool mousemove $near; sleep .1; xdotool mousemove $edge; sleep .1; { "$T/dock-window" flash Flash 0 0 1024 768 000000 cover 2000 > /dev/null 2>&1; } 2> /dev/null; away; sleep 1
	ok "something over all the screen just as the pointer reached the edge: it comes and goes after it" "$(come) $(back)" "there hidden"
	xdotool mousemove $near; sleep .1; xdotool mousemove $edge; sleep .1; "$T/dock-window" shrinks Shrinks 0 0 1024 768 000000 cover > /dev/null 2>&1 < /dev/null & c=$!; own_started $c; until_so 10 window_there shrinks; sleep 1; away; sleep .5
	xdotool search --classname '^shrinks$' windowmove 400 100 windowsize 200 200; sleep 1; ok "it gets small instead of going: it comes and goes, too" "$(come) $(back)" "there hidden"; kill $c; sleep .5
	echo hello > "$HOME/Documents/x.txt"; dock_file "$HOME/Documents/x.txt" 400 300; xdotool mousemove 480 350; sleep .3; xdotool mousedown 1; sleep .2
	for p in 5 12 24 40; do xdotool mousemove $((480 + p)) $((350 + p)); sleep .1; done; xdotool mousemove $near; sleep .1; xdotool mousemove $edge; sleep 1.2; a=$(seen); kill -9 $FILE_PID; sleep .2; xdotool mouseup 1; sleep .3; away; sleep 2.5
	ok "what's dragged brings it; its program killed there: it goes" "$a $(seen)" "there hidden"; ok "and it comes and goes" "$(come) $(back)" "there hidden"
	xdotool windowclose "$under" 2>/dev/null; dock_window big Big 5 60 1000 690 ddeeff; sleep 1; away; sleep .5; touch "$T/before"; xdotool key super+shift+4; sleep 1; xdotool key space; sleep .5; xdotool mousemove $((W / 2)) $((H / 2 + 10)); sleep .4; xdotool mousemove $low; sleep .8; xdotool click 1; sleep 3
	f=$(find "$HOME" -name '*.png' -newer "$T/before" | head -1); read -r pw ph < <(identify -format '%w %h' "$f" 2>/dev/null); echo "      the picture: ${pw:-none} x ${ph:-none}"
	ok "a picture of the window that's seen where the Dock hides" "$([ "${pw:-0}" -ge 1000 ] && [ "${ph:-0}" -ge 690 ] && [ "$ph" -le 800 ] && echo yes)" yes
	ok "the menu bar and Dock never stopped" "$(kill -0 $SHELL_PID && echo yes)" yes; exit $FAILED
)
all=0 bad=0
( . "$ROOT/scripts/tests/own-screen.sh"; . "$ROOT/scripts/tests/dock-lib.sh"; dock_build "${1:-$ROOT}" "$B/new" ) || exit 2
while read -r p e; do [ -n "$p" ] || continue; one $p $e < /dev/null; r=$?; all=$((all + 1)); [ $r = 0 ] || bad=$((bad + 1)); done <<< "${ONLY:-bottom no
right yes
left no}"
echo "$all screens, $bad with something wrong"; [ $bad = 0 ]
