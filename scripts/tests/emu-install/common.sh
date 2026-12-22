# SPDX-License-Identifier: GPL-2.0-or-later
# For the scripts beside it, in the emulated G4. (/tmp/probe: what --probe said)
field() { awk -F'\t' -v d="$1" -v n="$2" '$1 == "disk" && $2 == d { print $n }' /tmp/probe; }
id_of() { field "$1" 8; }
disk_with() { awk -F'\t' -v s="$1:" '$1 == "disk" && index($8, s) == 1 { print $2 }' /tmp/probe; }
# answers DISK CONFIRM: as the graphical installer gives them
answers() { printf 'DISK=%s\nLAYOUT=erase\nCONFIRM=%s\nFULLNAME=Test\nUSERNAME=test\nPASSWORD=g4linux\nHOST=emulated\nWIFI=no\nDVDCSS=no\n' "$1" "$2"; }
