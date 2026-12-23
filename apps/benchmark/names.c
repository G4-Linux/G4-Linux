/* SPDX-License-Identifier: GPL-2.0-or-later */
/* What the window calls things: a few tests of each kind, all of them in a quick run too, in words for people who
 * don't write programs. "Show Every Test" has the rest, under g4-bench's own names. */
#include "app.h"
#include "g4tr.h"

#include <string.h>

const char *const group_names[GROUPS] = { N_("Processor"), N_("Memory"), N_("AltiVec"), N_("System"), N_("Disk") };

/* The comparison without AltiVec is beside each of AltiVec's own. */
const struct plain plain[] = {
	{ PROCESSOR, "cpu.int.sort", N_("Sorting numbers"), NULL },
	{ PROCESSOR, "cpu.int.mix", N_("Arithmetic with whole numbers"), NULL },
	{ PROCESSOR, "cpu.fp.matrix", N_("Multiplying tables of numbers"), NULL },
	{ PROCESSOR, "cpu.fp.fft", N_("Finding the tones in a sound"), NULL },
	{ PROCESSOR, "cpu.branch.interpret", N_("Running a small script"), NULL },
	{ PROCESSOR, "cpu.pack.squeeze", N_("Compressing text"), NULL },
	{ PROCESSOR, "cpu.pack.expand", N_("Expanding compressed text"), NULL },
	{ PROCESSOR, "cpu.hash.sha256", N_("Checking a download"), NULL },
	{ MEMORY, "mem.latency.16k", N_("Fetching one number from the cache"), NULL },
	{ MEMORY, "mem.latency.8m", N_("Fetching one number from memory"), NULL },
	{ MEMORY, "mem.read.8m", N_("Reading"), NULL },
	{ MEMORY, "mem.write.8m", N_("Writing"), NULL },
	{ MEMORY, "libc.memcpy.8m", N_("Copying, as apps do it"), NULL },
	{ MEMORY, "libc.memcpy.mix", N_("Copying small pieces, as apps do it"), NULL },
	{ ALTIVEC_, "cpu.vec.blend.altivec", N_("Mixing two pictures"), "cpu.vec.blend.scalar" },
	{ ALTIVEC_, "cpu.vec.saxpy.altivec", N_("Arithmetic with decimals"), "cpu.vec.saxpy.scalar" },
	{ ALTIVEC_, "cpu.vec.sad.altivec", N_("Comparing pictures of a film"), "cpu.vec.sad.scalar" },
	{ ALTIVEC_, "cpu.vec.fir.altivec", N_("Filtering sound"), "cpu.vec.fir.scalar" },
	{ ALTIVEC_, "cpu.vec.transform.altivec", N_("Turning points in space"), "cpu.vec.transform.scalar" },
	{ ALTIVEC_, "cpu.vec.search.altivec", N_("Finding a letter in text"), "cpu.vec.search.scalar" },
	{ SYSTEM, "kernel.exec", N_("Starting a very small program"), NULL },
	{ SYSTEM, "kernel.switch", N_("Switching between programs"), NULL },
	{ SYSTEM, "kernel.fault.fresh", N_("Giving a program more memory"), NULL },
	{ SYSTEM, "kernel.read.64k", N_("Reading a file that’s still in memory"), NULL },
	{ SYSTEM, "kernel.pipe.64k", N_("Passing data between programs"), NULL },
	{ SYSTEM, "kernel.tcp.64k", N_("Network traffic within this Mac"), NULL },
	{ DISK_, "disk.read", N_("Reading a large file"), NULL },
	{ DISK_, "disk.write", N_("Writing a large file"), NULL },
	{ DISK_, "disk.read.random", N_("Finding a small piece of a file"), NULL },
	{ 0, NULL, NULL, NULL }
};

const struct plain *plain_of(const char *test)
{
	for (const struct plain *p = plain; p->test; p++) if (!strcmp(p->test, test)) return p;
	return NULL;
}

/* -1: none of the window's (a display's tests, of g4-bench-x) */
int group_of(const char *test)
{
	return !strncmp(test, "cpu.vec.", 8) ? ALTIVEC_ : !strncmp(test, "cpu.", 4) ? PROCESSOR : !strncmp(test, "mem.", 4) || !strncmp(test, "libc.", 5) ? MEMORY
		: !strncmp(test, "kernel.", 7) ? SYSTEM : !strncmp(test, "disk.", 5) ? DISK_ : -1;
}
