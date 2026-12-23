#include "regs.h"
	.machine "7450"
	.text
#define FRAME 480
/* long cycle(const struct block *in r3, struct block *out r4, struct act *act r5) */
	.globl	cycle
	.type	cycle,@function
	.align	5
cycle:
	mflr	0
	stw	0,4(1)
	stwu	1,-FRAME(1)
	mfcr	0
	stw	0,8(1)
	stmw	14,16(1)		/* 16..87 */
	.set	i,14
	.rept	18			/* f14-f31: 96..239 */
	stfd	i,96+8*(i-14)(1)
	.set	i,i+1
	.endr
	addi	9,1,255
	rlwinm	9,9,0,0,27		/* v20-v31: 16-aligned, about 240..447 */
	li	10,0
	.set	i,20
	.rept	12
	stvx	i,10,9
	addi	10,10,16
	.set	i,i+1
	.endr
	mfspr	0,256
	stw	0,88(1)
	mr	14,3
	mr	15,4
	mr	16,5
	lwz	17,A_REPEAT(16)
	lwz	18,A_FLAGS(16)
	lwz	19,A_TOUCH(16)

	andi.	0,18,1
	beq	1f
	lwz	0,B_VRSAVE(14)
	mtspr	256,0
	li	10,B_VSCR
	lvx	0,10,14
	mtvscr	0
	li	10,0
	.set	i,0
	.rept	32
	lvx	i,10,14
	addi	10,10,16
	.set	i,i+1
	.endr
1:	andi.	0,18,2
	beq	2f
	lfd	0,B_FPSCR(14)
	mtfsf	0xff,0
	.set	i,0
	.rept	32
	lfd	i,B_FPR+8*i(14)
	.set	i,i+1
	.endr
2:
	/* ---- the registers are full ---- */
3:	lwz	0,A_NR(16)
	cmpwi	0,0
	blt	4f
	lwz	3,A_ARG(16)
	lwz	4,A_ARG+4(16)
	lwz	5,A_ARG+8(16)
	lwz	6,A_ARG+12(16)
	lwz	7,A_ARG+16(16)
	lwz	8,A_ARG+20(16)
	sc
	bns	31f
	neg	3,3
31:	stw	3,A_RET(16)
4:	lwz	9,A_SPIN(16)
	cmpwi	9,0
	beq	6f
	mtctr	9
5:	bdnz	5b
6:	cmpwi	19,0
	beq	7f
	stw	19,0(19)
	addi	19,19,4096
7:	addic.	17,17,-1
	bgt	3b
	/* ---- store what is in them now ---- */
	andi.	0,18,1
	beq	8f
	li	10,0
	.set	i,0
	.rept	32
	stvx	i,10,15
	addi	10,10,16
	.set	i,i+1
	.endr
	mfvscr	0
	li	10,B_VSCR
	stvx	0,10,15
	mfspr	0,256
	stw	0,B_VRSAVE(15)
	vspltisw 0,0
	mtvscr	0
8:	andi.	0,18,2
	beq	9f
	.set	i,0
	.rept	32
	stfd	i,B_FPR+8*i(15)
	.set	i,i+1
	.endr
	mffs	0
	stfd	0,B_FPSCR(15)
	li	0,0
	stw	0,12(1)
	lfs	0,12(1)
	mtfsf	0xff,0
9:
	lwz	0,88(1)
	mtspr	256,0
	addi	9,1,255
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
	lwz	3,A_RET(16)
	lwz	0,8(1)
	mtcrf	0xff,0
	lmw	14,16(1)
	addi	1,1,FRAME
	lwz	0,4(1)
	mtlr	0
	blr
	.size	cycle,.-cycle

	.globl	vec_one
	.type	vec_one,@function
vec_one:
	vor	0,0,0
	blr
	.size	vec_one,.-vec_one
	.globl	fp_one
	.type	fp_one,@function
fp_one:
	fmr	0,0
	blr
	.size	fp_one,.-fp_one
	.section .note.GNU-stack,"",@progbits
