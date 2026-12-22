#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Made-up artwork and a tone for podcast-server.py:  make-podcasts.sh DIR   (needs ImageMagick and GStreamer)
set -eu
D=$1; mkdir -p "$D"; cd "$D"
art() { # NAME TOP BOTTOM INK LETTERS DRAWING
	[ -f "$1.png" ] || convert -size 1400x1400 "gradient:$2-$3" -fill "$4" -stroke none -draw "$6" -font "${FONT:-DejaVu-Sans-Bold}" -pointsize 170 \
		-gravity south -annotate +0+110 "$5" "$1.png"
}
art harbour '#123a5a' '#2f7f93' '#ffe9b0' 'HARBOUR' 'circle 700,520 700,330 polygon 0,900 1400,900 1400,930 0,930'
art kitchen '#d9643a' '#f3b562' '#fff7e8' 'SLOW' 'roundrectangle 380,480 1020,860 60,60 rectangle 300,430 1100,470'
art orbit '#0d0f2b' '#3b2f80' '#e8e6ff' 'ORBIT' 'circle 700,560 700,360 circle 1090,300 1090,250'
art margins '#efe6d2' '#d8c7a0' '#7a3b2e' 'MARGIN' 'rectangle 330,260 350,980 rectangle 420,340 1080,356 rectangle 420,480 1080,496 rectangle 420,620 900,636'
art garden '#2f5d34' '#86b04a' '#f4ffe0' 'DIRT' 'ellipse 560,520 110,230 0,360 ellipse 840,520 110,230 0,360 rectangle 690,560 710,940'
art maths '#f7c948' '#f0932b' '#33202a' '+1' 'rectangle 660,280 740,840 rectangle 420,520 980,600'
art night '#1b1b22' '#454556' '#ffd166' 'NIGHT' 'circle 700,540 700,320'
art trains '#7b2d3b' '#b85c5c' '#fff0ea' 'BRANCH' 'rectangle 500,220 530,920 rectangle 870,220 900,920 rectangle 420,340 980,370 rectangle 420,540 980,570 rectangle 420,740 980,770'
[ -f tone.mp3 ] || gst-launch-1.0 -q audiotestsrc num-buffers=3900 wave=pink-noise volume=0.05 ! audio/x-raw,rate=44100,channels=2 ! lamemp3enc bitrate=96 ! id3v2mux ! filesink location=tone.mp3
ls -la
