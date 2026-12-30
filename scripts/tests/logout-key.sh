#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# "Log out now?", asked for with Shift-Command-Q while a program's window is in front: the question is in front and has the
# keyboard, so that Return and Escape are its own, not the program's. (g4-shell's keys are taken before GTK hears of them:
# its windows then said that they were from before the last click in the program, and g4-wm left them without the keyboard.)
# With the real menu bar and Dock, g4-wm and Text. In the build VM, a minute:
#   scripts/tests/logout-key.sh
set -u; ROOT=$(cd "$(dirname "$0")/../.." && pwd); . "$ROOT/scripts/tests/own-screen.sh"; . "$ROOT/scripts/tests/ready-lib.sh"
own_folder rlogout; trap own_end EXIT; export GIO_USE_VFS=local
ready_limit; ready_build text; ready_shell; ready_dock Text:text; how; mem; echo off > "$C/dock-ready"; own_screen; shell
question() { xprop -root _NET_CLIENT_LIST | grep -o '0x[0-9a-f]*' | while read -r w; do xprop -id "$w" WM_CLASS _NET_WM_WINDOW_TYPE 2>/dev/null | tr '\n' ' ' | grep '"g4-shell"' | grep -q _DIALOG && echo "$w"; done | head -1; }
asks() { [ -n "$(question)" ]; }
# Shift-Command-Q, looked at, and Escape: which must end the question (Text would do nothing with it)
try() { local q; xdotool key --clearmodifiers super+shift+q; until_ 10 asks; sleep 1; q=$(question); ok "$1: the question has the keyboard" "$([ -n "$q" ] && in_front "$q" && echo yes)" yes
	xdotool key Escape; ok "   and Escape ends it" "$(until_ 5 eval '! asks' && echo yes)" yes; [ -z "$(question)" ] || { wmctrl -i -c "$(question)"; until_ 5 eval '! asks'; }; }
opened() { at Text; xdotool click 1; until_ 15 is_listed Text; until_ 5 in_front "$(listed Text)"; xdotool mousemove 5 400; sleep 1; }
closes() { local w; for w in $(listed Text); do wmctrl -i -c "$w"; done; until_ 10 eval '! is_listed Text'; }

echo "With nothing open"; try "the desktop"
echo "Text that was kept ready"; echo on > "$C/dock-ready"; xprop -root -f _G4_OPEN 8s -set _G4_OPEN ready; until_ 30 is_waiting Text; ok "it waits" "$(count waits Text)" 1; opened; try "just come"; closes; pkill -P "$SH" -x g4-text; sleep 1; echo off > "$C/dock-ready"; xprop -root -f _G4_OPEN 8s -set _G4_OPEN ready; sleep 2
echo "Text, by a click in the Dock"; opened; try "just opened"
set -- $(xdotool getwindowgeometry --shell "$(listed Text)" | awk -F= '/^(X|Y|WIDTH|HEIGHT)=/ {print $2}'); xdotool mousemove $(($1 + $3 / 2)) $(($2 + $4 / 2)) click 1; xdotool type --delay 30 words; sleep .5; try "typed in"; xdotool key ctrl+z
ok "no complaint" "$(grep -hE 'CRITICAL|Segm|assert' "$T/shell.log" | head -3)" ""
echo "$LOOKED looked at, $FAILED failed"; [ "$FAILED" = 0 ]
