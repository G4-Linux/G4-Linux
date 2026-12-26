#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Photos asks before it deletes. Pictures that come into the library while the question is up don't change what's deleted (photos-ask-scan.c).
# Homes, a screen and small pictures of its own. In the VM:
#   scripts/tests/photos-ask-scan.sh [CASE...]       APPS=FOLDER: another source tree's apps, with photos in it
#   SANITIZE=1: with the address and undefined behaviour sanitizers
set -u
S=$(cd "$(dirname "$0")/../.." && pwd) W=$(mktemp -d /var/tmp/photos-ask.XXXXXX) || exit 1
X=
trap '[ -z "$X" ] || kill $X 2>/dev/null; wait 2>/dev/null; rm -rf "${W:?}"' EXIT
mkdir -p $W/Pictures $W/new; cp -r "${APPS:-$S/apps}"/photos $W/photos && rm -f $W/photos/*.o $W/photos/g4-photos
F=; [ -z "${SANITIZE:-}" ] || F="-fsanitize=address,undefined -fno-omit-frame-pointer"
export ASAN_OPTIONS=detect_leaks=0
cd $W/photos || exit 1
P="gtk+-3.0 sqlite3 libjpeg x11"
C="cc -std=gnu11 -O2 -g -Wall -Wextra $F -I. $(pkg-config --cflags $P)"
$C -Dmain=photos_main -c -o main-test.o main.c &&
$C -o $W/test $S/scripts/tests/photos-ask-scan.c main-test.o grid.c viewer.c thumbs.c scan.c db.c exif.c import.c rotate.c $(pkg-config --libs $P) -lm || exit 1
python3 - $W <<'E' || exit 1
import os, sys
from PIL import Image
names = ["Pictures/old%02d" % i for i in range(30)] + ["Pictures/gone%d" % i for i in range(3)] + ["new/new%03d" % i for i in range(200)]
for i, n in enumerate(names):
    f = "%s/%s.jpg" % (sys.argv[1], n)
    Image.new("RGB", (64, 48), (i % 256, 140, 60)).save(f)
    os.utime(f, (1797000000 + i * 100, 1797000000 + i * 100))
E
Xvfb -displayfd 5 -screen 0 1100x700x24 -nolisten tcp -noreset 5> $W/display > /dev/null 2>&1 & X=$!
for _ in $(seq 900); do [ -s $W/display ] && break; sleep .1; done
export DISPLAY=:$(cat $W/display) GDK_BACKEND=x11 NO_AT_BRIDGE=1 LC_ALL=C.UTF-8 TZ=Pacific/Auckland GTK_USE_PORTAL=0 G4_PHOTOS_INDEX_DELAY_MS=3
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME XDG_PICTURES_DIR WAYLAND_DISPLAY DBUS_SESSION_BUS_ADDRESS LANGUAGE
pass=0 fail=0 n=0
[ $# -gt 0 ] || { mapfile -t all < <(sed -n 's/^\tCASE("\(.*\)").*/\1/p' $S/scripts/tests/photos-ask-scan.c); set -- "${all[@]}"; }
for c in "$@"; do
	n=$((n + 1)); H=$W/home$n; mkdir -p -m 700 $H/run; cp -a $W/Pictures $W/new $H/
	HOME=$H XDG_RUNTIME_DIR=$H/run G4_PHOTOS_ROOT=$H/Pictures timeout -k 3 ${LIMIT:-60} unshare -Urnpf --kill-child --mount-proc \
		bash -c 'ip link set lo up; dbus-run-session -- "$@"' x $W/test "$c" > $W/out 2> $W/err; r=$?
	odd=$(grep -aE "runtime error|AddressSanitizer|CRITICAL" $W/err | head -2 | cut -c1-200)
	[ $r -le 1 ] || odd="ended with $r ${odd:+($odd)}; in the library's folder are $(ls $H/Pictures | wc -l) photos"
	if [ $r = 0 ] && [ -z "$odd" ]; then pass=$((pass + 1)); echo "ok   $c"; else fail=$((fail + 1)); echo "FAIL $c"; cat $W/out; [ -z "$odd" ] || echo "     $odd"; fi
	rm -rf "${H:?}"
done
echo "Photos, asked while pictures come in: $pass passed, $fail failed"
[ $fail = 0 ]
