#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# What the App Store's Open button may run, when its list comes from the website.
#   bin/forge run scripts/tests/store-open.sh     (in the VM; or anywhere with GLib)
set -u
S=$(cd "$(dirname "$0")/../.." && pwd); T=$(mktemp -d /var/tmp/store-open.XXXX); trap 'rm -rf "$T"' EXIT
mkdir -p "$T/db/games-new/bird-1.2"
printf 'dir /usr/bin\nobj /usr/bin/bird 0123 1\nsym /usr/bin/bird-link -> bird 1\nobj /usr/libexec/helper 0123 1\n' > "$T/db/games-new/bird-1.2/CONTENTS"
gcc -g -Wall -Wextra -fsanitize=address,undefined -I"$S/shell" -o "$T/t" "$S/scripts/tests/store-open.c" $(pkg-config --cflags --libs glib-2.0) || exit 1
ASAN_OPTIONS=detect_leaks=0 "$T/t" "$T/db"
