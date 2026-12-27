#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# g4-install refuses a disk the installed system couldn't start from (its driver is a module,
# and there is no initramfs), on a pretend /sys: a built-in ATA disk, a built-in driver that
# has a /sys/module folder, a SCSI card's disk and a FireWire one. Which disks it lists, and
# the firmware's name for a FireWire one, on a pretend /sys as well. And the GRUB settings it
# and the kernel packages write name the system's own disk by UUID.
#   scripts/tests/installer-disk-module.sh
set -u
cd "$(dirname "$0")/../.."
T=$(cd "$(mktemp -d)" && pwd -P); trap 'rm -r "${T:?}"' EXIT
export G4_SYS="$T/sys"; no=0
is() { if [ "$2" = "$3" ]; then echo "ok   $1"; else echo "FAIL $1: got '$2', not '$3'"; no=1; fi; }
disk() {   # disk NAME DRIVER builtin|module|bare
	local d="$G4_SYS/devices/pci0/$1c/host/target/unit"
	mkdir -p "$d" "$G4_SYS/class/block/$1" "$G4_SYS/bus/pci/drivers/$2"
	ln -s "$d" "$G4_SYS/class/block/$1/device"
	ln -s "$G4_SYS/bus/pci/drivers/$2" "$G4_SYS/devices/pci0/$1c/driver"
	[ "$3" = bare ] && return
	mkdir -p "$G4_SYS/module/$2"; ln -s "$G4_SYS/module/$2" "$G4_SYS/bus/pci/drivers/$2/module"
	[ "$3" = module ] && echo live > "$G4_SYS/module/$2/initstate"
}
disk sda pata-macio bare; disk sdb sata_sil builtin; disk sdc aic7xxx module; disk sdd firewire_sbp2 module
eval "$(sed -n '/^NEED_MIB=/p; /^disk_module()/,/^}/p; /^disk_fit()/,/^}/p' installer/g4-install)"
blockdev() { case "$1" in --getss) echo 512 ;; *) echo 40000000000 ;; esac; }
auto=0
is "the Mac's own ATA disk" "$(disk_fit /dev/sda)" ok
is "a built-in Serial ATA card's" "$(disk_fit /dev/sdb)" ok
is "a SCSI card's: refused" "$(disk_fit /dev/sdc) $(disk_module /dev/sdc)" "module aic7xxx"
is "a FireWire disk: refused" "$(disk_fit /dev/sdd) $(disk_module /dev/sdd)" "module firewire_sbp2"
is "a disk that isn't in /sys" "$(disk_fit /dev/sdz)" ok

# Whose firmware has the 128 GiB limit, by the controller; and where the system then ends
disk sde pata-pci-macio builtin; disk sdf pata_cmd64x builtin
eval "$(sed -n '/^FW_LINE=/p; /^SYSTEM_MIB=/p; /^HOME_MIB=/p; /^fw_line()/,/^}/p; /^home_split()/,/^}/p' installer/g4-install)"
SIZE=190000; mib() { echo $SIZE; }
is "KeyLargo ATA, a 190 GB disk: 40 GB for the system" "$(home_split /dev/sda 1 189999)" 40969
is "the Yikes' controller: the same" "$(home_split /dev/sdf 1 189999)" 40969
is "ATA-100: one partition" "$(home_split /dev/sde 1 189999)" ""
is "a Serial ATA card: one partition" "$(home_split /dev/sdb 1 189999)" ""
is "free space across the line: the system up to it" "$(home_split /dev/sda 110000 189999)" 131072
is "free space that ends before the line: one partition" "$(home_split /dev/sda 50000 120000)" ""
is "free space too near the line" "$(home_split /dev/sda 125000 189999)" far
is "just past the line at the end: one partition, up to it" "$(home_split /dev/sda 98000 131073)" "only 131072"
is "a few GB past it: the same" "$(home_split /dev/sda 90000 135000)" "only 131072"
is "8 GB past it: a /home" "$(home_split /dev/sda 98000 139264)" 131072
SIZE=120000; is "a 120 GB disk: one partition" "$(home_split /dev/sda 1 119999)" ""

# Which disks it lists: a FireWire one can call itself "rbc"
eval "$(sed -n '/^disks()/,/^}/p' installer/g4-install)"
medium_disk() { echo /dev/sda; }; started_on() { return 1; }; udevadm() { :; }; disk_id() { echo "id-$1"; }; disk_model() { echo Model; }
lsblk() {
	case "$*" in
	"-dnpo NAME,TYPE,RO") printf '%s\n' "/dev/loop0 loop 1" "/dev/sda disk 0" "/dev/sdb rbc 0" "/dev/sdc disk 0" "/dev/sdd disk 1" "/dev/sr0 rom 0" "/dev/zram0 disk 0" ;;
	*SIZE*) echo " 74.5G" ;;
	esac
}
is "the disks listed: not the stick, a read-only one, a CD or memory" "$(disks | cut -f1,2 | tr '\t\n' ' ;')" "/dev/sdb 74.5G;/dev/sdc 74.5G;"
unset -f lsblk

# The firmware's name for a FireWire disk. The ROM is a real disk's, with its numbers made up:
# the unit's directory at 12, its management agent (0x54) c000. "T" is 0x54 too, in the texts after it.
fw=$G4_SYS/devices/pci0/fw/fw1
mkdir -p "$fw/fw1.0/host4/target4:0:0/4:0:0:0" "$G4_SYS/block/sdb" "$G4_SYS/block/sda"
ln -s "$fw/fw1.0/host4/target4:0:0/4:0:0:0" "$G4_SYS/block/sdb/device"
ln -s "$G4_SYS/devices/pci0/sdac/host/target/unit" "$G4_SYS/block/sda/device"
echo 0011223344556677:000430:0000 > "$fw/fw1.0/host4/target4:0:0/4:0:0:0/ieee1394_id"; echo 12 > "$fw/fw1.0/rom_index"
rom() { printf '%s' "$@" | sed 's/../\\x&/g' | { IFS= read -r x; printf '%b' "$x"; } > "$fw/config_rom"; }
rom 040473a0 31333934 00ff5002 00112233 44556677 0006772f 0c0083c0 03001122 54005448 0400911f 8100001a d1000001 \
	000c4b98 1200609e 13010483 3c000102 5400c000 3a003c08 3800609e 390104d8 3b000000 3d000003 144e0000 17000001 81000013 54455354
eval "$(sed -n '/^of_firewire()/,/^}/p; /^boot_device()/,/^}/p' installer/g4-install)"
is "a FireWire disk's name" "$(of_firewire /dev/sdb)" "node@11223344556677/sbp-2@c000/disk@0"
note() { :; }; ofpathname() { echo "/pci@f4000000/firewire@e/@-1/@0"; }; of_unit() { echo 0; }
of_controller() { case $1 in *sdb) echo /pci@f4000000/firewire@e ;; *) echo /pci@f2000000/mac-io@17/ata-4@1f000 ;; esac; }
DISK=/dev/sdb BOOTPART=/dev/sdb2
is "  and what the firmware is told" "$(boot_device)" '/pci@f4000000/firewire@e/node@11223344556677/sbp-2@c000/disk@0:2,\System\Library\CoreServices\grub.elf'
echo 0011223344556677:000430:0001 > "$fw/fw1.0/host4/target4:0:0/4:0:0:0/ieee1394_id"
is "  the second disk of one box" "$(of_firewire /dev/sdb)" "node@11223344556677/sbp-2@c000/disk@1"
rom 040473a0 31333934 00ff5002 00112233 44556677 0006772f 0c0083c0 03001122 54005448 0400911f 8100001a d1000001 \
	00024b98 1200609e 13010483 5400c000
is "  no management agent in its directory: no name, not a wrong one" "$(of_firewire /dev/sdb; echo $?)" 1
is "  and nothing is told to the firmware" "$(boot_device; echo $?)" 1
is "an ATA disk has no such name" "$(of_firewire /dev/sda; echo $?)" 1

# The controller's name, from the kernel's record of the device tree
eval "$(sed -n '/^of_controller()/,/^}/p' installer/g4-install)"
c=$G4_SYS/devices/pci0/sdac
printf '/pci@f2000000' > "$G4_SYS/devices/pci0/devspec"; printf '/pci@f2000000/mac-io@17/ata-4@1f000' > "$c/devspec"
is "the controller of the Mac's own disk" "$(of_controller /dev/sda; echo $?)" "/pci@f2000000/mac-io@17/ata-4@1f000
0"
printf '(null)' > "$c/devspec"; is "  a card the firmware doesn't know: no name, nor the bus's above it" "$(of_controller /dev/sda; echo $?)" 1
rm "$c/devspec"; is "  nothing said at the card: the next one up" "$(of_controller /dev/sda)" "/pci@f2000000"

grub-probe() { echo 1234-ABCD; }
settings() { ( GRUB_CMDLINE_LINUX=; . "$1"; echo "$GRUB_CMDLINE_LINUX" ); }
sed -n '/default\/grub" <<-.EOF./,/^	EOF$/p' installer/g4-install | sed '1d;$d;s/^	//' > "$T/grub"
is "the installer's GRUB settings" "$(settings "$T/grub")" "g4linux.root=1234-ABCD"
for p in overlay/sys-kernel/g4linux-kernel*/g4linux-kernel*-7.3.9-r6.ebuild; do
	printf 'GRUB_CMDLINE_LINUX="nosmp"' > "$T/old"; chmod 640 "$T/old"   # (no newline at its end)
	ewarn() { echo "warned"; }
	add=$(sed -n '/if \[\[ -f \/etc\/default\/grub \]\]/,/^		fi$/p' "$p" | sed "s#/etc/default/grub#$T/old#g")
	eval "upd() { $add
	}"; upd; upd
	is "$(basename "$p"): added once, after the owner's own" "$(settings "$T/old") $(grep -c g4linux.root= "$T/old")" "nosmp g4linux.root=1234-ABCD 1"
	is "  its mode kept, nothing left beside it" "$(ls -l "$T/old" | cut -c1-10) $(ls "$T"/old.* 2>/dev/null)" "-rw-r----- "
	is "  grub-probe failing doesn't end grub-mkconfig (set -e)" "$(grub-probe() { return 1; }; set -e; . "$T/old"; echo "$GRUB_CMDLINE_LINUX")" "nosmp g4linux.root="
	printf 'GRUB_TIMEOUT="3\n' > "$T/old"; upd > "$T/said"
	is "  a file that is broken already: left as it is, and said" "$(cat "$T/old" "$T/said") $(ls "$T"/old.* 2>/dev/null)" "GRUB_TIMEOUT=\"3
warned "
done
exit $no
