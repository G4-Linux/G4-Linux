#!/bin/bash
# build.sh FOLDER: in the VM. Builds the programs for a real Mac (the kit: copy FOLDER to /var/tmp there and start run.sh) and
# FOLDER.cpio, a tiny system with the same programs for qemu.sh.
#   CC: a compiler for powerpc with a C library to link statically with, e.g. "powerpc-linux-gcc -m32 --sysroot=..."
set -e
H=$(cd "$(dirname "$0")" && pwd); D=$(mkdir -p "${1:?a folder}" && cd "$1" && pwd); T=$(mktemp -d /var/tmp/kernel-switch.XXXXXX)
F="-O2 -mcpu=7450 -maltivec -Wall -Wextra -static"
# the kernel's macros, exactly as patch 0050 has them
sed -n '/^+#ifdef CONFIG_PPC_BOOK3S_32/,/^+#endif .* CONFIG_PPC_BOOK3S_32/p' "$H"/../../../kernel/patches/linux/0050-*.patch | sed 's/^+//' |
	sed -n '/^\.macro/,/^\.endm/p' > "$T/byline.h"
[ "$(grep -c '^\.macro' "$T/byline.h")" = 3 ] || { echo "patch 0050 isn't what this expects"; exit 1; }
: "${CC:?a compiler}"
$CC $F -pthread -o "$D/stress" "$H/stress.c" "$H/regs.S"
$CC $F -pthread -o "$D/forks" "$H/forks.c"
$CC $F -I"$T" -o "$D/swtime" "$H/swtime.c" "$H/regs.S" "$H/ways.S"
$CC -nostdlib -static -o "$D/fresh" "$H/fresh.S"
cp "$H/kit.sh" "$D/run.sh"
mkdir -p "$T/root/dev"; $CC $F -Wno-unused-result -o "$T/root/init" "$H/init.c"; cp "$D"/{stress,forks,swtime,fresh} "$T/root/"
$CC $F -o "$T/root/count" "$H/count.c" "$H/regs.S"
( cd "$T/root" && { find . | cpio -o -H newc -R 0:0; } 2>/dev/null ) > "$D.cpio"
rm -f "$T/byline.h" "$T"/root/{init,stress,forks,swtime,fresh,count}; rmdir "$T/root/dev" "$T/root" "$T"
gcc -O2 -Wall -Wextra -shared -fPIC -o "$D-count.so" "$H/count-plugin.c"
ls -l "$D" "$D.cpio"
