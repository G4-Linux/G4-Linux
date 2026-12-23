#!/bin/bash
# A contact sheet of feature captures, each at a quarter size with its name, to check them
# at a glance: out/site27/shots/grid/sheet-MODE.png. (Working copy: never on the page.)
. "$(dirname "$0")/repo.sh"
cd "$REPO/out/site27/shots"
mkdir -p grid
MODE=${1:-light}; shift
files=$(for n in "$@"; do [ -f detail/$n-$MODE.png ] && echo detail/$n-$MODE.png; done)
[ -n "$files" ] || files=$(ls detail/*-$MODE.png)
montage -label '%t' $files -resize 25% -geometry +6+6 -tile 5x -pointsize 16 -background '#ddd' grid/sheet-$MODE.png
identify grid/sheet-$MODE.png
