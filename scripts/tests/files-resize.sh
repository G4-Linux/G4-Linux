#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Each step of a resize draws Files' window once, not twice, in every view and with the toolbar and the sidebar folding away and coming
# back. A screen, a bus and a home of its own. In the build VM:
#   scripts/tests/files-resize.sh [APPS/FILES]
set -u
S=$(cd "$(dirname "$0")/../.." && pwd) A=$(cd "${1:-$S/apps/files}" && pwd) W=${RESIZE_DIR:-}
if [ -z "$W" ]; then      # (the bus too starts in the test's own folders: so does whatever it starts)
	W=$(mktemp -d /var/tmp/files-resize.XXXXXX); mkdir -p $W/home; mkdir -m 700 $W/run
	RESIZE_DIR=$W HOME=$W/home XDG_RUNTIME_DIR=$W/run GIO_USE_VFS=local GIO_USE_VOLUME_MONITOR=unix GTK_USE_PORTAL=0 dbus-run-session -- bash "$0" "$A" 3>&2 2> $W/bus.log; r=$?
	for _ in 1 2 3 4 5; do rm -rf "${W:?}" 2> /dev/null && break; sleep 1; done; exit $r      # (what the bus had started goes a moment after it)
fi
exec 2>&3 3>&-
X= P= M= bad=0
trap 'kill $P $M $X 2>/dev/null; wait 2>/dev/null' EXIT
mkdir -p $W/share/themes; cp -r $A $W/files && cp -r $S/apps/wm $W/wm && cp -r $S/branding/desktop/theme $W/share/themes/G4 || exit 1
make -s -B -j3 -C $W/files > $W/build.log 2>&1 && make -s -B -j3 -C $W/wm >> $W/build.log 2>&1 || { tail -20 $W/build.log; exit 1; }
# Says of each drawing how much of the window it was, in hundredths.
cat > $W/count.c <<'C'
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdio.h>
#include <unistd.h>
typedef struct { int x, y, w, h; } R;
void *gdk_window_begin_draw_frame(void *w, void *reg)
{
	static void *(*real)(void *, void *);
	int (*W)(void *) = dlsym(RTLD_DEFAULT, "gdk_window_get_width"), (*H)(void *) = dlsym(RTLD_DEFAULT, "gdk_window_get_height");
	void (*extents)(void *, R *) = dlsym(RTLD_DEFAULT, "cairo_region_get_extents");
	R r; char b[40];
	if (!real)
		real = dlsym(RTLD_NEXT, "gdk_window_begin_draw_frame");
	extents(reg, &r);
	if (write(2, b, snprintf(b, sizeof b, "\nDRAWN %.0f\n", 100.0 * r.w * r.h / W(w) / H(w))) < 0)
		return NULL;
	return real(w, reg);
}
C
gcc -O1 -fPIC -shared -o $W/count.so $W/count.c -ldl 2> $W/build.log || { cat $W/build.log; exit 1; }
mkdir -p "$HOME/.config/gtk-3.0" "$HOME/Documents"; for i in $(seq 60); do echo hello > "$HOME/Documents/A file $i.txt"; done
printf '[Settings]\ngtk-theme-name = G4\ngtk-font-name = Inter 10\ngtk-enable-animations = false\n' > "$HOME/.config/gtk-3.0/settings.ini"
Xvfb -displayfd 5 -screen 0 1024x768x24 -nolisten tcp -noreset -r 5> $W/display > /dev/null 2>&1 & X=$!
for _ in $(seq 100); do [ -s $W/display ] && break; sleep .1; done
export DISPLAY=:$(cat $W/display) LANG=C.UTF-8 NO_AT_BRIDGE=1 GDK_BACKEND=x11 XDG_DATA_DIRS=$W/share:/usr/local/share:/usr/share
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME WAYLAND_DISPLAY GTK_MODULES
$W/wm/g4-wm > /dev/null 2>&1 & M=$!
sleep 1
LD_PRELOAD=$W/count.so $W/files/g4-files "$HOME/Documents" > $W/log 2>&1 & P=$!
for _ in $(seq 240); do id=$(xdotool search --onlyvisible --name '^Documents$' 2>/dev/null | tail -1); [ -n "$id" ] && break; sleep .25; done; sleep 2
w=$(gdbus introspect --session --dest org.g4linux.Files --object-path /org/g4linux/Files/window --recurse --only-properties 2>/dev/null | sed -n 's|.*node \(/org/g4linux/Files/window/[0-9]*\).*|\1|p' | head -1)
[ -n "$w" ] && [ -n "$id" ] || { echo "   FAILED: Files' window didn't open"; exit 1; }
xdotool mousemove 1020 760
quiet() { local n; for _ in $(seq 40); do n=$(grep -ac '^DRAWN' $W/log); sleep .4; [ "$(grep -ac '^DRAWN' $W/log)" = $n ] && return; done; }
v=0
for name in icons list columns; do
	gdbus call --session --dest org.g4linux.Files --object-path "$w" --method org.gtk.Actions.Activate view "[<$v>]" '{}' > /dev/null 2>&1
	v=$((v + 1)) r=
	for s in "900 560" "908 566" "780 540" "640 500" "560 480" "430 420" "560 480" "780 540" "1000 700"; do
		quiet; n=$(grep -ac '^DRAWN' $W/log); xdotool windowsize $id $s; quiet
		r="$r$(grep -a '^DRAWN' $W/log | tail -n +$((n + 1)) | awk '{s += $2} END {print s + 0}') "
	done
	if [ "$(printf '%s\n' $r | awk '$1 >= 100 && $1 <= 125' | wc -l)" = 9 ]; then echo "   ok: $name"; else echo "   FAILED: $name: hundredths of the window drawn, for each new size: $r"; bad=1; fi
done
if ! kill -0 $P 2>/dev/null || grep -aqE 'CRITICAL|WARNING' $W/log; then echo "   FAILED: Files stopped, or was told off"; grep -aE -m3 'CRITICAL|WARNING' $W/log | cut -c1-150; bad=1; fi
[ $bad = 0 ] && echo "FILES' RESIZE: passed" || echo "FILES' RESIZE: FAILED"
exit $bad
