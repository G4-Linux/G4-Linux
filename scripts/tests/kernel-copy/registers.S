/* SPDX-License-Identifier: GPL-2.0-or-later */
/* All vector registers and VSCR, from and to 33 times 16 bytes; and VRSAVE, which plays the MSR */
	.machine "7450"
	.text
	.globl	vec_load, vec_store, get_msr, set_msr
vec_load:
	li	r4,512
	lvx	v0,r3,r4
	mtvscr	v0
	li	r4,0
	.set	n,0
	.rept	32
	lvx	n,r3,r4
	addi	r4,r4,16
	.set	n,n+1
	.endr
	blr
vec_store:
	li	r4,0
	.set	n,0
	.rept	32
	stvx	n,r3,r4
	addi	r4,r4,16
	.set	n,n+1
	.endr
	mfvscr	v0
	stvx	v0,r3,r4
	lvx	v0,0,r3
	blr
get_msr:
	mfspr	r3,256
	blr
set_msr:
	mtspr	256,r3
	blr
	.section .note.GNU-stack,"",@progbits
