#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The live CD's first program, with a disc that's there and with one that comes late. A real
# Mac's CD drive takes 10 to 30 seconds to get going, and says "no disc" until then; and a Mac
# that starts from a USB stick has an empty one. The emulator's has its disc at once.
#   normal: the disc is in the Mac's drive: it's found at once, and no module is loaded for it
#   late:   the drive is empty; FireWire's drivers are loaded where they're modules (all there,
#           and they fit the kernel: the emulator has no FireWire of its own), and then the disc
#           goes in; the grey G4 is on the screen all that time
#   stick:  the Mac's drive is empty, and the disc's image is on a USB stick
#   older:  another G4 Linux disc is there too: in the drive, with this one's image on a stick; on a stick,
#           with this disc going into a drive half way through; and alone. This one's own system is started
#           each time it's there, and the other one only when it isn't
#   rescue: no disc for so long that the rescue shell comes; then it goes in, and "exit" finds it (or
#           takes the one mounted by hand)
# The disc's system is a few lines that say they ran. (The late disc goes into a USB drive:
# the emulator's own, once opened while it's empty, has the kernel turn its interrupt off,
# "nobody cared", and works no more until the next start.)
# Runs inside the forge VM, with the disc's own busybox (or BUSYBOX=FILE):
#   scripts/tests/live-late-disc.sh [normal|late|stick|older|rescue]     -> PASS or FAIL, log in out/logs/
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
. "$ROOT/forge/lib.sh"
LOG="${LOG:-$ROOT/out/logs/live-late-disc.log}"
BB="${STAND_IN:-$BR/bin/busybox}"      # (for the stand-in system on the disc; the disc's first program has its own. STAND_IN=FILE: where there's no build root)
[ -x "$BB" ] || BB="$HOME/work/buildroot-ppc/bin/busybox"
[ -x "$BB" ] || { echo "no static busybox: bin/forge br emerge -1 sys-apps/busybox" >&2; exit 2; }
T="$(mktemp -d /var/tmp/live-late-disc.XXXXXX)" || exit 2
qpid=
trap '[ -z "$qpid" ] || kill "$qpid" 2>/dev/null; rm -rf "${T:?}"' EXIT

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
# (With the disc's own busybox, which forge/initramfs.sh builds, or BUSYBOX=FILE; the disc's system above has the build root's.)
SYSTEM="$T/cd/g4linux/root.sfs" BUSYBOX="${BUSYBOX:-}" OUT="$T/initramfs.xz" "$ROOT/forge/initramfs.sh" || exit 1
firewire_modules="$(xz -dc "$T/initramfs.xz" | cpio -it --quiet | grep -c '^lib/firewire-core.ko$')"      # (0: the kernel has FireWire built in)
if [ "${1:-older}" = older ]; then
  sed -i "s/the disc's system runs/the OLDER system runs/" "$T/sys/sbin/init"; mkdir -p "$T/older/g4linux"
  mksquashfs "$T/sys" "$T/older/g4linux/root.sfs" -noappend -all-root -quiet >/dev/null &&
    xorriso -as mkisofs -quiet -V G4LINUX -R -J -o "$T/older.iso" "$T/older" 2>/dev/null || exit 1
fi
mkdir -p "$(dirname "$LOG")"

# mac DRIVE...: the emulated G4 starts, with these drives
mac() {
  true > "$LOG"
  qemu-system-ppc -M mac99,via=pmu,usb=on -cpu 7450 -m 256 -nodefaults -vga std \
    -kernel "$ROOT/out/kernel/current/vmlinux" -initrd "$T/initramfs.xz" \
    -append "g4linux.live splash console=ttyS0 loglevel=4" "$@" \
    -monitor "unix:$T/monitor,server=on,wait=off" \
    -display none -chardev "socket,id=line,path=$T/line,server=on,wait=off,logfile=$LOG" -serial chardev:line 2>"$T/qemu.err" &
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
put_in() {   # the disc goes into the drive that was empty
  python3 - "$T/monitor" "$T/disc.iso" <<'PY'
import socket, sys, time
s = socket.socket(socket.AF_UNIX); s.connect(sys.argv[1])
time.sleep(.5); s.sendall(("change cd %s raw\n" % sys.argv[2]).encode())
time.sleep(1); s.close()
PY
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
  if [ "$firewire_modules" = 0 ]; then ! grep -q "FireWire" "$LOG"; check $? "FireWire is built into the kernel: nothing is loaded for it"
  else says 60 "looking on FireWire too"; check $? "on FireWire too, after a few seconds"; fi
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
  put_in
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
if [ "${1:-older}" = older ]; then
  stick="if=none,id=stick,readonly=on,format=raw"
  mac -drive "$cd,format=raw,file=$T/older.iso" -device "$inside" -drive "$stick,file=$T/disc.iso" -device usb-storage,drive=stick
  says 300 "the (disc's|OLDER) system runs"; grep -q "found it on /dev/sd" "$LOG" && grep -q "the disc's system runs" "$LOG"
  check $? "an older disc in the drive, this one's image on a stick: the stick's system starts"
  grep -a "another G4 Linux\|system runs" "$LOG"; off
  mac -drive "$stick,file=$T/older.iso" -device usb-storage,drive=stick -drive "$cd" -device usb-storage,drive=cd
  says 300 "another G4 Linux is on"; check $? "an older one on a stick, and a drive with no disc yet: seen, and not taken"
  sleep 10; ! grep -q "system runs" "$LOG"; check $? "nor ten seconds later"
  put_in; says 60 "the disc's system runs"; check $? "the disc goes in: its system starts"
  ! grep -q "OLDER" "$LOG"; check $? "and not the older one"; grep -a "system runs" "$LOG"; off
  mac -drive "$cd,format=raw,file=$T/older.iso" -device "$inside"
  says 300 "the OLDER system runs"; check $? "an older one alone: taken in the end"
  grep -a "another G4 Linux\|looking on FireWire\|system runs" "$LOG"; off
fi
if [ "${1:-rescue}" = rescue ]; then
  mac -drive "$cd" -device usb-storage,drive=cd
  says 600 "starting a rescue shell"; check $? "no disc: after a minute, the rescue shell"
  put_in; sleep 3; printf 'exit\n' | socat - "UNIX-CONNECT:$T/line" > /dev/null
  says 90 "the disc's system runs"; check $? "the disc goes in, \"exit\": it's found, and its system starts"
  off
  mac -drive "$cd" -device usb-storage,drive=cd
  says 600 "starting a rescue shell"; put_in; sleep 3
  printf 'mount -t iso9660 -o ro /dev/sr0 /mnt/cdrom\nexit\n' | socat - "UNIX-CONNECT:$T/line" > /dev/null
  says 90 "found it on /mnt/cdrom" && says 90 "the disc's system runs"; check $? "or it's mounted there by hand: that one is taken"
  off
fi
exit "$fail"
