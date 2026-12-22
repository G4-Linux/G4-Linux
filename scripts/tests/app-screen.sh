# SPDX-License-Identifier: GPL-2.0-or-later
# Sourced by the tests of apps with windows (pictures-marks.sh, context-menus.sh, photos-app.sh, videos-app.sh): a
# headless screen, a bus and a scratch home of their own, so that any number can run side by side, and waiting that
# doesn't depend on how busy the machine is. The caller has set REPO, T (the folder all of it is in) and H (the
# scratch home, inside T).
. "$REPO/scripts/tests/own-procs.sh"
BR=${G4_BUILDROOT:-$HOME/work/buildroot-ppc}
export G4_BUILDROOT=$BR
mkdir -p "$T/runtime" "$T/shots" "$H/.config" && chmod 700 "$T/runtime"
export HOME=$H XDG_CONFIG_HOME=$H/.config XDG_DATA_HOME=$H/.local/share XDG_CACHE_HOME=$H/.cache
export XDG_STATE_HOME=$H/.local/state XDG_RUNTIME_DIR=$T/runtime
export XDG_DATA_DIRS=$T/share:$BR/usr/share:/usr/local/share:/usr/share
export FONTCONFIG_FILE=$T/fonts.conf LANG=en_NZ.UTF-8 LC_ALL=en_NZ.UTF-8 NO_AT_BRIDGE=1 GTK_OVERLAY_SCROLLING=0
export TZ=Pacific/Auckland PATH=$T/build/bin:$PATH
export DISPLAY=:$(cat "$T/display" 2> /dev/null || echo 9999) DBUS_SESSION_BUS_ADDRESS=$(cat "$T/bus" 2> /dev/null || echo disabled:)
[ -d "$T/share/themes/G4" ] || { mkdir -p "$T/share/themes" && cp -a "$REPO/branding/desktop/theme" "$T/share/themes/G4"; }   # (this tree's)
[ -f "$T/fonts.conf" ] || cat > "$T/fonts.conf" <<CONF
<?xml version="1.0"?><!DOCTYPE fontconfig SYSTEM "fonts.dtd">
<fontconfig><include ignore_missing="yes">/etc/fonts/fonts.conf</include><dir>$BR/usr/share/fonts/inter</dir><cachedir>$T/fccache</cachedir></fontconfig>
CONF

# A process of ours, kept with the time it started: a number used again by another isn't ours.
born() { sed 's/.*) //' "/proc/$1/stat" 2> /dev/null | cut -d' ' -f20; }
save_proc() { echo "$2 $(born "$2")" >> "$T/$1.pids"; }        # NAME PID
saved_procs() {                                               # NAME...: those of ours still running
	local n p b
	for n in "$@"; do
		[ -f "$T/$n.pids" ] && while read -r p b; do
			[ -n "$b" ] && [ "$(born "$p")" = "$b" ] && [ "$(sed 's/.*) //' "/proc/$p/stat" 2> /dev/null | cut -c1)" != Z ] && echo "$p"
		done < "$T/$n.pids"
	done
	return 0
}
stop_saved() {                                                # NAME...
	local p k
	for p in $(saved_procs "$@"); do
		if [ "$(ps -o pgid= -p "$p" | tr -d ' ')" = "$p" ]; then group_stop "$p"; continue; fi
		kill "$p" 2> /dev/null
		for k in $(seq 25); do kill -0 "$p" 2> /dev/null || break; sleep .2; done
		kill -9 "$p" 2> /dev/null
	done
	for k in "$@"; do rm -f "$T/$k.pids"; done
}
# Until the app, the window manager and the screen have nothing left to do (each asleep, waiting for
# events, seven looks running), 30 s at most.
settled() {
	local n=0 i p s
	for i in $(seq 300); do
		s=
		for p in $(saved_procs xvfb wm app); do s=$s$(sed 's/.*) //' "/proc/$p/stat" 2> /dev/null | cut -c1); done
		case $s in *[!S]*) n=0 ;; *) n=$((n + 1)) ;; esac
		[ $n -ge 7 ] && return 0
		sleep .1
	done
}
# DARK (yes or no): the settings GTK reads
gtk_look() {
	mkdir -p "$H/.config/gtk-3.0"
	printf '[Settings]\ngtk-theme-name = G4\ngtk-application-prefer-dark-theme = %s\ngtk-icon-theme-name = G4\ngtk-font-name = Inter 10\ngtk-enable-animations = false\n' \
		"$([ "${1:-}" = yes ] && echo true || echo false)" > "$H/.config/gtk-3.0/settings.ini"
}
build_screen() {
	gcc -O1 -o "$T/build/vmshot" "$REPO/scripts/tests/vmshot.c" $(pkg-config --cflags --libs gtk+-3.0)
	mkdir -p "$T/wm" && cp -a "$REPO/apps/wm/." "$T/wm/" && (cd "$T/wm" && make -s clean && make -s -j3 CFLAGS="-O1" 2>&1 | grep -E 'warning|error' | head -3)
}
start_screen() {
	local i
	if [ -z "$(saved_procs xvfb)" ]; then
		rm -f "$T/display"
		setsid Xvfb -displayfd 5 -screen 0 1024x768x24 -nolisten tcp -noreset +extension RANDR +extension XVideo 5> "$T/display.new" > "$T/xvfb.log" 2>&1 < /dev/null &
		save_proc xvfb $!
		for i in $(seq 300); do [ -s "$T/display.new" ] && break; sleep .2; done
		mv "$T/display.new" "$T/display"
		export DISPLAY=:$(cat "$T/display")
	fi
	if [ -z "$(saved_procs bus)" ]; then
		setsid dbus-daemon --session --nofork --print-address=5 5> "$T/bus" > "$T/bus.log" 2>&1 < /dev/null &
		save_proc bus $!
		for i in $(seq 300); do [ -s "$T/bus" ] && break; sleep .2; done
		export DBUS_SESSION_BUS_ADDRESS=$(cat "$T/bus")
	fi
	if [ -z "$(saved_procs wm)" ]; then
		i=$((SECONDS + 120))
		until xprop -root _NET_SUPPORTING_WM_CHECK 2> /dev/null | grep -q 'window id'; do
			[ $SECONDS -lt $i ] || { echo "no window manager: $(tail -n 1 "$T/wm.log")"; exit 1; }
			if [ -z "$(saved_procs wm)" ]; then     # (again, if a busy machine's screen turned it away)
				setsid "$T/wm/g4-wm" > "$T/wm.log" 2>&1 < /dev/null &
				save_proc wm $!
			fi
			sleep .2
		done
		xset r off
	fi
	echo "started on $DISPLAY"
}
stop_screen() { stop_saved app wm bus xvfb; rm -f "$T/display" "$T/bus"; echo stopped; }
