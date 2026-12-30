#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A window kept ready (_G4_WAITING), as it comes, with g4-compositor: it fades in where it stays, and nothing else is ever on
# the screen: no flash, no picture from before, not a part of it at another place. Every picture that the compositor puts on
# the screen is looked at (ready-fade.c keeps them), light and dark: a plain window that was red as it was made and has been
# drawn again since, and whose place is another by then; then Text in the Dock, by a click.
# In the build VM (the processor draws; a refresh by the clock, sixty times a second), four minutes:
#   scripts/tests/ready-fade.sh
set -u; ROOT=$(cd "$(dirname "$0")/../.." && pwd); . "$ROOT/scripts/tests/own-screen.sh"; . "$ROOT/scripts/tests/ready-lib.sh"; . "$ROOT/scripts/tests/own-procs.sh"
own_folder rfade; trap 'comp_stop; own_end' EXIT; export GIO_USE_VFS=local
sed 's/if (strstr(renderer, "softpipe") || strstr(renderer, "llvmpipe"))/if (0)/' "${COMPOSITOR:-$ROOT/shell/g4-compositor.c}" > "$T/c.c"; patient "$T/c.c"
gcc -O2 -std=gnu11 -o "$T/g4-compositor" "$T/c.c" $(pkg-config --cflags --libs gl x11 xcomposite xdamage xfixes xext cairo) -lm 2> "$T/cc.log" || { grep error "$T/cc.log"; exit 2; }
gcc -O2 -shared -fPIC -o "$T/fade.so" "$ROOT/scripts/tests/ready-fade.c" -ldl -lX11 || exit 2
gcc -O2 -o "$T/firstframes" "$ROOT/scripts/tests/firstframes.c" -lX11 || exit 2
ready_limit; ready_build text; ready_shell; ready_dock Text:text; how; mem; echo on > "$C/dock-ready"; own_screen
export FADE_OUT=$T/out; mkdir "$T/out"; LOOK="python3 $ROOT/scripts/tests/ready-fade.py"
convert -size 1024x768 gradient:'#f4f0e6-#b8cfe0' -depth 8 "$T/light.ppm"; convert -size 1024x768 gradient:'#101418-#3a2c48' -depth 8 "$T/dark.ppm"
compositor() { comp_stop; G4_EFFECTS_SLOW=${1:-1} G4_FAKE_REFRESH=60 LD_PRELOAD=$T/fade.so setsid "$T/g4-compositor" --debug 2> "$T/comp.log" & COMP=$!; comp_up "$T/comp.log" || { echo "the compositor didn't start: $(tail -1 "$T/comp.log")"; exit 2; }; }
rect() { xwininfo -frame -id "$1" | awk '/Absolute upper-left X/ {x = $NF} /Absolute upper-left Y/ {y = $NF} /Width:/ {w = $NF} /Height:/ {h = $NF} END {print x "," y "," w "," h}'; }
settled() { sleep .5; until_ 60 resting; sleep .3; }
# record COMMAND...: the screen before, every picture from then until nothing moves, and the screen after
record() { settled; own_shot "$T/before.png"; rm -f "$T"/out/*; touch "$T/out/on"; sleep .3; "$@"; sleep "${SECS:-1.5}"; settled; rm "$T/out/on"; own_shot "$T/after.png"; [ -z "${G4_SHOT:-}" ] || { rm -rf "$G4_SHOT/fade-$N"; cp -r "$T/out" "$G4_SHOT/fade-$N"; cp "$T/before.png" "$T/after.png" "$G4_SHOT/fade-$N/"; }; }
tell() { local l; echo "$*" >&7; read -r -t 20 l <&8; }
N=0

plain() { # LOOK COLOUR PANEL'S: made red, drawn again in COLOUR while it waits, and a panel at the left since
	local w was is panel; mkfifo "$T/in$N" "$T/said$N"; $LOOK window 420x300 Plain < "$T/in$N" > "$T/said$N" 2>> "$T/py.log" & own_started $!
	exec 7> "$T/in$N" 8< "$T/said$N"; read -r -t 30 w <&8; until_ 20 eval "xprop -id $w _NET_WM_DESKTOP | grep -q $READY_WAITS"; was=$(rect "$w"); sleep 1
	$LOOK panel 300 "$3" 2>> "$T/py.log" & panel=$!; own_started $panel; until_ 20 eval '[ -n "$(xdotool search --onlyvisible --name "^Panel\$")" ]'; tell colour "$2"; sleep 2
	record tell come; is=$(rect "$w"); ok "$1: it comes at another place than where it was made" "$([ "${is%%,*}" -gt $((${was%%,*} + 100)) ] && echo yes || echo "$was, $is")" yes
	ok "$1: it fades in there, and nothing else is seen" "$($LOOK look "$T/before.png" "$T/after.png" "$T/out" "$is" not=ff0000 $([ $slow = 1 ] || echo slow) 2> "$T/n" && echo yes)" yes; echo "      $(cat "$T/n")"
	[ "$N" != 0 ] || ok "(pictures spoilt on purpose are found out)" "$($LOOK itself "$T/before.png" "$T/after.png" "$T/out" "$is")" "all found out"
	tell gone; exec 7>&- 8<&-; kill $panel; N=$((N + 1)); sleep 1; }
for slow in 8 1; do
	echo "A plain window, the effects $([ $slow = 1 ] && echo "as they are" || echo "$slow times slower")"
	own_look light; "$T/firstframes" --wallpaper "$T/light.ppm"; compositor $slow; plain "light" 204060 f8f8f8
	own_look dark; "$T/firstframes" --wallpaper "$T/dark.ppm"; settled; plain "dark" e0d8c8 202020
done

echo "The Dock's Text"; slow=1; compositor 1; shell
for look in light dark; do
	printf 'mode=%s\naccent=blue\n' $look > "$C/appearance"; own_look $look; sleep 3
	until_ 40 is_waiting Text; w=$(waits Text); at Text; sleep 1
	record xdotool click 1; until_ 10 is_listed Text; r=$(rect "$w")
	ok "$look: the window that waited" "$(listed Text)" "$w"
	# (The menu bar has its menus by then, and the Dock its dot.)
	ok "$look: it fades in, and nothing else is seen" "$($LOOK look "$T/before.png" "$T/after.png" "$T/out" "$r" but=0,0,1024,24 but=0,640,1024,128 2> "$T/n" && echo yes)" yes; echo "      $(cat "$T/n")"
	N=$((N + 1)); wmctrl -i -c "$w"; until_ 10 eval '! is_listed Text'; pkill -P "$SH" -x g4-text; sleep 1
done
ok "no complaint" "$(cat "$T/py.log" 2>/dev/null; grep -hE 'CRITICAL|Segm|assert' "$T/shell.log" | head -3)" ""
echo "$LOOKED looked at, $FAILED failed"; [ "$FAILED" = 0 ]
