#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The pointer at the log-in window is as large as the desktop's (24 points), in the forge VM: over the empty
# screen and over the field, on screens of three sizes. Without a size, X's cursor library goes by the screen's
# height, and on a small screen takes 16.
# The window itself (g4-login) on a screen of its own, with the surroundings g4-dm gives it (read from
# apps/dm/main.c) and G4 Linux's own GTK settings; the pointers are made here, one colour for each size.
#   scripts/tests/login-pointer.sh [TREE]      (default: this one)
[ "$(uname)" = Linux ] || { echo "run this in the forge VM (bin/forge run)"; exit 2; }
cd "$(dirname "$0")/../.." || exit 2
TREE=$(realpath "${1:-.}"); T=$(mktemp -d /var/tmp/login-pointer.XXXXXX); X=; W=; fail=0
trap '[ -n "$W" ] && kill $W 2>/dev/null; [ -n "$X" ] && kill $X 2>/dev/null; wait 2>/dev/null; rm -rf --one-file-system "$T"' EXIT
ok() { if [ "$2" = "$3" ]; then echo "   ok: $1"; else echo "   FAILED: $1: wanted '$3', got '$2'"; fail=1; fi; }
cp -r "$TREE/shell" $T/shell; make -C $T/shell clean > /dev/null 2>&1; make -C $T/shell g4-login > $T/build.log 2>&1 || { grep -m5 -iE 'error|undefined' $T/build.log; exit 2; }
# A theme named as ours, with the arrow and the text pointer in four sizes.
mkdir -p $T/icons/macOS/cursors $T/home $T/conf/gtk-3.0; mkdir -m 700 $T/run
python3 - $T/icons/macOS <<'P'
import struct, sys
sizes = (16, 20, 24, 32); toc = b""; body = b""; at = 16 + 12 * len(sizes)
for s in sizes:
    c = struct.pack("<9I", 36, 0xfffd0002, s, 1, s, s, 0, 0, 0) + struct.pack("<I", 0xff000000 | s) * (s * s)
    toc += struct.pack("<3I", 0xfffd0002, s, at + len(body)); body += c
d = struct.pack("<4sIII", b"Xcur", 16, 0x10000, len(sizes)) + toc + body
for n in ("default", "left_ptr", "text", "xterm"): open(sys.argv[1] + "/cursors/" + n, "wb").write(d)
open(sys.argv[1] + "/index.theme", "w").write("[Icon Theme]\nName=macOS\n")
P
cp "$TREE/branding/desktop/settings.ini" $T/conf/gtk-3.0/
cat > $T/size.c <<'C'
#include <X11/Xlib.h>
#include <X11/extensions/Xfixes.h>
#include <stdio.h>
#include <stdlib.h>
int main(int n, char **v)
{
	Display *d = XOpenDisplay(NULL); int a, b;
	if (!d || !XFixesQueryExtension(d, &a, &b)) return 1;
	XWarpPointer(d, None, DefaultRootWindow(d), 0, 0, 0, 0, atoi(v[1]), atoi(v[2])); XSync(d, 0); usleep(400000);
	XFixesCursorImage *i = XFixesGetCursorImage(d);
	printf("%d\n", i ? i->width : 0); return 0;
}
C
gcc -O1 -include unistd.h -o $T/size $T/size.c -lXfixes -lX11 || exit 2
# What g4-dm says about the pointer.
said=$(grep -oE 'env_set\(&env, &n, "XCURSOR_[A-Z]+", ("[^"]*"|conf\.cursor_theme)' "$TREE/apps/dm/main.c" | sed -E 's/.*"(XCURSOR_[A-Z]+)", /\1=/; s/conf\.cursor_theme/macOS/; s/"//g')
for s in 1024x768 1440x960 1920x1200; do
	rm -f $T/display; Xvfb -displayfd 5 -screen 0 ${s}x24 -noreset -nolisten tcp 5> $T/display > /dev/null 2>&1 & X=$!
	for i in $(seq 100); do [ -s $T/display ] && break; sleep .1; done
	D=:$(cat $T/display); w=${s%x*} h=${s#*x}
	env -i PATH=/usr/bin:/bin DISPLAY=$D HOME=$T/home XDG_RUNTIME_DIR=$T/run XDG_CONFIG_DIRS=$T/conf LANG=C.UTF-8 GSETTINGS_BACKEND=memory DBUS_SESSION_BUS_ADDRESS=disabled: XCURSOR_PATH=$T/icons $said $T/shell/g4-login --test > $T/log 2>&1 & W=$!
	sleep 3; kill -0 $W 2>/dev/null || { echo "   FAILED: the window ended: $(tail -2 $T/log)"; fail=1; }
	ok "$s: over the empty screen" "$(DISPLAY=$D $T/size 5 $((h / 3)))" 24
	ok "$s: over the window's middle" "$(DISPLAY=$D $T/size $((w / 2)) $((h / 2)))" 24
	kill $W $X 2>/dev/null; wait $W $X 2>/dev/null; W=; X=
done
[ $fail = 0 ] && echo "LOGIN POINTER: passed" || echo "LOGIN POINTER: FAILED"
exit $fail
