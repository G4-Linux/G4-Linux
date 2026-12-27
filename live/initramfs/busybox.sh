#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The disc's own BusyBox (busybox.config beside this), static, for every G4. Runs inside the forge VM, from
# forge/initramfs.sh: the source is the one Gentoo's sys-apps/busybox brings, the compiler the kernel's (kernel/build.sh),
# the C library the build root's.
#   live/initramfs/busybox.sh OUT
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
. "$here/../../forge/lib.sh"
out=$1; version=1.36.1 sum=b8cc24c9574d809e7279c3be349795c5d5ceb6fdf19ca709f80cde50e47de314
src="$BR/var/cache/distfiles/busybox-$version.tar.bz2"
cross=$(ls "$WORK"/toolchains/gcc-*-nolibc/powerpc-linux/bin/powerpc-linux-gcc 2>/dev/null | sort -V | tail -n 1); cross=${cross%gcc}
[ -n "$cross" ] || { echo "no cross compiler: run bin/forge kernel" >&2; exit 1; }
[ -s "$src" ] || { src="$DL/${src##*/}"; [ -s "$src" ] || curl -fsSL --retry 3 -o "$src" "https://busybox.net/downloads/${src##*/}"; }
echo "$sum  $src" | sha256sum -c --quiet - || { echo "$src isn't BusyBox $version's source" >&2; exit 1; }

d="$(mktemp -d "$WORK/busybox.XXXXXX")"; trap 'rm -rf "${d:?}"' EXIT
tar -xf "$src" -C "$d" --strip-components=1; cd "$d"
make -s allnoconfig >/dev/null 2>&1
mapfile -t want < <(sed -n 's/^\([A-Z][A-Z0-9_]*=.*\)$/CONFIG_\1/p' "$here/busybox.config")
for o in "${want[@]}"; do sed -i "/^# ${o%%=*} is not set\$/d; /^${o%%=*}=/d" .config; echo "$o" >> .config; done
{ yes "" 2>/dev/null || true; } | make -s oldconfig >/dev/null 2>&1 || true
for o in "${want[@]}"; do grep -qxF "$o" .config || { echo "BusyBox $version doesn't take $o" >&2; exit 1; }; done
# (The build root's C library has 128-bit long doubles; the kernel's compiler has to be told.)
make -s -j"$(nproc)" ARCH=powerpc CROSS_COMPILE="$cross" EXTRA_CFLAGS="-idirafter $BR/usr/include -mcpu=7400 -mno-altivec -mlong-double-128 -Os" \
  EXTRA_LDFLAGS="--sysroot=$BR -static -B$BR/usr/lib/ -L$BR/usr/lib" busybox > "$d/log" 2>&1 ||
  { grep -E 'error|undefined|cannot' "$d/log" | head -n 5 >&2; echo "the disc's BusyBox couldn't be built" >&2; exit 1; }
file busybox | grep -q "PowerPC.*statically linked" || { echo "that BusyBox isn't a static program for the G4" >&2; exit 1; }
# (Under its own name, which it goes by; and as a G4, as the C library copies memory with AltiVec.)
n=$(QEMU_CPU=7447a "$(command -v qemu-ppc-static || command -v qemu-ppc)" ./busybox --list | wc -l)
[ "$n" -ge 15 ] || { echo "the disc's BusyBox doesn't start: $n commands" >&2; exit 1; }
install -D -m 0755 busybox "$out"
log "BusyBox $version for the disc: $(stat -c %s "$out") bytes, $n commands"
