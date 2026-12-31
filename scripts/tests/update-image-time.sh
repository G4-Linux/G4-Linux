#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# How long an update as one image takes on a real Mac (installer/g4-update-image).
#
# The Mac stays as it is: the image is made here, of packages that are installed (those that update 22 brought, but for the kernel), and put in place over
# themselves, with everything that belongs to it: each file is checked, written anew, flushed to the disk and takes the old one's place, and
# the system's lists are made again. Afterwards each file is compared with what it was. A power cut on the way is finished at the next run of this.
# From another machine, from the top of the source tree (it needs root, some 200 MB on the disk and a few minutes):
#   tar cf - forge/update-image.py installer/g4-update-image scripts/tests/update-image-{break.py,time.sh} | ssh root@MAC 'd=$(mktemp -d /var/tmp/image.XXXXXX) && cd "$d" && tar xf - && bash scripts/tests/update-image-time.sh'
#   PACKAGES="net-libs/webkit-gtk media-libs/mesa": others than those
set -uo pipefail
cd "$(dirname "$(readlink -f "$0")")/../.." || exit 2
[ "$(id -u)" = 0 ] && [ -d /var/db/pkg/g4linux ] || { echo "on a Mac with G4 Linux, as root" >&2; exit 2; }
PACKAGES="${PACKAGES:-g4linux/branding g4linux/browser g4linux/diskutil g4linux/dm g4linux/files g4linux/guide g4linux/mail g4linux/settings g4linux/shell g4linux/today g4linux/wm media-libs/mesa x11-drivers/xf86-video-nouveau}"
tool="$PWD/installer/g4-update-image"; u=$(cat /etc/g4linux/revision); W="$PWD/work"; mkdir -p "$W"
"$tool" finish || exit 1
files() {
  local p f
  for p in $PACKAGES; do for f in /var/db/pkg/"$p"-[0-9]*/CONTENTS; do sed -n -e 's/^obj \(.*\) [0-9a-f]\{32\} [0-9]*$/\1/p' -e 's/^sym \(.*\) -> .*/\1/p' "$f"; done; done |
    grep -vE 'immodules\.cache$|gschemas\.compiled$' | sort -u | while IFS= read -r f; do printf '%s %s %s\n' "$(stat -c '%f %u %g %Y %h' "$f")" "$([ -L "$f" ] && readlink "$f" || md5sum < "$f")" "$f"; done
}
echo "Making the image ($(cat /proc/device-tree/model 2>/dev/null | tr -d '\0'), $(uname -r), update $u)..."
files > "$W/before"
# shellcheck disable=SC2086
python3 -B forge/update-image.py / / "$W" --release 0 --revision "$u" --from "$u" --flavour up --level 3 --again $PACKAGES || exit 1
n="$W/image-0-u$u-from-u$u-up"
sync; [ -n "${KEEP_CACHE:-}" ] || echo 3 > /proc/sys/vm/drop_caches; sleep 2   # (KEEP_CACHE=1: where the memory is not one Mac's own)
echo "Putting it in place, with nothing of it in memory..."
s=$(date +%s.%N)
python3 -B scripts/tests/update-image-break.py "$tool" times apply "$n.list" "$n.data" /dev/null; rc=$?
e=$(date +%s.%N)
awk "BEGIN { printf \"IN ALL: %.1f s (it ended with $rc)\\n\", $e - $s }"
files > "$W/after"
if cmp -s "$W/before" "$W/after"; then echo "The same afterwards: $(wc -l < "$W/after") files, each one's contents, mode, owner and time."; else echo "DIFFERENT afterwards:"; diff "$W/before" "$W/after" | head -n 20; fi
# What a real update has beside this (nothing is changed by these).
now() { date +%s.%N; }
took() { awk "BEGIN { printf \"%7.1f s  $1\\n\", $3 - $2 }"; }
echo "Not counted, as it's for a real update only:"
i=$(ls -t /var/lib/g4linux/packages/*/Packages 2>/dev/null | head -n 1)
[ -z "$i" ] || { s=$(now); python3 /usr/libexec/g4linux/g4-update-needs "$i" > /dev/null; took "what Portage would install here (g4-update-needs)" "$s" "$(now)"; }
s=$(now); depmod -n "$(uname -r)" > /dev/null; took "with a new kernel, its modules' list" "$s" "$(now)"
s=$(now); grub-mkconfig > /dev/null 2>&1; took "and GRUB's menu" "$s" "$(now)"
echo "         (and g4-setup --update, which comes after an update by Portage too)"
[ "$rc" = 0 ] && rm -rf "${W:?}"
exit "$rc"
