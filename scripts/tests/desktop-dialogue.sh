#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The desktop answers while a window of Files waits for an answer (Go to Folder), also when that window is in the Dock or on another
# desktop, where nobody sees why it wouldn't: a right click brings its menu. A dialogue of the desktop's own does hold it, and a menu
# open in a window closes with a click on the desktop. In the build VM, on a screen of its own (1440 x 960):
#   scripts/tests/desktop-dialogue.sh [APPS/FILES]        (another copy of Files, to see it fail)
S=$(cd "$(dirname "$0")/../.." && pwd); A=$(cd "${1:-$S/apps/files}" && pwd) || exit 2
. "$S/scripts/tests/own-screen.sh"; own_folder desktop-dialogue; trap own_end EXIT
cp -r "$A" "$T/files"; C="-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer"
nice make -s -B -j3 -C "$T/files" CFLAGS="$C" LDFLAGS="$C" > "$T/build.log" 2>&1 || { tail -5 "$T/build.log"; exit 2; }
export GIO_USE_VFS=local GIO_USE_VOLUME_MONITOR=unix GTK_USE_PORTAL=0 ASAN_OPTIONS=detect_leaks=0
mkdir -p "$HOME/Desktop/Folder"; echo 'XDG_DESKTOP_DIR="$HOME/Desktop"' >> "$XDG_CONFIG_HOME/user-dirs.dirs"
OWN_SIZE=1440x960 own_screen
"$T/files/g4-files" --daemon > "$T/files.log" 2>&1 < /dev/null & FILES=$!; own_started $FILES
for i in $(seq 100); do xdotool search --onlyvisible --name '^Desktop$' > /dev/null 2>&1 && break; sleep .2; done; sleep 1
seen() { # how many windows are on the screen, menus too
	xwininfo -root -children | awk '$1 ~ /^0x/ {print $1}' | while read -r w; do xwininfo -id "$w" 2>/dev/null; done | awk '/Class: InputOutput/ {o = 1} /Class: InputOnly/ {o = 0} /IsViewable/ && o {n++} END {print n + 0}'; }
menu() { # does a right click on the desktop bring one?
	local n; n=$(seen); xdotool mousemove 1200 800 click 3; sleep .8; [ "$(seen)" -gt "$n" ] && { echo yes; xdotool key Escape; sleep .4; } || echo no; }
k() { xdotool key "$@"; sleep .8; }
ok "a right click on the desktop brings its menu" "$(menu)" yes
"$T/files/g4-files" "$HOME/Desktop/Folder" > /dev/null 2>&1 < /dev/null; sleep 2
W=$(xdotool search --onlyvisible --name '^Folder$' | tail -1); eval "$(xdotool getwindowgeometry --shell "$W")"
ok "with a window of Files open" "$(menu)" yes
n=$(seen); xdotool mousemove $((X + WIDTH - 200)) $((Y + HEIGHT - 100)) click 3; sleep .8; m=$(seen); xdotool mousemove 1200 800 click 1; sleep .6
ok "a menu open in the window goes with a click on the desktop" "$((m > n)) $(($(seen) - n))" "1 0"
xdotool windowactivate "$W"; sleep .4; n=$(seen); k super+shift+g; ok "Go to Folder opens in it" "$(($(seen) - n))" 1
ok "with Go to Folder open" "$(menu)" yes
n=$(seen); xdotool mousemove $((X + WIDTH - 200)) $((Y + HEIGHT - 20)) click 3; sleep .8; ok "its own window still waits for the answer" "$(($(seen) - n))" 0
xdotool windowminimize "$W"; sleep .8; ok "with that window in the Dock" "$(menu)" yes
k ctrl+super+Right; ok "on another desktop" "$(menu)" yes; k ctrl+super+Left
xdotool windowactivate "$W"; sleep .5; k Escape; xdotool mousemove 1200 800 click 1; sleep .5
n=$(seen); k super+shift+g; m=$(seen); ok "the desktop's own Go to Folder does hold it" "$((m > n)) $(menu)" "1 no"
kill -0 $FILES 2>/dev/null; ok "Files is still there" $? 0
ok "nothing for the memory checker" "$(grep -c 'Sanitizer\|runtime error' "$T/files.log")" 0; grep -m3 -A6 'Sanitizer\|runtime error' "$T/files.log"
echo "The desktop beside a dialogue: $((LOOKED - FAILED)) passed, $FAILED failed"; [ $FAILED = 0 ]
