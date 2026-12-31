#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Does GStreamer turn each kind of video into the right colour? An orange frame (C8 3C 14)
# in each format, converted by the build root's own GStreamer: PowerPC code under emulation. Run in the VM.
# (In a layer of its own over the build root, which nothing is written into.)
set -u
if [ "${1:-}" != --in ]; then
	. "$(cd "$(dirname "$0")/../.." && pwd)/forge/lib.sh"; T=$(mktemp -d "$WORK/gst-colours.XXXXXX") || exit 2
	sudo unshare --mount --pid --fork --kill-child --propagation private bash "$0" --in "$T" "$BR" "$QEMU_CPU"; r=$?; rmdir "$T"; exit $r
fi
T=$2 M=$2/x
mount -t tmpfs -o size=300m tmpfs "$T" && mkdir "$T"/{up,wk,x} && mount -t overlay overlay -o "lowerdir=$3,upperdir=$T/up,workdir=$T/wk" "$M" && mount -t proc proc "$M/proc" && mount --rbind /dev "$M/dev" ||
	{ echo "no layer over the build root"; exit 2; }
cat > "$M/tmp/gb.sh" <<'IN'
near() { local a=$((16#$1)) b=$((16#$2)); [ $((a > b ? a - b : b - a)) -le 8 ]; }
for src in I420 YV12 NV12 Y42B Y444 YUY2 AYUV A420 RGBA BGRA xRGB; do
  line=""
  for to in xRGB BGRx RGBx RGB; do
    gst-launch-1.0 -q videotestsrc num-buffers=1 pattern=solid-color foreground-color=0xffc83c14 ! video/x-raw,format=$src,width=16,height=16,framerate=1/1 ! videoconvert ! video/x-raw,format=$to ! filesink location=/tmp/gb.raw 2>/dev/null
    set -- $(od -An -tx1 -N4 /tmp/gb.raw); rm -f /tmp/gb.raw
    case $to in xRGB) r=$2 g=$3 b=$4;; BGRx) r=$3 g=$2 b=$1;; *) r=$1 g=$2 b=$3;; esac
    near $r c8 && near $g 3c && near $b 14 && line="$line $to:ok" || line="$line $to:WRONG($*)"
  done
  echo "$src ->$line"
done
IN
said=$(chroot "$M" /usr/bin/env -i HOME=/tmp PATH=/usr/bin:/bin QEMU_CPU="$4" GST_REGISTRY=/tmp/registry bash /tmp/gb.sh 2>&1)
echo "$said"; right=$(grep -oE '[A-Za-z]+:ok' <<<"$said" | wc -l)
echo "$right of 44 conversions right"      # (eleven formats, each into four)
[ "$right" = 44 ] && ! grep -q WRONG <<<"$said"
