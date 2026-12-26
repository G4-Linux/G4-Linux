#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Files asks before Empty Trash, Delete Immediately, another extension for a name on the Desktop and opening many things: what's done after the answer is
# done to what was asked about, whatever changed while the question was up (files-ask-changed.c). Homes, a Trash and a screen of its own. In the VM:
#   scripts/tests/files-ask-changed.sh [CASE...]       APPS=FOLDER: another source tree's apps, with files in it
#   SANITIZE=1: with the address and undefined behaviour sanitizers. SAY=1: what was asked and said, too
set -u
S=$(cd "$(dirname "$0")/../.." && pwd) W=$(mktemp -d "$HOME/files-ask.XXXXXX") || exit 1      # (not in /tmp: GIO keeps no Trash there)
X=
trap '[ -z "$X" ] || kill $X 2>/dev/null; wait 2>/dev/null; rm -rf "${W:?}"' EXIT
cp -r "${APPS:-$S/apps}/files" $W/files && rm -f $W/files/*.o $W/files/g4-files
echo 'Desktop *desktop_now(void); Desktop *desktop_now(void) { return desk; }' >> $W/files/desktop.c
export SANITIZE=${SANITIZE:-}; [ -n "$SANITIZE" ] || unset SANITIZE      # (a slower Files is given longer to see what changed)
F=; [ -z "${SANITIZE:-}" ] || F="-fsanitize=address,undefined -fno-omit-frame-pointer"
export ASAN_OPTIONS=detect_leaks=0
make -s -C $W/files -j2 CFLAGS="-O1 -g $F" LDFLAGS="$F" g4-files > $W/make 2>&1 || { tail -20 $W/make; exit 1; }
P="gtk+-3.0 gio-2.0 gio-unix-2.0 x11 cairo-xlib libjpeg"
C="cc -std=gnu11 -O1 -g -Wall -Wextra $F -I$W/files $(pkg-config --cflags $P)"
$C -Dmain=files_main -c -o $W/main.o $W/files/main.c &&
$C -o $W/test $S/scripts/tests/files-ask-changed.c $W/main.o $(ls $W/files/*.o | grep -v '/\(main\|window\)\.o$') $(pkg-config --libs $P) -lm || exit 1
mkdir $W/bin; printf '#!/bin/sh\nmkdir -p "$HOME/opened"\necho 1 >> "$HOME/opened/$(basename "$1")"\n' > $W/bin/open-for-the-test; chmod +x $W/bin/open-for-the-test
Xvfb -displayfd 3 -screen 0 1100x700x24 -nolisten tcp -noreset 3> $W/display > /dev/null 2>&1 & X=$!
for _ in $(seq 900); do [ -s $W/display ] && break; sleep .1; done
export DISPLAY=:$(cat $W/display) PATH=$W/bin:$PATH LC_ALL=C.UTF-8 NO_AT_BRIDGE=1 GDK_BACKEND=x11 GTK_USE_PORTAL=0 G4_FILES_NO_UNIQUE=1
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME WAYLAND_DISPLAY LANGUAGE GIO_USE_VFS
pass=0 fail=0 n=0
[ $# -gt 0 ] || { mapfile -t all < <(sed -n 's/^\tCASE("\(.*\)").*/\1/p' $S/scripts/tests/files-ask-changed.c); set -- "${all[@]}"; }
for c; do
	n=$((n + 1)) H=$W/home$n; mkdir -p $H/run $H/Work/{Harbour,again,many} $H/Desktop $H/.config $H/.local/share/{applications,Trash/files,Trash/info}; chmod 700 $H/run
	for f in alpha bravo late; do echo $f > $H/Work/$f.txt; done
	echo other > $H/Work/other; echo boat > $H/Work/Harbour/boat.txt; echo another > $H/Work/again/gone1.txt
	for f in plan chart list; do echo $f > $H/Desktop/$f.txt; done
	for f in $(seq -w 1 14); do echo $f > $H/Work/many/doc$f.txt; done
	for f in gone1 gone2; do
		echo $f > $H/.local/share/Trash/files/$f.txt
		printf '[Trash Info]\nPath=%s\nDeletionDate=2026-12-0%sT10:00:00\n' "$H/Work/$f.txt" ${f#gone} > $H/.local/share/Trash/info/$f.txt.trashinfo
	done
	printf '[Default Applications]\ntext/plain=for-the-test.desktop\n' > $H/.config/mimeapps.list
	printf '[Desktop Entry]\nType=Application\nName=Reader\nExec=open-for-the-test %%f\nMimeType=text/plain;\n' > $H/.local/share/applications/for-the-test.desktop
	D=$H/Work; case $c in Fourteen*) D=$H/Work/many ;; esac
	HOME=$H XDG_RUNTIME_DIR=$H/run timeout ${LIMIT:-60} unshare -Urnpf --kill-child --mount-proc dbus-run-session -- $W/test $D $H "$c" > $W/out 2> $W/err; r=$?
	odd=$(grep -aE "runtime error|AddressSanitizer|g4-files:.*CRITICAL" $W/err | head -2 | cut -c1-200)
	[ $r -le 1 ] || odd="ended with $r ${odd:+($odd)}"
	if [ $r = 0 ] && [ -z "$odd" ]; then pass=$((pass + 1)); echo "ok   $c"; [ -z "${SAY:-}" ] || cat $W/out
	else fail=$((fail + 1)); echo "FAIL $c"; cat $W/out; [ -z "$odd" ] || echo "     $odd"; [ -z "${SAY:-}" ] || tail -5 $W/err; fi
	rm -rf "${H:?}"
done
echo "Files, changed while it asks: $pass passed, $fail failed"
[ $fail = 0 ]
