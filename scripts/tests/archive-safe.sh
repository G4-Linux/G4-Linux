#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Archive Utility says when what it made isn't everything: a full disk (here, a limit on a file's size), items
# left out of an archive, a file that changes while it's compressed, a folder that can't be read to its end.
# Nothing half-made is left, and the original is never touched. Needs gcc, GTK 3, libarchive and python3; no display.
#   scripts/tests/archive-safe.sh     (in the VM; its files go in a new folder in ~/work)
set -u
S=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$HOME/work"; T=$(mktemp -d "$HOME/work/archive-safe.XXXXXX") || exit 1
export ASAN_OPTIONS=detect_leaks=0
gcc -g -O1 -fsanitize=address,undefined -I"$S/apps/archive" -o "$T/job" "$S/scripts/tests/archive-safe.c" "$S"/apps/archive/{jobs,macarc,macdecomp}.c \
	$(pkg-config --cflags --libs gtk+-3.0 libarchive zlib) -lm || exit 1
p=0 f=0; ok() { cat "$T/out" >> "$T/all" 2> /dev/null; if eval "$2"; then echo "PASS  $1"; p=$((p + 1)); else echo "FAIL  $1"; sed 's/^/      /' "$T/out"; f=$((f + 1)); fi; }
cd "$T" || exit 1
mkdir in; head -c 3000000 /dev/urandom > in/big; echo small > in/small
./job compress in > out 2>&1; ok "A folder compressed, nothing to warn of" 'grep -q "^warning=$" out && unzip -tq in.zip > /dev/null'
sum=$(md5sum < in.zip)
mkdir a; cp in.zip a/; ./job expand a/in.zip > out 2>&1; ok "...and expanded the same" 'diff -r in a/in && grep -q "^warning=$" out'
mkdir b; cp in.zip b/
(trap '' XFSZ; ulimit -f 1000; ./job expand b/in.zip) > out 2>&1; ok "No room to expand: said, nothing left, the archive kept" 'grep -q "^error=." out && [ "$(ls -A b)" = in.zip ] && [ "$(md5sum < b/in.zip)" = "$sum" ]'
mkdir c; cp -r in c/in
(trap '' XFSZ; ulimit -f 1000; ./job compress c/in) > out 2>&1; ok "No room to compress: said, no .zip left" 'grep -q "^error=." out && [ "$(ls -A c)" = in ]'
mkdir old; touch old/1 old/2 old/3 "old/bad place" old/4
./job compress old > out 2>&1; ok "A folder that can't be read to its end: said, no .zip that would pass for all of it" 'grep -q "^error=.*old" out && ! [ -e old.zip ]'
python3 - <<'P'
import tarfile, io
t = tarfile.open("mixed.tar", "w")
for n in ("good.txt", "../../outside.txt"):
    i = tarfile.TarInfo(n); i.size = 3; t.addfile(i, io.BytesIO(b"abc"))
i = tarfile.TarInfo("pipe"); i.type = tarfile.FIFOTYPE; t.addfile(i)
P
mkdir d; mv mixed.tar d/; ./job expand d/mixed.tar > out 2>&1; ok "Items left out of an archive are named" 'grep "^warning=" out | grep -q "pipe" && ! [ -e outside.txt ]'
head -c 60000000 /dev/zero > growing; (while :; do echo more >> growing; done) & w=$!
./job compress growing > out 2>&1; kill $w; wait $w 2> /dev/null; ok "A file that grows while it's compressed: said, and the .zip is sound" 'grep "^warning=" out | grep -q "growing" && unzip -tq growing.zip > /dev/null'
head -c 200000000 /dev/zero > shrinking
(for i in $(seq 600); do ls -l /proc/[0-9]*/fd 2> /dev/null | grep -q -- "-> $T/shrinking$" && break; sleep .1; done; truncate -s 1000 shrinking) & w=$!   # (once it's being read)
G4_ARCHIVE_TEST_SLOW=2000 ./job compress shrinking > out 2>&1; wait $w; ok "One that shrinks: said" 'grep "^warning=" out | grep -q "shrinking"'
ok "No sanitizer reports" '! grep -q "runtime error\|AddressSanitizer" all'
echo "$p passed, $f failed   ($T)"; [ $f = 0 ]
