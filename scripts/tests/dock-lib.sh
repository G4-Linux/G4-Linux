# SPDX-License-Identifier: GPL-2.0-or-later
# Sourced by the Dock's tests (dock-side.sh, dock-hide.sh, dock-same.sh, minimise-scale.sh), after own-screen.sh: this tree's menu
# bar and Dock on the test's own screen, windows to go with them, and the pointer taken along the Dock whichever edge it's at.
#   dock_build TREE FOLDER         g4-shell of a tree (its shell/), built in FOLDER
#   dock_home                      what the Dock's folders have in them, the same each time
#   dock_place left|right|bottom [yes|no]    its settings, before it starts; or, once it's there, told as System Settings does
#   dock_effects [WORD=VALUE...]   the compositor (it refuses a graphics chip that only pretends; here there's no other)
#   dock_start FOLDER              that g4-shell, waited for; SHELL_PID
#   dock_window NAME TITLE X Y W H [COLOUR] [full]   a window of a program's; its number in WIN
#   along N                        the pointer N down or along the Dock, over its icons; away: clear of it
#   grab NAME                      a picture, $T/NAME.png (SHOT=FOLDER keeps them all there)
#   differ A B [CROP]              how many points of two pictures differ (in WxH+X+Y of them)
#   where A B [CROP]               the rectangle in which they differ, "X Y W H" ("0 0 0 0": nowhere)
#   icon_of CLASS                  where the Dock says that program's icon is, "X Y W H"; icon_there: whether it does yet
#   place_of WINDOW                where a window is, its frame not counted, "X Y W H"
#   dock_file FILE X Y             a window at X Y with a file to be dragged out of it; FILE_PID
#   until_so SECONDS COMMAND...    waits for it to be so
: "${OWN_SIZE:=1024x768}"; W=${OWN_SIZE%x*} H=${OWN_SIZE#*x} PLACE=bottom
dock_build() {
	mkdir -p "$2"; cp -r "$1/shell/." "$2/"; rm -f "$2/g4-shell" "$2"/*.o
	sed -i "s|^#define DATA \"/usr/share/g4linux\"|#define DATA \"$OWN_BR/usr/share/g4linux\"|" "$2/g4-shell.c"
	nice make -s -C "$2" g4-shell CFLAGS="${DOCK_CFLAGS:--O1}" > "$2/make.log" 2>&1 || { grep -m5 error "$2/make.log"; echo "build failed: g4-shell"; exit 2; }
}
dock_home() {
	local i; mkdir -p "$HOME/Downloads" "$XDG_CONFIG_HOME/g4linux"; touch "$XDG_CONFIG_HOME/g4linux/welcomed"
	printf 'XDG_DOWNLOAD_DIR="$HOME/Downloads"\n' >> "$XDG_CONFIG_HOME/user-dirs.dirs"
	for i in 01 02 03 04 05 06 07 08 09 10 11 12; do echo "$i" > "$HOME/Downloads/Paper $i.txt"; touch -d "2026-01-$i 12:00" "$HOME/Downloads/Paper $i.txt"; done
	echo a > "$HOME/Documents/Letter.txt"; touch -d "2026-01-01 12:00" "$HOME/Documents/Letter.txt"
}
dock_place() {
	PLACE=$1; mkdir -p "$XDG_CONFIG_HOME/g4linux"; printf '[Dock]\nSide=%s\nHide=%s\n' "$1" "${2:-no}" > "$XDG_CONFIG_HOME/g4linux/dock-place"
	[ -z "${SHELL_PID:-}" ] || xprop -root -f _G4_OPEN 8s -set _G4_OPEN dock
}
dock_effects() {
	sed 's/if (strstr(renderer, "softpipe") || strstr(renderer, "llvmpipe")) {/if (0) {/' "${COMPOSITOR:-$OWN_ROOT/shell/g4-compositor.c}" > "$T/c.c"; patient "$T/c.c"
	gcc -O2 -std=gnu11 -I"$OWN_ROOT/shell" -o "$T/g4-compositor" "$T/c.c" $(pkg-config --cflags --libs gl x11 xcomposite xdamage xfixes xext cairo) -lm > "$T/c.log" 2>&1 || { grep -m5 error "$T/c.log"; echo "build failed: g4-compositor"; exit 2; }
	env G4_PACE=33 "$@" setsid "$T/g4-compositor" --debug > "$T/comp.log" 2>&1 < /dev/null & COMP=$!
	until_so 90 grep -qs '^g4-compositor: effects:' "$T/comp.log" || { echo "no display for the effects"; tail -3 "$T/comp.log"; exit 2; }; sleep 1
}
dock_start() {
	G4_SHELL_TEST=1 "$1/g4-shell" >> "$T/shell.log" 2>&1 < /dev/null & SHELL_PID=$!; own_started $SHELL_PID
	until_so 40 dock_there || { echo "no menu bar"; tail -3 "$T/shell.log"; exit 2; }; sleep 2.5
}
dock_there() { [ -n "$(xdotool search --onlyvisible --name '^menubar$' 2>/dev/null)" ]; }
dock_window() {
	[ -x "$T/dock-window" ] || gcc -O1 -o "$T/dock-window" "$OWN_ROOT/scripts/tests/dock-window.c" -lX11 || exit 2
	"$T/dock-window" "$@" > "$T/window-$1.log" 2>&1 < /dev/null & WIN_PID=$!; own_started $WIN_PID
	until_so 20 window_there "$1"; sleep .5; WIN=$(xdotool search --classname "^$1\$" 2>/dev/null | tail -1)
}
window_there() { [ -n "$(xdotool search --onlyvisible --classname "^$1\$" 2>/dev/null)" ]; }
until_so() { local i n=$(($1 * 10)); shift; for ((i = 0; i < n; i++)); do "$@" && return 0; sleep .1; done; return 1; }
along() { case $PLACE in left) xdotool mousemove 24 "$1" ;; right) xdotool mousemove $((W - 24)) "$1" ;; *) xdotool mousemove "$1" $((H - 24)) ;; esac; }
away() { xdotool mousemove $((W / 2)) $((H / 2)); }
grab() { own_shot "$T/$1.png"; [ -z "${SHOT:-}" ] || { mkdir -p "$SHOT"; cp "$T/$1.png" "$SHOT/${NAME:-}$1.png"; }; }
differ() {
	local a=(); [ -z "${3:-}" ] || a=(-crop "$3" +repage)
	convert "$T/$1.png" "${a[@]}" "$T/differ-a.png"; convert "$T/$2.png" "${a[@]}" "$T/differ-b.png"
	compare -metric AE "$T/differ-a.png" "$T/differ-b.png" null: 2>&1 | awk '{printf "%d\n", $1}'
}
where() {
	local a=() x y; [ -z "${3:-}" ] || a=(-crop "$3" +repage)
	convert "$T/$1.png" "$T/$2.png" -compose difference -composite "${a[@]}" -colorspace gray -threshold 4% -bordercolor black -border 1 -format '%@' info: 2>/dev/null | tr 'x+' '  ' |
		{ read -r w h x y; [ "$x" -lt 0 ] 2>/dev/null || [ -z "${y:-}" ] && { echo 0 0 0 0; exit; }; c=${3:-0x0+0+0}; c=${c#*+}; echo $((x - 1 + ${c%+*})) $((y - 1 + ${c#*+})) "$w" "$h"; }
}
icon_of() { xprop -id "$(xdotool search --classname "^$1\$" | tail -1)" _NET_WM_ICON_GEOMETRY | sed 's/.*= //; s/,//g'; }
icon_there() { icon_of "$1" | grep -q '^[0-9]'; }
place_of() { xwininfo -id "$1" | awk '/Absolute upper-left X/ {x = $NF} /Absolute upper-left Y/ {y = $NF} /^ *Width:/ {w = $NF} /^ *Height:/ {print x, y, w, $NF}'; }
dock_file() {
	python3 - "$@" > "$T/file.log" 2>&1 < /dev/null <<'PY' &
import sys, gi
gi.require_version('Gtk', '3.0'); from gi.repository import Gtk, Gdk
w = Gtk.Window(title='A File'); w.move(int(sys.argv[2]), int(sys.argv[3])); w.set_default_size(200, 120); w.set_wmclass('afile', 'afile')
b = Gtk.EventBox(); b.add(Gtk.Label(label='Drag me')); w.add(b)
b.drag_source_set(Gdk.ModifierType.BUTTON1_MASK, [], Gdk.DragAction.COPY | Gdk.DragAction.MOVE); b.drag_source_add_uri_targets()
b.connect('drag-data-get', lambda b, c, d, i, t: d.set_uris(['file://' + sys.argv[1]]))
b.connect('drag-end', lambda b, c: print('ended', c.get_selected_action(), flush=True)); w.show_all(); Gtk.main()
PY
	FILE_PID=$!; own_started $FILE_PID; until_so 20 window_there afile; sleep .5
}
