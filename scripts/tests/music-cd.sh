#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Importing CDs into Music never writes over songs that are there: two CDs nobody knows the names of, the same CD again,
# two of the same name. No drive and no screen needed (a tone stands for each disc). In each format there's an encoder for.
#   scripts/tests/music-cd.sh            (built with AddressSanitizer and UBSan)
set -eu
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$HERE/../../apps/music"
T="$(mktemp -d "${TMPDIR:-/var/tmp}/music-cd.XXXXXX")"
trap 'rm -rf "$T"' EXIT
PKGS="gtk+-3.0 gstreamer-1.0 gstreamer-pbutils-1.0 taglib_c json-glib-1.0 libsoup-3.0"
gcc -std=gnu11 -g -O1 -Wall -Wextra -fsanitize=address,undefined -I"$SRC" -o "$T/test" \
	"$HERE/music/cd-test.c" "$SRC/library.c" $(pkg-config --cflags --libs $PKGS)
export ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 DBUS_SESSION_BUS_ADDRESS=disabled:
bad=0 done=0
for f in vorbis:vorbisenc opus:opusenc flac:flacenc mp3:lamemp3enc; do
	gst-inspect-1.0 --exists "${f#*:}" || { echo "      (no ${f#*:} here)"; continue; }
	export HOME="$T/${f%:*}"
	export XDG_CONFIG_HOME="$HOME/.config" XDG_DATA_HOME="$HOME/.local/share" XDG_CACHE_HOME="$HOME/.cache"
	mkdir -p "$HOME/Music" "$XDG_CONFIG_HOME" "$XDG_DATA_HOME"
	timeout 300 "$T/test" "$HOME/Music" "${f%:*}" 2> "$T/err" || { bad=1; tail -30 "$T/err"; }
	done=$((done + 1))
done
[ $done -gt 0 ] || { echo "FAIL  no encoder at all"; bad=1; }
[ $bad = 0 ] && echo "music-cd: all passed"
exit $bad
