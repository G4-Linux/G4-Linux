#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Ejecting a CD from Music, with a pretend drive whose door udev has locked: it's unlocked first, the window goes on
# meanwhile, and if the disc stays in the drive that's said.
#   scripts/tests/music-eject.sh            (built with AddressSanitizer and UBSan)
set -eu
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$HERE/../../apps/music"
T="$(mktemp -d "${TMPDIR:-/var/tmp}/music-eject.XXXXXX")"
trap 'rm -rf "$T"' EXIT
PKGS="gtk+-3.0 gstreamer-1.0 gstreamer-pbutils-1.0 taglib_c json-glib-1.0 libsoup-3.0"
gcc -std=gnu11 -g -O1 -Wall -Wextra -fsanitize=address,undefined -I"$SRC" -o "$T/test" \
	"$HERE/music/eject-test.c" "$SRC/library.c" $(pkg-config --cflags --libs $PKGS)
export ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 DBUS_SESSION_BUS_ADDRESS=disabled: G4_MUSIC_CD=/dev/null
export HOME="$T" XDG_CONFIG_HOME="$T/.config" XDG_DATA_HOME="$T/.local/share" XDG_CACHE_HOME="$T/.cache" LC_ALL=C.UTF-8
timeout 60 "$T/test"
