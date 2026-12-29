#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Files says that a disk wasn't ejected only when it's still there. Its own code (cut out of apps/files/ops.c) with a make-believe
# disk, in the build VM: scripts/tests/files-eject.sh [OPS.C]      (another ops.c, an older one, to see it fail)
. "$(dirname "$0")/own-screen.sh"; own_folder files-eject; trap own_end EXIT
O=${1:-$OWN_ROOT/apps/files/ops.c}
{ awk '/^typedef struct \{$/ {b = ""} {b = b $0 "\n"} /^} Eject;/ {printf "%s", b}' "$O"; sed -n '/^static gboolean eject_failed(/,/^}/p; /^static void eject_done(/,/^}/p; /^void ops_eject_mount(/,/^}/p' "$O"; } > "$T/eject.inc"
grep -q ops_eject_mount "$T/eject.inc" || { echo "the code isn't there any more"; exit 2; }
gcc -std=gnu11 -Wall -I"$T" -o "$T/t" "$OWN_ROOT/scripts/tests/files-eject.c" $(pkg-config --cflags --libs gtk+-3.0) || exit 2
own_screen; "$T/t" 2> "$T/log"; r=$?; grep -m3 CRITICAL "$T/log" && r=1; exit $r
