/* SPDX-License-Identifier: GPL-2.0-or-later
 * The few things of the kernel that lib/copy_altivec_32.S, lib/altivec_copy_32.c, lib/copy_32.S and lib/checksum_32.S
 * use, for kernel-copy.sh, which runs them as an ordinary program. Every one of their #includes is this file. */
#ifndef KERNEL_STUB_H
#define KERNEL_STUB_H
#define CONFIG_ALTIVEC 1
#define CONFIG_PPC_BOOK3S_32 1
#define L1_CACHE_BYTES 32
#define L1_CACHE_SHIFT 5
#define MAX_COPY_PREFETCH 4
#define PAGE_SIZE 4096
#define PAGE_MASK (~(PAGE_SIZE - 1))
#define MSR_VEC 0x02000000
#define IS_ENABLED(option) IS_##option
#ifdef TWO_PROCESSORS
#define IS_CONFIG_SMP 1
#else
#define IS_CONFIG_SMP 0
#endif
#ifdef __ASSEMBLER__
#define _GLOBAL(n) .globl n; n:
#define EXPORT_SYMBOL(x)
#define EX_TABLE(a, b) .section __ex_table,"a"; .balign 4; .long a, b; .previous
.macro patch_site a b
.endm
/* A program can't touch the MSR: VRSAVE, a register nobody else looks at here, plays it (cl_mfmsr and so on in the test) */
.macro mfmsr r
	mfspr	\r,256
.endm
.macro mtmsr r
	mtspr	256,\r
.endm
#ifdef DCBA_IS_DCBZ	/* the emulator does nothing for dcba: this makes a claimed line lose what was in it, as a G4 does */
.macro dcba a b
	dcbz	\a,\b
.endm
#endif
#else
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint32_t __wsum;
#define __user
#define __force
#define __init
#define __initdata
#define __ro_after_init
#undef __always_inline
#define __always_inline inline __attribute__((always_inline))
#define unlikely(x) __builtin_expect(!!(x), 0)
#define EXPORT_SYMBOL(x)
struct kernel_param;
struct kernel_param_ops { int (*set)(const char *, const struct kernel_param *), (*get)(char *, const struct kernel_param *); };
#define __core_param_cb(n, o, a, p) const struct kernel_param_ops *param_##n = o
#define sysfs_emit_at(buf, at, ...) sprintf((buf) + (at), __VA_ARGS__)
#define early_initcall(f) int initcall_##f(void) { return f(); }
#define ARRAY_SIZE(a) (sizeof(a) / sizeof *(a))
#define min(a, b) ((a) < (b) ? (a) : (b))
#define round_down(x, y) ((x) & ~((__typeof__(x))(y) - 1))
#define SZ_512K 0x80000
#define offset_in_page(p) ((unsigned long)(p) & ~PAGE_MASK)
#define CPU_FTR_ALTIVEC 1
typedef uint32_t u32;
extern uint32_t test_pvr;		/* the processor the test plays */
#define SPRN_PVR test_pvr
#define mfspr(r) (r)
#define PVR_VER(pvr) (((pvr) >> 16) & 0xffff)
#define PVR_REV(pvr) ((pvr) & 0xffff)
#define PVR_VER_7455 0x8001
#define PVR_VER_7447 0x8002
#define PVR_VER_7447A 0x8003
#define PVR_VER_7448 0x8004
extern unsigned long TASK_SIZE;		/* where the test says the "kernel's" half begins */
extern int preempt_count, pagefaults_off, resched, decs, has_altivec;
void taken_away(void);
#define cpu_has_feature(f) has_altivec
#define preempt_disable() (preempt_count++)
#define preempt_enable() (preempt_count--)
#define preempt_enable_no_resched() (preempt_count--)
#define pagefault_disable() (pagefaults_off++, taken_away())
#define pagefault_enable() (pagefaults_off--)
#define faulthandler_disabled() (preempt_count || pagefaults_off)
#define need_resched() resched
#define set_dec(n) (decs++)
unsigned long __copy_tofrom_user_base(void *to, const void *from, unsigned long n);
static inline __wsum csum_add(__wsum a, __wsum b) { a += b; return a + (a < b); }
#endif
#endif
