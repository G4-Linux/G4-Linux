#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Photos says what it leaves on a camera's card: videos, RAW photos, pictures it can't read. Somebody empties the card after it.
#   scripts/tests/photos-card.sh            (built with AddressSanitizer and UBSan)
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$HERE/../../apps/photos"
T="$(mktemp -d "${TMPDIR:-/var/tmp}/photos-card.XXXXXX")" || exit 1; X=
trap '[ -z "$X" ] || kill "$X" 2> /dev/null; rm -rf "${T:?}"' EXIT
PKGS="gtk+-3.0 sqlite3 libjpeg"
gcc -std=gnu11 -g -O1 -Wall -Wextra -fsanitize=address,undefined -I"$SRC" -o "$T/t" "$HERE/photos-card.c" \
	"$SRC/db.c" "$SRC/scan.c" "$SRC/exif.c" $(pkg-config --cflags --libs $PKGS) -lm || exit 1
export HOME="$T/home" XDG_DATA_HOME="$T/home/.local/share" XDG_CONFIG_HOME="$T/home/.config" DBUS_SESSION_BUS_ADDRESS=disabled:
export XDG_RUNTIME_DIR="$T/run" G4_PHOTOS_ROOT="$T/home/Pictures" LC_ALL=C.UTF-8 NO_AT_BRIDGE=1 GDK_BACKEND=x11
export ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1
mkdir -p "$HOME/Pictures" "$XDG_RUNTIME_DIR"; chmod 700 "$XDG_RUNTIME_DIR"
Xvfb -displayfd 3 -screen 0 800x600x24 -nolisten tcp 3> "$T/display" 2> /dev/null & X=$!
for _ in $(seq 100); do [ -s "$T/display" ] && break; sleep .1; done
DISPLAY=:$(cat "$T/display"); export DISPLAY
bad=0
# says NAME WHAT PATTERN: what the test program says, as it should be
says() { case $2 in $3) echo "PASS  $1" ;; *) echo "FAIL  $1"; echo "      it says: $2"; bad=1 ;; esac; }
do_() { timeout 60 "$T/t" "$1" "$T/$2" 2> "$T/err" || { echo "nothing (exit $?)"; tail -5 "$T/err" >&2; }; }
file() { mkdir -p "$T/$(dirname "$1")"; head -c 3000 /dev/zero > "$T/$1"; }
picture() { mkdir -p "$T/$(dirname "$1")"; "$T/t" make "$T/$1" "$2"; }

picture one/DCIM/100PHOTO/IMG_1.JPG 1; picture one/DCIM/100PHOTO/IMG_2.JPG 2
says "a card of photos: two of them new" "$(do_ look one)" "2 Items, 2 New | "
says "imported: everything on it is in the library" "$(do_ import one)" "2 Items, 0 New | Everything here is in your library already. | in the library: 2 | "

picture two/DCIM/100PHOTO/IMG_3.JPG 3; file two/DCIM/100PHOTO/MVI_4.MOV; file two/DCIM/100PHOTO/MVI_4.THM; file two/DCIM/100PHOTO/IMG_3.CR2
file two/DCIM/100PHOTO/IMG_5.JPG; file two/DCIM/CANONMSC/M0100.CTG; file two/MISC/AUTPRINT.MRK
says "a video, a RAW photo and a damaged picture are told of" "$(do_ look two)" "1 Item, 1 New | “two” has 3 other files that can’t be imported, such as videos*"
says "...and still after the import, and in passing" "$(do_ import two)" "1 Item, 0 New | “two” has 3 other files*in the library: 3 | “two” has 3 other files*"

picture three/DCIM/100PHOTO/IMG_3.JPG 3; file three/PRIVATE/AVCHD/BDMV/STREAM/00001.MTS; file three/PRIVATE/AVCHD/BDMV/INDEX.BDM
says "a video in a folder beside the photos'" "$(do_ look three)" "1 Item, 0 New | “three” has 1 other file that can’t be imported*"

file four/DCIM/100PHOTO/MVI_6.AVI
says "a card with a video only" "$(do_ look four)" "No photos here | “four” has 1 other file that can’t be imported*"

picture five/a.jpg 1; file five/words.txt
says "a folder that isn't a card" "$(do_ look five)" "1 Item, 0 New | “five” has 1 other file that can’t be imported*"
picture six/DCIM/100PHOTO/IMG_7.JPG 7; touch -d "2019-07-07 12:00:00" "$T/six/DCIM/100PHOTO/IMG_7.JPG"
mkdir -p "$HOME/Pictures/Photos/2019/07"; echo half > "$HOME/Pictures/Photos/2019/07/IMG_7.JPG.part"
says "a photo that the power went out on, when it was imported before" "$(do_ import six)" "1 Item, 0 New | Everything here is in your library already.*"
[ $bad = 0 ] && echo "photos-card: all passed" || echo "photos-card: FAILED"
exit $bad
