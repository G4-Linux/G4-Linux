#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# expat with forge/portage/patches/dev-libs/expat-VERSION/0001-* does what it does without: the same events, lines, columns and errors for documents
# made by chance in six encodings, damaged ones among them, with any limit for growth, stopped and resumed (expat/events.c); the same decision exactly at
# the limit's edges, by its own function and by whole documents (expat/edges.c); and its own tests pass. expat, of the version that the patch's folder
# names, is built twice for this machine and twice for the G4, whose programs run under emulation and have to say the same as this machine's. In the
# forge VM, about 5 minutes, longer when it's busy:
#   scripts/tests/expat-less-work.sh
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"; . "$ROOT/forge/lib.sh"
T=$(mktemp -d "$WORK/expat-less-work.XXXXXX"); trap 'sudo rm -rf "${T:?}"' EXIT; fail=0; cd "$T" || exit 1; DOCS=${DOCS:-20000} G4DOCS=${G4DOCS:-1000}
own=("$ROOT"/forge/portage/patches/dev-libs/expat-*/0001-*.patch); [ ${#own[@]} = 1 ] && [ -f "${own[0]}" ] || { echo "FAILED: there isn't just one patch: ${own[*]}"; exit 1; }
V=$(basename "$(dirname "${own[0]}")"); src=$BR/var/cache/distfiles/$V.tar.xz; [ -f "$src" ] || { echo "no source of $V in the build root" >&2; exit 2; }
for d in "$BR"/var/db/pkg/dev-libs/expat-*; do d=$(basename "$d"); [ "${d%-r[0-9]*}" = "$V" ] || { echo "FAILED: the system has $d, the patch is for $V: read it again for that version, then rename its folder"; fail=1; }; done
for v in old new; do
	mkdir $v; tar -xJf "$src" --strip-components=1 -C $v; [ $v = old ] || patch -s -p1 -d $v < "${own[0]}" || { echo "FAILED: the patch doesn't fit"; exit 1; }
	(cd $v && ./configure --enable-static --disable-shared --without-docbook --without-examples > configure.log 2>&1 && nice make -s -j "${JOBS:-4}" -C lib > make.log 2>&1) || { tail $v/*.log; echo "FAILED: expat doesn't build ($v)"; exit 1; }
	grep 'warning' $v/make.log | sort > $v.warnings; ls $v/lib/*.c | grep -vE '/(xmltok_impl|xmltok_ns|random_rand_s)\.c$' > $v.files; grep -v '/xmlparse\.c$' $v.files > $v.rest
	mkdir g4-$v; sed 's/define BYTEORDER 1234/define BYTEORDER 4321/' $v/expat_config.h > g4-$v/expat_config.h; grep -q 'define BYTEORDER 4321' g4-$v/expat_config.h || { echo "FAILED: no settings for the G4"; exit 1; }
done
[ "$(sed 's/.*lib\///' new.warnings)" = "$(sed 's/.*lib\///' old.warnings)" ] || { echo "FAILED: new warnings:"; cat new.warnings; fail=1; }
cp "$ROOT"/scripts/tests/expat/*.c .
cat > build.sh <<'B'
cc=$1 pre=$2 more=$3; for v in old new; do c=$v; [ -z "$pre" ] || c=g4-$v
	$cc -O2 $more -Wall -Wextra -Wno-deprecated-declarations -DHAVE_CONFIG_H -DXML_GE=1 -I$c -I$v/lib -o ${pre}events-$v events.c $(cat $v.files) -lm && $cc -O2 $more -w -DHAVE_CONFIG_H -DXML_GE=1 -I$c -I$v/lib -o ${pre}edges-$v edges.c $(cat $v.rest) -lm || exit 1; done
B
bash build.sh gcc "" "" > build.log 2>&1 || { tail -20 build.log; echo "FAILED: the tests don't build"; exit 1; }
mkdir up wk x
sudo unshare -m --propagation private bash -c 'T=$1; mount -t overlay overlay -o "lowerdir=$2,upperdir=$T/up,workdir=$T/wk" "$T/x" && mkdir -p "$T/x/mnt/t" "$T/x/mnt/br" && mount --bind "$T" "$T/x/mnt/t" && mount --bind "$3" "$T/x/mnt/br" && mount -o remount,bind,ro "$T/x/mnt/br" &&
	mount --rbind /dev "$T/x/dev" && mount -t proc proc "$T/x/proc" && exec chroot "$T/x" /usr/bin/env -i PATH=/usr/bin:/bin:/usr/x86_64-pc-linux-gnu/$4/gcc-bin/16 TMPDIR=/tmp nice bash -c "cd /mnt/t && bash build.sh \"$4-gcc --sysroot=/mnt/br\" g4 \"-static -mcpu=7450 -maltivec -mabi=altivec\""' bash "$T" "$XR" "$BR" "$TARGET" > g4build.log 2>&1 || { tail -20 g4build.log; echo "FAILED: the tests don't build for the G4"; exit 1; }
grep -h 'warning' build.log g4build.log | grep -v 'too much' | head -5

run() { # NAME PROGRAM ARGUMENTS...: with the old one and the new one; both have to end well and say the same
	local n=$1 g=$2 v; shift 2
	for v in old new; do local q=(); [ "${g#g4}" = "$g" ] || q=(nice qemu-ppc -cpu 7447a); "${q[@]}" "./$g-$v" "$@" > "$n-$v.txt" 2> "$n-$v.say" || { echo "FAILED: $n, $v: $(tail -3 "$n-$v.say")"; fail=1; }; done
	if [ -s "$n-new.txt" ] && cmp -s "$n-old.txt" "$n-new.txt"; then echo "ok    $n, old and new the same: $(paste -sd' ' "$n-new.say")"; else echo "FAILED: $n: old and new differ"; diff "$n-old.txt" "$n-new.txt" | head -5; fail=1; fi
}
like() { if cmp -s "$1" "$2"; then echo "ok    and the G4 says the same as this machine"; else echo "FAILED: the G4 says something else than this machine: $1 $2"; diff "$1" "$2" | head -4; fail=1; fi; }
run events events "$DOCS"; [ "$(wc -l < events-new.txt)" = "$DOCS" ] || { echo "FAILED: not every document was read"; fail=1; }
run function edges function; run documents edges documents 200
run g4events g4events "$G4DOCS"; head -n "$G4DOCS" events-new.txt > first; like first g4events-new.txt
run g4function g4edges function; like function-new.txt g4function-new.txt
./edges-new documents 5 > few 2> /dev/null; run g4documents g4edges documents 5; like few g4documents-new.txt
if nice make -C new check > check.log 2>&1 && grep -q '^# FAIL: *0' check.log && grep -q '^# PASS: *[1-9]' check.log; then echo "ok    its own tests pass: $(grep -a 'Checks:' new/tests/runtests.log | tail -1)"; else tail -20 check.log; echo "FAILED: its own tests"; fail=1; fi
[ $fail = 0 ] && echo "== passed"; exit $fail
