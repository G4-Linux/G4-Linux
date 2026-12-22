#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Podcasts, built with the address and undefined behaviour sanitizers and tried: its feed, notes and list readers with
# good, broken and damaged input, then the app itself against a small server of made-up shows. In the VM:
#   bin/forge run scripts/tests/podcasts.sh [feeds|app]      (both; about five minutes)
set -eu
HERE=$(cd "$(dirname "$0")" && pwd); ROOT=$(cd "$HERE/../.." && pwd)
W=${PODCASTS_TEST_DIR:-$HOME/work/podcasts-test}; mkdir -p "$W"
F="-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer"
what=${1:-both}
if [ "$what" != app ]; then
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
if [ "$what" != feeds ]; then
	rm -rf "$W/src"; cp -a "$ROOT/apps/podcasts" "$W/src"
	nice make -s -C "$W/src" clean
	nice make -s -j2 -C "$W/src" CFLAGS="$F" LDFLAGS="-fsanitize=address,undefined"
	bash "$HERE/podcasts/make-podcasts.sh" "$W/net" > /dev/null
	# (GTK and fontconfig keep things until the end that a leak check would count)
	ASAN_OPTIONS=detect_leaks=0 nice python3 -I "$HERE/podcasts/podcasts-app.py" "$W/src/g4-podcasts" "$W"
fi
