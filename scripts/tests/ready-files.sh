#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Files' next window made ahead of time (win_ready_make, shell/ready.h), with the real menu bar and Dock, g4-wm and the
# session's Files, which draws the desktop: it's in no list, a click shows it, with what's in the folder by then; other
# windows don't take it for one of theirs; it goes when memory is short, when it's switched off and when Files' preferences
# change, and another comes after the last window is closed. In the build VM, two minutes:
#   scripts/tests/ready-files.sh
set -u; ROOT=$(cd "$(dirname "$0")/../.." && pwd); . "$ROOT/scripts/tests/own-screen.sh"; . "$ROOT/scripts/tests/ready-lib.sh"
own_folder rfiles; trap own_end EXIT; export GIO_USE_VFS=local
ready_limit; ready_build files; ready_shell; ready_dock Files:folder
how; mem; echo on > "$C/dock-ready"; own_screen
mkdir -p "$HOME/Documents" "$HOME/Music" "$HOME/Pictures"
act() { gdbus call --session --dest org.g4linux.Files --object-path /org/g4linux/Files --method org.gtk.Actions.Activate "$1" '[]' '{}' > /dev/null; }
part() { local g; g=$(xdotool getwindowgeometry --shell "$1" | awk -F= '{v[$1]=$2} END {print v["WIDTH"] "x" v["HEIGHT"] "+" v["X"] "+" v["Y"]}'); own_shot "$T/all.png"; convert "$T/all.png" -crop "$g" +repage "$2"; }
same() { compare -metric AE "$1" "$2" null: 2>&1 | cut -d' ' -f1; }
closes() { local w; for w in $(listed Files); do wmctrl -i -c "$w"; done; until_ 10 eval '! is_listed Files'; }
waits_again() { until_ 30 is_waiting Files; }
"$T/bin/g4-files" --daemon > "$T/files.log" 2>&1 < /dev/null & F=$!; own_started $F; until_ 20 gdbus call --session --dest org.g4linux.Files --object-path / --method org.freedesktop.DBus.Peer.Ping; sleep 1

echo "After login"; shell
ok "its window is made" "$(waits_again && echo yes) $(count waits Files)" "yes 1"
ok "in no list, on no workspace" "$(count listed Files) $(xprop -id "$(waits Files)" _NET_WM_DESKTOP | sed 's/.*= //')" "0 $READY_WAITS"
at Files; xdotool click 3; sleep 1; ok "the Dock's menu has no window of it" "$(tail -3 "$T/shell.log" | grep -o 'menu of.*')" "menu of Files: not running"; xdotool key Escape; sleep .5

echo "A click, with news in the folder"; w=$(waits Files); mkdir "$HOME/New since then"; rmdir "$HOME/Music"; sleep 2
at Files; xdotool click 1; until_ 10 is_listed Files; ok "the window that waited, in front" "$(listed Files) $(until_ 5 in_front "$w" && echo front)" "$w front"
xdotool mousemove 5 400; sleep 2; part "$w" "$T/came.png"; closes; kill -0 $F || echo "   FAILED: Files has gone"
act let-go; sleep .5; echo off > "$C/dock-ready"; word() { xprop -root -f _G4_OPEN 8s -set _G4_OPEN "$1"; }; word ready; sleep 1.5; ok "switched off: none waits" "$(count waits Files)" 0
at Files; xdotool click 1; until_ 10 is_listed Files; w=$(listed Files); until_ 5 in_front "$w"; xdotool mousemove 5 400; sleep 2; part "$w" "$T/new.png"
ok "it was just like one made at the click" "$(same "$T/came.png" "$T/new.png")" 0
[ -z "${G4_SHOT:-}" ] || cp "$T/came.png" "$T/new.png" "$G4_SHOT"
closes; echo on > "$C/dock-ready"; word ready; ok "switched on: one waits" "$(waits_again && echo yes)" yes

echo "It sleeps"; waits_again; sleep 3
# (by thread: one that ends takes its count with it, and one that's new begins at nothing)
threads() { local t; for t in /proc/$F/task/*; do awk -v t="${t##*/}" '/^voluntary/ {print t, $2}' "$t/status" 2>/dev/null; done; }
woken() { threads > "$T/woken"; sleep "$1"; threads | awk 'NR == FNR {was[$1] = $2; next} {n += $2 - was[$1]} END {print n + 0}' "$T/woken" -; }
n=$(woken 15); ok "nothing happens: woken at most once a second ($n times in 15 s)" "$([ "$n" -le 15 ] && echo yes)" yes
(while :; do echo line >> "$HOME/log.txt"; sleep .2; done) & L=$!; own_started $L; sleep 3
n=$(woken 40); ok "a log is written in the folder all the time: no more than that ($n times in 40 s)" "$([ "$n" -le 40 ] && echo yes)" yes
w=$(waits Files); mkdir "$HOME/Another since then"; at Files; xdotool click 1; until_ 10 is_listed Files; until_ 5 in_front "$w"; xdotool mousemove 5 400; sleep 1; kill $L; sleep 2; part "$w" "$T/news.png"
closes; echo off > "$C/dock-ready"; word ready; sleep 1.5; at Files; xdotool click 1; until_ 10 is_listed Files; w=$(listed Files); until_ 5 in_front "$w"; xdotool mousemove 5 400; sleep 2; part "$w" "$T/new2.png"
ok "clicked then: all that's new is there" "$(same "$T/news.png" "$T/new2.png")" 0; closes; rmdir "$HOME/Another since then"; rm "$HOME/log.txt"; echo on > "$C/dock-ready"; word ready; waits_again

echo "Two clicks"; w=$(waits Files); at Files; xdotool click --repeat 2 --delay 150 1; sleep 2
ok "one window, and it's still there" "$(count listed Files) $(xprop -id "$w" WM_STATE | grep -c Normal) $(in_front "$w" && echo front)" "1 1 front"
closes; ok "closed: another is made, later" "$(waits_again && echo yes) $(count listed Files)" "yes 0"

echo "Other windows"; w=$(waits Files); "$T/bin/g4-files" "$HOME/Documents"; until_ 10 is_listed Files; sleep 1
ok "a folder opened: its own window" "$(count listed Files) $([ "$(listed Files)" != "$w" ] && echo another)" "1 another"
sleep 6; ok "the one that waited isn't needed, and goes" "$(count waits Files)" 0
ok "and none is made while that's open" "$(sleep 4; count waits Files)" 0
closes; waits_again; w=$(waits Files); "$T/bin/g4-files" "$HOME"; until_ 10 is_listed Files; ok "the home folder opened by a command: the one that waited" "$(listed Files)" "$w"
closes; waits_again; w=$(waits Files); "$T/bin/g4-files"; until_ 10 is_listed Files; sleep .5; ok "g4-files alone: the one that waited" "$(listed Files)" "$w"; closes

echo "Preferences"; waits_again; w=$(waits Files); "$T/bin/g4-files" --preferences; until_ 10 is_listed Files; sleep 1; ok "Preferences, with none waiting beside it" "$(count listed Files)" 1; closes
ok "Files is still there" "$(gone $F && echo gone || echo there)" there

echo "Memory short"; waits_again; mem 1030000 200000; ok "it goes" "$(until_ 10 eval '! is_waiting Files' && echo yes)" yes
at Files; xdotool click 1; ok "a click opens one as ever" "$(until_ 10 is_listed Files && echo yes)" yes; closes; mem; ok "with room again, one waits" "$(waits_again && echo yes)" yes

echo "Files ended and started again"; kill $F; wait $F 2>/dev/null; sleep 1; "$T/bin/g4-files" --daemon >> "$T/files.log" 2>&1 < /dev/null & F=$!; own_started $F
ok "the new one makes one too" "$(waits_again && echo yes)" yes
"$T/bin/g4-files" --quit; ok "Files told to quit: gone with its window" "$(until_ 10 gone $F && echo yes) $(count waits Files)" "yes 0"
ok "no complaint from either" "$(grep -hE 'CRITICAL|Segm|assert' "$T/shell.log" "$T/files.log" | head -3)" ""
echo "$LOOKED looked at, $FAILED failed"; [ "$FAILED" = 0 ]
