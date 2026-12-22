#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Hearts and albums in Photos stay with their photos: when the disk Pictures is on is away for one start, when a folder can't
# be read, and when photos and their folders are renamed or moved in Files. No screen needed.
#   scripts/tests/photos-scan.sh            (built with AddressSanitizer and UBSan)
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$HERE/../../apps/photos"
T="$(mktemp -d "${TMPDIR:-/var/tmp}/photos-scan.XXXXXX")" || exit 1
trap 'chmod -R u+rwX "${T:?}"; rm -rf "${T:?}"' EXIT
PKGS="gtk+-3.0 sqlite3 libjpeg"
gcc -std=gnu11 -g -O1 -Wall -Wextra -fsanitize=address,undefined -I"$SRC" -o "$T/t" "$HERE/photos-scan.c" \
	"$SRC/db.c" "$SRC/scan.c" "$SRC/exif.c" $(pkg-config --cflags --libs $PKGS) -lm || exit 1
export HOME="$T/home" XDG_DATA_HOME="$T/home/.local/share" XDG_CONFIG_HOME="$T/home/.config" DBUS_SESSION_BUS_ADDRESS=disabled:
export ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1
P="$T/disk/Pictures"; mkdir -p "$HOME" "$P/2019" "$P/2020"; export G4_PHOTOS_ROOT="$P"
bad=0
check() { if [ "$2" = "$3" ]; then echo "PASS  $1"; else echo "FAIL  $1"; echo "      it is:     $2"; echo "      should be: $3"; bad=1; fi; }
picture() { "$T/t" make "$P/$1" "$2" && touch -d "2019-07-0$2 12:00:00" "$P/$1"; }
picture 2019/a.jpg 1; picture 2019/b.jpg 2; picture 2020/c.jpg 3; picture 2020/d.jpg 4
all="2019/a.jpg*+ 2019/b.jpg*+ 2020/c.jpg*+ 2020/d.jpg, 0 deleted"

"$T/t" scan > /dev/null
check "four photos, three with a heart and in an album" "$("$T/t" mark 2019/a.jpg 2019/b.jpg 2020/c.jpg)" "$all"
check "looked through again: the same" "$("$T/t" scan)" "$all"
mv "$T/disk" "$T/away"
check "the disk they're on is away: no photos, none in Recently Deleted" "$("$T/t" scan)" "0 deleted"
mv "$T/away" "$T/disk"
check "it's back: every heart and the album too" "$("$T/t" scan)" "$all"
if [ "$(id -u)" != 0 ]; then
	chmod 000 "$P/2019"
	check "a folder can't be read: the others stay" "$("$T/t" scan)" "2020/c.jpg*+ 2020/d.jpg, 0 deleted"
	chmod 755 "$P/2019"
	check "...and it can again" "$("$T/t" scan)" "$all"
fi
mv "$P/2019" "$P/Summer"
check "a folder renamed in Files" "$("$T/t" scan)" "2020/c.jpg*+ 2020/d.jpg Summer/a.jpg*+ Summer/b.jpg*+, 0 deleted"
mv "$P/Summer/a.jpg" "$P/Summer/Anna.jpg"; mv "$P/Summer/b.jpg" "$P/2020/b.jpg"
check "a photo renamed, another moved" "$("$T/t" scan)" "2020/b.jpg*+ 2020/c.jpg*+ 2020/d.jpg Summer/Anna.jpg*+, 0 deleted"

# two files of the same photo, one with a heart: the names tell them apart, and with other names nothing is guessed
cp -p "$P/2020/d.jpg" "$P/2020/d copy.jpg"; "$T/t" scan > /dev/null; "$T/t" mark "2020/d copy.jpg" > /dev/null
mv "$P/2020" "$P/Winter"
check "two alike in a renamed folder: the heart stays with the right one" "$("$T/t" scan)" \
	"Summer/Anna.jpg*+ Winter/b.jpg*+ Winter/c.jpg*+ Winter/d copy.jpg*+ Winter/d.jpg, 0 deleted"
mv "$P/Winter/d.jpg" "$P/Winter/x.jpg"; mv "$P/Winter/d copy.jpg" "$P/Winter/y.jpg"
check "two alike, both renamed: neither is guessed" "$("$T/t" scan)" "Summer/Anna.jpg*+ Winter/b.jpg*+ Winter/c.jpg*+ Winter/x.jpg Winter/y.jpg, 0 deleted"

# deleted in Files, and another photo gets its name; one deleted in Photos stays in Recently Deleted
rm "$P/Winter/c.jpg"; "$T/t" scan > /dev/null; picture Winter/c.jpg 7
check "another photo with the name of one that's gone: no heart, no album" "$("$T/t" scan)" \
	"Summer/Anna.jpg*+ Winter/b.jpg*+ Winter/c.jpg Winter/x.jpg Winter/y.jpg, 0 deleted"
"$T/t" delete Winter/b.jpg > /dev/null; mv "$P/Winter/b.jpg" "$T/trashed.jpg"
check "deleted in Photos: in Recently Deleted" "$("$T/t" scan)" "Summer/Anna.jpg*+ Winter/c.jpg Winter/x.jpg Winter/y.jpg, 1 deleted"
mv "$T/trashed.jpg" "$P/Winter/b.jpg"
check "put back in Files: its heart and album again" "$("$T/t" scan)" "Summer/Anna.jpg*+ Winter/b.jpg*+ Winter/c.jpg Winter/x.jpg Winter/y.jpg, 0 deleted"
"$T/t" delete Winter/b.jpg > /dev/null; rm "$P/Winter/b.jpg"; picture Winter/b.jpg 8; now=$("$T/t" scan)
check "another photo with the name of one in the Trash: no heart, no album" "${now%%,*}" "Summer/Anna.jpg*+ Winter/b.jpg Winter/c.jpg Winter/x.jpg Winter/y.jpg"
[ $bad = 0 ] && echo "photos-scan: all passed"
exit $bad
