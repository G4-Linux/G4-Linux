#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Camera, built with the address and undefined behaviour sanitizers and tried. First its parts, with pretend cameras: one
# that loses pictures, one that's late, one pulled out, one that never lets go. Then the program on a screen of its own,
# with a test picture for the camera and a tone for the microphone: photos, a mirror, effects, a film with its sound; no
# camera, one pulled out while filming, a slow recorder, the program killed while filming, a full disk; and the camera
# let go when its picture can't be seen: in the Dock, on another desktop, behind the lock screen, the display off. In the forge VM:
#   bin/forge run scripts/tests/camera.sh [parts|app]          (both; about four minutes)
#   SHOTS=FOLDER   keeps pictures of the window, light and dark      KEEP=1   keeps the folder it worked in
set -u
. "$(dirname "$0")/own-screen.sh"
what=${1:-both}
own_folder camera-test; trap own_end EXIT
F="-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer"
export ASAN_OPTIONS=detect_leaks=0:abort_on_error=0 UBSAN_OPTIONS=print_stacktrace=1
cp -r "$OWN_ROOT/apps/camera" "$T/camera"; cd "$T/camera" || exit 2; make -s clean
nice make -s -j2 CFLAGS="$F" LDFLAGS="-fsanitize=address,undefined" all tests/check > "$T/build.log" 2>&1 || { tail -20 "$T/build.log"; exit 2; }
make -s tests/fakecam.so >> "$T/build.log" 2>&1; grep -E 'warning|error' "$T/build.log"
if [ "$what" != app ]; then
	echo "== The parts"
	A=$(gcc -print-file-name=libasan.so)
	parts() { local w=$1; shift; timeout 300 "$@" > "$T/parts.log" 2>&1; ok "$w" "$? $(grep -c 'runtime error\|AddressSanitizer' "$T/parts.log")" "0 0"; grep -E 'FAIL|error|ERROR| checks' "$T/parts.log" | head -12 | sed 's/^/      /'; }
	parts "pictures, effects, films" nice tests/check
	parts "a camera" env LD_PRELOAD="$A $PWD/tests/fakecam.so" nice tests/check fake
	parts "one with little room, that loses pictures" env FAKECAM_TIGHT=1 FAKECAM_LOSE=1 LD_PRELOAD="$A $PWD/tests/fakecam.so" nice tests/check fake
	parts "one that's late" env FAKECAM_LATE=1 LD_PRELOAD="$A $PWD/tests/fakecam.so" nice tests/check fake
	parts "one pulled out" env FAKECAM_GONE=12 LD_PRELOAD="$A $PWD/tests/fakecam.so" nice tests/check fake
	parts "one that never lets go" env FAKECAM_STUCK=4500 LD_PRELOAD="$A $PWD/tests/fakecam.so" nice tests/check stuck
	parts "films: a camera, a microphone or a disk that keeps one waiting" nice tests/check film
fi
if [ "$what" != parts ]; then
	own_screen
	P=pattern:jpeg:640x480@30
	export G4_CAMERA_SOUND="audiotestsrc is-live=true"
	# run NAME CAMERA STEPS [SECOND of a picture]: what the program said last, in $said; and any fault the sanitizers saw
	run() {
		G4_CAMERA_TEST=$2 G4_CAMERA_STEPS=$3 timeout 90 "$T/camera/g4-camera" > "$T/$1.log" 2>&1 & local p=$!
		[ -n "${SHOTS:-}" ] && [ -n "${4:-}" ] && { own_shown Camera "$4"; own_shot "$SHOTS/$1.png"; }
		wait $p; local r=$?; said=$(grep '^on=' "$T/$1.log" | tail -1)
		[ $r = 0 ] && ! grep -q 'runtime error\|AddressSanitizer' "$T/$1.log" || { ok "$1 ends well" "exit $r: $(grep -m2 'runtime error\|ERROR' "$T/$1.log")" ""; }
	}
	says() { echo "${said##*says=}"; }
	last() { local l=${said#*last=}; echo "${l%% rec=*}"; }
	photos() { find "$HOME/Pictures" -type f | wc -l; }
	films() { find "$HOME/Videos" -type f -name '*.mov' ! -name '.*' | wc -l; }
	unfinished() { find "$HOME" -name '.g4-saving*' | wc -l; }
	# a dot of a photo as red, green, blue, each to the nearest quarter
	dot() { convert "$1" -crop "1x1+$2+$3" +repage -depth 8 rgb:- | od -An -tu1 | awk '{printf "%d%d%d", ($1+32)/64, ($2+32)/64, ($3+32)/64}'; }
	W3=wait,wait,wait
	echo "== The program"
	run none none "$W3,say,close" 1.5; ok "no camera: it says so" "$(says)" "No Camera Connected"; ok "and none is on" "${said%% *}" "on=0"
	run photo $P "$W3,shutter,$W3,say,close" 4
	f=$(last); ok "a photo" "$(photos) $(identify -format '%m %wx%h' "$f" 2>&1)" "1 JPEG 640x480"
	ok "in Photos' folder, by its month" "$(dirname "$f")" "$HOME/Pictures/Photos/$(date +%Y/%m)"
	ok "with its date" "$(identify -format '%[EXIF:DateTimeOriginal]' "$f" | cut -c1-10)" "$(date +%Y:%m:%d)"
	ok "as a mirror would show it" "$(dot "$f" 40 100) $(dot "$f" 600 100)" "003 333"
	run straight $P "$W3,mirror,wait,shutter,$W3,say,mirror,close"; f=$(last)
	ok "and as it is" "$(dot "$f" 40 100) $(dot "$f" 600 100) $(dot "$f" 230 100)" "333 003 033"
	for k in yuyv uyvy yuv420 yuv411 bggr; do
		run $k pattern:$k:320x240@15 "$W3,mirror,wait,shutter,$W3,say,mirror,close"; f=$(last)
		ok "a camera that sends $k" "$(identify -format '%wx%h' "$f" 2>&1) $(dot "$f" 20 50) $(dot "$f" 300 50) $(dot "$f" 115 50)" "320x240 333 003 033"
	done
	n=$(photos); run effect $P "$W3,effects,wait,wait,fx1,wait,shutter,$W3,say,close" 3.4; ok "an effect" "$(photos)" $((n + 1))
	run counted $P "$W3,timer,shutter,$W3,wait,wait,$W3,wait,say,timer,timer,close"; ok "after a countdown" "$(photos)" $((n + 2))
	run film $P "video,$W3,shutter,filming,$W3,$W3,shutter,filmed,wait,say,close" 6
	f=$(last); ok "a film" "$(films) $(unfinished)" "1 0"
	ok "with its sound" "$(ffprobe -v error -show_entries stream=codec_type -of csv=p=0 "$f" 2>&1 | sort | tr '\n' ' ')" "audio video "
	ok "five seconds of it, or so" "$(ffprobe -v error -show_entries format=duration -of csv=p=0 "$f" | awk '{print ($1 > 3.5 && $1 < 9) ? "yes" : $1}')" yes
	G4_CAMERA_TEST_GONE=300 run pulled $P "video,$W3,shutter,filming,off,filmed,$W3,say,$W3,close" 13
	ok "pulled out while filming: it says so" "$(says)" "The Camera Stopped"; ok "and what was filmed is kept" "$(films) $(unfinished)" "2 0"
	G4_CAMERA_TEST_SLOW=3 run givenup $P "video,$W3,shutter,wait,shutter,$W3,$W3,say,close"; ok "given up before the recorder was ready: nothing" "$(films) $(unfinished)" "2 0"
	# still there, but no more pictures come: the window stops the film after six seconds; or is closed before that
	G4_CAMERA_TEST_SILENT=240 run silent $P "video,$W3,shutter,filming,off,filmed,$W3,say,$W3,close"
	ok "silent while filming: it says so" "$(says)" "The Camera Stopped"; ok "and what was filmed is kept" "$(films) $(unfinished)" "3 0"
	G4_CAMERA_TEST_SILENT=240 run closed $P "video,$W3,shutter,filming,$W3,$W3,$W3,$W3,close"; ok "closed while it's silent: the film is kept" "$(films) $(unfinished)" "4 0"
	find "$HOME/Videos" -name '*.mov' -printf '%T@ %p\n' | sort -n | tail -2 | cut -d' ' -f2- | while read -r f; do rm -f "$f"; done
	# (the least of three times: a busy machine is still starting it when the first begins)
	G4_CAMERA_TEST=none "$T/camera/g4-camera" > "$T/idle.log" 2>&1 & p=$!; sleep 8; n=99; for i in 1 2 3; do m=$(own_wakes $p 10); [ "$m" -lt "$n" ] && n=$m; [ "$n" -le 10 ] && break; done; kill $p; wait $p 2>/dev/null
	ok "no camera: it sleeps (woke $n times in ten seconds)" "$([ "$n" -le 10 ] && echo yes)" yes
	run away $P "$W3,hide,$W3,say,close"; ok "in the Dock: the camera is let go" "${said%% *}" "on=0"
	run back $P "$W3,hide,$W3,show,$W3,say,close"; ok "and on again when it's back" "${said%% *}" "on=1"
	# Behind the lock screen, as apps/lock says it on the root window; and with the display off, on a Mac that doesn't lock:
	# this screen has no power to switch off, so what's asked about it is answered here ($T/off is there: it's off)
	printf '%s\n' '#include <fcntl.h>' '#include <unistd.h>' \
		'int DPMSQueryExtension(void *d, int *e, int *r) { (void)d; *e = *r = 0; return 1; }' \
		"int DPMSInfo(void *d, unsigned short *level, unsigned char *on) { (void)d; *on = 1; *level = access(\"$T/off\", F_OK) ? 0 : 3; return 1; }" \
		"int XResetScreenSaver(void *d) { (void)d; close(open(\"$T/awake\", O_CREAT | O_WRONLY, 0600)); return 1; }" > "$T/power.c"
	gcc -shared -fPIC -o "$T/power.so" "$T/power.c" || exit 2
	lock() { xprop -root -f _G4_LOCK_STATE 8s -set _G4_LOCK_STATE "$1"; }
	# saw NAME WORD: whether the program's newest line has it, within half a minute
	saw() { local i; for i in $(seq 60); do grep '^on=' "$T/$1.log" 2>/dev/null | tail -1 | grep -q -- "$2" && { echo yes; return; }; sleep .5; done; echo no; }
	say=$(printf 'say,%.0s' $(seq 200))
	start() { G4_CAMERA_TEST=$P G4_CAMERA_STEPS=$2 LD_PRELOAD="$(gcc -print-file-name=libasan.so) $T/power.so" "$T/camera/g4-camera" > "$T/$1.log" 2>&1 & p=$!; }
	stop() { kill $p; wait $p 2>/dev/null; ok "$1: no fault" "$(grep -c 'runtime error\|AddressSanitizer' "$T/$1.log")" 0; }
	# no window yet (its window manager is held up): the camera isn't opened
	kill -STOP $OWN_WM; start early "$say"; for i in $(seq 60); do sleep .5; [ "$(grep -c '^on=' "$T/early.log")" -ge 5 ] && break; done
	ok "before its window shows: the camera is off" "$(grep -c '^on=1' "$T/early.log") $([ "$(grep -c '^on=0' "$T/early.log")" -ge 5 ] && echo running)" "0 running"
	kill -CONT $OWN_WM; ok "and on once it does" "$(saw early on=1)" yes; stop early
	start locked "$say"; ok "in front: the camera is on" "$(saw locked on=1)" yes
	lock locking; lock locked; ok "behind the lock screen: it's let go" "$(saw locked on=0)" yes
	lock unlocked; ok "and on again after" "$(saw locked on=1)" yes
	touch "$T/off"; ok "the display off: it's let go" "$(saw locked on=0)" yes; rm "$T/off"; ok "and on again when somebody's back" "$(saw locked on=1)" yes; stop locked
	xdotool set_num_desktops 2; start desk "$say"; saw desk on=1 > /dev/null; xdotool set_desktop 1; ok "another desktop: it's let go" "$(saw desk on=0)" yes
	xdotool set_desktop 0; ok "and on again when it's shown" "$(saw desk on=1)" yes; stop desk
	lock locked; start behind "$say"; ok "opened behind the lock screen: it stays off" "$(saw behind on=0)$(sleep 3; saw behind on=0)" yesyes
	lock unlocked; ok "and goes on after" "$(saw behind on=1)" yes; stop behind
	n=$(films); rm -f "$T/awake"; start filmed "video,$W3,shutter,filming,$say"; saw filmed rec=1 > /dev/null; sleep 5; ok "filming keeps the display on" "$(ls "$T/awake")" "$T/awake"
	lock locked; ok "locked while filming: the film ends, and the camera is let go" "$(saw filmed 'on=0.*rec=0')" yes; lock unlocked
	ok "and it says so" "$(saw filmed 'says=The video was stopped early.')" yes; ok "the film is kept" "$(films) $(unfinished)" "$((n + 1)) 0"; stop filmed
	rm -f "$(find "$HOME/Videos" -name '*.mov' -printf '%T@ %p\n' | sort -n | tail -1 | cut -d' ' -f2-)"
	# killed while filming (its own number, from the shell that started it)
	G4_CAMERA_TEST=$P G4_CAMERA_STEPS="video,$W3,shutter,filming,say" "$T/camera/g4-camera" > "$T/killed.log" 2>&1 & p=$!
	saw killed rec=1 > /dev/null; sleep 6; kill -9 $p; wait $p 2>/dev/null
	ok "killed while filming: a part is there" "$(films) $(unfinished)" "2 1"
	run rescue $P "$W3,wait,say,ok,close"; ok "next time it says so" "$(says)" "A video was cut short last time."
	f=$(find "$HOME/Videos" -name '*.mov' -printf '%T@ %p\n' | sort -n | tail -1 | cut -d' ' -f2-); ok "and the film is there" "$(films) $(unfinished)" "3 0"
	ok "and plays" "$(ffprobe -v error -count_frames -select_streams v -show_entries stream=nb_read_frames -of csv=p=0 "$f" | awk '{print ($1 > 10 ? "yes" : $1)}')" yes
	# a disk of its own, in a namespace
	if unshare -Urm true 2>/dev/null; then
		export T P W3 SHOTS; export -f run ok says last photos films unfinished saw own_shot own_shown
		mv "$HOME/Videos" "$T/films"; mv "$HOME/Pictures" "$T/photos"; mkdir "$HOME/Videos" "$HOME/Pictures"
		unshare -Urm bash -c 'FAILED=0 LOOKED=0
			mount -t tmpfs -o size=200m none "$HOME/Videos"; mount -t tmpfs -o size=8k none "$HOME/Pictures"
			run fullphoto $P "$W3,shutter,$W3,say,ok,close" 4; ok "a full disk: the photo" "$(says)" "The photo couldn’t be saved."; ok "and no part of it is left" "$(photos)" 0
			: > "$T/fullfilm.log"; (saw fullfilm rec=1 > /dev/null; sleep 6; fallocate -l 150M "$HOME/Videos/fill"; dd if=/dev/zero of="$HOME/Videos/fill2" bs=1M 2> /dev/null) &
			run fullfilm $P "video,$W3,shutter,filming,say,filmed,wait,say,ok,close"; wait
			ok "filled while filming: it says so" "$(says)" "The video was stopped early."; ok "and what there was room for is kept" "$(films) $(unfinished)" "1 0"
			run noroom $P "video,$W3,shutter,$W3,say,ok,close"; ok "full before filming" "$(says)" "There’s too little room for a video."
			echo "$FAILED $LOOKED" > "$T/counts"'
		read -r a b < "$T/counts" && FAILED=$((FAILED + a)) LOOKED=$((LOOKED + b))
	else echo "   (no namespaces here: a full disk isn't tried)"; fi
	if [ -n "${SHOTS:-}" ]; then
		own_look dark
		run dark-none none "$W3,say,$W3,close" 3; run dark-on $P "$W3,$W3,say,close" 3.5
		run dark-effects $P "$W3,effects,$W3,say,close" 4; run dark-film $P "video,$W3,shutter,filming,$W3,$W3,shutter,filmed,say,close" 6
	fi
fi
[ $FAILED = 0 ] && echo "CAMERA: passed ($LOOKED)" || echo "CAMERA: $FAILED of $LOOKED FAILED"
exit $((FAILED > 0))
