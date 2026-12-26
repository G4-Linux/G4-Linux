#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# In the VM: installer-free-space.sh PATH/TO/g4-install. The installer formats only the partitions it just made,
# whatever else on the disk has the same names, on five layouts (disk image files; nothing real is touched).
set -u; INST=$1; W=$(mktemp -d /var/tmp/instfix.XXXX); cd $W
eval "$(sed -n '/^starts() /p; /^new_part() {/,/^}/p; /^mib() /p; /^free_space() {/,/^}/p; /^part_of() {/,/^}/p; /^partition() {/,/^}/p' $INST)"
fail(){ echo "REFUSED: $*"; exit 9; }; note(){ echo "$*"; }; exec 3>/dev/null; partprobe(){ :; }; same_disk(){ :; }; started_on(){ return 1; }; known_as_mapped(){ :; }; map_text(){ :; }
mib(){ echo $(( $(stat -c %s "$1") / 1048576 )); }; b(){ parted -s -a optimal d "$@"; }
run(){ ( DISK=d LAYOUT=$1; eval "$(declare -f partition | sed 's/\[ -b "\$ROOTPART" \] && \[ -b "\$BOOTPART" \]/true/; s/part_of "\$DISK"/echo/g; s/^ *wipefs.*/:;/')"; partition ); echo "exit $?"; parted -s d unit MiB print | sed -n '/^Number/,$p'; }
new(){ rm -f d; truncate -s 40G d; b mklabel mac; }
echo "--- free space before an old G4 Linux"; new; b unit MiB mkpart MacOSX hfs+ 1 9000; b unit MiB mkpart bootstrap hfs 22000 22008; b unit MiB mkpart g4linux ext4 22008 30000; b unit MiB mkpart Data ext4 30000 40959; run free
echo "--- free space after an old one"; new; b unit MiB mkpart bootstrap hfs 1 9; b unit MiB mkpart g4linux ext4 9 9000; run free
echo "--- another Linux's bootstrap later"; new; b unit MiB mkpart bootstrap hfs 30000 30008; b unit MiB mkpart other ext4 30008 40959; run free
echo "--- no G4 Linux yet"; new; b unit MiB mkpart MacOSX hfs+ 1 20000; run free
echo "--- erase everything, old one there"; new; b unit MiB mkpart bootstrap hfs 1 9; b unit MiB mkpart g4linux ext4 9 9000; run erase
