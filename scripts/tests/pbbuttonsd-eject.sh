#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The keyboard's eject key (pbbuttonsd, with our patches): it opens a drive whose door udev has locked, and pbbuttonsd
# goes on while the tray moves. Its own source (module_cdrom.c), with a pretend drive and without the rest of it.
#   scripts/tests/pbbuttonsd-eject.sh
set -eu
HERE="$(cd "$(dirname "$0")" && pwd)"
O="$HERE/../../overlay/app-laptop/pbbuttonsd"
TAR=$(ls "$HOME"/work/distfiles/pbbuttonsd-0.8.1a.tar.gz 2>/dev/null) || { echo "couldn't run: no pbbuttonsd-0.8.1a.tar.gz in ~/work/distfiles"; exit 2; }
T="$(mktemp -d "${TMPDIR:-/var/tmp}/pbbuttonsd-eject.XXXXXX")"
trap 'rm -rf "$T"' EXIT
tar -C "$T" -xf "$TAR"
cd "$T/pbbuttonsd-0.8.1a"
# The ebuild's own list, in its order.
for p in $(sed -n '/^PATCHES=(/,/^)/s|.*"${FILESDIR}"/||p' "$O"/pbbuttonsd-*.ebuild | sed 's/${PN}/pbbuttonsd/; s/${P}/pbbuttonsd-0.8.1a/'); do
	patch -s -p1 < "$O/files/$p" || { echo "FAIL  $p doesn't go on"; exit 1; }
done
echo "PASS  all the ebuild's patches go on"
# (What the key doesn't use, the settings and the messages, isn't there.)
gcc -std=gnu11 -g -O1 -w -no-pie -Wl,--unresolved-symbols=ignore-all -Isrc -Ilibpbbipc -o "$T/test" \
	"$HERE/pbbuttonsd/eject-test.c" libpbbipc/pbb_list.c $(pkg-config --cflags --libs glib-2.0)
timeout 60 "$T/test" "$T/log"
