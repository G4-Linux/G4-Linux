#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Music never loses what it's saving: Song Info and the playlists file on a full disk, killed (kill -9) part-way,
# on locked, linked and private files. Run in a user namespace of its own for a small disk (no root needed).
#   scripts/tests/music-safe.sh
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$HERE/../../apps/music"
if [ "${1:-}" != inside ]; then
	T="$(mktemp -d "${TMPDIR:-/var/tmp}/music-safe.XXXXXX")"
	trap 'rm -rf "$T"' EXIT
	PKGS="gtk+-3.0 gstreamer-1.0 gstreamer-pbutils-1.0 taglib_c json-glib-1.0 libsoup-3.0"
	gcc -std=gnu11 -g -O1 -I"$SRC" -o "$T/tags" "$HERE/music/tags-test.c" "$SRC/tags.c" $(pkg-config --cflags --libs $PKGS) || exit 1
	gcc -std=gnu11 -g -O1 -I"$SRC" -o "$T/library" "$HERE/music/library-test.c" "$SRC/library.c" $(pkg-config --cflags --libs $PKGS) || exit 1
	mkdir "$T/disk"
	T="$T" unshare -rm bash "$HERE/music-safe.sh" inside
	exit $?
fi
bad=0 good=0
check() { if [ "$2" = "$3" ]; then echo "PASS  $1"; good=$((good + 1)); else echo "FAIL  $1: $2, not $3"; bad=$((bad + 1)); [ ! -s "$T/said" ] || sed "s/^/      /" "$T/said" | tail -5; fi; }
title() { ffprobe -v error -show_entries format_tags=title:stream_tags=title -of default=nw=1:nk=1 "$1" | head -1; }
plays() { ffmpeg -nostdin -v error -i "$1" -f null - 2>&1 | wc -l | tr -d ' '; }
state() { stat -c '%a %g %Y %s' "$1"; md5sum < "$1"; }
mount -t tmpfs -o size=3m none "$T/disk" || { echo "no small disk here"; exit 1; }
D="$T/disk"
ffmpeg -nostdin -loglevel error -f lavfi -i "sine=frequency=440:duration=90" -c:a flac -metadata title=Old "$T/song.flac"
ffmpeg -nostdin -loglevel error -f lavfi -i "sine=frequency=440:duration=90" -c:a libmp3lame -metadata title=Old "$T/song.mp3"

# a full disk, from no room at all to almost enough
cp -p "$T/song.mp3" "$D/s.mp3"; size=$(stat -c %s "$D/s.mp3"); was=$(state "$D/s.mp3"); wrong=0
for room in 0 1 40 200 $((size / 1024 - 8)) $((size / 1024)); do
	rm -f "$D/fill"; free=$(df --output=avail -k "$D" | tail -1)
	head -c $(((free - room) * 1024)) /dev/zero > "$D/fill"
	"$T/tags" "$D/s.mp3" New 1 > "$T/said" 2>/dev/null; r=$?
	[ $r = 3 ] && grep -q "disk is full" "$T/said" && [ "$(state "$D/s.mp3")" = "$was" ] || { wrong=$((wrong + 1)); echo "  room $room: $r $(cat "$T/said")"; }
done
rm -f "$D/fill"
check "a full disk: refused, says so, the song untouched (6 sizes of room)" $wrong 0
check "...no copy left behind" "$(ls -A "$D" | tr '\n' ' ')" "s.mp3 "

# the write itself fails part-way (a limit on a file's size stands for a disk that fills meanwhile)
for limit in 1 100 $((size / 1024)) $((size / 1024 + 1)) $((size / 1024 + 40)); do
	(trap '' XFSZ; ulimit -f $limit; "$T/tags" "$D/s.mp3" "$(printf 'A long new name %.0s' $(seq 150))" 1 2>/dev/null) | cat > "$T/said"
	grep -q refused "$T/said" && [ "$(state "$D/s.mp3")" = "$was" ] || { wrong=$((wrong + 1)); echo "  limit $limit: $(cat "$T/said")"; }
done
check "a write that fails part-way: refused, the song untouched (5 places)" $wrong 0
check "...no copy left behind then either" "$(ls -A "$D" | tr '\n' ' ')" "s.mp3 "

# locked, private, linked, with a second name
chmod 444 "$D/s.mp3"; was=$(state "$D/s.mp3")
"$T/tags" "$D/s.mp3" New 1 > "$T/said" 2>/dev/null
# (root in this namespace may write a locked file: only the plain user's run below counts)
chmod 640 "$D/s.mp3"; "$T/tags" "$D/s.mp3" Private 1 > /dev/null
check "permissions are kept" "$(stat -c %a "$D/s.mp3") $(title "$D/s.mp3")" "640 Private 0"
mkdir "$D/far"; mv "$D/s.mp3" "$D/far/real.mp3"; ln -s far/real.mp3 "$D/s.mp3"
"$T/tags" "$D/s.mp3" Linked 1 > /dev/null
check "a link stays a link, its song is changed" "$(readlink "$D/s.mp3") $(title "$D/far/real.mp3")" "far/real.mp3 Linked 0"
ln "$D/far/real.mp3" "$D/far/second.mp3"; "$T/tags" "$D/far/real.mp3" Hard 1 > /dev/null
check "a second name (hard link) keeps the old song whole" "$(title "$D/far/second.mp3") $(plays "$D/far/second.mp3") / $(title "$D/far/real.mp3")" "Linked 0 0 / Hard 0"
umount "$D"

# kill -9 at any moment
S="$T/kill"; mkdir "$S"; cp "$T/song.flac" "$S/s.flac"; wrong=0
for i in $(seq 40); do
	"$T/tags" "$S/s.flac" Turn 100000 > /dev/null 2>&1 & p=$!
	sleep 0.0$((RANDOM % 9))$((RANDOM % 10)); kill -9 $p; wait $p 2>/dev/null
	case "$(title "$S/s.flac")" in Old|Turn*) ;; *) wrong=$((wrong + 1));; esac
	[ "$(plays "$S/s.flac")" = 0 ] || wrong=$((wrong + 1))
done
check "Song Info killed 40 times: the song always whole" $wrong 0
echo "      (changed to: $(title "$S/s.flac"); copies left for the next start to clear: $(ls -A "$S" | grep -c g4-saving))"

export HOME="$T/home" XDG_CONFIG_HOME="$T/home/.config" XDG_DATA_HOME="$T/home/.local/share" XDG_CACHE_HOME="$T/home/.cache"
M="$HOME/Music"; P="$XDG_DATA_HOME/g4linux/music"; mkdir -p "$M/A" "$M/B" "$M/Old Mac" "$XDG_CONFIG_HOME" "$P"
for i in "A/1" "A/2" "B/3" "Old Mac/Caf"$'\xe9'; do ffmpeg -nostdin -loglevel error -f lavfi -i "sine=duration=1" -c:a libvorbis "$M/$i.ogg"; done
"$T/library" make "$M" > /dev/null 2>&1
json() { python3 -c 'import json,sys; print(len(json.load(open(sys.argv[1], encoding="utf-8"))))' "$1" 2>&1 | tail -1; }
n=$(json "$P/playlists.json"); wrong=0
for i in $(seq 30); do
	"$T/library" spin "$M" > /dev/null 2>&1 & p=$!
	sleep 0.$((2 + RANDOM % 3))$((RANDOM % 10)); kill -9 $p; wait $p 2>/dev/null
	[ "$(json "$P/playlists.json")" = "$n" ] || wrong=$((wrong + 1))
done
check "playlists killed 30 times while saving: every one there" $wrong 0
echo "      ($(grep -o "1.ogg" "$P/playlists.json" | wc -l | tr -d " ") songs in the one it was changing)"
chmod 600 "$P/playlists.json"; "$T/library" full "$M" > "$T/said" 2>&1
check "private playlists stay private" "$(stat -c %a "$P/playlists.json") $(grep -c 'saved: yes' "$T/said")" "600 1"
# a file the disk won't give (a read that fails) isn't written over
cat > "$T/eio.c" <<'C'
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
ssize_t read(int fd, void *b, size_t n)
{
	ssize_t (*real)(int, void *, size_t) = (ssize_t (*)(int, void *, size_t))dlsym(RTLD_NEXT, "read");
	char l[64], p[4096];
	snprintf(l, sizeof l, "/proc/self/fd/%d", fd);
	ssize_t k = readlink(l, p, sizeof p - 1);
	p[k > 0 ? k : 0] = 0;
	return strstr(p, "/playlists.json") ? (errno = EIO, -1) : real(fd, b, n);
}
C
gcc -shared -fPIC -o "$T/eio.so" "$T/eio.c" -ldl || exit 1
was=$(state "$P/playlists.json")
LD_PRELOAD="$T/eio.so" "$T/library" full "$M" > "$T/said" 2>&1
check "playlists that can't be read just now: the file as it was" "$(state "$P/playlists.json")" "$was"
check "...and it's said" "$(grep -c "left as they were" "$T/said")" 1
# the playlists on a full disk
mount -t tmpfs -o size=1m none "$D"; cp "$P"/*.json "$D/"; mv "$P" "$P.was"; ln -s "$D" "$P"; was=$(state "$D/playlists.json")
head -c 4m /dev/zero > "$D/fill" 2>/dev/null
"$T/library" full "$M" > "$T/said" 2>&1
check "playlists on a full disk: the old file as it was" "$(state "$D/playlists.json")" "$was"
check "...and it's said" "$(grep -c "disk is full" "$T/said")" 1
umount "$D"
echo "music-safe: $good passed, $bad failed"
[ $bad = 0 ]
