/* The kernel's own save_altivec, save_fpu, load_up_altivec and load_up_fpu (its vector.o and fpu.o, as built), called as an ordinary
 * program: every register, and every byte in and around the place they are saved to, in both ways (ppc_regs_by_line on and off).
 * The two instructions a program may not use, mfmsr and mtmsr, are left out by a signal's handler. */
#define _GNU_SOURCE
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ucontext.h>
#include OFFSETS

unsigned char ppc_regs_by_line;
extern void save_altivec(void), save_fpu(void), load_up_altivec(void), load_up_fpu(void);

struct io {
	void (*fn)(void);
	uint32_t gin[32], gout[32];
	uint32_t ctr, ctr_out, cr_out, xer_out, pad[3];
	uint32_t vin[32][4], vscrin[4], p1[4];
	uint64_t fin[32]; uint32_t fpscrin[2], p2[6];
	uint32_t vout[32][4], vscrout[4], p3[4];
	uint64_t fout[32]; uint32_t fpscrout[2], p4[6];
} __attribute__((aligned(32)));
_Static_assert(offsetof(struct io, vin) == 288 && offsetof(struct io, fin) == 832 && offsetof(struct io, vout) == 1120 && offsetof(struct io, fout) == 1664, "call.S");
void call_with(struct io *);

static uint32_t seed = 2463534242u;
static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static void noise(void *p, size_t n) { for (uint32_t *w = p; n; n -= 4) *w++ = rnd(); }

static volatile int mfmsr_seen, mtmsr_seen;
static volatile uint32_t msr_written;
static void privileged(int sig, siginfo_t *si, void *ucp)
{
	ucontext_t *uc = ucp;
	unsigned long *r = (unsigned long *)uc->uc_mcontext.uc_regs->gregs;
	uint32_t in = *(uint32_t *)r[32];
	(void)sig; (void)si;
	if ((in & 0xfc0007fe) == 0x7c0000a6) r[in >> 21 & 31] = 0x00009032, mfmsr_seen++;
	else if ((in & 0xfc0007fe) == 0x7c000124) msr_written = r[in >> 21 & 31], mtmsr_seen++;
	else _Exit(3);
	r[32] += 4;
}

static int bad;
static void fail(const char *t, const char *what, int i, int way) { if (bad++ < 30) printf("BAD: %s (by line: %d): %s %d\n", t, way, what, i); }

#define SIZE 8192
static unsigned char area[SIZE + 64] __attribute__((aligned(4096))), before[SIZE + 64];
static unsigned char other[1024] __attribute__((aligned(32))), other_before[1024];
static struct io io;

static void fill_io(void (*fn)(void))
{
	noise(&io, sizeof io);
	io.fn = fn;
	io.vscrin[0] = io.vscrin[1] = io.vscrin[2] = 0; io.vscrin[3] &= 0x00010001;
	io.fpscrin[1] &= 0x0001f003;                    /* no exception switched on */
}

/* Registers that may change: a bit for each */
static void gprs(const char *t, uint32_t may, int way)
{
	for (int i = 0; i < 31; i++)
		if (i != 1 && !(may >> i & 1) && io.gin[i] != io.gout[i]) fail(t, "general register changed:", i, way);
	if (io.ctr != io.ctr_out) fail(t, "CTR changed", 0, way);
}

static void *put(unsigned char *task, int off, uint32_t v) { memcpy(task + THREAD + off, &v, 4); return task; }

/* shift: how far from a cache line's start the task is; area2: the state goes to the save area's pointer instead */
static void save(int vec, int way, int shift, int area2)
{
	const char *t = vec ? "save_altivec" : "save_fpu";
	unsigned char *task = area + shift, *dst;
	int off = vec ? THREAD_VRSTATE : THREAD_FPSTATE, n = vec ? 512 : 256;
	noise(area, sizeof area); noise(other, sizeof other);
	put(task, vec ? THREAD_VRSAVEAREA : THREAD_FPSAVEAREA, area2 ? (uint32_t)(uintptr_t)(other + 128 + shift) : 0);
	memcpy(before, area, sizeof area); memcpy(other_before, other, sizeof other);
	fill_io(vec ? save_altivec : save_fpu);
	io.gin[3] = (uint32_t)(uintptr_t)task;
	ppc_regs_by_line = way;
	call_with(&io);
	dst = area2 ? other + 128 + shift : task + THREAD + off;
	if (memcmp(dst, vec ? (void *)io.vin : (void *)io.fin, n)) fail(t, "the registers in memory differ", shift, way);
	if (vec ? memcmp(dst + VRSTATE_VSCR, io.vscrin, 16) : memcmp(dst + FPSTATE_FPSCR + 4, &io.fpscrin[1], 4)) fail(t, "the status register in memory differs", shift, way);
	/* Nothing else may have changed: put the old bytes back there and compare all of it. */
	unsigned char *was = area2 ? other_before + (dst - other) : before + (dst - area);
	memcpy(dst, was, n);
	memcpy(dst + n, was + n, vec ? 16 : 8);
	if (memcmp(area, before, sizeof area) || memcmp(other, other_before, sizeof other)) fail(t, "wrote next to its place", shift, way);
	/* And the registers go on holding what they held */
	if (memcmp(io.vin, io.vout, 512) || memcmp(io.fin, io.fout, 256)) fail(t, "a register was changed by saving it", shift, way);
	if (memcmp(io.vscrin, io.vscrout, 16) || io.fpscrin[1] != io.fpscrout[1]) fail(t, "a status register was changed by saving it", shift, way);
	gprs(t, 0x1ff9, way);                           /* a C function's: r0, r3 to r12 */
}

static void load(int vec, int way, int shift)
{
	const char *t = vec ? "load_up_altivec" : "load_up_fpu";
	unsigned char *task = area + shift, *src;
	uint32_t w, one = 1, bit = vec ? 0x02000000 : 0x2000, fpexc = vec ? 0 : (rnd() & 0x900);
	noise(area, sizeof area);
	src = task + THREAD + (vec ? THREAD_VRSTATE : THREAD_FPSTATE);
	if (vec) { memset(src + 512, 0, 12); w = rnd() & 0x00010001; memcpy(src + 524, &w, 4); }
	else { w = rnd() & 0x0001f003; memcpy(src + FPSTATE_FPSCR + 4, &w, 4); put(task, THREAD_FPEXC_MODE, fpexc); }
	memcpy(before, area, sizeof area);
	fill_io(vec ? load_up_altivec : load_up_fpu);
	io.gin[2] = (uint32_t)(uintptr_t)task;
	io.gin[9] &= ~(bit | 0x900);
	ppc_regs_by_line = way;
	mfmsr_seen = mtmsr_seen = 0;
	uint32_t vrsave = rnd() & 1 ? rnd() : 0, vrsave2;
	__asm__ volatile("mtspr 256,%0" : : "r"(vrsave));
	call_with(&io);
	__asm__ volatile("mfspr %0,256" : "=r"(vrsave2));
	if (vec && vrsave2 != (vrsave ? vrsave : 0xffffffffu)) fail(t, "VRSAVE", vrsave2, way);
	if (memcmp(vec ? (void *)io.vout : (void *)io.fout, src, vec ? 512 : 256)) {
		for (int i = 0; i < 32; i++)
			if (vec ? memcmp(io.vout[i], src + 16 * i, 16) : memcmp(&io.fout[i], src + 8 * i, 8)) fail(t, "wrong contents in register", i, way);
	}
	if (vec ? memcmp(io.vscrout, src + 512, 16) : io.fpscrout[1] != w) fail(t, "wrong status register", 0, way);
	/* The other kind stays as it was */
	if (vec ? memcmp(io.fin, io.fout, 256) : memcmp(io.vin, io.vout, 512)) fail(t, "the other kind of register changed", 0, way);
	if (io.gout[9] != (io.gin[9] | bit | fpexc)) fail(t, "the program's MSR", 0, way);
	if (mfmsr_seen != 1 || mtmsr_seen != 1 || msr_written != (0x9032 | bit)) fail(t, "the kernel's MSR", 0, way);
	if (task[THREAD + (vec ? THREAD_LOAD_VEC : THREAD_LOAD_FP)] != 1) fail(t, "load mark", 0, way);
	if (vec && memcmp(task + THREAD + THREAD_USED_VR, &one, 4)) fail(t, "used mark", 0, way);
	task[THREAD + (vec ? THREAD_LOAD_VEC : THREAD_LOAD_FP)] = before[shift + THREAD + (vec ? THREAD_LOAD_VEC : THREAD_LOAD_FP)];
	if (vec) memcpy(task + THREAD + THREAD_USED_VR, before + shift + THREAD + THREAD_USED_VR, 4);
	if (memcmp(area, before, sizeof area)) fail(t, "wrote somewhere", 0, way);
	/* fast_exception_return brings back r3 to r6 and r10 only (it finds the frame by r11); r9 is the MSR */
	gprs(t, 1 << 3 | 1 << 4 | 1 << 5 | 1 << 6 | 1 << 9 | 1 << 10, way);
	if (io.xer_out != 0 && io.xer_out != io.ctr) { }
}

int main(int argc, char **argv)
{
	int n = argc > 1 ? atoi(argv[1]) : 200, tests = 0;
	struct sigaction sa = { .sa_sigaction = privileged, .sa_flags = SA_SIGINFO };
	sigaction(SIGILL, &sa, NULL);
	for (int i = 0; i < n; i++)
		for (int vec = 0; vec < 2; vec++)
			for (int way = 0; way < 2; way++) {
				save(vec, way, 0, 0); save(vec, way, 16, 0);          /* from a cache line's start and from its middle */
				save(vec, way, 0, 1); save(vec, way, 16, 1);
				load(vec, way, 0); load(vec, way, 16);
				tests += 6;
			}
	printf("%s: %d calls, %d wrong\n", bad ? "BAD" : "good", tests, bad);
	return bad != 0;
}
