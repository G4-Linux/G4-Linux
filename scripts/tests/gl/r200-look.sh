#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# On a real Radeon 7000 to 9200 Mac (Mac mini, iBook G4), logged in: what glxgears looks
# like drawn four ways, to find which part of the driver draws it wrong. Changes nothing;
# leaves one file, ~/r200-look.tar.gz, and sends nothing anywhere.
#   sh r200-look.sh
D=$(mktemp -d /var/tmp/r200-look.XXXXXX) || exit 1
O="$D/r200-look"; mkdir "$O"
{ uname -a; tr '\0' '\n' < /proc/device-tree/model 2>/dev/null; echo; glxinfo -B; xrandr; xdpyinfo | grep -E 'dimensions|depth of root'; } > "$O/about.txt" 2>&1
dmesg 2>/dev/null | grep -iE 'radeon|drm|agp' > "$O/dmesg.txt"
grep -iE 'radeon|EXA|DRI|tiling|flip' /var/log/Xorg.0.log > "$O/xorg.txt" 2>/dev/null
cat /etc/X11/xorg.conf.d/10-g4-graphics.conf > "$O/conf.txt" 2>/dev/null
look() {    # NAME, then VAR=value...
	n=$1; shift
	echo "$n"
	env "$@" glxgears -geometry 300x300+80+80 > "$O/$n.txt" 2>&1 & p=$!
	sleep 6
	for i in 1 2; do scrot "$O/$n-$i.png" 2>/dev/null; sleep 1; done
	kill $p 2>/dev/null; wait $p 2>/dev/null
}
look 1-as-it-is RADEON_DEBUG=dma,fall       # and whether the chip runs far behind (the "leak")
look 2-no-tcl R200_NO_TCL=1                 # the processor turns and lights the shapes
look 3-software-triangles R200_NO_RAST=1    # the processor draws them, into the chip's buffers
look 4-all-software __GLX_VENDOR_LIBRARY_NAME=mesa LIBGL_ALWAYS_SOFTWARE=1   # how it should look
tar -C "$D" -czf "$HOME/r200-look.tar.gz" r200-look && echo "Saved: $HOME/r200-look.tar.gz"
rm -rf "$D"
