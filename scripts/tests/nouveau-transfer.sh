#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The NVIDIA driver's transfer buffers, used again once the card has finished with them (in the forge VM): no picture on its way
# may be drawn over, no more buffers kept than meant, and all given back. The code comes out of the driver's own source with
# our patches on it; a stand-in plays libdrm, the kernel and the card (nouveau-transfer.c). No graphics chip is used.
#   scripts/tests/nouveau-transfer.sh [xf86-video-nouveau-1.0.18.tar.xz]
cd "$(dirname "$0")/../.."
TAR=${1:-$HOME/work/buildroot-ppc/var/cache/distfiles/xf86-video-nouveau-1.0.18.tar.xz}
T=$(mktemp -d /var/tmp/nouveau-transfer.XXXXXX); trap 'rm -rf "$T"' EXIT
tar xf "$TAR" -C $T || exit 2
for p in forge/portage/patches/x11-drivers/xf86-video-nouveau/*.patch; do
	patch -s -d $T/xf86-video-nouveau-1.0.18 -p1 < "$p" || { echo "FAIL: $p doesn't apply"; exit 1; }
done
sed -n '/^#define NOUVEAU_TRANSFER_MS/,/^nouveau_exa_download_from_screen/p' $T/xf86-video-nouveau-1.0.18/src/nouveau_exa.c | head -n -2 > $T/scratch.inc
F="-std=gnu11 -O1 -g -Wall -fsanitize=address,undefined -I$T"
gcc $F -o $T/t scripts/tests/nouveau-transfer.c && gcc $F -DREAD_ONLY -o $T/wrong scripts/tests/nouveau-transfer.c || exit 2
$T/t; r=$?
if $T/wrong > $T/log; then echo "FAIL: asked for reading only, nothing was noticed"; r=1; else echo "ok: asked the wrong way it's noticed: $(grep FAIL $T/log | head -1)"; fi
exit $r
