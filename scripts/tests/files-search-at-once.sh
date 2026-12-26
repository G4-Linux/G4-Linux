#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Files: whatever is done at once after a search's last letter is done to what was found, never to what was chosen before; and what somebody clicks
# after the last letter is what they meant (files-search-at-once.c). Homes, a screen and files of its own. In the VM:
#   scripts/tests/files-search-at-once.sh [CASE...]       APPS=FOLDER: another source tree's apps, with files in it
#   SANITIZE=1: with the address and undefined behaviour sanitizers
set -u
S=$(cd "$(dirname "$0")/../.." && pwd) W=$(mktemp -d /var/tmp/files-search.XXXXXX) || exit 1
X=
trap '[ -z "$X" ] || kill $X 2>/dev/null; wait 2>/dev/null; rm -rf "${W:?}"' EXIT
cp -r "${APPS:-$S/apps}/files" $W/files && rm -f $W/files/*.o $W/files/g4-files
F=; [ -z "${SANITIZE:-}" ] || F="-fsanitize=address,undefined -fno-omit-frame-pointer"
export ASAN_OPTIONS=detect_leaks=0
make -s -C $W/files -j4 CFLAGS="-O1 -g $F" LDFLAGS="$F" g4-files > $W/make 2>&1 || { tail -20 $W/make; exit 1; }
P="gtk+-3.0 gio-2.0 gio-unix-2.0 x11 cairo-xlib libjpeg"
C="cc -std=gnu11 -O1 -g -Wall -Wextra $F -I$W/files $(pkg-config --cflags $P)"
$C -Dmain=files_main -c -o $W/main.o $W/files/main.c &&
$C -o $W/test $S/scripts/tests/files-search-at-once.c $W/main.o $(ls $W/files/*.o | grep -v '/\(main\|window\)\.o$') $(pkg-config --libs $P) -lm || exit 1
mkdir $W/bin; printf '#!/bin/sh\nbasename "$1" >> "$HOME/opened"\n' > $W/bin/open-for-the-test; chmod +x $W/bin/open-for-the-test
printf '#!/bin/sh\nbasename "$3" >> "$HOME/compressed"\n' > $W/bin/g4-archive; chmod +x $W/bin/g4-archive
Xvfb -displayfd 3 -screen 0 1100x700x24 -nolisten tcp -noreset 3> $W/display > /dev/null 2>&1 & X=$!
for _ in $(seq 900); do [ -s $W/display ] && break; sleep .1; done
export DISPLAY=:$(cat $W/display) PATH=$W/bin:$PATH LC_ALL=C.UTF-8 NO_AT_BRIDGE=1 GDK_BACKEND=x11 GTK_USE_PORTAL=0 G4_FILES_NO_UNIQUE=1 GIO_USE_VFS=local \
	DBUS_SESSION_BUS_ADDRESS=disabled:
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME WAYLAND_DISPLAY LANGUAGE
pass=0 fail=0 n=0
[ $# -gt 0 ] || {
	mapfile -t all < <(sed -n 's/^\tCASE("\(.*\)").*/\1/p' $S/scripts/tests/files-search-at-once.c)
	for v in Icons List; do for c in "clicked after the last letter" "clicked, and a new name typed slowly" "a double click" \
		"a right click, and Move to Trash after a while" "clicked, a pause, then Move to Trash"; do all+=("$v: $c"); done; done
	set -- "${all[@]}"
}
for c in "$@"; do
	n=$((n + 1)); H=$W/home$n; mkdir -p $H/run $H/Work/Harbour $H/.config $H/.local/share/applications; chmod 700 $H/run
	for f in alpha "bravo wharf" charlie "delta wharfs" echo "Harbour/one boat" "Harbour/two wharf"; do echo "$f" > "$H/Work/$f.txt"; done
	printf '[Default Applications]\ntext/plain=for-the-test.desktop\n' > $H/.config/mimeapps.list
	printf '[Desktop Entry]\nType=Application\nName=Reader\nExec=open-for-the-test %%f\nMimeType=text/plain;\n' > $H/.local/share/applications/for-the-test.desktop
	HOME=$H XDG_RUNTIME_DIR=$H/run timeout ${LIMIT:-60} $W/test $H/Work $H "$c" > $W/out 2> $W/err; r=$?
	odd=$(grep -aE "runtime error|AddressSanitizer|CRITICAL" $W/err | head -2 | cut -c1-200)
	[ $r -le 1 ] || odd="ended with $r ${odd:+($odd)}"
	if [ $r = 0 ] && [ -z "$odd" ]; then pass=$((pass + 1)); echo "ok   $c"; else fail=$((fail + 1)); echo "FAIL $c"; cat $W/out; [ -z "$odd" ] || echo "     $odd"; fi
	rm -rf "${H:?}"
done
echo "Files, at once after a search: $pass passed, $fail failed"
[ $fail = 0 ]
