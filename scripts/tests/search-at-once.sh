#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Activity Monitor, Podcasts and Music: what's done right after a search's last letter ({activity,podcasts,music}-search-at-once.c). Homes and a screen of
# their own, no internet. Music needs ffmpeg. In the VM:
#   scripts/tests/search-at-once.sh [activity|podcasts|music...]     APPS=FOLDER: another source tree's apps
#   SANITIZE=1: with the address and undefined behaviour sanitizers
set -u
S=$(cd "$(dirname "$0")/../.." && pwd) W=$(mktemp -d /var/tmp/search-at-once.XXXXXX) || exit 1
X=
trap '[ -z "$X" ] || kill $X 2>/dev/null; wait 2>/dev/null; rm -rf "${W:?}"' EXIT
F=; [ -z "${SANITIZE:-}" ] || F="-fsanitize=address,undefined -fno-omit-frame-pointer"
export ASAN_OPTIONS=detect_leaks=0
Xvfb -displayfd 5 -screen 0 1100x700x24 -nolisten tcp -noreset 5> $W/display > /dev/null 2>&1 & X=$!
for _ in $(seq 900); do [ -s $W/display ] && break; sleep .1; done
export DISPLAY=:$(cat $W/display) GDK_BACKEND=x11 NO_AT_BRIDGE=1 LC_ALL=C.UTF-8 TZ=Pacific/Auckland GTK_USE_PORTAL=0
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME WAYLAND_DISPLAY DBUS_SESSION_BUS_ADDRESS LANGUAGE
[ $# -gt 0 ] || set -- activity podcasts music
pass=0 fail=0 n=0
for a; do
	cp -r "${APPS:-$S/apps}/$a" $W/$a && find $W/$a -name '*.o' -delete; cd $W/$a || exit 1
	case $a in
	activity) P="gtk+-3.0" D='-DACT_HELPER="/nowhere" -DACT_ALTIVEC="/nowhere"' O="cell.c inspect.c panels.c procs.c quit.c system.c altivec.c" ;;
	podcasts) P="gtk+-3.0 gstreamer-1.0 libsoup-3.0 libxml-2.0 json-glib-1.0 sqlite3 libpng x11" D= O="art.c feed.c list.c net.c notes.c player.c rows.c store.c window.c" ;;
	music) P="gtk+-3.0 gdk-x11-3.0 gstreamer-1.0 gstreamer-pbutils-1.0 gstreamer-tag-1.0 gstreamer-audio-1.0 taglib_c json-glib-1.0 libsoup-3.0 gl x11"
		D='-DMUSIC_DATADIR="/nowhere" -Wno-nonnull-compare -fno-sanitize=nonnull-attribute' O="library.c player.c panel.c grid.c pages.c views.c covers.c radio.c online.c tags.c cd.c mpris.c"
		O="$O $(echo visual/*.c)"; mkdir $W/songs; i=0
		for t in Alpha Bravo Charlie Delta; do i=$((i + 1)); ffmpeg -nostdin -loglevel error -f lavfi -i "sine=frequency=440:duration=1" -c:a libvorbis \
			-metadata title=$t -metadata artist=Someone -metadata album=First -metadata track=$i $W/songs/$i.ogg; done ;;
	*) echo "activity, podcasts or music?" >&2; exit 2 ;;
	esac
	C="cc -std=gnu11 -O1 -g -Wall -Wextra $F $D -I. -I$S/scripts/tests $(pkg-config --cflags $P)"
	M=; [ $a = music ] || { M=main-test.o; $C -Dmain=${a}_main -c -o $M main.c || { fail=$((fail + 1)); continue; }; }     # (Music's test takes in main.c itself)
	$C -o $W/$a-test $S/scripts/tests/$a-search-at-once.c $M $O $(pkg-config --libs $P) -lm || { fail=$((fail + 1)); continue; }
	mapfile -t cases < <(sed -n 's/^\tCASE("\(.*\)").*/\1/p' $S/scripts/tests/$a-search-at-once.c)
	for c in "${cases[@]}"; do
		n=$((n + 1)); H=$W/home$n; mkdir -p -m 700 $H/run; [ $a != music ] || cp -r $W/songs $H/Music
		for p in alphaproc bravoproc charlieproc; do cp /bin/sleep $H/$p; done
		HOME=$H XDG_RUNTIME_DIR=$H/run timeout -k 3 ${LIMIT:-60} unshare -Urnpf --kill-child --mount-proc \
			bash -c 'ip link set lo up; dbus-run-session -- "$@"' x $W/$a-test "$c" > $W/out 2> $W/err; r=$?
		odd=$(grep -aE "runtime error|AddressSanitizer|CRITICAL" $W/err | head -2 | cut -c1-200)
		[ $r -le 1 ] || odd="ended with $r ${odd:+($odd)}"
		if [ $r = 0 ] && [ -z "$odd" ]; then pass=$((pass + 1)); echo "ok   $c"; else fail=$((fail + 1)); echo "FAIL $c"; cat $W/out; [ -z "$odd" ] || echo "     $odd"; fi
		rm -rf "${H:?}"
	done
done
echo "At once after a search: $pass passed, $fail failed"
[ $fail = 0 ]
