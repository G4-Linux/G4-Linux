#!/usr/bin/env bash
# Turn the icons' SVGs into PNGs. Runs in the VM (needs rsvg-convert).
# The SVGs (but Claude's and VLC's) are copies of the icons package's: overlay/g4linux/icons/files/g4
# (draw.py makes them; the rules are in STYLE.md there).
#   dock/   52 pixels, the Dock's size, with the margins the Mac's icons have
#   128/    for the menus and window lists
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"
mkdir -p dock 128
for f in *.svg; do
  n="${f%.svg}"
  # (G4 Linux's own have their margin in the drawing.)
  case $n in
    claude|vlc) rsvg-convert -w 47 -h 47 "$f" | convert - -background none -gravity center -extent 52x52 "dock/$n.png" ;;
    *) rsvg-convert -w 52 -h 52 "$f" -o "dock/$n.png" ;;
  esac
  rsvg-convert -w 128 -h 128 "$f" -o "128/$n.png"
done
# A sheet of them all, to look at.
mkdir -p ../../../out/screens/ui
montage 128/*.png -background '#7f8aa0' -geometry 96x96+10+10 -tile 7x ../../../out/screens/ui/icons.png
montage dock/*.png -background '#7f8aa0' -geometry 52x52+4+4 -tile 14x ../../../out/screens/ui/icons-dock.png
