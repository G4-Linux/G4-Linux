#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# GStreamer's FFmpeg decoders can leave out the last smoothing of H.264 (forge/portage/patches/media-plugins/gst-plugins-libav): with "non-ref" the pictures
# that others are built on are the same as with it, and only others differ. PowerPC code under emulation in the preview, whose system has to have the patch. Run in the VM.
cd "$(dirname "$0")/../.."
. forge/lib.sh; M=$WORK/preview/root; T=/tmp/gst-film-smoothing
mountpoint -q "$M" || scripts/preview.sh mounts > /dev/null 2>&1 || { echo "the preview's system couldn't be mounted" >&2; exit 2; }
sudo mkdir -p "$M$T"; trap 'sudo rm -rf "${M:?}$T"' EXIT
# 48 pictures with noise, so that there's something to smooth: I, P, and two B pictures between them that nothing is built on
ffmpeg -nostdin -v error -y -f lavfi -i "testsrc2=s=320x176:r=24:d=2,noise=alls=20:allf=t:all_seed=7" -pix_fmt yuv420p -c:v libx264 -profile:v main -crf 36 -x264-params bframes=2:b-adapt=0:b-pyramid=none:scenecut=0:keyint=24:min-keyint=24:threads=1 -f h264 - | sudo tee "$M$T/film.h264" > /dev/null
ffprobe -v error -show_entries frame=pict_type -of csv=p=0 "$M$T/film.h264" | tr -d ',' | sudo tee "$M$T/kinds" > /dev/null
sudo tee "$M$T/in.sh" > /dev/null <<'IN'
cd "$(dirname "$0")"; gst-inspect-1.0 avdec_h264 2>/dev/null | grep -q skip-loop-filter || { echo "the decoder has no property skip-loop-filter"; exit 1; }
for how in default non-ref; do gst-launch-1.0 -q filesrc location=film.h264 ! h264parse ! avdec_h264 max-threads=1 skip-loop-filter=$how ! video/x-raw,format=I420 ! filesink location=$how.raw; done
python3 - <<'P'
n = 320 * 176 * 3 // 2; a, b, kinds = open("default.raw", "rb").read(), open("non-ref.raw", "rb").read(), open("kinds").read().split()
other = {k: sum(a[i * n:i * n + n] != b[i * n:i * n + n] for i, x in enumerate(kinds) if x == k) for k in "IPB"}
print(len(a) // n, "pictures,", ", ".join(f"{kinds.count(k)} {k}: {other[k]} differ" for k in "IPB")); raise SystemExit(not (len(a) == len(b) == n * len(kinds) and len(kinds) == 48 and other["I"] == other["P"] == 0 and kinds.count("B") > 24 and other["B"] > kinds.count("B") * .8))
P
IN
scripts/preview.sh root "bash $T/in.sh" 2>&1 && echo "== passed" || { echo "FAILED"; exit 1; }
