#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# GDK asks the X server itself which visuals suit OpenGL (forge/portage/patches/x11-libs/gtk+:3/0018-*): on X servers of several depths, without
# GLX and without Composite it chooses the same as GTK without the patch and leaves the same note for the programs after it, without loading libGL; a
# program that then draws with OpenGL gets the same contexts and pictures. The X server's answer is also changed by chance, for both alike (gdk-visuals/
# change.c), with Mesa told to pass it on as it is: its driver would leave out what it doesn't know. GDK is built twice for this machine. In the forge VM,
# about 5 minutes, longer when it's busy:
#   scripts/tests/gdk-visuals.sh
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"; . "$ROOT/forge/lib.sh"
T=$(mktemp -d "$WORK/gdk-visuals.XXXXXX"); X=; trap '[ -z "$X" ] || kill "$X" 2>/dev/null; rm -rf "${T:?}"' EXIT; fail=0; cd "$T" || exit 1
src=$(ls "$BR"/var/cache/distfiles/gtk-3.*.tar.xz | sort -V | tail -1); [ -f "$src" ] || { echo "no source of GTK 3 in the build root" >&2; exit 2; }
for v in old new; do
	mkdir $v; tar -xJf "$src" --strip-components=1 -C $v
	for p in "$ROOT"/forge/portage/patches/x11-libs/gtk+:3/*.patch; do case $v/$p in old/*/0018-*) ;; *) patch -s -p1 -d $v < "$p" || { echo "FAILED: $(basename "$p") doesn't fit"; exit 1; } ;; esac; done
	{ meson setup b$v $v --buildtype=debugoptimized -Dwayland_backend=false -Dintrospection=false -Ddemos=false -Dexamples=false -Dtests=false -Dprint_backends=file &&
		nice -n 12 ninja -j "${JOBS:-4}" -C b$v "$(ninja -C b$v -t targets all | grep -oE '^gdk/libgdk-3\.so\.0\.[0-9.]*[0-9]:' | tr -d :)"; } > $v.log 2>&1 || { tail -20 $v.log; echo "FAILED: GDK doesn't build ($v)"; exit 1; }
	gcc -O1 -Wall -Wextra -o visuals-$v "$ROOT/scripts/tests/gdk-visuals/visuals.c" $(pkg-config --cflags --libs gdk-3.0 epoxy) -L"$T/b$v/gdk" -Wl,-rpath,"$T/b$v/gdk" || exit 1
	ldd visuals-$v | grep -q "$T/b$v/gdk/libgdk" || { echo "FAILED: the test doesn't use its own GDK"; exit 1; }
done
export LIBGL_ALWAYS_SOFTWARE=1
one() { # NAME XVFB-OPTIONS...
	local n=$1 v D; shift
	for v in old new; do
		: > disp; Xvfb -displayfd 6 -noreset -nolisten tcp "$@" 6> disp > xvfb.log 2>&1 < /dev/null & X=$!; for ((i = 0; i < 100; i++)); do [ -s disp ] && break; sleep .1; done
		[ -s disp ] || { echo "FAILED: no X server: $n"; fail=1; X=; return; }; D=:$(cat disp)
		{ DISPLAY=$D ./visuals-$v 2> first-$v; xprop -display "$D" -root GDK_VISUALS; DISPLAY=$D ./visuals-$v 2> second-$v; DISPLAY=$D ./visuals-$v gl 2> /dev/null
		  xprop -display "$D" -root -remove GDK_VISUALS 2>&1; DISPLAY=$D ./visuals-$v gl 2> /dev/null; } > out-$v 2>&1
		kill "$X"; wait "$X" 2>/dev/null; X=
	done
	grep -q '^system 0x' out-new || { echo "FAILED: $n: no answer"; fail=1; return; }
	if ! cmp -s out-old out-new; then echo "FAILED: $n: old and new differ"; diff out-old out-new; fail=1; return; fi
	if ! grep -q 'libGL not loaded, a driver not loaded' first-new; then echo "FAILED: $n: OpenGL is loaded: $(cat first-new)"; fail=1; return; fi
	echo "ok    $n: $(head -1 out-new); $(sed -n 2p out-new | sed 's/(INTEGER)//'); OpenGL: $(grep -c 'picture' out-new) pictures, $(grep -c 'no OpenGL' out-new) without"
}
one "24 bits" -screen 0 640x480x24; [ "$(grep -c picture out-new)" = 4 ] || { echo "FAILED: nothing was drawn with OpenGL"; fail=1; }
one "30 bits" -screen 0 640x480x30; one "16 bits" -screen 0 640x480x16; one "15 bits" -screen 0 640x480x15; one "8 bits" -screen 0 640x480x8
one "no Composite" -screen 0 640x480x24 -extension Composite; one "no GLX" -screen 0 640x480x24 -extension GLX

# the answer changed: some visuals with several samples a point, some slow
gcc -O1 -Wall -Wextra -shared -fPIC -o change.so "$ROOT/scripts/tests/gdk-visuals/change.c" -ldl -lX11 || exit 1
: > disp; Xvfb -displayfd 6 -noreset -nolisten tcp +iglx -screen 0 640x480x24 6> disp > xvfb.log 2>&1 < /dev/null & X=$!; for ((i = 0; i < 100; i++)); do [ -s disp ] && break; sleep .1; done
export LIBGL_ALWAYS_INDIRECT=1 DISPLAY=:$(cat disp); same=0; : > choices
for ((s = 1; s <= ${SEEDS:-60}; s++)); do
	for v in old new; do xprop -root -remove GDK_VISUALS > /dev/null 2>&1; CHANGE=$s LD_PRELOAD=$T/change.so ./visuals-$v > changed-$v 2> /dev/null; done
	grep -q '^system 0x' changed-new && cmp -s changed-old changed-new && same=$((same + 1)) || { echo "FAILED: answer $s: $(cat changed-old) | $(cat changed-new)"; fail=1; }; cat changed-new >> choices
done
kill "$X"; wait "$X" 2>/dev/null; X=; n=$(sort -u choices | wc -l)
if [ "$n" -gt 5 ]; then echo "ok    $same changed answers: the same choice each time, $n different ones"; else echo "FAILED: the changed answers changed nothing ($n choices)"; fail=1; fi
[ $fail = 0 ] && echo "== passed"; exit $fail
