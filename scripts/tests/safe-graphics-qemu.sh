#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Safe graphics in the emulated G4, from the CD to the desktop, at the 8 bits per pixel a real Mac's
# Open Firmware leaves: the whole desktop comes up, its picture is kept and its colours checked, then a
# text console and back. A normal start at 32 bits, and a Rage 128, for comparison. In the forge VM;
# each start is a machine of its own (1.25 GB of memory, no disk) and takes up to an hour (G4_WAIT
# minutes), so with -j they run side by side.
#
#   safe-graphics-qemu.sh [-j HOW-MANY-AT-ONCE] all|STEP... [ISO]
#     safe      Safe graphics, 8 bits (what the CD's menu starts)
#     firmware  the same, X not setting the palette: only the colours the kernel loaded through Open
#               Firmware, as on a chip whose palette offb can't set (needs G4_FBDEV_FW)
#     normal    the usual start, 32 bits
#     before    the same with the CD's own X driver and G4_KERNEL_BEFORE (out/kernel/current's if
#               not given); with "normal" too, their two pictures are compared
#     rage      the usual start on a Rage 128 Pro (aty128fb)
#     ragesafe  Safe graphics on it: aty128fb stays off, and Open Firmware's screen is there
#   G4_KERNEL=vmlinux      another kernel than out/kernel/current's
#   G4_MODULES=modules.tar its modules, added to the CD's system (without: none of a kernel the CD hasn't got)
#   G4_MEM=1024            megabytes of memory for each start (1280)
#   G4_FBDEV=fbdev_drv.so  another X fbdev driver than the CD's; G4_FBDEV_FW=... for "firmware"
# Pictures and logs: out/screens/safe-graphics/. It says ok or FAIL for each thing looked at.
set -u
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; WORK="${G4_WORK:-$HOME/work}"
OUT="${G4_SHOTS:-$ROOT/out/screens/safe-graphics}"
. "$ROOT/scripts/tests/own-procs.sh"
steps=() ISO=$ROOT/out/g4linux-public.iso jobs=1
usage() { sed -n '3,23p' "$0"; exit 2; }
while [ $# -gt 0 ]; do
	case "$1" in
		-j) jobs=${2:-}; [[ $jobs =~ ^[1-9]$ ]] || usage; shift ;;
		all) steps=(safe firmware normal before rage ragesafe) ;;
		safe|firmware|normal|before|rage|ragesafe) steps+=("$1") ;;
		*.iso) ISO=$1 ;;
		*) usage ;;
	esac; shift
done
[ ${#steps[@]} -gt 0 ] || usage
KERNEL=${G4_KERNEL:-$ROOT/out/kernel/current/vmlinux}
for f in "$ISO" "$KERNEL" "$WORK/live/initramfs.xz" ${G4_FBDEV:+"$G4_FBDEV"}; do [ -s "$f" ] || { echo "no $f" >&2; exit 2; }; done
mkdir -p "$OUT" "$WORK/tmp"; TOP=$(mktemp -d "$WORK/tmp/safe-graphics.XXXXXX"); T=$TOP; pids=()
trap 'for p in "${pids[@]}"; do kill "$p" 2>/dev/null; done; wait; rm -r "${TOP:?}"' EXIT
trap 'exit 1' INT TERM
# (Safe graphics' own arguments, from the CD's menu.)
SAFE=$(sed -n '/g4linux.graphics=safe/{s/.*g4linux.live //p;q;}' "$ROOT/live/cd/grub.cfg")
[ -n "$SAFE" ] || { echo "no Safe graphics in live/cd/grub.cfg" >&2; exit 2; }
# (Without the emulated card's own driver: a real Mac has none like it, and it would take the screen over from Open Firmware's, at 32 bits.)
SAFE="$SAFE modprobe.blacklist=bochs"
fail=0
check() { if eval "$2"; then echo "ok    $1"; else echo "FAIL  $1"; fail=1; fi; }

# (The disc's own busybox has only what its first program needs: what's added to that here has cp and the rest from a whole one, /busybox-whole: it answers to no name that begins otherwise.)
BB=${G4_BUSYBOX:-$HOME/work/buildroot-ppc/bin/busybox}; [ -x "$BB" ] || { echo "no static busybox: bin/forge br emerge -1 sys-apps/busybox" >&2; exit 2; }
cp "$BB" "$T/busybox-whole"

# Runs beside the CD's own system, and says on the serial port how far it has come.
cat > "$T/probe" <<'EOF'
#!/bin/sh
until [ -c /dev/ttyS0 ] && [ -r /proc/uptime ]; do sleep 1; done
# (The port is opened again for each thing said: as a part of the start-up ends, the kernel hangs up what's open on the console.)
say() { "$@" > /dev/ttyS0 2>&1; }
until pidof Xorg X >/dev/null; do sleep 2; done; say echo "== X started at $(cut -d' ' -f1 /proc/uptime)"
until pidof g4-shell >/dev/null; do sleep 3; done
sleep 90
facts() {
echo "== facts"
for f in /sys/class/graphics/fb[0-9]; do echo "fb: $(cat $f/name) $(cat $f/virtual_size) bpp $(cat $f/bits_per_pixel)"; done
dmesg | grep -iE 'aty128|offb|fb0|sleep' | head -20
grep -hE "Console is|can't change|drawing at|palette|Depth|initialization failed|\(EE\)" /var/log/Xorg.0.log | head -20
echo "mem_sleep: $(cat /sys/power/mem_sleep 2>/dev/null || echo none)"
echo "== DESKTOP at $(cut -d' ' -f1 /proc/uptime)"
}
# (Twice, half a minute apart, and the console in front once a minute: one of them could still be cut off by the last part's end.)
say facts; sleep 30; say facts
was=; n=0; while :; do a=$(cat /sys/class/tty/tty0/active); [ "$a" = "$was" ] && [ $((n % 60)) != 0 ] || say echo "== vt $a"; was=$a; n=$((n + 1)); sleep 1; done
EOF
printf '#!/bin/sh\n/probe &\nexec INIT "$@"\n' > "$T/start"
python3 - "$ROOT/live/initramfs/init" "$T/init" <<'PY'
import sys
s = open(sys.argv[1]).read(); line = 'exec switch_root /mnt/root "$init"'
assert s.count(line) == 1
s = s.replace(line, '''cp() { /busybox-whole cp "$@"; }; sed() { /busybox-whole sed "$@"; }; chmod() { /busybox-whole chmod "$@"; }
cp /probe /mnt/root/probe; sed "s#INIT#$init#" /start > /mnt/root/start; chmod 755 /mnt/root/probe /mnt/root/start
[ ! -s /fbdev_drv.so ] || cp /fbdev_drv.so /mnt/root/usr/lib/xorg/modules/drivers/fbdev_drv.so
[ ! -d /lib/modules ] || cp -a /lib/modules/. /mnt/root/usr/lib/modules/
exec switch_root /mnt/root /start''')
open(sys.argv[2], "w").write(s)
PY
chmod 755 "$T/init" "$T/probe" "$T/start"

shot() {   # shot NAME
	echo "screendump $T/s.ppm" | socat - "UNIX-CONNECT:$MON" > /dev/null 2>&1; sleep 3
	python3 -c 'import sys; from PIL import Image; Image.open(sys.argv[1]).save(sys.argv[2])' "$T/s.ppm" "$OUT/$1.png" && echo "      picture: $OUT/$1.png"
}
key() { echo "sendkey $1" | socat - "UNIX-CONNECT:$MON" > /dev/null 2>&1; }
nudge() { printf 'mouse_move 3 2\nmouse_move -3 -2\n' | socat - "UNIX-CONNECT:$MON" > /dev/null 2>&1; sleep 4; }      # (an idle desktop turns its screen off until the pointer moves)
said() { tr -d '\r' < "$LOG" | grep -qE "$1"; }
wait_for() { local n=0; until said "$1"; do [ $n -lt $2 ] && kill -0 "$QEMU_PG" 2>/dev/null || return 1; n=$((n + 5)); sleep 5; done; }
picture() {   # picture PNG WHAT...: many colours; "cube": only the 8-bit palette's; "like PNG": nearly the same
	python3 - "$@" <<'PY'
import sys
from PIL import Image, ImageChops
im = Image.open(sys.argv[1]).convert("RGB"); cols = im.getcolors(1 << 24); what = sys.argv[2]
if what == "many": sys.exit(not (len(cols) > 30 and max(cols)[0] < im.width * im.height * .97))
if what == "cube":     # (a VGA palette of 6 bits a colour can be 3 out)
    near = lambda v, step: min(v % step, step - v % step) <= 3
    bad = sum(n for n, c in cols if not (all(near(v, 51) for v in c) or all(near(v, 85) for v in c)))
    print("      %d colours, %.2f%% of the picture outside the palette" % (len(cols), 100. * bad / im.width / im.height))
    sys.exit(bad > im.width * im.height * .001)
d = ImageChops.difference(im, Image.open(sys.argv[3]).convert("RGB")).convert("L").point(lambda v: 255 * (v > 40))
p = 100. * d.histogram()[255] / im.width / im.height
print("      %.2f%% of the picture differs" % p); sys.exit(p > 5)
PY
}

one() {
	local step=$1 KERNEL=$KERNEL drv=${G4_FBDEV:-} video="-g 1024x768x32" args="quiet splash logo.nologo radeon.agpmode=-1 vt.global_cursor_default=0" home
	case "$step" in
		safe|firmware) video="-g 1024x768x8"; args=$SAFE ;;
		before) KERNEL=${G4_KERNEL_BEFORE:-$ROOT/out/kernel/current/vmlinux}; drv= ;;
		rage) video="-vga none -device ati-vga,model=rage128p" ;;
		ragesafe) video="-vga none -device ati-vga,model=rage128p"; args=$SAFE ;;
	esac
	[ "$step" != firmware ] || { drv=${G4_FBDEV_FW:-}; [ -s "$drv" ] || { echo "FAIL  firmware: give G4_FBDEV_FW"; fail=1; return; }; }
	echo "===== $step: $(basename "$ISO"), $KERNEL"
	LOG=$OUT/$step-serial.log; MON=$T/monitor; : > "$LOG"; rm -f "$MON" "$T/fbdev_drv.so"
	[ -z "$drv" ] || cp "$drv" "$T/fbdev_drv.so"
	[ "$step" = before ] || [ -z "${G4_MODULES:-}" ] || tar -xf "$G4_MODULES" -C "$T"
	(cd "$T" && { ls init probe start busybox-whole fbdev_drv.so 2>/dev/null; [ ! -d lib ] || find lib; } | cpio -o -H newc 2>/dev/null | xz --check=crc32 > extra.xz)
	cat "$WORK/live/initramfs.xz" "$T/extra.xz" > "$T/initrd.xz"
	# shellcheck disable=SC2086
	setsid nice -n 10 qemu-system-ppc -M mac99,via=pmu -cpu 7450 -m "${G4_MEM:-1280}" $video \
		-drive "file=$ISO,format=raw,if=ide,index=2,media=cdrom,readonly=on" -kernel "$KERNEL" -initrd "$T/initrd.xz" \
		-append "g4linux.live $args console=tty0 console=ttyS0" -display none -serial "file:$LOG" \
		-monitor "unix:$MON,server,nowait" > "$T/qemu.log" 2>&1 < /dev/null &
	QEMU_PG=$!
	if ! wait_for '^== DESKTOP' $((${G4_WAIT:-60} * 60)); then
		echo "FAIL  $step: no desktop; the last lines:"; tail -n 15 "$LOG" "$T/qemu.log"; shot "$step-stuck"; fail=1
		group_stop "$QEMU_PG"; QEMU_PG=; return
	fi
	tr -d '\r' < "$LOG" | sed -n '/^== X started/p; /^== facts/,/^== DESKTOP/p' | sed 's/^/      /'
	# (The shell runs, but in this slow emulator the screen can stay black with the pointer for minutes yet: up to 30 looks, and the picture to keep a minute after.)
	for i in $(seq 30); do nudge; shot "$step-desktop" > /dev/null; picture "$OUT/$step-desktop.png" many && break; sleep 20; done; sleep 60; nudge
	shot "$step-desktop"
	check "$step: a desktop on the screen" 'picture "$OUT/$step-desktop.png" many'
	check "$step: Sleep isn't offered (no \"deep\")" '! said "^mem_sleep:.*deep"'
	case "$step" in
		safe|firmware)
			check "$step: the screen is offb's, 8 bits" 'said "^fb: OFfb.* bpp 8$"'
			check "$step: X draws at 32 bits for it" 'said "drawing at 32bpp"'
			check "$step: only the palette's colours" 'picture "$OUT/$step-desktop.png" cube' ;;
		normal|before) check "$step: a 32-bit screen, drawn the old way" 'said "^fb: .* bpp 32$" && ! said "drawing at 32bpp"' ;;
		ragesafe) check "ragesafe: the screen is Open Firmware's, not aty128fb's" 'said "^fb: OFfb" && ! said "^fb: ATY"' ;;
		rage) check "rage: aty128fb has the chip, at 32 bits" 'said "^fb: ATY Rage128.* bpp 32$" && ! said "drawing at 32bpp"' ;;
	esac
	home=$(tr -d '\r' < "$LOG" | sed -n 's/^== vt tty//p' | tail -n 1)
	[ -n "$home" ] || { sleep 5; home=$(tr -d '\r' < "$LOG" | sed -n 's/^== vt tty//p' | tail -n 1); }
	key ctrl-alt-f2
	check "$step: a text console" 'wait_for "^== vt tty2" 60'; sleep 10; shot "$step-console"
	check "$step: the console isn't the desktop's picture" '! picture "$OUT/$step-console.png" like "$OUT/$step-desktop.png"'
	key "alt-f${home:-7}"; sleep 30; nudge; shot "$step-back"
	check "$step: the desktop is back as it was" 'picture "$OUT/$step-back.png" like "$OUT/$step-desktop.png"'
	group_stop "$QEMU_PG"; QEMU_PG=
}
# Each start in a folder and a shell of its own, which stops its own machine whatever happens;
# what it has to say comes out in one piece when it ends.
run() {   # run STEP
	T=$TOP/$1; mkdir "$T"; cp "$TOP"/{init,probe,start,busybox-whole} "$T/"; QEMU_PG=; pids=(); fail=0
	trap 'group_stop "$QEMU_PG"' EXIT; trap 'exit 1' INT TERM
	one "$1" > "$T/said" 2>&1; cat "$T/said"; exit "$fail"
}
for s in "${steps[@]}"; do
	while [ "$(jobs -pr | wc -l)" -ge "$jobs" ]; do sleep 2; done
	run "$s" & pids+=($!)
done
for p in "${pids[@]}"; do wait "$p" || fail=1; done; pids=()
if [[ " ${steps[*]} " = *" normal "* && " ${steps[*]} " = *" before "* ]]; then
	check "the 32-bit desktop looks the same as before" 'picture "$OUT/normal-desktop.png" like "$OUT/before-desktop.png"'
fi
[ "$fail" = 0 ] && echo "all ok"; exit "$fail"
