#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Books: Move to Trash, chosen from a menu that was open while the Books folder was read again, takes the book the menu was opened for
# (books-menu-reread.c). Homes and a screen of its own. In the VM:
#   scripts/tests/books-menu-reread.sh [CASE...]     APPS=FOLDER: another source tree's apps, with books in it
#   SANITIZE=1: with the address and undefined behaviour sanitizers
set -u
S=$(cd "$(dirname "$0")/../.." && pwd) W=$(mktemp -d "$HOME/work/books-menu.XXXXXX") || exit 1     # (GIO puts nothing in the Trash from /tmp or /var/tmp)
X=
trap '[ -z "$X" ] || kill $X 2>/dev/null; wait 2>/dev/null; rm -rf "${W:?}"' EXIT
cp -r "${APPS:-$S/apps}"/books $W/books && rm -f $W/books/*.o $W/books/g4-books
F=; [ -z "${SANITIZE:-}" ] || F="-fsanitize=address,undefined -fno-omit-frame-pointer"
export ASAN_OPTIONS=detect_leaks=0
cd $W/books || exit 1
P="gtk+-3.0 libarchive libxml-2.0 x11"
C="cc -std=gnu11 -O2 -g -Wall -Wextra $F -I. $(pkg-config --cflags $P)"
$C -Dmain=books_main -c -o main-test.o main.c &&
$C -o $W/test $S/scripts/tests/books-menu-reread.c main-test.o epub.c reader.c render.c state.c $(pkg-config --libs $P) -lm || exit 1
Xvfb -displayfd 5 -screen 0 1100x800x24 -nolisten tcp -noreset 5> $W/display > /dev/null 2>&1 & X=$!
for _ in $(seq 900); do [ -s $W/display ] && break; sleep .1; done
export DISPLAY=:$(cat $W/display) GDK_BACKEND=x11 NO_AT_BRIDGE=1 LC_ALL=C.UTF-8 GTK_USE_PORTAL=0
[ $# -gt 0 ] || { mapfile -t cases < <(sed -n 's/^\tCASE("\(.*\)").*/\1/p' "$S/scripts/tests/books-menu-reread.c"); set -- "${cases[@]}"; }
n=0 bad=0
for c; do
	rm -rf "$W/home"; mkdir -p $W/home/Books $W/home/more
	for i in $(seq -w 0 39); do printf '%%PDF-1.4\n%% %s\n' $i > $W/home/Books/book$i.pdf; done; printf '%%PDF-1.4\n%% new\n' > $W/home/more/new.pdf
	HOME=$W/home XDG_CACHE_HOME=$W/home/.cache XDG_CONFIG_HOME=$W/home/.config XDG_DATA_HOME=$W/home/.local/share timeout ${LIMIT:-60} \
		unshare -Urnpf --kill-child --mount-proc dbus-run-session -- $W/test "$c" > $W/out 2>&1; r=$?
	n=$((n + 1))
	if [ $r = 0 ] && ! grep -qE 'CRITICAL|runtime error|ERROR: Addr' $W/out; then echo "ok   $c"; else
		bad=$((bad + 1)); echo "FAIL $c"; [ $r -le 1 ] || echo "     ended with $r"; grep -aE '^     |CRITICAL|runtime error|ERROR: Addr|    #[0-6] ' $W/out | head -${LINES_SHOWN:-8}; fi
done
echo "Books, read again while a menu is open: $((n - bad)) passed, $bad failed"
[ $bad = 0 ]
