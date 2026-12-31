#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Videos' checks and screenshots, on the tests' headless screen (scripts/tests/videos-app.sh)
# with sample videos made by ffmpeg: the self-test; the thumbnail helper (and its cache
# entries, named and labelled as Files' and Photos'); the library; playing each sample
# (MPEG-2 as a DVD's, H.264, MPEG-4 Part 2 as our screen recordings, Matroska, and a voice
# memo's Opus); the keys; where you stopped, kept and resumed; Continue Watching; New Screen
# Recording; and nothing running while paused.
# In a folder of its own (deleted after; G4_KEEP=1 keeps it), so that several can run at once.
#   G4_TEST_WORDS=xx scripts/tests/videos-checks.sh      (in a made-up language; app-checks.sh)
#   scripts/tests/videos-checks.sh            (Automatic: XVideo, here mpv's X11 output: Xvfb has no XVideo ports)
#   G4_VIDEOS_RENDER=sw scripts/tests/videos-checks.sh   (the software renderer; the screenshots are this way)
set -u
REPO=$(cd "$(dirname "$0")/../.." && pwd)
cd "$REPO" || exit 1
export G4VIDEOS_DIR=$(mktemp -d "${G4_TEST_ROOT:-$HOME/work}/videos-checks.XXXXXX")
S=$REPO/scripts/tests/videos-app.sh
T=$G4VIDEOS_DIR
H=$T/home
. scripts/tests/app-checks.sh
SERVER=
trap '[ -n "$SERVER" ] && group_stop $SERVER; $S stop > /dev/null; [ -n "${G4_KEEP:-}" ] || $S wipe > /dev/null' EXIT
. scripts/tests/own-procs.sh
said() { grep -aq "$1" $T/play.log; }
hover() { $S x xdotool mousemove 500 400; $S settled; $S x xdotool mousemove 512 412; $S settled; }
pos_of() { python3 -c "
import configparser,sys
c=configparser.ConfigParser(interpolation=None); c.read('$H/.local/share/g4linux/videos/library.ini')
for s in c.sections():
    if c[s].get('path','').endswith(sys.argv[1]): print(c[s].get('position','0')); break
else: print(0)" "$1"; }
gone() {        # the last one quite closed (else the next would be handed to it, not start)
	until_true "! running" 60 || { echo "      (it didn't close)"; . scripts/tests/own-procs.sh; group_stop "$($S pid)"; }
}
in_front() { [ "$($S x xdotool getactivewindow getwindowpid 2> /dev/null)" = "$($S pid)" ]; }
on_glass() {    # is there a film to be seen: the middle of the window in front as the screen shows it, with a film's colours, and moving? (The controls over a black one have a few dozen, and move as they go.)
	local X Y WIDTH HEIGHT i
	eval "$($S x xdotool getactivewindow getwindowgeometry --shell 2> /dev/null | grep -E '^(X|Y|WIDTH|HEIGHT)=[0-9]+$')"
	[ -n "${HEIGHT:-}" ] || return 1
	for i in 1 2; do G4VIDEOS_SHOTS=$T/glass $S shot $i $((X + WIDTH / 4)) $((Y + HEIGHT / 4)) $((WIDTH / 2)) $((HEIGHT / 2)) > /dev/null; sleep .4; done
	python3 -c "
from PIL import Image; import sys
a, b = (Image.open('$T/glass/%d.png' % i).convert('RGB') for i in (1, 2)); n = len(a.getcolors(1 << 24)); print('%d colours, %s' % (n, 'moving' if a.tobytes() != b.tobytes() else 'standing still'))
sys.exit(0 if n > 1000 and a.tobytes() != b.tobytes() else 1)" > $T/glass.txt
}
play() {        # FILE: opened, playing, and with the keyboard (not "settled": what plays never is, where the processor is slow or busy)
	gone; : > $T/play.log
	setsid $S videos "$1" > $T/play.log 2>&1 < /dev/null &
	until_true 'said ": open, "'
	until_true in_front
}

$S build | head -1
in_language videos
$S data > /dev/null
$S start > /dev/null
export G4_VIDEOS_TEST=1 G4_VIDEOS_TIMING=1

out=$($S videos --self-test)
check "the self-test: $(echo "$out" | tail -1)" 'echo "$out" | grep -q " 0 failed"'

# The thumbnail helper.
mkdir -p $T/scratch
info=$($S videos --thumbnail "$H/Videos/DVD Concert.mpg" $T/scratch/dvd.png 256; echo "exit=$?")
check "--thumbnail: a frame of the DVD's MPEG-2, and its length and size ($(echo $info | tr '\n' ' '))" \
	'echo "$info" | grep -q "^40.0[0-9]* 720 480 0" && echo "$info" | grep -q "exit=0" && [ -s $T/scratch/dvd.png ]'
check "...labelled as the shared cache's thumbnails are (Thumb::URI, Thumb::MTime)" 'python3 -c "
from PIL import Image; import sys
im=Image.open(\"$T/scratch/dvd.png\"); t=im.text
sys.exit(0 if t.get(\"Thumb::URI\",\"\").startswith(\"file:///\") and t.get(\"Thumb::MTime\") and im.size[0]==256 else 1)"'
info=$($S videos --thumbnail "$H/Music/Voice Memos/Memo 1.opus" $T/scratch/memo.png 256; echo "exit=$?")
check "...a voice memo: sound only, no picture ($(echo $info | tr '\n' ' '))" 'echo "$info" | grep -q " 0 0 1" && echo "$info" | grep -q "exit=2"'

# The library: thumbnails for every video, made one at a time.
setsid $S videos > $T/lib.log 2>&1 < /dev/null &
# (one of its helpers held up for 16 s, with its video open: slow isn't the same as no picture)
until_true running; A=$($S pid)
for i in $(seq 3000); do
	X=$(pgrep -P "$A" | head -1)
	[ -n "$X" ] && ls -l "/proc/$X/fd" 2> /dev/null | grep -q -- "-> $H/" && { kill -STOP "$X"; sleep 16; kill -CONT "$X"; break; }
	sleep .02
done
echo "      (a helper was held up: $([ "$i" -lt 3000 ] && echo yes || echo no))"
until_true 'grep -aq "thumbnails done" $T/lib.log' 300
n=$(ls $H/.cache/thumbnails/large 2> /dev/null | wc -l)
check "the library makes each video's thumbnail ($n of 6), in the shared cache" '[ "$n" -ge 6 ]'
check "...and knows each one's length" '[ "$(grep -c "^duration=" $H/.local/share/g4linux/videos/library.ini)" -ge 6 ]'
key ctrl+w

# The DVD's picture: plays, pauses, seeks; where you stopped is kept. (It's 40 s long: paused before anything that can take a while.)
F="$H/Videos/DVD Concert.mpg"
play "$F"
check "the DVD's MPEG-2 opens and plays ($(grep -a -o 'drawn by [A-Za-z0-9 ]*' $T/play.log | tail -1))" 'grep -aq "DVD Concert: playing" $T/play.log'
until_true 'said "off it goes"' 30
check "...once its window has its size, not before" 'grep -a -o "playing, [0-9]* ms\|off it goes" $T/play.log | tr "\n" " " | grep -q "^playing, [0-9]* ms off it goes $"'
scripts=$(cat /proc/$($S pid)/task/*/comm 2> /dev/null | grep -c "^lua/")
check "...with none of mpv's own scripts running (${scripts})" '[ "$scripts" = 0 ]'
WID=$($S x xdotool search --name "^DVD Concert$" | head -1)
bypass() { [ -n "$WID" ] && timeout 5 $S x xprop -id "$WID" _NET_WM_BYPASS_COMPOSITOR; }
check "playing, it asks the compositor to stand aside (_NET_WM_BYPASS_COMPOSITOR = 1)" 'bypass | grep -q "= 1"'
key space
until_true 'said "paused at"' 30
check "...and paused, asks it back" 'bypass | grep -q "not found\|no such"'
at=$(grep -a "paused at" $T/play.log | tail -1 | sed 's/.*paused at \([0-9.]*\).*/\1/')
check "Space pauses it (at ${at:-?} s)" '[ -n "$at" ]'
hover
[ "${G4_VIDEOS_RENDER:-}" = sw ] && $S shot videos-player > /dev/null
key shift+Right
key Down
check "Down: the volume down by 5" 'grep -aq "volume 95" $T/play.log'
state() { [ -n "$WID" ] && timeout 5 $S x xprop -id "$WID" _NET_WM_STATE; }
key f
check "F: full screen" 'state | grep -q FULLSCREEN'
key f
check "...and F again: back" 'state | grep -q "_NET_WM_STATE" && ! state | grep -q FULLSCREEN'
# Paused: does anything run?
P=$($S pid)
$S settled
sleep 5
read -r u1 c1 < <(used $P)
sleep 20
read -r u2 c2 < <(used $P)
now "paused for 20 s: no processor ($((u2 - u1)) ticks), wake-ups $((c2 - c1)) (all threads, mpv's too)" \
	'[ $((u2 - u1)) -le 1 ] && [ $((c2 - c1)) -le 20 ]'
key ctrl+w
gone
p=$(pos_of "DVD Concert.mpg")
check "closing keeps where you stopped (${p} s: paused at ${at}, then 15 on)" 'python3 -c "import sys; sys.exit(0 if abs(float(\"$p\") - float(\"${at:-0}\") - 15) < 1.5 else 1)"'
play "$F"
from=$(grep -a "DVD Concert: open" $T/play.log | tail -1 | sed 's/.*from \([0-9.]*\).*/\1/')
check "opened again, it carries on from there (from ${from})" 'python3 -c "import sys; sys.exit(0 if abs(float(\"${from:-0}\") - float(\"$p\")) < 1.5 else 1)"'
key space       # (part-watched it stays, for Continue Watching)
# New Screen Recording, from the player's menu (Open File, Open Location, Open Folder, Show
# Library, New Screen Recording).
rm -f $T/opened
click 500 300 3
key Down Down Down Down Down Return
check "New Screen Recording asks the shell for its toolbar, set to record (g4-shell --open record)" 'grep -q "^g4-shell --open record" $T/opened'
key ctrl+w
grep -a "frames \(drawn\|played\)" $T/play.log | sed 's/^/      /'

# The others: each plays (frames drawn), the memo as sound alone.
for f in "Videos/Holiday in Nelson.mp4" "Videos/Old Camcorder.avi" "Videos/Family/Wedding Highlights.mkv" \
	 "Desktop/Screen Recording 2026-12-15 at 19.42.10.mp4"; do
	play "$H/$f"
	sleep 3
	key ctrl+w
	gone
	codec=$(grep -a "frames \(drawn\|played\)" $T/play.log | sed 's/.*: [^,]*, \(.*\) [0-9]*x[0-9]* at.*/\1/' | head -1)
	frames=$(grep -a "frames \(drawn\|played\)" $T/play.log | sed 's/.*: \([0-9]*\) frames \(drawn\|played\).*/\1/')
	check "$(basename "$f") plays ($codec: ${frames:-0} frames in 3 s or more)" '[ "${frames:-0}" -gt 0 ]'
done
if [ -d $T/DVD/MY_CONCERT/VIDEO_TS ]; then
	play $T/DVD/MY_CONCERT
	key ctrl+w
	check "a DVD (a disc's VIDEO_TS folder) plays, through mpv's DVD reader ($(grep -a -o 'MY CONCERT: open, [0-9x]*' $T/play.log | tail -1))" \
		'grep -aq "MY CONCERT: open, 720x" $T/play.log && grep -aq "MY CONCERT: playing" $T/play.log'
fi
play "$H/Music/Voice Memos/Memo 1.opus"
check "a voice memo (Opus) plays as sound alone" 'grep -aq "Memo 1: open, 0x0 (sound only)" $T/play.log && grep -aq "Memo 1: playing" $T/play.log'
hover
[ "${G4_VIDEOS_RENDER:-}" = sw ] && $S shot videos-sound > /dev/null
key ctrl+w

# Choosing: two languages, subtitles and chapters (a Matroska film).
play "$H/Videos/Lake Weekend.mkv"
check "a film's choices: 2 sound, 1 subtitles, 3 chapters" 'grep -aq "to choose from: 2 sound, 1 subtitles, 3 chapters" $T/play.log'
check "...in words (English, French)" 'grep -aq "sound: \[*English" $T/play.log && grep -aq "sound: \[*French" $T/play.log'
# (the menu: Open File, Open Location, Open Folder, Show Library, New Screen Recording, Movie Inspector; Sound: English, French)
click 400 300 3
key Down Down Down Down Down Down Down Down Return
check "choosing French from the menu switches the sound to it" 'grep -aq "sound 2," $T/play.log'
hover
key Page_Down
check "Page Down: the next chapter" 'grep -aq "chapter 2," $T/play.log'
hover
[ "${G4_VIDEOS_RENDER:-}" = sw ] && $S shot videos-chapters > /dev/null
key ctrl+w

# A playlist, and a folder through.
play "$H/Videos/Evening.m3u"
check "an .m3u: its three, one after another" 'grep -aq "3 in the playlist" $T/play.log'
hover
key Page_Down
check "...Page Down: the next of them" 'grep -aq "playlist item 2" $T/play.log'
key ctrl+w
play "$H/Videos"
until_true 'said "in the playlist"'
n=$(grep -a -o "[0-9]* in the playlist" $T/play.log | sort -n | tail -1)
check "a folder: every video in it, one after another ($n)" '[ "${n%% *}" -ge 4 ]'
key ctrl+w

# An address: a video, and sound alone (a station's stand-in), from a server on this machine.
setsid python3 -u -m http.server 0 --directory $H --bind 127.0.0.1 > $T/server.log 2>&1 < /dev/null &
SERVER=$!
until_true 'grep -q "port [0-9]" $T/server.log'
PORT=$(sed -n 's/.* port \([0-9]*\).*/\1/p' $T/server.log | head -1)
# (an MPEG stream: Python's little server can't serve parts of a file, which an MP4 with its
# index at the end needs)
play "http://127.0.0.1:$PORT/Videos/DVD%20Concert.mpg"
check "Open Location: a video from an address plays" 'grep -aq "open, 720x480" $T/play.log && grep -aq ": playing at" $T/play.log'
key ctrl+w
play "http://127.0.0.1:$PORT/Music/Voice%20Memos/Memo%201.opus"
check "...and sound alone, as a radio station's" 'grep -aq "(sound only)" $T/play.log && grep -aq ": playing at" $T/play.log'
key ctrl+w
group_stop $SERVER; SERVER=

# What the screen shows, not what Videos says: a film as Videos starts, in full screen and back.
play "$H/Videos/Holiday in Nelson.mp4"
until_true on_glass 10
check "a film's picture is on the screen, and moves ($(cat $T/glass.txt))" on_glass
$S x xdotool key f; sleep 1; until_true on_glass 5
check "...in full screen ($(cat $T/glass.txt))" on_glass
$S x xdotool key f; sleep 1; until_true on_glass 5
check "...and back in its window ($(cat $T/glass.txt))" on_glass
key ctrl+w

# mpv makes its window within Videos' own over a connection to X of its own. Whoever is quicker: here Videos' thread stands
# still for a second and a half as soon as mpv has the film, and what it hasn't sent to X by then comes too late.
printf '%s\n' '#define _GNU_SOURCE' '#include <dlfcn.h>' '#include <string.h>' '#include <unistd.h>' \
	'int mpv_command_async(void *m, unsigned long long id, const char **a) {' \
	'int (*f)(void *, unsigned long long, const char **) = dlsym(RTLD_NEXT, "mpv_command_async"); int r = f(m, id, a);' \
	'if (a[0] && !strcmp(a[0], "loadfile")) usleep(1500000); return r; }' > $T/late.c
cc -shared -fPIC -o $T/late.so $T/late.c -ldl
gone; : > $T/play.log
LD_PRELOAD=$T/late.so setsid $S videos "$H/Videos/Holiday in Nelson.mp4" > $T/play.log 2>&1 < /dev/null &
until_true 'said ": open, [1-9]" || said "X Error"' 30
check "X has Videos' window before mpv is told of it, however slow Videos is$(grep -a -o "X Error[^(]*(BadWindow" $T/play.log | sed 's/^/: /')" 'said ": open, [1-9]" && running'
key ctrl+w
# mpv takes the news that Videos' window is shown for its own window's, if it asked for news of it before: it never shows its
# own then, and the film is black. Here Videos goes on once mpv has asked, and mpv has its first picture long after that, as on a G4.
# (vo=x11: this screen has no XVideo, and mpv trying that first would only ask the second time, too late.)
printf '%s\n' '#define _GNU_SOURCE' '#include <X11/Xlib.h>' '#include <dlfcn.h>' '#include <string.h>' '#include <unistd.h>' 'static volatile int asked;' \
	'int XSelectInput(Display *d, Window w, long m) { int (*f)(Display *, Window, long) = dlsym(RTLD_NEXT, "XSelectInput"); int r = f(d, w, m);' \
	'if (m == StructureNotifyMask && w != DefaultRootWindow(d) && gettid() != getpid()) { XSync(d, False); asked = 1; } return r; }' \
	'int avcodec_open2(void *c, const void *k, void **o) { int (*f)(void *, const void *, void **) = dlsym(RTLD_NEXT, "avcodec_open2");' \
	'usleep(700000); return f(c, k, o); }' \
	'int mpv_command_async(void *m, unsigned long long id, const char **a) {' \
	'int (*f)(void *, unsigned long long, const char **) = dlsym(RTLD_NEXT, "mpv_command_async"); int r = f(m, id, a);' \
	'if (a[0] && !strcmp(a[0], "loadfile")) for (int i = 0; i < 300 && !asked; i++) usleep(10000); return r; }' > $T/between.c
cc -shared -fPIC -o $T/between.so $T/between.c -ldl
gone; : > $T/play.log
LD_PRELOAD=$T/between.so G4_VIDEOS_MPV=vo=x11 setsid $S videos "$H/Videos/Holiday in Nelson.mp4" > $T/play.log 2>&1 < /dev/null &
until_true 'said "off it goes"' 30; until_true in_front; until_true on_glass 5
check "a film is to be seen, not only heard, though mpv was there before Videos' window was shown ($(cat $T/glass.txt))" on_glass
key ctrl+w
# The other way round as a film is closed: mpv has to end while its window is there. Had X taken the window with ours, mpv
# could wait for ever for word of the last pictures, and Videos for mpv. Held back here before it tells mpv to end.
printf '%s\n' '#define _GNU_SOURCE' '#include <dlfcn.h>' '#include <unistd.h>' 'void mpv_terminate_destroy(void *m) {' \
	'void *(*g)(void) = dlsym(RTLD_DEFAULT, "gdk_display_get_default"); void (*s)(void *) = dlsym(RTLD_DEFAULT, "gdk_display_sync");' \
	'void (*f)(void *) = dlsym(RTLD_NEXT, "mpv_terminate_destroy"); s(g()); usleep(300000); f(m); }' > $T/gone.c
cc -shared -fPIC -o $T/gone.so $T/gone.c -ldl
gone; : > $T/play.log
LD_PRELOAD=$T/gone.so G4_VIDEOS_MPV=log-file=$T/mpv.log setsid $S videos "$H/Videos/Holiday in Nelson.mp4" > $T/play.log 2>&1 < /dev/null &
until_true 'said "off it goes"' 30; until_true in_front; key ctrl+w; gone
n=$(grep -c "window was destroyed" $T/mpv.log)
check "a film that's playing is closed: mpv ends before its window does" '[ -s $T/mpv.log ] && [ "$n" = 0 ] && said "frames played"'

# A DVD in the drive, not mounted (a disc's image stands in for the drive).
if [ -f $T/DVD/concert.iso ]; then
	d=$(G4_VIDEOS_DRIVES=$T/DVD/concert.iso $S videos --discs)
	check "a DVD in the drive, not mounted, is found ($(echo $d))" 'echo "$d" | grep -q "DVD.MY_CONCERT"'
	play $T/DVD/concert.iso
	check "...and plays (its title, through mpv's DVD reader)" 'grep -aq "to choose from: .* 1 titles" $T/play.log && grep -aq ": playing at" $T/play.log'
	key ctrl+w
	export G4_VIDEOS_DRIVES=$T/DVD/concert.iso
fi

# The library again: Continue Watching has the DVD, part-way.
for dark in no yes; do
	export G4VIDEOS_DARK=$dark
	suffix=$([ $dark = no ] || echo -dark)
	gone
	setsid $S videos > $T/lib.log 2>&1 < /dev/null &
	until_true 'visible Videos'
	$S settled
	$S x xdotool mousemove 980 740
	$S shot videos-watch-now$suffix 70 46 884 628 > /dev/null
	key ctrl+2
	$S shot videos-library$suffix 70 46 884 628 > /dev/null
	[ $dark = yes ] || key ctrl+w
done
key ctrl+1
click 238 256        # (the first card)
until_true 'grep -aq ": open, " $T/lib.log'
from=$(grep -a ": open, " $T/lib.log | tail -1 | sed 's/.* from \([0-9.]*\).*/\1/')
now "Continue Watching: the first of them goes on from where it stopped (from ${from:-?} s)" 'python3 -c "import sys; sys.exit(0 if float(\"${from:-0}\") > 1 else 1)"'
echo "$pass passed, $fail failed"
[ $fail = 0 ]
