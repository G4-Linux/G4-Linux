#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Does a whole G4 Linux start with another C library? The live CD starts in an emulated G4 with the libraries of a folder
# put over its own, in its writable layer, before its first program runs. The CD, the build root and everything else stay
# as they are. Once the desktop is up, a script in the emulated Mac says on the console which library the programs have,
# which memcpy and memset it gives them, and what has crashed. Runs in the forge VM:
#
#   scripts/tests/clib-start.sh NAME --iso FILE --lib FOLDER [--programs FOLDER] [--over FOLDER] [--off] [--minutes N]
#
#   --lib       the libraries, as they'd be in /usr/lib (libc.so.6, ld.so.1 and the rest of glibc's, stripped)
#   --programs  tests to run there, one after the other: every program in it, without arguments, 5 minutes each at most
#   --over      other files of the system's to put over the CD's, in a folder that stands for / (usr/sbin/g4-dm)
#   --off       with AltiVec hidden from the library everywhere (GLIBC_TUNABLES on the kernel's command line, and let
#               through to OpenRC's services), so that all have the functions for any PowerPC
#
# Writes out/boot/NAME/ as boot-console.sh does, and report.txt. It goes on for ten minutes after the report, since the
# desktop's programs run long before the desktop is drawn: look at the last pictures. An emulator says whether it's right, never how fast it is.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
name="${1:?name}"; shift
iso=""; lib=""; programs=""; over=""; off=0; minutes=40
while [ $# -gt 0 ]; do
  case "$1" in
    --iso) iso="$2"; shift ;;
    --lib) lib="$2"; shift ;;
    --programs) programs="$2"; shift ;;
    --over) over="$2"; shift ;;
    --off) off=1 ;;
    --minutes) minutes="$2"; shift ;;
    *) echo "unknown option $1" >&2; exit 2 ;;
  esac
  shift
done
[ -f "$iso" ] && [ -f "$lib/libc.so.6" ] && [ -f "$lib/ld.so.1" ] || { echo "--iso FILE and --lib FOLDER (with libc.so.6 and ld.so.1) are needed" >&2; exit 2; }
T="$(mktemp -d "${G4_WORK:-$HOME/work}/clib-start.XXXXXX")"
trap 'rm -rf -- "$T"' EXIT
mkdir -p "$T/add/clib/lib" "$T/add/clib/programs" "$T/add/clib/over"
cp -L "$lib"/*.so* "$T/add/clib/lib/"
[ -z "$programs" ] || cp "$programs"/* "$T/add/clib/programs/"
[ -z "$over" ] || cp -r "$over"/. "$T/add/clib/over/"

# The CD's own /init with one line more, before it hands over to the system.
xorriso -osirrox on -indev "$iso" -extract /boot/initramfs.xz "$T/cd.xz" >/dev/null 2>&1
(cd "$T/add" && xz -dc "$T/cd.xz" | cpio -i --quiet --to-stdout init > init)
sed -i 's|^init=/sbin/init$|. /clib/into\n&|' "$T/add/init"
[ "$(grep -c '^\. /clib/into$' "$T/add/init")" = 1 ] || { echo "the CD's /init has no line init=/sbin/init to go before" >&2; exit 1; }
chmod 755 "$T/add/init"

cat > "$T/add/clib/into" <<'END'
# (read by /init) the libraries into the system's writable layer, and the script that reports
for f in /clib/lib/*; do cp "$f" "/mnt/root/usr/lib/${f##*/}" && chmod 755 "/mnt/root/usr/lib/${f##*/}"; done
(cd /clib/over && find . -type f) | while read -r f; do cp "/clib/over/$f" "/mnt/root/$f"; done
mkdir -p /mnt/root/var/clib && cp /clib/programs/* /mnt/root/var/clib/ 2>/dev/null
chmod 755 /mnt/root/var/clib/* 2>/dev/null
cp /clib/report /mnt/root/etc/local.d/clib.start && chmod 755 /mnt/root/etc/local.d/clib.start
# (as G4 Linux's setup has it from this library on: a disc made before it hasn't)
grep -q '^rc_env_allow=' /mnt/root/etc/rc.conf || echo 'rc_env_allow="GLIBC_TUNABLES"' >> /mnt/root/etc/rc.conf
END
cat > "$T/add/clib/report" <<'END'
#!/bin/bash
# OpenRC's last service runs this, and mustn't wait for it.
exec > /dev/ttyS0 2>&1 < /dev/null
say() { echo "clib: $*"; }
report() {
	new=$(sha256sum < /usr/lib/libc.so.6); say "libc.so.6 is ${new:0:16}"
	# The desktop, or the login window: ten minutes for it at most.
	for i in $(seq 60); do pgrep -f 'g4-(shell|login)' > /dev/null && break; sleep 10; done
	sleep 60
	n=0; with=0; hidden=0; seen=
	for d in /proc/[0-9]*; do
		grep -q 'libc\.so\.6' "$d/maps" 2>/dev/null || continue
		n=$((n + 1))
		grep -q 'libc\.so\.6 (deleted)' "$d/maps" 2>/dev/null || with=$((with + 1))
		tr '\0' '\n' < "$d/environ" 2>/dev/null | grep -q '^GLIBC_TUNABLES=.*-altivec' && hidden=$((hidden + 1)) || seen="$seen $(cat "$d/comm")"
	done
	say "after $(cut -d. -f1 /proc/uptime) s: $n programs with a C library, $with with this one, AltiVec hidden from $hidden"
	say "AltiVec not hidden from:$seen"
	say "running: $(ps -eo comm= | grep -v '^k\|/' | sort -u | tr '\n' ' ')"
	say "services: $(rc-status --crashed 2>&1 | tr '\n' ' ')"
	for p in /var/clib/*; do
		[ -x "$p" ] || continue
		timeout 300 "$p" > /tmp/clib.out 2>&1; r=$?
		sed "s/^/clib: ${p##*/}: /" /tmp/clib.out | tail -n 12; say "${p##*/} ended with $r"
	done
	say "crashes: $(dmesg | grep -ciE 'segfault|unhandled signal|bad frame|illegal instruction|oops')"
	dmesg | grep -iE 'segfault|unhandled signal|bad frame|illegal instruction|oops' | head -n 20 | sed 's/^/clib:   /'
	say "that's all"
}
report &
exit 0
END
(cd "$T/add" && find . | cpio -o -H newc -R 0:0 --quiet) > "$T/add.cpio"

more=(); [ "$off" = 0 ] || more=(--append "GLIBC_TUNABLES=glibc.cpu.hwcaps=-altivec")
"$ROOT/scripts/tests/boot-console.sh" "$name" --iso "$iso" --minutes "$minutes" --initramfs "$T/add.cpio" --until "clib: that's all" --after 600 --awake "${more[@]}"
OUT="$ROOT/out/boot/$name"
tr -d '\r' < "$OUT/console.log" | grep -a '^clib: ' > "$OUT/report.txt" || true
{ echo "the library given: $(sha256sum < "$lib/libc.so.6" | cut -c1-16)"; cat "$OUT/report.txt"; }
grep -q "^clib: that's all" "$OUT/report.txt" || { echo "no whole report in $minutes minutes: see $OUT" >&2; exit 1; }
[ "$(sha256sum < "$lib/libc.so.6" | cut -c1-16)" = "$(sed -n 's/^clib: libc.so.6 is //p' "$OUT/report.txt")" ] || { echo "the Mac ran with another library" >&2; exit 1; }
! grep -E '^clib: .* ended with [1-9]' "$OUT/report.txt" || exit 1
grep -q '^clib: crashes: 0$' "$OUT/report.txt" || { echo "something crashed (the same without the library?)" >&2; exit 1; }
