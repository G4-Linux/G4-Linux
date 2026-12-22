#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Files' copies and moves, where something could be lost without a word: details a disk
# can't keep, one item reached two ways, and Undo after something else took the place.
# (files-copy.sh has the rest: full disks, crashes, merging, stopping.)
#
#   bin/forge run bash scripts/tests/files-keep.sh        (in the forge VM)
#
# Needs Xvfb, dbus-run-session and sudo (for the small disks it mounts).
# FILES_SRC: another copy of apps/files to test. CFLAGS_EXTRA: e.g. -fsanitize=address.
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
FILES_SRC="${FILES_SRC:-$ROOT/apps/files}"
. "$ROOT/scripts/tests/own-procs.sh"
if [ -z "${INNER:-}" ]; then
	mkdir -p "$HOME/work"
	T=$(mktemp -d "$HOME/work/files-keep.XXXXXX") || exit 1      # not /tmp: GIO keeps no Trash there
	mkdir -p "$T/home/.local/share/Trash/files" "$T/home/.local/share/Trash/info" "$T/fat" "$T/ext"
	cp -r "$FILES_SRC" "$T/src"
	make -s -B -j2 -C "$T/src" CFLAGS="-O1 -g -Wall -Wextra ${CFLAGS_EXTRA:--Werror}" LDFLAGS="${CFLAGS_EXTRA:-}" > "$T/make.log" 2>&1 ||
		{ tail -20 "$T/make.log"; echo "FAIL: Files doesn't build"; exit 1; }
	truncate -s 300M "$T/fat.img" "$T/ext.img"; mkfs.vfat -F 32 "$T/fat.img" > /dev/null; mkfs.ext4 -q -F -m 0 "$T/ext.img"
	sudo -n mount -o "loop,uid=$(id -u),gid=$(id -g),utf8" "$T/fat.img" "$T/fat" && sudo -n mount -o loop "$T/ext.img" "$T/ext" &&
		sudo -n chown "$(id -u):$(id -g)" "$T/ext" || { echo "FAIL: no disks to test with"; exit 1; }
	exec 3< <(exec setsid Xvfb -displayfd 1 -screen 0 1024x768x24 -nolisten tcp 2>/dev/null)
	XPID=$!
	read -r N <&3
	INNER=1 T="$T" LANG=C.UTF-8 HOME="$T/home" DISPLAY=":$N" G4_FILES_NO_UNIQUE=1 NO_AT_BRIDGE=1 \
		dbus-run-session -- bash "$0" 2>&1 | grep -v -e dbus-daemon -e inotify -e portal -e pw.conf -e fusermount -e "fuse:" -e "^$"
	r=${PIPESTATUS[0]}
	group_stop "$XPID"
	sudo -n umount "$T/fat"; sudo -n umount "$T/ext"
	chmod -R u+rwX "${T:?}" 2>/dev/null; rm -rf "${T:?}"
	exit "$r"
fi

F="$T/src/g4-files"
TRASH="$T/home/.local/share/Trash"
pass=0 fail=0 round=0
ok() { echo "PASS $1"; pass=$((pass + 1)); }
bad() { echo "FAIL $1"; sed 's/^/     | /' "$T/op.log" | cut -c1-300 | head -12; fail=$((fail + 1)); }
check() { if eval "$2"; then ok "$1"; else bad "$1"; fi; }
op() { timeout 120 "$F" --op "$@" > "$T/op.log" 2>&1; }
undone() { G4_FILES_TEST_THEN="$1" op "${@:2}"; }
said() { grep -qF -- "$1" "$T/op.log"; }
tag() { setfattr -n user.xdg.tags -v "$1" "${@:2}"; }
tag_of() { getfattr --only-values -n user.xdg.tags "$1" 2>/dev/null; }
fresh() { round=$((round + 1)); W="$T/w$round"; mkdir -p "$W/a" "$W/b" "$T/fat/$round" "$T/ext/$round"; FAT="$T/fat/$round" EXT="$T/ext/$round"; cd "$W" || exit 1; }
in_trash() { grep -rqs -- "$1" "$TRASH/files" "$T"/fat/.Trash-*/files "$T"/ext/.Trash-*/files; }

# --- A disk that can't keep an item's tags or Mac details: its original stays
fresh; echo tagged > a/f; tag Red a/f
op move "$FAT" a/f
check "a tagged file moved to FAT: copied, and the original kept with its tag" '[ "$(cat "$FAT/f")" = tagged ] && [ "$(cat a/f)" = tagged ] && [ "$(tag_of a/f)" = Red ]'
check "... and said, in one sentence" 'said "“f” was copied to “$round”, but the original is still where it was, because its tags or Mac details can’t be kept there." && [ "$(grep -c "still where" "$T/op.log")" = 1 ]'
fresh; echo tagged > a/f; tag Red a/f
undone undo move "$FAT" a/f
check "... Undo takes the copy away, not the original" '[ ! -e "$FAT/f" ] && [ "$(cat a/f)" = tagged ]'

fresh; mkdir -p a/D/x/y; for i in 1 2 3; do echo $i > a/D/x/$i; done; echo deep > a/D/x/y/f; tag Work a/D/x/y/f; cp -a a/D ref
op move "$FAT" a/D
check "a folder with one tagged file deep inside: all of it kept, all of it copied" 'diff -r a/D ref > /dev/null && diff -r "$FAT/D" ref > /dev/null && [ "$(tag_of a/D/x/y/f)" = Work ]'
fresh; mkdir a/D; echo x > a/D/f; tag Blue a/D
op move "$FAT" a/D
check "a folder with a tag of its own: kept" '[ -e a/D/f ] && [ "$(tag_of a/D)" = Blue ] && said "tags or Mac details"'

fresh; for i in 1 2 3; do echo $i > a/t$i; tag Red a/t$i; echo $i > a/p$i; done
op move "$FAT" a/t1 a/p1 a/t2 a/p2 a/t3 a/p3
check "three tagged files and three plain: the plain ones move, the tagged stay" '[ "$(ls a | tr "\n" " ")" = "t1 t2 t3 " ] && [ "$(ls "$FAT" | wc -l)" = 6 ]'
check "... said once for the three" 'said "3 items were copied to" && [ "$(grep -c "still where" "$T/op.log")" = 1 ]'
fresh; echo x > a/f; setfattr -n user.comment -v "from Mum" a/f
op move "$FAT" a/f
check "any other attribute of the person's: the same" '[ -e a/f ] && [ -e "$FAT/f" ]'

fresh; mkdir -p a/D "$FAT/D"; echo new > a/D/n; echo tagged > a/D/t; tag Red a/D/t
G4_FILES_TEST_ANSWER=merge op move "$FAT" a/D
check "folders merged onto FAT: only the tagged file stays" '[ "$(ls a/D)" = t ] && [ "$(cat "$FAT/D/n")" = new ] && [ "$(cat "$FAT/D/t")" = tagged ]'

fresh; mkdir a/D; echo x > a/D/f; tag "Red,Work" a/D/f a/D
op move "$EXT" a/D
check "to a disk that can keep tags: moved, tags and all, nothing said" '[ ! -e a/D ] && [ "$(tag_of "$EXT/D/f")" = "Red,Work" ] && [ "$(tag_of "$EXT/D")" = "Red,Work" ] && ! said "still where"'
fresh; echo x > a/f; chmod 700 a/f; op move "$FAT" a/f
check "permissions alone don't keep an original" '[ ! -e a/f ] && [ -e "$FAT/f" ]'
fresh; echo x > a/f; printf '\000\005\026\007\000\002\000\000                \000\001\000\000\000\011\000\000\000\046\000\000\000\040TEXTttxt\001\000\000\000\000\000\000\000\000\000\000\000\000\000\000\000\000\000\000\000\000\000\000\000' > a/._f
op move "$FAT" a/f
check "nor do Mac details in a “._” file, which goes too" '[ ! -e a/f ] && [ ! -e a/._f ] && [ -e "$FAT/f" ] && [ -s "$FAT/._f" ]'

# --- Files from a Mac's own disk. Linux gives their attributes names ("osx.…") that no other
# disk takes, so mac.so, loaded before Files, shows user.osx.NAME as osx.NAME, and what is in a
# folder named hfsplus as being on an HFS+ disk (emu-install.sh hfs has the real thing).
cat > "$T/mac.c" <<'EOF'
#define _GNU_SOURCE
#include <dlfcn.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/vfs.h>
static const char *real(const char *n, char *b) { if (strncmp(n, "osx.", 4)) return n; snprintf(b, 300, "user.%s", n); return b; }
static ssize_t shown(char *l, size_t size, ssize_t n)
{
	if (n <= 0 || !size) return n;
	char *o = l;
	for (char *k = l, *e = l + n; k < e;) {
		size_t len = strlen(k) + 1; char *from = strncmp(k, "user.osx.", 9) ? k : k + 5; size_t m = len - (from - k);
		memmove(o, from, m); o += m; k += len;
	}
	return o - l;
}
#define NEXT(f) static __typeof__(&f) next; if (!next) next = (__typeof__(&f))dlsym(RTLD_NEXT, #f)
#define LIST(f, T) ssize_t f(T a, char *l, size_t s); ssize_t f(T a, char *l, size_t s) { NEXT(f); return shown(l, s, next(a, l, s)); }
#define GET(f, T) ssize_t f(T a, const char *n, void *v, size_t s); \
	ssize_t f(T a, const char *n, void *v, size_t s) { NEXT(f); char b[300]; return next(a, real(n, b), v, s); }
LIST(listxattr, const char *) LIST(llistxattr, const char *) LIST(flistxattr, int)
GET(getxattr, const char *) GET(lgetxattr, const char *) GET(fgetxattr, int)
#define STATFS(f, S) int f(const char *p, struct S *s) { NEXT(f); int r = next(p, s); char b[PATH_MAX]; \
	if (!r && realpath(p, b) && strstr(b, "/hfsplus/")) s->f_type = 0x482b; return r; }
STATFS(statfs, statfs)
STATFS(statfs64, statfs64)
EOF
gcc -shared -fPIC -O1 -o "$T/mac.so" "$T/mac.c" -ldl || { echo "FAIL mac.so doesn't build"; fail=$((fail + 1)); }
mac() { LD_PRELOAD="$T/mac.so" ASAN_OPTIONS="${ASAN_OPTIONS:-}:verify_asan_link_order=0" op "$@"; }
osx() { setfattr -n "user.osx.com.apple.$1" -v "$2" "${@:3}"; }
# mac_tag FILE TAG...: as a newer Mac writes them ("Red" and its colour's number)
mac_tag() { python3 -c 'import os, plistlib, sys
os.setxattr(sys.argv[1], "user.osx.com.apple.metadata:_kMDItemUserTags", plistlib.dumps([t.replace("/", "\n") for t in sys.argv[2:]], fmt=plistlib.FMT_BINARY))' "$@"; }
finder() { osx FinderInfo "0x$1$(printf '0%.0s' $(seq $((64 - ${#1}))))" "${@:2}"; }

fresh; echo x > a/f; mkdir a/D; echo y > a/D/g
for f in a/f a/D a/D/g; do
	osx quarantine "0083;5f;Safari;" $f; osx metadata:kMDItemWhereFroms bplist00 $f; osx lastuseddate#PS 0x0102 $f
	osx TextEncoding "UTF-8;134217984" $f; osx system.Security 0x01 $f; finder 00000000000000000110 $f
done
mac move "$EXT" a/f a/D
check "from a Mac's disk, where it came from and when it was opened: moved, nothing said" '[ -z "$(ls a)" ] && [ "$(cat "$EXT/f" "$EXT/D/g" | tr -d "\n")" = xy ] && ! said "still"'
fresh; echo x > a/f
setfattr -n user.xdg.origin.url -v http://x/ a/f; setfattr -n user.xdg.referrer.url -v http://x/ a/f; setfattr -n user.mime_type -v text/plain a/f
op move "$FAT" a/f
check "a downloaded file, to FAT: moved, nothing said" '[ ! -e a/f ] && [ -e "$FAT/f" ] && ! said "still"'
for t in "TextEncoding macintosh;0" "metadata:kMDItemFinderComment bplist00" "ResourceFork fork" "SomethingNew x" "FinderInfo 0x5445585474747874000000000000000000000000000000000000000000000000"; do
	fresh; echo x > a/f; osx quarantine x a/f; osx ${t% *} "${t#* }" a/f; mac move "$EXT" a/f
	check "... but ${t% *}: the original kept, and said" '[ -e a/f ] && [ -e "$EXT/f" ] && said "because its tags or Mac details"'
done

fresh; echo x > a/f; mac_tag a/f Red/6 Work Gray/1 Réunion; mkdir a/D; mac_tag a/D Blue/4; echo y > a/D/g; echo z > a/ro; mac_tag a/ro Green/2; chmod 444 a/ro
mac move "$EXT" a/f a/D a/ro
check "a newer Mac's tags become ours, a read-only file's and a folder's too, and the originals go" '[ -z "$(ls a)" ] && [ "$(tag_of "$EXT/f")" = "Red,Work,Grey,Réunion" ] && [ "$(tag_of "$EXT/D")" = Blue ] && [ "$(tag_of "$EXT/ro")" = Green ] && [ "$(stat -c %a "$EXT/ro")" = 444 ]'
fresh; echo x > a/f; mac_tag a/f Red/6 Work; tag "Work,Mine" a/f; mac copy "$EXT" a/f
check "... on a copy, with ours: each once" '[ "$(tag_of "$EXT/f")" = "Work,Mine,Red" ]'
fresh; echo x > a/f; mac_tag a/f Red/6; mac move "$FAT" a/f
check "... to FAT, which has none: the original kept" '[ -e a/f ] && [ -e "$FAT/f" ] && said "because its tags"'
fresh; echo x > a/none; mac_tag a/none; for i in 1 2 3 4; do echo x > a/bad$i; done
osx metadata:_kMDItemUserTags bplist00 a/bad1; osx metadata:_kMDItemUserTags "0x$(printf 'ff%.0s' $(seq 64))" a/bad2
mac_tag a/bad3 Red/6 Work; python3 - a/bad3 a/bad4 <<'EOF'
import os, sys
n = "user.osx.com.apple.metadata:_kMDItemUserTags"
v = bytearray(os.getxattr(sys.argv[1], n))
os.setxattr(sys.argv[2], n, bytes(v[:-1]) + b"\xff")        # its table past its end
v[9] = 0xff; os.setxattr(sys.argv[1], n, bytes(v))          # an object past the end
EOF
mac move "$EXT" a/none a/bad1 a/bad2 a/bad3 a/bad4
check "tags that can't be read: the originals kept; an empty list: moved" '[ "$(ls a | tr "\n" " ")" = "bad1 bad2 bad3 bad4 " ] && [ "$(ls "$EXT" | wc -l)" = 5 ] && said "4 items were copied"'

fresh; mkdir -p hfsplus/D hfsplus/empty; echo x > hfsplus/f; echo y > hfsplus/D/g; ln -s f hfsplus/l
mac move "$EXT" hfsplus/f
check "off an HFS+ disk: copied, the original kept, and the reason said" '[ -e hfsplus/f ] && [ -e "$EXT/f" ] && said "“f” was copied to “$round”, but the original is still on the Mac disk: G4 Linux can’t see whether it has a hidden part (a resource fork), which old Mac programs and fonts need."'
fresh; mkdir -p hfsplus/D hfsplus/empty; echo x > hfsplus/f; echo y > hfsplus/D/g; ln -s f hfsplus/l; tag Red hfsplus/f
mac move "$FAT" hfsplus/f hfsplus/D; mac move "$EXT" hfsplus/empty hfsplus/l
check "... files and folders with files; an empty folder and a link have no such part: moved" '[ "$(ls hfsplus | tr "\n" " ")" = "D f " ] && [ -e "$FAT/D/g" ] && [ -L "$EXT/l" ] && [ -d "$EXT/empty" ]'
fresh; mkdir -p hfsplus; echo x > hfsplus/f; echo y > a/t; tag Red a/t; mac move "$FAT" hfsplus/f a/t
check "... with a tagged file beside it: each reason once" '[ "$(grep -c "still" "$T/op.log")" = 2 ] && said "“f” was copied" && said "“t” was copied"'
fresh; mkdir -p hfsplus/in; echo x > hfsplus/f; mac move hfsplus/in hfsplus/f
check "... within the disk: simply moved" '[ ! -e hfsplus/f ] && [ -e hfsplus/in/f ] && ! said "still"'

# (Copies: said once for each Mac disk. Here every folder is on one disk, so its id is one.)
KEEP="Keep the original disk until you’ve checked them." LIST="$T/home/.config/g4linux/mac-disks"
fresh; rm -f "$LIST"; mkdir -p hfsplus/D hfsplus/empty; echo x > hfsplus/f; echo y > hfsplus/D/g; ln -s f hfsplus/l; echo z > a/plain
mac copy "$EXT" hfsplus/empty hfsplus/l a/plain
check "copied off an HFS+ disk, folders and links alone: nothing said" '[ -L "$EXT/l" ] && ! said "$KEEP" && [ ! -e "$LIST" ]'
mac copy "$EXT" hfsplus/D hfsplus/f
check "... a file: said, once" '[ -e "$EXT/D/g" ] && [ "$(grep -c "$KEEP" "$T/op.log")" = 1 ] && said "“g” was copied to “$round”, but G4 Linux can’t see whether it has a hidden part (a resource fork)" && [ "$(grep -c "^told ." "$LIST")" = 1 ]'
mkdir "$EXT/2"; mac copy "$EXT/2" hfsplus/f
check "... the next time: not again" '[ -e "$EXT/2/f" ] && ! said "$KEEP" && [ "$(wc -l < "$LIST")" = 1 ]'
id=$(sed -n 's/^told //p' "$LIST"); echo "made $id" > "$LIST"; root=$(stat -c %m .); mkdir "$EXT/3"; mac copy "$EXT/3" hfsplus/f
if [ -e "$root/.Trashes" ] || [ -e "$root/.DS_Store" ]; then echo "note  $root looks like a Mac's"
else check "... a disk formatted here, that no Mac has had: nothing said" '[ -e "$EXT/3/f" ] && ! said "$KEEP"'; fi
rm "$LIST"; mkdir hfsplus/in; mac copy hfsplus/in hfsplus/f
check "... within the disk: nothing said" '[ -e hfsplus/in/f ] && ! said "$KEEP"'
fresh; rm -f "$LIST"; mkdir -p "$T/fat/hfsplus" "$T/fat/g4linux"; echo x > "$T/fat/hfsplus/f"; mac copy "$W/b" "$T/fat/hfsplus/f"
check "... another disk, by its own id" 'said "$KEEP" && [ -n "$(sed -n "s/^told //p" "$LIST")" ] && [ "$(sed -n "s/^told //p" "$LIST")" != "$id" ]'
id=$(sed -n 's/^told //p' "$LIST"); echo "made $id" > "$LIST"; mkdir "$W/c" "$W/d" "$W/e"; mac copy "$W/c" "$T/fat/hfsplus/f"
check "... formatted here: nothing said" '[ -e "$W/c/f" ] && ! said "$KEEP"'
mkdir "$T/fat/.fseventsd"; mac copy "$W/d" "$T/fat/hfsplus/f"
check "... but a Mac has had it since: said" 'said "$KEEP"'
rm "$LIST"; : > "$T/fat/g4linux/root.sfs"; mac copy "$W/e" "$T/fat/hfsplus/f"
check "... G4 Linux's own disc: nothing said" '[ -e "$W/e/f" ] && ! said "$KEEP"'

# --- One item or folder, reached two ways
for o in copy move; do
	fresh; mkdir -p a/D/in; head -c 100000 /dev/urandom > a/D/file; ln -s a/D/in lnk; cp -a a/D ref
	op $o "$W/lnk" a/D
	check "$o a folder into itself, by a link to a folder in it: refused, nothing changed" 'said "into itself" && diff -r a/D ref > /dev/null'
	fresh; mkdir a/D; echo x > a/D/f; ln -s a/D lnk; cp -a a/D ref
	op $o "$W/lnk" a/D
	check "$o ... by a link to itself: the same" 'said "into itself" && diff -r a/D ref > /dev/null'
	for a in replace merge,replace keep; do
		fresh; mkdir a/D; echo precious > a/D/f; echo precious$round > a/g; ln -s a lnk
		G4_FILES_TEST_ANSWER=$a op $o "$W/lnk" a/D a/g
		check "$o items onto themselves, by a link to their folder ($a): both still there, none in the Trash" '[ "$(cat a/D/f)" = precious ] && [ "$(cat a/g)" = precious$round ] && ! in_trash precious$round'
	done
done
check "... and a copy to one's own folder makes a copy, by a link too" 'fresh; echo x > a/g; ln -s a lnk; op copy "$W/lnk" a/g; [ "$(ls a | wc -l)" = 2 ]'
fresh; mkdir -p a/D/in; echo x > a/D/f; ln -s D a/L
op copy a/D/in a/L
check "a link is copied as a link, even into what it leads to" '[ -L a/D/in/L ]'
fresh; echo same > a/f; ln a/f b/f
G4_FILES_TEST_ANSWER=replace op move b a/f
check "two hard links to a file are two items: one can replace the other" '[ ! -e a/f ] && [ "$(cat b/f)" = same ]'
if fresh; mkdir -p a/D/in m; echo x > a/D/f && sudo -n mount --bind a/D/in m; then
	op copy "$W/m" a/D
	n=$(find a/D | wc -l)
	check "a folder copied into itself by a mount of a folder in it: once, not without end ($n)" '[ $n -le 8 ] && [ "$(cat a/D/f)" = x ]'
	sudo -n umount m
fi

# --- Undo and Redo act on what the operation put there, not on what has its name now
between() { G4_FILES_TEST_BETWEEN="$1" undone "${@:2}"; }
fresh; echo orig > a/f
between "rm $W/b/f; echo elses$round > $W/b/f" undo copy b a/f
check "undo a copy, another file there now: left, and said" '[ "$(cat b/f)" = elses$round ] && said "isn’t the same item any more" && ! in_trash elses$round'
fresh; echo orig > a/f
between "rm $W/b/f; echo elses > $W/b/f" undo move b a/f
check "undo a move, another file there now: left where it is" '[ "$(cat b/f)" = elses ] && [ ! -e a/f ] && said "isn’t the same item any more"'
fresh; mkdir a/D; echo orig > a/D/f
between "rm -r $W/b/D; mkdir $W/b/D; echo elses > $W/b/D/f" undo copy b a/D
check "undo a copied folder, another folder there now: left" '[ "$(cat b/D/f)" = elses ]'
fresh; echo orig > "$W/a/f"
between "rm $FAT/f; sleep 2.1; echo elses > $FAT/f" undo copy "$FAT" a/f
check "undo a copy to FAT, another file there now: left" '[ "$(cat "$FAT/f")" = elses ]'
fresh; echo orig > a/f
between "echo more >> $W/b/f" undo copy b a/f
check "a copy written to since is still the copy: Undo takes it to the Trash" '[ ! -e b/f ]'
fresh; echo orig > a/f
undone undo,redo,undo copy b a/f;  check "undo, redo, undo a copy" '[ ! -e b/f ] && [ "$(cat a/f)" = orig ]'
undone undo,redo,undo move b a/f;  check "undo, redo, undo a move" '[ ! -e b/f ] && [ "$(cat a/f)" = orig ]'
undone undo,redo move "$FAT" a/f;  check "undo and redo a move to FAT" '[ ! -e a/f ] && [ "$(cat "$FAT/f")" = orig ]'
undone undo,redo,undo trash "$FAT/f"; check "undo, redo, undo the Trash on FAT" '[ "$(cat "$FAT/f")" = orig ]'

echo "== $pass passed, $fail failed"
[ "$fail" = 0 ]
