#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# g4-graphics, on pretend machines: each G4 laptop's graphics chip, as the kernel
# shows it in /sys, must get the right X driver; anything else is left to X.
#   scripts/tests/graphics-detect.sh
set -u
cd "$(dirname "$0")/../.."
pass=0; fail=0
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
# machine NAME DRIVER VENDOR DEVICE: a /sys with a host bridge, the display chip, and USB.
machine() {
	local s="$T/$1/sys" d
	mkdir -p "$s/bus/pci/drivers/$2" "$s/bus/pci/drivers/ohci-pci"
	d="$s/bus/pci/devices/0000:00:0b.0"; mkdir -p "$d"
	echo 0x060000 > "$d/class"; echo 0x106b > "$d/vendor"; echo 0x0034 > "$d/device"
	d="$s/bus/pci/devices/0000:00:10.0"; mkdir -p "$d"
	echo 0x030000 > "$d/class"; echo "$3" > "$d/vendor"; echo "$4" > "$d/device"
	[ "$2" = none ] || ln -s "../../../bus/pci/drivers/$2" "$d/driver"
	d="$s/bus/pci/devices/0001:10:1a.0"; mkdir -p "$d"
	echo 0x0c0310 > "$d/class"; echo 0x106b > "$d/vendor"; echo 0x0035 > "$d/device"
	ln -s "../../../bus/pci/drivers/ohci-pci" "$d/driver"
}
expect() {
	local name="$1" want="$2" got
	G4_SYSFS="$T/$name/sys" G4_XORG_DIR="$T/$name/xorg" branding/system/g4-graphics
	got=$(sed -n 's/^\tDriver "\(.*\)"/\1/p' "$T/$name/xorg/10-g4-graphics.conf" 2>/dev/null)
	if [ "$got" = "$want" ]; then echo "ok   $name: ${want:-left to X}"; pass=$((pass + 1));
	else echo "FAIL $name: wanted '${want:-left to X}', got '${got:-nothing}'"; fail=$((fail + 1)); fi
}
machine pb12-fx5200 nouveau 0x10de 0x0329;     expect pb12-fx5200 nouveau
machine pb17-gf4-440 nouveau 0x10de 0x0179;    expect pb17-gf4-440 nouveau
machine pb15-9700 radeon 0x1002 0x4e56;        expect pb15-9700 radeon
machine ibook-9200 radeon 0x1002 0x5c63;       expect ibook-9200 radeon
machine ti-rage128 aty128fb 0x1002 0x4c46;     expect ti-rage128 fbdev
machine qemu-vga bochs-drm 0x1234 0x1111;      expect qemu-vga ""
# A driver X doesn't know is left alone; and a moved disk's old file goes.
mkdir -p "$T/qemu-vga/xorg"; echo stale > "$T/qemu-vga/xorg/10-g4-graphics.conf"; expect qemu-vga ""
grep -q 'Option "fbdev" "/dev/fb0"' "$T/ti-rage128/xorg/10-g4-graphics.conf" &&
	{ echo "ok   ti-rage128: on /dev/fb0"; pass=$((pass + 1)); } || { echo "FAIL ti-rage128: no framebuffer"; fail=$((fail + 1)); }
# The 3D each chip gets: Mesa Amber over DRI2 for the Radeons before the 9500, from the
# kernel's family line or, when that has left the log, the chip's PCI id; today's Mesa
# over DRI3 for the others, the 12-inch's GeForce FX among them, as before.
mkdir -p "$T/root/usr/lib"; touch "$T/root/usr/lib/libGLX_amber.so.0"
gl() {   # NAME KERNEL-LOG-LINE: the DRI and GLX vendor options written
	printf '%s\n' "$2" > "$T/$1/dmesg"
	G4_SYSFS="$T/$1/sys" G4_XORG_DIR="$T/$1/xorg" G4_ROOT="$T/root" G4_DMESG="cat $T/$1/dmesg" branding/system/g4-graphics
	sed -n 's/^\tOption "DRI" "\(.\)"/DRI\1/p; s/^\tOption "GlxVendorLibrary" "\(.*\)"/\1/p' "$T/$1/xorg/10-g4-graphics.conf" | tr '\n' ' '
}
check() {   # WHAT GOT WANTED
	if [ "$2" = "$3" ]; then echo "ok   $1"; pass=$((pass + 1));
	else echo "FAIL $1: wanted '$3', got '$2'"; fail=$((fail + 1)); fi
}
check "ibook-9200, the kernel's line: Amber, DRI2" "$(gl ibook-9200 '[drm] initializing kernel modesetting (RV280 0x1002:0x5C63 0x106B:0x0000 0x01).')" "DRI2 amber "
check "ibook-9200, no line in the log: Amber, DRI2, by its PCI id" "$(gl ibook-9200 '')" "DRI2 amber "
machine ti-9000 radeon 0x1002 0x4c66
check "ti-9000 (RV250), no line in the log: Amber, DRI2" "$(gl ti-9000 '')" "DRI2 amber "
check "pb15-9700, no line in the log: today's Mesa, DRI3" "$(gl pb15-9700 '')" "DRI3 "
check "pb12-fx5200, the kernel's line: today's Mesa, DRI3" "$(gl pb12-fx5200 'nouveau 0000:00:10.0: NVIDIA NV34 (034900a1)')" "DRI3 "
check "pb12-fx5200, no line in the log: the same" "$(gl pb12-fx5200 '')" "DRI3 "
# The desktop G4s and the GeForce4 Go PowerBooks: the X driver for each card, and
# its 3D from the kernel's line or, without it, the card's PCI id.
machine imac15-gf2mx nouveau 0x10de 0x0110;    expect imac15-gf2mx nouveau
machine imac17-gf4mx nouveau 0x10de 0x0189;    expect imac17-gf4mx nouveau
machine pb12-gf4-420 nouveau 0x10de 0x0179;    expect pb12-gf4-420 nouveau
# Apple's GeForce 4 MX and Go that the kernel left to Open Firmware (no driver, Apple's table there): X draws on its
# screen, without OpenGL, and at once. A PC's card, the 17-inch iMac of 2002, one whose driver was asked for: as before.
left() {   # NAME DEVICE MODEL WORDS TABLE: X's driver, and whether GLX is off
	machine "$1" none 0x10de "$2"; local d="$T/$1/sys/bus/pci/devices/0000:00:10.0"
	mkdir -p "$d/of_node" "$T/$1/dt"; [ -z "$5" ] || : > "$d/of_node/NVDA,BMP"
	printf '%s\0MacRISC2\0' "$3" > "$T/$1/dt/compatible"; echo "$4" > "$T/$1/cmdline"
	G4_SYSFS="$T/$1/sys" G4_DT="$T/$1/dt" G4_CMDLINE="$T/$1/cmdline" G4_XORG_DIR="$T/$1/xorg" branding/system/g4-graphics
	sed -n 's/^\tDriver "\(.*\)"/\1/p; s/^\tOption "GLX" "Disable"/no-GLX/p' "$T/$1/xorg/10-g4-graphics.conf" 2>/dev/null | tr '\n' ' '
}
s0=$(date +%s%N)
check "a GeForce 4 MX left to Open Firmware: fbdev, no OpenGL" "$(left qs-gf4mx 0x0171 PowerMac3,5 quiet yes)" "fbdev no-GLX "
check "a GeForce 4 420 Go: the same" "$(left pb61 0x0179 PowerBook6,1 quiet yes)" "fbdev no-GLX "
ms=$(( ($(date +%s%N) - s0) / 1000000 )); [ $ms -lt 2000 ]; check "...without waiting for a driver ($ms ms)" $? 0
check "...started with its own driver, which didn't come: left to X" "$(left qs-own 0x0171 PowerMac3,5 "quiet nouveau.modeset=1 g4linux.graphics=own" yes)" ""
check "a PC's GeForce 4 MX: left to X" "$(left qs-pc 0x0171 PowerMac3,5 quiet "")" ""
check "the 17-inch iMac G4 of 2002: left to X" "$(left imac45 0x0171 PowerMac4,5 quiet yes)" ""
machine pm-gf3 nouveau 0x10de 0x0202;          expect pm-gf3 nouveau
machine pm-gf4ti nouveau 0x10de 0x0253;        expect pm-gf4ti nouveau
machine imac20-fx5200u nouveau 0x10de 0x0322;  expect imac20-fx5200u nouveau
machine cube-rage128pro aty128fb 0x1002 0x5046; expect cube-rage128pro fbdev
machine pci-g4-rage128 aty128fb 0x1002 0x5246; expect pci-g4-rage128 fbdev
machine cube-offb none 0x1002 0x5046;          expect cube-offb fbdev
machine radeon-unbound none 0x1002 0x5157;     expect radeon-unbound ""
machine qs-radeon7500 radeon 0x1002 0x5157;    expect qs-radeon7500 radeon
machine mdd-9000pro radeon 0x1002 0x4966;      expect mdd-9000pro radeon
machine pm-9800pro radeon 0x1002 0x4e48;       expect pm-9800pro radeon
check "imac15-gf2mx (NV11), the kernel's line: Amber, DRI2" "$(gl imac15-gf2mx 'nouveau 0000:00:10.0: NVIDIA NV11 (011000b2)')" "DRI2 amber "
check "imac15-gf2mx (NV11), no line in the log: Amber, DRI2, by its PCI id" "$(gl imac15-gf2mx '')" "DRI2 amber "
check "imac17-gf4mx (NV18), no line in the log: Amber, DRI2" "$(gl imac17-gf4mx '')" "DRI2 amber "
check "pb12-gf4-420 (NV17), no line in the log: Amber, DRI2" "$(gl pb12-gf4-420 '')" "DRI2 amber "
check "pm-gf3 (NV20), no line in the log: Amber, DRI2" "$(gl pm-gf3 '')" "DRI2 amber "
check "pm-gf4ti (NV25), the kernel's line: Amber, DRI2" "$(gl pm-gf4ti 'nouveau 0000:00:10.0: NVIDIA NV25 (025000a2)')" "DRI2 amber "
check "imac20-fx5200u (NV34), no line in the log: today's Mesa, DRI3" "$(gl imac20-fx5200u '')" "DRI3 "
check "qs-radeon7500 (RV200), no line in the log: Amber, DRI2" "$(gl qs-radeon7500 '')" "DRI2 amber "
check "mdd-9000pro (RV250), no line in the log: Amber, DRI2" "$(gl mdd-9000pro '')" "DRI2 amber "
check "pm-9800pro (R350), no line in the log: today's Mesa, DRI3" "$(gl pm-9800pro '')" "DRI3 "
check "cube-rage128pro: fbdev, no DRI" "$(gl cube-rage128pro '')" ""
# Page flips off where the compositor draws over DRI3; the Radeons on Amber as they were.
# Each driver by its own name for it (nouveau's and ati's option tables): an option it doesn't know is only a warning in its log.
flips() { sed -n 's/^\tOption "\([A-Za-z]*PageFlip\)" "off"$/\1/p' "$T/$1/xorg/10-g4-graphics.conf" | tr '\n' ' '; }
check "pb15-9700: no page flips" "$(flips pb15-9700)" "EnablePageFlip "
check "pb12-fx5200: no page flips" "$(flips pb12-fx5200)" "PageFlip "
check "ibook-9200 (Amber): left as it was" "$(flips ibook-9200)" ""
# The Rage 128's screen in its monitor's size (g4-fb-size; which size: scripts/tests/fb-size.py).
printf '#!/bin/sh\nprintf "Section \\"Screen\\"\\n\\tIdentifier \\"G4 screen\\"\\nEndSection\\n"\n' > "$T/fb-size"; printf '#!/bin/sh\nexit 0\n' > "$T/fb-none"; chmod 755 "$T/fb-size" "$T/fb-none"
screens() { G4_FB_SIZE="$T/$2" G4_SYSFS="$T/$1/sys" G4_XORG_DIR="$T/$1/xorg" branding/system/g4-graphics; echo "$(grep -c '^Section "Device"' "$T/$1/xorg/10-g4-graphics.conf") $(grep -c '^Section "Screen"' "$T/$1/xorg/10-g4-graphics.conf")"; }
check "cube-rage128pro, a monitor that asks for more: our Device and its Screen" "$(screens cube-rage128pro fb-size)" "1 1"
check "cube-rage128pro, nothing to ask for: our Device alone" "$(screens cube-rage128pro fb-none)" "1 0"
check "cube-rage128pro, without the program: our Device alone" "$(screens cube-rage128pro gone)" "1 0"
check "pb15-9700: never asked" "$(screens pb15-9700 fb-size)" "1 0"
printf 'Section "Screen"\n\tIdentifier "Mine"\nEndSection\n' > "$T/cube-rage128pro/xorg/30-mine.conf"
check "cube-rage128pro, a Screen of the person's own: none of ours" "$(screens cube-rage128pro fb-size)" "1 0"
# A Device section of the person's own: never touched, and none of ours beside it.
own="$T/pb15-9700/xorg/20-graphics.conf"; ours="$T/pb15-9700/xorg/10-g4-graphics.conf"
printf '  section "Device"\n\tIdentifier "Mine"\n\tDriver "modesetting"\nEndSection\n' > "$own"; was=$(cksum < "$own")
gfx() { printf '%s\n' "$1" > "$T/cmdline"; G4_CMDLINE="$T/cmdline" G4_SYSFS="$T/pb15-9700/sys" G4_XORG_DIR="$T/pb15-9700/xorg" G4_ROOT="$T/root" G4_DMESG=true branding/system/g4-graphics; }
gfx ""; gfx ""
check "own 20-graphics.conf: untouched after two starts" "$(cksum < "$own")" "$was"
check "own 20-graphics.conf: no Device of ours" "$(grep -c '^Section "Device"' "$ours")" 0
gfx "g4linux.graphics=nogl"; check "own file, GRUB's no-OpenGL: GLX still off" "$(grep -c '"GLX" "Disable"' "$ours")" 1
gfx "g4linux.graphics=safe"; check "own file, GRUB's Safe graphics: ours is back, and sorts first" "$(grep -c 'Driver "fbdev"' "$ours")" 1
printf 'Section "InputClass"\nEndSection\n' > "$own"; gfx ""
check "another file with no Device: ours as usual" "$(grep -c 'Driver "radeon"' "$ours")" 1
rm -f "$own"
# A Radeon with little memory and a large screen: X draws at 16 bits, or it wouldn't fit beside the console's picture; everywhere else as before.
little() {   # NAME DEVICE MEGABYTES CONSOLE-SIZE STRIDE CONNECTOR MODES: the depth written, or "as X does"
	local s="$T/$1/sys"; machine "$1" radeon 0x1002 "$2"
	mkdir -p "$s/class/graphics/fb0" "$s/class/drm/card0-$6" "$s/class/drm/card0-DVI-I-9"
	echo "$4" > "$s/class/graphics/fb0/virtual_size"; echo "$5" > "$s/class/graphics/fb0/stride"
	echo connected > "$s/class/drm/card0-$6/status"; printf '%s\n' $7 > "$s/class/drm/card0-$6/modes"
	echo disconnected > "$s/class/drm/card0-DVI-I-9/status"; echo 2560x1600 > "$s/class/drm/card0-DVI-I-9/modes"
	{ [ -z "$3" ] || echo "[drm] radeon: $3M of VRAM memory ready"; } > "$T/$1/dmesg"
	G4_SYSFS="$s" G4_XORG_DIR="$T/$1/xorg" G4_ROOT="$T/root" G4_DMESG="cat $T/$1/dmesg" branding/system/g4-graphics
	sed -n 's/^\tDefaultDepth //p' "$T/$1/xorg/10-g4-graphics.conf" | grep . || echo "as X does"
}
check "ti-m6, 16 MB, a 1920x1080 screen: 16 bits" "$(little ti-m6 0x4c59 16 1920,1080 7680 VGA-1 '1024x768 1920x1080 1920x1080i 1600x900')" 16
check "ti-m6 the same, the kernel's line gone from its log" "$(little ti-m6-late 0x4c59 "" 1920,1080 7680 VGA-1 '1920x1080')" 16
check "ti-m6 with its own panel alone: as before" "$(little ti-m6-panel 0x4c59 16 1152,768 4608 LVDS-1 1152x768)" "as X does"
check "ti-m6 with a 1280x1024 screen: as before" "$(little ti-m6-1280 0x4c59 16 1280,1024 5120 VGA-1 '1280x1024 1024x768')" "as X does"
check "ibook, 32 MB, a 1920x1080 screen: as before" "$(little ibook-32 0x5c63 32 1920,1080 7680 VGA-1 '1024x768 1920x1080')" "as X does"
check "pb15, 64 MB, a 1920x1200 screen: as before" "$(little pb15-64 0x4e56 64 1920,1200 7680 DVI-I-1 1920x1200)" "as X does"
mkdir -p "$T/ti-own/xorg"; printf 'Section "Screen"\n\tDefaultDepth 24\nEndSection\n' > "$T/ti-own/xorg/20-graphics.conf"
check "ti-m6 with a Screen of the person's own: left alone" "$(little ti-own 0x4c59 16 1920,1080 7680 VGA-1 1920x1080)" "as X does"

echo "$pass passed, $fail failed"
[ "$fail" = 0 ]
