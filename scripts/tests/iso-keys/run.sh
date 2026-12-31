#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The key left of 1 and the one beside the left Shift on ISO keyboards (kernel/patches/linux/0130): the drivers themselves, fed
# with the codes that each keyboard of a G4 sends for the two, tell which key was pressed. Without the patch the PowerBooks of
# 2005 have to be wrong, or this shows nothing.
#   scripts/tests/iso-keys/run.sh [LINUX-SOURCE]        (default: the forge's; patched with 0130 or not: both are tried)
set -u
here=$(cd "$(dirname "$0")" && pwd); root=$here/../../..; . "$root/kernel/kernel.env"
K=${1:-$HOME/work/src/linux-$KERNEL_VERSION} p=$(echo "$root"/kernel/patches/linux/0130-*.patch) bad=0
[ -f "$K/drivers/hid/hid-apple.c" ] || { echo "no Linux $KERNEL_VERSION in $K"; exit 77; }
T=$(mktemp -d "${TMPDIR:-/tmp}/iso-keys.XXXXXX") || exit 2; trap 'rm -r "${T:?}"' EXIT
mkdir -p "$T"/{before,after}/drivers/hid "$T/adb"
for t in before after; do cp "$K/drivers/hid/hid-apple.c" "$T/$t/drivers/hid/"; done
if patch -d "$T/after" -p1 -s --dry-run < "$p" > /dev/null; then patch -d "$T/after" -p1 -s < "$p" || exit 2
else patch -d "$T/before" -p1 -s -R < "$p" || { echo "FAIL 0130 doesn't go onto this Linux"; exit 1; }; fi
# From the driver: its tables, what it does with a key, and the keyboards it knows; and the input layer's keys and Apple's numbers
for t in before after; do
	D=$T/$t; f=$D/drivers/hid/hid-apple.c
	{ sed -n '/^#define APPLE_RDESC_JIS/,/^static int apple_event(/p' "$f" | sed '$d'; sed -n '/^static const struct hid_device_id apple_devices/,/^};/p' "$f"; } > "$D/driver.c"
	sed -n '/^static const unsigned char hid_keyboard\[256\]/,/^};/p' "$K/drivers/hid/hid-input.c" > "$D/keys.h"
	grep -E '^#define USB_(VENDOR|DEVICE)_ID_APPLE|^#define (USB|BT|SPI)_[A-Z]*_ID_APPLE' "$K/drivers/hid/hid-ids.h" > "$D/ids.h"; cp "$here/usb.c" "$D/"
	gcc -g -fsanitize=undefined,address -fno-sanitize-recover=all -Wall -Wno-unused -o "$D/usb" "$D/usb.c" || exit 2
done
cp "$here/adb.c" "$here/../adb-trackpad/pretend.h" "$T/adb/"; sed -e '/^#include/d' "$K/drivers/macintosh/adbhid.c" > "$T/adb/driver.c"
gcc -g -fsanitize=undefined,address -fno-sanitize-recover=all -Wall -Wno-unused -Wno-format-truncation -o "$T/adb/adb" "$T/adb/adb.c" || exit 2
echo "== without 0130"; "$T/before/usb" before || bad=1
echo "== with it"; "$T/after/usb" || bad=1
echo "== ADB, as it is"; "$T/adb/adb" || bad=1
exit $bad
