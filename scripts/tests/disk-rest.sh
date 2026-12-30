#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# disk-rest.sh: branding/system/g4-disk-rest on made-up disks: which ones it touches, and what they get on the adapter, on the battery and after sleep.
set -u
S=$(cd "$(dirname "$0")/../../branding/system" && pwd)/g4-disk-rest; T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; bad=0
mkdir -p "$T"/{bin,proc/pmu,apm,udev}
cat > "$T/bin/udevadm" <<'X'
#!/bin/sh
for d; do :; done; cat "$T/udev/$d"
X
cat > "$T/bin/smartctl" <<'X'
#!/bin/sh
for d; do :; done; f=$T/apm/${d##*/}
case "$*" in
"-g apm "*) v=$(cat "$f"); [ "$v" = off ] && echo "APM feature is:   Disabled" || printf 'smartctl 7.5\n\nAPM level is:     %s (some words)\n' "$v" ;;
"-q silent -s apm,"*) v=${4#apm,}; echo "$v" > "$f"; echo "${d##*/} $v" >> "$T/set" ;;
*) echo "not expected: $*" >> "$T/set" ;;
esac
X
chmod 755 "$T"/bin/*; export T PATH="$T/bin:$PATH" G4_DISK_ROOT="$T"
disk() { mkdir -p "$T/sys/block/$1/queue"; echo "$2" > "$T/sys/block/$1/queue/rotational"; echo "$3" > "$T/apm/$1"; printf '%s\n' "$4" "$5" > "$T/udev/$1"; }
is() { local g; g=$(cat "$T/set" 2> /dev/null | tr '\n' ';'); rm -f "$T/set"; if [ "$g" = "$2" ]; then echo "ok   $1"; else echo "BAD  $1: '$g' instead of '$2'"; bad=1; fi; }
on=ID_ATA_FEATURE_SET_APM_ENABLED=1
disk sda 1 128 ID_BUS=ata $on; disk sdb 0 128 ID_BUS=ata $on; disk sdc 1 128 ID_BUS=usb $on; disk sdd 1 off ID_BUS=ata ID_ATA_FEATURE_SET_APM_ENABLED=0; disk sde 1 254 $on ID_BUS=ata; disk sdf 1 96 $on ID_BUS=ata
ac() { echo "AC Power               : $1" > "$T/proc/pmu/info"; }
ac 1; "$S"; is "at the start, on the adapter: only the turning disks inside the Mac below 254" "sda 254;sdf 254;"
"$S" performance ac; is "again: nothing to do" ""
ac 0; "$S" powersave battery; is "the adapter goes: each has its own value again" "sda 128;sdf 96;"
"$S" powersave battery; is "again: nothing to do" ""
ac 1; "$S" performance ac; is "the adapter comes" "sda 254;sdf 254;"
"$S" suspend ac ram; is "going to sleep: nothing" ""
echo 128 > "$T/apm/sda"; echo 96 > "$T/apm/sdf"; "$S" resume ac ram; is "after sleep the disks have forgotten it: set again" "sda 254;sdf 254;"
ac 0; echo 128 > "$T/apm/sda"; echo 96 > "$T/apm/sdf"; "$S" resume battery ram; is "after sleep, on the battery: left as they are" ""
rm -r "$T/run"; rm "$T/proc/pmu/info"; "$S"; is "a desktop Mac has no such file: as on the adapter" "sda 254;sdf 254;"
rm -r "$T/run"; ac 0; echo 128 > "$T/apm/sda"; echo 254 > "$T/apm/sdf"; "$S"; ac 1; "$S"; is "started on the battery, then the adapter" "sda 254;"
exit $bad
