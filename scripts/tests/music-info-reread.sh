#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Music's Get Album Info writes to the songs it has shown, and to no others, also when the library is read again while it asks (music-info-reread.c).
# Homes, a screen and songs of its own; nothing is asked of the internet. Needs ffmpeg. In the VM:
#   scripts/tests/music-info-reread.sh [CASE...]     APPS=FOLDER: another source tree's apps, with music in it
#   SANITIZE=1: with the address and undefined behaviour sanitizers
set -u
S=$(cd "$(dirname "$0")/../.." && pwd) W=$(mktemp -d /var/tmp/music-info.XXXXXX) || exit 1
X=
trap '[ -z "$X" ] || kill $X 2>/dev/null; wait 2>/dev/null; rm -rf "${W:?}"' EXIT
cp -r "${APPS:-$S/apps}"/music $W/music && find $W/music -name '*.o' -delete
F=; [ -z "${SANITIZE:-}" ] || F="-fsanitize=address,undefined -fno-sanitize=nonnull-attribute -fno-omit-frame-pointer"     # (grid.c compares two empty lists, NULL and 0 long)
export ASAN_OPTIONS=detect_leaks=0
cd $W/music || exit 1
P="gtk+-3.0 gdk-x11-3.0 gstreamer-1.0 gstreamer-pbutils-1.0 gstreamer-tag-1.0 gstreamer-audio-1.0 taglib_c json-glib-1.0 libsoup-3.0 gl x11"
C="cc -std=gnu11 -O2 -g -Wall -Wextra $F -I. $(pkg-config --cflags $P)" D='-DMUSIC_DATADIR="/nowhere"'
$C "$D" -Dmain=music_main -c -o main-test.o main.c &&
$C "$D" -o $W/test $S/scripts/tests/music-info-reread.c main-test.o library.c player.c panel.c grid.c pages.c views.c covers.c radio.c tags.c cd.c mpris.c \
	visual/*.c $(pkg-config --libs $P) -lm || exit 1
mkdir -p $W/Music/A $W/Music/B $W/more $W/away
ffmpeg -nostdin -loglevel error -f lavfi -i "sine=frequency=440:duration=1" -c:a libvorbis $W/tone.ogg || exit 1
song() { ffmpeg -nostdin -loglevel error -i $W/tone.ogg -c copy -metadata title="$2" -metadata artist=Someone -metadata album="$3" -metadata track=$4 "$1"; }
for i in $(seq 12); do n=$(printf %02d $i); song $W/Music/A/$n.ogg "Old $i" First $i; song $W/Music/B/$n.ogg "Other $i" Second $i; done
for i in 3 4 5; do song $W/more/0$i.ogg "Quite another $i" Third $((i + 20)); done
touch -d 2026-01-05 $W/Music/*/*.ogg
Xvfb -displayfd 5 -screen 0 1100x800x24 -nolisten tcp -noreset 5> $W/display > /dev/null 2>&1 & X=$!
for _ in $(seq 900); do [ -s $W/display ] && break; sleep .1; done
export DISPLAY=:$(cat $W/display) GDK_BACKEND=x11 NO_AT_BRIDGE=1 LC_ALL=C.UTF-8 GTK_USE_PORTAL=0
[ $# -gt 0 ] || { mapfile -t cases < <(sed -n 's/^\tCASE("\(.*\)").*/\1/p' "$S/scripts/tests/music-info-reread.c"); set -- "${cases[@]}"; }
n=0 bad=0
for c; do
	rm -rf "$W/home"; mkdir -p $W/home/.config/g4linux; cp -rp $W/Music $W/more $W/away $W/home/
	HOME=$W/home XDG_CACHE_HOME=$W/home/.cache XDG_CONFIG_HOME=$W/home/.config XDG_DATA_HOME=$W/home/.local/share timeout ${LIMIT:-90} \
		unshare -Urnpf --kill-child --mount-proc dbus-run-session -- $W/test "$c" > $W/out 2>&1; r=$?
	n=$((n + 1))
	if [ $r = 0 ] && ! grep -qE 'runtime error|ERROR: Addr' $W/out; then echo "ok   $c"; else
		bad=$((bad + 1)); echo "FAIL $c"; [ $r -le 1 ] || echo "     ended with $r"; grep -aE '^     |CRITICAL|runtime error|ERROR: Addr|    #[0-6] ' $W/out | head -${LINES_SHOWN:-8}; fi
done
echo "Music, Get Album Info while the library is read again: $((n - bad)) passed, $bad failed"
[ $bad = 0 ]
