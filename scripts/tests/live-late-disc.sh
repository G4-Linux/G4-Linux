#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The live CD's first program, with a disc that's there and with one that comes late. A real
# Mac's CD drive takes 10 to 30 seconds to get going, and says "no disc" until then; and a Mac
# that starts from a USB stick has an empty one. The emulator's has its disc at once.
#   normal: the disc is in the Mac's drive: it's found at once, and no module is loaded for it
#   late:   the drive is empty; FireWire's drivers are loaded (all there, and they fit the
#           kernel: the emulator has no FireWire of its own), and then the disc goes in; the
#           grey G4 is on the screen all that time
#   stick:  the Mac's drive is empty, and the disc's image is on a USB stick
# The disc's system is a few lines that say they ran. (The late disc goes into a USB drive:
# the emulator's own, once opened while it's empty, has the kernel turn its interrupt off,
# "nobody cared", and works no more until the next start.)
# Runs inside the forge VM, with the build root's static busybox (or BUSYBOX=FILE):
#   scripts/tests/live-late-disc.sh [normal|late|stick]     -> PASS or FAIL, log in out/logs/
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
. "$ROOT/forge/lib.sh"
LOG="${LOG:-$ROOT/out/logs/live-late-disc.log}"
BB="${BUSYBOX:-$BR/bin/busybox}"
[ -x "$BB" ] || { echo "no static busybox: bin/forge br emerge -1 sys-apps/busybox" >&2; exit 2; }
T="$(mktemp -d /var/tmp/live-late-disc.XXXXXX)" || exit 2
qpid=
trap '[ -z "$qpid" ] || kill "$qpid" 2>/dev/null; rm -rf "${T:?}"' EXIT

BUSYBOX="$BB" OUT="$T/initramfs.xz" "$ROOT/forge/initramfs.sh" || exit 1
mkdir -p "$T/sys"/{bin,sbin,dev,proc,sys,mnt} "$T/cd/g4linux"
cp "$BB" "$T/sys/bin/busybox"
cat > "$T/sys/sbin/init" <<'INIT'
#!/bin/busybox sh
b=/bin/busybox; $b mount -t proc proc /proc
echo "the disc's system runs after $($b cut -d' ' -f1 /proc/uptime) s, modules: $($b cut -d' ' -f1 /proc/modules | $b tr '\n' ' ')."
exec $b sleep 1000
INIT
chmod 755 "$T/sys/sbin/init"
mksquashfs "$T/sys" "$T/cd/g4linux/root.sfs" -noappend -all-root -quiet >/dev/null &&
  xorriso -as mkisofs -quiet -V G4LINUX -R -J -o "$T/disc.iso" "$T/cd" 2>/dev/null || exit 1
mkdir -p "$(dirname "$LOG")"

# mac DRIVE...: the emulated G4 starts, with these drives
mac() {
  true > "$LOG"
  qemu-system-ppc -M mac99,via=pmu,usb=on -cpu 7450 -m 256 -nodefaults -vga std \
    -kernel "$ROOT/out/kernel/current/vmlinux" -initrd "$T/initramfs.xz" \
    -append "g4linux.live splash console=ttyS0 loglevel=4" "$@" \
    -monitor "unix:$T/monitor,server=on,wait=off" \
    -display none -serial "file:$LOG" 2>"$T/qemu.err" &
  qpid=$!
}
cd="if=none,id=cd,media=cdrom,readonly=on"; inside="ide-cd,bus=ide.1,unit=0,drive=cd"
off() { kill "$qpid" 2>/dev/null; wait "$qpid" 2>/dev/null; qpid=; }
# says SECONDS PATTERN: the emulated Mac says it by then
says() {
  local n
  for n in $(seq "$1"); do
    grep -qE "$2" "$LOG" && return 0
    grep -q "Kernel panic" "$LOG" && return 1
    kill -0 "$qpid" 2>/dev/null || { cat "$T/qemu.err"; return 1; }
    sleep 1
  done
  return 1
}
fail=0
check() { if [ "$1" = 0 ]; then echo "PASS  $2"; else echo "FAIL  $2"; grep -m1 "Kernel panic" "$LOG" || tail -12 "$LOG"; fail=1; fi; }

if [ "${1:-normal}" = normal ]; then
  mac -drive "$cd,format=raw,file=$T/disc.iso" -device "$inside"
  says 300 "the disc's system runs"; check $? "the disc in the drive: its system starts"
  grep -q "modules: \.$" <(tr -d '\r' < "$LOG") && ! grep -q "FireWire" "$LOG"; check $? "and no module was loaded"
  grep -a "the disc's system runs" "$LOG"
  off
fi
if [ "${1:-late}" = late ]; then
  mac -drive "$cd" -device usb-storage,drive=cd
  says 300 "looking for the G4 Linux CD"; check $? "a USB drive with no disc yet: the first program runs"
  sleep 10; ! grep -q "Kernel panic" "$LOG" && ! grep -q "found it" "$LOG"; check $? "and goes on looking"
  says 60 "looking on FireWire too"; check $? "on FireWire too, after a few seconds"
  ! grep -q "insmod:" "$LOG"; check $? "with nothing said against its drivers"
  python3 - "$T/monitor" "$T/screen.ppm" <<'PY'; check $? "and the G4 is on the screen, in grey"
import os, socket, sys, time
s = socket.socket(socket.AF_UNIX); s.connect(sys.argv[1]); s.settimeout(1)
s.sendall(f"screendump {sys.argv[2]}\n".encode())
size = -1
for _ in range(50):             # (written when it has stopped growing)
    time.sleep(0.2); now = os.path.getsize(sys.argv[2]) if os.path.exists(sys.argv[2]) else -1
    if now > 0 and now == size: break
    size = now
data = open(sys.argv[2], "rb").read(); head = data.split(b"\n", 3)
w, h = map(int, head[1].split()); px = head[3]
grey = sum(abs(px[i] - 54) < 9 and abs(px[i + 1] - 58) < 9 and abs(px[i + 2] - 68) < 9 for i in range(0, w * h * 3, 33)) / (w * h / 11)
print(f"      {w}x{h}, {grey:.1%} of it the G4's grey")
sys.exit(not 0.04 < grey < 0.2)
PY
  python3 - "$T/monitor" "$T/disc.iso" <<'PY'
import socket, sys, time
s = socket.socket(socket.AF_UNIX); s.connect(sys.argv[1])
time.sleep(.5); s.sendall(("change cd %s raw\n" % sys.argv[2]).encode())
time.sleep(1); s.close()
PY
  says 60 "found it on /dev/sr0"; check $? "the disc goes in, and it's found"
  says 90 "the disc's system runs"; check $? "and its system starts"
  grep -a "the disc's system runs" "$LOG"
  off
fi
if [ "${1:-stick}" = stick ]; then
  mac -drive "$cd" -device "$inside" \
    -drive "if=none,id=stick,readonly=on,format=raw,file=$T/disc.iso" -device usb-storage,drive=stick
  says 300 "found it on /dev/sd"; check $? "the Mac's drive empty, and a USB stick: the stick is found"
  says 90 "the disc's system runs"; check $? "and its system starts"
  off
fi
exit "$fail"
