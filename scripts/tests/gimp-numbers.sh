#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Numbers that GIMP read wrongly on a big-endian processor, in the emulated G4: whole numbers in its own
# settings (so JPEG and Photoshop's PSD couldn't be saved), PSD's lengths, a TIFF's preview, the sizes
# of an OTB picture. Each fails without its patch in forge/portage/patches/media-gfx/gimp; a PNG, a
# map's coordinates and an OTB with sizes of two bytes were right all along, and have to stay so.
# Needs GIMP in the build root.
#
#   bin/forge run scripts/tests/gimp-numbers.sh
set -u
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
. "$ROOT/forge/lib.sh"
in_chroot "$BR" "command -v gimp-console" > /dev/null || { echo "SKIPPED, nothing tested: no GIMP in the build root"; exit 77; }
OURS="$BR/var/tmp/g4-gimp-numbers.$$"; IN="${OURS#"$BR"}"
sudo mkdir -p "$OURS"; sudo chown "$(id -u)" "$OURS"; trap 'sudo rm -rf "$OURS"' EXIT
wrong=0
cp "$ROOT/scripts/tests/gimp/settings.c" "$ROOT/scripts/tests/gimp-numbers.py" "$OURS/"
in_chroot "$BR" "cd $IN && gcc -O1 -w -std=gnu11 -o settings settings.c \$(pkg-config --cflags --libs gimp-3.0 gegl-0.4 cairo gdk-pixbuf-2.0) -lgimpconfig-3.0 && HOME=$IN GIO_USE_VFS=local timeout 90 ./settings" > "$OURS/settings.log" 2>&1 < /dev/null
if said=$(grep -E '^[0-9]+ right, 0 wrong$' "$OURS/settings.log"); then echo "ok    GIMP's settings, read and written: $said"
else wrong=1; echo "FAIL  GIMP's settings, read and written:"; grep -E '^WRONG|right,|rror:' "$OURS/settings.log" | head -20 | sed 's/^/      /'; fi
in_chroot "$BR" "cd $IN && python3 -I gimp-numbers.py make $IN" < /dev/null
# (Without GVFS_DISABLE_FUSE, a file system of its own appears in its home and holds everything up.)
in_chroot "$BR" "cd $IN && export HOME=$IN XDG_RUNTIME_DIR=$IN GVFS_DISABLE_FUSE=1 GIO_USE_VFS=local NO_AT_BRIDGE=1 G_MESSAGES_DEBUG=all; ulimit -c 0; timeout -s KILL 400 dbus-run-session -- gimp-console -i --batch-interpreter=plug-in-script-fu-eval -b '(load \"$IN/jobs.scm\")' -b '(gimp-quit 0)'" > "$OURS/log" 2>&1 < /dev/null
python3 -I "$ROOT/scripts/tests/gimp-numbers.py" check "$OURS" || wrong=1
[ -z "${G4_KEEP:-}" ] || { mkdir -p "$G4_KEEP"; cp "$OURS"/*.* "$OURS/log" "$G4_KEEP/"; }
exit $wrong
