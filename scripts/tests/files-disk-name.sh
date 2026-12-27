#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# What Files calls the disk G4 Linux is on: "G4 Linux" if it has the installer's label (g4linux), its own name if somebody gave it
# one, spaces and all. In private mounts, where that disk has whichever label the test gives it. In the build VM:
#   scripts/tests/files-disk-name.sh
set -u
cd "$(dirname "$0")/../.." || exit 2
[ -n "${INSIDE:-}" ] || exec env INSIDE=1 unshare --user --map-root-user --mount bash "$0"
T=$(mktemp -d); trap 'rm -rf "${T:?}"' EXIT; bad=0
D=$(readlink -f "$(awk '$2 == "/" && $1 ~ "^/dev/" { print $1 }' /proc/self/mounts | tail -1)") && [ -b "$D" ] || { echo "no disk behind / here"; exit 2; }
{ printf '#include <gio/gio.h>\n#include <stdlib.h>\n#include <string.h>\n#define _(s) s\n'; sed -n '/^char \*disk_root_name(void)$/,/^}/p' apps/files/window.c
  echo 'int main(void) { g_print("%s\n", disk_root_name()); g_print("%s\n", disk_root_name()); return 0; }'; } > "$T/name.c"
gcc -Wall -Wextra -Werror -fsanitize=address -o "$T/name" "$T/name.c" $(pkg-config --cflags --libs gio-2.0) || exit 1
mount -t tmpfs none /dev/disk/by-label || exit 2
is() { # LABEL (as udev writes it) NAME
	local got; rm -f /dev/disk/by-label/*; ln -s /dev/null /dev/disk/by-label/another; [ -z "$1" ] || ln -s "$D" "/dev/disk/by-label/$1"
	got=$(ASAN_OPTIONS=detect_leaks=0 "$T/name" | uniq); [ "$got" = "$2" ] && echo "ok   ${1:-(no label)}: $got" || { echo "FAIL ${1:-(no label)}: $got, not $2"; bad=1; }
}
is g4linux "G4 Linux"; is 'My\x20Mac' "My Mac"; is g4linux2 g4linux2; is "" "G4 Linux HD"
exit $bad
