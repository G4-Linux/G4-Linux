#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# In the VM: minimise-scale.sh [COMPOSITOR.C]. "Minimise windows using: Scale effect" (scale=1 in ~/.config/g4linux/effects): with the
# effects on and slowed, a window keeps its proportions all the way as it shrinks into its Dock icon and grows out of it again, with
# the Dock at the bottom, the left and the right; turned round half way; without it the Genie plays as ever; and nothing plays where
# windows don't shrink into the Dock (genie=0) or with Reduce Motion. What a frame of each draws is said, from the compositor's trace.
# (COMPOSITOR.C: another tree's. SHOT=FOLDER keeps the pictures.)
set -u; ROOT=$(cd "$(dirname "$0")/../.." && pwd); B=$(mktemp -d /var/tmp/minscale-b.XXXXXX) || exit 2; trap 'rm -rf --one-file-system "${B:?}"' EXIT
sed "s|/var/tmp/dock-test/trace|$B/trace|" "${1:-$ROOT/shell/g4-compositor.c}" > "$B/compositor.c"; touch "$B/trace"      # (its trace, for this one alone)
export COMPOSITOR=$B/compositor.c; all=0 bad=0
SLOW=${SLOW:-24}         # (times as slow as they are: the way down takes 7.2 s, up 6.7 and the Genie 11.5)
yes() { "$@" && echo yes; }
one() ( # SIDE SIZE LOOK
	export OWN_SIZE=$2; . "$ROOT/scripts/tests/own-screen.sh"; . "$ROOT/scripts/tests/own-procs.sh"; . "$ROOT/scripts/tests/dock-lib.sh"
	own_folder minscale; trap 'comp_stop; own_end' EXIT
	dock_home; dock_place "$1"; fx=$XDG_CONFIG_HOME/g4linux/effects; printf 'shadows=0\nfade=1\ngenie=1\ncube=1\nwobbly=0\nscale=1\n' > "$fx"
	own_screen; own_look "$3"; dock_effects G4_EFFECTS_SLOW=$SLOW; echo "$1 $2 $3"; dock_start "$B/new"
	dock_window g4-mail Mail 160 90 480 340 ddeeff; away; until_so 30 icon_there g4-mail; sleep 5; grab full
	read -r fx0 fy0 fw fh < <(xwininfo -id "$(xdotool search --onlyvisible --classname '^g4-mail$')" -tree | awk '/Parent window id/ {print $4}' | { read -r f; place_of "$f"; })
	read -r ix iy iw ih < <(icon_of g4-mail)
	# Pictures of it on its way, and of each the box it's in (against the picture without it): "MS X Y W H"
	watch_it() { # NAME UNTIL-MS
		local t0 t i=0; t0=$(date +%s%3N); rm -f "$T/$1"-*.png
		while t=$(($(date +%s%3N) - t0)); [ $t -lt "$2" ]; do i=$((i + 1)); own_shot "$T/$1-$(printf %02d $i).png"; done
	}
	boxes() { local f n; for f in "$T/$1"-??.png; do n=$(basename "$f" .png); echo "$n $(where gone "$n" "${W}x$((H - 22))+0+22")"; [ -z "${SHOT:-}" ] || cp "$f" "$SHOT/$NAME$n.png"; done; }
	# Those in which it's between the two sizes, and still the window's shape, to a few points; and how many aren't
	shaped() { python3 - "$fw" "$fh" "$1" <<'PY'
import sys
W, H, n = float(sys.argv[1]), float(sys.argv[2]), [l.split() for l in open(sys.argv[3])]
b = [tuple(map(int, l[1:])) for l in n if len(l) == 5]
mid = [q for q in b if 60 < q[2] < W * .93]                  # (at its smallest it's fading, and only some of it shows)
good = [q for q in mid if abs(q[3] - q[2] * H / W) < 8]
steps = all(x[2] >= y[2] - 2 for x, y in zip(mid, mid[1:])) or all(x[2] <= y[2] + 2 for x, y in zip(mid, mid[1:]))
print('unseen' if not mid else 'straight' if len(good) == len(mid) else 'bent', 'one way' if steps else 'back and forth', len(mid))
PY
	}
	cost() { grep -a ' frame: ' "$T/comp.log" | tail -n +"$1" | awk '/x[0-9]+( \(all\))? in/ {if (match($0, /[0-9]+x[0-9]+( \(all\))? in/)) {split(substr($0, RSTART, RLENGTH), a, /[x ]/); if (a[1] * a[2] > 3000) {n++; s += a[1] * a[2]}}} END {printf "%d frames, %.0f thousand pixels each", n, n ? s / n / 1000 : 0}'; }
	frames() { grep -ac ' frame: ' "$T/comp.log"; }
	xdotool windowminimize "$WIN"; sleep 9; grab gone; xdotool windowmap "$WIN"; sleep 9
	n=$(frames); xdotool windowminimize "$WIN"; watch_it down 7000; sleep 2.5; echo "      down: $(cost $((n + 1)))"
	boxes down > "$T/down.boxes"; set -- "$1" $(shaped "$T/down.boxes"); echo "      $5 pictures of it on its way"; ok "down: shrinking, in its own shape" "$2 $3 $4 $(yes [ "$5" -ge 2 ])" "straight one way yes"
	read -r _ x y w h < <(awk '$4 > 12 && $4 < 200' "$T/down.boxes" | tail -1); echo "      last seen: ${w:-} x ${h:-} at ${x:-} ${y:-}; its icon: $iw x $ih at $ix $iy"
	ok "  into its icon" "$(yes [ $(((${x:-0} + ${w:-0} / 2) - (ix + iw / 2))) -lt 90 ]) $(yes [ $(((${x:-0} + ${w:-0} / 2) - (ix + iw / 2))) -gt -90 ]) $(yes [ $(((${y:-0} + ${h:-0} / 2) - (iy + ih / 2))) -gt -90 ])" "yes yes yes"
	grab after; ok "  and gone: nothing left behind" "$(differ gone after "${W}x$((H - 22))+0+22")" 0
	n=$(frames); xdotool windowmap "$WIN"; watch_it up 6500; sleep 2.5; echo "      up: $(cost $((n + 1)))"
	boxes up > "$T/up.boxes"; set -- "$1" $(shaped "$T/up.boxes"); ok "up: growing, in its own shape" "$2 $3 $4 $(yes [ "$5" -ge 2 ])" "straight one way yes"; away; sleep .5; grab back; ok "  and there as it was" "$(yes [ "$(differ full back "${fw}x$fh+$fx0+$fy0")" -lt 200 ])" yes
	xdotool windowminimize "$WIN"; sleep 3; xdotool windowmap "$WIN"; sleep 9; grab turned; ok "turned round half way: there again" "$(yes [ "$(differ full turned "${fw}x$fh+$fx0+$fy0")" -lt 200 ])" yes
	# The Genie as ever; nothing; Reduce Motion
	setting() { printf 'shadows=0\nfade=1\ngenie=%s\ncube=1\nwobbly=0\n%s' "$1" "$2" > "$fx"; comp_signal USR1; sleep 1; }
	setting 1 ""; n=$(frames); xdotool windowminimize "$WIN"; watch_it genie 10000; sleep 4; echo "      the Genie: $(cost $((n + 1)))"; boxes genie > "$T/genie.boxes"; set -- "$1" $(shaped "$T/genie.boxes"); ok "without scale=1: the Genie, which bends it" "$2" bent
	xdotool windowmap "$WIN"; sleep 13; setting 0 $'scale=1\n'; xdotool windowminimize "$WIN"; sleep .7; grab none; ok "not into the Dock at all: gone at once" "$(differ gone none "${W}x$((H - 22))+0+22")" 0; xdotool windowmap "$WIN"; sleep 2
	xprop -root -f _G4_ACCESS 8u -set _G4_ACCESS 'motion=reduced'; setting 1 $'scale=1\n'; xdotool windowminimize "$WIN"; sleep .7; grab still; ok "Reduce Motion: gone at once" "$(differ gone still "${W}x$((H - 22))+0+22")" 0
	exit $FAILED
)
( . "$ROOT/scripts/tests/own-screen.sh"; . "$ROOT/scripts/tests/dock-lib.sh"; dock_build "$ROOT" "$B/new" ) || exit 2
while read -r p s l; do
	[ -n "$p" ] || continue
	NAME=$p-$s-$l- one $p $s $l < /dev/null; r=$?; all=$((all + 1)); [ $r = 0 ] || bad=$((bad + 1))
done <<< "${ONLY:-bottom 1024x768 light
right 1024x768 dark
left 1280x854 light}"
echo "$all screens, $bad with something wrong"; [ $bad = 0 ]
