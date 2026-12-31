#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A card that was ejected leaves Files' sidebar, though the system goes on listing it until it's pulled out; put in again, it's back.
# With a simulated card (the kernel's scsi_debug, removable, two volumes) and the real udisks and gvfs. It loads that module, so only by hand,
# in the build VM itself, never on a computer with disks that matter:    scripts/tests/files-card.sh [VOLUMES.C]
set -u
cd "$(dirname "$0")/../.." || exit 2
V=${1:-apps/files/volumes.c}; T=$(mktemp -d /var/tmp/files-card.XXXXXX); n=
end() { [ -z "$n" ] || awk -v d="/dev/$n" 'index($1, d) == 1 { print $2 }' /proc/mounts | while read -r m; do sudo umount "$m"; done; sleep 1; [ ! -d /sys/module/scsi_debug ] || sudo modprobe -r scsi_debug; sudo rm -rf --one-file-system "${T:?}"; }
[ ! -d /sys/module/scsi_debug ] || { echo "scsi_debug is in use already"; exit 2; }
trap end EXIT
sed -n '/^#define PUT_AWAY /,/^static void on_mounted(/p' "$V" | sed '$d' > "$T/card.inc"
grep -q volume_put_away "$T/card.inc" || printf 'static void drive_put_away(GDrive *d) { (void)d; }\nstatic gboolean volume_put_away(GVolume *v) { (void)v; return FALSE; }\n' > "$T/card.inc"
gcc -std=gnu11 -Wall -Wextra -I"$T" -o "$T/card" scripts/tests/files-card.c $(pkg-config --cflags --libs gio-2.0) || exit 2
was=$(ls /sys/block); sudo modprobe scsi_debug removable=1 dev_size_mb=64 || exit 2; sleep 2
n=$(comm -13 <(echo "$was") <(ls /sys/block) | grep '^sd'); [ -n "$n" ] && [ "$(tr -d ' ' < "/sys/block/$n/device/model")" = scsi_debug ] || { echo "no simulated card"; n=; exit 2; }
printf 'label: dos\n,28M,6\n,,6\n' | sudo sfdisk -q "/dev/$n"; sleep 1
sudo mkfs.vfat -n CARDONE "/dev/${n}1" > /dev/null; sudo mkfs.vfat -n CARDTWO "/dev/${n}2" > /dev/null; sudo udevadm trigger --settle "/dev/${n}1" "/dev/${n}2"
h=$(readlink -f "/sys/block/$n/device" | grep -o 'host[0-9]*' | head -1)
sudo -n env HOME="$T" timeout 90 dbus-run-session -- "$T/card" "echo 1 > /sys/block/$n/device/delete" "echo '- - -' > /sys/class/scsi_host/$h/scan" 2>&1 | grep -v '^dbus-daemon'; exit "${PIPESTATUS[0]}"
