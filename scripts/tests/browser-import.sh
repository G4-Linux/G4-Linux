#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# "Import bookmarks…": how the Browser reads the file that other browsers export (browser/bookmarks-file.h) and the icons in it (browser/iconpng.h),
# good ones and broken ones, with the compiler watching for every byte read or written where it shouldn't be. In the build VM; a few seconds.
. "$(dirname "$0")/own-screen.sh"; own_folder browser-import; trap own_end EXIT
gcc -std=gnu11 -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined -I"$OWN_ROOT/browser" -o "$T/t" "$OWN_ROOT/scripts/tests/browser-import.c" $(pkg-config --cflags --libs gio-2.0 cairo) || exit 2
G_DEBUG=fatal-criticals "$T/t"
