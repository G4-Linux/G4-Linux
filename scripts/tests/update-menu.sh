#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Software Update in the G4 menu: it's there under About, it says how many updates are waiting, the count goes once they're installed, and
# choosing it opens System Settings at Software Update. In the build VM, on a screen, a bus and a home of its own:
#   scripts/tests/update-menu.sh [FOLDER]      (its pictures go there; G4_BUILDROOT: the build root, for the pictures and the theme)
[ -n "${UPDATE_MENU_BUS:-}" ] || UPDATE_MENU_BUS=1 exec dbus-run-session -- bash "$0" "$@"
cd "$(dirname "$0")/../.." || exit 2
T=$(mktemp -d /var/tmp/update-menu.XXXXXX) || exit 2; BR=${G4_BUILDROOT:-$HOME/work/buildroot-ppc}; D=${1:-$T}; X=; S=; bad=0
cleanup() { for p in $S $X; do kill $p 2>/dev/null; done; wait 2>/dev/null; rm -rf "${T:?}"; }
trap cleanup EXIT
is() { if [ "$2" = "$3" ]; then echo "ok   $1"; else echo "FAIL $1: '$2', not '$3'"; bad=1; fi; }

# 1. The count, from what g4-update --check says and the number of the update that's installed: the shell's own two functions.
{ printf '#include <glib.h>\n#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\nstatic char *update_ready;\nstatic int update_number;\n'
  sed -n '/^static void update_said(/,/^}/p; /^static int updates_waiting(/,/^}/p' shell/g4-shell.c
  printf 'int main(int c, char **v) { update_said(c > 1 && *v[1] ? v[1] : NULL); printf("%%d %%s\\n", updates_waiting(), update_ready ? update_ready : "-"); return 0; }\n'; } > $T/count.c
gcc -Wall -Wextra -Werror -DREVISION_FILE="\"$T/revision\"" -o $T/count $T/count.c $(pkg-config --cflags --libs glib-2.0) || exit 2
P='is available: updated packages.'
n() { if [ -n "$1" ]; then echo "$1" > $T/revision; else rm -f $T/revision; fi; $T/count "$2"; }
is "one update waits" "$(n 10 "G4 Linux 27 update 11 $P")" "1 27"
is "three wait" "$(n 9 "G4 Linux 27 update 12 $P")" "3 27"
is "none installed yet: all of them" "$(n '' "G4 Linux 27 update 12 $P")" "12 27"
is "just installed, before the next look" "$(n 12 "G4 Linux 27 update 12 $P")" "0 27"
is "newer than what's offered" "$(n 13 "G4 Linux 27 update 12 $P")" "0 27"
is "a disc's number behind the year's: 27.1" "$(n 18 "G4 Linux 27.1 update 19 $P")" "1 27.1"
is "the same, two waiting" "$(n 18 "G4 Linux 27.1 update 20 $P")" "2 27.1"
is "a year's release counts as one" "$(n 12 "G4 Linux 28 is available. (This is 27.)")" "1 28"
is "a year's release that's downloaded" "$(n 12 "G4 Linux 28 is ready to install.")" "1 28"
is "nothing new, or no connection" "$(n 10 "")" "0 -"
is "something else altogether" "$(n 10 "Could not reach G4 Linux's releases.")" "0 -"
is "cut off" "$(n 10 "G4 Linux 27 update")" "1 27"

# 2. The menu itself, with a g4-update and a g4-settings of the test's own. The shell looks after 1 second here, not after two minutes.
mkdir -p $T/data "$D" $T/home/.config/g4linux $T/home/.config/gtk-3.0 $T/bin; mkdir -m 700 $T/runtime
cp -as $BR/usr/share/g4linux/. $T/data/ 2>/dev/null
printf '[Settings]\ngtk-theme-name = G4\ngtk-icon-theme-name = G4\ngtk-font-name = Inter 10\ngtk-enable-animations = false\n' > $T/home/.config/gtk-3.0/settings.ini
printf '#!/bin/sh\necho "G4 Linux 27 update 12 %s"\n' "$P" > $T/bin/g4-update
printf '#!/bin/sh\necho "$*" > %s/opened\n' "$T" > $T/bin/g4-settings
chmod 755 $T/bin/*; touch $T/home/.config/g4linux/welcomed; cp -a shell $T/shell
sed -i "s|^#define DATA \"/usr/share/g4linux\"|#define DATA \"$T/data\"|; s|g_timeout_add_seconds(120, check_updates_once|g_timeout_add_seconds(1, check_updates_once|" $T/shell/g4-shell.c
make -s -C $T/shell g4-shell CFLAGS="-O1 -g -DREVISION_FILE='\"$T/revision\"'" 2>&1 | grep -E 'warning|error' && exit 2
Xvfb -displayfd 3 -screen 0 1024x768x24 -nolisten tcp -noreset 3> $T/display > /dev/null 2>&1 & X=$!
for i in $(seq 100); do [ -s $T/display ] && break; sleep .2; done; [ -s $T/display ] || { echo "Xvfb didn't start"; exit 2; }
export DISPLAY=:$(cat $T/display) HOME=$T/home XDG_CONFIG_HOME=$T/home/.config XDG_CACHE_HOME=$T/home/.cache XDG_DATA_HOME=$T/home/.local/share XDG_RUNTIME_DIR=$T/runtime
export XDG_DATA_DIRS=$BR/usr/share:/usr/share LANG=C.UTF-8 NO_AT_BRIDGE=1 GTK_MODULES= G4_SHELL_TEST=1 PATH=$T/bin:$PATH
echo 9 > $T/revision
$T/shell/g4-shell 2> $T/log > /dev/null & S=$!
for i in $(seq 100); do xdotool search --name '^menubar$' > /dev/null 2>&1 && break; sleep .3; done; sleep 6
menu() { xdotool mousemove 22 11 click 1; sleep 1.5; import -window root -crop 420x420+0+0 +repage "$D/menu-$1.png"; }
shut() { xdotool key Escape; sleep .5; xdotool key Escape; sleep .5; }
differ() { compare -metric AE "$D/menu-$1.png" "$D/menu-$2.png" null: 2>&1 | cut -d' ' -f1 | cut -d. -f1; }
menu three; shut
echo 12 > $T/revision; menu none; shut
d=$(differ three none); [ "$d" -gt 50 ] && echo "ok   the count is there with three waiting, and gone once they're installed ($d pixels)" || { echo "FAIL the menu is the same with and without updates ($d pixels)"; bad=1; }
echo 9 > $T/revision; menu again
xdotool key Down; sleep .3; xdotool key Down; sleep .3; import -window root -crop 420x420+0+0 +repage "$D/menu-chosen.png"; xdotool key Return
for i in $(seq 30); do [ -s $T/opened ] && break; sleep .2; done
is "the second item opens System Settings at Software Update" "$(cat $T/opened 2>/dev/null)" "update"
kill -0 $S 2>/dev/null && echo "ok   the shell is still up" || { echo "FAIL the shell went"; tail -5 $T/log; bad=1; }
exit $bad
