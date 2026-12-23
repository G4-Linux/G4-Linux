/* The kernel's old and new way to load registers, as functions a program can time (byline.h is cut out of patch 0050 as it is), and to
 * save them: there "by line" is an idea that isn't in the kernel. dcbz claims each line before it's written. On a PowerBook G4 that made
 * 986 ns of 1081 for the vector registers with the lines in memory, and 56 ns of 41 with them in the L1 cache. */
	.machine "7450"
#include "byline.h"
	.macro SAVE_32FPRS_BY_LINE base, t
	.set	i,0
	.rept	8
	li	\t,8*i
	dcbz	\t,\base
	stfd	i,8*i(\base)
	stfd	i+1,8*i+8(\base)
	stfd	i+2,8*i+16(\base)
	stfd	i+3,8*i+24(\base)
	.set	i,i+4
	.endr
	.endm
	.macro SAVE_32VRS_BY_LINE base, t16, t32, t48
	li	\t16,16
	li	\t32,32
	li	\t48,48
	.set	i,0
	.rept	8
	dcbz	0,\base
	stvx	i,0,\base
	stvx	i+1,\t16,\base
	dcbz	\t32,\base
	stvx	i+2,\t32,\base
	stvx	i+3,\t48,\base
	addi	\base,\base,64
	.set	i,i+4
	.endr
	.endm
	.macro FUNC name
	.globl	\name
	.type	\name,@function
	.align	5
\name:
	.endm
	.text
/* void f(void *state): a cache line's start; 512 bytes and the VSCR, or 256 and the FPSCR. The registers of the caller's are kept
 * by keep_all/back_all around a whole loop: these spoil them. */
	FUNC	vr_save_old
	.set	i,0
	.rept	32
	li	4,16*i
	stvx	i,3,4
	.set	i,i+1
	.endr
	mfvscr	0
	li	4,512
	stvx	0,3,4
	lvx	0,0,3
	blr
	FUNC	vr_save_new
	mr	8,3
	SAVE_32VRS_BY_LINE 8, 4, 5, 6
	mfvscr	0
	stvx	0,0,8
	lvx	0,0,3
	blr
	FUNC	vr_load_old
	li	4,512
	lvx	0,3,4
	mtvscr	0
	.set	i,0
	.rept	32
	li	4,16*i
	lvx	i,3,4
	.set	i,i+1
	.endr
	blr
	FUNC	vr_load_new
	li	10,512
	mr	6,3
	lvx	31,10,6
	li	3,32
	li	4,64
	li	5,96
	mr	10,6
	REST_16VRS_BY_LINE 0, 10, 3, 4, 5
	mtvscr	31
	REST_16VRS_BY_LINE 1, 6, 3, 4, 5
	blr
	FUNC	fp_save_old
	.set	i,0
	.rept	32
	stfd	i,8*i(3)
	.set	i,i+1
	.endr
	mffs	0
	stfd	0,256(3)
	lfd	0,0(3)
	blr
	FUNC	fp_save_new
	SAVE_32FPRS_BY_LINE 3, 4
	mffs	0
	stfd	0,256(3)
	lfd	0,0(3)
	blr
	FUNC	fp_load_old
	lfd	0,256(3)
	mtfsf	0xff,0
	.set	i,0
	.rept	32
	lfd	i,8*i(3)
	.set	i,i+1
	.endr
	blr
	FUNC	fp_load_new
	lfd	31,256(3)
	REST_FPRS_LINES 3
	mtfsf	0xff,31
	REST_FPRS_REST 3
	blr
	FUNC	way_none
	blr

/* void walk_ways(void (*f)(void *), char **list r4, int n r5): for each block: the page's last line is read (so that its translation is
 * there, as the kernel's always is), then f(block). All registers f spoils are kept here. */
	FUNC	walk_ways
	mflr	0
	stw	0,4(1)
	stwu	1,-512(1)
	stmw	27,16(1)
	.set	i,14
	.rept	18
	stfd	i,96+8*(i-14)(1)
	.set	i,i+1
	.endr
	addi	9,1,271
	rlwinm	9,9,0,0,27
	li	10,0
	.set	i,20
	.rept	12
	stvx	i,10,9
	addi	10,10,16
	.set	i,i+1
	.endr
	mr	29,3
	addi	30,4,-4
	mr	31,5
	/* a state everything can be loaded from: nothing in it */
	vxor	0,0,0
	mtvscr	0
1:	lwzu	3,4(30)
	rlwinm	9,3,0,0,19
	lwz	0,4092(9)
	mtctr	29
	bctrl
	addic.	31,31,-1
	bgt	1b
	li	0,0
	stw	0,500(1)
	lfs	0,500(1)
	mtfsf	0xff,0
	vxor	0,0,0
	mtvscr	0
	addi	9,1,271
	rlwinm	9,9,0,0,27
	li	10,0
	.set	i,20
	.rept	12
	lvx	i,10,9
	addi	10,10,16
	.set	i,i+1
	.endr
	.set	i,14
	.rept	18
	lfd	i,96+8*(i-14)(1)
	.set	i,i+1
	.endr
	lmw	27,16(1)
	addi	1,1,512
	lwz	0,4(1)
	mtlr	0
	blr

/* void instr_N(int turns): 8 of them each turn */
	.macro	INSTR name, i:vararg
	FUNC	\name
	mtctr	3
	mr	4,1
	li	5,-64
1:	.rept	8
	\i
	.endr
	bdnz	1b
	blr
	.endm
	INSTR	i_nop, nop
	INSTR	i_sync, sync
	INSTR	i_isync, isync
	INSTR	i_storesync, stw 3,-64(4); sync
	INSTR	i_atomic, lwarx 6,5,4; stwcx. 6,5,4
	INSTR	i_dcbz, dcbz 5,4
	INSTR	i_mftb, mftb 6
	INSTR	i_vrsave, mfspr 6,256
	.section .note.GNU-stack,"",@progbits
