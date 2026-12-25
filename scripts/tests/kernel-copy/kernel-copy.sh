#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The kernel's AltiVec copies and checksums, tested as a program in qemu-ppc against plain C and the ordinary routines
# (kernel-copy.c says what is checked). It says whether they're right, never whether they're fast. In the VM:
#   scripts/tests/kernel-copy/kernel-copy.sh LINUX-SOURCE [quick]      a patched tree
set -eu
S=$(cd "$1" && pwd); T=$(cd "$(dirname "$0")" && pwd); quick=${2:-}
X=${G4_CROSSROOT:-$HOME/work/crossroot-amd64}; W=$(sudo mktemp -d "$X/var/tmp/kernel-copy.XXXXXX"); sudo chown "$(id -u)" "$W"
trap 'rm -rf "${W:?}"' EXIT
cp -r "$T"/stubs "$T"/*.c "$T"/*.S "$W/"
L=$S/arch/powerpc/lib; D=
cp "$L/copy_32.S" "$L/copy_altivec_32.S" "$L/altivec_copy_32.c" "$W/"
if grep -q __csum_altivec "$L/copy_altivec_32.S"; then cp "$L/checksum_32.S" "$W/"; D=-DHAVE_CSUM; else echo > "$W/checksum_32.S"; fi
{ echo '#include "stubs/kernel.h"'; M=$S/arch/powerpc/kernel/misc_32.S; sed -n '/^#define COPY_16_BYTES/,/stwu/p' "$M"
  echo '_GLOBAL(__copy_page)'; sed -n '/rlwinm	r5, r3, 0, L1_CACHE_BYTES - 1/,/b	2b/p' "$M" | sed '/EMIT_WARN_ENTRY/d; /twnei/d'; } > "$W/page_32.S"
grep -q __copy_page_altivec_block "$L/copy_altivec_32.S" && D="$D -DHAVE_BLOCK"
# their includes all become the one stub, but the header that's under test
mkdir "$W/stubs/asm"; cp "$S/arch/powerpc/include/asm/altivec_copy.h" "$W/stubs/asm/"
sed -i -E 's,^#include <asm/altivec_copy.h>,#include "stubs/asm/altivec_copy.h",; s,^#include <.*,#include "stubs/kernel.h",' "$W"/copy_32.S "$W"/copy_altivec_32.S "$W"/altivec_copy_32.c "$W"/checksum_32.S
sed -i '1i #include "stubs/kernel.h"' "$W"/copy_32.S "$W"/checksum_32.S
# marks for the test: where the user copy's code ends, and its nine exception entries
sed -i '0,/^\tEX_TABLE(1/s/^\tEX_TABLE(1/\t.globl __csum_or_end, vec_entries\n__csum_or_end:\n\t.section __ex_table,"a"\n\t.balign 4\nvec_entries:\n\t.previous\n&/' "$W/copy_altivec_32.S"
for v in plain claimed smp; do
	case $v in claimed) C=-DDCBA_IS_DCBZ;; smp) C=-DTWO_PROCESSORS;; *) C=;; esac
	sudo chroot "$X" /usr/bin/env -i PATH=/usr/bin:/bin nice -n 15 bash -c "cd ${W#"$X"} && powerpc-unknown-linux-gnut64-gcc -O2 -mcpu=7450 -mno-altivec -mregnames -Wa,-mregnames \
		-Wall -Wno-unused-function $D $C -static -Wl,-z,noexecstack -o $v kernel-copy.c altivec_copy_32.c -x assembler-with-cpp \
		-Dmemset=k_memset -Dmemset16=k_memset16 -Dmemcpy=k_memcpy -Dmemmove=k_memmove copy_32.S copy_altivec_32.S checksum_32.S page_32.S registers.S"
	[ $v = smp ] && { echo "== smp (what a kernel for two processors starts with; one processor runs it)"; QEMU_CPU=7447a qemu-ppc "$W/$v" words; continue; }
	echo "== $v (dcba $([ $v = claimed ] && echo "clears the line, as in a G4" || echo "does nothing, as where memory isn't cached"))"
	QEMU_CPU=7447a nice -n 15 qemu-ppc "$W/$v" $quick
	QEMU_CPU=7447a nice -n 15 qemu-ppc -one-insn-per-tb "$W/$v" middle	# so that a signal comes between any two instructions
done
