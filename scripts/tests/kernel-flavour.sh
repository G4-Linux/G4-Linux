#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# installer/g4-kernel-flavour on pretend Macs: Open Firmware device trees with one and two
# processors (as a 12-inch PowerBook's and a dual Power Mac G4's /cpus look), a /boot
# with kernels of both flavours, a system on a FireWire disk, and the world file Software Update
# keeps. Runs anywhere:
#   scripts/tests/kernel-flavour.sh
set -u
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
F="$ROOT/installer/g4-kernel-flavour"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
fail=0
check() {   # name expected actual
	if [ "$2" = "$3" ]; then echo "ok    $1"; else echo "FAIL  $1: wanted '$2', got '$3'"; fail=1; fi
}

# A device tree with N processors (and the properties /cpus has besides its nodes).
tree() {
	local d="$T/dt$1" i
	mkdir -p "$d/cpus"
	printf 'cpus\0' > "$d/cpus/name"
	printf '\0\0\0\1' > "$d/cpus/#address-cells"
	for i in $(seq 0 $(($1 - 1))); do
		mkdir -p "$d/cpus/PowerPC,G4@$i"
		printf 'cpu\0' > "$d/cpus/PowerPC,G4@$i/device_type"
		printf 'PowerPC,G4\0' > "$d/cpus/PowerPC,G4@$i/name"
	done
	# Something else under /cpus that isn't a processor (an L2 cache node on some Macs).
	mkdir -p "$d/cpus/l2-cache"; printf 'cache\0' > "$d/cpus/l2-cache/device_type"
	echo "$d"
}
one=$(tree 1); two=$(tree 2)

check "12-inch PowerBook: one processor" 1 "$(G4_DEVICE_TREE=$one "$F" --cpus)"
check "dual Power Mac: two processors" 2 "$(G4_DEVICE_TREE=$two "$F" --cpus)"
check "one processor: up" up "$(G4_DEVICE_TREE=$one "$F")"
check "two processors: smp" smp "$(G4_DEVICE_TREE=$two "$F")"
check "no device tree: up" up "$(G4_DEVICE_TREE=$T/none "$F")"
check "override" smp "$(G4_DEVICE_TREE=$one G4_KERNEL_FLAVOUR=smp "$F")"
check "package, one" sys-kernel/g4linux-kernel "$(G4_DEVICE_TREE=$one "$F" --package)"
check "package, two" sys-kernel/g4linux-kernel-smp "$(G4_DEVICE_TREE=$two "$F" --package)"
for k in 7.3.9-g4linux:up 7.3.9-g4linux-r7:up 7.3.9-g4linux-smp:smp 7.3.9-g4linux-smp-r7:smp 7.4.1-g4linux-vblanktest:up; do
	check "--of ${k%%:*}" "${k##*:}" "$("$F" --of "${k%%:*}")"
done

# /boot with both flavours (a disk moved from one Mac to another): each picks its own.
mkdir -p "$T/boot"
for k in 7.3.9-g4linux 7.3.9-g4linux-r1 7.3.9-g4linux-smp 7.3.9-g4linux-smp-r1; do : > "$T/boot/vmlinux-$k"; done
: > "$T/boot/vmlinux-7.3.9-g4linux-r2.old"
check "newest, one processor" 7.3.9-g4linux-r1 "$(G4_DEVICE_TREE=$one "$F" --newest "$T/boot")"
check "newest, two processors" 7.3.9-g4linux-smp-r1 "$(G4_DEVICE_TREE=$two "$F" --newest "$T/boot")"
# (One kind can be a revision behind the other: KERNEL_SMP_HELD in kernel/kernel.env.)
mkdir -p "$T/boot-held"; for k in 7.3.9-g4linux-r6 7.3.9-g4linux-r7 7.3.9-g4linux-smp-r5 7.3.9-g4linux-smp-r6; do : > "$T/boot-held/vmlinux-$k"; done
check "newest, two processors, a revision behind" 7.3.9-g4linux-smp-r6 "$(G4_DEVICE_TREE=$two "$F" --newest "$T/boot-held")"
check "newest, one processor, a revision ahead" 7.3.9-g4linux-r7 "$(G4_DEVICE_TREE=$one "$F" --newest "$T/boot-held")"
mkdir -p "$T/boot-up"; : > "$T/boot-up/vmlinux-7.3.9-g4linux"
check "newest, two processors, only up there" 7.3.9-g4linux "$(G4_DEVICE_TREE=$two "$F" --newest "$T/boot-up")"

# A Mac that starts from a FireWire disk: only a kernel with FireWire built in can, so the
# newest of those comes first. A disk on FireWire has its identity in /sys (ieee1394_id).
sys="$T/sys"; mkdir -p "$sys/dev/block"
disk() {   # MAJOR:MINOR FOLDER [ieee1394_id]
	mkdir -p "$sys/devices/$2/block/sda/sda3"; ln -s "../../devices/$2/block/sda/sda3" "$sys/dev/block/$1"
	[ -z "${3:-}" ] || echo "$3" > "$sys/devices/$2/ieee1394_id"
}
disk 8:3 pci0002:20/0002:20:0e.0/fw1/fw1.0/host6/target6:0:0/6:0:0:0 00d04b0123456789:00609e:0000
disk 8:19 pci0002:20/0002:20:0d.0/ata1/host0/target0:0:0/0:0:0:0
kernel() {   # BOOT NAME [y|m]: with FireWire built in, as modules, or without a config
	mkdir -p "$1"; : > "$1/vmlinux-$2"
	[ -z "${3:-}" ] || printf 'CONFIG_FIREWIRE=%s\nCONFIG_FIREWIRE_OHCI=%s\nCONFIG_FIREWIRE_SBP2=%s\n' "$3" "$3" "$3" > "$1/config-$2"
}
fw() { G4_SYS=$sys G4_ROOT_DEV=$1 G4_DEVICE_TREE=$2 "$F" --newest "$3" 2>"$T/said"; }
b="$T/fw1"; kernel "$b" 7.3.9-g4linux-r6 m; kernel "$b" 7.3.9-g4linux-r6fw y
check "FireWire: r6fw, not r6" 7.3.9-g4linux-r6fw "$(fw 8:3 "$one" "$b")"
kernel "$b" 7.3.9-g4linux-r7 m
check "FireWire: a later kernel that can't start isn't first" 7.3.9-g4linux-r6fw "$(fw 8:3 "$one" "$b")"
check "FireWire: nothing to say then" "" "$(cat "$T/said")"
check "an ordinary disk: the newest, as ever" 7.3.9-g4linux-r7 "$(fw 8:19 "$one" "$b")"
check "a disk /sys doesn't know: the newest" 7.3.9-g4linux-r7 "$(fw 9:9 "$one" "$b")"
kernel "$b" 7.3.9-g4linux-r8
check "FireWire: no config beside the newest: not that one" 7.3.9-g4linux-r6fw "$(fw 8:3 "$one" "$b")"
check "an ordinary disk: a config isn't asked for" 7.3.9-g4linux-r8 "$(fw 8:19 "$one" "$b")"
kernel "$b" 7.3.9-g4linux-r9 y
check "FireWire: the newest that can" 7.3.9-g4linux-r9 "$(fw 8:3 "$one" "$b")"
kernel "$b" 7.3.9-g4linux-smp-r6 m
check "FireWire, two processors: one that starts before one of its kind" 7.3.9-g4linux-r9 "$(fw 8:3 "$two" "$b")"
kernel "$b" 7.3.9-g4linux-smp-r9 y
check "FireWire, two processors: its own kind" 7.3.9-g4linux-smp-r9 "$(fw 8:3 "$two" "$b")"
b="$T/fw2"; kernel "$b" 7.3.9-g4linux-r5; kernel "$b" 7.3.9-g4linux-r6 m
check "FireWire: none can: the newest all the same" 7.3.9-g4linux-r6 "$(fw 8:3 "$one" "$b")"
check "and it says so" 1 "$(grep -c 'WARNING.*FireWire' "$T/said")"
check "FireWire: only OHCI built in isn't enough" 7.3.9-g4linux-r6 "$(printf 'CONFIG_FIREWIRE_OHCI=y\nCONFIG_FIREWIRE_SBP2=m\n' > "$b/config-7.3.9-g4linux-r5"; fw 8:3 "$one" "$b")"
check "no kernel at all: nothing" "" "$(mkdir -p "$T/fw3"; fw 8:3 "$one" "$T/fw3")"

# --keep: the world file names the flavour's package and the running kernel's slot.
vdb="$T/vdb"
for p in g4linux-kernel-7.3.9:7.3.9 g4linux-kernel-7.3.9-r1:7.3.9-r1 g4linux-kernel-smp-7.3.9:7.3.9; do
	mkdir -p "$vdb/sys-kernel/${p%%:*}"; echo "${p##*:}" > "$vdb/sys-kernel/${p%%:*}/SLOT"
done
world="$T/world"
printf '%s\n' g4linux/system g4linux/desktop sys-kernel/g4linux-kernel sys-kernel/g4linux-kernel-smp \
	"sys-kernel/g4linux-kernel:7.3.8-r7" > "$world"
keep() { G4_WORLD=$world G4_VDB=$vdb "$@" "$F" --keep && grep '^sys-kernel/' "$world" | tr '\n' ' ' | sed 's/ $//'; }
check "keep: laptop on its kernel" "sys-kernel/g4linux-kernel sys-kernel/g4linux-kernel:7.3.9-r1" \
	"$(keep env G4_DEVICE_TREE=$one G4_RUNNING=7.3.9-g4linux-r1)"
check "keep: the sets stay" "g4linux/system g4linux/desktop" "$(grep -v '^sys-kernel/' "$world" | tr '\n' ' ' | sed 's/ $//')"
check "keep: dual on its kernel" "sys-kernel/g4linux-kernel-smp sys-kernel/g4linux-kernel-smp:7.3.9" \
	"$(keep env G4_DEVICE_TREE=$two G4_RUNNING=7.3.9-g4linux-smp)"
check "keep: dual started on the live CD's kind (disk moved)" "sys-kernel/g4linux-kernel-smp sys-kernel/g4linux-kernel:7.3.9" \
	"$(keep env G4_DEVICE_TREE=$two G4_RUNNING=7.3.9-g4linux)"
check "keep: a test kernel isn't kept" "sys-kernel/g4linux-kernel" \
	"$(keep env G4_DEVICE_TREE=$one G4_RUNNING=7.4.1-g4linux-vblanktest)"

# --world (the installer): the flavour only, whatever the CD itself runs.
printf '%s\n' g4linux/system sys-kernel/g4linux-kernel sys-kernel/g4linux-kernel-smp > "$world"
check "world: dual Mac installed from the CD" "sys-kernel/g4linux-kernel-smp" \
	"$(G4_WORLD=$world G4_VDB=$vdb G4_DEVICE_TREE=$two G4_RUNNING=7.3.9-g4linux "$F" --world && grep '^sys-kernel/' "$world" | tr '\n' ' ' | sed 's/ $//')"
check "world: laptop installed from the CD" "sys-kernel/g4linux-kernel" \
	"$(G4_WORLD=$world G4_VDB=$vdb G4_DEVICE_TREE=$one "$F" --world && grep '^sys-kernel/' "$world" | tr '\n' ' ' | sed 's/ $//')"
check "world: mode kept" 644 "$(stat -c %a "$world" 2>/dev/null || stat -f %Lp "$world")"

[ "$fail" = 0 ] && echo "kernel-flavour: all passed"
exit "$fail"
