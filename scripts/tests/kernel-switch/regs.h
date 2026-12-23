/* Every register a program can lose at a switch, and one thing to do while they are full. */
#ifndef REGS_H
#define REGS_H
#ifdef __ASSEMBLER__
#define B_VSCR 512
#define B_FPR 528
#define B_FPSCR 784
#define B_VRSAVE 792
#define A_NR 0
#define A_ARG 4
#define A_SPIN 28
#define A_TOUCH 32
#define A_REPEAT 36
#define A_FLAGS 40
#define A_RET 44
#else
#include <stdint.h>
struct block {
	uint32_t vr[32][4];
	uint32_t vscr[4];
	uint64_t fpr[32];
	uint32_t fpscr[2];      /* as stfd leaves it: the value is in the second word */
	uint32_t vrsave;
	uint32_t pad;
} __attribute__((aligned(32)));
struct act {
	int32_t nr;             /* system call, -1: none */
	uint32_t arg[6];
	uint32_t spin;          /* then count this many turns in user mode */
	uint32_t touch;         /* then write a word here, a page further on each turn; 0: nowhere */
	uint32_t repeat;
	uint32_t flags;         /* what to load, keep and store */
	int32_t ret;            /* the last call's result */
};
#define F_VEC 1
#define F_FP 2
/* Load the registers from in, do what act says, store them to out. No C runs in between. */
long cycle(const struct block *in, struct block *out, struct act *act);
/* One vector instruction (a load of v0..v31 by kind), one FP instruction. */
void vec_one(void);
void fp_one(void);
#endif
#endif
