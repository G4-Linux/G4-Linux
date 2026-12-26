#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# WebKit's SIMD text code on the PowerPC (big-endian) build: opens scripts/tests/webkit-be.html in G4 Linux's browser, the build root's,
# run under PowerPC emulation, and reads the verdict from the window's title. In the forge VM:
#   bin/forge run scripts/tests/webkit-be.sh
# Everything it starts is in a system of its own (its own processes, network, /tmp and screen, over a layer that goes again), and ends
# with it: other people's browsers in the VM aren't touched, and none of theirs can answer for this one.
# Exit 0 when every check is right, 1 when one isn't, 2 if there's no verdict; out/screens/tests/webkit-be.png shows the rows.
#   G4_ROOT=DIR   another system than the build root to try it in; WAIT=600: seconds until it gives up
set -u
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
. "$ROOT/forge/lib.sh"
if [ "${1:-}" != --in ]; then
  R="${G4_ROOT:-$BR}"; [ -x "$R/usr/bin/g4-browser" ] || { echo "no browser in $R" >&2; exit 2; }
  D=$(mktemp -d "$WORK/webkit-be.XXXXXX") || exit 2; mkdir "$D"/{up,wk,m}; mkdir -p "$ROOT/out/screens/tests"
  sudo unshare --mount --pid --net --ipc --fork --kill-child --mount-proc --propagation private \
    bash "$0" --in "$R" "$D" "${WAIT:-600}" "$(id -u):$(id -g)"; rc=$?
  case "$D" in "$WORK"/webkit-be.??????) sudo rm -rf --one-file-system "$D" ;; esac
  exit $rc
fi
R=$2 D=$3 WAIT=$4 me=$5; M=$D/m
mount -t tmpfs tmpfs /tmp; mkdir -m 1777 /tmp/.X11-unix
mount -t overlay overlay -o "lowerdir=$R,upperdir=$D/up,workdir=$D/wk" "$M" || exit 2
mount -t proc proc "$M/proc"; mount --rbind /dev "$M/dev"; mount -t tmpfs tmpfs "$M/tmp"; mount -t tmpfs tmpfs "$M/run"
chmod 1777 "$M/tmp"; mkdir -p "$M/tmp/.X11-unix" "$M/run/user/1000" "$M/home/test"; mount --bind /tmp/.X11-unix "$M/tmp/.X11-unix"
chown 1000:1000 "$M/run/user/1000" "$M/home/test"; chmod 700 "$M/run/user/1000"; ip link set lo up
grep -q '^[^:]*:[^:]*:1000:' "$M/etc/passwd" || { echo 'test:x:1000:1000:Test:/home/test:/bin/bash' >> "$M/etc/passwd"; echo 'test:x:1000:' >> "$M/etc/group"; }
install -m 644 "$ROOT/scripts/tests/webkit-be.html" "$M/tmp/webkit-be.html" || exit 2
export DISPLAY=:1
Xvfb :1 -screen 0 1024x768x24 -nolisten tcp > /tmp/xvfb.log 2>&1 &
for _ in $(seq 50); do xset q > /dev/null 2>&1 && break; sleep 0.2; done
chroot --userspec=1000:1000 "$M" /usr/bin/env -i HOME=/home/test QEMU_CPU="$QEMU_CPU" DISPLAY=:1 LANG=en_NZ.UTF-8 NO_AT_BRIDGE=1 \
  XDG_RUNTIME_DIR=/run/user/1000 PATH=/usr/bin:/bin dbus-run-session -- g4-browser file:///tmp/webkit-be.html > /tmp/browser.log 2>&1 &
browser=$!; verdict=""; end=$((SECONDS + WAIT))
while [ $SECONDS -lt $end ]; do
  verdict=$(xwininfo -root -tree 2>/dev/null | grep -o 'WebKit big-endian checks: [A-Z][^"]*' | head -n 1)
  case "$verdict" in *PASS*|*FAIL*) break ;; esac
  kill -0 $browser 2>/dev/null || { echo "the browser ended by itself:"; tail -n 5 /tmp/browser.log; break; }
  sleep 2
done
[ -z "$verdict" ] || sleep 20      # (the title is there before the rows are drawn, under emulation)
import -window root "$ROOT/out/screens/tests/webkit-be.png" 2>/dev/null && chown "$me" "$ROOT/out/screens/tests/webkit-be.png"
case "$verdict" in
*PASS) echo "$verdict" ;;
*FAIL*) echo "$verdict"; exit 1 ;;
*) echo "no verdict: the page didn't finish loading in $WAIT s"; tail -n 5 /tmp/browser.log; exit 2 ;;
esac
