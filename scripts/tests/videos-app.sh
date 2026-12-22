#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Videos (apps/videos) on a headless screen in the forge VM (x86-64): a screen of its own, g4-wm, this
# tree's theme (G4VIDEOS_DARK=yes: dark), the build root's icons and Inter, a session bus of its own, a scratch home in
# G4VIDEOS_DIR (~/work/videos-app) with sample videos made by ffmpeg, no sound (mpv's null output), and a
# stand-in g4-shell that notes what it was asked.
#   scripts/tests/videos-app.sh build            compile g4-videos, vmshot, g4-wm
#   scripts/tests/videos-app.sh data             a fresh home with the sample videos
#   scripts/tests/videos-app.sh start            Xvfb, the bus, g4-wm (once)
#   scripts/tests/videos-app.sh videos ARGS...   run g4-videos ARGS with the test's environment
#   scripts/tests/videos-app.sh shot NAME [X Y W H]   screenshot -> G4VIDEOS_SHOTS/NAME.png (G4VIDEOS_DIR/shots)
#   scripts/tests/videos-app.sh x CMD...         run a command with the test's environment
#   scripts/tests/videos-app.sh settled | stop | wipe
set -u
REPO=$(cd "$(dirname "$0")/../.." && pwd)
export G4VIDEOS_DIR=${G4VIDEOS_DIR:-$HOME/work/videos-app}
T=$G4VIDEOS_DIR
B=$T/build
H=$T/home
SHOTS=${G4VIDEOS_SHOTS:-$T/shots}
. "$REPO/scripts/tests/app-screen.sh"
export G4_VIDEOS_AO=${G4_VIDEOS_AO:-null}
gtk_settings() {
	gtk_look "${G4VIDEOS_DARK:-no}"
	printf 'XDG_VIDEOS_DIR="$HOME/Videos"\nXDG_DESKTOP_DIR="$HOME/Desktop"\nXDG_MUSIC_DIR="$HOME/Music"\n' > $H/.config/user-dirs.dirs
}
# ffmpeg ARGS... -> one sample, its last argument, quietly. (On a busy machine they take minutes to make: with
# G4VIDEOS_SAMPLES=FOLDER each is kept there, and the next run has it from there.)
make_one() {
	local out=${!#}
	local kept=${G4VIDEOS_SAMPLES:+$G4VIDEOS_SAMPLES/$(basename "$out")}
	if [ -n "$kept" ] && [ -s "$kept" ]; then cp "$kept" "$out"; return; fi
	ffmpeg -nostdin -hide_banner -loglevel error -y "$@" || return 1
	[ -z "$kept" ] || { mkdir -p "$G4VIDEOS_SAMPLES" && cp "$out" "$kept.new" && mv "$kept.new" "$kept"; }
}
case "${1:-}" in
build)
	rm -rf "${B:?}" && mkdir -p $B/bin && cp -a $REPO/apps/videos $B/
	(cd $B/videos && make -j3 > build.log 2>&1; echo "videos: make exit=$? warnings=$(grep -c -E 'warning|error' build.log)"; grep -E 'warning|error' build.log | head)
	ln -sf $B/videos/g4-videos $B/bin/g4-videos
	printf '#!/bin/sh\necho "g4-shell $*" >> %s/opened\n' "$T" > $B/bin/g4-shell; chmod 755 $B/bin/g4-shell
	build_screen
	ls -la $B/videos/g4-videos | awk '{print $5, $9}' ;;
data)
	"$0" stop > /dev/null 2>&1
	rm -rf "${H:?}" "${T:?}/DVD" && mkdir -p "$H/Videos/Family" "$H/Desktop" "$H/Music/Voice Memos" && gtk_settings
	V=$H/Videos
	# A DVD's worth of picture: MPEG-2, NTSC 720x480, interlaced, at a DVD's rate (grain
	# keeps the bitrate honest).
	make_one -f lavfi -i "testsrc2=size=720x480:rate=30000/1001,noise=alls=10:allf=t" -f lavfi -i "sine=f=330:sample_rate=48000" \
		-t 40 -target ntsc-dvd -flags +ilme+ildct -top 1 -b:v 6000k "$V/DVD Concert.mpg"
	make_one -f lavfi -i "mandelbrot=size=640x360:rate=25" -f lavfi -i "sine=f=440:sample_rate=44100" -t 60 \
		-c:v libx264 -profile:v baseline -level 3.0 -pix_fmt yuv420p -b:v 900k -c:a aac -b:a 96k "$V/Holiday in Nelson.mp4"
	make_one -f lavfi -i "smptebars=size=640x480:rate=25,noise=alls=6:allf=t" -f lavfi -i "sine=f=220:sample_rate=44100" -t 20 \
		-c:v mpeg4 -vtag XVID -q:v 4 -c:a libmp3lame -b:a 128k "$V/Old Camcorder.avi"
	make_one -f lavfi -i "cellauto=size=1280x720:rate=25:rule=110,format=yuv420p" -f lavfi -i "sine=f=550:sample_rate=48000" -t 20 \
		-c:v libx264 -profile:v main -pix_fmt yuv420p -b:v 1500k -c:a aac "$V/Family/Wedding Highlights.mkv"
	# A screen recording, as g4-shell makes them: MPEG-4 Part 2, quality 5, no B-frames.
	make_one -f lavfi -i "testsrc=size=1024x768:rate=15" -f lavfi -i "anoisesrc=d=15:c=pink:a=0.05" -t 15 \
		-c:v mpeg4 -q:v 5 -bf 0 -pix_fmt yuv420p -c:a aac -b:a 64k -ac 1 "$H/Desktop/Screen Recording 2026-12-15 at 19.42.10.mp4"
	# A voice memo: Opus, sound only.
	make_one -f lavfi -i "anoisesrc=d=18:c=brown:a=0.3,lowpass=f=900" -c:a libopus -b:a 32k "$H/Music/Voice Memos/Memo 1.opus"
	# A DVD, authored from the MPEG-2 (VIDEO_TS, as on a disc), where dvdauthor is installed.
	if command -v dvdauthor > /dev/null; then
		export VIDEO_FORMAT=NTSC; mkdir -p "$T/DVD"
		dvdauthor -o "$T/DVD/MY_CONCERT" -t "$V/DVD Concert.mpg" > /dev/null 2>&1 && dvdauthor -o "$T/DVD/MY_CONCERT" -T > /dev/null 2>&1
		# ...and as a disc's image, for the drive's stand-in (G4_VIDEOS_DRIVES).
		command -v genisoimage > /dev/null && genisoimage -quiet -dvd-video -V MY_CONCERT -o "$T/DVD/concert.iso" "$T/DVD/MY_CONCERT" 2> /dev/null
	fi
	# Two languages, subtitles and chapters (Matroska), as a film's.
	printf '1\n00:00:01,000 --> 00:00:06,000\nKia ora, welcome.\n\n2\n00:00:07,000 --> 00:00:12,000\nThis is a test of subtitles.\n' > $T/subs.srt
	printf ';FFMETADATA1\n[CHAPTER]\nTIMEBASE=1/1000\nSTART=0\nEND=8000\ntitle=Arrival\n[CHAPTER]\nTIMEBASE=1/1000\nSTART=8000\nEND=16000\ntitle=The Lake\n[CHAPTER]\nTIMEBASE=1/1000\nSTART=16000\nEND=24000\ntitle=Home Again\n' > $T/chapters.txt
	make_one -f lavfi -i "testsrc2=size=640x360:rate=25" -f lavfi -i "sine=f=300:sample_rate=48000" -f lavfi -i "sine=f=600:sample_rate=48000" \
		-i $T/subs.srt -i $T/chapters.txt -map 0:v -map 1:a -map 2:a -map 3:s -map_metadata 4 -map_chapters 4 -t 24 \
		-c:v libx264 -pix_fmt yuv420p -c:a aac -c:s srt -metadata:s:a:0 language=eng -metadata:s:a:1 language=fre \
		-metadata:s:s:0 language=eng "$V/Lake Weekend.mkv"
	# A playlist of three, by their names beside it.
	printf '#EXTM3U\nOld Camcorder.avi\nHoliday in Nelson.mp4\nDVD Concert.mpg\n' > "$V/Evening.m3u"
	touch -d "-3 days" "$V/Old Camcorder.avi"; touch -d "-9 days" "$V/Family/Wedding Highlights.mkv"; touch -d "-90 days" "$V/Holiday in Nelson.mp4"
	find $H/Videos $H/Desktop $H/Music $T/DVD -type f -printf '%s\t%P\n' 2> /dev/null | sort -k2 ;;
start)
	gtk_settings; start_screen ;;
videos)
	shift; gtk_settings; save_proc app $$; exec $B/videos/g4-videos "$@" ;;
shot)
	mkdir -p "$SHOTS"; $B/vmshot "$SHOTS/$2.png" ${3:-} ${4:-} ${5:-} ${6:-} && echo "$SHOTS/$2.png" ;;
x)
	shift; "$@" ;;
settled)
	settled ;;
pid)
	saved_procs app | tail -1 ;;
stop)
	stop_screen ;;
wipe)
	stop_screen > /dev/null
	rm -rf "${T:?}"
	echo wiped ;;
*)
	sed -n '3,16p' "$0" ;;
esac
