/* call_with(struct io *): every register a kernel routine could spoil is given a value, the routine is called, and all of them are stored. */
	.machine "7450"
#define IO_FN 0
#define IO_GIN 4
#define IO_GOUT 132
#define IO_CTR 260
#define IO_VIN 288
#define IO_VSCRIN 800
#define IO_FIN 832
#define IO_FPSCRIN 1088
#define IO_VOUT 1120
#define IO_VSCROUT 1632
#define IO_FOUT 1664
#define IO_FPSCROUT 1920
	.text
	.globl	call_with
	.type	call_with,@function
call_with:
	mflr	0
	stw	0,4(1)
	stwu	1,-1024(1)
	mfcr	0
	stw	0,8(1)
	stw	2,12(1)
	stmw	13,16(1)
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
	mr	31,3
	li	10,IO_VSCRIN
	lvx	0,10,31
	mtvscr	0
	li	10,IO_VIN
	.set	i,0
	.rept	32
	lvx	i,10,31
	addi	10,10,16
	.set	i,i+1
	.endr
	lfd	0,IO_FPSCRIN(31)
	mtfsf	0xff,0
	.set	i,0
	.rept	32
	lfd	i,IO_FIN+8*i(31)
	.set	i,i+1
	.endr
	lwz	0,IO_FN(31)
	mtlr	0
	lwz	0,IO_CTR(31)
	mtctr	0
	mtxer	0
	mtcrf	0xff,0
	.set	i,0
	.irp	r,0,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30
	lwz	\r,IO_GIN+4*\r(31)
	.endr
	blrl
	.irp	r,0,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30
	stw	\r,IO_GOUT+4*\r(31)
	.endr
	mfctr	0
	stw	0,IO_CTR+4(31)
	mfcr	0
	stw	0,IO_CTR+8(31)
	mfxer	0
	stw	0,IO_CTR+12(31)
	li	10,IO_VOUT
	.set	i,0
	.rept	32
	stvx	i,10,31
	addi	10,10,16
	.set	i,i+1
	.endr
	mfvscr	0
	li	10,IO_VSCROUT
	stvx	0,10,31
	.set	i,0
	.rept	32
	stfd	i,IO_FOUT+8*i(31)
	.set	i,i+1
	.endr
	mffs	0
	stfd	0,IO_FPSCROUT(31)
	li	0,0
	stw	0,1020(1)
	lfs	0,1020(1)
	mtfsf	0xff,0
	vspltisw 0,0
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
	lmw	13,16(1)
	lwz	2,12(1)
	lwz	0,8(1)
	mtcrf	0xff,0
	addi	1,1,1024
	lwz	0,4(1)
	mtlr	0
	blr
	.size	call_with,.-call_with
	.section .note.GNU-stack,"",@progbits
