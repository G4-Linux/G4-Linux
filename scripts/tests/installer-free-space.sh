#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Where the installer puts its new partitions, on disks that are files of the test's own: in the largest free space, or on the whole
# disk. The new boot partition is 8 MiB, the system has the rest, 1 MiB is left free at either end, and only the new partitions are
# taken for formatting, whatever others have the same names. What was on the disk stays where it was, to the sector.
# On a disk that goes past what the Mac's firmware can read (128 GiB), the system ends below that, and /home has the rest.
#   bin/forge run scripts/tests/installer-free-space.sh [PATH/TO/g4-install]      (as you: no root, no loop devices)
# Exit status 1 if a layout isn't as it should be; 2 if the installer hasn't the parts that are tried here.
set -u
INST=$(readlink -f "${1:-$(dirname "$0")/../../installer/g4-install}")
parts=(starts new_part mib free_space part_of home_split partition)
W=$(mktemp -d /var/tmp/instfix.XXXXXX) || exit 2; trap 'rm -f "$W"/{d,before,out,errors}; rmdir "$W"' EXIT; cd "$W" || exit 2
eval "$(sed -n '/^NEED_MIB=/p; /^FW_LINE=/p; /^SYSTEM_MIB=/p; /^HOME_MIB=/p; /^FAR=/p; /^starts() /p; /^new_part() {/,/^}/p; /^mib() /p
	/^free_space() {/,/^}/p; /^part_of() {/,/^}/p; /^home_split() {/,/^}/p; /^partition() {/,/^}/p' "$INST")"
for f in "${parts[@]}"; do declare -F "$f" > /dev/null || { echo "no $f() in $INST: this test has to be brought up to date" >&2; exit 2; }; done
# What a file can't be: a block device with partitions of its own, and one that the kernel reads again.
partition=$(declare -f partition | sed 's/\[ -b "\$[A-Z]*PART" \]/true/g; s/part_of "\$DISK"/echo/g')
[[ $partition != *'[ -b '* && $partition == *'true && true'* ]] || { echo "partition() asks for its devices in another way now: this test has to be brought up to date" >&2; exit 2; }
eval "$partition"
exec 3> /dev/null; LANG=C; export LC_ALL=C
fail() { echo "refused"; exit 9; }; note() { echo "$*"; }
partprobe() { :; }; udevadm() { :; }; sleep() { :; }; same_disk() { :; }; wipefs() { :; }
started_on() { return 1; }; to_let_go() { :; }; known_as_mapped() { :; }; map_text() { :; }     # (the disk the Mac was started from: installer-started-here.sh)
mib() { echo $(($(stat -c %s "$1") / 1048576)); }
fw_line() { [ "$(mib "$1")" -gt "$FW_LINE" ]; }     # (which Macs have the limit: installer-disk-module.sh)
sectors() { parted -sm d unit s print | sed 1,2d; }
bad=0
disk() { # disk SIZE-IN-MIB [NAME FILESYSTEM START END]...: a new disk, with these on it
	rm -f d; truncate -s "$1M" d; shift; parted -s d mklabel mac || exit 2
	while [ $# -gt 0 ]; do parted -s -a optimal d unit MiB mkpart "$1" "$2" "$3" "$4" || exit 2; shift 4; done
}
try() { # try WHAT LAYOUT WHAT-IT-SAYS [NUMBER:START-END:NAME[:boot]]...: the new partitions there should be (MiB), and no others
	local what=$1 layout=$2 says=$3 got; shift 3
	sectors > before
	(DISK=d LAYOUT=$layout; partition) > out 2> errors
	[ "$layout" != erase ] || : > before
	got=$(parted -sm d unit MiB print | sed 1,2d | tr -d ';' | awk -F: -v old="$(cut -d: -f1 before | tr '\n' ' ')" '
		BEGIN { n = split(old, o, " "); for (i = 1; i <= n; i++) was[o[i]] = 1 }
		!($1 in was) && $6 != "Apple" { gsub(/MiB/, ""); print $1 ":" $2 + 0 "-" $3 + 0 ":" $6 ($7 != "" ? ":" $7 : "") }' | sort -n | paste -sd' ')
	if [ "$(cat out)" != "$says" ]; then echo "FAIL  $what: it says \"$(cat out)\", not \"$says\""
	elif [ -s errors ]; then echo "FAIL  $what: $(head -n 1 errors)"
	elif [ "$got" != "$*" ]; then echo "FAIL  $what: the new ones are $got, not $*"
	elif ! sectors | grep -Fxf before | cmp -s - before; then echo "FAIL  $what: what was there isn't as it was"; diff before <(sectors) | sed 's/^/      /'
	else echo "ok    $what"; return; fi
	bad=1
}
# Forty GB. The largest free space, 9000 to 22000, is before an old G4 Linux whose partitions have the same names.
disk 40960 MacOSX hfs+ 1 9000 bootstrap hfs 22000 22008 g4linux ext4 22008 30000 Data ext4 30000 40959
try "free space before an old G4 Linux" free "boot: 6 system: 7" 6:9001-9009:bootstrap:boot 7:9009-21999:g4linux
disk 40960 bootstrap hfs 1 9 g4linux ext4 9 9000
try "free space after an old G4 Linux" free "boot: 4 system: 5" 4:9001-9009:bootstrap:boot 5:9009-40959:g4linux
disk 40960 bootstrap hfs 30000 30008 other ext4 30008 40959
try "free space before another Linux's bootstrap" free "boot: 4 system: 5" 4:1-9:bootstrap:boot 5:9-29999:g4linux
disk 40960 MacOSX hfs+ 1 20000
try "free space after Mac OS X, no G4 Linux yet" free "boot: 3 system: 4" 3:20001-20009:bootstrap:boot 4:20009-40959:g4linux
disk 40960 bootstrap hfs 1 9 g4linux ext4 9 9000
try "the whole disk, with an old G4 Linux on it" erase "boot: 2 system: 3" 2:1-9:bootstrap:boot 3:9-40959:g4linux
# Two free spaces: the larger one, though it's the second
disk 40960 MacOSX hfs+ 1 5000 Data ext4 14000 20000
try "two free spaces: the larger" free "boot: 4 system: 5" 4:20001-20009:bootstrap:boot 5:20009-40959:g4linux
# 190000 MiB, in a Mac that starts from the first 131072 only: 40960 for the system after the boot partition, the rest for /home
disk 190000
try "a large disk, all of it" erase "boot: 2 system: 3 home: 4" 2:1-9:bootstrap:boot 3:9-40969:g4linux 4:40969-189999:g4home
disk 190000 MacOSX hfs+ 1 60000 bootstrap hfs 60000 60008 g4linux ext4 60008 70000 g4home ext4 70000 80000
try "a large disk, free space after an old G4 Linux with its /home" free "boot: 6 system: 7 home: 8" \
	6:80001-80009:bootstrap:boot 7:80009-120969:g4linux 8:120969-189999:g4home
disk 190000 MacOSX hfs+ 1 125000
try "a large disk, free space too near the firmware's limit" free refused
exit $bad
