#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Control and a click are a right click (forge/portage/patches/x11-drivers/xf86-input-libinput): what a program is sent, all of it, for
# each thing people do with Control, a button and a trackpad.
#
#   bin/forge run scripts/tests/control-click.sh
#       In the build VM itself: the driver built here with our patch, in a real X server (a screen nobody sees), with a keyboard, two
#       mice and a trackpad that the kernel is given (uhid) and everybody else's X servers don't look at. Two minutes.
#       OLD=1: Gentoo's driver without the patch, to see it fail. SANITIZE=1: watched by UBSan.
#   DRIVER=.../libinput_drv.so EVENTS=.../events ISO=out/g4linux.iso bin/forge run scripts/tests/control-click.sh
#       In the emulated G4: its kernel, X server and libinput from the disc, with DRIVER, built for the G4, laid over its own, and EVENTS:
#       control-click/events.c built for the G4 (gcc -O2 -o events events.c -lX11 -lXi). About five minutes.
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
WORK="${G4_WORK:-$HOME/work}" HERE="$ROOT/scripts/tests/control-click"
T=$(mktemp -d "$WORK/control-click.XXXXXX") || exit 1
QPID=""
finish() { [ -n "$QPID" ] && kill "$QPID" 2>/dev/null; sudo -n rm -r "${T:?}"; }
trap finish EXIT

if [ -z "${DRIVER:-}" ]; then
	PV=1.5.0 TAR="$WORK/distfiles/xf86-input-libinput-1.5.0.tar.xz"
	[ -s "$TAR" ] || { echo "SKIPPED, nothing tested: no $TAR (bin/forge br emerge --fetchonly x11-drivers/xf86-input-libinput)"; exit 77; }
	[ -x /usr/lib/xorg/Xorg ] && [ -e /usr/lib/xorg/modules/drivers/dummy_drv.so ] || { echo "SKIPPED, nothing tested: no X server here (apt install xserver-xorg-core xserver-xorg-video-dummy)"; exit 77; }
	sudo -n modprobe uhid && [ -e /dev/uhid ] || { echo "SKIPPED, nothing tested: no /dev/uhid"; exit 77; }
	# What the driver is built with: Debian's own headers, kept beside the work and not installed.
	H="$WORK/control-click-headers"
	if [ ! -e "$H/usr/include/xorg/xf86Xinput.h" ]; then
		mkdir -p "$T/deb" "$H" && (cd "$T/deb" && apt-get -q download xserver-xorg-dev x11proto-dev libinput-dev libudev-dev libpixman-1-dev libpciaccess-dev) > "$T/deb.log" 2>&1 || { cat "$T/deb.log"; exit 1; }
		for d in "$T"/deb/*.deb; do dpkg -x "$d" "$H"; done
	fi
	mkdir -p "$T/src" "$T/modules/input" "$T/conf.d"; tar -xf "$TAR" -C "$T/src" --strip-components=1
	[ -n "${OLD:-}" ] || for p in "$ROOT"/forge/portage/patches/x11-drivers/xf86-input-libinput/*.patch; do patch -s -p1 -d "$T/src" < "$p" || exit 1; done
	printf '#define PACKAGE_VERSION_MAJOR 1\n#define PACKAGE_VERSION_MINOR 5\n#define PACKAGE_VERSION_PATCHLEVEL 0\n#define HAVE_LIBINPUT_AXIS_VALUE_V120 1\n#define HAVE_GESTURES 1\n' > "$T/src/config.h"
	S="$T/src/src"
	gcc -shared -fPIC -O2 -g -Wall -Wextra -Wno-unused -Wno-unused-parameter -Wno-sign-compare -Wno-switch ${SANITIZE:+-fsanitize=undefined -fno-sanitize-recover=undefined -static-libubsan} -o "$T/modules/input/libinput_drv.so" \
		"$S"/{xf86libinput,draglock,bezier,util-strings}.c -I"$T/src" -I"$T/src/include" -I"$S" -I"$H/usr/include" -I"$H/usr/include/xorg" -I"$H/usr/include/pixman-1" \
		-l:libinput.so.10 -lm || exit 1
	gcc -O2 -Wall -Wextra -o "$T/events" "$HERE/events.c" -lX11 -lXi || exit 1
	if [ -z "${OLD:-}" ]; then gcc -Wall -Wextra -Werror -fsanitize=address,undefined -I"$S" -o "$T/filter" "$HERE/filter.c" && "$T/filter" || exit 1; fi
	TAG="G4 test $$."
	cat > "$T/xorg.conf" <<-X
		Section "ServerFlags"
		 Option "AutoAddGPU" "false"
		 Option "DontVTSwitch" "true"
		EndSection
		Section "Files"
		 ModulePath "$T/modules"
		 ModulePath "/usr/lib/xorg/modules"
		EndSection
		Section "Device"
		 Identifier "d"
		 Driver "dummy"
		EndSection
		Section "Screen"
		 Identifier "s"
		 Device "d"
		EndSection
		# (only the test's own devices, whatever else this machine has)
		Section "InputClass"
		 Identifier "others"
		 Option "Ignore" "on"
		EndSection
		Section "InputClass"
		 Identifier "ours"
		 MatchProduct "$TAG"
		 MatchDevicePath "/dev/input/event*"
		 Driver "libinput"
		 Option "Ignore" "off"
		 Option "Tapping" "on"
		EndSection
	X
	chmod 755 "$T"
	sudo -n env G4_TAG="$TAG" G4_PATIENCE="${G4_PATIENCE:-60}" G4_START=60 python3 -I "$HERE/press.py" here /usr/lib/xorg/Xorg -config "$T/xorg.conf" -configdir "$T/conf.d" -logfile "$T/x.log" \
		-novtswitch -nolisten tcp -ac -noreset -- "$T/events" "$T/log"; r=$?
	grep -E "\(EE\)|runtime error" "$T/x.log" "$T/log.x" 2>/dev/null | grep -v "error, (NI)" | sed "s|$T/||" | head -5
	exit $r
fi

ISO="${ISO:-$ROOT/out/g4linux.iso}"
for f in "$ISO" "$DRIVER" "${EVENTS:-}"; do [ -s "$f" ] || { echo "SKIPPED, nothing tested: no \"$f\" (see the top of $0)"; exit 77; }; done
[ "$(awk '/MemAvailable/ { print int($2 / 1048576) }' /proc/meminfo)" -ge 6 ] || { echo "under 6 GB of memory free: not now" >&2; exit 77; }
xorriso -osirrox on -indev "$ISO" -extract /boot/vmlinux "$T/vmlinux" -extract /boot/initramfs.xz "$T/initrd" 2>/dev/null || exit 1
chmod u+w "$T/vmlinux" "$T/initrd"
# A second archive after the disc's initramfs, whose /init is the disc's own with one line more (as emu-install.sh): it lays these over
# the disc's system. The first program there (init=) is the test's: it starts udev and X, and none of the rest, which takes far longer.
# (USB saves no power there: for this emulated controller a keyboard that wakes up has been pulled out and plugged in again.)
P="$T/over"; mkdir -p "$P/payload/usr/lib/xorg/modules/input" "$P/payload/cc"
xz -dc "$T/initrd" | (cd "$T" && cpio -i --quiet --to-stdout init) > "$T/init.disc" 2>/dev/null
[ "$(grep -c '^init=/sbin/init$' "$T/init.disc")" = 1 ] || { echo "that initramfs has no /init this can add to" >&2; exit 2; }
sed 's|^init=/sbin/init$|cp -a /payload/. /mnt/root/\n&|' "$T/init.disc" > "$P/init"; chmod 755 "$P/init"
install -m 755 "$DRIVER" "$P/payload/usr/lib/xorg/modules/input/libinput_drv.so"
install -m 755 "$EVENTS" "$P/payload/cc/events"
head -c 64 /dev/urandom > "$P/payload/cc/seed"
cat > "$P/payload/cc/init" <<'X'
#!/bin/bash
export PATH=/usr/sbin:/usr/bin:/sbin:/bin HOME=/root TERM=linux
mount -t proc proc /proc; mount -t sysfs sysfs /sys; mount -t tmpfs -o mode=755 tmpfs /run; mount -t tmpfs tmpfs /tmp
mkdir -p /dev/pts /dev/shm; mount -t devpts devpts /dev/pts; mount -t tmpfs tmpfs /dev/shm
exec < /dev/null > /dev/ttyS0 2>&1
echo "CONSOLE $(uname -r)"; dmesg -n 1      # (or the kernel's own words end up inside the program's)
# (This Mac has nothing random of its own, and X waits for that: a quarter of an hour. RNDADDENTROPY, 512 bits, as PowerPC numbers it.)
python3.14 -I -c 'import fcntl, struct; fcntl.ioctl(open("/dev/urandom", "wb"), 0x80085203, struct.pack("ii", 512, 64) + open("/cc/seed", "rb").read())' && echo SEEDED
/lib/systemd/systemd-udevd --daemon; udevadm trigger --subsystem-match=input --action=add; udevadm settle --timeout=120      # (only what X asks udev for)
/usr/libexec/g4linux/g4-graphics
echo "X STARTS"; Xorg :0 vt7 -ac -noreset > /cc/x.log 2>&1 &
for i in $(seq 1800); do [ -S /tmp/.X11-unix/X0 ] && break; sleep 1; done
DISPLAY=:0 /cc/events || tail -20 /cc/x.log
grep -e "(EE)" -e "Module libinput" -e "libinput_drv" /var/log/Xorg.0.log | tail -9
sync; poweroff -f; sleep 9999
X
chmod 755 "$P/payload/cc/init"
(cd "$P" && find . | sort | cpio -o -H newc --quiet --owner 0:0) | xz --check=crc32 > "$T/over.xz" || exit 1
truncate -s %4 "$T/initrd"; cat "$T/over.xz" >> "$T/initrd"; : > "$T/serial"
qemu-system-ppc -M mac99,via=pmu -cpu 7450 -m 1024 -g 1024x768x32 -nic none -usb -device usb-kbd -device usb-mouse \
	-drive "file=$ISO,format=raw,if=ide,index=2,media=cdrom,readonly=on" -kernel "$T/vmlinux" -initrd "$T/initrd" \
	-append "init=/cc/init console=tty0 console=ttyS0 usbcore.autosuspend=-1" \
	-display none -serial "file:$T/serial" -qmp "unix:$T/qmp,server,nowait" -monitor none 2> "$T/qemu.err" & QPID=$!
{ echo -1000 | sudo -n tee "/proc/$QPID/oom_score_adj" > /dev/null; } 2>/dev/null
for _ in $(seq 40); do [ -S "$T/qmp" ] && break; sleep .5; done
python3 -I "$HERE/press.py" mac "$T/qmp" "$T/serial"; r=$?
[ $r = 0 ] || { echo "--- the end of its console:"; tail -n 25 "$T/serial"; cat "$T/qemu.err"; }
exit $r
