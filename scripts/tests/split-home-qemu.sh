#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A disk just over and just under 128 GiB in the emulated G4, whose disk controller is the older
# Macs' (KeyLargo's, pata-macio): the installer from the CD puts /home on its own only on the bigger
# one; the bigger one then starts by itself, and its files are where they should be.
#   bin/forge run scripts/tests/split-home-qemu.sh out/g4linux.iso       (about three hours)
# The disks are sparse files, one at a time: an installed one takes 4 to 5 GB of the VM's.
{
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"; . "$ROOT/forge/lib.sh"
iso=${1:?the CD image}; fail=0; logs="$ROOT/out/logs"; mkdir -p "$logs" "$WORK/tmp"
W=$(mktemp -d "$WORK/tmp/split-home.XXXXXX"); lo=""; M=""
let_go() { [ -z "$M" ] || { sudo umount "$M" 2>/dev/null; rmdir "$M"; M=""; }; [ -z "$lo" ] || { sudo losetup -d "$lo"; lo=""; }; }
trap 'let_go; rm -r "${W:?}"' EXIT
check() { local what=$1; shift; if "$@" > /dev/null 2>&1; then echo "ok    $what"; else echo "FAIL  $what"; fail=1; fi; }
room() { [ "$(df -PB1G "$W" | awk 'NR == 2 { print $4 }')" -ge "$1" ] || { echo "under $1 GB free in the VM: stopping"; exit 3; }; }
place() { read -r off size < <(python3 "$ROOT/scripts/tests/apm-partition.py" "$1" "$2" 2>/dev/null); }
look() {   # look DISK PARTITION: mounted read-only at $M
	off=""; place "$1" "$2"; [ -n "$off" ] || return 1
	M=$(mktemp -d "$W/m.XXXX"); lo=$(sudo losetup -f --show -r -o "$off" --sizelimit "$size" "$1"); sudo mount -r -o noload "$lo" "$M"
}
line=$((131072 * 1048576))

room 8; d="$W/under.img"; truncate -s 131000M "$d"
"$ROOT/scripts/qemu-cd.sh" --check --iso "$iso" --direct --append "g4linux.install=auto" --disk "$d" \
	--until "g4-install: +[1-7][0-9]%" --minutes 60 > "$logs/split-home-under.log" 2>&1
check "just under: the installer got to copying" grep -q "^== PASS" "$logs/split-home-under.log"
off=""; place "$d" g4linux; check "just under: the system's partition takes the disk" [ "${size:-0}" -gt $((130000 * 1048576)) ]
off=""; place "$d" g4home; check "just under: no /home partition" [ -z "$off" ]
rm -f "$d"

room 9; d="$W/over.img"; truncate -s 131200M "$d"
"$ROOT/scripts/qemu-cd.sh" --check --iso "$iso" --direct --append "g4linux.install=auto" --disk "$d" \
	--minutes 240 > "$logs/split-home-over-install.log" 2>&1
check "just over: installed" grep -q "g4-install: finished" "$logs/split-home-over-install.log"
off=""; place "$d" g4linux; check "just over: the whole system is below 128 GiB" [ -n "$off" -a $((${off:-0} + ${size:-0})) -le $line ]
off=""; place "$d" g4home; check "just over: a /home partition" [ -n "$off" ]
check "the boot partition is as a Mac's firmware needs it" "$ROOT/scripts/tests/check-bootstrap.sh" "$d"
[ $fail = 0 ] || exit 1
"$ROOT/scripts/qemu-cd.sh" --check --from-disk --disk "$d" --minutes 20 --login g4linux --after 10 > "$logs/split-home-over-start.log" 2>&1
check "it starts by itself" [ -z "$(grep -E '^== (FAILED|EXITED)' "$logs/split-home-over-start.log")" ]
if look "$d" g4home; then
	id=$(sudo blkid -s UUID -o value "$lo")
	check "the person's folder is on /home's partition" sudo test -d "$M/g4linux"
	# (Made by the desktop as it starts: it was /home, mounted, that the session wrote to.)
	check "and the session wrote its settings there" sudo test -d "$M/g4linux/.config"
	let_go
	look "$d" g4linux && check "fstab mounts it by its UUID" sudo grep -q "^UUID=$id[[:space:]]*/home[[:space:]]" "$M/etc/fstab"
	check "nothing of theirs is on the system's partition" [ -z "$(sudo ls -A "$M/home" 2>/dev/null)" ]
	check "logging in reached the desktop" sudo grep -aq " logged in (session" "$M/var/log/g4-dm.log"
	let_go
else check "/home's partition can be read" false; fi
exit $fail
}
