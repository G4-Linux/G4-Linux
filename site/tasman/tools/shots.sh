#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The launch site's screenshots, at 2x, in the forge VM (x86-64): Xvfb at 2048x1536
# (the 12-inch's 1024x768, doubled), every program with GDK_SCALE=2, g4-wm built to draw
# its frames at 2x (wm2x.py), the theme from this tree, G4 Linux's own icon set and Inter
# (setup-root.sh), g4-settingsd for Light and Dark, a session bus and a clock of its own, and a
# sample home (sample-home.py) with made-up content. Nothing here touches the tree or anyone's Mac.
#
# Several screens can run at once, each with its own folder (G4SITE_TMP), display (G4SITE_DISPLAY) and
# copy of the sample home (G4SITE_HOME), sharing one set of built programs (G4SITE_BUILD): screens.sh.
#   site/tasman/tools/shots.sh setup              wm2x, the shell, the theme (after build-apps.sh)
#   site/tasman/tools/shots.sh screen             Xvfb, the bus, g4-settingsd, g4-wm (once)
#   site/tasman/tools/shots.sh mode light|dark    switch the appearance (and the root's colour)
#   site/tasman/tools/shots.sh run CMD...         start a program on the screen, in the background
#   site/tasman/tools/shots.sh place NAME W H [X Y]  size (logical px) and place a window by title
#   site/tasman/tools/shots.sh win NAME OUT       the window, frame and all -> out/site27/shots/raw/OUT.png
#   site/tasman/tools/shots.sh full OUT           the whole screen -> out/site27/shots/raw/OUT.png
#   site/tasman/tools/shots.sh still FILE [X Y W H]   the screen, or that part of it, once it has stopped changing
#   site/tasman/tools/shots.sh close NAME         close a program's windows by title
#   site/tasman/tools/shots.sh shell [WALLPAPER]  start g4-shell: the menu bar, the Dock, the wallpaper
#   site/tasman/tools/shots.sh stop PROG          stop the programs run started whose command has PROG
#   site/tasman/tools/shots.sh signal SIG PROG    send them SIG (the compositor's cube: USR2)
#   site/tasman/tools/shots.sh stop-runs          stop every program run started (not the screen's own)
#   site/tasman/tools/shots.sh running PROG       is one of them running? (exit 0 if so)
#   site/tasman/tools/shots.sh extents NAME       g4-wm's frame round a window: left right top bottom
#   site/tasman/tools/shots.sh x CMD...           run a command with the screen's environment
#   site/tasman/tools/shots.sh quit               stop all of it
# Run in the VM: bin/forge run site/tasman/tools/shots.sh screen
#
# Every program here starts in a process group of its own (setsid, in the background: its pid is its
# group), its pid kept ($T/*.pid; run's in $T/runs, with its command), and is stopped or signalled only
# through that, and only while that pid still runs that program (pids come round again): never by name
# or pattern, as the forge VM is shared (scripts/tests/own-procs.sh). Scratch in ~/work/site27
# (G4SITE_TMP), not /tmp, which is the VM's memory.
set -u
. "$(dirname "$0")/repo.sh"      # (REPO)
# The source tree the programs, theme, icons and wallpapers come from: this one, or a private copy
# with patches not in it yet (G4SITE_SRC=...; the pictures still go to this tree's out/site27).
SRC=${G4SITE_SRC:-$REPO}; export G4SITE_SRC=$SRC
TOOLS=$(cd "$(dirname "$0")" && pwd)    # (this script's own folder: wm2x.py, aroha.c, setroot.c beside it)
BASE=${G4SITE_WORK:-$HOME/work/site27}   # (set before HOME is the sample home's, below)
T=${G4SITE_TMP:-$BASE/s1}
export G4SITE_TMP=$T
SB=${G4SITE_BUILD:-$BASE/build}        # the built programs, shared by every screen ($T/build is a link to it)
SHARED=${SB%/*}                        # (and beside them the shell's data and the wallpaper at 2x)
B=$T/build
H=${G4SITE_HOME:-$T/home/aroha}        # this screen's copy of the made-up Aroha Tane's home (a real folder: the
                                       # keychain refuses a home that's a link)
# The system files (icons, fonts, the shell's data): setup-root.sh's, or another root's, such as a public disc's
BR=${G4SITE_ROOT:-$BASE/root}
# G4SITE_DISC=1 (final.py): that root is a finished disc's own files, and all that a picture shows but the programs comes
# from there: theme, icons, fonts, wallpapers, the shell's data, the launchers in Applications, the release's name.
DISC=${G4SITE_DISC:-}
OUT=${G4SITE_OUT:-$REPO/out/site27/shots/raw}
DPY=${G4SITE_DISPLAY:-:281}
S=${G4SITE_SCALE:-2}     # (1: at a G4's own size, for the App Store's pictures)
mkdir -p $T/runtime $T/share/themes $H $OUT && chmod 700 $T/runtime
[ -e $T/build ] || ln -s "$SB" $T/build
export DISPLAY=$DPY HOME=$H XDG_CONFIG_HOME=$H/.config XDG_DATA_HOME=$H/.local/share XDG_CACHE_HOME=$H/.cache
export XDG_STATE_HOME=$H/.local/state XDG_RUNTIME_DIR=$T/runtime
export XDG_DATA_DIRS=$T/share:$BR/usr/share:/usr/local/share:/usr/share
# (G4 Linux's default programs, as /etc/xdg/mimeapps.list has them on a Mac: Pictures for a photo, and so on;
# never the VM's own, such as ImageMagick's viewer)
export XDG_CONFIG_DIRS=$T/xdg:/etc/xdg
export GTK_PATH=$T/gtkpath GDK_SCALE=$S GDK_DPI_SCALE=1
export FONTCONFIG_FILE=$T/fonts.conf LANG=en_NZ.UTF-8 LC_ALL=en_NZ.UTF-8 NO_AT_BRIDGE=1 GTK_OVERLAY_SCROLLING=0
export TZ=Pacific/Auckland PATH=$T/bin:$PATH
# Disks: GIO's own monitor (mounted, user-visible ones), not udisks': the VM's own block devices (other
# builders' disk images on loop devices, say) are never a PowerBook's, and never in a shot.
export GIO_USE_VOLUME_MONITOR=unix
# The words Spelling goes by, and Zoom's program, which g4-settingsd starts.
export G4_WORDS=$T/build/words/words G4_ZOOM_PROGRAM=$T/build/settings/g4-zoom
# The compositor's own look at the graphics chip as it starts: there's none here (comp2x.sh).
export G4_NO_CHECK=1
# Dictionary's words (an App Store download in Tasman): a copy, for Dictionary and Search.
export G4_DICTIONARY_DIR=$T/dictdata
export G4_TEXT_DATA=$SRC/apps/text      # (its own colours for text, Light and Dark)
# The programs see a made-up user (aroha.c), never whoever runs the VM.
[ -f $T/libaroha.so ] && export LD_PRELOAD=$T/libaroha.so USER=aroha LOGNAME=aroha
export G4SITE_OS_RELEASE=$SRC/branding/system/os-release
[ -z "$DISC" ] || G4SITE_OS_RELEASE=$BR/etc/os-release
# The screen's clock: the sample home's own day and hour as the screen starts (sample-home.py NOW), then on from
# there, so that every picture agrees with the calendar, the mail and the files, whenever it's taken.
[ -f $T/clock ] && export G4SITE_CLOCK="$(cat $T/clock)"
[ -f $T/bus ] && export DBUS_SESSION_BUS_ADDRESS="$(cat $T/bus)"
if [ ! -f $T/fonts.conf ]; then
	if [ -n "$DISC" ]; then
		# (the disc's fonts and no others, with what its own 11-g4-rendering.conf says; by this machine's other rules, as
		# the disc's are written for a newer fontconfig; and smoothed in greys: colours are for one screen's own dots)
		fonts="<dir>$BR/usr/share/fonts</dir><include ignore_missing=\"yes\">/etc/fonts/conf.d</include>
<match target=\"font\"><edit name=\"antialias\" mode=\"assign\"><bool>true</bool></edit><edit name=\"hinting\" mode=\"assign\"><bool>true</bool></edit>
<edit name=\"hintstyle\" mode=\"assign\"><const>hintslight</const></edit><edit name=\"rgba\" mode=\"assign\"><const>none</const></edit></match>
<alias binding=\"strong\"><family>sans-serif</family><prefer><family>Inter</family></prefer></alias>
<alias binding=\"strong\"><family>monospace</family><prefer><family>JetBrains Mono</family></prefer></alias>"
	else
		fonts="<include ignore_missing=\"yes\">/etc/fonts/fonts.conf</include><dir>$BR/usr/share/fonts/inter</dir><dir>$BR/usr/share/fonts/jetbrains-mono</dir>"
	fi
	printf '<?xml version="1.0"?><!DOCTYPE fontconfig SYSTEM "fonts.dtd">\n<fontconfig>%s<cachedir>%s</cachedir></fontconfig>\n' "$fonts" "$T/fccache" > $T/fonts.conf
fi
. $SRC/scripts/tests/own-procs.sh
RUNS=$T/runs
# runs_as PID PROG: that process still runs PROG (one of its words: env and nice run what follows them)
runs_as() { [ -n "$1" ] && cat /proc/$1/cmdline 2>/dev/null | tr '\0' '\n' | grep -qxF -- "$2"; }
# saved_alive NAME PROG / saved_stop NAME PROG: a program of the screen's own, by its pid in $T/NAME.pid
saved_alive() { runs_as "$(cat $T/$1.pid 2>/dev/null)" "$2"; }
saved_stop() { saved_alive "$1" "$2" && group_stop "$(cat $T/$1.pid)"; rm -f $T/$1.pid; }
# runs_do SIG PROG: the programs run started whose command has the word PROG (every one, for "*"), each
# while its pid still runs what was started: sent SIG, or stopped for "stop". The list keeps those still running.
runs_do() {
	local sig=$1 prog=$2 pid cmd first match keep=$RUNS.new
	: > $keep
	[ -f $RUNS ] && while IFS=$'\t' read -r pid cmd; do
		first=$(cat /proc/$pid/cmdline 2>/dev/null | tr '\0' '\n' | head -n 1)
		match=no
		if [ -n "$first" ]; then
			if [ "$prog" = "*" ]; then
				case " $cmd " in *" $first "*) match=yes ;; esac       # (what it runs is what was started)
			else
				case " $cmd " in *" $prog "*) runs_as $pid "$prog" && match=yes ;; esac
			fi
		fi
		if [ $match = yes ]; then
			if [ "$sig" = stop ]; then group_stop $pid; continue; fi
			kill -s "$sig" -- -$pid 2>/dev/null
		fi
		[ -d /proc/$pid ] && printf '%s\t%s\n' "$pid" "$cmd" >> $keep
	done < $RUNS
	mv -f $keep $RUNS
}
settingsd_start() {
	setsid $B/settings/g4-settingsd > $T/settingsd.log 2>&1 < /dev/null &
	echo $! > $T/settingsd.pid
}
ours() { saved_alive xvfb Xvfb; }
# A window by its title (the newest that matches): its id.
wid() { xdotool search --name "$1" 2>/dev/null | tail -1; }
# frame_extents ID: g4-wm's frame round the window, "left right top bottom" (the usual 2x frame if it doesn't say)
frame_extents() {
	local e; e=$(xprop -id "$1" _NET_FRAME_EXTENTS 2>/dev/null | sed -n 's/.*= *//p' | tr -d ',')
	[ "$(echo $e | wc -w)" = 4 ] && echo $e || echo "2 2 52 2"
}

case "${1:-}" in
setup)
	unset LD_PRELOAD G4SITE_CLOCK      # (make goes by the real clock)
	# What every screen shares, made once: g4-wm at 2x, the shell and its data, setroot, and the wallpaper at the
	# screen's own size. ("setup again" makes them again: only with no other screen running.)
	[ "${2:-}" = again ] && rm -rf "${SB:?}/wm2x" "${SB:?}/shell2" "${SHARED:?}/data"
	if [ ! -x $SB/wm2x/g4-wm ]; then
		rm -rf "${SB:?}/wm2x" && cp -a $SRC/apps/wm $SB/wm2x && { [ $S != 2 ] || python3 $TOOLS/wm2x.py $SB/wm2x; } &&
			(cd $SB/wm2x && make -s clean && make -s CFLAGS="-O1" 2>&1 | grep -E 'warning|error' | head -5; ls -la g4-wm | awk '{print $5, $9}')
	fi
	D=$SHARED/data
	if [ ! -d $D ] && [ -n "$DISC" ]; then
		mkdir -p $D.new && cp -a $BR/usr/share/g4linux/. $D.new/ && mv $D.new $D      # (the disc's, whole)
	elif [ ! -d $D ]; then
		# The shell's data (/usr/share/g4linux), as the branding, icons and shell packages install it from this
		# tree: only Tasman's wallpapers, and nothing a personal build has.
		mkdir -p $D.new && cp -as $BR/usr/share/g4linux/. $D.new/ && rm -rf $D.new/wallpapers $D.new/shell
		mkdir -p $D.new/wallpapers $D.new/shell $D.new/icons/apps
		cp -a $SRC/branding/art/wallpapers/g4/. $D.new/wallpapers/
		cp $SRC/shell/dock.conf $SRC/shell/menu.conf $SRC/shell/store.conf $D.new/shell/
		cp $SRC/branding/art/icons/*.png $D.new/icons/; cp $SRC/branding/art/apps/dock/*.png $D.new/icons/apps/
		cp --remove-destination $SRC/branding/art/welcome-g4.png $SRC/branding/system/models.txt $D.new/
		mkdir -p $D.new/store/screens; cp $SRC/shell/store-screens/*.jpg $D.new/store/screens/      # (the App Store's)
		mv $D.new $D
	fi
	# (its tinted icons are links to the icon sets beside it, ../../../../icons: found there too)
	[ -z "$DISC" ] || ln -sfn $BR/usr/share/icons $SHARED/icons
	if [ ! -x $SB/shell2/g4-shell ]; then
		rm -rf "${SB:?}/shell2" && cp -a $SRC/shell $SB/shell2 && (cd $SB/shell2 &&
			sed -i "s|^#define DATA \"/usr/share/g4linux\"|#define DATA \"$D\"|" g4-shell.c g4-store.c &&
			{ [ $S != 2 ] || { python3 $TOOLS/shell2x.py . && python3 -B $TOOLS/sharp2x.py shell .; }; } &&
			nice make -j3 g4-shell g4-compositor g4-store g4-welcome CFLAGS="-O2 -g" > build.log 2>&1) || { echo "shell build failed"; tail $SB/shell2/build.log; exit 1; }
	fi
	[ -x $SB/setroot ] || gcc -O1 -o $SB/setroot $TOOLS/setroot.c $(pkg-config --cflags --libs gtk+-3.0 cairo-xlib x11)
	[ -f $SHARED/wall2x/aoraki-dusk.jpg ] || { mkdir -p $SHARED/wall2x && convert $D/wallpapers/large/aoraki-dusk.jpg \
		-resize 2048x1536^ -gravity center -extent 2048x1536 -quality 92 $SHARED/wall2x/aoraki-dusk.jpg; }
	for l in data wall2x dictdata setroot; do
		[ -e $T/$l ] || { [ $l = setroot ] && ln -s $SB/setroot $T/setroot || ln -s $SHARED/$l $T/$l; }
	done
	theme=$SRC/branding/desktop/theme; [ -z "$DISC" ] || theme=$BR/usr/share/themes/G4
	rm -rf $T/share/themes/G4 && cp -a $theme $T/share/themes/G4
	# The icons: this tree's G4 and G4-Own themes in front of G4 Linux's own set ($BR). G4 names G4-Mac
	# first, which only a personal build has, so an empty G4-Mac stands in front here, and nothing of one
	# can be found. It inherits nothing: as hicolor it put GTK's own icons ahead, where a public build has none.
	# (A finished disc has them all, each in its place, and is looked at as it is.)
	rm -rf $T/share/icons && mkdir -p $T/share/icons/G4-Mac
	if [ -z "$DISC" ]; then
		mkdir -p $T/share/icons/G4-Own/128x128/apps
		cp -a $SRC/branding/desktop/icons/G4 $T/share/icons/; cp $SRC/branding/desktop/icons/G4-Own/index.theme $T/share/icons/G4-Own/
		for f in $SRC/branding/art/apps/128/*.png; do cp "$f" "$T/share/icons/G4-Own/128x128/apps/g4-${f##*/}"; done
	fi
	printf '[Icon Theme]\nName=G4-Mac\nComment=empty: the screenshots use none of it\nDirectories=\n' > $T/share/icons/G4-Mac/index.theme
	# (and the apps' own pictures, which their packages install in hicolor)
	if [ -z "$DISC" ]; then
		mkdir -p $T/share/icons/hicolor/128x128/apps $T/share/icons/hicolor/scalable/apps
		cp $BR/usr/share/icons/hicolor/index.theme $T/share/icons/hicolor/
		cp $SRC/apps/*/g4-*.png $T/share/icons/hicolor/128x128/apps/
		cp $SRC/apps/*/g4-*.svg $T/share/icons/hicolor/scalable/apps/ 2>/dev/null
	fi
	mkdir -p $T/gtkpath/modules && cp $B/settings/libg4-appearance.so $T/gtkpath/modules/
	# Stand-ins for what the programs hand on to (a browser for links, and so on).
	mkdir -p $T/bin
	for p in xdg-open g4-browser; do printf '#!/bin/sh\necho "%s $*" >> %s/opened\n' "$p" "$T" > $T/bin/$p; chmod 755 $T/bin/$p; done
	# Every program's desktop file, as an installed G4 Linux has them (the build root lacks
	# the newest apps'): Launchpad, Search and the Dock find their names and icons there.
	# (Not the App Store add-ons' launchers in the tree, the games that run through g4-play: not on the disc.)
	mkdir -p $T/share/applications
	if [ -n "$DISC" ]; then
		cp $BR/usr/share/applications/*.desktop $T/share/applications/; rm -f $T/share/applications/*nstall*.desktop
	else
		cp $SRC/apps/*/*.desktop $SRC/browser/*.desktop $SRC/help/*.desktop $T/share/applications/ 2>/dev/null
		for f in $T/share/applications/*.desktop; do grep -q '^Exec=g4-play ' "$f" && rm -f "$f"; done
	fi
	gcc -O1 -shared -fPIC -o $T/libaroha.so.new $TOOLS/aroha.c -ldl && mv $T/libaroha.so.new $T/libaroha.so
	ln -sf $B/dictionary/g4-define $T/bin/g4-define
	mkdir -p $T/xdg; if [ -n "$DISC" ]; then cp $BR/etc/xdg/mimeapps.list $T/xdg/; else cp $SRC/branding/desktop/mimeapps.list $T/xdg/; fi
	# Every program built here on the PATH, so that Files and Launchpad know its launcher for an installed one's;
	# g4-run (which only sets a program's priority) just runs it.
	for f in $B/*/g4-*; do
		case $f in */shell2/*|*/comp2x/*|*/wm2x/*) continue ;; esac
		case ${f##*/} in *.*) continue ;; esac     # (the name alone: the home folder's own can have a dot in it)
		[ -f $f ] && [ -x $f ] && [ ! -e $T/bin/${f##*/} ] && ln -s $f $T/bin/
	done
	printf '#!/bin/sh\nshift\nexec "$@"\n' > $T/bin/g4-run; chmod 755 $T/bin/g4-run
	# (and the programs it names on the PATH, or GIO takes their launchers for ones not installed)
	for a in pictures music videos books text; do ln -sf $B/$a/g4-$a $T/bin/g4-$a; done
	# (On a finished disc's list, a program that isn't built here: a name on the PATH, so that its launcher counts.)
	[ -z "$DISC" ] || sed -n 's/^Exec=\(env [^ ]*=[^ ]* \)*\(g4-run [a-z]* \)*\([^ ]*\).*/\3/p' $BR/Applications/*.desktop $BR/Applications/*/*.desktop | sort -u | while read -r p; do
		[ -e $T/bin/${p##*/} ] || PATH=${PATH#$T/bin:} command -v "$p" > /dev/null || { printf '#!/bin/sh\n' > $T/bin/${p##*/}; chmod 755 $T/bin/${p##*/}; }
	done
	echo "setup done" ;;
screen)
	if ours; then echo "screen $DPY (already)"; exit 0; fi
	o=$(cat /tmp/.X${DPY#:}-lock 2>/dev/null | tr -dc 0-9)
	if [ -n "$o" ] && [ -d /proc/$o ]; then
		echo "display $DPY belongs to something else (pid $o)"; exit 1
	fi
	rm -f /tmp/.X${DPY#:}-lock /tmp/.X11-unix/X${DPY#:}     # (left by a server that's gone)
	# (the clock: how far the sample home's day, at nine minutes past ten in the morning, is from now)
	[ -f $H/.day ] && echo $(($(date -d "$(cat $H/.day) 10:09" +%s) - $(LD_PRELOAD= date +%s))) > $T/clock && export G4SITE_CLOCK="$(cat $T/clock)"
	setsid Xvfb $DPY -screen 0 $((1024 * S))x$((768 * S))x24 -dpi $((96 * S)) -nolisten tcp +extension RANDR +extension Composite > $T/xvfb.log 2>&1 < /dev/null &
	echo $! > $T/xvfb.pid; sleep 2
	rm -f $RUNS
	dbus-daemon --session --fork --print-address=1 --print-pid=3 > $T/bus 3> $T/bus.pid < /dev/null
	export DBUS_SESSION_BUS_ADDRESS="$(cat $T/bus)"
	mkdir -p $H/.config/gtk-3.0 $H/.config/g4linux
	printf '[Settings]\ngtk-theme-name = G4\ngtk-icon-theme-name = G4\ngtk-font-name = Inter 10\ngtk-enable-animations = false\n' > $H/.config/gtk-3.0/settings.ini
	# (always Light to begin with, whatever a run that was stopped half way left)
	f=$H/.config/g4linux/appearance; { grep -v '^mode=' $f 2>/dev/null; echo mode=light; } > $f.new; mv $f.new $f
	touch $H/.config/g4linux/welcomed
	settingsd_start
	sleep 1
	# (G4_ROOT: where it finds the Dock's list and the pictures its app switcher shows)
	G4_ROOT=$T/sysroot setsid $B/wm2x/g4-wm > $T/wm.log 2>&1 < /dev/null &
	echo $! > $T/wm.pid
	sleep 1
	xsetroot -solid '#dcdce0'
	echo "screen $DPY" ;;
mode)
	ours || { echo "not our screen"; exit 1; }
	f=$H/.config/g4linux/appearance; touch $f
	grep -v '^mode=' $f > $f.new; echo "mode=$2" >> $f.new; mv $f.new $f
	saved_stop settingsd $B/settings/g4-settingsd; sleep .3
	settingsd_start
	sleep 1.5
	# The root: the 2x wallpaper when the shell (the desktop) is up, else a plain grey.
	if saved_alive shell $B/shell2/g4-shell; then display -window root $T/wall2x/aoraki-dusk.jpg 2>/dev/null
	elif [ "$2" = dark ]; then xsetroot -solid '#1c1c1e'; else xsetroot -solid '#dcdce0'; fi
	echo "mode $2" ;;
glass)
	# The compositor, with the wallpaper at the screen's own 2x size for its frost (setroot), and WAIT until it says that
	# glass is on (_G4_GLASS on the root window): a program that starts sooner has a solid sidebar for good. It can take a
	# busy VM half a minute. (glass [NAME=VALUE...]: with those in its environment.)
	ours || { echo "not our screen"; exit 1; }
	shift; $T/setroot $T/wall2x/aoraki-dusk.jpg; xprop -root -remove _G4_GLASS
	"$0" run env "$@" $B/comp2x/g4-compositor > /dev/null
	for _ in $(seq 1 120); do
		xprop -root _G4_GLASS 2>/dev/null | grep -q '= 2' && { sleep 2; echo glass; exit 0; }
		sleep .5
	done
	echo "no glass: the compositor didn't come up"; exit 1 ;;
noglass) "$0" stop $B/comp2x/g4-compositor > /dev/null; sleep 2 ;;
run)
	ours || { echo "not our screen"; exit 1; }
	# (g4-settingsd tells programs the menu bar shows their menus, and the look: make sure it's up.)
	if ! saved_alive settingsd $B/settings/g4-settingsd; then
		settingsd_start; sleep 4
	fi
	shift; cd $H; setsid "$@" > $T/run-${1##*/}.log 2>&1 < /dev/null &
	printf '%s\t%s\n' $! "$*" >> $RUNS; echo "started $1" ;;
stop)
	runs_do stop "$2"; echo "stopped $2" ;;
signal)
	runs_do "$2" "$3"; echo "sent $2 to $3" ;;
stop-runs)
	runs_do stop "*"; echo "stopped every program run started" ;;
running-screen)
	ours ;;
running)
	[ -f $RUNS ] || exit 1
	while IFS=$'\t' read -r pid cmd; do runs_as $pid "$2" && exit 0; done < $RUNS
	exit 1 ;;
place)
	ours || { echo "not our screen"; exit 1; }
	id=$(wid "$2"); [ -n "$id" ] || { echo "no window '$2'"; exit 1; }
	xdotool windowsize $id $(($3 * S)) $(($4 * S))
	xdotool windowmove $id $((${5:-60} * S)) $((${6:-60} * S))
	sleep 1; echo "placed $id" ;;
win)
	ours || { echo "not our screen"; exit 1; }
	id=$(wid "$2"); [ -n "$id" ] || { echo "no window '$2'"; exit 1; }
	xdotool windowactivate --sync $id > /dev/null 2>&1; sleep .6
	eval "$(xwininfo -id $id | awk '/Absolute upper-left X/{print "X="$4} /Absolute upper-left Y/{print "Y="$4} /^  Width/{print "W="$2} /^  Height/{print "H="$2}')"
	# g4-wm's frame round it, as it says (_NET_FRAME_EXTENTS, at 2x): a 2-px edge, and above the window the
	# 52-px title bar, or (the integrated frame: the program's own top row has the lights) the edge alone.
	read -r l r t b <<< "$(frame_extents $id)"
	"$0" still $OUT/$3.png $((X - l)) $((Y - t)) $((W + l + r)) $((H + t + b)) && echo "$3.png $((W + l + r))x$((H + t + b))" ;;
full)
	ours || { echo "not our screen"; exit 1; }
	"$0" still $OUT/$2.png && echo "$2.png" ;;
still)
	# Taken again until two in a row are the same, but for the few dots of a blinking caret: a window that's still being
	# drawn on a busy machine is waited for. After eight, as it is.
	ours || { echo "not our screen"; exit 1; }
	f=$2; shift 2; a=$T/still-a.png b=$T/still-b.png
	[ -n "${G4SITE_MOVING:-}" ] && { GDK_SCALE=1 $B/vmshot "$f" "$@"; exit; }      # (one meant to be moving: at once)
	GDK_SCALE=1 $B/vmshot $a "$@" || exit 1
	for n in 1 2 3 4 5 6 7 8; do
		sleep .5; GDK_SCALE=1 $B/vmshot $b "$@" || exit 1
		d=$(compare -metric AE $a $b null: 2>&1 | cut -d' ' -f1); mv -f $b $a
		awk -v d="$d" 'BEGIN { exit !(d ~ /^[0-9]/ && d + 0 < 400) }' && break
		[ $n = 8 ] && echo "still moving: ${f##*/}"
	done
	mv -f $a "$f" ;;
close)
	# (xdotool matches titles without regard to case: anchor them, or "Desktop" closes the shell's desktop.)
	for id in $(xdotool search --name "$2" 2>/dev/null); do xdotool windowclose $id 2>/dev/null || xdotool windowkill $id; done; echo closed ;;
shell)
	ours || { echo "not our screen"; exit 1; }
	[ -x $B/shell2/g4-shell ] || { echo "no shell built: shots.sh setup"; exit 1; }
	# A pretend root for System Settings (G4_SETTINGS_ROOT, for its shots only): the VM's own folders, but
	# G4 Linux's data (/usr/share/g4linux) this screen's, with Tasman's wallpapers (the VM has none, and the
	# build root's folder holds a personal build's).
	rm -rf "${T:?}/sysroot" && mkdir -p $T/sysroot/usr/share
	for d in /*; do case $d in /usr|/etc|/proc) ;; *) ln -s "$d" "$T/sysroot/${d#/}" ;; esac; done
	# (its release this tree's, and the computer a 12-inch PowerBook)
	mkdir -p $T/sysroot/etc/g4linux $T/sysroot/proc/device-tree
	for d in /etc/*; do case $d in /etc/os-release|/etc/g4linux) ;; *) ln -s "$d" "$T/sysroot/etc/${d#/etc/}" ;; esac; done
	cp $G4SITE_OS_RELEASE $T/sysroot/etc/
	printf 'PowerBook6,8\0' > $T/sysroot/proc/device-tree/model
	for d in cpuinfo meminfo uptime; do ln -s /proc/$d $T/sysroot/proc/$d; done
	for d in /usr/*; do [ "$d" = /usr/share ] || ln -s "$d" "$T/sysroot/usr/${d#/usr/}"; done
	for d in /usr/share/*; do ln -s "$d" "$T/sysroot/usr/share/${d#/usr/share/}"; done
	ln -s $T/data $T/sysroot/usr/share/g4linux; ln -s $T/Applications $T/sysroot/Applications
	mkdir -p $H/.config/g4linux
	echo "${2:-$T/data/wallpapers/large/aoraki-dusk.jpg}" > $H/.config/g4linux/wallpaper
	saved_stop shell $B/shell2/g4-shell; sleep .3
	# The Applications folder as a real system has it, for Launchpad: G4 Linux's own launchers
	# (branding's, and Help's in Utilities), then g4-applications-sync adding one for each
	# other program installed (the build root's launchers and this tree's apps; never the
	# VM's own), run from a copy pointed at this folder.
	rm -rf "${T:?}/Applications" "${T:?}/appsrc" && mkdir -p $T/Applications/Utilities $T/appsrc
	if [ -n "$DISC" ]; then
		# (the finished disc's own folder, but its installer, which an installed system hasn't got)
		cp -a $BR/Applications/. $T/Applications/; rm -f $T/Applications/*nstall*.desktop
	else
	cp $SRC/branding/desktop/applications/*.desktop $T/Applications/
	cp $SRC/branding/desktop/applications/Utilities/*.desktop "$SRC/help/Help Improve G4 Linux.desktop" $T/Applications/Utilities/
	# (Only G4 Linux's own programs: the few others the disc carries aren't built here.)
	for f in $T/share/applications/*.desktop; do
		case ${f##*/} in *nstall*) continue ;; esac     # (the live disc's installer: not on an installed Mac)
		[ -f "$f" ] && grep -q '^Exec=\(env [^ ]* \)*\(g4-run [a-z]* \)\?g4-' "$f" && ln -sf "$f" $T/appsrc/
	done
	sed -e "s|^APPS=.*|APPS=$T/Applications|" -e "s|^SRC=.*|SRC=$T/appsrc|" -e "s|^LIST=.*|LIST=$T/applications.list|" \
		$SRC/branding/system/g4-applications-sync > $T/g4-applications-sync
	rm -f $T/applications.list; sh $T/g4-applications-sync
	fi
	cd $H; G4_SHELL_TEST=1 G4_APPLICATIONS=$T/Applications setsid $B/shell2/g4-shell > $T/shell.log 2>&1 < /dev/null &
	echo $! > $T/shell.pid
	for _ in $(seq 1 40); do xdotool search --name '^dock$' >/dev/null 2>&1 && break; sleep .3; done
	sleep 2; saved_alive shell $B/shell2/g4-shell && echo "shell started" || { echo "shell died"; tail $T/shell.log; } ;;
wall)
	# A wallpaper at the screen's own 2x size on the root window (g4-shell sets its own at
	# 1x, which an X server at 2x tiles). ImageMagick's display sets it and exits 1.
	display -window root "${2:-$T/wall2x/aoraki-dusk.jpg}" 2>/dev/null; echo "wallpaper set" ;;
extents)
	id=$(wid "$2"); [ -n "$id" ] || id=$2; frame_extents $id ;;
x)
	shift; "$@" ;;
quit)
	runs_do stop "*"; rm -f $RUNS
	saved_stop shell $B/shell2/g4-shell
	saved_stop keychaind $B/keychain/g4-keychaind
	saved_stop settingsd $B/settings/g4-settingsd
	saved_stop wm $B/wm2x/g4-wm
	saved_stop xvfb Xvfb
	saved_stop bus dbus-daemon; rm -f $T/bus
	echo quit ;;
*)
	sed -n '3,20p' "$0" ;;
esac
