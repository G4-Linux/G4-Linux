#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# planted.sh LINUX-SOURCE NUMBER...: does kernel-copy.sh see mistakes? One is made in a copy of the sources each time (0: none, the
# control), and every one has to be seen: exit status 1 if one isn't, couldn't be made or built, or if the control is seen.   scripts/tests/kernel-copy/planted.sh LINUX-SOURCE 0 1 2 4 5 6 7 10 11 12 13 20 21 22 23 24
T=$(cd "$(dirname "$0")" && pwd); S=$(cd "$1" && pwd) || exit 1; shift; M=$(mktemp -d); trap 'rm -rf "${M:?}"' EXIT
F="arch/powerpc/kernel/misc_32.S arch/powerpc/lib/copy_32.S arch/powerpc/lib/checksum_32.S arch/powerpc/lib/altivec_copy_32.c arch/powerpc/lib/copy_altivec_32.S arch/powerpc/include/asm/altivec_copy.h"
A=arch/powerpc/lib/copy_altivec_32.S; C=arch/powerpc/lib/altivec_copy_32.c; B=arch/powerpc/lib/checksum_32.S
bad=0
try() { want="seen  "; [ $i = 0 ] && want=MISSED; for f in $F; do mkdir -p $M/$(dirname $f); cp $S/$f $M/$f; done; sed -i -E "$3" $M/$2; cmp -s $S/$2 $M/$2 && [ $i != 0 ] && { echo "NOT MADE: $1"; bad=1; return; }
	$T/kernel-copy.sh $M quick > $M/log 2>&1; r=$?; got=$(if [ $r = 0 ]; then echo MISSED; elif grep -q "^page copies" $M/log; then echo "seen  "; else echo "NOT BUILT"; fi)
	[ "$got" = "$want" ] || { bad=1; got="FAIL $got"; }; echo "$got: $1: $(grep -m1 "FAIL \|nobody\|rror" $M/log | cut -c1-110)"; }
for i in "$@"; do case $i in
0) try "nothing changed (must be MISSED)" $C '$a /* */';;
1) try "the last saved register isn't brought back" $A "$(grep -n 'lvx' $S/$A | tail -1 | cut -d: -f1)d";;
2) try "the MSR isn't put back" $A "$(grep -n 'mtmsr' $S/$A | tail -1 | cut -d: -f1)d";;
4) try "page faults stay off" $C 's/^\tpagefault_enable\(\);//';;
5) try "a fault's rest isn't copied again" $C 's/^(.*)if \(unlikely\(left\)\)$/\1if (0)/';;
6) try "a byte too little is asked for at the start" $C 's/\+ L1_CACHE_BYTES;/+ L1_CACHE_BYTES - 1;/';;
7) try "a sum adds the wrong 16 bytes" $A "$(grep -n 'vmsumuhm.v6,v1,v4,v6' $S/$A | tail -1 | cut -d: -f1)s/v1/v0/";;
1[0-3]|2[0-4]) try "no exception entry for $i" $A "/EX_TABLE\\(${i}b/d";;	# 11, 13, 21, 22 and 24 only fault when a page goes away in the middle
esac; done
exit $bad
