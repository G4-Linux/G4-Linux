#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The browser on the emulated G4, where its sandbox can run (the preview, a chroot, cannot
# make one): a copy of the disk full-run.sh installed starts up, logs in and opens a site.
# Says whether the page was in the sandbox; out/screens/cd-desktop-*.png show the page.
# Fails (1) if the Browser or one of its processes logged a CRITICAL, or if no page ever ran.
# usage: browser-boot.sh [URL]      (in the VM, after scripts/tests/full-run.sh --public)
set -euo pipefail
cd "$(dirname "$0")/../.."
url="${1:-https://www.google.com}"
work="${G4_WORK:-$HOME/work}"; disk="$work/test-disk-public.img"; copy="$work/test-disk-browser.img"
[ -f "$disk" ] || { echo "no $disk: run scripts/tests/full-run.sh --public first" >&2; exit 1; }
cp --sparse=always "$disk" "$copy"
read -r off size < <(python3 scripts/tests/apm-partition.py "$copy" g4linux)
lo=$(sudo losetup -f --show -o "$off" --sizelimit "$size" "$copy"); mnt=$(mktemp -d)
sudo mount "$lo" "$mnt"
cfg=$(sudo find "$mnt/boot" -name grub.cfg | head -n 1)
[ -n "$cfg" ] && sudo sed -i "s|^\([[:space:]]*linux[[:space:]].*\)|\1 console=ttyS0 g4linux.open=g4-browser,$url|" "$cfg"
echo 's0:12345:respawn:/sbin/agetty -L 115200 ttyS0 vt100' | sudo tee -a "$mnt/etc/inittab" >/dev/null
sudo tee "$mnt/etc/local.d/browser-test.start" >/dev/null <<'IN'
#!/bin/sh
# Test only: tell the serial console which of the browser's processes are running.
( while sleep 20; do
    echo "BROWSER-TEST pages: $(ps -eo comm= | grep -c '^WebKitWebProces'), sandboxes: $(ps -eo comm= | grep -c '^bwrap') $(cat /home/test/.xsession-errors 2>/dev/null | grep -i sandbox | tail -n 1)"
    grep -aE '(g4-browser|WebKit[A-Za-z]*Proces).*CRITICAL' /home/test/.xsession-errors 2>/dev/null | sort -u | head -n 10 | sed 's/^/BROWSER-CRITICAL /'
  done >/dev/ttyS0 2>&1 ) &
IN
sudo chmod 755 "$mnt/etc/local.d/browser-test.start"
[ -n "$cfg" ] && sudo grep -c "g4-browser" "$cfg" >/dev/null || echo "no grub.cfg changed: the browser will not open" >&2
sudo umount "$mnt"; rmdir "$mnt"; sudo losetup -d "$lo"
scripts/qemu-cd.sh --check --from-disk --disk "$copy" --minutes 15 --login g4linux --after 15 > out/logs/browser-boot.log 2>&1 || true
rm -f "$copy"
verdict() {   # verdict LOG: what the serial console said
	local log=$1 crit
	grep -a "BROWSER-TEST" "$log" | tr -d '\r' | sort | uniq -c | sort -rn | head -5 || true
	crit=$(grep -ao "BROWSER-CRITICAL .*" "$log" | tr -d '\r' | sort -u || true)
	if [ -n "$crit" ]; then echo "FAIL: the Browser logged CRITICAL:"; echo "$crit"; return 1; fi
	grep -aqE "BROWSER-TEST pages: [1-9]" "$log" || { echo "FAIL: no page ever ran: see $log"; return 1; }
	echo "ok: a page ran, no CRITICAL from the Browser"
}
verdict out/logs/qemu-cd.log
