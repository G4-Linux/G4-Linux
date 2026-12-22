#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Files' Get Info on folders, opened and closed: once the size has been counted, and while it still is. Files must live through both, with
# the desktop and whatever it is copying. A screen, a bus and a home of its own; Files under the memory checker. In the build VM:
#   scripts/tests/files-info.sh [APPS/FILES]
set -u
S=$(cd "$(dirname "$0")/../.." && pwd) A=$(cd "${1:-$S/apps/files}" && pwd) W=${INFO_DIR:-}
if [ -z "$W" ]; then      # (the bus too starts in the test's own folders: so does whatever it starts)
	W=$(mktemp -d /var/tmp/files-info.XXXXXX); mkdir -p $W/home; mkdir -m 700 $W/run
	INFO_DIR=$W HOME=$W/home XDG_RUNTIME_DIR=$W/run GIO_USE_VFS=local dbus-run-session -- bash "$0" "$A" 3>&2 2> $W/bus.log; r=$?
	rm -rf "${W:?}"; exit $r
fi
exec 2>&3 3>&-
X= P= bad=0
trap 'kill $P $X 2>/dev/null; wait 2>/dev/null' EXIT
cp -r $A $W/files
C="-O1 -g -fsanitize=address -fno-omit-frame-pointer"
make -s -B -j3 -C $W/files CFLAGS="$C" LDFLAGS="$C" > $W/build.log 2>&1 || { tail -20 $W/build.log; exit 1; }
mkdir -p "$HOME/.config/gtk-3.0" $W/few/{Letters,Photographs,Music} $W/many/Everything; for i in 1 2 3; do echo hello > $W/few/Letters/$i.txt; done
for i in $(seq 200); do mkdir $W/many/Everything/$i; (cd $W/many/Everything/$i && seq 60 | xargs touch); done
printf '[Settings]\ngtk-enable-animations = false\n' > $HOME/.config/gtk-3.0/settings.ini
Xvfb -displayfd 5 -screen 0 1024x768x24 -nolisten tcp 5> $W/display > /dev/null 2>&1 & X=$!
for _ in $(seq 100); do [ -s $W/display ] && break; sleep .1; done
export DISPLAY=:$(cat $W/display) LANG=C.UTF-8 NO_AT_BRIDGE=1 GDK_BACKEND=x11 ASAN_OPTIONS=detect_leaks=0:max_free_fill_size=65536:free_fill_byte=165      # (freed memory is written over: a library that reaches for it is caught too)
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME WAYLAND_DISPLAY GTK_MODULES
act() { gdbus call --session --dest org.g4linux.Files --object-path "$1" --method org.gtk.Actions.Activate "$2" '[]' '{}' > /dev/null 2>&1; }
infos() { xdotool search --onlyvisible --name ' Info$' 2>/dev/null; }
one() { # one WHAT FOLDER KEY SECONDS: everything in FOLDER chosen, Get Info, SECONDS to count, then each window closed with KEY
	local w n k; $W/files/g4-files $2 > $W/log 2>&1 & P=$!
	for _ in $(seq 80); do xdotool search --onlyvisible --name "^${2##*/}\$" > /dev/null 2>&1 && break; sleep .25; done; sleep 2
	w=$(gdbus introspect --session --dest org.g4linux.Files --object-path /org/g4linux/Files/window --recurse --only-properties 2>/dev/null | sed -n 's|.*node \(/org/g4linux/Files/window/[0-9]*\).*|\1|p' | head -1)
	act "$w" select-all; sleep .5; act "$w" info
	for _ in $(seq 40); do [ -n "$(infos)" ] && break; sleep .1; done; sleep $4; n=$(infos | wc -l)
	for k in $(infos); do xdotool windowfocus $k; sleep .2; xdotool key $3; sleep .3; done 2> /dev/null; sleep 1.5
	if [ $n -gt 0 ] && [ -z "$(infos)" ] && kill -0 $P 2>/dev/null && ! grep -aqE 'ERROR: AddressSanitizer|CRITICAL' $W/log; then echo "   ok: $1 ($n)"
	else echo "   FAILED: $1 (of $n windows $(infos | wc -l) are left; Files $(kill -0 $P 2>/dev/null && echo runs || echo stopped))"; grep -aE -m1 -A7 'ERROR: AddressSanitizer|CRITICAL' $W/log | cut -c1-150; bad=1; fi
	kill $P 2>/dev/null; wait $P 2>/dev/null; P=
}
one "the size counted, closed with Escape" $W/few Escape 2
one "the size counted, closed with Command-W" $W/few super+w 2
one "still counting, closed with Escape" $W/many Escape 0
[ $bad = 0 ] && echo "FILES, GET INFO: passed" || { echo "FILES, GET INFO: FAILED"; exit 1; }
