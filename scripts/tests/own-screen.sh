# SPDX-License-Identifier: GPL-2.0-or-later
# Sourced by a program's test (camera.sh, scan.sh): a folder, a home, a message bus and a screen of its own in G4 Linux's
# look, with its window manager. The forge VM is shared, so everything started here is stopped by the number it was
# started with, and nothing else is.
#   own_folder NAME           T, a new folder, and the home and the rest in it
#   own_screen                the screen, 1024 x 768 (DISPLAY); OWN_SIZE=2048x1536 for another
#   own_look light|dark
#   own_shot FILE             a picture of it (PNG)
#   own_shown CLASS SECONDS   waits for a program's window, then that long
#   own_wakes PID SECONDS     how often a program woke up meanwhile
#   own_end                   all of it stopped, and T gone (in a trap)
#   ok WHAT GOT WANTED        one thing looked at; FAILED counts those that weren't right
OWN_ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd) OWN_BR=${BR:-$HOME/work/buildroot-ppc} OWN_PIDS=() FAILED=0 LOOKED=0
own_folder() {
	T=$(mktemp -d "/var/tmp/$1.XXXXXX") || exit 2
	export HOME=$T/home XDG_CONFIG_HOME=$T/home/.config XDG_CACHE_HOME=$T/home/.cache XDG_DATA_HOME=$T/home/.local/share XDG_STATE_HOME=$T/home/.local/state
	export XDG_RUNTIME_DIR=$T/run XDG_DATA_DIRS=$T/share:$OWN_BR/usr/share:/usr/local/share:/usr/share DBUS_SESSION_BUS_ADDRESS=disabled:
	export LC_ALL=C.UTF-8 TZ=Pacific/Auckland NO_AT_BRIDGE=1 GSETTINGS_BACKEND=memory FONTCONFIG_FILE=$T/fonts.conf
	mkdir -p "$HOME"/{Pictures,Videos,Documents} "$XDG_CONFIG_HOME/gtk-3.0" "$T/run" "$T/share/themes"; chmod 700 "$T/run"
	printf 'XDG_DOCUMENTS_DIR="$HOME/Documents"\nXDG_PICTURES_DIR="$HOME/Pictures"\nXDG_VIDEOS_DIR="$HOME/Videos"\n' > "$XDG_CONFIG_HOME/user-dirs.dirs"
	cp -r "$OWN_ROOT/branding/desktop/theme" "$T/share/themes/G4"
	printf '[Settings]\ngtk-theme-name = G4\ngtk-icon-theme-name = G4\ngtk-font-name = Inter 10\ngtk-enable-animations = false\ngtk-shell-shows-menubar = true\ngtk-shell-shows-app-menu = true\n' > "$XDG_CONFIG_HOME/gtk-3.0/settings.ini"
	printf '<?xml version="1.0"?><!DOCTYPE fontconfig SYSTEM "fonts.dtd">\n<fontconfig><include ignore_missing="yes">/etc/fonts/fonts.conf</include><dir>%s/usr/share/fonts/inter</dir><cachedir>%s/fonts</cachedir></fontconfig>\n' "$OWN_BR" "$T" > "$T/fonts.conf"
}
own_started() { OWN_PIDS+=("$1"); }
own_screen() {
	local n
	mkfifo "$T/number"; exec 6<> "$T/number"
	Xvfb -displayfd 6 -screen 0 "${OWN_SIZE:-1024x768}x24" -noreset -nolisten tcp > "$T/xvfb.log" 2>&1 < /dev/null & own_started $!
	read -r -t 60 -u 6 n || { echo "no screen"; tail -3 "$T/xvfb.log"; exit 2; }
	export DISPLAY=:$n
	# (a bus that starts nothing by itself: the computer's own services aren't part of a test)
	printf '<busconfig><type>session</type><listen>unix:path=%s</listen><policy context="default"><allow send_destination="*" eavesdrop="true"/><allow eavesdrop="true"/><allow own="*"/></policy></busconfig>\n' "$T/run/bus" > "$T/bus.conf"
	dbus-daemon --config-file="$T/bus.conf" --nofork --nopidfile > "$T/bus.log" 2>&1 < /dev/null & own_started $!
	export DBUS_SESSION_BUS_ADDRESS=unix:path=$T/run/bus
	cp -r "$OWN_ROOT/apps/wm" "$T/wm"; nice make -s -j2 -C "$T/wm" CFLAGS=-O1 > "$T/wm.log" 2>&1 || { echo "no window manager"; tail -3 "$T/wm.log"; exit 2; }
	"$T/wm/g4-wm" >> "$T/wm.log" 2>&1 < /dev/null & OWN_WM=$!; own_started $OWN_WM
	xsetroot -solid '#3a5f8a'; own_look light
}
own_look() {
	export GTK_THEME=G4; local a="light accent=#007aff mode=light"
	[ "$1" = dark ] && { GTK_THEME=G4:dark; a="dark accent=#0a84ff mode=dark"; }
	xprop -root -f _G4_APPEARANCE 8u -set _G4_APPEARANCE "$a"
}
own_shot() { mkdir -p "$(dirname "$1")"; import -window root "$1"; }
own_shown() { local i; for i in $(seq 100); do [ -n "$(xdotool search --onlyvisible --class "$1" 2>/dev/null)" ] && break; sleep .2; done; sleep "$2"; }
# How often a program of ours woke up in so many seconds
own_wakes() {
	each() { awk '/^Pid/ {p = $2} /^voluntary/ {print p, $2}' /proc/"$1"/task/*/status 2>/dev/null; }
	{ each "$1"; echo then; sleep "$2"; each "$1"; } | awk '/then/ {now = 1; next} !now {was[$1] = $2; next} {n += $2 - was[$1]} END {print n + 0}'
}
own_end() {
	local p
	for ((p = ${#OWN_PIDS[@]} - 1; p >= 0; p--)); do kill "${OWN_PIDS[p]}" 2>/dev/null; kill -CONT "${OWN_PIDS[p]}" 2>/dev/null; wait "${OWN_PIDS[p]}" 2>/dev/null; done
	case ${T:-} in /var/tmp/*.??????) [ -n "${KEEP:-}" ] && echo "kept: $T" || rm -rf --one-file-system "${T:?}" ;; esac
}
ok() {
	LOOKED=$((LOOKED + 1))
	if [ "$2" = "$3" ]; then echo "   ok: $1"; else echo "   FAILED: $1: wanted '$3', got '$2'"; FAILED=$((FAILED + 1)); fi
}
