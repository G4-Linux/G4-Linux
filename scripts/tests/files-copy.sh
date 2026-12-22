#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Files' copies and moves, where files could be lost: a folder with something in it that
# can't be read, or whose list of names can't be read to its end (an old disk), a disk that
# fills up, a file too big or a name not allowed on a FAT stick,
# moving to another disk, merging folders, and Undo and Redo of each. Nothing may be lost,
# no part of a file may be left looking like the whole, and what went wrong is said.
#
#   bin/forge run bash scripts/tests/files-copy.sh        (in the forge VM)
#
# Needs Xvfb, dbus-run-session and sudo (for the small disks it mounts; skipped without).
# FILES_SRC: another copy of apps/files to test. CFLAGS_EXTRA: e.g. -fsanitize=address.
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
FILES_SRC="${FILES_SRC:-$ROOT/apps/files}"
T="${G4T:-$HOME/g4-files-copy}"         # not /tmp: GIO keeps no Trash there
. "$ROOT/scripts/tests/own-procs.sh"
if [ -z "${INNER:-}" ]; then
	umounts() { sudo -n umount "$T/w/from/Big/in" 2>/dev/null; for v in small old fat; do sudo -n umount "$T/$v" 2>/dev/null; done; }
	# A disk with a bad place in the middle of a folder's list of 300 names: reading it there gives an error.
	old_disk() {
		mkdir -p "$T/old" "$T/build/old/Letters"
		for i in $(seq 300); do echo "$i" > "$T/build/old/Letters/letter $i"; done
		truncate -s 8M "$T/old.img" && mkfs.ext4 -q -F -b 1024 -m 0 -O dir_index,metadata_csum -E root_owner -d "$T/build/old" "$T/old.img" 2>/dev/null || return
		e2fsck -fyD "$T/old.img" > /dev/null 2>&1      # (which gives the folder an index)
		local at; at=$(debugfs -R "blocks /Letters" "$T/old.img" 2>/dev/null | awk '{ print $(NF - 1) }')
		[ "${at:-0}" -gt 0 ] && dd if=/dev/urandom of="$T/old.img" bs=1024 seek="$at" count=1 conv=notrunc 2>/dev/null &&
			sudo -n mount -o loop "$T/old.img" "$T/old" 2>/dev/null
	}
	umounts
	chmod -R u+rwX "$T" 2>/dev/null
	rm -rf "$T"
	mkdir -p "$T/build" "$T/home/.local/share/Trash/files" "$T/home/.local/share/Trash/info" "$T/small" "$T/fat"
	cp -r "$FILES_SRC"/. "$T/build/files"
	make -s -B -j3 -C "$T/build/files" CFLAGS="-O1 -g -Wall -Wextra ${CFLAGS_EXTRA:--Werror}" LDFLAGS="${CFLAGS_EXTRA:-}" >/dev/null ||
		{ echo "FAIL: Files doesn't build"; exit 1; }
	DISKS=0
	truncate -s 12M "$T/small.img" && mkfs.ext4 -q -F -m 0 "$T/small.img" 2>/dev/null &&
		sudo -n mount -o loop "$T/small.img" "$T/small" 2>/dev/null &&
		sudo -n chown "$(id -u):$(id -g)" "$T/small" && rm -rf "$T/small/lost+found" &&
		truncate -s 6G "$T/fat.img" && mkfs.vfat -F 32 "$T/fat.img" >/dev/null 2>&1 &&
		sudo -n mount -o "loop,uid=$(id -u),gid=$(id -g),utf8" "$T/fat.img" "$T/fat" 2>/dev/null && old_disk && DISKS=1
	exec 3< <(exec setsid Xvfb -displayfd 1 -screen 0 1024x768x24 -nolisten tcp 2>/dev/null)
	XPID=$!
	read -r N <&3
	INNER=1 DISKS=$DISKS G4T="$T" LANG=C.UTF-8 HOME="$T/home" DISPLAY=":$N" G4_FILES_NO_UNIQUE=1 NO_AT_BRIDGE=1 \
		dbus-run-session -- bash "$0" 2>&1 | grep -v -e dbus-daemon -e inotify -e portal -e pw.conf -e fusermount -e "fuse:" -e "^$"
	r=${PIPESTATUS[0]}
	group_stop "$XPID"
	umounts
	exit "$r"
fi

F="$T/build/files/g4-files"
pass=0 fail=0
ok() { echo "PASS $1"; pass=$((pass + 1)); }
bad() { echo "FAIL $1: ${2:-}"; sed 's/^/     | /' "$T/op.log" | head -12; fail=$((fail + 1)); }
check() { local what="$1"; shift; if "$@"; then ok "$what"; else bad "$what" "$*"; fi; }
op() { timeout 120 "$F" --op "$@" > "$T/op.log" 2>&1; }
said() { grep -qF -- "$1" "$T/op.log"; }
trash_n() { ls -A "$T/home/.local/share/Trash/files" | wc -l; }
fresh() { chmod -R u+rwX "$T/w" 2>/dev/null; rm -rf "$T/w"; mkdir -p "$T/w/from" "$T/w/to"; cd "$T/w" || exit 1
	rm -rf "$T/home/.local/share/Trash/files" "$T/home/.local/share/Trash/info"
	mkdir -p "$T/home/.local/share/Trash/files" "$T/home/.local/share/Trash/info"; }
same() { diff -r "$1" "$2" > /dev/null 2>&1; }

# --- A folder with items that can't be copied: the rest is, and each is named
fresh
mkdir -p from/F/sub
for i in 1 2 3 4 5; do echo $i > from/F/a$i; echo $i > from/F/sub/b$i; done
echo secret > from/F/a3; chmod 000 from/F/a3; mkfifo from/F/pipe
op copy to from/F
check "a folder with an unreadable file: everything else is copied" [ "$(find to/F -type f | wc -l)" = 9 ]
check "... and what wasn't is named" eval 'said "a3" && said "pipe"'
check "... with nothing left in its place" [ ! -e to/F/a3 ]

# --- A stick pulled out in the middle: its folder goes with it. It isn't what was being copied that's gone, and that isn't said
fresh
mkdir from/Many stick; for i in $(seq 4000); do echo "$i" > "from/Many/$i"; done
{ while [ -z "$(ls -A stick)" ]; do sleep .01; done; mv stick pulled; } &
op copy stick from/Many; wait $!
check "a stick pulled out in the middle of a copy: it's the stick that isn't there any more" eval 'said "the place it was going to isn’t" && ! said "it isn’t there"'
check "... and all that was being copied still is" [ "$(ls from/Many | wc -l)" = 4000 ]

# --- Put into itself
op copy from/F from/F
check "a folder isn't copied into itself" eval 'said "into itself" && [ ! -e from/F/F ]'

# --- Replacing the folder an item is in: it would go to the Trash, the item with it
for o in copy move; do
	fresh
	mkdir -p to/x/x; echo in > to/x/x/f; echo out > to/x/g; cp -a to ref
	G4_FILES_TEST_ANSWER=replace op $o to to/x/x
	check "$o an item over the folder it is in, Replace: refused, saying why" eval 'said "because it is inside it" && same to ref && [ "$(trash_n)" = 0 ]'
	G4_FILES_TEST_ANSWER=merge op $o to to/x/x
	check "... Merge: the same" eval 'said "because it is inside it" && same to ref'
	G4_FILES_TEST_ANSWER=keep op $o to to/x/x
	check "... Keep Both: works" eval '[ "$(cat "to/x 2/f")" = in ] && [ "$(cat to/x/g)" = out ]'
done
fresh   # the same, by another path to it
mkdir -p to/x/x; echo in > to/x/x/f; ln -s to/x lnk; cp -a to ref
G4_FILES_TEST_ANSWER=replace op move to lnk/x
check "... reached through a link: refused too" eval 'said "because it is inside it" && same to ref'

# --- Merge: what's only there stays, what's only here comes, clashes are asked about
fresh
mkdir -p from/M/s to/M/s
echo new > from/M/both; echo old > to/M/both; echo here > from/M/s/here; echo there > to/M/s/there; echo top > to/M/top
G4_FILES_TEST_ANSWER=merge,keep op copy to from/M
check "merge, keep both: nothing replaced" eval '[ "$(cat to/M/both)" = old ] && [ "$(cat "to/M/both 2")" = new ] && [ -f to/M/s/here ] && [ -f to/M/s/there ] && [ -f to/M/top ]'
rm "to/M/both 2" to/M/s/here
G4_FILES_TEST_ANSWER=merge,replace op move to from/M
check "merge by moving: folders joined, the replaced file in the Trash, nothing left behind" \
	eval '[ "$(cat to/M/both)" = new ] && [ -f to/M/s/here ] && [ -f to/M/s/there ] && [ ! -e from/M ] && [ "$(trash_n)" = 1 ]'
fresh
mkdir -p from/M to/M; echo 1 > from/M/x; echo 2 > to/M/x; echo 3 > from/M/y
G4_FILES_TEST_ANSWER=merge,skip op move to from/M
check "merge by moving, skipping a clash: the skipped file stays where it was" \
	eval '[ "$(cat to/M/x)" = 2 ] && [ "$(cat from/M/x)" = 1 ] && [ -f to/M/y ] && [ ! -e from/M/y ]'

# --- Undo and Redo
und() { G4_FILES_TEST_THEN="$1" op "${@:2}"; }
fresh
mkdir -p from/M/s to/M; echo 1 > from/M/x; echo 2 > to/M/x; echo 3 > from/M/s/y; cp -a from ref; cp -a to ref2
G4_FILES_TEST_ANSWER=merge,replace und undo move to from/M
check "undo a merge by moving: both folders as they were" eval 'same from ref && same to ref2'
fresh
echo one > from/one; mkdir -p from/D/in; echo x > from/D/in/x
und undo copy to from/one from/D
check "undo a copy: the copies go to the Trash, the originals stay" eval '[ -z "$(ls -A to)" ] && [ "$(trash_n)" = 2 ] && [ -f from/one ]'
und undo,redo copy to from/one from/D
check "undo, redo a copy: the copies are back" eval 'same from to'
fresh
echo one > from/one; mkdir -p from/D/in; echo x > from/D/in/x
und undo move to from/one from/D
check "undo a move: everything is back where it was" eval '[ -f from/one ] && [ -f from/D/in/x ] && [ -z "$(ls -A to)" ]'
und undo,redo move to from/one from/D
check "undo, redo a move" eval '[ -f to/one ] && [ -f to/D/in/x ] && [ -z "$(ls -A from)" ]'
fresh
echo new > from/f; echo old > to/f
G4_FILES_TEST_ANSWER=replace und undo copy to from/f
check "undo a copy that replaced a file: the old one is back" eval '[ "$(cat to/f)" = old ] && [ "$(cat from/f)" = new ]'
G4_FILES_TEST_ANSWER=replace und undo move to from/f
check "undo a move that replaced a file: both are back" eval '[ "$(cat to/f)" = old ] && [ "$(cat from/f)" = new ]'
fresh
echo t > from/t; echo r > from/t.jpg
und undo trash from/t from/t.jpg
check "undo Move to Trash: put back" eval '[ -f from/t ] && [ -f from/t.jpg ] && [ "$(trash_n)" = 0 ]'
und undo,redo trash from/t
check "redo Move to Trash" eval '[ ! -e from/t ] && [ "$(trash_n)" = 1 ]'
# An earlier item of the same name in the Trash is never brought back in its place.
echo second > from/t
und undo trash from/t
check "undo Move to Trash takes the right one of two of a name" [ "$(cat from/t)" = second ]
und undo rename from/t renamed
check "undo a rename" eval '[ "$(cat from/t)" = second ] && [ ! -e from/renamed ]'
und undo duplicate from/t
check "undo Duplicate" eval '[ ! -e "from/t copy" ] && [ -f from/t ]'
# Undo never writes over something that has come since.
G4_FILES_TEST_BETWEEN="echo later > $T/w/from/t" und undo move to from/t
check "undo a move doesn't write over a new file of that name" eval '[ "$(cat from/t)" = later ] && [ "$(cat to/t)" = second ] && said "another item"'
# AppleDouble companions follow.
fresh
echo a > from/a; printf '\0\5\26\7' > from/._a
und undo move to from/a
check "undo a move brings the companion back" eval '[ -f from/._a ] && [ ! -e to/._a ]'
und undo trash from/a
check "undo Move to Trash brings the companion back" eval '[ -f from/._a ] && [ "$(trash_n)" = 0 ]'

if [ "$DISKS" = 1 ]; then
	# --- A disk too small: said before anything is copied
	fresh
	mkdir from/Big; for i in 1 2 3 4 5; do head -c 4M /dev/urandom > from/Big/$i; done
	op copy "$T/small" from/Big
	check "not enough room: said, and nothing copied" eval 'said "enough room" && [ -z "$(ls -A "$T/small")" ]'
	# --- A disk that fills up half way (sizes that were too small when they were counted)
	G4_FILES_TEST_NO_ROOM_CHECK=1 op copy "$T/small" from/Big
	check "a disk that fills up: no part of a file or folder left looking whole" eval 'said "full" && [ -z "$(ls -A "$T/small" | grep -v ^.Trash)" ]'
	G4_FILES_TEST_NO_ROOM_CHECK=1 op move "$T/small" from/Big
	check "... and moving there leaves the original whole" [ "$(find from/Big -type f | wc -l)" = 5 ]
	# --- Stop part way
	G4_FILES_TEST_STOP_AT=6000000 op copy to from/Big
	check "Stop: the folder being copied is taken away again" [ ! -e to/Big ]
	# --- Replace, and the new one can't be put there: the old one is where it was
	echo old > "$T/small/1"; mkdir to/Big; echo old > to/Big/old; echo old > to/f; echo no > from/f; chmod 000 from/f
	head -c 11M /dev/urandom > from/1
	G4_FILES_TEST_NO_ROOM_CHECK=1 G4_FILES_TEST_ANSWER=replace op copy "$T/small" from/1 from/Big/2
	check "Replace on a disk that fills up: the old file is still there" eval 'said "full" && [ "$(cat "$T/small/1")" = old ]'
	G4_FILES_TEST_STOP_AT=6000000 G4_FILES_TEST_ANSWER=replace op copy to from/Big
	check "... Stop: the old folder is" eval '[ "$(ls -A to/Big)" = old ] && [ "$(trash_n)" = 0 ]'
	G4_FILES_TEST_ANSWER=replace op copy to from/f
	check "... one that can't be read: the old file is" eval 'said "“f”" && [ "$(cat to/f)" = old ] && [ "$(trash_n)" = 0 ]'
	rm -rf "$T/small/1" "$T/small/2" "$T"/small/.Trash-* from/f from/1 to/f to/Big
	# --- A folder whose list of names can't be read to its end: no part of it passes for the whole
	op copy to "$T/old/Letters"
	check "a folder whose list can't be read to its end: what can be is copied, and that it isn't all is said" \
		eval 'said "Not everything in “Letters” could be read" && n=$(ls to/Letters | wc -l) && [ "$n" -gt 0 ] && [ "$n" -lt 300 ]'
	n=$(find "$T/old/Letters" -type f 2>/dev/null | wc -l); mkdir -p to/two/Letters; echo mine > to/two/Letters/mine
	op move to/two/Letters "$T/old/Letters"
	check "... moved: the original stays, all of it" eval 'said "is still where it was" && [ "$(find "$T/old/Letters" -type f 2>/dev/null | wc -l)" = "$n" ]'
	rm -rf to/two/Letters/Letters
	G4_FILES_TEST_ANSWER=merge op copy to/two "$T/old/Letters"
	check "... merged: said" eval 'said "Not everything in “Letters” could be read" && [ -f to/two/Letters/mine ]'
	rm -rf to/Letters to/two
	# --- To another disk
	rm from/Big/[2345]; mkdir from/Big/sub; echo s > from/Big/sub/s; ln -s s from/Big/sub/link; cp -a from/Big "$T/ref"
	op move "$T/small" from/Big
	check "a move to another disk moves: whole there, gone here" eval 'same "$T/ref" "$T/small/Big" && [ ! -e from/Big ] && [ -L "$T/small/Big/sub/link" ]'
	und undo move to "$T/small/Big"
	check "undo a move from another disk" eval 'same "$T/ref" "$T/small/Big" && [ ! -e to/Big ]'
	rm -rf "$T/small/Big"
	cp -a "$T/ref" from/Big; echo no > from/Big/locked; chmod 000 from/Big/locked
	op move "$T/small" from/Big
	check "a move to another disk that can't take everything leaves the whole original" eval 'said "locked" && [ -f from/Big/sub/s ] && [ -e from/Big/locked ] && [ "$(find from/Big | wc -l)" = "$(($(find "$T/ref" | wc -l) + 1))" ]'
	und undo move "$T/small" from/Big
	check "... and undoing it still leaves the whole original" [ "$(find from/Big | wc -l)" = "$(($(find "$T/ref" | wc -l) + 1))" ]
	chmod 600 from/Big/locked 2>/dev/null; rm -rf "$T/small/Big"
	# --- A disk mounted inside what is moved, put in the Trash or deleted
	for how in disk bind; do
		fresh
		mkdir -p from/Big/in "$T/bound"; echo o > from/Big/o; echo b > "$T/bound/b"; rm -f "$T/fat/keep"
		if [ $how = disk ]; then sudo -n mount --bind "$T/fat" from/Big/in; echo keep > from/Big/in/keep; k="$T/fat/keep"
		else sudo -n mount --bind "$T/bound" from/Big/in; k="$T/bound/b"; fi
		op move "$T/small" from/Big
		check "a folder with a disk in it ($how), moved to another disk: refused, nothing touched" \
			eval 'said "is connected inside it" && [ -f "$k" ] && [ -f from/Big/o ] && [ ! -e "$T/small/Big" ]'
		op move "$T/small" from/Big/in
		check "... the disk itself: refused" eval 'said "is a disk" && [ -f "$k" ]'
		op trash from/Big
		check "... to the Trash: refused" eval 'said "is connected there" && [ -f from/Big/o ] && [ -f "$k" ]'
		op delete from/Big
		check "... Delete Immediately: the disk is left alone" [ -f "$k" ]
		sudo -n umount "$T/w/from/Big/in"
	done
	# --- Changed while it was moved: the original stays
	fresh
	mkdir from/Big; echo aaaa > from/Big/a; echo bbbb > from/Big/b
	G4_FILES_TEST_MEANWHILE="touch -r '$T/w/from/Big/a' '$T/w/ref'; printf 'AAAA\\n' > '$T/w/from/Big/a'; touch -r '$T/w/ref' '$T/w/from/Big/a'" op move "$T/small" from/Big
	check "a file changed meanwhile, its size and date the same: the original stays, all of it" \
		eval 'said "changed meanwhile" && [ "$(cat from/Big/a)" = AAAA ] && [ -f from/Big/b ]'
	rm -rf "$T/small/Big"
	G4_FILES_TEST_MEANWHILE="echo new > '$T/w/from/Big/new'" op move "$T/small" from/Big
	check "a file added meanwhile: the original stays, all of it" eval '[ -f from/Big/new ] && [ -f from/Big/a ] && [ -f from/Big/b ]'
	rm -rf "$T/small/Big"
	mkdir from/Big/ro; echo r > from/Big/ro/r; chmod 555 from/Big/ro; ln from/Big/a from/Big/hard
	op move "$T/small" from/Big
	check "a folder in it that can't be emptied: the original stays, all of it" eval '[ -f from/Big/ro/r ] && [ -f from/Big/a ] && [ -f from/Big/hard ]'
	chmod -R u+w "$T/small/Big" from/Big; rm -rf "$T/small/Big" from/Big/ro
	op move "$T/small" from/Big
	check "two links to one file: moved" eval '[ ! -e from/Big ] && [ "$(cat "$T/small/Big/hard")" = AAAA ]'
	rm -rf "$T/small/Big"
	mkdir from/Read; echo r > from/Read/r; chmod 555 from/Read
	op copy "$T/small" from/Read
	check "a read-only folder is copied, and is read-only there" eval '[ -f "$T/small/Read/r" ] && [ "$(stat -c %a "$T/small/Read")" = 555 ]'
	chmod -R u+w "$T/small/Read"; rm -rf "$T/small/Read"
	# --- Killed at each stage: every file whole in one place or the other, no half with its name
	fresh
	mkdir -p ref/Big/sub; for i in 1 2; do head -c 4M /dev/urandom > ref/Big/$i; done; echo s > ref/Big/sub/s; echo a > ref/Big/a; printf '\0\5\26\7' > ref/._Big
	for at in part copied placed flushed removing; do
		rm -rf from/Big from/._Big "$T/small/Big" "$T/small/._Big"; cp -a ref/Big ref/._Big from/
		G4_FILES_TEST_KILL=$at G4_FILES_TEST_STOP_AT=$([ $at = part ] && echo 6000000 || echo 0) op move "$T/small" from/Big; r=$?
		lost="" half=""
		for f in Big/1 Big/2 Big/sub/s Big/a ._Big; do
			cmp -s ref/$f from/$f || cmp -s ref/$f "$T/small/$f" || lost="$lost $f"
			[ ! -e "$T/small/$f" ] || cmp -s ref/$f "$T/small/$f" || half="$half $f"
		done
		[ ! -e "$T/small/Big" ] || same ref/Big "$T/small/Big" || half="$half Big"
		check "killed ($at): nothing lost, nothing half there" [ "$r:$lost:$half" = "137::" ]
	done
	rm -rf from/Big from/._Big "$T/small/Big" "$T/small/._Big"; cp -a ref/Big ref/._Big from/
	G4_FILES_TEST_KILL=part G4_FILES_TEST_STOP_AT=6000000 op move "$T/small" from/Big
	left=$(ls -A "$T/small" | grep -c '^.g4-copying-')
	op move "$T/small" from/Big
	check "... the next copy there clears what the crash left, and works" \
		eval '[ "$left" = 1 ] && [ "$(ls -A "$T/small" | grep -c "^.g4-copying-")" = 0 ] && same ref/Big "$T/small/Big" && [ ! -e from/Big ] && [ -f "$T/small/._Big" ]'
	rm -rf "$T/small/Big" "$T/small/._Big"
	# --- Many small files merged onto another disk: flushed together, not one by one
	fresh
	mkdir -p from/Many/sub "$T/small/Many/sub"; for i in $(seq 1200); do echo $i > from/Many/$i; done; echo s > from/Many/sub/s; echo k > "$T/small/Many/kept"; cp -a from/Many ref
	cp -a "$T/small/Many" ref2
	G4_FILES_TEST_FLUSHES=1 G4_FILES_TEST_ANSWER=merge,keep op move "$T/small" from/Many
	check "1200 files merged onto another disk: all there, gone here, in 2 flushes" \
		eval '[ ! -e from/Many ] && [ "$(find "$T/small/Many" -type f | wc -l)" = 1202 ] && [ "$(cat "$T/small/Many/777")" = 777 ] && [ "$(grep -c "^flushed" "$T/op.log")" = 2 ]'
	cp -a ref from/Many; rm -rf "$T/small/Many"; cp -a ref2 "$T/small/Many"
	G4_FILES_TEST_ANSWER=merge,keep und undo move "$T/small" from/Many
	check "... undone: both as they were" eval 'same ref from/Many && same ref2 "$T/small/Many"'
	# --- Undo a move from another disk that replaced a file: the old one is back
	echo new > "$T/small/r"; echo old > to/r
	G4_FILES_TEST_ANSWER=replace und undo move to "$T/small/r"
	check "undo a move from another disk that replaced a file: both are back" eval '[ "$(cat to/r)" = old ] && [ "$(cat "$T/small/r")" = new ]'
	rm -rf "$T/small/Many" "$T/small/r"
	# --- FAT
	fresh
	truncate -s 4500M from/film.iso; echo q > 'from/what?.txt'; echo fine > from/fine.txt
	op copy "$T/fat" from/film.iso 'from/what?.txt' from/fine.txt
	check "FAT: a file over 4 GB is refused, saying why" eval 'said "4 GB" && [ ! -e "$T/fat/film.iso" ]'
	check "FAT: a name it can't have is explained" eval 'said "can’t have" && [ -f "$T/fat/fine.txt" ]'
	und undo trash "$T/fat/fine.txt"
	check "FAT: undo Move to Trash" [ -f "$T/fat/fine.txt" ]
else
	echo "SKIP other disks (no sudo to mount them)"; skipped=1
fi

# --- Delete Immediately
fresh
mkdir -p from/D/s; echo x > from/D/s/x; echo keep > to/keep; ln -s "$T/w/to" from/D/link; chmod 500 from/D/s
op delete from/D
check "delete immediately: gone, not in the Trash, links not followed" eval '[ ! -e from/D ] && [ "$(trash_n)" = 0 ] && [ -f to/keep ]'

echo "$pass passed, $fail failed${skipped:+, OTHER DISKS SKIPPED}"
[ "$fail" = 0 ] || exit 1
# (77: nothing failed, but not all of it was tested)
[ -z "${skipped:-}" ] || exit 77
