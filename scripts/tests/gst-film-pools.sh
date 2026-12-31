#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# GStreamer's FFmpeg decoders hand their pictures' memory round (forge/portage/patches/media-plugins/gst-plugins-libav, 0002): one pool for each size of film, also when the width isn't whole 16s (854, 426), the pictures the
# same as FFmpeg's alone; another size in the middle, seeking, the end. PowerPC code under emulation in the preview, whose system has to have the patch. Run in the VM.
cd "$(dirname "$0")/../.."
. forge/lib.sh; M=$WORK/preview/root; T=/tmp/gst-film-pools
mountpoint -q "$M" || scripts/preview.sh mounts > /dev/null 2>&1 || { echo "the preview's system couldn't be mounted" >&2; exit 2; }
F=$(mktemp -d /var/tmp/gst-film-pools-XXXXXX); sudo mkdir -p "$M$T"; trap 'sudo rm -rf "${M:?}$T"; rm -rf "${F:?}"' EXIT
python3 - "$F" <<'P' || exit 2
import hashlib, json, os, subprocess, sys
os.chdir(sys.argv[1]); films = {}; H = "-pix_fmt yuv420p -c:v libx264 -profile:v main -preset fast -crf 30 -g 24 -bf 2 -threads 1".split(); Q = "ffmpeg -nostdin -v error -y".split()
def make(size, seconds, name, *how, rate=24): subprocess.run([*Q, "-f", "lavfi", "-i", f"testsrc2=s={size}:r={rate}:d={seconds},noise=alls=12:allf=t:all_seed=7", *how, name], check=True)
def raw(name): return subprocess.run([*Q, "-i", name, "-fps_mode", "passthrough", "-pix_fmt", "yuv420p", "-f", "rawvideo", "-"], check=True, capture_output=True).stdout
def add(name, codec, data, sizes=1, exact=True): films[name] = dict(codec=codec, sizes=sizes, bytes=len(data), **(dict(md5=hashlib.md5(data).hexdigest()) if exact else {}))
data = {}
for s in ("854x480", "426x240", "640x360", "1280x720", "720x576", "642x358"): make(s, 1 if s == "1280x720" else 2, s + ".h264", *H, "-f", "h264"); data[s] = raw(s + ".h264"); add(s + ".h264", "h264", data[s])
for s in ("854x480", "427x241", "640x360"):
    make(s, 1, s + ".webm", *"-pix_fmt yuv420p -c:v libvpx-vp9 -b:v 800k -cpu-used 8 -threads 1".split()); add(s + ".webm", "vp9", raw(s + ".webm"))
    make(s, 1, s + "-4.mkv", *"-pix_fmt yuv420p -c:v mpeg4 -q:v 5 -bf 2".split()); add(s + "-4.mkv", "mpeg4", raw(s + "-4.mkv"), exact=False)   # each processor's inverse transform rounds its own way
make("720x576", 1, "720x576.m2v", *"-pix_fmt yuv420p -c:v mpeg2video -q:v 5 -bf 2 -flags +ildct+ilme".split(), rate=25); add("720x576.m2v", "mpeg2video", raw("720x576.m2v"), exact=False)
order = ["640x360", "854x480", "426x240", "854x480"]; open("sizes.h264", "wb").write(b"".join(open(s + ".h264", "rb").read() for s in order)); add("sizes.h264", "h264", b"".join(data[s] for s in order), sizes=4)
make("854x480", 3, "seek.mkv", *H); whole = raw("seek.mkv"); n = 854 * 480 * 3 // 2; films["seek.mkv"] = dict(codec="h264mkv", sizes=1, seek=True, md5s=[hashlib.md5(whole[i:i + n]).hexdigest() for i in range(0, len(whole), n)], picture=n)
json.dump(films, open("films.json", "w"))
P
sudo cp "$F"/* scripts/tests/gst-film-pools.py "$M$T/"
scripts/preview.sh root "python3 $T/gst-film-pools.py $T" 2>&1 && echo "== passed" || { echo "FAILED"; exit 1; }
