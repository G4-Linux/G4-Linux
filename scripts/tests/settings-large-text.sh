#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# System Settings with larger text on the smallest screen (1024x768): the first page and every pane stay on it, and with the text put
# back the window is as it was. A screen, a bus and a home of its own. In the build VM:
#   scripts/tests/settings-large-text.sh [APPS/SETTINGS]        LANGS="en de": in other languages, once System Settings speaks them
set -u
S=$(cd "$(dirname "$0")/../.." && pwd) A=$(cd "${1:-$S/apps/settings}" && pwd) W=${LARGE_TEXT_DIR:-} X= D= P= bad=0
if [ -z "$W" ]; then      # (the bus too starts in the test's own folders: so does whatever it starts)
	W=$(mktemp -d /var/tmp/settings-large-text.XXXXXX); mkdir -p $W/home; mkdir -m 700 $W/run
	LARGE_TEXT_DIR=$W FONTS=$HOME/work/buildroot-ppc/usr/share HOME=$W/home XDG_RUNTIME_DIR=$W/run dbus-run-session -- bash "$0" "$A" 3>&2 2> $W/bus.log; bad=$?
	rm -rf "${W:?}" 2> /dev/null || { sleep 3; rm -rf "${W:?}"; }; exit $bad      # (its bus may still be letting go of a folder)
fi
exec 2>&3 3>&-
trap 'kill $P $D $X 2>/dev/null; wait 2>/dev/null' EXIT
mkdir -p $W/apps $HOME/.config/g4linux $HOME/.config/gtk-3.0 $W/share/themes
cp -r $S/apps/keychain $W/apps/ && cp -r $A $W/apps/settings && cp -r $S/branding/desktop/theme $W/share/themes/G4 || exit 1
C="-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer"
make -s -j3 -C $W/apps/settings CFLAGS="$C" LDFLAGS="$C" LIBEXECDIR=$W/apps/settings LIBDIR=$W/lib PRINTERS= g4-settings g4-settingsd > $W/build.log 2>&1 || { tail -20 $W/build.log; exit 1; }
for l in ${LANGS:-}; do [ $l = en ] || python3 -B $S/languages/g4tr.py compile $S/languages/po/$l.po $W/mo/$l/LC_MESSAGES/g4linux.mo > /dev/null; done
printf '[Settings]\ngtk-theme-name = G4\ngtk-font-name = Inter 10\ngtk-enable-animations = false\n' > $HOME/.config/gtk-3.0/settings.ini
cat > $W/fonts.conf <<F
<?xml version="1.0"?><!DOCTYPE fontconfig SYSTEM "fonts.dtd">
<fontconfig><include ignore_missing="yes">/etc/fonts/fonts.conf</include><dir>$FONTS/fonts/inter</dir><cachedir>$W/fonts</cachedir></fontconfig>
F
export XDG_DATA_DIRS=$W/share:$FONTS:/usr/share FONTCONFIG_FILE=$W/fonts.conf G4_LOCALEDIR=$W/mo
export LANG=$(locale -a | grep -m1 -i 'en_.*utf') NO_AT_BRIDGE=1 GDK_BACKEND=x11 ASAN_OPTIONS=detect_leaks=0
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME WAYLAND_DISPLAY LC_ALL GTK_MODULES
Xvfb -displayfd 5 -screen 0 1024x768x24 -nolisten tcp 5> $W/display > /dev/null 2>&1 & X=$!
for _ in $(seq 100); do [ -s $W/display ] && break; sleep .1; done
export DISPLAY=:$(cat $W/display)
text() { echo "text-size=$1" > $W/new && mv $W/new $HOME/.config/g4linux/access; }
window() { xdotool search --onlyvisible --classname '^g4-settings$' 2>/dev/null | tail -1; }
size() { local id; id=$(window); [ -z "$id" ] || xwininfo -id "$id" 2>/dev/null |
	awk '/Absolute upper-left X/ {x=$4} /Absolute upper-left Y/ {y=$4} /^ *Width/ {w=$2} /^ *Height/ {h=$2} END {print w, h, x, y}'; }
settled() { local a= b= _; for _ in $(seq 30); do b=$(size); [ -n "${b// /}" ] && [ "$a" = "$b" ] && break; a=$b; sleep .3; done; echo "$b"; }   # the window's place, once it stays the same
go() { # go PANE, or go all: the first page
	local a=pane v="[<'$1'>]"; [ $1 != all ] || a=show-all v='[]'
	gdbus call --session --dest org.g4linux.Settings --object-path /org/g4linux/Settings --method org.gtk.Actions.Activate $a "$v" '{}' > /dev/null 2>&1 || echo "no answer"; settled; }
wrong() { echo "   FAILED: $*"; bad=$((bad + 1)); }
PANES=$($W/apps/settings/g4-settings --help | sed -n 's/^panes://p')
[ -n "$PANES" ] || { echo "no panes?"; exit 1; }
text 100; $W/apps/settings/g4-settingsd > $W/d.log 2>&1 & D=$!; sleep 2
for l in ${LANGS:-en}; do
	before=$bad n=; text 100; sleep .5; LANGUAGE=$l $W/apps/settings/g4-settings > $W/$l.log 2>&1 & P=$!
	for _ in $(seq 60); do [ -n "$(size | tr -d ' ')" ] && break; sleep .3; done
	first=$(settled)
	# (No empty strip under the first page: its last row's words are in the window's lowest 40 pixels.)
	for _ in $(seq 40); do id=$(window); [ -z "$id" ] || n=$(import -window "$id" png:- | convert - -gravity south -crop 0x40+0+0 +repage -format %k info:); [ "${n:-1}" -gt 1 ] && break; sleep .3; done
	[ "${n:-1}" -gt 1 ] || wrong "$l: the first page is ${first% * *}, with an empty strip at the bottom"
	for z in 150 200; do
		text $z; sleep 1.5
		for p in all $PANES; do
			read -r w h x y <<< "$(go $p)"
			[ -n "${y:-}" ] && [ $x -ge 0 ] && [ $y -ge 0 ] && [ $((x + w)) -le 1024 ] && [ $((y + h)) -le 768 ] || wrong "$l, text at $z%, $p: ${w}x$h at $x,$y on a screen of 1024x768"
		done
	done
	text 100; sleep 1.5; s=$(go all); [ "${s% * *}" = "${first% * *}" ] || wrong "$l: the text put back, the first page is ${s% * *}, not ${first% * *}"
	kill -0 $P 2>/dev/null || wrong "$l: it stopped"
	grep -aE 'ERROR: AddressSanitizer|runtime error|CRITICAL' $W/$l.log | sort | uniq -c | head -5 | grep . && bad=$((bad + 1))
	[ $bad = $before ] && echo "   ok: $l"
	kill $P 2>/dev/null; wait $P 2>/dev/null; P=
done
[ $bad = 0 ] && echo "SETTINGS, LARGER TEXT: passed" || { echo "SETTINGS, LARGER TEXT: FAILED"; exit 1; }
