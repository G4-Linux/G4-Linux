#!/bin/bash
# run.sh BUILD-FOLDER [ROUNDS]: in the VM. Tests how a built kernel saves and loads the floating point and vector registers
# (its own vector.o and fpu.o) as an ordinary program under qemu-ppc. Takes a few seconds, one processor.
#   CC: a powerpc compiler with a C library, e.g. "powerpc-linux-gcc -m32 --sysroot=..."
set -e
B=${1:?the build folder of a kernel}; H=$(cd "$(dirname "$0")" && pwd); T=$(mktemp -d /var/tmp/kernel-regs.XXXXXX)
${CC:?a compiler} -O1 -mcpu=7450 -maltivec -Wall -Wextra -Wno-builtin-declaration-mismatch -fno-stack-protector -static \
	-DOFFSETS="\"$B/include/generated/asm-offsets.h\"" -o "$T/regs" "$H/regs.c" "$H/call.S" "$B/arch/powerpc/kernel/vector.o" "$B/arch/powerpc/kernel/fpu.o"
nice -n 15 qemu-ppc -cpu "${QEMU_MODEL:-7447a}" "$T/regs" "${2:-200}" && r=0 || r=$?
rm -f "$T/regs"; rmdir "$T"; exit $r
