/* SPDX-License-Identifier: GPL-2.0-or-later */
/* What a test's process hands to the engine: this, then n doubles. */
#ifndef G4_BENCH_WORK_H
#define G4_BENCH_WORK_H
#include "bench.h"

#define HEAD_MAGIC 0x67346231		/* "g4b1" */
struct head {
	uint32_t magic;
	enum state state;
	uint64_t loops;
	int n;
	double mhz[2], stolen, partners;
	char why[200];
};
#endif
