#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Audacity's projects saved, read byte by byte and opened again in the emulated G4, then one that a
# little-endian computer made (audacity-projects.py says how). Needs Audacity in the build root.
#
#   bin/forge run scripts/tests/audacity-projects.sh
#
# scripts/tests/audacity/little-endian.aup3.xz is that other project. It comes from an Audacity on a
# little-endian computer, never from ours:
#   scripts/tests/audacity-projects.py audacity --make little-endian.aup3 && xz -9e little-endian.aup3
set -u
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
. "$ROOT/forge/lib.sh"
[ -x "$BR/usr/bin/audacity" ] || { echo "SKIPPED, nothing tested: no Audacity in the build root"; exit 77; }
OURS="$BR/var/tmp/g4-audacity-projects.$$"; IN="${OURS#"$BR"}"
sudo mkdir -p "$OURS"
sudo cp "$ROOT/scripts/tests/audacity-projects.py" "$OURS/"
theirs=
if [ -f "$ROOT/scripts/tests/audacity/little-endian.aup3.xz" ]; then
	xz -dc "$ROOT/scripts/tests/audacity/little-endian.aup3.xz" | sudo tee "$OURS/theirs.aup3" > /dev/null
	theirs="$IN/theirs.aup3"
fi
# A screen of its own, on the first number that is free
exec 3< <(exec Xvfb -displayfd 1 -screen 0 1024x768x24 -nolisten tcp 2> /dev/null)
screen=$!
read -r -t 20 -u 3 number || { echo "FAIL: no screen"; kill "$screen"; sudo rm -rf "$OURS"; exit 1; }
in_chroot "$BR" "cd $IN && DISPLAY=:$number TMPDIR=$IN G4_SHOTS=$IN GTK_USE_PORTAL=0 GIO_USE_VFS=local dbus-run-session -- python3 -I audacity-projects.py /usr/bin/audacity $theirs" < /dev/null
ended=$?
mkdir -p "$ROOT/out/screens/audacity"; cp "$OURS"/*.png "$ROOT/out/screens/audacity/" 2> /dev/null
kill "$screen"
[ "$ended" -ne 0 ] || sudo rm -rf "$OURS"
exit "$ended"
