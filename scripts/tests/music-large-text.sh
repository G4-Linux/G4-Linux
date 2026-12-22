#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Music before it has any songs, on the smallest screen (1024x768): with a long name for its folder, and with larger text, its window
# is no wider than the screen, so the volume and the buttons to the right of it can be reached.
#   scripts/tests/music-large-text.sh [APPS/MUSIC]       (in the VM; its own screen, bus and home. SIZES="100 150": the text sizes)
set -u
S=$(cd "$(dirname "$0")/../.." && pwd) A=$(cd "${1:-$S/apps/music}" && pwd) T=${LARGE_TEXT_DIR:-} X= P= bad=0
if [ -z "$T" ]; then      # (the bus too starts in the test's own folders: so does whatever it starts)
	T=$(mktemp -d /var/tmp/music-large-text.XXXXXX); mkdir -m 700 $T/run
	LARGE_TEXT_DIR=$T FONTS=$HOME/work/buildroot-ppc/usr/share HOME=$T XDG_RUNTIME_DIR=$T/run dbus-run-session -- bash "$0" "$A" 3>&2 2> $T/bus.log; bad=$?
	rm -rf "${T:?}" 2> /dev/null || { sleep 3; rm -rf "${T:?}"; }; exit $bad      # (its bus may still be letting go of a folder)
fi
exec 2>&3 3>&-
trap 'kill $P $X 2>/dev/null; wait 2>/dev/null' EXIT
export HOME="$T/Everything that was on the old computer in the study/Recordings of the choir, the band and the garden club"
mkdir -p "$HOME/Music" "$HOME/.config/gtk-3.0" $T/share/themes; cp -r $A $T/music && cp -r $S/branding/desktop/theme $T/share/themes/G4 || exit 1
make -s -j3 -C $T/music CFLAGS=-O1 g4-music > $T/build.log 2>&1 || { tail -20 $T/build.log; exit 1; }
printf '[Settings]\ngtk-theme-name = G4\ngtk-font-name = Inter 10\ngtk-enable-animations = false\n' > "$HOME/.config/gtk-3.0/settings.ini"
cat > $T/fonts.conf <<F
<?xml version="1.0"?><!DOCTYPE fontconfig SYSTEM "fonts.dtd">
<fontconfig><include ignore_missing="yes">/etc/fonts/fonts.conf</include><dir>$FONTS/fonts/inter</dir><cachedir>$T/fonts</cachedir></fontconfig>
F
export XDG_DATA_DIRS=$T/share:$FONTS:/usr/share FONTCONFIG_FILE=$T/fonts.conf LANG=C.UTF-8 NO_AT_BRIDGE=1 GDK_BACKEND=x11
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME WAYLAND_DISPLAY LC_ALL GTK_MODULES
Xvfb -displayfd 5 -screen 0 1024x768x24 -nolisten tcp -noreset 5> $T/display > /dev/null 2>&1 & X=$!
for _ in $(seq 100); do [ -s $T/display ] && break; sleep .1; done
export DISPLAY=:$(cat $T/display)
width() { local id; id=$(xdotool search --onlyvisible --name '^Music$' 2>/dev/null | tail -1); [ -z "$id" ] || xwininfo -id "$id" 2>/dev/null | awk '/^ *Width/ {print $2}'; }
for z in ${SIZES:-100 150}; do
	echo "Xft.dpi: $((96 * z / 100))" | xrdb -merge; $T/music/g4-music > $T/log 2>&1 & P=$!; a= w=
	for _ in $(seq 80); do sleep .4; w=$(width); [ -n "$w" ] && [ "$a" = "$w" ] && break; a=$w; done
	if [ -n "$w" ] && [ $w -le 1024 ]; then echo "   ok: text at $z%, the window is $w wide"; else echo "   FAILED: text at $z%, the window is ${w:-not there} wide on a screen of 1024"; bad=1; fi
	kill $P 2>/dev/null; wait $P 2>/dev/null; P=
done
[ $bad = 0 ] && echo "MUSIC, LARGER TEXT: passed" || { echo "MUSIC, LARGER TEXT: FAILED"; exit 1; }
