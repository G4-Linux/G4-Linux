#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The Dock's programs kept ready (shell/ready.h), with the real menu bar and Dock, g4-wm and the three programs, by real
# clicks: when they're started and when not (a busy Mac, little memory, a low battery, switched off), that they look not
# running, one click and two, a click while one starts, one closed and made ready again, memory short, one that crashes
# or was updated, g4-shell started again and stopped, and the desktop's end. In the build VM, three minutes:
#   scripts/tests/ready-dock.sh
set -u; ROOT=$(cd "$(dirname "$0")/../.." && pwd); . "$ROOT/scripts/tests/own-screen.sh"; . "$ROOT/scripts/tests/ready-lib.sh"
export G4_SHELL_TEST=1
own_folder rdock; trap own_end EXIT
ready_limit; ready_build calculator text notes
cp -r "$ROOT/shell" "$T/shell"; rm -f "$T"/shell/*.o; sed -i "s|^#define DATA \"/usr/share/g4linux\"|#define DATA \"$OWN_BR/usr/share/g4linux\"|" "$T/shell/g4-shell.c"
nice make -s -j2 -C "$T/shell" g4-shell CFLAGS=-O1 > "$T/make.log" 2>&1 || { grep error "$T/make.log" | head -5; exit 2; }
C=$XDG_CONFIG_HOME/g4linux; mkdir -p "$C"; touch "$C/welcomed"
printf '[Notes]\nIcon=notes\nExec=g4-notes\nMatch=g4-notes;\n[Calculator]\nIcon=calculator\nExec=g4-calculator\nMatch=g4-calculator;\n[Text]\nIcon=editor\nExec=g4-text\nMatch=g4-text;\n[Trash]\nIcon=trash\nExec=true\n' > "$C/dock.conf"
export G4_READY_TEST=$T/how G4_MEMINFO=$T/mem
how() { printf 'after 1\ntick 1\nagain %s\nbusy %s\nbattery %s\n' "${1:-2}" "${2:-0}" "${3:--1}" > "$T/how"; }
mem() { printf 'MemTotal: %s kB\nMemFree: 1 kB\nMemAvailable: %s kB\n' "${1:-1030000}" "${2:-800000}" > "$T/mem"; }
how; mem; echo on > "$C/dock-ready"; own_screen
shell() { "$T/shell/g4-shell" >> "$T/shell.log" 2>&1 < /dev/null & SH=$!; own_started $SH; until_ 30 eval '[ -n "$(xdotool search --onlyvisible --name "^menubar\$" 2>/dev/null)" ]'; }
says() { tail -n "+$((MARK + 1))" "$T/shell.log" | grep -c "ready: $1"; }; mark() { MARK=$(wc -l < "$T/shell.log"); }
said() { until_ "$1" eval "[ \$(says '$2') -ge ${3:-1} ]"; }
three() { until_ 40 eval '[ "$(count waits Notes)$(count waits Calculator)$(count waits Text)" = 111 ]'; }
none() { [ "$(count waits Notes)$(count waits Calculator)$(count waits Text)" = 000 ]; }
pid() { pgrep -f "^$T/bin/g4-$1|^g4-$1" | head -1; }
running() { pgrep -c -f "^g4-$1( |\$)|^$T/bin/g4-$1( |\$)"; }
at() { local x; xdotool mousemove 500 300; sleep .3; for x in $(seq 380 5 660); do xdotool mousemove "$x" 745; sleep .06; tail -1 "$T/shell.log" | grep -q "dock: over $1" && { sleep .3; return; }; done; echo "   $1 isn't in the Dock"; return 1; }
off() { gdbus call --session --dest "org.g4linux.$1" --object-path "/org/g4linux/$1" --method org.gtk.Actions.Activate quit '[]' '{}' > /dev/null 2>&1; }
order() { grep -o 'ready: g4-[a-z]* \(starting\|waiting\)' "$T/shell.log" | sed 's/ready: g4-//' | head -6 | tr '\n' ',' ; }
: > "$T/shell.log"; mark

echo "After login"; shell; three
ok "all three wait" "$(count waits Notes)$(count waits Calculator)$(count waits Text)" 111
ok "started one after another, as they are in the Dock" "$(order)" "notes starting,notes waiting,calculator starting,calculator waiting,text starting,text waiting,"
ok "at nice 19, and the first to go" "$(for p in notes calculator text; do echo -n "$(nices "$(pid $p)"),$(oom "$(pid $p)") "; done)" "19,900 19,900 19,900 "
ok "none in the Dock's list" "$(count listed Notes)$(count listed Calculator)$(count listed Text)" 000
at Notes; xdotool click 3; sleep 1; own_shot "$T/menu.png"; ok "the Dock's menu: it isn't running" "$(tail -3 "$T/shell.log" | grep -o 'menu of.*')" "menu of Notes: not running"; xdotool key Escape; sleep .5

echo "A click"; p=$(pid notes); w=$(waits Notes); at Notes; xdotool click 1; until_ 10 is_listed Notes
ok "its window, the one that waited" "$(listed Notes) $(pid notes)" "$w $p"
ok "in front" "$(until_ 5 in_front "$w" && echo yes)" yes
sleep 1; ok "at full speed" "$(nices "$p"),$(oom "$p")" "0,0"
xdotool mousemove 500 300; at Notes; xdotool click 3; sleep 1; ok "the Dock's menu: running" "$(tail -3 "$T/shell.log" | grep -o 'menu of.*')" "menu of Notes: running"; xdotool key Escape; sleep .5

echo "Two clicks"; w=$(waits Calculator); at Calculator; xdotool click --repeat 2 --delay 150 1; sleep 2
ok "one window, and it's still there" "$(count listed Calculator) $(xprop -id "$w" WM_STATE | grep -c Normal) $(in_front "$w" && echo front)" "1 1 front"
w=$(waits Text); at Text; xdotool click --repeat 2 --delay 60 1; sleep 2
ok "Text: one document" "$(count listed Text) $(running text) $(in_front "$w" && echo front)" "1 1 front"
at Text; xdotool click 1; sleep 1; ok "a click later on puts it away, as ever" "$(xprop -id "$w" WM_STATE | grep -c Iconic)" 1

echo "Closed by its owner"; mark; p=$(pid calculator); off Calculator; until_ 10 gone "$p"; ok "gone from the Dock's list" "$(until_ 5 eval '! is_listed Calculator' && echo yes)" yes
ok "another waits, later" "$(said 20 'g4-calculator waiting' && echo yes) $(count listed Calculator)" "yes 0"

echo "A click while it starts"; off Notes; sleep .5; mark; said 20 'g4-notes starting'; until_ 5 eval '[ -n "$(pid notes)" ]'; p=$(pid notes); kill -STOP "$p"
ok "it starts, and hasn't come" "$(count waits Notes) $(count listed Notes)" "0 0"
at Notes; xdotool click 1; sleep .3; xdotool click 1; sleep .5; kill -CONT "$p"; until_ 20 is_listed Notes; sleep 1.5
ok "one window, of the one that was starting" "$(count listed Notes) $(count waits Notes) $(running notes) $(pid notes)" "1 0 1 $p"
ok "at full speed" "$(nices "$p")" 0

echo "By another way"; "$T/bin/g4-calculator" --scientific > /dev/null 2>&1; until_ 10 is_listed Calculator; sleep 1; ok "a command shows the one that waited" "$(count listed Calculator) $(running calculator)" "1 1"
mark; mem 1030000 200000; sleep 3; ok "and with memory short it stays" "$(count listed Calculator) $(says 'g4-calculator goes')" "1 0"
mem; off Calculator; off Text; off Notes; mark; three

echo "Memory short"; mark; mem 1030000 250000
ok "all three go" "$(until_ 10 none && echo yes)" yes; sleep 1.5
ok "and are gone" "$(running notes)$(running calculator)$(running text) $(says '.*goes: memory is short')" "000 3"
mem 1030000 500000; sleep 5; ok "with 500 MB none comes back" "$(running notes)$(running calculator)$(running text)" 000
at Calculator; xdotool click 1; ok "a click opens it as ever" "$(until_ 20 is_listed Calculator && echo yes)" yes; off Calculator
mem; ok "with room again they come back" "$(three && echo yes)" yes

echo "When not"; off_all() { for a in Notes Calculator Text; do kill -USR1 "$(pid "${a,,}")"; done; until_ 10 none; }
kill $SH; wait $SH 2>/dev/null; sleep 1; ok "g4-shell ended: those that waited went with it" "$(running notes)$(running calculator)$(running text)" 000
how 2 1; shell; sleep 6; ok "a busy Mac: none" "$(running notes)$(running calculator)$(running text)" 000
how 2 0 15; sleep 5; ok "on a battery at 15 %: none" "$(running notes)$(running calculator)$(running text)" 000
how 2 0 80; ok "at 80 %: they come" "$(three && echo yes)" yes
kill $SH; wait $SH 2>/dev/null; mem 640000 630000; shell; sleep 6; ok "a Mac with 640 MB: none" "$(running notes)$(running calculator)$(running text)" 000
kill $SH; wait $SH 2>/dev/null; mem; rm "$C/dock-ready"; shell; sleep 6; ok "nothing chosen: none (it's off)" "$(running notes)$(running calculator)$(running text)" 000
word() { xprop -root -f _G4_OPEN 8s -set _G4_OPEN "$1"; }
echo on > "$C/dock-ready"; word ready; ok "switched on in System Settings: they come" "$(three && echo yes)" yes
at Notes; xdotool click 1; until_ 10 is_listed Notes; echo off > "$C/dock-ready"; word ready
ok "switched off: those that wait go, the one in use stays" "$(until_ 10 none && sleep 1; running notes)$(running calculator)$(running text) $(count listed Notes)" "100 1"
off Notes; sleep 5; ok "and no other comes" "$(running notes)" 0
echo on > "$C/dock-ready"; word ready; three

echo "One that ends by itself"; mark; before=$(count xdotool search --onlyvisible --name .); kill -SEGV "$(pid text)"; sleep 6; ok "nothing's said, and it isn't tried again" "$(running text) $(says 'g4-text starting') $(count listed Text)" "0 0 0"
ok "no window about it" "$(count xdotool search --onlyvisible --name .)" "$before"
at Text; xdotool click 1; ok "a click opens it as ever" "$(until_ 20 is_listed Text && echo yes)" yes; off Text

echo "Updated meanwhile"; p=$(pid notes); cp "$T/bin/g4-notes" "$T/bin/new"; touch -d tomorrow "$T/bin/new"; mv "$T/bin/new" "$T/bin/g4-notes"
at Notes; xdotool click 1; until_ 20 is_listed Notes; sleep 1; ok "one click: the new one" "$(count listed Notes) $(running notes) $([ "$(pid notes)" != "$p" ] && echo another)" "1 1 another"

echo "The same Dock started again (after an update)"; mark; kill -HUP $SH; sleep .5; ok "those that waited went, the one in use stays" "$(until_ 5 eval '[ "$(running calculator)" = 0 ]' && echo yes) $(count listed Notes)" "yes 1"
ok "and they come again" "$(said 30 'g4-calculator waiting' && echo yes)" yes

echo "The desktop's end"; until_ 20 eval 'is_waiting Calculator'; p=$(pid calculator); kill $SH; kill "$OWN_WM"; sleep 1; ok "nothing asks, nothing stays" "$(gone "$p" && echo gone) $(xdotool search --onlyvisible --class Calculator 2>/dev/null | grep -c .)" "gone 0"
ok "no complaint from g4-shell" "$(grep -E 'CRITICAL|Segm|assert' "$T/shell.log" | head -3)" ""
[ -z "${G4_SHOT:-}" ] || cp "$T"/*.png "$T/shell.log" "$G4_SHOT"
echo "$LOOKED looked at, $FAILED failed"; [ "$FAILED" = 0 ]
