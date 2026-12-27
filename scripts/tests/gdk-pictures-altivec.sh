#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# GDK makes pictures ready for cairo by AltiVec (forge/portage/patches/x11-libs/gtk+:3/0014-*): the same bytes as without the patch, for every
# colour with every transparency, and for pictures of all widths that begin anywhere. The function is taken out of the package's own source,
# built for the G4 and run under emulation, in a folder of its own. In the forge VM, less than a minute:
#   scripts/tests/gdk-pictures-altivec.sh
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"; . "$ROOT/forge/lib.sh"
T=$(mktemp -d "$WORK/gdk-pictures.XXXXXX"); trap 'sudo rm -rf "${T:?}"' EXIT; fail=0
src=$(ls "$BR"/var/cache/distfiles/gtk-3.*.tar.xz | sort -V | tail -1); [ -f "$src" ] || { echo "no source of GTK 3 in the build root" >&2; exit 2; }
for v in plain new; do mkdir "$T/$v" && tar -xJf "$src" --strip-components=1 -C "$T/$v" --wildcards '*/gdk/gdkcairo.c'; done; cp "$ROOT/scripts/tests/gdk-pictures/same.c" "$T/"
patch -s -p1 -d "$T/new" < "$(ls "$ROOT"/forge/portage/patches/x11-libs/gtk+:3/0014-*.patch)" || { echo "FAILED: the patch doesn't fit $(basename "$src")"; exit 1; }
python3 -I - "$T" <<'P' || exit 1
import sys
for v in "plain", "new":
    s = open(f"{sys.argv[1]}/{v}/gdk/gdkcairo.c").read(); i = s.index("static void\ngdk_cairo_surface_paint_pixbuf"); j = s.index("\n}\n", i) + 3; m = s.rfind("#if defined (__ALTIVEC__)", 0, i)
    open(f"{sys.argv[1]}/{v}.c", "w").write("#include <gdk/gdk.h>\n" + (s[m:i] if m >= 0 else "") + s[i + 7:j].replace("gdk_cairo_surface_paint_pixbuf", v + "_paint"))
P
cat > "$T/build.sh" <<'B'
cd /mnt/t && export PKG_CONFIG_SYSROOT_DIR=/mnt/br PKG_CONFIG_LIBDIR=/mnt/br/usr/lib/pkgconfig:/mnt/br/usr/share/pkgconfig
$TARGET-gcc --sysroot=/mnt/br -O2 -mcpu=7450 -maltivec -mabi=altivec -Wall -Wextra -Wno-discarded-qualifiers -o same same.c plain.c new.c $(pkg-config --cflags --libs gdk-3.0) && $TARGET-objdump -d same | grep -c vmladduhm > used
B
mkdir "$T/up" "$T/wk" "$T/x"
sudo unshare -m --propagation private bash -c 'T=$1; mount -t overlay overlay -o "lowerdir=$2,upperdir=$T/up,workdir=$T/wk" "$T/x" && mkdir -p "$T/x/mnt/t" "$T/x/mnt/br" && mount --bind "$T" "$T/x/mnt/t" && mount --bind "$3" "$T/x/mnt/br" && mount -o remount,bind,ro "$T/x/mnt/br" &&
	mount --rbind /dev "$T/x/dev" && mount -t proc proc "$T/x/proc" && exec chroot "$T/x" /usr/bin/env -i PATH=/usr/bin:/bin:/usr/x86_64-pc-linux-gnu/$4/gcc-bin/16 TARGET="$4" nice -n 19 bash /mnt/t/build.sh' bash "$T" "$XR" "$BR" "$TARGET" > "$T/build.log" 2>&1 || { tail -20 "$T/build.log"; echo "FAILED: it doesn't build"; exit 1; }
grep -A6 "new.c.*warning" "$T/build.log" && { echo "FAILED: warnings"; fail=1; }
[ "$(cat "$T/used")" -gt 0 ] || { echo "FAILED: AltiVec isn't in use"; fail=1; }
o=$(nice -n 19 qemu-ppc -cpu 7447a -L "$BR" "$T/same" 2>&1) || { echo "FAILED: other pictures than without the patch"; fail=1; }; echo "$o"
grep -q " pictures, 0 differ$" <<<"$o" || fail=1
[ $fail = 0 ] && echo "== passed"; exit $fail
