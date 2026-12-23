#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The programs' sidebars are frosted glass: each program itself, built and opened in the forge VM under
# G4 Linux's own compositor, window manager and theme, over a red wallpaper with a green window between.
# Its sidebar must be reddish (the wallpaper, frosted), not grey and not green, and the rest of its window
# must have no colour of the wallpaper's. An app's own style that paints the whole window hides the glass:
# this is what that looks like.
#   scripts/tests/sidebar-glass.sh [-o FOLDER] [APP...]      (default: files mail books music notes; pictures go to FOLDER)
cd "$(dirname "$0")/../.." || exit 2
. scripts/tests/own-procs.sh   # (processes stopped only by what was saved: no pattern kills)
OUT=; [ "${1:-}" = -o ] && { OUT=$2; mkdir -p "$OUT"; shift 2; }
APPS=${*:-files mail books music notes}
T=$(mktemp -d "$HOME/work/sidebar-glass.XXXXXX") || exit 2
XS=; WALL=; GREEN=; WM=; BUS=; APP=
cleanup() {
	group_stop $APP $WM; comp_stop; kill $WALL $GREEN $BUS 2>/dev/null; sleep .3
	# (Xvfb can miss the first signal, while it starts again after its last client: this waited for ever then)
	for _ in 1 2 3 4 5 6 7 8 9 10; do [ -n "$XS" ] && kill "$XS" 2>/dev/null || break; sleep .3; done
	[ -n "$XS" ] && kill -9 "$XS" 2>/dev/null
	wait 2>/dev/null; rm -rf --one-file-system "$T"
}
trap cleanup EXIT
fail=0
ok() { echo "   ok: $*"; }
wrong() { echo "   WRONG: $*"; fail=1; }

echo "== built"
mkdir -p "$T/home/.config/gtk-3.0" "$T/home/.config/g4linux" "$T/run" "$T/share/themes" && chmod 700 "$T/run"
cp -a apps "$T/apps" && ln -s "$PWD/branding/desktop/theme" "$T/share/themes/G4"
sed 's/if (strstr(renderer, "softpipe") || strstr(renderer, "llvmpipe")) {/if (0) {/' shell/g4-compositor.c > "$T/c.c"
gcc -O2 -std=gnu11 -Ishell -o "$T/g4-compositor" "$T/c.c" $(pkg-config --cflags --libs gl x11 xcomposite xdamage xfixes xext cairo) -lm 2>&1 | grep error && exit 2
gcc -O2 -o "$T/xglass" scripts/tests/xglass.c -lX11 || exit 2
for a in wm $APPS; do
	make -C "$T/apps/$a" clean > /dev/null 2>&1
	make -C "$T/apps/$a" -j3 CFLAGS="-O1 -g" > "$T/$a.make" 2>&1 && [ -x "$T/apps/$a/g4-$a" ] && ok "$a" || { wrong "$a doesn't build: $(grep -m1 -E 'error|\*\*\*' "$T/$a.make")"; exit 2; }
done

BR=$HOME/work/buildroot-ppc
export HOME="$T/home" XDG_CONFIG_HOME="$T/home/.config" XDG_DATA_HOME="$T/home/.local/share" XDG_CACHE_HOME="$T/home/.cache" XDG_RUNTIME_DIR="$T/run"
export XDG_DATA_DIRS="$T/share:$BR/usr/share:/usr/local/share:/usr/share" NO_AT_BRIDGE=1 GTK_OVERLAY_SCROLLING=0 LANG=C.UTF-8 GDK_BACKEND=x11
printf '[Settings]\ngtk-theme-name = G4\ngtk-icon-theme-name = G4\ngtk-font-name = Inter 10\ngtk-enable-animations = false\n' > "$HOME/.config/gtk-3.0/settings.ini"
for a in $APPS; do export "G4_$(echo "$a" | tr a-z A-Z)_NO_UNIQUE=1"; done
exec 9> "$T/display"; Xvfb -displayfd 9 -noreset -screen 0 1024x768x24 -nolisten tcp +extension Composite > /dev/null 2>&1 & XS=$!
for _ in $(seq 50); do [ -s "$T/display" ] && break; sleep .2; done
export DISPLAY=":$(cat "$T/display")"; [ "$DISPLAY" != ":" ] || { echo "no display"; exit 2; }
dbus-daemon --session --nofork --print-address=8 8> "$T/bus" > /dev/null 2>&1 & BUS=$!
for _ in $(seq 50); do [ -s "$T/bus" ] && break; sleep .2; done
export DBUS_SESSION_BUS_ADDRESS="$(cat "$T/bus")"
"$T/xglass" wall c82828 c82828 > /dev/null & WALL=$!; sleep 1
xprop -root -f _G4_APPEARANCE 8u -set _G4_APPEARANCE "light accent=#007aff mode=light"
G4_PACE=33 setsid "$T/g4-compositor" --debug 2> "$T/comp.log" & COMP=$!
for _ in $(seq 60); do G=$(xprop -root _G4_GLASS 2>/dev/null | awk -F' = ' '{print $2}'); [ "$G" = 2 ] && break; sleep .5; done
[ "$G" = 2 ] || { echo "   the compositor has no glass: $(tail -1 "$T/comp.log")"; exit 2; }
setsid "$T/apps/wm/g4-wm" > "$T/wm.log" 2>&1 & WM=$!
for _ in $(seq 60); do xprop -root _NET_SUPPORTING_WM_CHECK 2>/dev/null | grep -q '#' && break; sleep .5; done
"$T/xglass" solid 28c828 0 30 1024 730 > /dev/null & GREEN=$!; sleep 1

# The average colour of a column of a picture: x, from y, to y.
column() { convert "$1" -crop "4x$(($4 - $3))+$2+$3" +repage -scale 1x1\! -format '%[fx:int(255*r)] %[fx:int(255*g)] %[fx:int(255*b)]' info:; }
for a in $APPS; do
	echo "== $a"
	setsid "$T/apps/$a/g4-$a" > "$T/$a.log" 2>&1 & APP=$!
	# Its window: the biggest of those it has.
	W=; for _ in $(seq 40); do
		sleep .5; best=0
		for w in $(xdotool search --onlyvisible --pid $APP 2>/dev/null); do
			eval "$(xdotool getwindowgeometry --shell "$w" 2>/dev/null | grep -E '^(WIDTH|HEIGHT)=')"
			[ $((WIDTH * HEIGHT)) -gt $best ] && best=$((WIDTH * HEIGHT)) W=$w
		done
		[ $best -gt 200000 ] && break
	done
	[ -n "$W" ] || { wrong "no window: $(tail -1 "$T/$a.log")"; group_stop $APP; APP=; continue; }
	# Only the window in front shows its glass: a sheet over it (Mail without an account asks for one) is closed first.
	sleep 2
	for w in $(xdotool search --onlyvisible --pid $APP 2>/dev/null); do
		[ "$w" != "$W" ] && eval "$(xdotool getwindowgeometry --shell "$w" 2>/dev/null | grep -E '^(WIDTH|HEIGHT)=')" && [ $((WIDTH * HEIGHT)) -gt 20000 ] &&
			xdotool windowactivate --sync "$w" 2>/dev/null && xdotool key Escape && sleep 1
	done
	xdotool windowactivate --sync "$W" 2>/dev/null; sleep 3
	eval "$(xdotool getwindowgeometry --shell "$W" | grep -E '^(X|Y|WIDTH|HEIGHT)=')"
	P="${OUT:-$T}/$a.png"; import -window root "$P"
	set -- $(column "$P" $((X + 6)) $((Y + HEIGHT * 6 / 10)) $((Y + HEIGHT * 85 / 100)))
	[ $(($1 - $2)) -ge 20 ] && [ $1 -ge 200 ] && ok "its sidebar is frosted glass ($1,$2,$3)" || wrong "its sidebar isn't glass: $1,$2,$3"
	set -- $(column "$P" $((X + WIDTH * 3 / 4)) $((Y + HEIGHT * 6 / 10)) $((Y + HEIGHT * 85 / 100)))
	d=$(($1 - $2)); [ ${d#-} -le 14 ] && ok "the rest of its window isn't ($1,$2,$3)" || wrong "the wallpaper shows through the rest: $1,$2,$3"
	xprop -id "$W" _G4_GLASS_REGION | sed 's/^/   /'
	group_stop $APP; APP=
done
[ $fail = 0 ] && echo "sidebar-glass: all passed" || echo "sidebar-glass: FAILED"
exit $fail
