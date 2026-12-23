/* A program of its own, without a C library: a new program must find its vector and floating point registers empty. Ends with 0 if so. */
	.machine "7450"
	.globl	_start
	.text
_start:
	stwu	1,-1200(1)
	addi	9,1,127
	rlwinm	9,9,0,0,26
	li	10,0
	.set	i,0
	.rept	32
	stvx	i,10,9
	addi	10,10,16
	.set	i,i+1
	.endr
	.set	i,0
	.rept	32
	stfd	i,512+8*i(9)
	.set	i,i+1
	.endr
	li	0,192			/* 768 bytes */
	mtctr	0
	li	3,0
	addi	9,9,-4
1:	lwzu	0,4(9)
	or	3,3,0
	bdnz	1b
	cmpwi	3,0
	beq	2f
	li	3,77
2:	li	0,1
	sc
	.section .note.GNU-stack,"",@progbits
