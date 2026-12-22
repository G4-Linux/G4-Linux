#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Builds kernel-icache for the G4 and tries it once in qemu-ppc, only to see that its cases run: an emulator has no
# instruction cache to go stale, and qemu-ppc (one program, not a machine) can't do four of them (code written through
# another mapping or another process, READ_IMPLIES_EXEC). What counts is the same program on a real G4. In the VM:
#   scripts/tests/kernel-icache.sh FOLDER        leaves FOLDER/kernel-icache
set -eu
T=$(cd "$(dirname "$0")" && pwd); O=$(mkdir -p "$1" && cd "$1" && pwd)
X=${G4_CROSSROOT:-$HOME/work/crossroot-amd64}; W=$(sudo mktemp -d "$X/var/tmp/kernel-icache.XXXXXX"); sudo chmod 755 "$W"
sudo cp "$T/kernel-icache.c" "$W/"
sudo chroot "$X" /usr/bin/env -i PATH=/usr/bin:/bin nice -n 15 powerpc-unknown-linux-gnut64-gcc -O2 -mcpu=7450 -Wall -Wno-trampolines -static \
	-o "${W#"$X"}/kernel-icache" "${W#"$X"}/kernel-icache.c" 2>&1 | { grep -v 'executable stack\|NOTE: This behaviour' || true; }
cp "$W/kernel-icache" "$O/"; sudo rm -rf "${W:?}"
F=$(mktemp -d /var/tmp/kernel-icache.XXXXXX)
QEMU_CPU=7447a timeout 300 nice -n 15 qemu-ppc "$O/kernel-icache" 3 "$F" > "$O/kernel-icache.qemu" || true
rmdir "$F"
if grep FAIL "$O/kernel-icache.qemu" | grep -vE '^(two mappings, RW|old program:|a debugger|code through|FAILED)'; then echo "FAILED"; exit 1; fi
echo "built; $(grep -c ' ok$' "$O/kernel-icache.qemu") cases run in qemu-ppc"
