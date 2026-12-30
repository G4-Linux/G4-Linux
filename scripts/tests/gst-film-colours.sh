#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A film's colours by AltiVec (forge/portage/patches/media-libs/gst-plugins-base) are to the byte what GStreamer's C code makes of them,
# and a processor without AltiVec doesn't get it. Cut out of the package's own source, built for the G4 and run under emulation, in a
# folder of its own. In the forge VM, a quarter of a minute. On a G4 the program built here also takes the time: gst-film-colours time
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"; . "$ROOT/forge/lib.sh"; T=$(mktemp -d "$WORK/gst-film-colours.XXXXXX"); trap 'sudo rm -rf "${T:?}"' EXIT; fail=0
src=$(ls "$WORK"/distfiles/gst-plugins-base-[0-9]*.tar.xz "$BR"/var/cache/distfiles/gst-plugins-base-[0-9]*.tar.xz 2>/dev/null | head -1); [ -f "$src" ] || { echo "no source of gst-plugins-base" >&2; exit 2; }
mkdir -p "$T/s" "$T/up" "$T/wk" "$T/x"; tar -xJf "$src" --strip-components=1 -C "$T/s"
for p in "$ROOT"/forge/portage/patches/media-libs/gst-plugins-base/*.patch; do patch -s -p1 -d "$T/s" < "$p" || { echo "FAILED: $(basename "$p") doesn't fit $(basename "$src")"; exit 1; }; done
V=$T/s/gst-libs/gst/video; n=$(grep -c "gst_altivec_i420_line (" "$V/video-converter.c"); [ "$n" = 3 ] || { echo "FAILED: the converter uses it in $n places instead of 3"; fail=1; }
for f in ARGB BGRA; do awk -v f="$f" 'b == "#ifdef DISABLE_ORC" && $0 == "void" { held = 1; b = $0; next } held && index($0, "video_orc_convert_I420_" f " (") == 1 { on = 1; print "__attribute__((noinline)) static void" } { held = 0; b = $0 } on { gsub("video_orc_convert_I420_" f, "reference_" tolower(f)); print } on && $0 == "}" { exit }' "$V/video-orc-dist.c"; done > "$T/reference.h"
[ "$(grep -c "^reference_.* (guint8" "$T/reference.h")" = 2 ] || { echo "FAILED: GStreamer's C code isn't found any more"; exit 1; }
cp "$V/video-altivec.h" "$ROOT/scripts/tests/gst-film-colours.c" "$T/"; mkdir "$T/m"
sudo unshare -m --propagation private bash -c 'T=$1; mount -t overlay overlay -o "lowerdir=$2,upperdir=$T/up,workdir=$T/wk" "$T/x" && mkdir -p "$T/x/mnt/t" "$T/x/mnt/br" && mount --bind "$T" "$T/x/mnt/t" && mount -o bind,ro "$3" "$T/x/mnt/br" && mount --rbind /dev "$T/x/dev" &&
	exec chroot "$T/x" /usr/bin/env -i PATH=/usr/bin:/bin "$4-gcc" --sysroot=/mnt/br -O2 -mcpu=7450 -maltivec -mabi=altivec -Wall -static -o /mnt/t/gst-film-colours /mnt/t/gst-film-colours.c' bash "$T" "$XR" "$BR" "$TARGET" > "$T/log" 2>&1 || { tail -20 "$T/log"; echo "FAILED: it doesn't build"; exit 1; }
grep warning "$T/log" && { echo "FAILED: warnings"; fail=1; }
for seed in 1 2 3; do QEMU_CPU=7447a nice -n 19 "$T/gst-film-colours" check $seed || fail=1; done
for cpu in 7447a:1 7410:1 750:0; do said=$(QEMU_CPU=${cpu%:*} "$T/gst-film-colours" there); [ "$said" = "${cpu#*:}" ] && echo "${cpu%:*}: AltiVec $([ "$said" = 1 ] && echo is || echo "isn't") used" || { echo "FAILED: on a ${cpu%:*} it says \"$said\""; fail=1; }; done
[ $fail = 0 ] && echo "== passed"; exit $fail
