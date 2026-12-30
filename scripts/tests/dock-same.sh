#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# In the VM: dock-same.sh COMMIT [FOLDER]. The Dock at the bottom, as it is with no settings of its own, against that commit's: the
# same screen, picture for picture, at rest, enlarged under the pointer, with a menu, by keyboard, with a folder open and with
# Launchpad; Light and Dark, Modern and Classic, on screens of 800 x 600, 1024 x 768 and 1920 x 1200, and with the effects.
# (FOLDER: that commit's tree, where git can't be asked. SHOT=FOLDER keeps the pictures.)
[ $# -gt 0 ] || { sed -n '3,6p' "$0" | sed 's/^# //'; exit 2; }
set -u; ROOT=$(cd "$(dirname "$0")/../.." && pwd); B=$(mktemp -d /var/tmp/docksame-b.XXXXXX) || exit 2
if [ -n "${2:-}" ]; then TREE=$2; else TREE=$B/tree; mkdir -p "$TREE"; git -C "$ROOT" archive "$1" shell | tar x -C "$TREE" || { echo "no such commit here"; exit 2; }; fi
all=0 bad=0
one() ( # SIZE LOOK STYLE EFFECTS
	export OWN_SIZE=$1; . "$ROOT/scripts/tests/own-screen.sh"; . "$ROOT/scripts/tests/own-procs.sh"; . "$ROOT/scripts/tests/dock-lib.sh"
	own_folder docksame; trap 'comp_stop; own_end' EXIT
	dock_home; [ "$3" = modern ] || printf '[Dock]\nStyle=%s\n' "$3" > "$XDG_CONFIG_HOME/g4linux/dock-style"
	own_screen; own_look "$2"; [ "$4" = no ] || dock_effects
	dock_window g4-mail Mail 60 90 300 200 ddeeff; dock_window visitor "A Visitor" 140 160 300 200 ffeedd; away
	for t in was now; do
		dock_start "$B/$t"; mid=$((W / 2))
		away; sleep 1; grab $t-rest
		along $((mid - 90)); sleep .3; along $((mid - 86)); sleep 1.5; grab $t-large
		along $((mid + 200)); sleep .3; along $((mid + 206)); sleep 1.5; grab $t-large2
		xdotool click 3; sleep 1; grab $t-menu; xdotool key Escape; sleep .5; away; sleep 1.5
		xdotool key ctrl+alt+d; sleep .5; xdotool key Right; sleep .2; xdotool key Right; sleep 1; grab $t-keys; xdotool key Escape; sleep .5
		for ((x = mid; x < W - 40; x += 6)); do along "$x"; sleep .12; grep 'dock: over' "$T/shell.log" | tail -1 | grep -q Downloads && break; done; sleep 1; xdotool click 1; sleep .5; away; sleep 1.5; grab $t-folder; xdotool key Escape; sleep .5
		xprop -root -f _G4_OPEN 8s -set _G4_OPEN launchpad; sleep 3; grab $t-launchpad; xdotool key Escape; sleep 1
		xprop -root _NET_WORKAREA > "$T/$t-area"; xprop -id "$WIN" _NET_WM_ICON_GEOMETRY >> "$T/$t-area"
		kill $SHELL_PID; wait $SHELL_PID 2>/dev/null; SHELL_PID=; sleep 1
	done
	echo "$1 $2 $3, effects: $4"
	ok "the work area, and where a window goes" "$(cat "$T/now-area")" "$(cat "$T/was-area")"
	for p in rest large large2 menu keys folder launchpad; do ok "$p" "$(differ was-$p now-$p "${W}x$((H - 22))+0+22")" 0; done     # (below the menu bar: its clock goes on)
	ok "the pointer enlarges the icons" "$([ "$(differ now-rest now-large)" -gt 2000 ] && echo yes)" yes
	ok "a folder opens" "$([ "$(differ now-rest now-folder)" -gt 2000 ] && echo yes)" yes
	ok "Launchpad opens" "$([ "$(differ now-rest now-launchpad)" -gt 90000 ] && echo yes)" yes
	exit $FAILED
)
trap 'rm -rf --one-file-system "${B:?}"' EXIT
( . "$ROOT/scripts/tests/own-screen.sh"; . "$ROOT/scripts/tests/dock-lib.sh"; dock_build "$TREE" "$B/was"; dock_build "$ROOT" "$B/now" ) || exit 2
while read -r s l y e; do
	[ -n "$s" ] || continue
	NAME=$s-$l-$y-$e- one $s $l $y $e < /dev/null; r=$?; all=$((all + 1)); [ $r = 0 ] || bad=$((bad + 1))
done <<< "${ONLY:-1024x768 light modern no
1024x768 dark classic no
800x600 dark modern no
1920x1200 light classic no
1024x768 light modern yes
1920x1200 dark modern yes}"
echo "$all screens, $bad with something else"; [ $bad = 0 ]
