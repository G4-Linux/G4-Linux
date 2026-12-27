#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Portage, as the image has it, with forge/portage/patches/sys-apps/portage: unpacking a package
# refuses all that Gentoo's refuses and writes the same, and its work per file doesn't grow with
# the package. portage-unpack.py says how; Portage's own tests for hostile archives run too.
# All of it in a folder of its own, as its own root: nothing else is touched.
#   bin/forge run scripts/tests/portage-unpack.sh [ARCHIVES]
set -u
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
. "$ROOT/forge/lib.sh"
I="${G4_IMAGE:-$WORK/image-root}"; W=$(mktemp -d /var/tmp/portage-unpack.XXXX); fails=0
trap 'chmod -R u+rwx "$W"; rm -rf "$W"' EXIT
py=$(ls -d "$I"/usr/lib/python3.*/site-packages/portage | head -n 1)
mkdir "$W/ours" "$W/gentoo" "$W/tmp"; cp -a "$py" "${py%/portage}/_emerge" "$W/ours/"; cp -a "$W/ours/." "$W/gentoo/"
P=$(ls "$ROOT"/forge/portage/patches/sys-apps/portage/*-gpkg-*.patch)
if grep -q "_real_dirs" "$W/ours/portage/gpkg.py"; then echo "(the image's Portage has the patch already)"; at=gentoo; how=-R; else at=ours; how=-N; fi
patch -d "$W/$at" $how -p2 -s < "$P" || { echo "FAIL the patch doesn't fit this Portage"; exit 1; }
export TMPDIR=$W/tmp PYTHONPATH=$W/ours PYTHONDONTWRITEBYTECODE=1
unshare -r python3 "$ROOT/scripts/tests/portage-unpack.py" "$W/ours/portage/gpkg.py" "$W/gentoo/portage/gpkg.py" "$@" || fails=1
if [ -f "$W/ours/portage/tests/gpkg/test_gpkg_hostile.py" ]; then
  if (cd "$W/tmp" && unshare -r python3 -m unittest portage.tests.gpkg.test_gpkg_hostile) > "$W/own.log" 2>&1 && grep -q "^Ran [1-9]" "$W/own.log"
  then echo "PASS Portage's own tests for hostile archives ($(grep '^Ran' "$W/own.log"))"; else echo "FAIL Portage's own tests for hostile archives"; tail -20 "$W/own.log"; fails=1; fi
else echo "(this image's Portage comes without its own tests)"; fi
exit $fails
