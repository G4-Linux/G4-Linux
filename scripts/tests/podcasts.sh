#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Podcasts, built with the address and undefined behaviour sanitizers and tried: its feed, notes and list readers with
# good, broken and damaged input; its asking and its library against a server that drips, never ends or sends on to
# https; then the app itself against a small server of made-up shows. In the VM:
#   bin/forge run scripts/tests/podcasts.sh [feeds|net|app]      (all; about six minutes)
set -eu
HERE=$(cd "$(dirname "$0")" && pwd); ROOT=$(cd "$HERE/../.." && pwd)
W=${PODCASTS_TEST_DIR:-$HOME/work/podcasts-test}; mkdir -p "$W"
F="-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer"
what=${1:-all}
case $what in all|feeds|net|app) ;; *) echo "feeds, net or app?" >&2; exit 2 ;; esac
if [ "$what" = all ] || [ "$what" = feeds ]; then
	nice gcc $F -fno-sanitize-recover=undefined -std=gnu11 -Wall -Wextra -I"$ROOT/apps/podcasts" "$HERE/podcasts/feed-test.c" \
		"$ROOT/apps/podcasts/feed.c" "$ROOT/apps/podcasts/notes.c" -o "$W/feed-test" \
		$(pkg-config --cflags --libs glib-2.0 libxml-2.0 json-glib-1.0) -lm
	nice "$W/feed-test" "${ROUNDS:-300}"
	# (without the sanitizers: it's the memory that's measured)
	nice gcc -O1 -g -std=gnu11 -Wall -Wextra -I"$ROOT/apps/podcasts" "$HERE/podcasts/art-test.c" "$ROOT/apps/podcasts/art.c" \
		-o "$W/art-test" $(pkg-config --cflags --libs gtk+-3.0 libpng) -lm
	rm -rf "$W/pictures"; python3 -I "$HERE/podcasts/art-pictures.py" "$W/pictures"
	nice "$W/art-test" "$W/pictures"
fi
if [ "$what" = all ] || [ "$what" = net ]; then
	N=$W/nettest; rm -rf "$N"; mkdir -p "$N"
	cp "$ROOT"/apps/podcasts/*.[ch] "$HERE/podcasts/net-test.c" "$HERE/podcasts/net-session.h" "$N"
	P="gtk+-3.0 libsoup-3.0 json-glib-1.0 sqlite3 libxml-2.0 libpng"
	C="$F -std=gnu11 -Wall -Wextra $(pkg-config --cflags $P)"
	for f in net-test store feed notes art; do nice gcc $C -c "$N/$f.c" -o "$N/$f.o"; done
	nice gcc $C -include "$N/net-session.h" -c "$N/net.c" -o "$N/net.o"
	nice gcc $C -DPATIENCE=2 -include "$N/net-session.h" -c "$N/net.c" -o "$N/net-hasty.o"
	for o in net net-hasty; do
		nice gcc $F "$N/net-test.o" "$N/$o.o" "$N/store.o" "$N/feed.o" "$N/notes.o" "$N/art.o" -o "$N/$o-test" $(pkg-config --libs $P) -lm
	done
	openssl req -x509 -newkey rsa:2048 -nodes -keyout "$N/k.pem" -out "$N/c.pem" -days 2 -subj /CN=localhost -addext "subjectAltName=DNS:localhost" 2> /dev/null
	python3 -I "$HERE/podcasts/net-server.py" "$N/port" "$N/c.pem" "$N/k.pem" & S=$!
	trap 'kill "$S" 2> /dev/null || true' EXIT
	for _ in $(seq 100); do [ -s "$N/port" ] && break; sleep .1; done
	bad=0
	for t in redirect slow hasty gone; do
		b=net; [ $t = hasty ] && b=net-hasty
		mkdir -p "$N/$t"
		env HOME="$N/$t" XDG_DATA_HOME="$N/$t/data" XDG_CACHE_HOME="$N/$t/cache" TEST_CERT="$N/c.pem" DBUS_SESSION_BUS_ADDRESS=disabled: \
			LC_ALL=C.UTF-8 ASAN_OPTIONS=detect_leaks=0 timeout 200 nice "$N/$b-test" "$(cat "$N/port")" $t || { bad=1; echo "FAIL  $t"; }
	done
	kill "$S" 2> /dev/null || true; trap - EXIT
	[ $bad = 0 ]
fi
if [ "$what" = all ] || [ "$what" = app ]; then
	rm -rf "$W/src"; cp -a "$ROOT/apps/podcasts" "$W/src"
	nice make -s -C "$W/src" clean
	nice make -s -j2 -C "$W/src" CFLAGS="$F" LDFLAGS="-fsanitize=address,undefined"
	bash "$HERE/podcasts/make-podcasts.sh" "$W/net" > /dev/null
	# (GTK and fontconfig keep things until the end that a leak check would count)
	ASAN_OPTIONS=detect_leaks=0 nice python3 -I "$HERE/podcasts/podcasts-app.py" "$W/src/g4-podcasts" "$W"
fi
