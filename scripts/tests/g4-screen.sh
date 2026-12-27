#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A screen that isn't there, as a G4 has one: X's Xvfb as a program for the G4, to be run in an emulated system. The build VM's own Xvfb keeps a
# picture's bytes in the other order. Through it a game that turns its bytes round can look right and one that doesn't can look wrong (Freeciv is
# blue on every G4, and was gold there). On this one a picture with the right colours is right.
#   bin/forge run scripts/tests/g4-screen.sh     makes it if it isn't there yet (some 20 minutes), and says where it is
# It's built from the X server's own recipe, in a throwaway layer over the build root: nothing is installed there, and no release has it.
set -eu
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; . "$ROOT/forge/lib.sh"; OUT=$WORK/g4-screen
if [ "${1:-}" != --inside ]; then
	if [ ! -x "$OUT/Xvfb" ]; then
		mkdir -p "$OUT"; echo "building the G4's screen (log: $OUT/log)" >&2
		sudo -n nice -n 19 env HOME="$HOME" unshare --mount --pid --fork --kill-child --mount-proc --propagation private bash "$0" --inside "$(id -u)" > "$OUT/log" 2>&1 || { tail -n 5 "$OUT/log" >&2; exit 1; }
		rmdir "$OUT/layer" 2>/dev/null || true
	fi
	echo "$OUT/Xvfb"; exit 0
fi
M=$OUT/layer/m; mkdir -p "$OUT/layer"; mount -t tmpfs -o size=6g tmpfs "$OUT/layer"; mkdir -p "$OUT"/layer/{up,wk,m}
mount -t overlay overlay -o "lowerdir=$BR,upperdir=$OUT/layer/up,workdir=$OUT/layer/wk" "$M"
mount -t proc proc "$M/proc"; for d in sys dev; do mount --rbind /$d "$M/$d"; mount --make-rslave "$M/$d"; done; mount -t tmpfs tmpfs "$M/run"
mkdir -p "$M/var/tmp/portage" "$M/tmp/pkgs" "$M/var/db/repos/g4linux"; chown 250:250 "$M/var/tmp/portage"; mount --bind "$ROOT/overlay" "$M/var/db/repos/g4linux"; mount -o remount,bind,ro "$M/var/db/repos/g4linux"
v=$(cd "$BR/var/db/pkg/x11-base" && ls -d xorg-server-[0-9]*)
chroot "$M" /usr/bin/env -i HOME=/root QEMU_CPU=7447a TERM=dumb PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin USE="xvfb -xorg -suid" PKGDIR=/tmp/pkgs MAKEOPTS="-j${JOBS:-2}" EMERGE_DEFAULT_OPTS= \
	/bin/bash -lc "emerge --oneshot --nodeps --jobs=1 --usepkg=n --buildpkgonly --quiet-build=y --color=n --nospinner =x11-base/$v"
x=$OUT/layer/x; mkdir "$x"; tar -xf "$(find "$M/tmp/pkgs" -name '*.gpkg.tar')" -C "$x" --strip-components=1; tar -xf "$x"/image.tar.* -C "$x"
install -o "$2" -m 755 "$x/image/usr/bin/Xvfb" "$OUT/Xvfb"
