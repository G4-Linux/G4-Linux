#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# An update gives a Mac from 27's disc the C library's static files back, so that programs build with -static again:
# exactly those of its own C library, and nothing that's there already is touched. The real g4-setup --update, on a
# folder, with the build root's C library. In the VM: bin/forge run scripts/tests/static-libraries.sh. A few seconds.
set -u
HERE=$(cd "$(dirname "$0")/../.." && pwd); cd "$HERE" || exit 2; . forge/lib.sh
B=${G4_BUILDROOT:-$WORK/buildroot-ppc}; g=$(ls -d "$B"/var/db/pkg/sys-libs/glibc-* | head -1); [ -f "$g/CONTENTS" ] || { echo "no build root"; exit 2; }
T=$(mktemp -d /var/tmp/static-libraries.XXXXXX); fail=0; trap 'rm -r "${T:?}"' EXIT
ok() { if [ "$2" = "$3" ]; then echo "PASS $1"; else echo "FAIL $1 (got '$2', wanted '$3')"; fail=1; fi; }
grep -v 'run as root' branding/system/g4-setup > "$T/g4-setup"          # (it writes only under $T here)
names=$(sed -n 's/.*usr\/lib\/lib{\(.*\)}\.a "\${T}\/static\/".*/\1/p' overlay/g4linux/branding/branding-*.ebuild | tr , ' ')
ok "the ebuild takes all the C library has, but for those every link needs" "$(printf 'lib%s.a\n' $names | sort | xargs)" \
	"$(sed -n 's/^obj \/usr\/lib\/\([^/]*\.a\) .*/\1/p' "$g/CONTENTS" | grep -v _nonshared | sort | xargs)"
mkdir "$T/static"; for n in $names; do cp "$B/usr/lib/lib$n.a" "$T/static/"; done; tar -C "$T/static" -cf - . | xz -1 > "$T/s.tar.xz"
mac() { D=$T/$1; mkdir -p "$D"/{etc/conf.d,usr/lib,var/tmp,usr/share/g4linux,"var/db/pkg/sys-libs/${g##*/}"}; cp -r branding/system "$D/usr/share/g4linux/"
	cp "$T/s.tar.xz" "$D/usr/share/g4linux/static-libraries.tar.xz"; cp "$g/CONTENTS" "$D/var/db/pkg/sys-libs/${g##*/}/"; }
update() { bash "$T/g4-setup" --root "$D" --update > "$D/said" 2>&1; }
right() { local n=0 f; for f in "$D"/usr/lib/*.a; do cmp -s "$f" "$B/usr/lib/${f##*/}" && n=$((n + 1)); done; echo $n; }
want=$(set -- $names; echo $#)
mac disc; update; ok "a Mac from the disc gets them, byte for byte" "$(right)" "$want"
ok "readable by everyone, and no scraps left" "$(stat -c %a "$D/usr/lib/libc.a") $(ls -A "$D/var/tmp" | wc -l)" "644 0"
# (without ls's first line: how many blocks they take changes by itself, a little later)
list() { ls -l --time-style=full-iso "$D/usr/lib" | tail -n +2; }
before=$(list); update; ok "the next update leaves them alone" "$(list)" "$before"
mac own; echo mine > "$D/usr/lib/libm.a"; update; ok "a file that's there already stays" "$(cat "$D/usr/lib/libm.a") $(right)" "mine $((want - 1))"
mac other; sed -i -E 's#^(obj /usr/lib/[^ ]*\.a) [0-9a-f]+#\1 00000000000000000000000000000000#' "$D/var/db/pkg/sys-libs/${g##*/}/CONTENTS"; update
ok "with another C library, none" "$(ls "$D/usr/lib" | wc -l)" 0
echo "== $([ $fail = 0 ] && echo passed || echo failed)"; exit $fail
