#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The Browser on a page of photographs, on the live disc in the emulated G4, scrolled, with
# what its processes said. (An emulated Mac, so the disc's own programs, all of them.)
# usage: browser-disc.sh ISO [URL] [MINUTES]    in the VM. MINUTES (30): on the page, once the
#        Browser has had 25 minutes to load it. Out: out/logs/browser-*.log, out/screens/web-*.png.
# It fails if no web process comes, or if it is replaced or goes. Whether the photographs are
# there is for a person to see: look at the pictures.
set -u
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; WORK="${G4_WORK:-$HOME/work}"
ISO=$1; URL=${2:-https://commons.wikimedia.org/wiki/Commons:Featured_pictures/Places/Natural}; ON=${3:-30}
LOG=$ROOT/out/logs/browser-serial.log; SHOTS=$ROOT/out/screens; T=$(mktemp -d); : > "$LOG"; rm -f "$SHOTS"/web-*.png
qpid=; trap '[ -z "$qpid" ] || kill "$qpid" 2>/dev/null; rm -rf "$T"' EXIT
say() { echo "== $* ($(date +%H:%M:%S))"; }

# (The disc's own busybox has only what its first program needs: what's added to that here has cp and the rest from a whole one, /busybox-whole: it answers to no name that begins otherwise.)
BB=${G4_BUSYBOX:-$HOME/work/buildroot-ppc/bin/busybox}; [ -x "$BB" ] || { echo "no static busybox: bin/forge br emerge -1 sys-apps/busybox" >&2; exit 2; }

# In the emulated Mac: every half minute the web processes, and all that's new in the
# session's log and the kernel's, on the serial port.
cat > "$T/watch" <<'IN'
#!/bin/sh
sleep 20; seen=0; k=0
while sleep 30; do
	echo "WEB $(date +%T) $(ps -eo pid=,rss=,time=,comm= | grep WebKitWeb | tr -s ' \n' ' ')"
	f=/home/live/.local/share/g4linux/session.log
	n=$(cat $f 2>/dev/null | wc -l); [ "$n" -ge "$seen" ] || seen=0
	[ "$n" = "$seen" ] || tail -n +$((seen + 1)) $f | sed 's/^/SESSION /'; seen=$n
	n=$(dmesg | wc -l); [ "$n" = "$k" ] || dmesg | tail -n +$((k + 1)) | sed 's/^/KERNEL /'; k=$n
	free -m | sed -n 's/^Mem: */MEM /p'
done > /dev/ttyS0 2>&1
IN
python3 - "$ROOT/live/initramfs/init" "$T/init" <<'PY'
import sys
s = open(sys.argv[1]).read(); line = 'exec switch_root /mnt/root "$init"'
assert s.count(line) == 1
# (Without the Welcome window, which would lie over the page and take its keys.)
add = 'cp() { /busybox-whole cp "$@"; }; mkdir -p /mnt/root/etc/skel/.config/g4linux; : > /mnt/root/etc/skel/.config/g4linux/live-welcomed; cp /g4-watch /mnt/root/usr/sbin/g4-watch; echo "w0:12345:respawn:/usr/sbin/g4-watch" >> /mnt/root/etc/inittab\n'
open(sys.argv[2], "w").write(s.replace(line, add + line))
PY
[ -s "$T/init" ] || { echo "FAILED: the live start-up isn't as this test knows it"; exit 1; }
mv "$T/watch" "$T/g4-watch"; chmod 755 "$T/init" "$T/g4-watch"
(cd "$T" && cp "$BB" busybox-whole && printf 'init\ng4-watch\nbusybox-whole\n' | cpio -o -H newc 2>/dev/null | xz --check=crc32 > extra.xz)
cat "$WORK/live/initramfs.xz" "$T/extra.xz" > "$T/initrd.xz"
qemu-system-ppc -M mac99,via=pmu -cpu 7450 -m "${G4_QEMU_MEM:-1280}" -g 1024x768x32 \
	-netdev user,id=n0 -device sungem,netdev=n0 -drive "file=$ISO,format=raw,if=ide,index=2,media=cdrom,readonly=on" \
	-kernel "$ROOT/out/kernel/current/vmlinux" -initrd "$T/initrd.xz" \
	-append "g4linux.live quiet splash logo.nologo vt.global_cursor_default=0 g4linux.open=g4-browser,$URL" \
	-display none -serial "file:$LOG" -monitor "unix:$T/mon,server,nowait" 2> "$ROOT/out/logs/browser-qemu.log" &
qpid=$!
{ echo -1000 | sudo -n tee "/proc/$qpid/oom_score_adj" >/dev/null; } 2>/dev/null || true
mon() { echo "$1" | socat - "UNIX-CONNECT:$T/mon" >/dev/null 2>&1; }
n=0; shot() {
	n=$((n + 1)); mon "screendump $T/s.ppm"; sleep 2
	python3 -c 'import sys; from PIL import Image; Image.open(sys.argv[1]).save(sys.argv[2])' "$T/s.ppm" "$SHOTS/web-$(printf %03d $n)-$1.png"
}
alive() { kill -0 "$qpid" 2>/dev/null || { echo "FAILED: the emulator stopped"; exit 1; }; }
web() { grep -a '^WEB' "$LOG" | tail -n 1 | tr ' ' '\n' | grep -c WebKitWebProces; }

say "starting"; end=$(($(date +%s) + 3600))
until [ "$(web)" -gt 0 ]; do
	alive; sleep 30; shot start
	[ "$(date +%s)" -lt $end ] || { echo "FAILED: no web process within an hour"; exit 1; }
done
say "the Browser has a web process"
for i in $(seq 25); do alive; mon "sendkey shift"; sleep 57; shot load; done   # (Shift: the display would sleep)
# A click in the middle of the page (the pointer starts there), so the keys go to it.
mon "mouse_button 1"; sleep 0.3; mon "mouse_button 0"; sleep 5; shot clicked
first=$(grep -a '^WEB.*WebKitWebProces' "$LOG" | tail -n 1); say "on the page: $first"
# Down the page a screen a minute, then back up for the last third.
for i in $(seq "$ON"); do
	alive; if [ "$i" -le $((ON * 2 / 3)) ]; then mon "sendkey pgdn"; else mon "sendkey pgup"; fi
	sleep 57; shot page
done
last=$(grep -a '^WEB' "$LOG" | tail -n 1); say "at the end:  $last"
pids() { tr ' ' '\n' <<<"$1" | paste -sd' ' | grep -oE '[0-9]+ [0-9]+ [0-9:-]+ WebKitWebProces' | cut -d' ' -f1 | sort; }
gone=$(comm -23 <(pids "$first") <(pids "$last"))
grep -aE '^(SESSION|KERNEL)' "$LOG" | grep -aiE 'webkit|web process|g4-browser|segfault|trap|unhandled signal|killed|out of memory|illegal|gstreamer' > "$ROOT/out/logs/browser-said.log"
say "$(wc -l < "$ROOT/out/logs/browser-said.log") lines about the Browser in out/logs/browser-said.log"
[ -n "$(pids "$first")" ] && [ -z "$gone" ] || { echo "FAILED: a web process went: $gone"; exit 1; }
say "PASS so far as a script can tell: the web process lasted; look at out/screens/web-*.png"
