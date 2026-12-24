#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# FreeType's patch (forge/portage/patches/media-libs/freetype): text looks the same to the pixel. FreeType is built with and without
# it from the package's own source for the G4 and run under emulation with the G4's HarfBuzz. Both hint and draw every glyph of
# every outline font of the build root, in four orders (from the first, from the last, mixed, and those with a character first), and of
# fonts with only a few characters, as web sites send them; the style of each glyph is compared too. In the forge VM, about 10 minutes:
#   scripts/tests/autohinter.sh [SIZES]      (e.g. "6 72": these sizes too, in one order; that takes an hour)
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"; . "$ROOT/forge/lib.sh"
SIZES="${1:-}"; T=$(mktemp -d "$WORK/autohinter.XXXXXX"); trap 'sudo rm -rf "${T:?}"' EXIT; fail=0; bad() { echo "FAILED: $*"; fail=1; }
src=$(ls "$BR"/var/cache/distfiles/freetype-[0-9]*.tar.xz | sort -V | tail -1); [ -f "$src" ] || { echo "no source of FreeType in the build root" >&2; exit 2; }
for l in plain patched; do mkdir -p "$T/$l" "$T/b.$l" && tar -xf "$src" --strip-components=1 -C "$T/$l"; done; cp "$ROOT"/scripts/tests/freetype/* "$T/"; mkdir "$T"/{up,wk,x,x2,few}
for p in "$ROOT"/forge/portage/patches/media-libs/freetype/*.patch; do patch -s -p1 -d "$T/patched" < "$p" || { bad "$(basename "$p") doesn't fit $(basename "$src")"; exit 1; }; done
cat > "$T/build.sh" <<'B'
export CC="$TARGET-gcc --sysroot=/mnt/br" CC_BUILD=gcc CFLAGS="-O2 -mcpu=7450 -maltivec -mabi=altivec" ZLIB_CFLAGS=-DG4_Z ZLIB_LIBS=-lz BZIP2_CFLAGS=-DG4_BZ BZIP2_LIBS=-lbz2 LIBPNG_CFLAGS=-I/mnt/br/usr/include/libpng16 LIBPNG_LIBS=-lpng16 HARFBUZZ_CFLAGS=-DG4_HB HARFBUZZ_LIBS=-lharfbuzz
for l in plain patched; do
	cd /mnt/t/b.$l && ../$l/configure --host="$TARGET" --disable-freetype-config --enable-shared --disable-static --with-zlib --with-bzip2 --with-harfbuzz=dynamic --with-png --without-brotli --without-librsvg && make -j2 && mkdir lib && cp -L .libs/libfreetype.so.6 lib/ || exit 1
done
cd /mnt/t && $CC -O2 -mcpu=7450 -Wall -Wno-misleading-indentation -I/mnt/br/usr/include/freetype2 -o glyphs glyphs.c -lfreetype
B
sudo unshare -m --propagation private bash -c 'T=$1; mount -t overlay overlay -o "lowerdir=$2,upperdir=$T/up,workdir=$T/wk" "$T/x" && mkdir -p "$T/x/mnt/t" "$T/x/mnt/br" && mount --bind "$T" "$T/x/mnt/t" && mount -o bind,ro "$3" "$T/x/mnt/br" &&
	mount --rbind /dev "$T/x/dev" && mount -t proc proc "$T/x/proc" && exec chroot "$T/x" /usr/bin/env -i HOME=/root PATH=/usr/bin:/bin TARGET="$4" nice -n 19 bash /mnt/t/build.sh' bash "$T" "$XR" "$BR" "$TARGET" > "$T/build.log" 2>&1 || { tail -20 "$T/build.log"; bad "it doesn't build"; exit 1; }
grep 'src/autofit.*warning' "$T/build.log" && bad "warnings"
# the fonts, as the G4 sees them (a file under a kilobyte is a stand-in for a font that isn't there)
find "$BR/usr/share/fonts" -name '*.[to]tf' -size +1k | sort > "$T/found"; sed "s|^$BR||" "$T/found" > "$T/list"
python3 -I "$ROOT/scripts/tests/freetype/few.py" "$T/few" $(grep -iE '/(Inter-Regular|LiberationSerif-Italic|Lohit-Devanagari)\.ttf$' "$T/found"); ls "$T"/few/*.ttf | sed "s|^$T|/mnt|" > "$T/list.few"
# g4 LIBRARY OUTPUT COMMAND...: in the build root, read-only, with the test's folder at /mnt
g4() { sudo unshare -m --propagation private bash -c 'T=$1 l=$2; mount --rbind "$3" "$T/x2" && mount -o remount,bind,ro "$T/x2" && mount --bind "$T" "$T/x2/mnt" && shift 3 && exec chroot "$T/x2" /usr/bin/env -i PATH=/usr/bin:/bin QEMU_CPU=7447a LD_LIBRARY_PATH="/mnt/b.$l/lib" nice -n 19 "$@"' bash "$T" "$1" "$BR" "${@:3}" > "$T/$2" 2>&1 || echo "$1 ended with $?" >> "$T/errors"; }
# both LIST WHAT ARGUMENTS...: both builds give the same for these fonts
both() {
	local list=$1 what=$2; shift 2; : > "$T/errors"
	for l in plain patched; do g4 $l $l.out /mnt/glyphs "$@" $(cat "$T/$list") & done; wait
	if [ -s "$T/errors" ]; then bad "$what: $(cat "$T/errors")"; tail -n 2 "$T"/{plain,patched}.out
	elif cmp -s "$T/plain.out" "$T/patched.out"; then echo "$what: $(wc -l < "$T/plain.out") results from $(wc -l < "$T/$list") fonts, all the same"; else bad "$what differ"; diff "$T/plain.out" "$T/patched.out" | head -6; fi
}
both list.few "fonts with few characters" orders 0x10000 13 4
both list.few "their tables of styles" map
both list "all fonts" orders 0x10000 13 4
both list "their tables of styles" map
[ "$(grep -c ' map 0 ' "$T/plain.out")" -ge 90 ] || bad "too few fonts had a table"
[ -z "$SIZES" ] || both list "all fonts at $SIZES pixels" sizes 0x10000 $SIZES
[ $fail = 0 ] && echo "== passed"; exit $fail
