#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# In the VM: dock-side.sh [TREE]. The Dock at the left and at the right of the screen (~/.config/g4linux/dock-place), with a real
# pointer and keys: the room it leaves the windows, its icons in a column, enlarged into the screen, with their names, a menu, a
# folder and Launchpad beside it, the keyboard's way, a program and a file dropped on it, more icons than the screen is high, the
# change while everything's there, and a window shrinking into it sideways. On screens of 800 x 600, 1024 x 768 and 1920 x 1200,
# Light and Dark, Modern and Classic, with and without the effects. (TREE: another tree's shell. SHOT=FOLDER keeps the pictures.)
set -u; ROOT=$(cd "$(dirname "$0")/../.." && pwd); B=$(mktemp -d /var/tmp/dockside-b.XXXXXX) || exit 2; trap 'rm -rf --one-file-system "${B:?}"' EXIT
all=0 bad=0
yes() { "$@" && echo yes; }
one() ( # SIDE SIZE LOOK STYLE EFFECTS
	export OWN_SIZE=$2; . "$ROOT/scripts/tests/own-screen.sh"; . "$ROOT/scripts/tests/own-procs.sh"; . "$ROOT/scripts/tests/dock-lib.sh"
	own_folder dockside; trap 'comp_stop; own_end' EXIT
	dock_home; [ "$4" = modern ] || printf '[Dock]\nStyle=%s\n' "$4" > "$XDG_CONFIG_HOME/g4linux/dock-style"
	dock_place "$1"; own_screen; own_look "$3"; [ "$5" = no ] || dock_effects G4_EFFECTS_SLOW=8
	echo "$1 $2 $3 $4, effects: $5"; export G4_APPLICATIONS="$T/Applications"; dock_start "$B/new"; conf=$XDG_CONFIG_HOME/g4linux/dock.conf
	dock_window g4-mail Mail 160 90 300 200 ddeeff; mail=$WIN; dock_window visitor "A Visitor" 240 160 300 200 ffeedd; away; until_so 30 icon_there visitor; sleep 1.5; grab rest
	read -r ax ay aw ah _ < <(xprop -root _NET_WORKAREA | sed 's/.*= //; s/,//g')
	if [ "$1" = left ]; then room=$ax; ok "room for it at the left, and only there" "$(yes [ "$ax" -gt 30 ]) $((ax + aw)) $ay $ah" "yes $W 22 $((H - 22))"
	else room=$((W - aw)); ok "room for it at the right, and only there" "$(yes [ "$aw" -lt $((W - 30)) ]) $ax $ay $ah" "yes 0 22 $((H - 22))"; fi
	read -r mx my mw mh < <(icon_of g4-mail); read -r vx vy vw vh < <(icon_of visitor)
	ok "icons in a column, below the menu bar" "$(yes [ $((mx + mw / 2)) = $((vx + vw / 2)) ]) $(yes [ $((vy - my)) -ge "$mh" ]) $(yes [ "$my" -gt 22 ])" "yes yes yes"
	ok "at its edge" "$([ $1 = left ] && yes [ $((mx + mw)) -le "$room" ] || yes [ "$mx" -ge $((W - room)) ])" yes
	# Under the pointer
	along $((my + mh / 2 - 4)); sleep .4; along $((my + mh / 2)); sleep 1.5; grab large; strip=$((W / 3))x$((H - 22))+$([ $1 = left ] && echo 0 || echo $((W - W / 3)))+22
	read -r x y w h < <(where rest large "$strip"); echo "      enlarged: $w x $h at $x $y"
	ok "enlarged into the screen, its name beside it" "$(yes [ "$w" -gt $((room + 60)) ])" yes
	ok "over Mail" "$(grep 'dock: over' "$T/shell.log" | tail -1)" "dock: over Mail"
	ok "nothing at the foot of the screen" "$(differ rest large "$((W / 3))x60+$((W / 3))+$((H - 60))")" 0
	away; sleep 1.2; grab again; ok "and as it was once the pointer's gone" "$(differ rest again "${W}x$((H - 22))+0+22")" 0
	# From the first to the last
	: > "$T/shell.log"; for y in $(seq 26 10 $((H - 4))); do along "$y"; sleep .06; done; sleep .5; away; sleep 1
	n=$(grep 'dock: over' "$T/shell.log" | grep -v nothing | uniq); echo "      $(wc -l <<< "$n") icons on the way down"
	ok "Files is the first, the Trash the last" "$(head -1 <<< "$n"), $(tail -1 <<< "$n")" "dock: over Files, dock: over Trash"
	# The menu, the keyboard, a folder, Launchpad
	along $((my + mh / 2)); sleep 1.5; grab large; xdotool click 3; sleep 1; grab menu; read -r x y w h < <(where large menu "$((W - room - 60))x$((H - 22))+$([ $1 = left ] && echo $((room + 60)) || echo 0)+22"); echo "      menu: $w x $h at $x $y"
	ok "its menu's beside it" "$(yes [ "$w" -gt 60 ]) $(yes [ "$h" -gt 60 ])" "yes yes"; xdotool key Escape; sleep .5; away; sleep 1.2
	xdotool key ctrl+alt+d; sleep .6; grab key0; xdotool key Down; sleep .5; grab key1; xdotool key Down; sleep .5; grab key2; xdotool key Escape; sleep .6
	read -r _ y0 _ h0 < <(where key0 key1 "$strip"); read -r _ y1 _ h1 < <(where key1 key2 "$strip")
	ok "Down goes down it" "$(yes [ $((y1 + h1)) -gt $((y0 + h0)) ])" yes
	xdotool key ctrl+alt+d; sleep .5; xdotool key End; sleep .3; xdotool key Up; sleep .3; xdotool key Return; sleep 2; grab folder; xdotool key Escape; sleep .8
	read -r x y w h < <(where rest folder "$((W - room - 90))x$((H - 22))+$([ $1 = left ] && echo $((room + 90)) || echo 0)+22"); echo "      folder: $w x $h at $x $y"
	ok "End, Up and Return: a folder opens beside it" "$(yes [ "$w" -gt 30 ]) $(yes [ "$h" -gt 60 ])" "yes yes"
	xprop -root -f _G4_OPEN 8s -set _G4_OPEN launchpad; sleep 3; grab launchpad; xdotool key Escape; sleep 1.5
	ok "Launchpad takes the rest of the screen" "$(yes [ "$(differ rest launchpad "$((W - 2 * room - 40))x$((H - 22))+$((room + 20))+22")" -gt $((W * H / 2)) ])" yes
	icons=$((mw - 4))x$((mh - 4))+$((mx + 2))+$((my + 2)); ok "and leaves the Dock its place" "$(yes [ "$(differ rest launchpad "$icons")" -lt $((mw * mh / 2)) ])" yes
	# Dragged and dropped
	: > "$T/shell.log"
	mkdir -p "$T/Applications"; printf '[Desktop Entry]\nType=Application\nName=Kept\nExec=true\nIcon=text\n' > "$T/Applications/Kept.desktop"
	drag() { # FILE STOP [FROM]: that file dragged over the Dock, down from FROM, till the log says STOP, and dropped there
		local y; dock_file "$1" $((W / 2 - 100)) $((H / 2 - 60)); xdotool mousemove $((W / 2)) $((H / 2)); sleep .3; xdotool mousedown 1; sleep .2
		for y in 5 12 24 40; do xdotool mousemove $((W / 2 + y)) $((H / 2 + y)); sleep .1; done
		for ((y = $3; y < H - 6; y += 6)); do along "$y"; sleep .12; grep -q "$2" "$T/shell.log" && break; done; sleep .5; grab "drag-$4"; xdotool mouseup 1; sleep 1.5; away; kill $FILE_PID; until_so 5 file_gone; sleep .5
	}
	file_gone() { ! window_there afile; }
	drag "$T/Applications/Kept.desktop" 'a drop would be kept' $((my - 60)) program
	ok "a program dropped between two icons is kept there" "$(yes grep -q '^\[Kept\]' "$conf")" yes
	echo hello > "$HOME/Documents/Old thing.txt"; drag "$HOME/Documents/Old%20thing.txt" 'a drop would be the Trash' $((H / 2)) file
	grep 'dock: dropped' "$T/shell.log" | tail -1 | sed 's/^/      /'; ok "a file dropped on the Trash is in it" "$(yes [ ! -e "$HOME/Documents/Old thing.txt" ])" yes
	# A window into it, sideways
	if [ "$5" != no ]; then
		grab still; read -r mx my mw mh < <(icon_of visitor); gap=$([ $1 = left ] && echo "$((160 - room - 24))x$((H - 22))+$((room + 12))+22" || echo "$((W - room - 24 - 560))x$((H - 22))+560+22")
		for try in 1 2 3; do            # (on a busy machine no picture may be of the second it takes)
			xdotool windowminimize "$mail"; for i in 1 2 3 4 5 6 7 8 9; do sleep .12; grab "shrink$i"; done; sleep 3; grab gone; reached=
			for i in 1 2 3 4 5 6 7 8 9; do n=$(differ gone "shrink$i" "$gap"); [ "$n" -gt 300 ] && reached=$i; done
			[ -z "$reached" ] && [ $try -lt 3 ] || break; xdotool windowmap "$mail"; sleep 5
		done
		ok "minimised, it goes sideways into the Dock" "$(yes [ -n "$reached" ]) $(for i in 1 2 3 4 5 6 7 8 9; do differ gone "shrink$i" "$((W / 3))x40+$((W / 3))+$((H - 40))"; done | sort -n | tail -1)" "yes 0"
	fi
	# More programs than there's room for
	for i in $(seq 1 26); do "$T/dock-window" "extra$i" "Extra $i" $((200 + i * 4)) $((60 + i * 4)) 120 80 ccccff > /dev/null 2>&1 < /dev/null & own_started $!; done; until_so 30 window_there extra26; sleep 3; away; sleep 1; grab many
	small=999 low=0 high=999; for i in 1 9 17 26; do read -r _ y _ h < <(icon_of extra$i); [ "$h" -lt $small ] && small=$h; [ $((y + h)) -gt $low ] && low=$((y + h)); [ "$y" -lt $high ] && high=$y; done; echo "      with 26 more: icons of $((small + 10)), from $high to $low"
	ok "with 26 programs more they're all on the screen" "$(yes [ "$small" -gt 0 ]) $(yes [ $low -le $H ]) $(yes [ $high -gt 22 ])" "yes yes yes"
	# The other side, at once: a window over all the room follows
	xdotool windowactivate "$WIN"; dock_window zoomed "Zoomed" 300 200 300 200 ffffff; xprop -id "$WIN" -f _NET_WM_STATE 32a -set _NET_WM_STATE _NET_WM_STATE_MAXIMIZED_VERT > /dev/null 2>&1
	python3 - "$WIN" <<'PY'
import sys; from ctypes import *
x = CDLL('libX11.so.6'); x.XOpenDisplay.restype = c_void_p; x.XInternAtom.restype = c_ulong; x.XInternAtom.argtypes = [c_void_p, c_char_p, c_int]; x.XDefaultRootWindow.restype = c_ulong; x.XDefaultRootWindow.argtypes = [c_void_p]
class M(Structure): _fields_ = [('type', c_int), ('serial', c_ulong), ('send', c_int), ('d', c_void_p), ('w', c_ulong), ('t', c_ulong), ('f', c_int), ('l', c_long * 5), ('pad', c_long * 12)]
d = x.XOpenDisplay(None); a = lambda n: x.XInternAtom(d, n, 0); m = M(33, 0, 1, None, int(sys.argv[1]), a(b'_NET_WM_STATE'), 32)
m.l[0] = 1; m.l[1] = a(b'_NET_WM_STATE_MAXIMIZED_VERT'); m.l[2] = a(b'_NET_WM_STATE_MAXIMIZED_HORZ'); m.l[3] = 1
x.XSendEvent.argtypes = [c_void_p, c_ulong, c_int, c_long, c_void_p]; x.XSendEvent(d, x.XDefaultRootWindow(d), 0, 0x180000, byref(m)); x.XCloseDisplay.argtypes = [c_void_p]; x.XCloseDisplay(d)
PY
	sleep 1; read -r x0 _ w0 _ < <(place_of "$WIN"); other=$([ $1 = left ] && echo right || echo left); dock_place $other; sleep 2; grab other; read -r x1 _ w1 _ < <(place_of "$WIN"); echo "      a window over all the room: $x0 $w0, then $x1 $w1"
	if [ $other = right ]; then ok "the other side at once, its window with it" "$(yes [ "$x0" -gt 20 ]) $(yes [ "$x1" -le 2 ]) $(yes [ $((x1 + w1)) -lt $((W - 20)) ])" "yes yes yes"
	else ok "the other side at once, its window with it" "$(yes [ "$x0" -le 2 ]) $(yes [ "$x1" -gt 20 ]) $(yes [ $((x1 + w1)) -ge $((W - 2)) ])" "yes yes yes"; fi
	# A corner of the screen the Dock isn't at, with that window over it; and a film over everything
	corner=bottom-$1; printf '%s=launchpad\n' "$corner" > "$XDG_CONFIG_HOME/g4linux/hot-corners"; xprop -root -f _G4_OPEN 8s -set _G4_OPEN hotcorners; sleep 1; dock_window over "Over" 300 200 300 200 ffffff; xdotool windowsize "$WIN" $((W + 100)) $((H + 100)); xdotool windowmove "$WIN" -40 40; sleep 1; away; sleep .5; grab before
	if [ $1 = left ]; then xdotool mousemove 0 $((H - 1)); else xdotool mousemove $((W - 1)) $((H - 1)); fi; sleep 3; grab corner; away; xdotool key Escape; sleep 1.5
	ok "the hot corner under a window still opens Launchpad" "$(yes [ "$(differ before corner "$((W - 2 * room - 40))x$((H - 22))+$((room + 20))+22")" -gt $((W * H / 3)) ])" yes
	dock_window film Film 0 0 $W $H 102030 full; sleep 1; along 10; away; sleep 1; grab film; PLACE=$other; bar=60x$((H - 100))+$([ $other = left ] && echo 0 || echo $((W - 60)))+60
	xdotool mousemove $((W / 2)) $((H - 1)); sleep 1; grab foot; if [ $other = left ]; then xdotool mousemove 0 $((H / 2)); else xdotool mousemove $((W - 1)) $((H / 2)); fi; sleep 1.2; grab overfilm; away; sleep 1.5; grab film2
	ok "over a film the Dock comes at its own edge, not at the foot, and goes again" "$(differ film foot) $(yes [ "$(differ film overfilm "$bar")" -gt 6000 ]) $(differ film film2)" "0 yes 0"
	kill $WIN_PID; sleep 1
	dock_place bottom; sleep 2; grab bottom; read -r ax ay aw ah _ < <(xprop -root _NET_WORKAREA | sed 's/.*= //; s/,//g')
	ok "and at the bottom again" "$ax $aw $(yes [ $((ay + ah)) -lt $((H - 30)) ])" "0 $W yes"
	dock_window film2 Film 0 0 $W $H 102030 full; sleep 1; away; sleep 1; grab film3; xdotool mousemove $((W / 2)) $((H - 1)); sleep 1.2; grab overfilm3; away; sleep 1.5; grab film4
	ok "and over a film there" "$(yes [ "$(differ film3 overfilm3 "${W}x60+0+$((H - 60))")" -gt 6000 ]) $(differ film3 film4)" "yes 0"; kill $WIN_PID; sleep 1
	ok "the menu bar and Dock never stopped" "$(yes kill -0 $SHELL_PID)" yes
	exit $FAILED
)
with_wm() ( # From edge to edge with g4-wm there, which has a say in how large a window is: the Dock's own window each time
	export OWN_SIZE=1024x768; . "$ROOT/scripts/tests/own-screen.sh"; . "$ROOT/scripts/tests/dock-lib.sh"; own_folder dockwm; trap own_end EXIT; echo "from edge to edge, with g4-wm"
	mkdir "$T/src"; cp -r "$ROOT/apps" "$ROOT/shell" "$T/src/"; rm -f "$T/src/apps/wm/"*.o; nice make -s -C "$T/src/apps/wm" g4-wm CFLAGS=-O1 > "$T/wm-make.log" 2>&1 || { echo "build failed: g4-wm"; exit 2; }
	dock_home; dock_place bottom; own_screen; "$T/src/apps/wm/g4-wm" > "$T/wm.log" 2>&1 < /dev/null & own_started $!; sleep 1; dock_start "$B/new"
	size() { place_of "$(xdotool search --onlyvisible --name '^dock$' | head -1)"; }; first=$(size); is=; want=
	for p in left bottom right bottom left right bottom; do dock_place $p; sleep 1.5; read -r x y w h < <(size); case $p in left) q=$((x == 0 && y == 22 && w < W / 2 && h == H - 22)) ;; right) q=$((x + w == W && y == 22 && w < W / 2 && h == H - 22)) ;; *) q=$([ "$x $y $w $h" = "$first" ] && echo 1 || echo 0) ;; esac
		[ "$q" = 1 ] || echo "      $p: $w x $h at $x $y (at first: $first)"; is="$is $p $q" want="$want $p 1"; done
	ok "the Dock's window is as large as it should be at each" "$is" "$want"; exit $FAILED
)
( . "$ROOT/scripts/tests/own-screen.sh"; . "$ROOT/scripts/tests/dock-lib.sh"; dock_build "${1:-$ROOT}" "$B/new" ) || exit 2
[ -n "${ONLY:-}" ] || { all=1; with_wm < /dev/null || bad=1; }
while read -r p s l y e; do
	[ -n "$p" ] || continue
	NAME=$p-$s-$l-$y-$e- one $p $s $l $y $e < /dev/null; r=$?; all=$((all + 1)); [ $r = 0 ] || bad=$((bad + 1))
done <<< "${ONLY:-right 1024x768 light modern no
left 800x600 dark classic no
left 1024x768 light modern yes
right 1920x1200 dark modern yes}"
echo "$all screens, $bad with something wrong"; [ $bad = 0 ]
