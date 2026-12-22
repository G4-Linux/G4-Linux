#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Calendar (apps/calendar) and Contacts (apps/contacts) on a headless screen in the forge
# VM (x86-64): Xvfb :81, the build root's G4 theme, icons and Inter, g4-wm for the
# frames, a scratch home in /var/tmp/g4cal, a session bus of its own, and a local CalDAV
# and CardDAV server (Radicale, with made-up test users only, on a free port of 127.0.0.1: radicale says which, and
# keeps it in port in the scratch folder). G4CAL_DIR and G4CAL_DISPLAY: another folder and screen, for two at once.
#   scripts/tests/calendar-app.sh build              compile g4-calendar, g4-contacts, vmshot, g4-wm
#   scripts/tests/calendar-app.sh home               a fresh scratch home
#   scripts/tests/calendar-app.sh cal ARGS...        run g4-calendar ARGS with the test's environment
#   scripts/tests/calendar-app.sh contacts ARGS...   the same for g4-contacts
#   scripts/tests/calendar-app.sh start [ARGS]       start Xvfb (once), the bus, g4-wm and g4-calendar ARGS
#   scripts/tests/calendar-app.sh start-contacts [ARGS]
#   scripts/tests/calendar-app.sh shot NAME [X Y W H] screenshot -> out/calendar-apps/NAME.png
#   scripts/tests/calendar-app.sh x CMD...           run a command (xdotool...) with the test's environment
#   scripts/tests/calendar-app.sh radicale | radicale-stop
#   scripts/tests/calendar-app.sh stop | log
# Run in the VM: bin/forge run scripts/tests/calendar-app.sh build
set -u
REPO=$(cd "$(dirname "$0")/../.." && pwd)
. "$(dirname "$0")/own-procs.sh"
T=${G4CAL_DIR:-/var/tmp/g4cal}
B=$T/build
BR=$HOME/work/buildroot-ppc
OUT=$REPO/out/calendar-apps
DPY=${G4CAL_DISPLAY:-:81}
mkdir -p $T/home $T/runtime $T/pids $OUT
chmod 700 $T/runtime
export DISPLAY=$DPY HOME=$T/home XDG_CONFIG_HOME=$T/home/.config XDG_DATA_HOME=$T/home/.local/share
export XDG_CACHE_HOME=$T/home/.cache XDG_STATE_HOME=$T/home/.local/state XDG_RUNTIME_DIR=$T/runtime
export XDG_DATA_DIRS=$BR/usr/share:/usr/local/share:/usr/share
export FONTCONFIG_FILE=$T/fonts.conf LANG=en_NZ.UTF-8 LC_ALL=en_NZ.UTF-8 NO_AT_BRIDGE=1 GTK_OVERLAY_SCROLLING=0
export TZ=Pacific/Auckland G4_CALENDAR_NO_UNIQUE=1 G4_CONTACTS_NO_UNIQUE=1 PATH=$B:$PATH
[ -f $T/fonts.conf ] || cat > $T/fonts.conf <<CONF
<?xml version="1.0"?><!DOCTYPE fontconfig SYSTEM "fonts.dtd">
<fontconfig><include ignore_missing="yes">/etc/fonts/fonts.conf</include><dir>$BR/usr/share/fonts/inter</dir><cachedir>$T/fccache</cachedir></fontconfig>
CONF
# What it starts is signalled only through what it saved then, never by name: the VM is shared. NAME's group and
# when its leader started (so that a number used again since isn't taken for it).
began() { sed 's/.*) //' "/proc/$1/stat" 2>/dev/null | cut -d' ' -f20; }
own_start() {   # NAME LOG CMD...
	local n=$1 log=$2; shift 2
	setsid "$@" > "$log" 2>&1 < /dev/null &
	echo "$! $(began $!)" > $T/pids/$n
}
own_alive() { local p t; read -r p t 2>/dev/null < $T/pids/$1 && [ -n "$t" ] && [ "$(began "$p")" = "$t" ]; }
own_stop() {
	local n p t
	for n in "$@"; do
		own_alive $n && { read -r p t < $T/pids/$n; group_stop "$p"; }
		rm -f $T/pids/$n
	done
}
gtk_settings() {
	mkdir -p $HOME/.config/gtk-3.0
	printf '[Settings]\ngtk-theme-name = %s\ngtk-icon-theme-name = G4\ngtk-font-name = Inter 10\ngtk-enable-animations = false\ngtk-decoration-layout = close,minimize,maximize:\n' \
		"${G4CAL_THEME:-G4}" > $HOME/.config/gtk-3.0/settings.ini
}
# A session bus of its own (the address kept for the commands that follow).
bus() {
	if [ -f $T/bus ] && kill -0 "$(cat $T/bus.pid 2>/dev/null)" 2>/dev/null; then
		export DBUS_SESSION_BUS_ADDRESS="$(cat $T/bus)"
		return
	fi
	dbus-daemon --session --fork --print-address=3 --print-pid=4 3>$T/bus 4>$T/bus.pid
	export DBUS_SESSION_BUS_ADDRESS="$(cat $T/bus)"
}

case "${1:-}" in
build)
	rm -rf $B && mkdir -p $B/apps && cp -a $REPO/apps/calendar $REPO/apps/dav $REPO/apps/reminders $B/apps/ &&
		[ -d $REPO/apps/contacts ] && cp -a $REPO/apps/contacts $B/apps/
	(cd $B/apps/calendar && make clean >/dev/null && make -j8 LIBSECRET=${G4CAL_LIBSECRET:-0} > build.log 2>&1; echo "calendar: make exit=$? warnings=$(grep -c -E 'warning|error' build.log)"; grep -E 'warning|error' build.log | head -20)
	if [ -d $B/apps/contacts ]; then
		(cd $B/apps/contacts && make clean >/dev/null && make -j8 LIBSECRET=${G4CAL_LIBSECRET:-0} > build.log 2>&1; echo "contacts: make exit=$? warnings=$(grep -c -E 'warning|error' build.log)"; grep -E 'warning|error' build.log | head -20)
		ln -sf $B/apps/contacts/g4-contacts $B/g4-contacts
	fi
	ln -sf $B/apps/calendar/g4-calendar $B/g4-calendar
	gcc -O1 -o $B/vmshot $REPO/overlay/.shchk/files/vm/vmshot.c $(pkg-config --cflags --libs gtk+-3.0)
	mkdir -p $T/wm && cp -a $REPO/apps/wm/. $T/wm/ && (cd $T/wm && make -s clean && make -s CFLAGS="-O1" 2>&1 | grep -E 'warning|error' | head -5)
	ls -la $B/apps/calendar/g4-calendar $B/apps/contacts/g4-contacts $T/wm/g4-wm 2>/dev/null | awk '{print $5, $9}' ;;
home)
	own_stop calendar contacts
	rm -rf $T/home && mkdir -p $T/home && gtk_settings && echo "fresh home in $T/home" ;;
cal)
	shift; bus; gtk_settings; exec $B/apps/calendar/g4-calendar "$@" ;;
contacts)
	shift; bus; gtk_settings; exec $B/apps/contacts/g4-contacts "$@" ;;
start|start-contacts)
	which=$1; shift; gtk_settings
	if ! own_alive xvfb; then       # (one that answers but isn't ours is somebody else's: hands off)
		[ -e /tmp/.X11-unix/X${DPY#:} ] && { echo "display $DPY is somebody else's: G4CAL_DISPLAY=:N for another"; exit 1; }
		own_start xvfb $T/xvfb.log Xvfb $DPY -screen 0 1024x768x24 -nolisten tcp +extension RANDR
		sleep 2
	fi
	xsetroot -solid '#5f7896' 2>/dev/null
	bus
	if [ -z "${G4CAL_NO_WM:-}" ] && ! xprop -root _NET_SUPPORTING_WM_CHECK 2>/dev/null | grep -q 'window id'; then
		own_start wm $T/wm.log $T/wm/g4-wm
		sleep 1
	fi
	if [ $which = start ]; then app=calendar; name='^Calendar$'; else app=contacts; name='^Contacts$'; fi
	own_stop $app
	own_start $app $T/app.log $B/apps/$app/g4-$app "$@"
	for _ in $(seq 1 40); do xdotool search --name "$name" >/dev/null 2>&1 && break; sleep .3; done
	sleep 1.5; own_alive $app && echo started || { echo died; cat $T/app.log; } ;;
shot)
	$B/vmshot $OUT/$2.png ${3:-} ${4:-} ${5:-} ${6:-} && echo "out/calendar-apps/$2.png" ;;
x)
	shift; bus; "$@" ;;
radicale)
	# Test users only: alice and bob, passwords made up here.
	mkdir -p $T/radicale/collections
	printf 'alice:%s\nbob:%s\n' "$(htpasswd -nbB alice wonderland-test | cut -d: -f2)" "$(htpasswd -nbB bob builder-test | cut -d: -f2)" > $T/radicale/users
	own_stop radicale
	port=$(python3 -c 'import socket; s = socket.socket(); s.bind(("127.0.0.1", 0)); print(s.getsockname()[1])')
	cat > $T/radicale/config <<CONF
[server]
hosts = 127.0.0.1:$port
[auth]
type = htpasswd
htpasswd_filename = $T/radicale/users
htpasswd_encryption = bcrypt
[storage]
filesystem_folder = $T/radicale/collections
[logging]
level = warning
CONF
	own_start radicale $T/radicale/log python3 -m radicale --config $T/radicale/config
	for _ in $(seq 1 30); do curl -s -o /dev/null http://127.0.0.1:$port/ && break; sleep .3; done
	own_alive radicale && curl -s -o /dev/null http://127.0.0.1:$port/ || { echo "radicale didn't start:"; tail -3 $T/radicale/log; rm -f $T/port; exit 1; }
	echo $port > $T/port; echo "radicale: http://127.0.0.1:$port" ;;
radicale-stop)
	own_stop radicale; echo "radicale stopped" ;;
stop)
	own_stop calendar contacts
	[ -f $T/bus.pid ] && kill "$(cat $T/bus.pid)" 2>/dev/null; rm -f $T/bus $T/bus.pid
	echo stopped ;;
stop-all)
	"$0" stop; "$0" radicale-stop
	own_stop wm xvfb; echo "all stopped" ;;
log)
	cat $T/app.log ;;
*)
	sed -n '3,20p' "$0" ;;
esac
