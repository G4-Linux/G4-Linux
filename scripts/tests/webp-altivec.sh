#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# libwebp's AltiVec decoder (forge/portage/patches/media-libs/libwebp) gives what the plain C one gives, byte for byte:
# each function by itself, and whole pictures against a libwebp without the patch. Built from the package's own source
# for the G4 and run under emulation, in a folder of its own. In the forge VM, about two minutes:
#   scripts/tests/webp-altivec.sh [PICTURES] [ROUNDS]      (default: 700 pictures, 3000 rounds)
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"; . "$ROOT/forge/lib.sh"
PICTURES="${1:-700}" ROUNDS="${2:-3000}"; T=$(mktemp -d "$WORK/webp-altivec.XXXXXX"); trap 'sudo rm -rf "${T:?}"' EXIT; fail=0
src=$(ls "$BR"/var/cache/distfiles/libwebp-[0-9]*.tar.gz | sort -V | tail -1); [ -f "$src" ] || { echo "no source of libwebp in the build root" >&2; exit 2; }
for l in plain altivec; do mkdir -p "$T/$l/o" && tar -xzf "$src" --strip-components=1 -C "$T/$l"; done; cp "$ROOT"/scripts/tests/webp/*.c "$T/"
for p in "$ROOT"/forge/portage/patches/media-libs/libwebp/*.patch; do patch -s -p1 -d "$T/altivec" < "$p" || { echo "FAILED: $(basename "$p") doesn't fit $(basename "$src")"; exit 1; }; done
cat > "$T/build.sh" <<'B'
cc="$TARGET-gcc --sysroot=/mnt/br -O2 -mcpu=7450 -maltivec -mabi=altivec -DWEBP_USE_THREAD"
for l in plain altivec; do
	cd "/mnt/t/$l" && ls src/dec/*.c src/dsp/*.c src/enc/*.c src/utils/*.c sharpyuv/*.c | xargs -P 2 -I{} sh -c "$cc -Wall -Wextra -I. -c {} -o o/\$(basename {} .c).o" &&
		$cc -Isrc -o ../pictures.$l ../pictures.c o/*.o -static -lm -lpthread || exit 1
done
$cc -w -I. -o ../functions ../functions.c o/*.o -static -lm -lpthread
B
mkdir "$T/up" "$T/wk" "$T/x"
sudo unshare -m --propagation private bash -c 'T=$1; mount -t overlay overlay -o "lowerdir=$2,upperdir=$T/up,workdir=$T/wk" "$T/x" && mkdir -p "$T/x/mnt/t" "$T/x/mnt/br" && mount --bind "$T" "$T/x/mnt/t" && mount -o bind,ro "$3" "$T/x/mnt/br" &&
	mount --rbind /dev "$T/x/dev" && mount -t proc proc "$T/x/proc" && exec chroot "$T/x" /usr/bin/env -i PATH=/usr/bin:/bin TARGET="$4" nice -n 19 bash /mnt/t/build.sh' bash "$T" "$XR" "$BR" "$TARGET" > "$T/build.log" 2>&1 || { tail -20 "$T/build.log"; echo "FAILED: it doesn't build"; exit 1; }
grep -B1 -A6 warning "$T/build.log" | grep -A6 altivec && { echo "FAILED: warnings"; fail=1; }
export QEMU_CPU=7447a
f=$(nice -n 19 "$T/functions" "$ROUNDS" 2>&1) || fail=1; echo "$f"; grep -q '^4[0-9] functions differ' <<<"$f" || { echo "FAILED: the AltiVec functions aren't in use"; fail=1; }
for l in plain altivec; do nice -n 19 "$T/pictures.$l" 0 "$PICTURES" > "$T/$l.txt" 2>&1 & done; wait
if [ "$(wc -l < "$T/plain.txt")" = "$PICTURES" ] && cmp -s "$T/plain.txt" "$T/altivec.txt"; then echo "$PICTURES pictures, encoded and decoded in 13 ways each and damaged in 6: all the same"; else echo "FAILED: pictures differ"; diff "$T/plain.txt" "$T/altivec.txt" | head -6; fail=1; fi
[ $fail = 0 ] && echo "== passed"; exit $fail
