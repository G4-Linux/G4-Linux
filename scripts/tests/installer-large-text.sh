#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Install G4 Linux with larger text on the smallest screen (1024x768): on every page, and in the question at the end, each button is on the
# screen. The installer drives tests/fake-install: no disk is touched. A screen, a bus and a home of its own. In the build VM:
#   scripts/tests/installer-large-text.sh [APPS/SETUP]        TEXT="150 200" LANGS="en de": the sizes and the languages; G4_SHOTS: a folder for pictures
set -u
S=$(cd "$(dirname "$0")/../.." && pwd) A=$(cd "${1:-$S/apps/setup}" && pwd) W=${INSTALLER_DIR:-}
if [ -z "$W" ]; then      # (the bus too starts in the test's own folders: so does whatever it starts)
	W=$(mktemp -d /var/tmp/installer-large-text.XXXXXX); mkdir -p $W/home; mkdir -m 700 $W/run
	INSTALLER_DIR=$W SHARE=$HOME/work/buildroot-ppc/usr/share HOME=$W/home XDG_RUNTIME_DIR=$W/run dbus-run-session -- bash "$0" "$A" 3>&2 2> $W/bus.log; r=$?
	rm -rf "${W:?}"; exit $r
fi
exec 2>&3 3>&-
X= M= P= bad=0
trap 'kill $P $M $X 2>/dev/null; wait 2>/dev/null' EXIT
mkdir -p $W/apps $W/share/themes $HOME/.config/gtk-3.0
cp -r $A $W/apps/setup && cp -r $S/apps/wm $W/apps/wm && cp -r $S/branding/desktop/theme $W/share/themes/G4 || exit 1
C="-O1 -g -fsanitize=address -fno-omit-frame-pointer"
{ make -s -j3 -C $W/apps/setup CFLAGS="$C" LDFLAGS="$C" g4-installer && make -s -j3 -C $W/apps/wm CFLAGS=-O1 g4-wm &&
	cc -shared -fPIC -Wno-deprecated-declarations -o $W/reach.so $S/scripts/tests/reach.c $(pkg-config --cflags --libs gtk+-3.0); } > $W/build.log 2>&1 || { tail -20 $W/build.log; exit 1; }
for l in de ${LANGS:-}; do [ $l = en ] || python3 -B $S/languages/g4tr.py compile $S/languages/po/$l.po $W/mo/$l/LC_MESSAGES/g4linux.mo > /dev/null; done
printf '[Settings]\ngtk-theme-name = G4\ngtk-font-name = Inter 10\ngtk-enable-animations = false\n' > $HOME/.config/gtk-3.0/settings.ini
cat > $W/fonts.conf <<F
<?xml version="1.0"?><!DOCTYPE fontconfig SYSTEM "fonts.dtd">
<fontconfig><include ignore_missing="yes">/etc/fonts/fonts.conf</include><dir>$SHARE/fonts/inter</dir><cachedir>$W/fonts</cachedir></fontconfig>
F
D=$W/root/usr/share/g4linux; mkdir -p $D/setup $W/root/proc/bus/input; cp $S/branding/system/models.txt $S/branding/art/welcome-g4.png $D/; cp $A/COPYING $D/setup/
export XDG_DATA_DIRS=$W/share:$SHARE:/usr/share FONTCONFIG_FILE=$W/fonts.conf G4_LOCALEDIR=$W/mo LANG=$(locale -a | grep -m1 -i 'en_.*utf') NO_AT_BRIDGE=1 GDK_BACKEND=x11
export G4_SETUP_ROOT=$W/root G4_SETUP_DATA=$D G4_SETUP_MODEL=PowerBook6,2 G4_SETUP_SAY_PAGE=1 G4_INSTALL_BACKEND=$A/tests/fake-install FAKE_LOG=$W/fake.log FAKE_SPEED=.3
export ASAN_OPTIONS=detect_leaks=0; unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME WAYLAND_DISPLAY LC_ALL GTK_MODULES
Xvfb -displayfd 5 -screen 0 1024x768x24 -nolisten tcp 5> $W/display > /dev/null 2>&1 & X=$!
for _ in $(seq 100); do [ -s $W/display ] && break; sleep .1; done
export DISPLAY=:$(cat $W/display); $W/apps/wm/g4-wm > $W/wm.log 2>&1 & M=$!
page() { local _; for _ in $(seq 400); do [ "$(grep '^page: ' $W/log | tail -n 1)" = "page: $1" ] && return 0; sleep .1; done; echo "   FAILED: it didn't come to the page $1"; bad=$((bad + 1)); return 1; }
seen() { # seen WHERE: once the window stays the same, nothing in it is out of reach
	local a= b= _; for _ in $(seq 30); do sleep .4; b=$(cat $W/reach 2>/dev/null); [ -n "$b" ] && [ "$a" = "$b" ] && break; a=$b; done
	[ -z "${G4_SHOTS:-}" ] || import -window root "$G4_SHOTS/${1//[^a-z0-9]/-}.png"
	[ -n "$b" ] || { echo "   FAILED: $1: no window"; bad=$((bad + 1)); return; }
	grep -q '^out of reach' <<< "$b" || return 0
	echo "   FAILED: $1: $(grep '^out of reach' <<< "$b" | sed 's/out of reach Gtk[A-Za-z]* //' | tr '\n' ';') in $(grep -m1 '^window' <<< "$b" | sed 's/.*" //')"; bad=$((bad + 1)); }
for z in ${TEXT:-130 150 200}; do
	echo "Xft.dpi: $((96 * z / 100))" | xrdb -merge
	for l in ${LANGS:-en de}; do for disks in macos-free macos-full started-here fail; do
		before=$bad; rm -f $W/reach; FAKE_SCENARIO=$disks LANGUAGE=$l GTK_MODULES=$W/reach.so G4_REACH_FILE=$W/reach $W/apps/setup/g4-installer > $W/log 2>&1 & P=$!
		page language && seen "$z%, $l, $disks: the language" && for p in intro licence dest $([ $disks = macos-full ] || echo macos) ready; do
			xdotool key Return; page $p || break; seen "$z%, $l, $disks: $p"; done
		xdotool key Return; sleep .8; seen "$z%, $l, $disks: the question"
		if [ $disks = fail ]; then xdotool key Return; page failed; seen "$z%, $l: it failed"
		elif [ $disks = macos-free ]; then xdotool key Return; page install; seen "$z%, $l: installing"; page done; seen "$z%, $l: the summary"; fi
		kill -0 $P 2>/dev/null || { echo "   FAILED: $z%, $l, $disks: it stopped"; bad=$((bad + 1)); }
		grep -aE -m3 'ERROR: AddressSanitizer|CRITICAL' $W/log && bad=$((bad + 1))
		kill $P 2>/dev/null; wait $P 2>/dev/null; P=; [ $bad != $before ] || echo "   ok: $z%, $l, $disks"
	done; done
done
[ $bad = 0 ] && echo "INSTALLER, LARGER TEXT: passed" || { echo "INSTALLER, LARGER TEXT: FAILED"; exit 1; }
