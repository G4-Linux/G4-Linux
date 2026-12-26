#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Font Book: Remove and Turn Off are done to the font family they name, also when a font that has just been added gets known while the question or the
# menu is open (fontbook-list-held.c). Homes, fonts and a screen of its own. Needs the URW and DejaVu fonts. In the VM:
#   scripts/tests/fontbook-list-held.sh [CASE...]     APPS=FOLDER: another source tree's apps, with fontbook in it
#   SANITIZE=1: with the address and undefined behaviour sanitizers
set -u
S=$(cd "$(dirname "$0")/../.." && pwd) U=/usr/share/fonts/opentype/urw-base35 X=
W=$(mktemp -d "$HOME/work/fontbook-held.XXXXXX") || exit 1     # (GIO puts nothing in the Trash from /tmp or /var/tmp)
trap '[ -z "$X" ] || kill $X 2>/dev/null; wait 2>/dev/null; rm -rf "${W:?}"' EXIT
cp -r "${APPS:-$S/apps}"/fontbook $W/fontbook && rm -f $W/fontbook/*.o $W/fontbook/g4-fontbook
F=; [ -z "${SANITIZE:-}" ] || F="-fsanitize=address,undefined -fno-omit-frame-pointer"
export ASAN_OPTIONS=detect_leaks=0
cd $W/fontbook || exit 1
P="gtk+-3.0 pangoft2 fontconfig freetype2"
C="cc -std=gnu11 -O2 -g -Wall -Wextra $F -I. $(pkg-config --cflags $P)"
$C -Dmain=fontbook_main -c -o main-test.o main.c &&
$C -o $W/test $S/scripts/tests/fontbook-list-held.c main-test.o fonts.c preview.c $(pkg-config --libs $P) -lm || exit 1
mkdir $W/sys && cp /usr/share/fonts/truetype/dejavu/DejaVuSans.ttf $W/sys/
cat > $W/fonts.conf <<C
<?xml version="1.0"?><!DOCTYPE fontconfig SYSTEM "fonts.dtd">
<fontconfig><dir>$W/sys</dir><dir prefix="xdg">fonts</dir><cachedir prefix="xdg">fontconfig</cachedir>
<include ignore_missing="yes" prefix="xdg">fontconfig/conf.d</include><include ignore_missing="yes" prefix="xdg">fontconfig/fonts.conf</include>
<selectfont><rejectfont><glob>/usr/*</glob></rejectfont></selectfont></fontconfig>
C
Xvfb -displayfd 5 -screen 0 1100x800x24 -nolisten tcp -noreset 5> $W/display > /dev/null 2>&1 & X=$!
for _ in $(seq 900); do [ -s $W/display ] && break; sleep .1; done
export DISPLAY=:$(cat $W/display) GDK_BACKEND=x11 NO_AT_BRIDGE=1 LC_ALL=C.UTF-8 GTK_USE_PORTAL=0 FONTCONFIG_FILE=$W/fonts.conf
[ $# -gt 0 ] || { mapfile -t cases < <(sed -n 's/^\tCASE("\(.*\)").*/\1/p' "$S/scripts/tests/fontbook-list-held.c"); set -- "${cases[@]}"; }
n=0 bad=0
for c; do
	H=$W/home; rm -rf "${H:?}"; mkdir -p $H/.local/share/fonts $H/more
	cp $U/{P052,C059}-{Roman,Bold}.otf $H/.local/share/fonts/; cp $U/Z003-MediumItalic.otf $H/more/
	case $c in *"no Trash"*) : > $H/.local/share/Trash;; esac       # (a file: nothing goes in there)
	HOME=$H XDG_CACHE_HOME=$H/.cache XDG_CONFIG_HOME=$H/.config XDG_DATA_HOME=$H/.local/share timeout ${LIMIT:-60} \
		unshare -Urnpf --kill-child --mount-proc dbus-run-session -- $W/test "$c" > $W/out 2>&1; r=$?
	n=$((n + 1))
	if [ $r = 0 ] && ! grep -qE 'CRITICAL|runtime error|ERROR: Addr' $W/out; then echo "ok   $c"; else
		bad=$((bad + 1)); echo "FAIL $c"; [ $r -le 1 ] || echo "     ended with $r"; grep -aE '^     |CRITICAL|runtime error|ERROR: Addr|    #[0-6] ' $W/out | head -${LINES_SHOWN:-8}; fi
done
echo "Font Book, a new font known while it asks: $((n - bad)) passed, $bad failed"
[ $bad = 0 ]
