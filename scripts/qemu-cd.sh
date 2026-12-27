#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Boot the G4 Linux CD (out/g4linux.iso) in the emulated G4. Runs inside the
# forge VM: `bin/forge qemu-cd [options]`.
#
#   (no options)     the whole way, as on the PowerBook: Open Firmware, GRUB,
#                    then the live desktop. The screen is a VNC display: on the
#                    Mac, open vnc://localhost:5901 (Finder: Go > Connect to Server).
#   --check          unattended: boot, take screenshots into out/screens/,
#                    and report what the serial console saw
#   --direct         skip Open Firmware and GRUB: boot out/'s kernel and
#                    initramfs straight away (faster; serial console)
#   --append ARGS    extra kernel arguments (with --direct)
#   --disk FILE      also attach FILE as the hard disk (an 8 GB one is made if missing)
#   --from-disk      boot the hard disk instead of the CD (after installing)
#   --boot-path PATH the same, but from this Open Firmware path (another partition: 'hd:7,\\:tbxi')
#   --minutes N      how long --check waits (default 12)
#   --iso FILE       another CD image (default out/g4linux.iso)
#   --mac-burned     the CD image is a disc as macOS can burn it (scripts/tests/macos-burn.py):
#                    only the HFS+ side, which this firmware can read and starts as a Mac does
#   --until REGEX    with --check: done as soon as the serial console says REGEX
#   --until-desktop  with --check: done once the whole desktop is there: its menu bar
#                    and its Dock, in four pictures running
#   --login PASSWORD with --check, after start-up: type PASSWORD into the login
#                    window (up for three minutes, or the time is up), go through a new
#                    account's Setup Assistant, and photograph what follows until its
#                    menu bar and Dock are there too
#   --after N        ...for N minutes at most (default 30): without them by then it FAILED
#
# The emulated machine has the PowerBook's 1.25 GB of memory (G4_QEMU_MEM=MB: another
# amount) and its 1024x768 screen.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
WORK="${G4_WORK:-$HOME/work}"
ISO="$ROOT/out/g4linux.iso"
KERNEL="$ROOT/out/kernel/current/vmlinux"
INITRD="$WORK/live/initramfs.xz"

check=0; direct=0; burned=0; until_re=""; until_x=0; up=0; append=""; disk=""; from_disk=0; boot_path=""; minutes=12; login_pw=""; after=30
while [ $# -gt 0 ]; do
  case "$1" in
    --check) check=1 ;;
    --direct) direct=1 ;;
    --append) append="$2"; shift ;;
    --mac-burned) burned=1 ;;
    --until) until_re="$2"; shift ;;
    --until-desktop) until_x=1 ;;
    --login) login_pw="$2"; until_x=1; shift ;;
    --after) after="$2"; shift ;;
    --disk) disk="$2"; shift ;;
    --from-disk) from_disk=1 ;;
    --boot-path) from_disk=1; boot_path="$2"; shift ;;
    --minutes) minutes="$2"; shift ;;
    --iso) case "$2" in /*) ISO="$2" ;; *) ISO="$ROOT/$2" ;; esac; shift ;;
    *) echo "unknown option $1 (see the top of $0)" >&2; exit 2 ;;
  esac
  shift
done

QEMU=(qemu-system-ppc -M mac99,via=pmu -cpu 7450 -m "${G4_QEMU_MEM:-1280}" -g 1024x768x32
      -netdev user,id=n0 -device sungem,netdev=n0)
if [ "$from_disk" = 0 ]; then
  [ -f "$ISO" ] || { echo "no CD image: run bin/forge iso" >&2; exit 1; }
  QEMU+=(-drive "file=$ISO,format=raw,if=ide,index=2,media=cdrom,readonly=on")
fi
if [ -n "$disk" ]; then
  [ -f "$disk" ] || truncate -s 8G "$disk"
  QEMU+=(-drive "file=$disk,format=raw,if=ide,index=0")
fi
if [ "$direct" = 1 ]; then
  QEMU+=(-kernel "$KERNEL" -initrd "$INITRD"
         -append "g4linux.live console=tty0 console=ttyS0 $append")
elif [ "$from_disk" = 1 ]; then
  # The installer puts GRUB on the disk's HFS bootstrap partition as
  # System/Library/CoreServices/grub.elf, and sets a real Mac's boot-device to
  # it the same way ("hd:2,\\System\\...\\grub.elf"). OpenBIOS has no NVRAM for
  # it to set, so it is given it here. (The blessed folder and BootX, for the
  # Option-key picker, are checked by scripts/tests/check-bootstrap.sh.)
  bootpart=$(parted -sm "$disk" print 2>/dev/null | awk -F: '$6 == "bootstrap" { print $1 }' | tail -n 1)
  [ -n "$boot_path" ] || boot_path="hd:${bootpart:-2},\\System\\Library\\CoreServices\\grub.elf"
  QEMU+=(-boot c -prom-env "boot-device=$boot_path")
else
  # (A disc macOS burned: its HFS+ volume is one OpenBIOS does read, so the blessed folder's
  # "tbxi" file, BootX, starts GRUB, as on a Mac.)
  # A PowerBook holding C starts BootX from the CD's HFS+ side (checked with
  # macOS: blessed folder, type tbxi), and BootX starts GRUB. The emulator's
  # firmware, OpenBIOS, can't read that HFS+ volume ("mac-parts: Unable to
  # determine filesystem"), and won't run a CHRP script at power-on, so it is
  # pointed at the same GRUB on the ISO 9660 side.
  if [ "$burned" = 1 ]; then QEMU+=(-boot d -prom-env 'boot-device=cd:2,\\:tbxi')
  else QEMU+=(-boot d -prom-env 'boot-device=cd:,\boot\grub\powerpc.elf'); fi
fi

if [ "$check" = 0 ]; then
  echo "Emulated G4 starting; its screen is vnc://localhost:5901 (quit: Ctrl-C here)"
  exec "${QEMU[@]}" -display vnc=127.0.0.1:1 -serial mon:stdio
fi

# ---- Unattended check ----
LOG="$ROOT/out/logs/qemu-cd.log"
SHOTS="$ROOT/out/screens"
SOCK="$(mktemp -u /tmp/g4-qemu.XXXXXX)"
mkdir -p "$(dirname "$LOG")" "$SHOTS"; : > "$LOG"
rm -f "$SHOTS"/cd-*.png
"${QEMU[@]}" -display none -serial "file:$LOG" -monitor "unix:$SOCK,server,nowait" \
  2> "$ROOT/out/logs/qemu-cd-stderr.log" &
qpid=$!
trap 'kill $qpid 2>/dev/null || true; rm -f "$SOCK"' EXIT
# If the VM runs out of memory, a compiler goes rather than a two-hour test (it did, twice).
{ echo -1000 | sudo -n tee "/proc/$qpid/oom_score_adj" >/dev/null; } 2>/dev/null || true

shot() {   # shot NAME: save the emulated screen as out/screens/NAME.png
  local ppm="$WORK/screen.ppm"
  rm -f "$ppm"
  echo "screendump $ppm" | socat - "UNIX-CONNECT:$SOCK" >/dev/null 2>&1 || return 0
  sleep 2
  [ -s "$ppm" ] && python3 -c 'import sys; from PIL import Image; Image.open(sys.argv[1]).save(sys.argv[2])' \
    "$ppm" "$SHOTS/$1.png" && echo "   screenshot: out/screens/$1.png"
}

# type_text TEXT: key by key through QEMU's monitor (letters, digits, - . _ and spaces)
type_text() {
  local s="$1" i c k
  for ((i = 0; i < ${#s}; i++)); do
    c="${s:i:1}"
    case "$c" in
      [a-z0-9]) k="$c" ;;
      [A-Z]) k="shift-$(printf '%s' "$c" | tr 'A-Z' 'a-z')" ;;
      ' ') k=spc ;; '-') k=minus ;; '.') k=dot ;; '_') k=shift-minus ;;
      *) continue ;;
    esac
    echo "sendkey $k" | socat - "UNIX-CONNECT:$SOCK" >/dev/null 2>&1
    sleep 0.3
  done
}

# desktop_drawn PICTURE: the menu bar (a light strip across the top) and the Dock (lighter than the
# wallpaper well to its left, with icons' colours: an installed Mac's Dock begins at x=324, the live
# disc's at 457). Wallpaper and a window alone aren't a desktop.
desktop_drawn() {
  python3 - "$1" <<'PY'
import sys
from PIL import Image, ImageStat
im = Image.open(sys.argv[1]).convert("RGB"); w, h = im.size
if (w, h) != (1280, 800): sys.exit(1)
bar = im.crop((0, 2, w, 19)).convert("L"); light = sum(bar.histogram()[200:]) / (w * 17)
def mean(box): return ImageStat.Stat(im.crop(box).convert("L")).mean[0]
dock = im.crop((470, 755, 810, 795)); sat = dock.convert("HSV").split()[1].histogram()
vivid = sum(sat[150:]) / (340 * 40); beside = mean((200, 755, 315, 795))
print(f"bar {light:.2f} dock {mean((470, 755, 810, 795)):.0f} beside {beside:.0f} vivid {vivid:.2f}")
sys.exit(not (light > 0.85 and mean((470, 755, 810, 795)) > beside + 25 and vivid > 0.10))
PY
}
# assistant_up PICTURE: the Setup Assistant's blue button, at the bottom right of its window (a first
# login's pages: appearance, wallpaper, Help Improve G4 Linux, Get Started; Return goes on from each).
assistant_up() {
  python3 - "$1" <<'PY'
import sys
from PIL import Image
im = Image.open(sys.argv[1]).convert("RGB")
if im.size != (1280, 800): sys.exit(1)
px = list(im.crop((914, 658, 1024, 682)).getdata())
blue = sum(1 for r, g, b in px if r < 70 and 90 < g < 160 and b > 200) / len(px)
print(f"blue {blue:.2f}"); sys.exit(not blue > 0.5)
PY
}
key_shift() { echo "sendkey shift" | socat - "UNIX-CONNECT:$SOCK" >/dev/null 2>&1 || true; }   # (wakes a display that sleeps)

start=$(date +%s); n=0; verdict=TIMEOUT
while :; do
  [ "$until_x" = 0 ] || key_shift
  sleep 30; n=$((n + 1))
  elapsed=$(( $(date +%s) - start ))
  kill -0 "$qpid" 2>/dev/null || { verdict=EXITED; break; }
  shot "cd-$(printf %02d $n)"
  if grep -qE "Kernel panic|rescue shell" "$LOG"; then verdict=FAILED; break; fi
  if grep -q "login:" "$LOG"; then verdict=PASS; shot "cd-$(printf %02d $n)-login"; break; fi
  if [ -n "$until_re" ] && grep -aqE "$until_re" "$LOG"; then verdict="PASS ($until_re)"; break; fi
  if [ "$until_x" != 0 ]; then
    pic="$SHOTS/cd-$(printf %02d $n).png"; ok=0
    # (The login window: thousands of colours, the start-up screens a few hundred.)
    if [ -n "$login_pw" ]; then colours=$(identify -format %k "$pic" 2>/dev/null || true); [ "${colours:-0}" -le 5000 ] || ok=1
    else ! desktop_drawn "$pic" >/dev/null 2>&1 || ok=1; fi
    if [ "$ok" = 1 ]; then up=$((up + 1)); else up=0; fi
    [ "$up" -lt $([ -n "$login_pw" ] && echo 6 || echo 4) ] || { verdict="DESKTOP UP"; [ -z "$login_pw" ] || verdict="LOGIN WINDOW UP"; break; }
  fi
  [ "$elapsed" -ge $((minutes * 60)) ] && break
done
# A quiet start-up shows no login prompt on the serial console: try the login
# window anyway once the time is up, unless the machine stopped.
if { [ "$verdict" = PASS ] || [ "$verdict" = TIMEOUT ] || [ "$verdict" = "LOGIN WINDOW UP" ]; } && [ -n "$login_pw" ]; then
  # The login window comes up a little after the console's login prompt.
  [ "$verdict" = PASS ] && sleep 150
  shot "cd-login-window"
  # Into the password box first (the login window sits in the middle; the
  # pointer starts there too), so the keys go to it.
  for m in "mouse_move 0 60" "mouse_move 0 60" "mouse_move 0 40" "mouse_button 1" "mouse_button 0"; do
    echo "$m" | socat - "UNIX-CONNECT:$SOCK" >/dev/null 2>&1; sleep 0.5
  done
  sleep 1; shot "cd-login-clicked"
  type_text "$login_pw"; sleep 1; shot "cd-login-typed"
  echo "sendkey ret" | socat - "UNIX-CONNECT:$SOCK" >/dev/null 2>&1
  up=0
  for t in $(seq 1 $((after * 2))); do
    key_shift; sleep 28; shot "cd-desktop-$(printf %02d "$t")"
    kill -0 "$qpid" 2>/dev/null || { verdict=EXITED; break; }
    pic="$SHOTS/cd-desktop-$(printf %02d "$t").png"
    if desktop_drawn "$pic"; then up=$((up + 1)); else up=0; fi
    if assistant_up "$pic" >/dev/null 2>&1; then
      echo "   the Setup Assistant is up: Return"; echo "sendkey ret" | socat - "UNIX-CONNECT:$SOCK" >/dev/null 2>&1 || true
    fi
    [ "$up" -lt 4 ] || break
  done
  if [ "$up" -ge 4 ]; then verdict="PASS (logged in, the desktop complete)"
  elif [ "$verdict" != EXITED ]; then verdict="FAILED: no complete desktop $after minutes after the login"; fi
  echo "== after the login: look at out/screens/cd-desktop-*.png =="
fi
echo "== $verdict after $(( $(date +%s) - start ))s (emulated) =="
grep -E "^g4linux|g4-live|g4-install|Welcome to|login:" "$LOG" | tail -20 || true
[ "$verdict" = EXITED ] && { echo "--- QEMU's errors ---"; cat "$ROOT/out/logs/qemu-cd-stderr.log"; }
echo "--- last 15 lines of out/logs/qemu-cd.log ---"; tail -15 "$LOG"
