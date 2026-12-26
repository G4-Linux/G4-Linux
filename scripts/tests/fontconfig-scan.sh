#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fontconfig with forge/portage/patches/media-libs/fontconfig/0003-* makes the rules for scanned font files only when one is scanned: they're the same
# rules in the same order, they do the same with each family name, also when rules are added afterwards and when many threads scan at once, and what's
# noted about each of the system's fonts is the same to the byte. fontconfig is built four times for this machine (without the patch, with it, and with
# the address and thread sanitizers), and its own tests run. In the forge VM, about 5 minutes, longer when it's busy:
#   scripts/tests/fontconfig-scan.sh
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"; . "$ROOT/forge/lib.sh"
T=$(mktemp -d "$WORK/fontconfig-scan.XXXXXX"); trap 'rm -rf "${T:?}"' EXIT; fail=0; cd "$T" || exit 1; here="$ROOT/scripts/tests/fontconfig-scan"
ok() { echo "ok    $*"; }; bad() { echo "FAILED: $*"; fail=1; }
D=$BR/var/cache/distfiles; src=$D/$(ls "$BR/var/db/pkg/media-libs" | sed -n "s/^\(fontconfig-[0-9.]*\)\(-r[0-9]*\)\{0,1\}$/\1/p" | tail -1).tar.xz; mes=$(ls "$D"/meson-1.*.tar.gz | sort -V | tail -1)
[ -f "$src" ] && [ -f "$mes" ] || { echo "no source of fontconfig or Meson in the build root" >&2; exit 2; }
mkdir meson home; tar -xzf "$mes" --strip-components=1 -C meson
for v in old new; do mkdir $v; tar -xJf "$src" --strip-components=1 -C $v; for p in "$ROOT"/forge/portage/patches/media-libs/fontconfig/*.patch; do case $v/$p in old/*/0003-*) ;; *) patch -s -p1 -d $v < "$p" || { bad "$(basename "$p") doesn't fit"; exit 1; } ;; esac; done; done
build() { # NAME SOURCE SANITIZER
	{ python3 meson/meson.py setup "b$1" "$2" --buildtype=debugoptimized -Dtests="$([ "$1" = new ] && echo enabled || echo disabled)" -Ddoc=disabled -Dnls=disabled -Dcache-build=disabled --prefix=/usr --sysconfdir=/etc ${3:+-Db_sanitize=$3 -Db_lundef=false} &&
		nice -n 12 ninja -j "${JOBS:-4}" -C "b$1"; } > "$1.log" 2>&1 || { grep -A6 'error:' "$1.log"; tail -3 "$1.log"; bad "fontconfig doesn't build ($1)"; exit 1; }
	L=$(dirname "$(find "$T/b$1" -name libfontconfig.so.1 | head -1)"); gcc -g -O1 ${3:+-fsanitize=$3} -Wall -Wextra -I"$2" -I"b$1" -o "scan-$1" "$here/scan.c" "$L/libfontconfig.so.1" -Wl,-rpath,"$L" -lpthread || exit 1
}
build old old ""; build new new ""; build asan new address,undefined; build tsan new thread

# the system's rules, as they lie there and all in one file; its fonts; the notes about fonts in a folder of each library's own
mkdir c; cp -rL "$BR/etc/fonts/." c/; export HOME=$T/home XDG_CACHE_HOME=$T/home XDG_CONFIG_HOME=$T/home XDG_DATA_HOME=$T/home
sed -i "s#<dir>/usr/share/fonts</dir>#<dir>$BR/usr/share/fonts</dir>#; /<cachedir/d; s#</fontconfig>#<cachedir>$T/notes</cachedir></fontconfig>#" c/fonts.conf
for v in old new; do sed "s#$T/notes#$T/notes-$v#" c/fonts.conf > c/$v.conf; mkdir "notes-$v"; done; export FONTCONFIG_PATH=$T/c; use() { export FONTCONFIG_FILE=$T/c/$1.conf; }
grep -ohE '<(family|string)>[^<]+' c/conf.d/* | sed 's/.*>//' | sort -u > names; printf 'Nobody\nBetween\nZZ Own\ninter\nI n t e r\nDéjà Vu\n\n' >> names
for v in old new; do use $v; "./scan-$v" 1 < names > said-$v 2> memory-$v || bad "$v: no answers"; use fonts; echo Inter | FC_DEBUG=4 "./scan-$v" 1 > rules-$v 2> /dev/null; done
[ "$(wc -l < said-old)" -gt 1000 ] && cmp -s said-old said-new && ok "$(wc -l < names) names, $(wc -l < said-new) answers: the same; $(sed 's/the rules take //' memory-old) of rules became $(sed 's/the rules take //' memory-new)" || bad "the answers differ"
python3 -I "$here/rules.py" rules-old rules-new > rules && ok "$(tail -1 rules)" || { bad "the rules differ"; tail -5 rules; }
use new; for i in 1 2 3 4 5 6; do ./scan-new 12 < names > said 2> say && cmp -s said said-old || { bad "12 threads at once"; cat say; }; done; [ $fail = 0 ] && ok "12 threads at once, 6 times: the same"
for v in asan tsan; do ./scan-$v 8 < names > said 2> say && cmp -s said said-old && ! grep -qE 'ERROR|WARNING|runtime error' say && ok "$v: the same, no reports" || { bad "$v"; grep -E 'ERROR|WARNING|runtime error' say | head -5; }; done
for v in old new; do use $v; nice "./b$v/fc-cache/fc-cache" -f > cache.log 2>&1 || bad "fc-cache, $v: $(tail -1 cache.log)"; done
[ "$(ls notes-new | wc -l)" -gt 1 ] && diff -r notes-old notes-new > /dev/null && ok "the notes about all fonts: the same, $(ls notes-new | wc -l) files, $(du -sh notes-new | cut -f1)" || bad "the notes about fonts differ"
unset FONTCONFIG_FILE FONTCONFIG_PATH; nice python3 meson/meson.py test -C bnew --no-rebuild -t 4 > test.log 2>&1 && ok "its own tests: $(grep -E '^Ok:' test.log | tr -s ' ')" || { bad "its own tests"; tail -14 test.log; }
[ $fail = 0 ] && echo "== passed"; exit $fail
