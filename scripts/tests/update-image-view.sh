#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A part of update-image.sh: update-image-view.sh NAME=LAYER:LAYER... -- CMD...: stand-in Macs, read only, as folders NAME for CMD alone (as root).
if [ -z "${OWN_VIEW:-}" ]; then exec sudo unshare --mount --propagation slave env PATH="$PATH" OWN_VIEW=1 bash "$0" "$@"; fi
I=/mnt; mount -t tmpfs none "$I" || exit 2
while [ "$1" != -- ]; do mkdir "$I/${1%%=*}"; mount -t overlay overlay -o "ro,lowerdir=${1#*=}" "$I/${1%%=*}" || exit 2; shift; done
shift; cd "$I" && exec "$@"
