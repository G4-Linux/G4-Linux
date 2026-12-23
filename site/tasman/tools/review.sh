#!/bin/bash
# After a reshoot, what to look over (working copies in out/site27/shots/grid, never on the page):
#   grid/app-*.png       each app capture at half size with a grid labelled in capture pixels,
#                        to set the hand-picked crop boxes in crops.json again where a layout moved
#   grid/crops-light.png every feature crop (Light, 1x) with its name, to check at a glance
#   bin/forge run site/tasman/tools/review.sh
T=$(cd "$(dirname "$0")" && pwd)
. "$T/repo.sh"
cd "$REPO/out/site27/shots"
mkdir -p grid
$T/grid.sh $(ls raw | sed -n 's/^\(app-[a-z]*-light\)\.png$/\1/p') > /dev/null
ls $T/../img/x-*-light-1x.* > /dev/null 2>&1 || exit 0
montage -label '%t' $T/../img/x-*-light-1x.* -geometry +6+6 -tile 6x -pointsize 13 -background '#ddd' grid/crops-light.png
identify grid/crops-light.png
