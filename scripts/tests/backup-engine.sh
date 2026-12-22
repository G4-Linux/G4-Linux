#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Builds g4-backup's test engine and runs scripts/tests/backup-engine.py as root, on loop files in /var/tmp only.
#   bin/forge run scripts/tests/backup-engine.sh [--sanitize] [TEST...]
# Its folder (G4B_DIR) goes when everything has passed, unless it was there before or G4B_KEEP is set.
set -eu
here="$(cd "$(dirname "$0")/../.." && pwd)"
T="${G4B_DIR:-/var/tmp/g4-backup-test}"
flags="-O2 -g"
if [ "${1:-}" = --sanitize ]; then shift; flags="-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer"; export G4B_HOLE_MB="${G4B_HOLE_MB:-600}"; fi
[ -e "$T" ] || ours=1          # (only a folder this run has made is removed at the end, and only if all passed)
sudo mkdir -p "$T/build" && sudo chown "$(id -u)" "$T" "$T/build"
rsync -a --delete --exclude='*.o' --exclude=g4-backup-test "$here/apps/backups/" "$T/build/"
# G4B_BUILT: an engine built elsewhere for the same folders (a PowerPC one, run by qemu-user) in place of this machine's
[ -n "${G4B_BUILT:-}" ] && { cp "$G4B_BUILT" "$T/build/g4-backup-test"; built=1; }
[ -n "${built:-}" ] || nice make -s -B -C "$T/build" test-engine TEST_ROOT="$T/root" CFLAGS="$flags"
sudo env G4B_DIR="$T" G4B_ENGINE="$T/build/g4-backup-test" G4B_SEED="${G4B_SEED:-$RANDOM}" \
	G4B_OTHER="${G4B_OTHER:-}" G4B_OLDER="${G4B_OLDER:-}" G4B_HOLE_MB="${G4B_HOLE_MB:-5000}" G4B_KILLS="${G4B_KILLS:-25}" G4B_UNPLUGS="${G4B_UNPLUGS:-12}" \
	G4B_CUTS="${G4B_CUTS:-12}" G4B_MANY="${G4B_MANY:-6000}" G4B_BIG="${G4B_BIG:-200}" nice unshare -m --propagation private python3 "$here/scripts/tests/backup-engine.py" "$@"
[ -z "${ours:-}" ] || [ -n "${G4B_KEEP:-}" ] || sudo rm -rf --one-file-system "${T:?}"
