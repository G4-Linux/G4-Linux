#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A launcher that names its picture by its whole path (Mahjongg's .gif, DOSBox's .ico): Launchpad,
# the Dock and Search draw that file, and when it's missing or can't be read, the icon theme's
# picture of the same name, else our tile for the launcher's kind of program (forge VM; the
# shell's own icon_named, with small one-colour pictures).
#   scripts/tests/launcher-pictures.sh [G4-SHELL.C]     another shell's source, to compare
set -u
cd "$(dirname "$0")/../.."
src=$(realpath "${1:-shell/g4-shell.c}")
. scripts/tests/own-procs.sh
T=$(mktemp -d /var/tmp/launcher-pictures.XXXXXX)
XV=
trap 'group_stop $XV; rm -rf "${T:?}"' EXIT
mkdir -p "$T/src" "$T/apps/Utilities" "$T/pix" "$T/themes/hicolor/128x128/apps" "$T/home"
cp shell/*.h scripts/tests/launcher-pictures.c "$T/src/" && cp "$src" "$T/src/g4-shell.c"
gcc -O1 -std=gnu11 -w -o "$T/try" "$T/src/launcher-pictures.c" $(pkg-config --cflags --libs gtk+-3.0 alsa x11 xcomposite xext xrandr xi) -lm || exit 2
printf '[Icon Theme]\nName=Hicolor\nComment=x\nDirectories=128x128/apps\n[128x128/apps]\nSize=128\nType=Fixed\n' > "$T/themes/hicolor/index.theme"
tile() { convert -size 128x128 "xc:#$2" "$T/themes/hicolor/128x128/apps/$1.png"; }
tile g4-genre-board 00aa00; tile g4-genre-emulator 0000aa; tile g4-genre-tool 00aaaa; tile known aa00aa
convert -size 40x50 'xc:#ff0000' "$T/pix/there.gif"
convert -size 32x32 'xc:#ff8800' "$T/pix/there.ico"
echo 'not a picture' > "$T/pix/broken.ico"
launcher() { printf '[Desktop Entry]\nType=Application\nName=%s\nExec=%s\nIcon=%s\nCategories=%s\n' "$1" "$1" "$2" "$3" > "$T/apps/$4$1.desktop"; }
launcher there "$T/pix/there.gif" 'Game;BoardGame;' ''
launcher gone "$T/pix/gone.gif" 'Game;BoardGame;' ''
launcher broken "$T/pix/broken.ico" 'Game;Emulator;' ''
launcher tool "$T/pix/tool.xpm" 'System;Monitor;' Utilities/
launcher known "$T/pix/known.png" 'Game;' ''
launcher office "$T/pix/office.gif" 'Office;' ''
d=; for n in $(seq 230 260); do [ -e /tmp/.X11-unix/X$n ] || { d=$n; break; }; done
setsid Xvfb ":$d" -screen 0 640x480x24 -nolisten tcp >/dev/null 2>&1 & XV=$!
for _ in $(seq 50); do [ -e /tmp/.X11-unix/X$d ] && break; sleep .2; done
kill -0 $XV 2>/dev/null || { echo 'FAIL no display'; exit 2; }
got=$(DISPLAY=:$d HOME=$T/home XDG_CONFIG_HOME=$T/home GTK_THEME=Adwaita NO_AT_BRIDGE=1 G4_APPLICATIONS=$T/apps \
	timeout 60 "$T/try" "$T/themes" "$T"/pix/{there.gif,there.ico,gone.gif,broken.ico,tool.xpm,known.png,office.gif,nobodys.gif} 2>"$T/err")
fails=0
want() { if printf '%s\n' "$got" | grep -qx "$1 $2"; then echo "ok   $3"; else echo "FAIL $3: wanted $2, got $(printf '%s\n' "$got" | grep "^$1 ")"; fails=$((fails + 1)); fi; }
want there.gif ff0000 "a .gif by its path is drawn"
want there.ico ff8800 "an .ico by its path is drawn"
want gone.gif 00aa00 "a missing board game's: the board tile"
want broken.ico 0000aa "an emulator's that can't be read: the emulator tile"
want tool.xpm 00aaaa "a missing one in Utilities: the tool tile"
want known.png aa00aa "a missing one the icon theme has by that name: the theme's"
want office.gif none "no tile for its kind: left to the caller (the plain program picture)"
want nobodys.gif none "a path no launcher names: left to the caller"
[ $fails = 0 ] || head -5 "$T/err"
echo "$fails failed"
[ $fails = 0 ]
