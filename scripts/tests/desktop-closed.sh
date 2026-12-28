#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Nobody can close the menu bar and the Dock: not with a close message (a pager's), and not by closing one of g4-shell's own
# windows (About This Mac) twice while g4-shell is busy, which made g4-wm end its connection, and with it both. And if g4-shell
# hangs for good, Force Quit has them, and they start again.
#   desktop-closed.sh FOLDER      with g4-shell and g4-wm in FOLDER/bin (make g4-shell in shell, make in apps/wm); in the forge VM
set -u
REPO=$(cd "$(dirname "$0")/../.." && pwd); F=$(readlink -f "$1")
[ -n "${G4_ISOLATED:-}" ] || exec "$REPO/scripts/tests/isolate.sh" "$0" "$F"
. "$REPO/scripts/tests/own-screen.sh"; own_folder desktop-closed; trap own_end EXIT
sudo -n cp -as "${BR:-$HOME/work/buildroot-ppc}/usr/share/g4linux" /usr/share/ 2>/dev/null
mkdir -p "$HOME/.config/g4linux"; touch "$HOME/.config/g4linux/welcomed"; mkfifo "$T/n"; exec 6<> "$T/n"
Xvfb -displayfd 6 -screen 0 1024x768x24 -noreset -nolisten tcp > "$T/x.log" 2>&1 < /dev/null & own_started $!
read -r -t 60 -u 6 n || exit 2; export DISPLAY=:$n ASAN_OPTIONS=detect_leaks=0
"$F/bin/g4-wm" > "$T/wm.log" 2>&1 < /dev/null & own_started $!; sleep 1
# (started again when it stops, as g4-session does)
( trap 'kill -9 $p; exit' TERM; while :; do "$F/bin/g4-shell" >> "$T/shell.log" 2>&1 < /dev/null & p=$!; echo $p > "$T/pid"; wait $p; echo "$?" >> "$T/ends"; sleep 1; done ) & own_started $!
sleep 1; S=$(cat "$T/pid")
for i in $(seq 60); do xdotool search --name '^dock$' > /dev/null 2>&1 && break; sleep .3; done; sleep 4
count() { python3 - <<'PY'
import subprocess, re
o = subprocess.run(["xwininfo", "-root", "-tree"], capture_output=True, text=True).stdout; n = 0
for w in set(re.findall(r"(0x[0-9a-f]+) .*g4-shell", o)):
    p = subprocess.run(["xprop", "-id", w, "_NET_WM_WINDOW_TYPE"], capture_output=True, text=True).stdout; i = subprocess.run(["xwininfo", "-id", w], capture_output=True, text=True).stdout
    n += "_TYPE_DOCK" in p and "IsViewable" in i
print(n)
PY
}
alive() { kill -0 $S 2>/dev/null && ps -o stat= -p $S | grep -qv Z && echo yes || echo no; }
before=$(count); echo "bars on the screen: $before (the menu bar and the Dock)"; ok "both are there" "$([ "$before" -ge 2 ] && echo yes)" yes
tell() { python3 - "$@" <<'PY'
import sys, ctypes
X = ctypes.CDLL("libX11.so.6"); X.XOpenDisplay.restype = ctypes.c_void_p; X.XInternAtom.restype = X.XDefaultRootWindow.restype = ctypes.c_ulong; D = ctypes.c_void_p(X.XOpenDisplay(None))
class M(ctypes.Structure): _fields_ = [("type", ctypes.c_int), ("serial", ctypes.c_ulong), ("send", ctypes.c_int), ("dpy", ctypes.c_void_p), ("win", ctypes.c_ulong), ("mtype", ctypes.c_ulong), ("format", ctypes.c_int), ("l", ctypes.c_long * 5)]
b = ctypes.create_string_buffer(256); m = ctypes.cast(b, ctypes.POINTER(M)).contents; m.type, m.win, m.mtype, m.format = 33, int(sys.argv[1], 0), X.XInternAtom(D, b"_NET_CLOSE_WINDOW", 0), 32; m.l[1] = 2
X.XSendEvent(D, ctypes.c_ulong(X.XDefaultRootWindow(D)), 0, ctypes.c_long(0x180000), b); X.XSync(D, 0)
PY
}
# 1. One of g4-shell's own windows closed twice while it is busy
about() { xprop -root -f _G4_OPEN 8s -set _G4_OPEN about; for i in $(seq 40); do W=$(xdotool search --onlyvisible --name '^About' 2>/dev/null | head -1); [ -n "$W" ] && break; sleep .25; done; sleep 1; [ -n "$W" ] || { echo "no About window"; tail -5 "$T/shell.log"; exit 2; }; }
about
kill -STOP $S; tell "$W"; sleep 4; tell "$W"; sleep 1; kill -CONT $S; sleep 3
ok "About closed twice while g4-shell was busy: g4-shell goes on" "$(alive)" yes
if [ "$(alive)" = yes ]; then
	ok "the menu bar and the Dock are there" "$(count)" "$before"; ok "and About is closed" "$(xdotool search --onlyvisible --name '^About' 2>/dev/null | wc -l)" 0
	# 2. A close message to each of them
	for w in $(xprop -root _NET_CLIENT_LIST | grep -o '0x[0-9a-f]*'); do tell "$w"; done; sleep 3
	ok "every window asked to close: g4-shell goes on" "$(alive)" yes; ok "the menu bar and the Dock are there still" "$(count)" "$before"
	# 3. It hangs for good, and About is closed: Force Quit is offered after five seconds, for the menu bar and the Dock
	fq() { local w; w=$(xdotool search --onlyvisible --name '^Force Quit Applications$' 2>/dev/null | head -1); [ -n "$w" ] && xprop -id "$w" _G4_FORCE_QUIT | sed 's/.*= //; s/,//g'; }
	again() { for i in $(seq 60); do sleep .5; [ "$(cat "$T/pid")" != "$S" ] && [ "$(count)" = "$before" ] && break; done; [ "$(cat "$T/pid")" != "$S" ] && echo yes; }
	about; kill -STOP $S; tell "$W"; sleep 4; ok "hung, About closed once: nothing offered before five seconds" "$(fq)" ""
	sleep 3; ok "then Force Quit is offered, for one program not responding" "$(fq | awk '{print $1, NF, $4}')" "2 4 1"; [ -n "${G4_PICS:-}" ] && own_shot "$G4_PICS/offer.png"
	xdotool key Return; ok "yes: g4-shell is started again" "$(again)" yes; ok "with the menu bar and the Dock" "$(count)" "$before"; S=$(cat "$T/pid"); sleep 4
	xdotool key Escape; sleep 1
	# 4. The same by Command-Option-Escape, with none of its windows open
	xdotool key super+alt+Escape; sleep 5; ok "while it answers, it isn't listed" "$(fq | wc -w)" 2
	kill -STOP $S; sleep 8; ok "hung: the menu bar and the Dock are listed as not responding" "$(fq | awk '{print $1, NF, $4}')" "0 4 1"; [ -n "${G4_PICS:-}" ] && own_shot "$G4_PICS/list.png"
	xdotool key Return; sleep 1; ok "asked first" "$(fq | cut -c1)" 1; [ -n "${G4_PICS:-}" ] && own_shot "$G4_PICS/sheet.png"
	xdotool key Return; ok "yes: g4-shell is started again" "$(again)" yes; ok "with the menu bar and the Dock" "$(count)" "$before"; sleep 4; ok "and off the list again" "$(fq | wc -w)" 2
fi
for f in shell wm; do echo "-- $f.log, its last lines"; grep -v "ALSA\|^$" "$T/$f.log" | tail -4 | cut -c1-200; done; echo "$FAILED of $LOOKED failed"; exit $FAILED
