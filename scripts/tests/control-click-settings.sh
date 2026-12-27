#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Control and a click, around the input driver (which control-click.sh tries): the switch in System Settings, g4-settingsd putting it as
# it was chosen at login and on a mouse plugged in later, and the menu bar saying which programs in front get the click as it is
# (shell/controlclick.h). This tree's own Settings, shell and window manager; X's test pointer has the driver's two properties.
#   bin/forge run scripts/tests/isolate.sh bash scripts/tests/control-click-settings.sh       (G4_SHOTS=dir: a picture of the pane)
set -u
[ -n "${G4_ISOLATED:-}" ] || { echo "run it through scripts/tests/isolate.sh"; exit 1; }
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)" HERE="$ROOT/scripts/tests"
if [ -z "${T:-}" ]; then
	export T; T=$(mktemp -d "$HOME/work/control-click-settings.XXXXXX") || exit 1
	trap 'rm -rf --one-file-system "${T:?}"' EXIT
	mkdir -p "$T/apps" "$T/home" "$T/config/g4linux" "$T/run" "$T/data/applications" "$T/root"; chmod 700 "$T/run"; touch "$T/config/g4linux/welcomed" "$T/config/g4linux/live-welcomed"      # (or the welcome comes to the front in the middle)
	cp -r "$ROOT/shell" "$T/"; cp -r "$ROOT/apps/settings" "$ROOT/apps/wm" "$ROOT/apps/keychain" "$T/apps/"
	{ make -s -j3 -C "$T/apps/settings" CFLAGS="-O1 -g" PRINTERS= g4-settings g4-settingsd && make -s -C "$T/apps/wm" CFLAGS=-O1 g4-wm && make -s -C "$T/shell" CFLAGS="-O1 -g" g4-shell &&
		gcc -Wall -o "$T/prop" "$HERE/control-click/prop.c" -lX11 -lXi; } > "$T/build.log" 2>&1 || { echo "FAIL: it doesn't build"; tail -20 "$T/build.log"; exit 1; }
	grep -E "warning:" "$T/build.log" | head
	# Programs to be in front: what they are is their .desktop file's to say.
	entry() { printf '[Desktop Entry]\nType=Application\nName=%s\nExec=true\nCategories=%s\n' "$1" "$2" > "$T/data/applications/$1.desktop"; }
	entry testemulator "Game;Emulator;"; entry testmines "Game;"; entry testterminal "System;TerminalEmulator;"; entry testremote "Network;RemoteAccess;"; entry testwriter "Office;"
	export HOME="$T/home" XDG_CONFIG_HOME="$T/config" XDG_RUNTIME_DIR="$T/run" XDG_DATA_HOME="$T/data" LANG=C.UTF-8
	Xvfb -displayfd 3 -screen 0 1100x1400x24 -nolisten tcp -noreset 3> "$T/display" > "$T/xvfb.log" 2>&1 & x=$!
	until [ -s "$T/display" ]; do kill -0 $x 2>/dev/null || { echo "FAIL: no X server"; cat "$T/xvfb.log"; exit 1; }; sleep .2; done
	export DISPLAY; DISPLAY=":$(cat "$T/display")"
	dbus-run-session -- bash "$0" 2> "$T/err.log"; r=$?
	kill $x; wait $x 2>/dev/null; exit $r
fi
pass=0 fail=0 pids=""
trap 'kill $pids 2>/dev/null' EXIT
# check WHAT COMMAND...: once it's so, however long a busy machine takes
check() {
	local what="$1" end=$((SECONDS + ${G4_PATIENCE:-90})); shift
	until "$@"; do [ $SECONDS -lt $end ] || { echo "FAIL $what: $(saw)"; fail=$((fail + 1)); return 1; }; sleep .25; done
	echo "PASS $what"; pass=$((pass + 1))
}
prop() { xinput list-props "Virtual core XTEST pointer" | sed -n "s/.*G4 Control Click $1.*:[[:space:]]*//p"; }
on() { [ "$(prop Enabled)" = "$1" ]; }; paused() { [ "$(prop Paused)" = "$1" ]; }
file() { [ "$(sed -n 's/^control-click *= *//p' "$XDG_CONFIG_HOME/g4linux/input" 2>/dev/null)" = "$1" ]; }
both() { on "$1" && file "$2"; }
saw() { echo "on $(prop Enabled), paused $(prop Paused), kept as \"$(grep control-click "$XDG_CONFIG_HOME/g4linux/input" 2>/dev/null)\""; }
export G4_SETTINGS_ROOT="$T/root" G4_SETTINGS_NO_UNIQUE=1 G4_SHELL_TEST=1 G4_LIVE=1 G4_ROOT="$T/root"
"$T/prop" || exit 1
"$T/apps/wm/g4-wm" > "$T/wm.log" 2>&1 & pids="$pids $!"

# System Settings
GTK_MODULES=gail:atk-bridge "$T/apps/settings/g4-settings" keyboard > "$T/settings.log" 2>&1 & s=$!; pids="$pids $s"
row="Right-click by holding Control"
ui() { python3 "$HERE/ui.py" g4-settings "$@" 2> "$T/ui.log"; }
there() { ui click "radio button" Trackpad && ui state "check box" "$row" > "$T/state"; }     # (on the pane's last tab)
says() { [ "$(ui state "check box" "$row")" = "$1" ]; }
check "Settings has the switch" there && check "... and it's on, as X says" says on
[ -z "${G4_SHOTS:-}" ] || import -window root "$G4_SHOTS/control-click-settings.png"
ui click "check box" "$row"; check "switched off: the driver is told, and it's kept" both 0 no
ui click "check box" "$row"; check "... and on again" both 1 yes
kill $s; wait $s 2>/dev/null

# At login, and for what's plugged in later
printf 'control-click=no\n' > "$XDG_CONFIG_HOME/g4linux/input"
"$T/apps/settings/g4-settingsd" --once > "$T/once.log" 2>&1; check "switched off: so it is at the next login" on 0
printf 'layout=us\n' > "$XDG_CONFIG_HOME/g4linux/input"; "$T/prop"
"$T/apps/settings/g4-settingsd" --once >> "$T/once.log" 2>&1; check "never chosen: left as the driver has it" on 1
printf 'control-click=no\n' > "$XDG_CONFIG_HOME/g4linux/input"
"$T/apps/settings/g4-settingsd" > "$T/settingsd.log" 2>&1 & d=$!; pids="$pids $d"
check "g4-settingsd, as it stays: off" on 0
"$T/prop"; xinput create-master G4Test       # (as X tells of a device plugged in, which has the driver's own setting)
check "... and off for a mouse plugged in later" on 0
printf 'control-click=yes\n' > "$XDG_CONFIG_HOME/g4linux/input.new"; mv "$XDG_CONFIG_HOME/g4linux/input.new" "$XDG_CONFIG_HOME/g4linux/input"
check "... and on, as soon as it's chosen" on 1
kill $d; wait $d 2>/dev/null

# The programs in front
"$T/shell/g4-shell" > "$T/shell.log" 2>&1 & shell=$!; pids="$pids $shell"
bar() { xdotool search --class g4-shell > /dev/null 2>&1; }
check "the menu bar is there" bar
cat > "$T/win.py" <<'P'
import sys, gi
gi.require_version("Gtk", "3.0")
from gi.repository import Gtk, GLib
w = Gtk.Window(title=sys.argv[1]); w.set_wmclass(sys.argv[1], sys.argv[1]); w.set_default_size(300, 200); w.show_all()
def ask(io, why):       # (told by its standard input)
    c = sys.stdin.readline().strip()
    if not c: Gtk.main_quit(); return False
    w.fullscreen() if c == "full" else w.unfullscreen()
    return True
GLib.io_add_watch(0, GLib.IO_IN | GLib.IO_HUP, ask)
Gtk.main()
P
front() { [ "$(xdotool getactivewindow getwindowname 2>/dev/null)" = "$1" ]; }
mkfifo "$T/say"; exec 8<> "$T/say"
open_() {      # open_ PROGRAM: its window, in front
	NO_AT_BRIDGE=1 python3 "$T/win.py" "$1" < "$T/say" 2> /dev/null & w=$!; pids="$pids $w"
	check "$1 is in front" front "$1" > "$T/front" || cat "$T/front"
}
shut() { kill $w; wait $w 2>/dev/null; }
# (each after one of the other kind, so that it has to be told)
for p in testemulator:1 testwriter:0 testremote:1 testterminal:0 testemulator:1 testmines:0 testremote:1 nobodyknows:0; do
	open_ ${p%:*}; check "in front, ${p%:*}: $([ ${p#*:} = 1 ] && echo "it gets the click as it is" || echo "a right click")" paused ${p#*:}; shut
done
open_ testremote; check "a remote screen in front" paused 1; shut; check "... and gone, with nothing in front: a right click" paused 0
open_ testmines; echo full >&8; check "a game that fills the screen gets the click as it is" paused 1
echo back >&8; check "... and back in its window, a right click" paused 0; shut
open_ testemulator; check "an emulator in front" paused 1; kill -KILL $shell; wait $shell 2>/dev/null; shut
"$T/shell/g4-shell" >> "$T/shell.log" 2>&1 & shell=$!; pids="$pids $shell"
check "the menu bar ended and started again: a right click" paused 0
! grep -hE "CRITICAL|Gdk-ERROR" "$T/shell.log" "$T/settings.log" "$T/settingsd.log" | grep -v Atk | head -5 | grep . && { echo "PASS nothing for GLib to say"; pass=$((pass + 1)); } || fail=$((fail + 1))
echo "$pass passed, $fail failed"; [ $fail = 0 ]
