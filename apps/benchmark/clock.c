/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The clock: the PowerPC's time base, a counter that every G4 has and that a change of the
 * processor's own clock doesn't touch (it runs from the bus). Reading it is one instruction,
 * where asking the kernel is a call. And the processor's own clock, measured, so that a Mac
 * that slowed down in the middle is seen. */
#define _GNU_SOURCE
#include "bench.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

double timebase_hz = 1e9, timebase_off;
int clock_is_timebase;

double now_ns(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC_RAW, &t);
	return t.tv_sec * 1e9 + t.tv_nsec;
}

#ifdef __powerpc__
static uint64_t timebase(void) { return __builtin_ppc_get_timebase(); }

static double timebase_said(void)
{
	char line[256];
	double hz = 0;
	FILE *f = fopen("/proc/cpuinfo", "r");
	while (f && fgets(line, sizeof line, f))
		if (!strncmp(line, "timebase", 8) && strchr(line, ':')) { hz = atof(strchr(line, ':') + 1); break; }
	if (f) fclose(f);
	return hz;
}
#endif

uint64_t ticks(void)
{
#ifdef __powerpc__
	if (clock_is_timebase) return timebase();
#endif
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC_RAW, &t);
	return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}

double ticks_ns(uint64_t t) { return (double)t * 1e9 / timebase_hz; }

/* The kernel says how fast the time base runs. Believed only if the kernel's clock agrees:
 * the two are held against each other for 50 ms. In an emulator they don't, and then the
 * kernel's clock counts. */
void clock_start(void)
{
#ifdef __powerpc__
	double said = timebase_said();
	double a = now_ns();
	uint64_t t = timebase();
	double b;
	do b = now_ns(); while (b - a < 50e6);
	double seen = (double)(timebase() - t) * 1e9 / (b - a);
	if (said > 1e6 && fabs(seen / said - 1) < 0.002) {
		clock_is_timebase = 1;
		timebase_hz = said;
		timebase_off = seen / said - 1;
	}
#endif
}

/* The processor's clock: a chain of additions, each waiting for the one before. A 74xx does
 * exactly one of those a cycle (MPC7450 User's Manual, table 6-5: addi, IU1, 1 cycle). An
 * x86 may do several at once or none at all, but a chain of multiplications takes it 3 each.
 * The loop's own count and branch cost a G4 about 2 cycles a turn: of 128 additions that's 1.5% (a PowerBook of 998.4 MHz was
 * measured as 984 that way, until 23 December 2026), of 1024 it's 0.2%. */
#define X4(x) x x x x
#define X16(x) X4(x) X4(x) X4(x) X4(x)
#define X128(x) X16(x) X16(x) X16(x) X16(x) X16(x) X16(x) X16(x) X16(x)
#define X1024(x) X128(x) X128(x) X128(x) X128(x) X128(x) X128(x) X128(x) X128(x)
double processor_mhz(void)
{
	double best = 0;
	for (int k = 0; k < 6; k++) {
		unsigned long x = 1;
		double cycles;
		uint64_t a = ticks();
#if defined __powerpc__
		for (int i = 0; i < 50; i++) __asm__ volatile(X1024("addi %0,%0,1\n\t") : "+b"(x));
		cycles = 50 * 1024;
#elif defined __x86_64__
		for (int i = 0; i < 50; i++) __asm__ volatile(X1024("imul %0,%0\n\t") : "+r"(x));
		cycles = 50 * 1024 * 3;
#else
		cycles = 0;
#endif
		uint64_t b = ticks();
		KEEP(x);
		double mhz = b > a ? cycles * 1e3 / ticks_ns(b - a) : 0;
		if (mhz > best) best = mhz;	/* the fastest look is the one nothing broke into */
	}
	return best;
}
