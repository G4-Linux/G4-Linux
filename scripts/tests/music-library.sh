#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Music's library: playlists, play counts and the index, with file names that aren't UTF-8, a playlists file
# written by an older Music, a damaged one, and songs moved and renamed. No screen needed. Needs ffmpeg.
#   scripts/tests/music-library.sh            (built with AddressSanitizer and UBSan)
set -eu
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$HERE/../../apps/music"
T="$(mktemp -d "${TMPDIR:-/var/tmp}/music-library.XXXXXX")"
trap 'rm -rf "$T"' EXIT
PKGS="gtk+-3.0 gstreamer-1.0 gstreamer-pbutils-1.0 taglib_c json-glib-1.0 libsoup-3.0"
gcc -std=gnu11 -g -O1 -Wall -Wextra -fsanitize=address,undefined -I"$SRC" -o "$T/test" \
	"$HERE/music/library-test.c" "$SRC/library.c" $(pkg-config --cflags --libs $PKGS)
gcc -std=gnu11 -g -O1 -Wall -Wextra -fsanitize=address,undefined -I"$SRC" -o "$T/tags-test" \
	"$HERE/music/tags-test.c" "$SRC/tags.c" $(pkg-config --cflags --libs $PKGS)
gcc -std=gnu11 -g -O1 -Wall -Wextra -fsanitize=address,undefined -I"$SRC" -o "$T/queue-test" \
	"$HERE/music/queue-test.c" $(pkg-config --cflags --libs $PKGS) -lm
export HOME="$T/home" XDG_CONFIG_HOME="$T/home/.config" XDG_DATA_HOME="$T/home/.local/share" XDG_CACHE_HOME="$T/home/.cache"
export ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1
M="$HOME/Music"; D="$XDG_DATA_HOME/g4linux/music"
mkdir -p "$M/A" "$M/B" "$M/Old Mac" "$XDG_CONFIG_HOME" "$D"
odd="$M/Old Mac/Caf"$'\xe9'".ogg"
n=0
for f in "$M/A/1.ogg" "$M/A/2.ogg" "$M/B/3.ogg" "$odd"; do
	n=$((n + 1))
	ffmpeg -nostdin -loglevel error -y -f lavfi -i "sine=frequency=$((300 + n * 50)):duration=$n" -c:a libvorbis "$T/tone.ogg"
	mv "$T/tone.ogg" "$f"; touch -d "2026-01-0$n" "$f"
done
bad=0
step() { "$T/test" "$1" "$M" 2> "$T/err" || { bad=1; cat "$T/err"; }; }
step make
step again
cp "$D/playlists.json" "$T/good.json"
printf '[\n{"name":"Road Trip","paths":["%s"]},\n{"name":"Old Songs","paths":["%s"]}\n]\n' "$M/A/1.ogg" "$odd" > "$D/playlists.json"
step legacy
printf '[\n{"name":"Precious","paths":["/x' > "$D/playlists.json"
step damaged
cp "$T/good.json" "$D/playlists.json"
mv "$M/A/1.ogg" "$M/B/one.ogg"; mv "$odd" "$M/Old Mac/Cafe.ogg"
step moved
# Changing details and artwork, in every kind of file
S="$T/songs"; mkdir -p "$S"
ffmpeg -nostdin -loglevel error -f lavfi -i "testsrc2=size=300x300" -frames:v 1 "$S/art.jpg"
for x in ogg:libvorbis opus:libopus mp3:libmp3lame flac:flac m4a:aac wav:pcm_s16le; do
	ffmpeg -nostdin -loglevel error -f lavfi -i "sine=frequency=440:duration=3" -c:a "${x#*:}" \
		-metadata title=Old -metadata artist=Someone -metadata album=First -metadata track=1/12 "$S/s.${x%%:*}"
done
echo words > "$S/not a song.mp3"
"$T/tags-test" "$S" 2> "$T/err" || { bad=1; cat "$T/err"; }
ASAN_OPTIONS=detect_leaks=0 timeout 60 "$T/queue-test" 2> "$T/err" || { bad=1; cat "$T/err"; }
[ $bad = 0 ] && echo "music-library: all passed"
exit $bad
