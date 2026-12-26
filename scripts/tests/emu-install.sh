#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# This tree's installer (installer/g4-install, as it is now) in the emulated G4, from a disc
# already made: nothing is rebuilt. The disc's system starts with this tree's g4-install laid
# over its own, and tests run in it as root (emu-install/*.sh, on the first console).
#
#   emu-install.sh probe     --probe: two disks and the disc, each disk with its own identity
#                            (serial, size, diskseq); then installs that must be refused, with
#                            not a byte of either disk changed (about 10 minutes)
#   emu-install.sh install   the same, then the whole install as the graphical installer asks
#                            for it, by what --probe said; the second disk must stay as it was;
#                            then its boot partition is checked and it starts by itself to the
#                            login window (about 2 hours, more under load)
#   emu-install.sh here      G4 Linux started from a copy of the disc on the last partition of the
#                            Mac's only disk, after two Mac OS X volumes and free space: what
#                            --probe says, erasing refused, then the whole install in the free
#                            space; every other partition must stay as it was, and G4 Linux
#                            start from the new one. Then the copy is started once more, by the
#                            firmware's path to its blessed folder, to the desktop (about 3 hours)
#   emu-install.sh hfs       what the G4's kernel shows of classic Mac files on HFS and HFS+
#                            (HFSPLUS_IMAGE: an HFS+ volume with "plain", "typed", "forked" and
#                            "both"; FILES_PPC: a g4-files for the G4, to move them with)
#
#   ISO=out/g4linux.iso  KERNEL=  INITRD=   the disc, and the kernel and initramfs made with it
#   START=20             minutes the installed system has to start (more in a busy VM)
#   --dry                make everything and say what would run, but start no emulator
#
# Runs in the forge VM, one emulated Mac at a time:  bin/forge run scripts/tests/emu-install.sh probe
# Everything is in a new folder, $WORK/emu-install.XXXXXX, deleted at the end if all passed.
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
. "$ROOT/forge/lib.sh"
mode=${1:-}; dry=0; [ "${2:-}" = --dry ] && dry=1
case "$mode" in probe|install|here|hfs) ;; *) sed -n '3,31p' "$0" | sed 's/^# \{0,1\}//'; exit 2 ;; esac
whole=0; [ "$mode" != install ] && [ "$mode" != here ] || whole=1
ISO="${ISO:-$ROOT/out/g4linux.iso}"
KERNEL="${KERNEL:-$ROOT/out/kernel/current/vmlinux}" INITRD="${INITRD:-$WORK/live/initramfs.xz}"
for f in "$ISO" "$KERNEL" "$INITRD"; do [ -s "$f" ] || { echo "no $f" >&2; exit 2; }; done
[ "$(awk '/MemAvailable/ { print int($2 / 1048576) }' /proc/meminfo)" -ge 6 ] || { echo "under 6 GB of memory free: not now" >&2; exit 2; }
[ "$(df -PBG "$WORK" | awk 'NR == 2 { print int($4) }')" -ge $((whole ? 10 : 6)) ] || { echo "not enough room in $WORK" >&2; exit 2; }
# Which disc it is, how it's packed, and whether that kernel can read it: said first, not found out hours later.
if [ "$(sha256sum < "$ISO" | cut -d' ' -f1)" = "$(sed -n 's/.*"sha256": *"\([0-9a-f]*\)".*/\1/p' "$ROOT/site/tasman/img/disc.json")" ]; then echo "== the published disc: $ISO"
else echo "== THIS IS NOT THE PUBLISHED DISC: $ISO"; fi
at=$(xorriso -indev "$ISO" -find /g4linux/root.sfs -exec report_lba -- 2>/dev/null | awk -F, '/^File data lba/ { print $2 + 0; exit }')
packed=$(od -An -t u2 --endian=little -j $((${at:-0} * 2048 + 20)) -N 2 "$ISO" | tr -d ' ')   # (the squashfs's own number for it)
release=$(strings -n 20 "$KERNEL" | sed -n 's/^Linux version \([^ ]*\) .*/\1/p' | head -n 1)
case "$packed" in 4) packed=xz ;; 6) packed=zstd ;; *) packed="unknown ($packed)" ;; esac
echo "== its system is packed with $packed; the kernel is ${release:-unknown}"
# (Kernels before r7 can't read every block of a disc packed with zstd: patch 0064.)
[ "$packed" != zstd ] || [ "$(printf '%s\n' 7.3.9-g4linux-r7 "${release:-0}" | sort -V | head -n 1)" = 7.3.9-g4linux-r7 ] ||
	{ echo "that kernel can't read all of a disc packed with zstd: it takes 7.3.9-g4linux-r7 or later" >&2; exit 2; }
T=$(mktemp -d "$WORK/emu-install.XXXXXX") || exit 1
SERIAL="$ROOT/out/logs/emu-install-$mode.log"; mkdir -p "$ROOT/out/logs"; : > "$SERIAL"
QPID=""
finish() { [ -n "$QPID" ] && kill "$QPID" 2>/dev/null; }
trap finish EXIT
bad=0
pass() { echo "PASS  $*"; }
fail() { echo "FAIL  $*"; bad=$((bad + 1)); }

# ---- What is laid over the disc's system: a second archive after its initramfs, whose /init
# is the disc's own with one line more. ----
P="$T/initramfs"; mkdir -p "$P/payload/usr/share/g4linux/live" "$P/payload/emu"
xz -dc "$INITRD" | (cd "$T" && cpio -i --quiet --to-stdout init) > "$T/init.disc" 2>/dev/null
[ "$(grep -c '^exec switch_root ' "$T/init.disc")" = 1 ] || { echo "that initramfs has no /init this can add to" >&2; exit 2; }
# (/usr/sbin may be a link to /usr/bin: the installer goes in by its name)
sed 's|^exec switch_root |cp /g4-install /mnt/root/usr/sbin/g4-install; cp -a /payload/. /mnt/root/\n&|' "$T/init.disc" > "$P/init"; chmod 755 "$P/init"
install -m 755 "$ROOT/installer/g4-install" "$P/g4-install"
install -m 755 "$ROOT/scripts/tests/emu-install/"*.sh "$P/payload/emu/"
[ -z "${FILES_PPC:-}" ] || install -m 755 "$FILES_PPC" "$P/payload/emu/g4-files"
[ -z "${HFSPLUS_IMAGE:-}" ] || install -m 644 "$HFSPLUS_IMAGE" "$P/payload/emu/hfsplus.img"
# (g4-live copies this to root's login, on the first console, when g4linux.install is given.)
printf '[ "$(tty)" = /dev/tty1 ] && { bash /emu/%s.sh > /dev/ttyS0 2>&1; sync; poweroff -f; }\n' "$mode" > "$P/payload/usr/share/g4linux/live/root_profile"
(cd "$P" && find . | sort | cpio -o -H newc --quiet --owner 0:0) | xz --check=crc32 > "$T/over.xz" || exit 1
# (the kernel wants each archive to begin on four bytes)
cat "$INITRD" > "$T/initrd"; truncate -s %4 "$T/initrd"; cat "$T/over.xz" >> "$T/initrd"

# ---- The disks: the first blank, the second somebody's ----
truncate -s "$([ "$mode" = install ] && echo 10G || echo 9G)" "$T/first.img"; truncate -s 9G "$T/second.img"
mkfs.ext4 -q -F -L somebodys "$T/second.img" && head -c 4000000 /dev/urandom | dd of="$T/second.img" bs=1M seek=5000 conv=notrunc status=none
second=$(sha1sum < "$T/second.img")
if [ "$mode" = here ]; then
	# (two volumes that look like Mac OS X's; the disc is only there as the copy)
	mkdir -p "$T/x/System/Library/CoreServices" && head -c 30000000 /dev/urandom > "$T/x/mach_kernel" && echo BootX > "$T/x/System/Library/CoreServices/BootX" &&
		printf '<dict>\n\t<key>ProductVersion</key>\n\t<string>10.5.8</string>\n</dict>\n' > "$T/x/System/Library/CoreServices/SystemVersion.plist" &&
		xorriso -as mkisofs -quiet -hfsplus -apm-block-size 2048 -V Leopard -o "$T/macos.iso" "$T/x" &&
		rm "$T/first.img" && python3 "$ROOT/scripts/tests/emu-install/disk.py" make "$T/first.img" "$T/macos.iso" "$ISO" || { echo "the trial disk couldn't be made" >&2; exit 2; }
	kept=$(python3 "$ROOT/scripts/tests/emu-install/disk.py" sums "$T/first.img" 3 5 7)
fi
Q=(qemu-system-ppc -M mac99,via=pmu -cpu 7450 -m 1024 -g 1024x768x32 -net none
   -device ide-hd,bus=ide.0,unit=0,drive=a,serial=FIRST-0001 -drive "id=a,if=none,format=raw,file=$T/first.img"
   -device ide-hd,bus=ide.0,unit=1,drive=b,serial=SECOND-0002 -drive "id=b,if=none,format=raw,file=$T/second.img"
   -drive "file=$ISO,format=raw,if=ide,index=2,media=cdrom,readonly=on"
   -kernel "$KERNEL" -initrd "$T/initrd" -append "g4linux.live g4linux.install=test console=tty0 console=ttyS0"
   -display none -serial "file:$SERIAL" -monitor none)
if [ "$mode" = here ]; then for i in "${!Q[@]}"; do case "${Q[i]}" in "file=$ISO,"*|ide-hd,*unit=1,*|"id=b,"*) unset "Q[i-1]" "Q[i]" ;; esac; done; fi
[ "$dry" = 0 ] || { printf '%q ' "${Q[@]}"; echo; xz -dc "$T/over.xz" | cpio -t --quiet; rm -r "${T:?}"; exit 0; }

minutes=$((whole ? 300 : 40))
echo "== $mode: started $(date +%H:%M); the console: $SERIAL"
nice -n 10 "${Q[@]}" 2> "$T/qemu.err" & QPID=$!
{ echo -1000 | sudo -n tee "/proc/$QPID/oom_score_adj" > /dev/null; } 2>/dev/null
end=$(( $(date +%s) + minutes * 60 ))
while kill -0 "$QPID" 2>/dev/null && [ "$(date +%s)" -lt "$end" ]; do
	grep -qaE "Kernel panic|rescue shell" "$SERIAL" && break
	sleep 5
done
kill -0 "$QPID" 2>/dev/null && { fail "it was still going after $minutes minutes, or its kernel stopped"; kill "$QPID"; }
wait "$QPID" 2>/dev/null; QPID=""
tr -d '\r' < "$SERIAL" | grep -aE '^(PASS|FAIL|SHOW) '
[ -s "$T/qemu.err" ] && cat "$T/qemu.err"
[ "$mode" != here ] || { [ "$(python3 "$ROOT/scripts/tests/emu-install/disk.py" sums "$T/first.img" 3 5 7)" = "$kept" ] &&
	pass "both Mac OS X volumes and the disc's copy: in their places, and byte for byte as they were" || fail "a partition that was there was changed"; }
bad=$((bad + $(tr -d '\r' < "$SERIAL" | grep -acE '^FAIL ')))
tr -d '\r' < "$SERIAL" | grep -aq '^EMU END' || fail "the tests in the emulated Mac didn't get to their end"
[ "$(sha1sum < "$T/second.img")" = "$second" ] && pass "the second disk is byte for byte as it was" || fail "the second disk was changed"
if [ "$mode" = probe ]; then
	[ "$(tr -d '\0' < "$T/first.img" | head -c 1 | wc -c)" = 0 ] && pass "nothing was written to the first" || fail "the first disk was written to"
elif [ "$whole" = 1 ] && [ "$bad" = 0 ]; then
	"$ROOT/scripts/tests/check-bootstrap.sh" "$T/first.img" && pass "its boot partition is as a Mac's firmware needs it" || fail "its boot partition"
	"$ROOT/scripts/qemu-cd.sh" --check --from-disk --disk "$T/first.img" --minutes "${START:-20}" > "$ROOT/out/logs/emu-install-start.log" 2>&1
	# (By the login window's thousands of colours, in any of the pictures: after ten minutes its display sleeps, and the last ones
	# are black. The start-up screens have a few hundred.)
	seen=""; for f in "$ROOT"/out/screens/cd-*.png; do [ "$(identify -format %k "$f" 2>/dev/null || echo 0)" -le 5000 ] || { seen=$(basename "$f"); break; }; done
	grep -q '^== PASS\|^== TIMEOUT' "$ROOT/out/logs/emu-install-start.log" && [ -n "$seen" ] &&
		pass "it starts by itself, to the login window (out/screens/$seen)" || fail "starting it: see out/logs/emu-install-start.log"
fi
if [ "$mode" = here ] && [ "$bad" = 0 ]; then
	"$ROOT/scripts/qemu-cd.sh" --check --boot-path 'hd:7,\\:tbxi' --disk "$T/first.img" --until-desktop --minutes $((${START:-20} * 3)) > "$ROOT/out/logs/emu-install-copy.log" 2>&1
	grep -q '^== DESKTOP UP' "$ROOT/out/logs/emu-install-copy.log" && pass "the disc's copy still starts, to its desktop" || fail "starting the disc's copy: see out/logs/emu-install-copy.log"
	[ "$(python3 "$ROOT/scripts/tests/emu-install/disk.py" sums "$T/first.img" 3 5 7)" = "$kept" ] &&
		pass "after both starts too: the volumes and the copy are as they were" || fail "a start changed a partition that was there"
fi
[ "$bad" = 0 ] && { rm -r "${T:?}"; echo "== $mode passed"; exit 0; }
echo "== $mode: $bad failed (kept: $T)"; exit 1
