#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The preview of a progressive JPEG from its first scans (apps/files/g4preview.h, the same file in Photos) against the one made of the whole file:
# every subsampling, scans in several orders, grey and CMYK, restart markers, turned photos, tiny and long ones, files cut off after each scan and in
# the middle of one, and damaged ones. Built with AddressSanitizer and UBSan. No screen needed.
#   scripts/tests/preview-progressive.sh [PHOTO...]        (KEEP=DIR: the JPEGs stay there; DAMAGED=300: so many damaged copies of each kind)
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"; ROOT="$HERE/../.."; A="$ROOT/branding/art/wallpapers/g4"; [ $# -gt 0 ] || set -- "$A/AltiVec.jpg" "$A/large/tasman.jpg" "$ROOT/site/tasman/img/allwindows-light-2x.jpg"
T="$(mktemp -d "${TMPDIR:-/var/tmp}/preview-progressive.XXXXXX")" || exit 1; trap 'rm -rf "${T:?}"' EXIT
D="${KEEP:-$T/files}"; mkdir -p "$D" "$T/cuts"; bad=0; pass() { echo "PASS  $1"; }; fail() { echo "FAIL  $1"; bad=1; }
cmp -s "$ROOT/apps/files/g4preview.h" "$ROOT/apps/photos/g4preview.h" && pass "Files and Photos have the same g4preview.h" || fail "Files' and Photos' g4preview.h differ"
sed -n '/^static GdkPixbuf \*progressive(/,/^}/p' "$ROOT/apps/files/thumbs.c" > "$T/files-progressive.h"; [ -s "$T/files-progressive.h" ] || { fail "Files has no progressive()"; exit 1; }
sed -n '/^struct jerr {/,/^\/\* A picture for cairo/p' "$ROOT/apps/photos/thumbs.c" | sed '$d' > "$T/photos-load.h"; grep -q picture_load "$T/photos-load.h" || { fail "Photos has no picture_load()"; exit 1; }
grep -q "jfile_src(&ci, f);" "$T/photos-load.h" || { fail "Photos doesn't read with jfile_src()"; exit 1; }; sed 's/jfile_src(&ci, f);/jpeg_stdio_src(\&ci, f);/' "$T/photos-load.h" > "$T/photos-load-before.h"
gcc -std=gnu11 -g -O1 -Wall -Wextra -Wno-misleading-indentation -fsanitize=address,undefined -I"$T" -I"$ROOT/apps/files" -o "$T/t" "$HERE/preview-progressive.c" $(pkg-config --cflags --libs gdk-pixbuf-2.0 gio-2.0 libjpeg) -lm || exit 1
export ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1
"$T/t" make "$D" "$@" > "$T/list" || { fail "the JPEGs couldn't be made"; exit 1; }
while read -r f; do for s in 256 128; do timeout 120 "$T/t" compare "$f" $s || echo "WRONG $? $f"; done; done < "$T/list" > "$T/out" 2>&1; cat "$T/out"
grep -qE "WRONG|EARLY|runtime error|Sanitizer" "$T/out" && fail "a preview of the wrong size or turn, or an error" || pass "every preview has the size and the turn it had, and no error"
# (the last bit that isn't waited for is worth more in a strongly compressed file: quality 60 has its own limit)
most() { sed -nE 's/.*early.* by ([0-9]+) at most.*/\1/p' | sort -n | tail -1; }
m=$(grep -v -- "-restart-60" "$T/out" | most); [ "${m:-999}" -le 8 ] && pass "quality 88: $m of 255 is the largest difference" || fail "quality 88: a difference of $m of 255"
m=$(grep -- "-restart-60" "$T/out" | most); [ "${m:-999}" -le 20 ] && pass "quality 60: $m of 255 is the largest difference" || fail "quality 60: a difference of $m of 255"
# (which kind may come early: a colour file with whole or nearly whole first values, at least 8 times as large as the preview)
for k in ordinary cmyk several-baseline many tiny one just-not; do n=$(grep -c "^[0-9]*-$k.jpg  *256  as before" "$T/out"); [ "$n" = $# ] && pass "$k: as before" || fail "$k: $n of $# as before"; done
for k in 444 422 420 440 411 grey restart-60 apart whole-dc three-bits late-colour odd just-fits wide tall; do n=$(grep -c "^[0-9]*-$k.jpg  *256  early" "$T/out"); [ "$n" = $# ] && pass "$k: early" || fail "$k: $n of $# early"; done
r="$("$T/t" reads "$D/0-late-colour.jpg")"; case "$r" in "read 1.0"*|"read 1.1"*) pass "complete only with the last scan: $r";; *) fail "complete only with the last scan: $r";; esac
echo "      more than 300 scans, the colours last: $("$T/t" reads "$D/0-many.jpg")"
while read -r f; do case "$f" in */0-turned-*) t=${f#*turned-}; t=${t%%[lb]e.jpg};; *) t=1;; esac; for s in 256 128; do timeout 120 "$T/t" photos "$f" "$t" $s || echo "WRONG $? $f"; done; done < "$T/list" > "$T/photos" 2>&1
m=$(grep -v -- "-restart-60" "$T/photos" | most); if grep -qE "WRONG|EARLY|OTHER|rror|Sanitizer" "$T/photos"; then fail "Photos: $(grep -E "WRONG|EARLY|rror" "$T/photos" | head -3)"; elif [ "${m:-999}" -le 8 ]; then pass "Photos: $(wc -l < "$T/photos") previews of the size and turn they had, $m of 255 is the largest difference"; else fail "Photos: a difference of $m of 255"; fi
# (an ordinary photo has to be the same to the last bit, whole or cut off: only how it's read has changed)
for f in "$D"/?-ordinary.jpg "$D/0-several-baseline.jpg" "$D/0-tiny.jpg"; do n=$(stat -c %s "$f"); for k in 0 1 300 700 4096 65535 65536 65537 131072 $((n / 2)) $((n - 2)); do [ $k -lt "$n" ] || continue; c="$T/cuts/ordinary-$k.jpg"; head -c $((n - k)) "$f" > "$c"; for s in 256 128 1024; do timeout 120 "$T/t" photos "$c" 1 $s || echo "WRONG $?"; done; done; done > "$T/same" 2>&1
if [ -s "$T/same" ] && ! grep -vqE " by 0 at most|as before, no picture" "$T/same"; then pass "Photos: ordinary ones the same to the last bit ($(wc -l < "$T/same") previews, $(grep -c "no picture" "$T/same") of them none either way)"; else fail "Photos, ordinary: $(grep -vE " by 0 at most|as before, no picture" "$T/same" | head -3)"; fi
f="$D/0-420.jpg"; "$T/t" cuts "$f" "$T/cuts" > "$T/cutlist"; while read -r c; do timeout 120 "$T/t" compare "$c" 256 || echo "WRONG $? $c"; done < "$T/cutlist" > "$T/cutout" 2>&1; cat "$T/cutout"; [ "$(grep -c "as before" "$T/cutout")" != "$(wc -l < "$T/cutlist")" ] && fail "cut off files" || pass "$(wc -l < "$T/cutlist") files cut off"
for k in 420 apart grey turned-6le turned-6be; do timeout 900 "$T/t" damage "$D/0-$k.jpg" "${DAMAGED:-100}" 7 > "$T/d" 2>&1 && pass "$k: $(tail -1 "$T/d")" || { tail -5 "$T/d"; fail "$k, damaged"; }; done
exit $bad
