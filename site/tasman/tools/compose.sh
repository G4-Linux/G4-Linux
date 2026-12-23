#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Pictures made from two real screenshots, in the forge VM (ImageMagick):
#   appearance: one Files window, its left half in Light and its right half in Dark,
#               from out/site27/shots/raw/app-files-{light,dark}.png (taken at the same size).
set -eu
. "$(dirname "$0")/repo.sh"
cd "${G4SITE_OUT:-$REPO/out/site27/shots/raw}"
W=$(identify -format %w app-files-light.png); H=$(identify -format %h app-files-light.png)
L=$((W / 2))
X=${G4SITE_TMP:-$HOME/work/site27/s1}
convert app-files-light.png -crop ${L}x${H}+0+0 +repage $X/al.png
convert app-files-dark.png -crop $((W - L))x${H}+${L}+0 +repage $X/ar.png
convert $X/al.png $X/ar.png +append +repage appearance-light.png
echo "appearance-light.png ${W}x${H}"
