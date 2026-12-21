#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The picture the brightness keys bring up (g4-shell, brightness.h), in the forge VM with a
# pretend backlight folder: up for a press, following the level as pbbuttonsd fades it, with
# no notice from the kernel (as on nv_backlight); not up for a change nobody pressed a key
# for (dimming, the lid, waking, Settings' slider); not on a Mac with no backlight; and the
# volume's picture still the volume's.
#   scripts/tests/brightness-bezel.sh [SHELLDIR]
cd "$(dirname "$0")/../.."
. scripts/tests/own-procs.sh
SRC=${1:-shell}; BR=$HOME/work/buildroot-ppc
T=$(mktemp -d /var/tmp/brightness-bezel.XXXXXX); X=; S=; fail=0
cleanup() { group_stop $S; [ -n "$X" ] && kill $X 2>/dev/null; wait 2>/dev/null; rm -rf $T; }
trap cleanup EXIT
mkdir -p $T/home/.config/g4linux $T/data $T/run; chmod 700 $T/run; touch $T/home/.config/g4linux/welcomed
cp -as $BR/usr/share/g4linux/. $T/data/ 2>/dev/null; rm -f $T/data/shell/dock.conf; mkdir -p $T/data/shell; cp $SRC/dock.conf $T/data/shell/
cp -r $SRC $T/shell; sed -i "s|^#define DATA \"/usr/share/g4linux\"|#define DATA \"$T/data\"|" $T/shell/g4-shell.c
make -C $T/shell g4-shell > $T/build.log 2>&1 || { tail -5 $T/build.log; exit 2; }
export XDG_DATA_DIRS=$BR/usr/share:/usr/local/share:/usr/share HOME=$T/home XDG_CONFIG_HOME=$T/home/.config XDG_RUNTIME_DIR=$T/run NO_AT_BRIDGE=1 GTK_THEME=G4 G4_SHELL_TEST=1
D=; for n in $(seq 231 260); do [ -e /tmp/.X11-unix/X$n ] || [ -e /tmp/.X$n-lock ] || { D=$n; break; }; done
Xvfb :$D -screen 0 1024x768x24 -noreset -nolisten tcp > /dev/null 2>&1 & X=$!; sleep 1; export DISPLAY=:$D
backlight() {   # NAME MAX LEVEL (none: a desktop Mac)
	rm -rf $T/bl; mkdir -p $T/bl; [ -n "$1" ] || return
	mkdir $T/bl/$1; echo raw > $T/bl/$1/type; echo $2 > $T/bl/$1/max_brightness; set_level $3
}
set_level() { for f in $T/bl/*/; do echo $1 > $f/actual_brightness; echo $1 > $f/brightness; done; }
shell_up() { group_stop $S; G4_BACKLIGHT_DIR=$T/bl setsid dbus-run-session -- $T/shell/g4-shell > $T/log 2>&1 & S=$!; sleep 4; kill -0 $S || { tail -5 $T/log; exit 2; }; }
# The picture: a 200x200 window, 70% of the way down the middle; its lit blocks, as drawn.
up() { xwininfo -root -tree | grep -q ' 200x200+412+437' && xwininfo -id $(xwininfo -root -tree | awk '/ 200x200\+412\+437/{print $1; exit}') | grep -q IsViewable && echo up || echo none; }
lit() {
	import -window root $T/s.png
	convert $T/s.png -crop 160x1+433+601 +repage -colorspace Gray txt:- | awk -F'[:, ()]+' '$2 == 0 && $1 % 10 == 4 { if ($3 + 0 > 170 || $4 + 0 > 170) n++ } END { print n + 0 }'
}
ok() { if [ "$2" = "$3" ]; then echo "   ok: $1"; else echo "   FAILED: $1: wanted '$3', got '$2'"; fail=1; fi; }
for m in "radeon_bl0 255 128 191 255" "nv_backlight 16 8 12 16"; do
	set -- $m; echo "== $1, 0 to $2"
	backlight $1 $2 $3; shell_up; ok "nothing at log-in" "$(up)" none
	set_level $5; sleep .5; ok "the level changed with no key (dimming, the lid, Settings): nothing" "$(up)" none; set_level $3
	xdotool key XF86MonBrightnessUp; sleep .3; ok "a press: the picture" "$(up)" up; ok "at the level: 8 blocks" "$(lit)" 8
	set_level $4; sleep .3; ok "it follows the level: 12 blocks" "$(lit)" 12
	[ -n "$SHOT" ] && convert $T/s.png -crop 260x260+382+407 +repage $SHOT-$1.png
	sleep 1.8; ok "gone a moment after" "$(up)" none
	set_level $3; sleep .5; ok "a change after that: nothing" "$(up)" none
	set_level $5; xdotool key XF86MonBrightnessUp; sleep .3; ok "a press at the brightest: shown, 16 blocks" "$(up) $(lit)" "up 16"
	xdotool key XF86AudioRaiseVolume; sleep .3; set_level 0; sleep .3; ok "then a volume key: the volume's (12 of 16), whatever the brightness does" "$(up) $(lit)" "up 12"
	sleep 1.8
done
echo "== a Mac with no backlight"
backlight ""; shell_up; xdotool key XF86MonBrightnessDown; sleep .4; ok "a press: nothing" "$(up)" none
xdotool key XF86AudioLowerVolume; sleep .3; ok "the volume keys as ever" "$(up)" up
[ $fail = 0 ] && echo "BRIGHTNESS: passed" || echo "BRIGHTNESS: FAILED"
exit $fail
